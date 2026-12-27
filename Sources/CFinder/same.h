/* Files that are the same. First those that are as large, then those that start the same, and then all that is in them is
 * read side by side and compared: a hash only ever tells files apart, never that they are the same. */
#ifndef FINDER_SAME_H
#define FINDER_SAME_H

#include "read.h"
#include "search.h"

enum {
    /* How much of the start is looked at first, and how much is compared at once. */
    SMALL_PART = 4 << 10,
    LARGE_PART = 1 << 20,
    /* So many are looked up at once by one thread. */
    MANY_AT_ONCE = 512
};

typedef struct {
    uint64_t size, inode, hash;
    /* When anything about it changed last, in nanoseconds. */
    int64_t changed;
    uint32_t id;
    /* It can't be compared. */
    bool out;
} alike;

/* Files from there on that are the same up to this place. */
typedef struct {
    size_t first, n;
    uint64_t from;
} bunch;

struct finder_duplicates {
    arena in;
    MANY(finder_group) groups;
    uint64_t skipped;
};

typedef struct {
    const view *v;
    only only;
    const int32_t *stop;
    void (*progress)(void *, uint64_t, uint64_t);
    void *context;
    alike *all;
    bunch *bunches;
    uint64_t to_do;
    _Atomic uint64_t done, skipped;
    _Atomic double told;
    /* `found` belongs to who has it, and `progress` is called by nobody else. */
    pthread_mutex_t lock;
    finder_duplicates *found;
    part_of *each;
} same_work;

static bool is_over(const same_work *w) { return is_stopped(&(effort){.stop = w->stop}); }

static void get_on(same_work *w, uint64_t bytes) {
    uint64_t done = atomic_fetch_add(&w->done, bytes) + bytes;
    if (!w->progress || (done < w->to_do && now() - w->told < .1) || pthread_mutex_trylock(&w->lock)) return;
    w->told = now();
    w->progress(w->context, atomic_load(&w->done), w->to_do);
    pthread_mutex_unlock(&w->lock);
}

/* On this thread, macOS gives an error instead of fetching what is only in the cloud. Says how it was before. */
#ifdef __APPLE__
static int fetching(int how) {
    int was = getiopolicy_np(IOPOL_TYPE_VFS_MATERIALIZE_DATALESS_FILES, IOPOL_SCOPE_THREAD);
    setiopolicy_np(IOPOL_TYPE_VFS_MATERIALIZE_DATALESS_FILES, IOPOL_SCOPE_THREAD, how);
    return was;
}
enum { NEVER = IOPOL_MATERIALIZE_DATALESS_FILES_OFF };
#else
static int fetching(int how) { return how; }
enum { NEVER };
#endif

static void without_fetching(void *of, size_t part) {
    same_work *w = of;
    fetching(NEVER), w->each(w, part);
}

static void share_same(same_work *w, size_t parts, part_of *each) { w->each = each, share(parts, readers(), without_fetching, w); }

static void take_facts(alike *to, const struct stat *is) {
#ifdef __APPLE__
    enum { ONLY_IN_THE_CLOUD = 0x40000000 };
    to->changed = is->st_ctimespec.tv_sec * 1000000000ll + is->st_ctimespec.tv_nsec;
    to->out = is->st_flags & ONLY_IN_THE_CLOUD;
#else
    to->changed = is->st_ctim.tv_sec * 1000000000ll + is->st_ctim.tv_nsec;
#endif
    to->size = (uint64_t)is->st_size, to->inode = is->st_ino ^ mixed((uint64_t)is->st_dev);
    to->out = to->out || !S_ISREG(is->st_mode);
}

/* What these are now. The list may not know that they were written to. */
static void look_up_part(void *of, size_t part) {
    same_work *w = of;
    arena a = {0};
    /* Only where it is and what it is can be told from the list. */
    only o = w->only, where = {.below = o.below, .kind = o.kind, .directly = o.directly};
    for (size_t i = part * MANY_AT_ONCE, end = min_of(i + MANY_AT_ONCE, w->v->n); i < end && !is_over(w); i++) {
        struct stat is;
        alike *to = w->all + i;
        *to = (alike){.id = (uint32_t)i, .out = true};
        if (w->v->list->kinds[i] != PLAIN_FILE || !allows(&where, w->v, to->id) || lstat(path_of(&a, w->v->list, to->id).at, &is)) continue;
        to->out = false, take_facts(to, &is);
        to->out = to->size < o.min_size || (o.smaller_than && to->size >= o.smaller_than) || (o.since && is.st_mtime < o.since) ||
                  (o.before && is.st_mtime >= o.before) || to->out;
    }
    drop(&a);
}

/* Reads a part of a file. False if it isn't the same file any more, or can't be read. */
static bool read_part(same_work *w, alike *file, uint64_t from, char *to, size_t n) {
    arena a = {0};
    int is_open = open(path_of(&a, w->v->list, file->id).at, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    drop(&a);
    bool fine = is_open >= 0;
    /* Before it is read, too: what is only in the cloud by now would be fetched. */
    for (int i = 0; i < 2 && fine; i++) {
        struct stat is;
        alike now = {0};
        fine = !fstat(is_open, &is);
        if (fine) take_facts(&now, &is);
        fine = fine && !now.out && now.inode == file->inode && now.size == file->size && now.changed == file->changed;
        for (size_t got = 0; !i && fine && got < n;) {
            ssize_t more = pread(is_open, to + got, n - got, (off_t)(from + got));
            if (more < 0 && errno == EINTR) continue;
            fine = more > 0, got += fine ? (size_t)more : 0;
        }
    }
    if (is_open >= 0) close(is_open);
    if (!fine) file->out = true, atomic_fetch_add(&w->skipped, 1);
    return fine;
}

static void hash_part(void *of, size_t i) {
    same_work *w = of;
    alike *file = w->all + i;
    char start[SMALL_PART];
    size_t n = (size_t)min_of(file->size, SMALL_PART);
    if (is_over(w)) return;
    if (read_part(w, file, 0, start, n)) file->hash = hash_of(start, n), get_on(w, SMALL_PART);
    else get_on(w, SMALL_PART + file->size);
}

static int by_size(const void *a, const void *b) {
    const alike *x = a, *y = b;
    if (x->out != y->out) return x->out - y->out;
    if (x->size != y->size) return x->size < y->size ? 1 : -1;
    if (x->hash != y->hash) return x->hash < y->hash ? 1 : -1;
    return x->inode != y->inode ? (x->inode < y->inode ? 1 : -1) : (x->id > y->id) - (x->id < y->id);
}

/* ---- What goes free ---- */

typedef struct {
    /* Clones share it. 0 if that isn't known. */
    uint64_t stream;
    /* What goes free if only this one is deleted. */
    uint64_t alone;
    /* How many share all of it, here or elsewhere. 0 if that isn't known. */
    uint32_t clones;
} space;

static space space_of(const char *path, uint64_t size) {
    struct stat is;
    if (lstat(path, &is) || is.st_nlink > 1) return (space){0};
#ifdef __APPLE__
    /* As in <sys/attr.h>, but not in older ones. */
    enum { HOW_MANY_CLONES = 0x1000 };
    struct attrlist want = {.bitmapcount = ATTR_BIT_MAP_COUNT, .commonattr = ATTR_CMN_RETURNED_ATTRS,
                            .forkattr = ATTR_CMNEXT_PRIVATESIZE | ATTR_CMNEXT_CLONEID | HOW_MANY_CLONES};
    struct __attribute__((packed, aligned(4))) {
        uint32_t size;
        attribute_set_t has;
        off_t alone;
        uint64_t stream;
        uint32_t clones;
    } got = {0};
    unsigned how = FSOPT_NOFOLLOW | FSOPT_ATTR_CMN_EXTENDED | FSOPT_PACK_INVAL_ATTRS;
    if (getattrlist(path, &want, &got, sizeof got, how)) {
        want.forkattr &= ~(attrgroup_t)HOW_MANY_CLONES;
        if (getattrlist(path, &want, &got, sizeof got, how)) got.has.forkattr = 0;
    }
    /* Other disks than those of a Mac have no clones. */
    if (got.has.forkattr & ATTR_CMNEXT_PRIVATESIZE)
        return (space){got.has.forkattr & ATTR_CMNEXT_CLONEID ? got.stream ^ mixed((uint64_t)is.st_dev) : 0, min_of(size, (uint64_t)got.alone),
                       got.has.forkattr & HOW_MANY_CLONES ? got.clones : 0};
#endif
    return (space){0, size, 1};
}

static int by_stream(const void *a, const void *b) {
    const space *x = a, *y = b;
    return (x->stream > y->stream) - (x->stream < y->stream);
}

/* At least this goes free when all but one of them are deleted, whichever stays. */
static uint64_t room_of(const char *const *paths, size_t n, uint64_t size) {
    space *all = must(malloc(n * sizeof *all));
    uint64_t sum = 0, most = 0;
    for (size_t i = 0; i < n; i++) all[i] = space_of(paths[i], size);
    qsort(all, n, sizeof *all, by_stream);
    for (size_t from = 0, to; from < n; from = to) {
        for (to = from + 1; to < n && all[from].stream && all[to].stream == all[from].stream;) to++;
        /* Clones only free anything once the last one goes, and it may be somewhere else. */
        uint64_t gone = to - from == 1 ? all[from].alone : all[from].clones == to - from ? size : 0;
        sum += gone, most = max_of(most, gone);
    }
    free(all);
    return sum - most;
}

static int by_path(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }

static void add_same(same_work *w, const bunch *b) {
    pthread_mutex_lock(&w->lock);
    arena *a = &w->found->in;
    const char **paths = TAKE(a, const char *, b->n);
    uint64_t size = w->all[b->first].size;
    for (size_t i = 0; i < b->n; i++) paths[i] = path_of(a, w->v->list, w->all[b->first + i].id).at;
    qsort(paths, b->n, sizeof *paths, by_path);
    pthread_mutex_unlock(&w->lock);
    uint64_t room = room_of(paths, b->n, size);
    pthread_mutex_lock(&w->lock);
    ADD(a, &w->found->groups, (finder_group){size, b->n, paths, room});
    pthread_mutex_unlock(&w->lock);
}

/* Compares all that is in these. Those that aren't like the first one go on among themselves. */
static void compare_part(void *of, size_t i) {
    same_work *w = of;
    arena a = {0};
    MANY(bunch) todo = {0};
    char *first = pages(2 * LARGE_PART), *other = first + LARGE_PART;
    ADD(&a, &todo, w->bunches[i]);
    while (todo.n) {
        bunch b = todo.at[--todo.n];
        alike *all = w->all + b.first;
        uint64_t size = all->size;
        while (b.n > 1 && b.from < size && !is_over(w)) {
            size_t n = (size_t)min_of(size - b.from, LARGE_PART), same = 1, end = b.n;
            if (!read_part(w, all, b.from, first, n)) {
                get_on(w, size - b.from);
                all[0] = all[--b.n];
                continue;
            }
            get_on(w, n);
            /* Those that are the same come first, and then the others, with a hash of what they are here. */
            for (size_t k = 1; k < end && !is_over(w);) {
                bool fine = read_part(w, all + k, b.from, other, n);
                if (fine && !memcmp(first, other, n)) {
                    alike it = all[k];
                    all[k++] = all[same], all[same++] = it;
                    get_on(w, n);
                } else if (fine) all[k].hash = hash_of(other, n), k++;
                else get_on(w, size - b.from), all[k] = all[--end];
            }
            if (is_over(w)) break;
            if (end - same > 1) qsort(all + same, end - same, sizeof *all, by_size);
            for (size_t from = same, to; from < end; from = to) {
                for (to = from + 1; to < end && all[to].hash == all[from].hash;) to++;
                if (to - from > 1) ADD(&a, &todo, (bunch){b.first + from, to - from, b.from});
                else get_on(w, size - b.from);
            }
            b.n = same, b.from += n;
        }
        if (is_over(w)) break;
        if (b.n > 1) add_same(w, &b);
        else if (b.n) get_on(w, size - b.from);
    }
    munmap(first, 2 * LARGE_PART), drop(&a);
}

static int by_room(const void *a, const void *b) {
    const finder_group *x = a, *y = b;
    return x->room != y->room ? (x->room < y->room ? 1 : -1) : strcmp(*x->paths, *y->paths);
}

static size_t end_of_alike(const alike *all, size_t n, size_t from) {
    size_t to = from + 1;
    while (to < n && all[to].size == all[from].size && all[to].hash == all[from].hash && all[to].out == all[from].out) to++;
    return to;
}

/* Of those that are in order, keeps the files that are as large as others. */
static size_t keep_alike(alike *all, size_t n) {
    size_t kept = 0;
    for (size_t from = 0, to; from < n; from = to) {
        to = end_of_alike(all, n, from);
        if (to - from > 1) memmove(all + kept, all + from, (to - from) * sizeof *all), kept += to - from;
    }
    return kept;
}

/* Of each file with several names only the first one stays. They are in order. */
static size_t one_name_each(const view *v, alike *all, size_t n) {
    size_t kept = 0;
    arena a = {0};
    for (size_t i = 0; i < n; i++) {
        if (!kept || all[kept - 1].inode != all[i].inode || all[kept - 1].size != all[i].size) all[kept++] = all[i];
        else if (strcmp(path_of(&a, v->list, all[i].id).at, path_of(&a, v->list, all[kept - 1].id).at) < 0) all[kept - 1] = all[i];
    }
    drop(&a);
    return kept;
}

/* NULL if it was stopped. */
static finder_duplicates *find_same(const view *v, only o, const int32_t *stop, void (*progress)(void *, uint64_t, uint64_t), void *context) {
    same_work w = {.v = v, .only = o, .stop = stop, .progress = progress, .context = context};
    size_t n = 0, bunches = 0, room = v->n * sizeof(alike) + 1;
    int was = fetching(NEVER);
    w.all = pages(room), w.found = must(calloc(1, sizeof *w.found));
    pthread_mutex_init(&w.lock, NULL);
    share_same(&w, (v->n + MANY_AT_ONCE - 1) / MANY_AT_ONCE, look_up_part);
    for (size_t i = 0; i < v->n && !is_over(&w); i++)
        if (!w.all[i].out) w.all[n++] = w.all[i];
    if (n) qsort(w.all, n, sizeof *w.all, by_size);
    n = one_name_each(v, w.all, keep_alike(w.all, n)), n = keep_alike(w.all, n);
    for (size_t i = 0; i < n; i++) w.to_do += SMALL_PART + w.all[i].size;
    get_on(&w, 0);
    share_same(&w, n, hash_part);
    if (!is_over(&w)) {
        uint64_t left = 0;
        if (n) qsort(w.all, n, sizeof *w.all, by_size);
        w.bunches = must(malloc((n / 2 + 1) * sizeof *w.bunches));
        for (size_t from = 0, to; from < n; from = to) {
            to = end_of_alike(w.all, n, from);
            if (to - from < 2 || w.all[from].out) continue;
            w.bunches[bunches++] = (bunch){from, to - from, 0};
            left += (to - from) * w.all[from].size;
        }
        get_on(&w, w.to_do - w.done - left);
        share_same(&w, bunches, compare_part);
        free(w.bunches);
        get_on(&w, 0);
    }
    munmap(w.all, room), pthread_mutex_destroy(&w.lock), fetching(was);
    if (is_over(&w)) {
        drop(&w.found->in), free(w.found);
        return NULL;
    }
    w.found->skipped = w.skipped;
    if (w.found->groups.n) qsort(w.found->groups.at, w.found->groups.n, sizeof(finder_group), by_room);
    return w.found;
}

#endif
