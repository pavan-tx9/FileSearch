/* Duplicates against a plain program that compares every byte of every two files that are as large. Works in a folder of
 * its own, given as the first argument. The second one says what to test, and the others how much and from which seed on. */
#include "finder.h"
#include "patience.h"
#include <dirent.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/attr.h>
#include <sys/resource.h>
enum { MAC = 1 };
#else
enum { MAC = 0 };
#endif

#define CHECK(what) ((what) ? (void)0 : (printf("line %d: not so: %s\n", __LINE__, #what), fflush(stdout), exit(1)))

static char *top;
static uint64_t rng;
static size_t below(size_t n) {
    rng = rng * 0x5851F42D4C957F2D + 0x14057B7EF767814F;
    return (size_t)(rng >> 33) % n;
}
static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}
static void nap(double s) { nanosleep(&(struct timespec){(time_t)s, (long)((s - (double)(time_t)s) * 1e9)}, NULL); }
static const char *at(const char *name) {
    static char all[4][2048];
    static int i;
    i = (i + 1) % 4;
    snprintf(all[i], sizeof *all, "%s/%s", top, name);
    return all[i];
}

/* ---- The plain way ---- */

typedef struct {
    char *path;
    uint64_t size, inode;
    /* The first one that is the same, or itself. */
    size_t like;
} file;
static file *files;
static size_t files_n, files_room;

static int by_size(const void *a, const void *b) {
    const file *x = a, *y = b;
    return x->size != y->size ? (x->size > y->size) - (x->size < y->size) : strcmp(x->path, y->path);
}

static void find_files(const char *folder) {
    DIR *d = opendir(folder);
    for (struct dirent *e; d && (e = readdir(d));) {
        char path[4096];
        struct stat is;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(path, sizeof path, "%s/%s", folder, e->d_name);
        if (lstat(path, &is)) continue;
        if (S_ISDIR(is.st_mode)) find_files(path);
        if (!S_ISREG(is.st_mode) || access(path, R_OK)) continue;
        if (files_n == files_room) CHECK((files = realloc(files, (files_room = files_room * 2 + 64) * sizeof *files)));
        files[files_n++] = (file){strdup(path), (uint64_t)is.st_size, is.st_ino, 0};
    }
    if (d) closedir(d);
}

static bool are_same(const char *a, const char *b) {
    static char x[65536], y[65536];
    FILE *f = fopen(a, "r"), *g = fopen(b, "r");
    CHECK(f && g);
    bool same = true;
    for (size_t n = 1; n && same;) n = fread(x, 1, sizeof x, f), same = fread(y, 1, sizeof y, g) == n && !memcmp(x, y, n);
    fclose(f), fclose(g);
    return same;
}

/* Each group is a line with its size and its paths, and the lines are in order. */
static int by_text(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static char *joined(char **lines, size_t n) {
    size_t len = 1;
    qsort(lines, n, sizeof *lines, by_text);
    for (size_t i = 0; i < n; i++) len += strlen(lines[i]);
    char *all = malloc(len), *to = all;
    CHECK(all);
    for (size_t i = 0; i < n; i++) to = stpcpy(to, lines[i]), free(lines[i]);
    *to = 0;
    return all;
}

static char *plain_groups(const char *folder) {
    files_n = 0;
    find_files(folder);
    if (files_n) qsort(files, files_n, sizeof *files, by_size);
    char **lines = malloc((files_n + 1) * sizeof *lines);
    size_t n = 0;
    CHECK(lines);
    for (size_t i = 0, first = 0; i < files_n; i++) {
        files[i].like = i;
        if (files[first].size != files[i].size) first = i;
        /* Another name of a file that was met is no other file. */
        for (size_t k = first; k < i; k++)
            if (files[k].inode == files[i].inode) files[i].like = SIZE_MAX;
        for (size_t k = first; k < i && files[i].like == i; k++)
            if (files[k].like == k && are_same(files[k].path, files[i].path)) files[i].like = k;
    }
    for (size_t i = 0; i < files_n; i++) {
        if (files[i].like != i) continue;
        size_t len = 64, many = 0;
        size_t end = i;
        while (end < files_n && files[end].size == files[i].size) end++;
        for (size_t k = i; k < end; k++) len += files[k].like == i ? strlen(files[k].path) + 1 : 0, many += files[k].like == i;
        if (many < 2) continue;
        char *line = lines[n++] = malloc(len), *last = line + len;
        line += snprintf(line, (size_t)(last - line), "%llu", (unsigned long long)files[i].size);
        for (size_t k = i; k < end; k++)
            if (files[k].like == i) line += snprintf(line, (size_t)(last - line), " %s", files[k].path);
        snprintf(line, (size_t)(last - line), "\n");
    }
    for (size_t i = 0; i < files_n; i++) free(files[i].path);
    char *all = joined(lines, n);
    free(lines);
    return all;
}

/* ---- The library's way ---- */

static finder *made(const char *root) {
    finder *f = finder_new(&(finder_options){.root = root, .hold_seconds = 60});
    finder_status s;
    CHECK(f);
    finder_begin(f);
    for (double start = now(); finder_get_status(f, &s), s.state != FINDER_READY; nap(.001)) CHECK(now() - start < 20 * PATIENCE);
    return f;
}

static char *groups_of(const finder_duplicates *d) {
    size_t n;
    const finder_group *all = finder_duplicates_groups(d, &n);
    char **lines = malloc((n + 1) * sizeof *lines);
    CHECK(d && lines && (!n || all));
    for (size_t i = 0; i < n; i++) {
        size_t len = 64;
        CHECK(all[i].count > 1);
        CHECK(!i || all[i].room <= all[i - 1].room);
        CHECK(all[i].room <= all[i].size * (all[i].count - 1));
        for (size_t k = 0; k < all[i].count; k++) len += strlen(all[i].paths[k]) + 1;
        char *line = lines[i] = malloc(len), *last = line + len;
        line += snprintf(line, (size_t)(last - line), "%llu", (unsigned long long)all[i].size);
        for (size_t k = 0; k < all[i].count; k++) line += snprintf(line, (size_t)(last - line), " %s", all[i].paths[k]);
        snprintf(line, (size_t)(last - line), "\n");
    }
    char *text = joined(lines, n);
    free(lines);
    return text;
}

/* How it got on: nobody was told, or it isn't done, or it is. */
typedef enum { NOTHING, SOME, WHOLE } how_far;
static _Atomic uint64_t last_done;
/* Whether what is only in the cloud would be fetched if this thread read it. */
static int fetches(void) {
#ifdef __APPLE__
    return getiopolicy_np(IOPOL_TYPE_VFS_MATERIALIZE_DATALESS_FILES, IOPOL_SCOPE_THREAD) != IOPOL_MATERIALIZE_DATALESS_FILES_OFF;
#else
    return 0;
#endif
}
static void watch(void *context, uint64_t done, uint64_t all) {
    CHECK(done <= all && done >= atomic_load(&last_done));
    /* Told by those that read. */
    CHECK(!fetches());
    atomic_store(&last_done, done);
    *(how_far *)context = done == all ? WHOLE : SOME;
}

static char *quick_groups(finder *f, finder_filter filter) {
    how_far far = NOTHING;
    int before = fetches();
    atomic_store(&last_done, 0);
    finder_duplicates *d = finder_find_duplicates(f, &filter, watch, &far);
    CHECK(d && far != SOME && fetches() == before);
    char *text = groups_of(d);
    finder_duplicates_free(d);
    return text;
}

static void are_alike(int line, char *got, char *want, bool say) {
    if (strcmp(got, want)) {
        printf("line %d: %zu bytes of groups, not %zu\n", line, strlen(got), strlen(want));
        if (say) printf("got:\n%.3000s\nnot:\n%.3000s\n", got, want);
        exit(1);
    }
    free(got), free(want);
}

/* ---- Files ---- */

/* With what kind of bytes, and one of them another one, unless that is beyond the end. */
static void put(const char *name, size_t size, uint64_t kind, size_t other) {
    static char some[1 << 16];
    char path[2048];
    snprintf(path, sizeof path, "%s", at(name));
    for (char *p = path + strlen(top) + 1; (p = strchr(p, '/')); p++) *p = 0, mkdir(path, 0755), *p = '/';
    int to = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    CHECK(to >= 0);
    uint64_t seed = kind * 0x9E3779B97F4A7C15 + 1;
    for (size_t i = 0; i < sizeof some; i++) seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17, some[i] = (char)seed;
    for (size_t from = 0; from < size; from += sizeof some) {
        size_t n = size - from < sizeof some ? size - from : sizeof some;
        CHECK(write(to, some, n) == (ssize_t)n);
    }
    if (other < size) CHECK(pwrite(to, "?", 1, (off_t)other) == 1);
    close(to);
}

static void random_files(int many) {
    static const size_t SIZES[] = {0, 1, 17, 4095, 4096, 4097, 9000, 70000, 300000, 1 << 20, (1 << 20) + 1, 2500000};
    for (int i = 0; i < many; i++) {
        char name[99], path[2048];
        size_t size = SIZES[below(below(9) ? 8 : 12)];
        snprintf(name, sizeof name, "w/d%zu/d%zu/file %d", below(5), below(4), i);
        /* In the first bytes, the last one, or any. */
        put(name, size, below(3), below(3) ? SIZE_MAX : below(2) && size ? size - 1 : below(2) ? 4096 + below(3) : below(size + 1));
        snprintf(path, sizeof path, "%s", at(name));
        strcat(name, below(2) ? " again" : " link");
        if (!below(9)) CHECK(!link(path, at(name)));
        else if (!below(9)) CHECK(!symlink(path, at(name)));
        if (!below(40)) CHECK(!chmod(path, 0));
    }
}

static void remove_all(const char *path) {
    struct stat is;
    if (lstat(path, &is)) return;
    DIR *d = S_ISDIR(is.st_mode) ? opendir(path) : NULL;
    for (struct dirent *e; d && (e = readdir(d));) {
        char more[4096];
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(more, sizeof more, "%s/%s", path, e->d_name);
        remove_all(more);
    }
    if (d) closedir(d);
    CHECK(!remove(path));
}

static void test_random(uint64_t first, uint64_t rounds) {
    char *root = strdup(at("w"));
    for (uint64_t seed = first; seed < first + rounds; seed++) {
        rng = seed * 77777 + 1, below(2);
        remove_all(root), CHECK(!mkdir(root, 0755));
        random_files(1 + (int)below(150));
        finder *f = made(root);
        are_alike(__LINE__, quick_groups(f, (finder_filter){0}), plain_groups(root), true);
        if (!below(3)) {
            char *some = strdup(at("w/d1"));
            are_alike(__LINE__, quick_groups(f, (finder_filter){.below = some}), plain_groups(some), true);
            free(some);
        }
        finder_free(f);
    }
    free(root);
}

/* ---- Odd ones ---- */

typedef struct {
    const char *path;
    uint64_t from;
    int32_t *stop;
    double when;
    bool whole;
} meddler;
/* Changes a file, or stops it all, once so much is done. */
static void meddle(void *context, uint64_t done, uint64_t all) {
    meddler *m = context;
    m->whole = done == all;
    if (m->when || done < m->from) return;
    m->when = now();
    if (m->stop) finder_stop(m->stop);
    if (!m->path) return;
    /* What is in there is the same in the end. */
    int file = open(m->path, O_WRONLY);
    CHECK(file >= 0 && pwrite(file, "?", 1, 0) == 1 && !close(file));
}

static void test_fixed(void) {
    size_t n;
    CHECK(!finder_find_duplicates(NULL, NULL, NULL, NULL) && !finder_duplicates_groups(NULL, NULL) && !finder_duplicates_skipped(NULL));
    finder_duplicates_free(NULL);
    put("w/a", 5000, 1, 0), put("w/b/a", 5000, 1, 0), put("w/c", 5000, 1, 4999), put("w/one", 9, 1, 0), put("w/none", 0, 0, 0), put("w/no", 0, 0, 0);
    CHECK(!link(at("w/one"), at("w/b/same one")) && !symlink(at("w/one"), at("w/leads to one")) && !mkfifo(at("w/pipe"), 0644));
    char *root = strdup(at("w")), want[9000];
    finder *f = finder_new(&(finder_options){.root = root, .hold_seconds = 60});
    CHECK(!finder_find_duplicates(f, NULL, NULL, NULL));
    finder_free(f);
    f = made(root);
    snprintf(want, sizeof want, "0 %s/no %s/none\n5000 %s/a %s/b/a\n", root, root, root, root);
    are_alike(__LINE__, quick_groups(f, (finder_filter){0}), strdup(want), true);
    snprintf(want, sizeof want, "5000 %s/a %s/b/a\n", root, root);
    are_alike(__LINE__, quick_groups(f, (finder_filter){.min_size = 1}), strdup(want), true);
    are_alike(__LINE__, quick_groups(f, (finder_filter){.min_size = 1, .smaller_than = 5000}), strdup(""), true);
    are_alike(__LINE__, quick_groups(f, (finder_filter){.min_size = 1, .kind = FINDER_FILE}), strdup(want), true);
    are_alike(__LINE__, quick_groups(f, (finder_filter){.kind = FINDER_FOLDER}), strdup(""), true);
    are_alike(__LINE__, quick_groups(f, (finder_filter){.min_size = 1, .unchanged_since = 1000}), strdup(""), true);
    are_alike(__LINE__, quick_groups(f, (finder_filter){.min_size = 1, .below = root, .directly = 1}), strdup(""), true);
    are_alike(__LINE__, quick_groups(f, (finder_filter){.below = at("w/not there")}), strdup(""), true);

    /* Written to in place, which nothing tells of. */
    put("w/c", 5000, 1, 0);
    snprintf(want, sizeof want, "5000 %s/a %s/b/a %s/c\n", root, root, root);
    are_alike(__LINE__, quick_groups(f, (finder_filter){.min_size = 1}), strdup(want), true);
    put("w/c", 9, 1, 0);
    snprintf(want, sizeof want, "5000 %s/a %s/b/a\n9 %s/b/same one %s/c\n", root, root, root, root);
    are_alike(__LINE__, quick_groups(f, (finder_filter){.min_size = 1}), strdup(want), true);
    CHECK(!unlink(at("w/c")));
    finder_free(f);

    /* One that changes before it is read, or while it is. It is as it was in the end, but nobody can know. */
    put("w/large 1", 9000, 5, 0), put("w/large 2", 9000, 5, 0);
    CHECK(!truncate(at("w/large 1"), 3ll << 30) && !truncate(at("w/large 2"), 3ll << 30));
    f = made(root);
    char *changing = strdup(at("w/large 2"));
    for (int i = 0; i < 2; i++) {
        meddler m = {.path = changing, .from = i ? 1 << 20 : 0};
        finder_duplicates *d = finder_find_duplicates(f, &(finder_filter){.min_size = 6000}, meddle, &m);
        CHECK(d && m.when && m.whole && !finder_duplicates_groups(d, &n) && !n && finder_duplicates_skipped(d) == 1);
        finder_duplicates_free(d);
    }
    /* Stopped at once, from the start and in the middle. */
    for (int i = 0; i < 2; i++) {
        int32_t stop = 0;
        meddler m = {.stop = &stop, .from = i ? 1 << 20 : 0};
        CHECK(!finder_find_duplicates(f, &(finder_filter){.stop = &stop}, meddle, &m) && m.when);
        printf("stopped after %.1f ms\n", 1e3 * (now() - m.when));
        CHECK(now() - m.when < .1 * PATIENCE);
        CHECK(!finder_find_duplicates(f, &(finder_filter){.stop = &stop}, NULL, NULL));
    }
    /* Whoever runs this as root may read all. */
    if (geteuid()) {
        CHECK(!chmod(changing, 0));
        finder_duplicates *d = finder_find_duplicates(f, &(finder_filter){.min_size = 6000}, NULL, NULL);
        CHECK(d && !finder_duplicates_groups(d, &n) && !n && finder_duplicates_skipped(d) == 1);
        finder_duplicates_free(d);
    }
    finder_free(f), CHECK(!unlink(changing) && !unlink(at("w/large 1")));
    free(changing);

    /* More than 4 GB, and another last byte. */
    for (int i = 0; i < 3; i++) {
        char name[20];
        snprintf(name, sizeof name, "w/huge %d", i), put(name, 0, 0, 0);
        int file = open(at(name), O_WRONLY);
        CHECK(!ftruncate(file, (1ll << 32) + 5) && pwrite(file, i ? "b" : "a", 1, (1ll << 32) + 4) == 1 && !close(file));
    }
    f = made(root);
    struct stat before, after;
    CHECK(!stat(at("w/huge 1"), &before));
    snprintf(want, sizeof want, "4294967301 %s/huge 1 %s/huge 2\n", root, root);
    are_alike(__LINE__, quick_groups(f, (finder_filter){.min_size = 6000}), strdup(want), true);
    CHECK(!stat(at("w/huge 1"), &after) && before.st_ctime == after.st_ctime && before.st_mtime == after.st_mtime);
    finder_free(f), free(root);
}

/* ---- What goes free ---- */

static void run(const char *what, const char *from, const char *to) {
    char all[5000];
    snprintf(all, sizeof all, "%s '%s' '%s'", what, from, at(to));
    CHECK(!system(all));
}

/* What the system says of it. */
static void show(const char *path) {
    struct stat is;
    CHECK(!lstat(path, &is));
    printf("  %s: %lld bytes, %lld in blocks", path + strlen(top), (long long)is.st_size, 512ll * is.st_blocks);
#ifdef __APPLE__
    struct attrlist want = {.bitmapcount = ATTR_BIT_MAP_COUNT, .commonattr = ATTR_CMN_RETURNED_ATTRS, .forkattr = 0x8 | 0x100 | 0x200 | 0x1000};
    struct __attribute__((packed, aligned(4))) { uint32_t size; attribute_set_t has; int64_t alone; uint64_t stream, flags; uint32_t clones; } got = {0};
    int fine = getattrlist(path, &want, &got, sizeof got, FSOPT_NOFOLLOW | FSOPT_ATTR_CMN_EXTENDED | FSOPT_PACK_INVAL_ATTRS);
    printf(", has %x (%d), alone %lld, stream %llx, flags %llx, clones %u", got.has.forkattr, fine, got.alone, got.stream, got.flags, got.clones);
#endif
    puts("");
}

static void test_room(void) {
    enum { SIZE = 3 << 20 };
    /* Of each kind: files of their own, clones of the first one, clones of the second one, and one somewhere else. */
    static const struct { const char *what; int own, first, second, away, linked, written; uint64_t least, most; } KINDS[] = {
        {"two", 2, 0, 0, 0, 0, 0, SIZE, SIZE},
        {"three", 3, 0, 0, 0, 0, 0, 2 * SIZE, 2 * SIZE},
        {"one of two has another name", 2, 0, 0, 0, 1, 0, 0, 0},
        {"one of three has another name", 3, 0, 0, 0, 1, 0, SIZE, SIZE},
        {"a clone", 1, 1, 0, 0, 0, 0, 0, 0},
        {"three clones", 1, 3, 0, 0, 0, 0, 0, 0},
        {"a clone, and one of its own", 2, 1, 0, 0, 0, 0, SIZE, SIZE},
        {"two and their clones", 2, 1, 1, 0, 0, 0, SIZE, SIZE},
        {"one of two has a clone elsewhere", 2, 0, 0, 1, 0, 0, 0, 0},
        {"two clones, one elsewhere, and one of its own", 2, 1, 0, 1, 0, 0, 0, 0},
        {"a clone that was written to", 1, 1, 0, 0, 0, 1, 1, SIZE / 8},
    };
    bool fine = true;
    for (size_t i = 0; i < sizeof KINDS / sizeof *KINDS; i++) {
        char folder[40], name[80], first[2048], second[2048];
        if (!MAC && (KINDS[i].first || KINDS[i].away)) continue;
        snprintf(folder, sizeof folder, "w/%zu", i);
        for (int k = 0; k < KINDS[i].own; k++) snprintf(name, sizeof name, "%s/own %d", folder, k), put(name, SIZE, 50 + i, SIZE);
        snprintf(first, sizeof first, "%s/%s/own 0", top, folder), snprintf(second, sizeof second, "%s/%s/own 1", top, folder);
        for (int k = 0; k < KINDS[i].first; k++) snprintf(name, sizeof name, "%s/first %d", folder, k), run("cp -c", first, name);
        for (int k = 0; k < KINDS[i].second; k++) snprintf(name, sizeof name, "%s/second %d", folder, k), run("cp -c", second, name);
        snprintf(name, sizeof name, "w/away %zu", i);
        if (KINDS[i].away) run("cp -c", first, name);
        if (KINDS[i].linked) CHECK(!link(first, at(name)));
        if (KINDS[i].written) {
            int file = open(first, O_RDWR);
            char c;
            CHECK(file >= 0 && pread(file, &c, 1, SIZE / 2) == 1 && pwrite(file, &c, 1, SIZE / 2) == 1 && !fsync(file) && !close(file));
        }
        char *in = strdup(at(folder));
        finder *f = made(in);
        finder_duplicates *d = finder_find_duplicates(f, NULL, NULL, NULL);
        size_t n;
        const finder_group *g = finder_duplicates_groups(d, &n);
        CHECK(n == 1 && g->size == SIZE && g->count == (size_t)(KINDS[i].own + KINDS[i].first + KINDS[i].second));
        bool right = g->room >= KINDS[i].least && g->room <= KINDS[i].most;
        printf("%s: %llu go free, %s\n", KINDS[i].what, (unsigned long long)g->room, right ? "right" : "WRONG");
        for (size_t k = 0; k < g->count; k++) show(g->paths[k]);
        fine = fine && right;
        finder_duplicates_free(d), finder_free(f), free(in);
    }
    CHECK(fine);
}

/* ---- How long it takes ---- */

static int by_number(const void *a, const void *b) { return (*(const double *)a > *(const double *)b) - (*(const double *)a < *(const double *)b); }

/* Many small files and a few large ones, some of them the same, and some that only differ far behind. */
static void test_speed(void) {
    rng = 5;
    for (int i = 0; i < 20000; i++) {
        char name[99];
        size_t size = below(100) < 80 ? 200 + below(400) * 40 : below(100) < 97 ? 50000 + below(200) * 1000 : (4 + below(4)) << 20;
        snprintf(name, sizeof name, "w/d%zu/d%zu/file %d", below(40), below(40), i);
        put(name, size, below(4) ? 1000 + (uint64_t)i : below(3), below(4) ? SIZE_MAX : size - 1);
    }
    char *root = strdup(at("w"));
    finder *f = made(root);
    double quick[5], plain[5];
    for (int i = 0; i < 5; i++) {
        double start = now();
        char *want = plain_groups(root);
        plain[i] = now() - start, start = now();
        char *got = quick_groups(f, (finder_filter){0});
        quick[i] = now() - start;
        are_alike(__LINE__, got, want, false);
    }
    qsort(quick, 5, sizeof *quick, by_number), qsort(plain, 5, sizeof *plain, by_number);
    printf("%.1f ms, and %.1f ms the plain way: %.1f times as fast\n", 1e3 * quick[2], 1e3 * plain[2], plain[2] / quick[2]);
    finder_free(f), free(root);
}

int main(int n, char **a) {
    CHECK(n > 2 && (top = realpath(a[1], NULL)));
    if (!strcmp(a[2], "fixed")) test_fixed();
    else if (!strcmp(a[2], "random")) test_random(n > 4 ? strtoull(a[4], NULL, 10) : 0, n > 3 ? strtoull(a[3], NULL, 10) : 1);
    else if (!strcmp(a[2], "room")) test_room();
    else if (!strcmp(a[2], "speed")) test_speed();
    else return puts("not a test"), 1;
    printf("%s: all fine\n", a[2]);
    free(top), free(files);
}
