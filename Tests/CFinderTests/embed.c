/* Uses the library as an app would. Works in a folder of its own, given as the first argument. */
#include "finder.h"
#include "patience.h"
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

#define CHECK(what) ((what) ? (void)0 : (printf("line %d: not so: %s\n", __LINE__, #what), exit(1)))

static char *top;
static atomic_int told;

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}
static void nap(double s) { nanosleep(&(struct timespec){(time_t)s, (long)((s - (time_t)s) * 1e9)}, NULL); }
static void changed(void *context) { atomic_fetch_add((atomic_int *)context, 1); }
static const char *at(const char *name) {
    static _Thread_local char all[4][2048];
    static _Thread_local int i;
    i = (i + 1) % 4;
    snprintf(all[i], sizeof *all, "%s%s%s", top, *name ? "/" : "", name);
    return all[i];
}
static void put(const char *name, size_t size) {
    char path[2048];
    snprintf(path, sizeof path, "%s", at(name));
    for (char *p = path + strlen(top) + 1; (p = strchr(p, '/')); p++) *p = 0, mkdir(path, 0755), *p = '/';
    FILE *f = fopen(path, "w");
    CHECK(f);
    for (size_t n = 0; n < size; n++) fputc('x', f);
    fclose(f);
}
/* How many there are, and the first one. */
static size_t found(finder *f, const char *typed, const finder_filter *filter, char *first) {
    finder_results *r = finder_search(f, typed, filter, 100);
    size_t n;
    const finder_hit *hit = finder_results_hits(r, &n);
    if (first) snprintf(first, 2048, "%s", n ? hit->path : "");
    for (size_t i = 0; i < n; i++) {
        CHECK(*hit[i].path == '/' && strlen(hit[i].path) == hit[i].path_len &&
              hit[i].name_start < hit[i].path_len);
        CHECK(hit[i].path[hit[i].name_start - 1] == '/' && !strchr(hit[i].path + hit[i].name_start, '/'));
        CHECK(hit[i].kind >= 1 && hit[i].kind <= 4);
        for (size_t m = 0; m < hit[i].mark_count; m++)
            CHECK(hit[i].marks[m].start < hit[i].marks[m].end && hit[i].marks[m].end <= hit[i].path_len);
    }
    finder_results_free(r);
    return n;
}
/* Waits until there are that many, and says how long it took. */
#define until(f, typed, many, most) until_at(__LINE__, f, typed, many, most)
static double until_at(int line, finder *f, const char *typed, size_t many, double most) {
    double start = now();
    while (found(f, typed, NULL, NULL) != many) {
        if (now() - start > most * PATIENCE) printf("line %d: \"%s\": %zu, not %zu\n", line, typed, found(f, typed, NULL, NULL), many), exit(1);
        nap(.005);
    }
    return now() - start;
}
static int state(finder *f) {
    finder_status s;
    finder_get_status(f, &s);
    return s.state;
}
#define until_state(f, want, most) until_state_at(__LINE__, f, want, most)
static void until_state_at(int line, finder *f, int32_t want, double most) {
    for (double start = now(); state(f) != want; nap(.005))
        if (now() - start > most * PATIENCE) printf("line %d: state %d, not %d\n", line, state(f), want), exit(1);
}
static void *searcher(void *f) {
    const char *typed[] = {"report", "a", "repotr", "'txt", "deep n7", "nothing like it", "", "|", "!a", "\xff\xfe"};
    for (int i = 0; i < 3000; i++) found(f, typed[i % 10], i % 3 ? NULL : &(finder_filter){.kind = FINDER_FILE}, NULL);
    return NULL;
}

int main(int n, char **a) {
    CHECK(n == 2 && (top = realpath(a[1], NULL)));
    char store[2048], first[2048];
    snprintf(store, sizeof store, "%s", at("cache/deep/store"));
    put("world/report 2024.txt", 10);
    put("world/work/Report Final.pdf", 5000);
    put("world/work/notes.md", 3);
    put("world/left out/report secret.txt", 1);
    for (int i = 0; i < 500; i++) {
        char name[64];
        snprintf(name, sizeof name, "world/deep/n%d/thing %d.dat", i % 20, i);
        put(name, i);
    }
    CHECK(!symlink("report 2024.txt", at("world/link to report")));
    CHECK(!utimensat(AT_FDCWD, at("world/deep/n7/thing 7.dat"), (struct timespec[]){{5000, 0}, {5000, 0}}, 0));

    /* Nothing at all. */
    finder_free(NULL), finder_begin(NULL), finder_end(NULL), finder_allow(NULL, 1), finder_opened(NULL, "/a"), finder_forget_opened(NULL);
    finder_touched(NULL, "/a"), finder_results_free(NULL), finder_get_status(NULL, NULL);
    CHECK(!finder_search(NULL, "a", NULL, 1) && !finder_results_hits(NULL, NULL) && !finder_results_more(NULL) && !finder_results_partial(NULL));

    const char *skip[] = {strdup(at("world/left out/")), NULL};
    char *world = strdup(at("world/"));
    finder_options o = {.store = store, .root = world, .skip = skip, .skip_count = 2, .hold_seconds = 1};
    o.changed = changed, o.context = &told;
    finder *f = finder_new(&o);
    CHECK(f && state(f) == FINDER_RESTING && !atomic_load(&told));
    finder_opened(f, NULL), finder_touched(f, NULL), finder_get_status(f, NULL);

    /* The first time. */
    finder_begin(f);
    printf("read after %.0f ms\n", 1e3 * until(f, "report", 3, 5));
    CHECK(atomic_load(&told) > 0);
    until_state(f, FINDER_READY, 5);
    finder_status s;
    finder_get_status(f, &s);
    /* 503 files, 1 link, 22 folders, "left out", and the way there. */
    printf("%zu things, %zu unread\n", (size_t)s.count, (size_t)s.unread);
    CHECK(s.count >= 527 && s.count < 545 && !s.unread && !s.left_out);
    CHECK(found(f, "secret", NULL, NULL) == 0 && found(f, "", NULL, NULL) == 0 && found(f, NULL, NULL, NULL) == 0);
    CHECK(found(f, "repot", NULL, NULL) == 3 && found(f, "wrok", NULL, NULL) >= 1);
    /* The folder itself isn't in it. */
    CHECK(found(f, "world$", NULL, first) == 0);

    /* What a hit says. */
    finder_results *r = finder_search(f, "final report", NULL, 1);
    size_t count;
    const finder_hit *hit = finder_results_hits(r, &count);
    CHECK(count == 1 && !strcmp(hit->path, at("world/work/Report Final.pdf")) && hit->size == 5000);
    CHECK(!strcmp(hit->path + hit->name_start, "Report Final.pdf") && hit->kind == FINDER_FILE);
    CHECK(llabs(hit->modified - time(NULL)) < 60 && hit->mark_count == 2);
    CHECK(hit->marks[0].start == hit->name_start && hit->marks[0].end == hit->name_start + 6);
    finder_results *many = finder_search(f, "thing", NULL, 7);
    CHECK(finder_results_hits(many, &count) && count == 7 && finder_results_more(many) && !finder_results_more(r));
    CHECK(!finder_results_partial(r) && !finder_results_partial(many));
    finder_results_free(many);
    /* Nothing has all of these, and some have all but one. A typo or another folder isn't a word that is missing. */
    struct { const char *typed; bool is; } lacks[] = {{"final report zebra", true}, {"zebra report", true}, {"final repotr", false}, {"work report", false}, {"zebra", false}, {"final report", false}, {"zebra report | thing", true}, {"zebra | 'report final", false}};
    for (size_t i = 0; i < sizeof lacks / sizeof *lacks; i++) {
        many = finder_search(f, lacks[i].typed, NULL, 7);
        finder_results_hits(many, &count);
        if (finder_results_partial(many) != lacks[i].is || (lacks[i].is && !count)) printf("%s: %d, %zu found\n", lacks[i].typed, finder_results_partial(many), count);
        CHECK(finder_results_partial(many) == lacks[i].is && (count || !lacks[i].is));
        finder_results_free(many);
    }

    /* What to leave out. */
    finder_filter w = {.kind = FINDER_LINK};
    CHECK(found(f, "report", &w, first) == 1 && !strcmp(first, at("world/link to report")));
    w = (finder_filter){.min_size = 1000};
    CHECK(found(f, "report", &w, first) == 1 && !strcmp(first, at("world/work/Report Final.pdf")));
    w = (finder_filter){.below = at("world/work/")};
    CHECK(found(f, "report", &w, NULL) == 1 && found(f, "work$", &w, NULL) == 0);
    w.below = at("world/deep/n7");
    CHECK(found(f, "thing", &w, NULL) == 25 && found(f, "thing", &w, NULL) == 25);
    w.below = at("world/not there");
    CHECK(found(f, "report", &w, NULL) == 0);
    w = (finder_filter){.unchanged_since = 1000};
    CHECK(found(f, "report", &w, NULL) == 0);
    w = (finder_filter){.unchanged_since = 5001};
    CHECK(found(f, "thing", &w, first) == 1 && !strcmp(first, at("world/deep/n7/thing 7.dat")));
    w.changed_since = 5000;
    CHECK(found(f, "thing", &w, NULL) == 1);
    w.changed_since = 5001, w.unchanged_since = 6000;
    CHECK(found(f, "thing", &w, NULL) == 0);
    w = (finder_filter){.min_size = 6, .smaller_than = 9};
    CHECK(found(f, "thing", &w, NULL) == 3);
    w.changed_since = 5001;
    CHECK(found(f, "thing", &w, NULL) == 2);
    /* No folders and no links, though they have no size. */
    w = (finder_filter){.smaller_than = 1};
    CHECK(found(f, "n19", &w, NULL) == 0 && found(f, "link to report", &w, NULL) == 0);
    CHECK(found(f, "thing 0", &w, first) == 1 && !strcmp(first, at("world/deep/n0/thing 0.dat")));
    w = (finder_filter){.kind = FINDER_FOLDER};
    CHECK(found(f, "n19", &w, first) == 1 && !strcmp(first, at("world/deep/n19")));

    /* What changes. */
    put("world/work/brandnew.txt", 1);
    finder_touched(f, at("world/work"));
    printf("new and told: %.0f ms\n", 1e3 * until(f, "brandnew", 1, 1));
    put("world/a new one/with more/elsewhere.txt", 1);
    printf("new and not told: %.0f ms\n", 1e3 * until(f, "elsewhere", 1, 20));
    CHECK(!rename(at("world/work"), at("world/play")));
    finder_touched(f, at("world"));
    until(f, "play brandnew", 1, 1), until(f, "work", 0, 1);
    CHECK(!remove(at("world/play/brandnew.txt")));
    finder_touched(f, at("world/play/"));
    until(f, "brandnew", 0, 1);
    /* Results from before are as they were. */
    CHECK(finder_results_hits(r, &count) == hit && !strcmp(hit->path, at("world/work/Report Final.pdf")));

    /* What was opened comes first. */
    found(f, "thing", NULL, first);
    CHECK(strcmp(first, at("world/deep/n13/thing 333.dat")));
    for (int i = 0; i < 5; i++) finder_opened(f, at("world/deep/n13/thing 333.dat"));
    for (double start = now(); found(f, "thing", NULL, first), strcmp(first, at("world/deep/n13/thing 333.dat")); nap(.01))
        CHECK(now() - start < 2 * PATIENCE);

    /* Nobody searches any more. */
    finder_end(f);
    until_state(f, FINDER_RESTING, 4);
    CHECK(!strcmp(hit->path, at("world/work/Report Final.pdf")));
    finder_results_free(r);
    put("world/while resting.txt", 1);
    int before = atomic_load(&told);
    nap(.3);
    CHECK(atomic_load(&told) == before);

    /* Again, from the disk. Once it says that it's ready, all is there. */
    finder_begin(f), finder_begin(f), finder_end(f);
    double begun = now();
    while (state(f) != FINDER_READY) CHECK(now() - begun < 1 * PATIENCE);
    CHECK(found(f, "report", NULL, NULL) == 3);
    printf("loaded after %.1f ms\n", 1e3 * (now() - begun));
    until(f, "while resting", 1, 2);
    CHECK(found(f, "thing", NULL, first) && !strcmp(first, at("world/deep/n13/thing 333.dat")));
    /* All of it is forgotten, also on the disk. */
    char opened[2100];
    snprintf(opened, sizeof opened, "%s/opened", store);
    CHECK(!access(opened, F_OK) && finder_forget_opened(f) && access(opened, F_OK));
    for (double start = now(); found(f, "thing", NULL, first), !strcmp(first, at("world/deep/n13/thing 333.dat")); nap(.01))
        CHECK(now() - start < 2 * PATIENCE);
    finder_free(f);
    f = finder_new(&o), finder_begin(f);
    until_state(f, FINDER_READY, 4);
    CHECK(found(f, "thing", NULL, first) && strcmp(first, at("world/deep/n13/thing 333.dat")));
    finder_free(f);

    /* Another one that takes over, after the list was damaged. */
    char list[2100];
    snprintf(list, sizeof list, "%s/list", store);
    CHECK(!truncate(list, 700));
    f = finder_new(&o);
    CHECK(found(f, "report", NULL, NULL) == 0);
    until(f, "report", 3, 5), until(f, "while resting", 1, 2);
    finder_free(f);
    int fd = open(list, O_WRONLY);
    for (off_t i = 40; i < 20000; i += 97) CHECK(pwrite(fd, "\xff\x01\x80", 3, i) == 3);
    close(fd);
    f = finder_new(&o);
    until(f, "report", 3, 5);
    finder_free(f);
    /* With something else to leave out, the old list won't do. */
    o.skip_count = 0;
    f = finder_new(&o);
    until(f, "secret", 1, 5);
    finder_free(f);

    /* A folder that isn't there yet, and nothing saved. */
    f = finder_new(&(finder_options){.root = at("later"), .hold_seconds = 5});
    finder_begin(f);
    until_state(f, FINDER_FAILED, 5);
    put("later/here now.txt", 1);
    until(f, "here now", 1, 5);
    finder_free(f);

    f = finder_new(&(finder_options){.root = at("later/here now.txt")});
    finder_begin(f);
    until_state(f, FINDER_FAILED, 5);
    finder_free(f);

    /* Only whole paths say where. */
    CHECK(!finder_new(&(finder_options){.root = "world"}) && !finder_new(&(finder_options){.skip = (const char *[]){"a"}, .skip_count = 1}));

    /* What isn't a file is no list, and nobody waits for it. */
    CHECK(!mkdir(at("cache/odd"), 0755) && !mkfifo(at("cache/odd/opened"), 0644) && !mkfifo(at("cache/odd/list"), 0644));
    f = finder_new(&(finder_options){.root = at("later"), .store = at("cache/odd")});
    finder_begin(f);
    until(f, "here now", 1, 5);
    /* Above the folder there is nothing else, and all of it is below. */
    CHECK(found(f, "here now", &(finder_filter){.below = "/"}, NULL) == 1);
    finder_free(f);

    /* One end too many. */
    f = finder_new(&(finder_options){.root = at("later")});
    finder_end(f), nap(.2);
    CHECK(state(f) == FINDER_RESTING);
    finder_free(f);

    /* The disk is taken away while someone searches, and comes back. */
    char *disk = strdup(at("disk")), *away = strdup(at("away"));
    snprintf(store, sizeof store, "%s", at("cache/disk"));
    o = (finder_options){.root = disk, .store = store, .hold_seconds = 5, .changed = changed, .context = &told};
    put("disk/photos/beach.jpg", 5), put("disk/swap/inner/old one.txt", 5), put("other/photos/hills.jpg", 5);
    CHECK(!symlink("photos", at("disk/link")));
    f = finder_new(&o);
    finder_begin(f);
    until(f, "beach", 1, 5), until_state(f, FINDER_READY, 5);
    CHECK(!rename(disk, away));
    found(f, "beach$", NULL, NULL);
    until_state(f, FINDER_FAILED, 5);
    CHECK(found(f, "beach", NULL, NULL) == 0);
    before = atomic_load(&told);
    nap(.5);
    CHECK(atomic_load(&told) == before && !rename(away, disk));
    printf("back after %.0f ms\n", 1e3 * until(f, "beach", 1, 5));
    /* Another one in its place. */
    CHECK(!rename(disk, away) && !rename(at("other"), disk));
    until(f, "hills", 1, 5), until(f, "beach", 0, 1);
    finder_free(f);
    CHECK(!rename(disk, at("other")));
    /* It isn't there from the start, but it was the last time. */
    f = finder_new(&o);
    finder_begin(f);
    until_state(f, FINDER_FAILED, 5);
    CHECK(found(f, "hills", NULL, NULL) == 0 && !rename(away, disk));
    until(f, "beach", 1, 5), until(f, "hills", 0, 1);

    /* By a link. */
    w = (finder_filter){.below = at("disk/link")};
    CHECK(found(f, "beach", &w, first) == 1 && !strcmp(first, at("disk/photos/beach.jpg")));
    w.below = "disk/photos";
    CHECK(found(f, "beach", &w, NULL) == 0);
    put("disk/photos/lake.jpg", 5);
    finder_touched(f, at("disk/link"));
    CHECK(until(f, "lake", 1, 1.5) < 1.5);
    CHECK(!symlink("photos", at("disk/shortcut")));
    until(f, "shortcut", 1, 4), nap(3.2);
    put("disk/photos/lake.jpg", 9000), finder_touched(f, at("disk/shortcut"));
    double told = now();
    for (w = (finder_filter){.min_size = 9000}; !found(f, "lake", &w, NULL); nap(.02)) CHECK(now() - told < 1.5 * PATIENCE);
    /* Nothing else is there that is only called much the same. */
    w = (finder_filter){.below = at("disk/ph\303\266tos")};
    CHECK(found(f, "lake", &w, NULL) == 0);
    /* What may not be read any more isn't found any more. Whoever runs this as root may read all. */
    if (geteuid()) {
        CHECK(!mkdir(at("shut"), 0));
        finder *g = finder_new(&(finder_options){.root = at("shut"), .hold_seconds = 5});
        finder_begin(g);
        until_state(g, FINDER_FAILED, 5);
        CHECK(!chmod(at("shut"), 0755));
        until_state(g, FINDER_READY, 5);
        finder_free(g);
        CHECK(!chmod(at("disk/photos"), 0));
        until(f, "lake", 0, 5);
        CHECK(!chmod(at("disk/photos"), 0755));
        until(f, "lake", 1, 5);
    }

    /* What is in a file changes, and nothing else tells of it. */
    put("disk/photos/beach.jpg", 5000);
    w = (finder_filter){.min_size = 5000};
    printf("another size after ");
    double since = now();
    for (; !found(f, "beach", &w, NULL); nap(.02)) CHECK(now() - since < 6 * PATIENCE), found(f, now() - since > 1 ? "beach" : "each", NULL, NULL);
    printf("%.0f ms\n", 1e3 * (now() - since));

    /* The same is searched for again and again, and nothing else is. */
    nap(1.2);
    put("disk/photos/beach.jpg", 7000), since = now();
    for (uint64_t size = 0; size != 7000; nap(.1)) {
        CHECK(now() - since < 8 * PATIENCE);
        r = finder_search(f, "beach", NULL, 9);
        if ((hit = finder_results_hits(r, &count)), count) size = hit->size;
        finder_results_free(r);
    }

    /* A folder takes the place of another one that is as old. */
    put("made/inner/new one.txt", 5);
    struct stat inner;
    CHECK(!stat(at("disk/swap/inner"), &inner));
    struct timespec both[2] = {{inner.st_mtime, 0}, {inner.st_mtime, 0}};
    CHECK(!utimensat(AT_FDCWD, at("made/inner"), both, 0) && !utimensat(AT_FDCWD, at("disk/swap/inner"), both, 0));
    nap(3.2), found(f, "one", NULL, NULL), nap(2.2);
    CHECK(!rename(at("disk/swap"), at("swapped")) && !rename(at("made"), at("disk/swap")));
    finder_touched(f, disk);
    until(f, "new one", 1, 3), until(f, "'old", 0, 1);

    /* Nobody waits for it any more. */
    int32_t stop = 0;
    finder_stop(NULL), finder_stop(&stop);
    CHECK(stop == 1 && found(f, "beach", &(finder_filter){.stop = &stop}, NULL) == 0);
    finder_free(f);

    /* Deeper than any path goes, which is 1024 bytes on a Mac and 4096 on Linux. */
    char deep[201];
    memset(deep, 'd', 200), deep[200] = 0;
    int in = open(disk, O_RDONLY | O_DIRECTORY);
    for (int i = 0; i < 25; i++) {
        CHECK(in >= 0 && !mkdirat(in, deep, 0755));
        int next = openat(in, deep, O_RDONLY | O_DIRECTORY);
        close(in), in = next;
        if (i == 2 || i == 24) close(openat(in, "far down.txt", O_CREAT | O_WRONLY, 0644));
    }
    close(in);
    f = finder_new(&o);
    finder_begin(f);
    until(f, "far down", 1, 5), until_state(f, FINDER_READY, 5);
    CHECK(found(f, "far down", NULL, NULL) == 1);
    finder_free(f), free(disk), free(away);

    /* From many threads, while things change. */
    f = finder_new(&(finder_options){.root = at("world"), .changed = changed, .context = &told});
    finder_begin(f);
    pthread_t all[8];
    for (int i = 0; i < 8; i++) CHECK(!pthread_create(all + i, NULL, searcher, f));
    for (int i = 0; i < 100; i++) {
        char name[64];
        snprintf(name, sizeof name, "world/busy/report %d.txt", i);
        put(name, 1);
        finder_touched(f, at(i % 2 ? "world/busy" : "world"));
        finder_opened(f, at(name));
        nap(.003);
    }
    for (int i = 0; i < 8; i++) pthread_join(all[i], NULL);
    until(f, "busy report .txt", 100, 5);
    finder_free(f);

    /* Freed at any moment. */
    for (int i = 0; i < 40; i++) {
        f = finder_new(&(finder_options){.root = i % 2 ? "/usr" : at("world"), .store = i % 4 ? NULL : store});
        finder_begin(f);
        nap(i * .002);
        double start = now();
        finder_free(f);
        CHECK(now() - start < 1 * PATIENCE);
    }
    free((char *)skip[0]), free(world), free(top);
    puts("all fine");
}
