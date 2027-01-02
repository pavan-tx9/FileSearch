/* Folder sizes, lists and duplicates as an app would use them. Works in a folder of its own, given as the first argument,
 * and the second one says what to test. */
#include "finder.h"
#include "patience.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define CHECK(what) ((what) ? (void)0 : (printf("line %d: not so: %s\n", __LINE__, #what), fflush(stdout), exit(1)))

static char *top;
static atomic_int told;

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}
static void nap(double s) { nanosleep(&(struct timespec){(time_t)s, (long)((s - (double)(time_t)s) * 1e9)}, NULL); }
static void changed(void *context) { atomic_fetch_add((atomic_int *)context, 1); }
static const char *at(const char *name) {
    static _Thread_local char all[4][2048];
    static _Thread_local int i;
    i = (i + 1) % 4;
    snprintf(all[i], sizeof *all, "%s%s%s", top, *name ? "/" : "", name);
    return all[i];
}
/* A file of this size, and the folders on the way there. A large one takes no room. */
static void put(const char *name, off_t size) {
    char path[2048];
    snprintf(path, sizeof path, "%s", at(name));
    for (char *p = path + strlen(top) + 1; (p = strchr(p, '/')); p++) *p = 0, mkdir(path, 0755), *p = '/';
    int file = open(path, O_WRONLY | O_CREAT, 0644);
    CHECK(file >= 0 && !ftruncate(file, size) && !close(file));
}
static void grow(const char *name, off_t size) { CHECK(!truncate(at(name), size)); }

static finder_total total(finder *f, const char *name) {
    finder_total t = {.incomplete = 1};
    if (!finder_total_of(f, at(name), &t)) t.incomplete = -1;
    return t;
}
/* Waits until there is so much, and says how long it took. */
#define until(f, name, size, files, most) until_at(__LINE__, f, name, size, files, most)
/* What comes too late is still waited for, as it is another fault than what never comes. */
static double until_at(int line, finder *f, const char *name, uint64_t size, uint64_t files, double most) {
    double start = now(), took;
    bool late = false;
    for (finder_total t; took = now() - start, t = total(f, name), t.size != size || t.files != files || t.incomplete; nap(.002)) {
        if (took <= most * PATIENCE || (late && took <= most * PATIENCE + 60)) continue;
        printf("line %d: \"%s\": %llu bytes, %llu files, %d, not %llu and %llu after %.1f s\n", line, name, (unsigned long long)t.size,
               (unsigned long long)t.files, t.incomplete, (unsigned long long)size, (unsigned long long)files, took);
        if (late) exit(1);
        late = true;
    }
    if (late) printf("line %d: it came after %.1f s\n", line, took), exit(1);
    return took;
}
static void until_ready(finder *f) {
    finder_status s;
    for (double start = now(); finder_get_status(f, &s), s.state != FINDER_READY; nap(.002)) CHECK(now() - start < 10 * PATIENCE);
}
static finder *made(const char *root) {
    finder *f = finder_new(&(finder_options){.root = at(root), .hold_seconds = 5, .changed = changed, .context = &told});
    CHECK(f);
    finder_begin(f), until_ready(f);
    return f;
}
/* The names in a list, with a space between them. */
static const char *names(finder *f, int32_t order, finder_filter filter, size_t most) {
    static char all[4096];
    size_t n, len = 0;
    finder_results *r = finder_list(f, order, &filter, most);
    const finder_hit *hit = finder_results_hits(r, &n);
    const finder_total *totals = finder_results_totals(r);
    *all = 0;
    for (size_t i = 0; i < n; i++) {
        len += (size_t)snprintf(all + len, sizeof all - len, "%s%s", i ? " " : "", hit[i].path + hit[i].name_start);
        CHECK(totals && totals[i].size == hit[i].size && !hit[i].mark_count && strlen(hit[i].path) == hit[i].path_len);
    }
    finder_results_free(r);
    return all;
}
static void are(int line, const char *want, const char *got) {
    if (strcmp(got, want)) printf("line %d: \"%s\", not \"%s\"\n", line, got, want), exit(1);
}
#define ARE(want, ...) are(__LINE__, want, names(__VA_ARGS__))

/* ---- How much is in a folder ---- */

/* Files that are longer than the room they take. */
static uint64_t on_disk(const char *name) {
    struct stat is;
    CHECK(!stat(at(name), &is));
    return 512 * (uint64_t)is.st_blocks < (uint64_t)is.st_size ? 512 * (uint64_t)is.st_blocks : (uint64_t)is.st_size;
}
static void write_to(const char *name, off_t from) {
    static char some[300000];
    memset(some, 'a', sizeof some);
    int file = open(at(name), O_WRONLY);
    CHECK(file >= 0 && pwrite(file, some, sizeof some, from) == sizeof some && !fsync(file) && !close(file));
}
static void until_room(finder *f, const char *name, uint64_t room) {
    for (double start = now(); total(f, name).room != room; nap(.01)) CHECK(now() - start < 4 * PATIENCE);
}
static void test_room(void) {
    put("r/full", 300000), write_to("r/full", 0), put("r/a/image", 64ll << 30), write_to("r/a/image", 1 << 30);
    put("r/a/b/small", 100 << 20), put("r/none", 0);
    CHECK(!link(at("r/a/image"), at("r/a/b/image again")));
    uint64_t all = 300000 + (64ull << 30) + (100 << 20), image = on_disk("r/a/image");
    CHECK(image >= 300000 && image < 1 << 20);
#define NEW_ONE() finder_new(&(finder_options){.root = at("r"), .store = at("room"), .hold_seconds = 5})
    finder *f = NEW_ONE();
    for (int again = 0; again < 2; again++) {
        finder_begin(f), until(f, "r", all, 4, 3);
        finder_total t = total(f, "r");
        CHECK(t.room == on_disk("r/full") + image + on_disk("r/a/b/small"));
        CHECK(total(f, "r/a").room == image + on_disk("r/a/b/small") && total(f, "r/a/b").room == total(f, "r/a").room);
        /* Each file has its own, one with two names at one of them, and all are in the order of their length. */
        size_t n;
        finder_results *r = finder_list(f, FINDER_BIGGEST, &(finder_filter){.kind = FINDER_FILE}, 9);
        const finder_total *each = finder_results_totals(r);
        finder_results_hits(r, &n);
        CHECK(n == 5 && each[0].size == 64ull << 30 && each[0].room + each[1].room == image && !(each[0].room && each[1].room) && each[3].room == on_disk("r/full") && !each[4].room);
        finder_results_free(r), until_ready(f), finder_free(f);
        f = NEW_ONE();
    }
#undef NEW_ONE
    /* It fills up, which doesn't change its length. */
    finder_begin(f), until(f, "r", all, 4, 3);
    write_to("r/a/image", 2ll << 30), finder_touched(f, at("r/a"));
    CHECK(on_disk("r/a/image") > image);
    until_room(f, "r/a", on_disk("r/a/image") + on_disk("r/a/b/small"));
    /* Whichever name is left has the room. */
    CHECK(!unlink(at("r/a/b/small")) && !unlink(at("r/a/image")));
    finder_touched(f, at("r/a")), finder_touched(f, at("r/a/b")), until(f, "r", 300000 + (64ull << 30), 3, 2);
    size_t n;
    finder_results *r = finder_list(f, FINDER_BIGGEST, &(finder_filter){.kind = FINDER_FILE}, 9);
    CHECK(finder_results_hits(r, &n) && n == 3 && finder_results_totals(r)[0].room == on_disk("r/a/b/image again")), finder_results_free(r);
    CHECK(!unlink(at("r/a/b/image again")));
    finder_touched(f, at("r/a")), finder_touched(f, at("r/a/b")), until(f, "r", 300000, 2, 1), until_room(f, "r", on_disk("r/full"));
    finder_free(f);
}

static void test_sizes(void) {
    finder_total t;
    CHECK(!finder_total_of(NULL, "/", &t));
    put("w/a/one", 100), put("w/a/b/two", 20), put("w/c/three", 3), put("w/empty", 0);
    finder *f = finder_new(&(finder_options){.root = at("w"), .hold_seconds = 5, .changed = changed, .context = &told});
    CHECK(!finder_total_of(f, at("w"), &t) && !finder_total_of(f, NULL, &t) && !finder_total_of(f, "w", &t));
    finder_begin(f), until_ready(f);
    until(f, "w", 123, 4, 1), until(f, "w/a", 120, 2, 0), until(f, "w/a/b/", 20, 1, 0), until(f, "w/c", 3, 1, 0);
    CHECK(finder_total_of(f, at("w"), NULL) && !finder_total_of(f, at("w/empty"), &t) && !finder_total_of(f, at("w/no"), &t));
    /* What is around the folder that is searched is only known in part. */
    CHECK(finder_total_of(f, at(""), &t) && t.size == 123 && t.incomplete && finder_total_of(f, "/", &t) && t.incomplete);

    /* Links, also in a loop, hard links, more than 4 GB, and odd names. */
    CHECK(!symlink("..", at("w/a/loop")) && !symlink("a/one", at("w/link")) && !symlink("nowhere", at("w/broken")));
    finder_touched(f, at("w/a")), finder_touched(f, at("w")), until(f, "w", 123, 4, 1);
    put("w/large", 5ll << 30), put("w/larger", 1ll << 41);
    finder_touched(f, at("w")), until(f, "w", 123 + (5ull << 30) + (1ull << 41), 6, 1);
    CHECK(!unlink(at("w/large")) && !unlink(at("w/larger")));
    put("w/ \n'\"", 7), put("w/.hidden", 8), put("w/a/b/\303\251\314\201", 9);
    finder_touched(f, at("w")), finder_touched(f, at("w/a/b")), until(f, "w", 147, 7, 1);
    CHECK(!mkfifo(at("w/pipe"), 0644) && !link(at("w/a/one"), at("w/c/one again")));
    finder_touched(f, at("w/c")), finder_touched(f, at("w")), until(f, "w/c", 103, 2, 1), until(f, "w", 147, 7, 1), until(f, "w/a", 129, 3, 0);
    printf("told: right after %.0f ms\n", 1e3 * (put("w/told", 1), finder_touched(f, at("w")), until(f, "w", 148, 8, 1)));

    /* Nobody tells of these. The folders are older than what is looked at again anyway. */
    nap(3.2);
    double worst = 0, took;
    for (int i = 0; i < 3; i++) {
        put("w/a/b/new", 1000);
        took = until(f, "w", 1148, 9, 3), worst = took > worst ? took : worst;
        CHECK(!rename(at("w/a/b"), at("w/c/b")));
        took = until(f, "w/c", 1132, 5, 3), worst = took > worst ? took : worst;
        CHECK(!unlink(at("w/c/b/new")) && !rename(at("w/c/b"), at("w/a/b")));
        took = until(f, "w/c", 103, 2, 3), worst = took > worst ? took : worst;
        until(f, "w", 148, 8, 3);
        nap(.37 * i);
    }
    /* It grows, and nothing but the file itself tells of it. */
    grow("w/a/one", 1100), took = until(f, "w", 1148, 8, 3), worst = took > worst ? took : worst;
    grow("w/a/one", 100), until(f, "w/c", 103, 2, 3);
    printf("not told: right after %.0f ms at most\n", 1e3 * worst);
    /* The app is told, too, without asking all the time. */
    until(f, "w", 148, 8, 3), nap(1.2), total(f, "w");
    int before = atomic_load(&told);
    put("w/a/b/new", 1), nap(3);
    CHECK(atomic_load(&told) > before && total(f, "w").size == 149);

    /* A folder nobody may read, or only the names in it. Whoever runs this as root may read all. */
    if (geteuid()) {
        put("w/shut/inner/file", 50), finder_touched(f, at("w")), until(f, "w", 199, 10, 1);
        CHECK(!chmod(at("w/shut"), 0)), finder_touched(f, at("w"));
        for (double start = now(); t = total(f, "w"), t.size != 149 || t.files != 9 || !t.incomplete; nap(.002)) CHECK(now() - start < 1 * PATIENCE);
        CHECK(total(f, "w/shut").incomplete == 1 && !total(f, "w/a").incomplete && !total(f, "w/c").incomplete);
        finder *g = made("w");
        CHECK(total(g, "w").incomplete && total(g, "w").size == 149 && !total(g, "w/a").incomplete);
        finder_free(g);
        CHECK(!chmod(at("w/shut"), 0444)), finder_touched(f, at("w/shut")), nap(.3);
        CHECK(total(f, "w").incomplete == 1 && total(f, "w").size == 149);
        CHECK(!chmod(at("w/shut"), 0755)), finder_touched(f, at("w/shut")), until(f, "w", 199, 10, 1);
    }
    finder_free(f);

    /* What is left out isn't in there. */
    const char *skip[] = {at("w/a")};
    f = finder_new(&(finder_options){.root = at("w"), .skip = skip, .skip_count = 1});
    finder_begin(f), until_ready(f);
    CHECK(total(f, "w").files < 9 && !total(f, "w").incomplete && total(f, "w/a").incomplete == -1);
    finder_free(f);

    /* Saved, and right again with what changed since. */
    finder_options o = {.root = at("w"), .store = at("store"), .hold_seconds = 1};
    f = finder_new(&o);
    finder_begin(f), until_ready(f);
    uint64_t size = total(f, "w").size, files = total(f, "w").files;
    finder_free(f), put("w/a/later", 5);
    f = finder_new(&o);
    finder_begin(f), until(f, "w", size + 5, files + 1, 3), finder_end(f);
    finder_status s;
    for (double start = now(); finder_get_status(f, &s), s.state != FINDER_RESTING; nap(.01)) CHECK(now() - start < 4 * PATIENCE);
    CHECK(!finder_total_of(f, at("w"), &t));
    finder_free(f);

    /* The disk is taken away, and comes back. */
    f = made("w"), until(f, "w", size + 5, files + 1, 1);
    CHECK(!rename(at("w"), at("away")));
    for (double start = now(); finder_total_of(f, at("w"), &t); nap(.01)) CHECK(now() - start < 5 * PATIENCE);
    CHECK(!rename(at("away"), at("w"))), until(f, "w", size + 5, files + 1, 5);
    finder_free(f);

    /* Deeper than the longest path. What is that deep can't be told. */
    char deep[201];
    memset(deep, 'd', 200), deep[200] = 0;
    CHECK(!mkdir(at("deep"), 0755));
    int in = open(at("deep"), O_RDONLY | O_DIRECTORY);
    for (int i = 0; i < 25; i++) {
        CHECK(in >= 0 && !mkdirat(in, deep, 0755));
        int next = openat(in, deep, O_RDONLY | O_DIRECTORY);
        close(in), in = next;
        if (i == 2 || i == 24) close(openat(in, "far down.txt", O_CREAT | O_WRONLY, 0644));
    }
    close(in), put("deep/fine/a", 5);
    f = made("deep");
    CHECK(total(f, "deep").incomplete == 1 && total(f, "deep").files == 2 && total(f, "deep").size == 5 && !total(f, "deep/fine").incomplete);
    finder_free(f);
}

/* ---- Lists ---- */

static void date(const char *name, time_t when) {
    struct timespec both[2] = {{when, 0}, {when, 0}};
    CHECK(!utimensat(AT_FDCWD, at(name), both, AT_SYMLINK_NOFOLLOW));
}

static void test_lists(void) {
    put("w/a/x3", 300), put("w/a/b/x5", 5ll << 31), put("w/c/x1", 100), put("w/c/x2", 200), put("w/x0", 0), put("w/d/x4", 400);
    CHECK(!symlink("x0", at("w/l")));
    const char *all[] = {"w/a/x3", "w/a/b/x5", "w/c/x1", "w/c/x2", "w/x0", "w/d/x4", "w/a/b", "w/a", "w/c", "w/d", "w/l"};
    for (int i = 0; i < 11; i++) date(all[i], 1000000 + i * 1000);
    finder *f = finder_new(&(finder_options){.root = at("w"), .hold_seconds = 5});
    CHECK(!*names(f, FINDER_BIGGEST, (finder_filter){0}, 9));
    CHECK(!finder_list(NULL, FINDER_BIGGEST, NULL, 9) && !finder_results_totals(NULL));
    finder_begin(f), until_ready(f);
    finder_filter files = {.kind = FINDER_FILE}, folders = {.kind = FINDER_FOLDER};
    ARE("x5 x4 x3 x2 x1 x0", f, FINDER_BIGGEST, files, 100);
    ARE("x5 x4", f, FINDER_BIGGEST, files, 2);
    ARE("x4 x0 x2 x1 x5 x3", f, FINDER_NEWEST, files, 100);
    ARE("x4 x0 x2", f, FINDER_NEWEST, files, 3);
    ARE("", f, FINDER_NEWEST, files, 0);
    ARE("", f, 0, files, 9), ARE("", f, 3, files, 9);
    ARE("a b d c", f, FINDER_BIGGEST, folders, 100);
    ARE("d c a b", f, FINDER_NEWEST, folders, 100);
    ARE("a b x5 d x4", f, FINDER_BIGGEST, (finder_filter){0}, 5);
    ARE("l", f, FINDER_NEWEST, (finder_filter){.kind = FINDER_LINK}, 5);
    /* With each of the filters. */
    files.below = at("w/c"), ARE("x2 x1", f, FINDER_BIGGEST, files, 9);
    files.below = at("w/a/"), ARE("x5 x3", f, FINDER_BIGGEST, files, 9);
    files.directly = 1, ARE("x3", f, FINDER_BIGGEST, files, 9);
    files = (finder_filter){.kind = FINDER_FILE, .min_size = 200, .smaller_than = 400}, ARE("x3 x2", f, FINDER_BIGGEST, files, 9);
    files = (finder_filter){.kind = FINDER_FILE, .changed_since = 1001000, .unchanged_since = 1004000}, ARE("x2 x1 x5", f, FINDER_NEWEST, files, 9);
    folders.min_size = 300, folders.smaller_than = 401, ARE("d c", f, FINDER_BIGGEST, folders, 9);
    int32_t stop = 1;
    files.stop = &stop, ARE("", f, FINDER_BIGGEST, files, 9);
    /* What a file manager shows. */
    finder_filter shown = {.below = at("w"), .directly = 1};
    ARE("a d c l x0", f, FINDER_BIGGEST, shown, SIZE_MAX);
    finder_results *r = finder_list(f, FINDER_BIGGEST, &shown, 3);
    size_t n;
    const finder_hit *hit = finder_results_hits(r, &n);
    const finder_total *t = finder_results_totals(r);
    CHECK(n == 3 && finder_results_more(r) && hit->kind == FINDER_FOLDER && !strcmp(hit->path, at("w/a")));
    CHECK(t->files == 2 && t->size == (5ull << 31) + 300 && !t->incomplete && t[2].files == 2 && t[2].size == 300);
    finder_results_free(r);
    /* The same filter in a search, which is as it was otherwise. */
    r = finder_search(f, "x", &(finder_filter){.below = at("w/a"), .directly = 1}, 9);
    CHECK(finder_results_hits(r, &n) && n == 1 && !finder_results_totals(r));
    finder_results_free(r);
    r = finder_search(f, "a$", &folders, 9);
    CHECK(!finder_results_hits(r, &n) && !n);
    finder_results_free(r), r = finder_search(f, "", NULL, 9);
    CHECK(!finder_results_hits(r, &n) && !n);
    finder_results_free(r);
    /* What came later is in there, too. */
    put("w/a/x6", 600), put("w/c/new/x7", 700);
    finder_touched(f, at("w/a")), finder_touched(f, at("w/c"));
    for (double start = now(); files = (finder_filter){.kind = FINDER_FILE}, strcmp(names(f, FINDER_BIGGEST, files, 3), "x5 x7 x6"); nap(.005))
        CHECK(now() - start < 1 * PATIENCE);
    files.below = at("w/c"), ARE("x7 x2 x1", f, FINDER_BIGGEST, files, 9);
    files.directly = 1, ARE("x2 x1", f, FINDER_BIGGEST, files, 9);
    files.below = at("w/c/new"), ARE("x7", f, FINDER_NEWEST, files, 9);
    CHECK(!strncmp(names(f, FINDER_NEWEST, (finder_filter){.kind = FINDER_FILE}, 1), "x", 1));
    finder_free(f);
}

/* ---- From many threads, while things change ---- */

static atomic_bool done;
static void *asker(void *of) {
    finder *f = of;
    for (int i = 0; !atomic_load(&done); i++) {
        finder_total t;
        finder_filter w = {.below = at("w"), .directly = i % 2, .kind = i % 3};
        finder_total_of(f, at(i % 5 ? "w/f3" : "w"), &t);
        finder_results_free(finder_list(f, 1 + i % 2, &w, i % 7 ? 20 : SIZE_MAX));
        if (!(i % 10)) finder_results_free(finder_search(f, "file", NULL, 5));
        nap(.0005);
    }
    return NULL;
}

static void test_threads(void) {
    char name[99];
    for (int i = 0; i < 2000; i++) snprintf(name, sizeof name, "w/f%d/g%d/file %d", i % 20, i % 7, i), put(name, i);
    finder *f = finder_new(&(finder_options){.root = at("w"), .store = at("store"), .changed = changed, .context = &told});
    finder_begin(f);
    pthread_t all[8];
    for (int i = 0; i < 8; i++) CHECK(!pthread_create(all + i, NULL, asker, f));
    uint64_t size = 1999 * 1000, files = 2000;
    for (int i = 0; i < 400; i++) {
        snprintf(name, sizeof name, "w/f%d/g%d/file %d", i % 20, i % 7, i);
        char other[99];
        snprintf(other, sizeof other, "w/f%d/more %d", i % 13, i);
        if (i % 4 == 0) CHECK(!unlink(at(name))), size -= (uint64_t)i, files--;
        if (i % 4 == 1) put(other, 1000), size += 1000, files++;
        if (i % 4 == 2) CHECK(!link(at(name), at(other)));
        if (i % 4 == 3) CHECK(!rename(at(name), at(other)));
        snprintf(other, sizeof other, "w/f%d", i % 13);
        finder_touched(f, at(other));
        nap(.004);
    }
    until(f, "w", size, files, 5);
    atomic_store(&done, true);
    for (int i = 0; i < 8; i++) pthread_join(all[i], NULL);
    until(f, "w", size, files, 1);
    finder_free(f);
}

int main(int n, char **a) {
    CHECK(n == 3 && (top = realpath(a[1], NULL)));
    if (!strcmp(a[2], "sizes")) test_sizes(), test_room();
    else if (!strcmp(a[2], "lists")) test_lists();
    else if (!strcmp(a[2], "threads")) test_threads();
    else return puts("not a test"), 1;
    printf("%s: all fine\n", a[2]);
    free(top);
}
