/* The paths. A tree: each thing has a name and the folder it is in, so that the thousands of files in a folder don't
 * each repeat where that is. Each different name is there once, as many files are called the same.
 *
 * Whoever adds to a list is the only one who does. Meanwhile, others may read whatever was there when they got to know
 * `n`: nothing moves, and only sizes, times and what is gone change, the last of which they have as it was then. For that, a list takes far more addresses than it
 * will ever need, and memory only for what is in it. */
#ifndef FINDER_LIST_H
#define FINDER_LIST_H

#include "core.h"

typedef enum { FOLDER, PLAIN_FILE, LINK, OTHER } kind;

typedef struct {
    kind kind;
    /* Of a folder, what tells it from another one that takes its place: see `folder_number`. */
    uint64_t size;
    /* In seconds since 1970, or 0 if it isn't known. */
    int64_t modified;
    /* How much of a file's length takes no room on the disk, see `holes_in`. Nearly always 0. */
    uint64_t holes;
} facts;

/* A disk image may be mostly empty, a disk may pack a file, and a Mac may have it in the cloud only. */
static inline uint64_t holes_in(uint64_t length, uint64_t room) { return room < length ? length - room : 0; }

typedef struct {
    /* A folder comes before what is in it. */
    uint32_t folder, name;
} spot;

/* A path that is any longer can't be opened, so nothing down there is in a list. */
enum { LONGEST_PATH = MAC ? 1024 : 4096 };

/* A Mac counts all changes on its own disk, and keeps notes of them. Which change was the last one, and of which notes.
 * All zeros: there are none. */
typedef struct {
    uint64_t change, notes;
} moment;
enum { MOST_THINGS = 1 << 28, MOST_BIG = 1 << 25, STEP = 1 << 20 };
/* Numbers from this one on are places in `big`. */
#define BIG 0xF0000000u

/* A file that has other names, too, and what tells which ones those are. 0 if it has none any more. */
typedef struct {
    _Atomic uint64_t inode;
    uint32_t id, unused;
} linked;

enum { SPOTS, KINDS, SIZES, TIMES, HOLES, BIGS, GONE, FIRST, TEXT, UNREAD, LINKED, FIELDS };
static const size_t ROOM[FIELDS] = {
    [SPOTS] = sizeof(spot) * MOST_THINGS, [KINDS] = MOST_THINGS,        [SIZES] = 4ull * MOST_THINGS,
    [TIMES] = 4ull * MOST_THINGS,         [HOLES] = 4ull * MOST_THINGS, [BIGS] = 8ull * MOST_BIG,
    [GONE] = MOST_THINGS / 8,
    [FIRST] = 4ull * MOST_THINGS,         [TEXT] = (size_t)UINT32_MAX + 1, [UNREAD] = MOST_THINGS / 8 + STEP,
    [LINKED] = sizeof(linked) * MOST_THINGS};

typedef struct {
    atomic_int users;
    /* How many things and names there are. */
    _Atomic uint32_t n, names;
    uint32_t bigs;
    _Atomic uint32_t gone_n;
    spot *spots;
    uint8_t *kinds;
    _Atomic uint32_t *sizes, *times;
    /* Only written where there are any, so it takes hardly any memory. */
    _Atomic uint32_t *holes;
    uint64_t *big;
    /* A bit for each that isn't there any more. */
    _Atomic uint64_t *gone;
    /* A bit for each folder of which it isn't known what is in it. The first one is for the folder everything is in. */
    _Atomic uint64_t *unread;
    linked *linked;
    _Atomic uint32_t linked_n;
    /* Where each name starts. All have a zero after them. */
    uint32_t *first;
    char *text;
    void *fields[FIELDS];
    size_t ready[FIELDS];
    /* Where each name may be found: its number + 1, and a few bits of its hash to tell most of the others apart. */
    uint32_t *names_by_hash, hash_room;
} list;

/* Sees to it that so many bytes can be used. */
static void *get_ready(list *l, int field, size_t bytes) {
    if (bytes > l->ready[field]) {
        size_t to = min_of((bytes + STEP - 1) & ~(size_t)(STEP - 1), ROOM[field]);
        if (mprotect((char *)l->fields[field] + l->ready[field], to - l->ready[field], PROT_READ | PROT_WRITE)) abort();
        l->ready[field] = to;
    }
    return l->fields[field];
}

static list *new_list(void) {
    list *l = must(calloc(1, sizeof *l));
    l->users = 1;
    int flags = MAP_PRIVATE | MAP_ANONYMOUS;
#ifdef MAP_NORESERVE
    flags |= MAP_NORESERVE;
#endif
    for (int i = 0; i < FIELDS; i++) {
        l->fields[i] = mmap(NULL, ROOM[i], PROT_NONE, flags, -1, 0);
        if (l->fields[i] == MAP_FAILED) abort();
    }
    l->spots = l->fields[SPOTS], l->kinds = l->fields[KINDS], l->sizes = l->fields[SIZES], l->times = l->fields[TIMES];
    l->holes = l->fields[HOLES], l->big = l->fields[BIGS], l->gone = l->fields[GONE], l->first = l->fields[FIRST], l->text = l->fields[TEXT];
    l->unread = get_ready(l, UNREAD, 8), l->linked = l->fields[LINKED];
    *(uint32_t *)get_ready(l, FIRST, 4) = 0;
    return l;
}

static void forget_hashes(list *l) {
    if (l->names_by_hash) munmap(l->names_by_hash, l->hash_room * 4ull);
    l->names_by_hash = NULL, l->hash_room = 0;
}

static void let_go_of_list(list *l) {
    if (!l || atomic_fetch_sub(&l->users, 1) > 1) return;
    forget_hashes(l);
    for (int i = 0; i < FIELDS; i++) munmap(l->fields[i], ROOM[i]);
    free(l);
}

static inline uint32_t how_many(const list *l) { return atomic_load_explicit(&l->n, memory_order_acquire); }
static inline uint32_t living(const list *l) { return how_many(l) - atomic_load(&l->gone_n); }

static inline str name_number(const list *l, uint32_t n) {
    return (str){l->text + l->first[n], l->first[n + 1] - l->first[n] - 1};
}
static inline str name_of(const list *l, uint32_t id) { return name_number(l, l->spots[id].name); }

static inline bool is_gone(const list *l, uint32_t id) {
    return atomic_load_explicit(&l->gone[id / 64], memory_order_relaxed) >> (id % 64) & 1;
}
static inline bool is_unread(const list *l, uint32_t id) {
    return atomic_load_explicit(&l->unread[(id + 1) / 64], memory_order_relaxed) >> ((id + 1) % 64) & 1;
}
static void set_unread(list *l, uint32_t id, bool is) {
    uint64_t bit = 1ull << ((id + 1) % 64);
    if (is) atomic_fetch_or_explicit(&l->unread[(id + 1) / 64], bit, memory_order_relaxed);
    else atomic_fetch_and_explicit(&l->unread[(id + 1) / 64], ~bit, memory_order_relaxed);
}
/* As it is in `facts`. */
static inline uint64_t noted_size(const list *l, uint32_t id) {
    uint32_t n = atomic_load_explicit(&l->sizes[id], memory_order_acquire);
    return n < BIG ? n : l->big[n - BIG];
}
static inline uint64_t size_of(const list *l, uint32_t id) { return l->kinds[id] == FOLDER ? 0 : noted_size(l, id); }
static inline uint64_t holes(const list *l, uint32_t id) {
    uint32_t n = atomic_load_explicit(&l->holes[id], memory_order_acquire);
    return n < BIG ? n : l->big[n - BIG];
}
static inline int64_t modified(const list *l, uint32_t id) {
    uint32_t n = atomic_load_explicit(&l->times[id], memory_order_acquire);
    return n < BIG ? n : (int64_t)l->big[n - BIG];
}

static inline facts facts_of(const list *l, uint32_t id) { return (facts){l->kinds[id], noted_size(l, id), modified(l, id), holes(l, id)}; }

/* Where the name with this hash is, or where it would be. */
static uint32_t hash_place(const list *l, str name, uint64_t hash) {
    uint32_t i = (uint32_t)hash & (l->hash_room - 1), few = (uint32_t)(hash >> 60) << 28;
    for (uint32_t n; (n = l->names_by_hash[i]); i = (i + 1) & (l->hash_room - 1))
        if ((n & BIG) == few && same(name_number(l, (n & ~BIG) - 1), name)) break;
    return i;
}

static void make_hashes(list *l) {
    uint32_t names = l->names, room = 1 << 12;
    while (room < names * 2ull) room *= 2;
    forget_hashes(l);
    l->names_by_hash = pages(room * 4ull), l->hash_room = room;
    for (uint32_t n = 0; n < names; n++) {
        str name = name_number(l, n);
        uint64_t hash = hash_of(name.at, name.n);
        l->names_by_hash[hash_place(l, name, hash)] = (uint32_t)(hash >> 60) << 28 | (n + 1);
    }
}

/* The number of a name, which is put in if it is new. NONE if there is no more room. */
static uint32_t number_of(list *l, str name, uint64_t hash) {
    uint32_t names = l->names;
    if (names * 4ull >= l->hash_room * 3ull) make_hashes(l);
    uint32_t i = hash_place(l, name, hash);
    if (l->names_by_hash[i]) return (l->names_by_hash[i] & ~BIG) - 1;
    size_t from = l->first[names], to = from + name.n + 1;
    if (to >= ROOM[TEXT] || names + 2 >= MOST_THINGS) return NONE;
    char *text = get_ready(l, TEXT, to);
    memcpy(text + from, name.at, name.n);
    text[to - 1] = 0;
    ((uint32_t *)get_ready(l, FIRST, (names + 2) * 4ull))[names + 1] = (uint32_t)to;
    l->names_by_hash[i] = (uint32_t)(hash >> 60) << 28 | (names + 1);
    atomic_store_explicit(&l->names, names + 1, memory_order_release);
    return names;
}

static uint32_t as_number(list *l, uint64_t value) {
    if (value < BIG) return (uint32_t)value;
    if (l->bigs == MOST_BIG) return BIG - 1;
    ((uint64_t *)get_ready(l, BIGS, (l->bigs + 1) * 8ull))[l->bigs] = value;
    return BIG + l->bigs++;
}

/* From the number a disk gives a folder. Never 0, which is a folder that nobody looked at. */
static inline uint32_t folder_number(uint64_t inode) { return (uint32_t)(inode ^ inode >> 32) % (BIG - 1) + 1; }

/* What it is stays the same. */
static void set_facts(list *l, uint32_t id, facts f) {
    if (noted_size(l, id) != f.size) atomic_store_explicit(&l->sizes[id], as_number(l, f.size), memory_order_release);
    if (modified(l, id) != f.modified)
        atomic_store_explicit(&l->times[id], as_number(l, (uint64_t)f.modified), memory_order_release);
    if (holes(l, id) != f.holes) atomic_store_explicit(&l->holes[id], as_number(l, f.holes), memory_order_release);
}

/* Adds something to a folder that was added before. NONE if there is no more room. */
static uint32_t add_hashed(list *l, uint32_t folder, str name, uint64_t hash, facts f) {
    uint32_t id = atomic_load_explicit(&l->n, memory_order_relaxed);
    if (id == MOST_THINGS) return NONE;
    uint32_t number = number_of(l, name, hash);
    if (number == NONE) return NONE;
    get_ready(l, SPOTS, (id + 1) * sizeof(spot)), get_ready(l, KINDS, id + 1), get_ready(l, SIZES, (id + 1) * 4ull);
    get_ready(l, TIMES, (id + 1) * 4ull), get_ready(l, HOLES, (id + 1) * 4ull), get_ready(l, GONE, (id / 64 + 1) * 8ull);
    get_ready(l, UNREAD, ((id + 1ull) / 64 + 1) * 8);
    if (f.kind == FOLDER) set_unread(l, id, true);
    l->spots[id] = (spot){folder, number};
    l->kinds[id] = (uint8_t)f.kind;
    atomic_store_explicit(&l->sizes[id], as_number(l, f.size), memory_order_relaxed);
    atomic_store_explicit(&l->times[id], as_number(l, (uint64_t)f.modified), memory_order_relaxed);
    if (f.holes) atomic_store_explicit(&l->holes[id], as_number(l, f.holes), memory_order_relaxed);
    atomic_store_explicit(&l->n, id + 1, memory_order_release);
    return id;
}

static uint32_t add(list *l, uint32_t folder, str name, facts f) {
    return add_hashed(l, folder, name, hash_of(name.at, name.n), f);
}

/* It has other names, too. Once for each file. */
static void add_linked(list *l, uint32_t id, uint64_t inode) {
    uint32_t n = l->linked_n;
    linked *to = (linked *)get_ready(l, LINKED, (n + 1ull) * sizeof(linked)) + n;
    to->id = id, atomic_store_explicit(&to->inode, inode, memory_order_relaxed);
    atomic_store_explicit(&l->linked_n, n + 1, memory_order_release);
}

/* From now on, it isn't there. */
static void cross_out(list *l, uint32_t id) {
    if (is_gone(l, id)) return;
    atomic_fetch_or_explicit(&l->gone[id / 64], 1ull << (id % 64), memory_order_relaxed);
    atomic_fetch_add(&l->gone_n, 1);
}

/* A bit for each of the first so many that isn't there now. */
static uint64_t *gone_now(arena *a, const list *l, uint32_t n) {
    uint64_t *gone = TAKE(a, uint64_t, n / 64 + 1);
    for (uint32_t i = 0; i < (n + 63) / 64; i++) gone[i] = atomic_load_explicit(&l->gone[i], memory_order_relaxed);
    return gone;
}

/* The same without what is gone. */
static list *without_gone(const list *l) {
    list *new = new_list();
    uint32_t n = how_many(l), *now_at = pages(n * 4ull + 4);
    for (uint32_t id = 0; id < n; id++) {
        if (is_gone(l, id)) continue;
        uint32_t folder = l->spots[id].folder;
        now_at[id] = add(new, folder == NONE ? NONE : now_at[folder], name_of(l, id), facts_of(l, id));
        if (l->kinds[id] == FOLDER) set_unread(new, now_at[id], is_unread(l, id));
    }
    set_unread(new, NONE, is_unread(l, NONE));
    for (uint32_t i = 0; i < l->linked_n; i++)
        if (l->linked[i].inode && !is_gone(l, l->linked[i].id)) add_linked(new, now_at[l->linked[i].id], l->linked[i].inode);
    munmap(now_at, n * 4ull + 4);
    return new;
}

/* In full, with a slash in front and a zero at the end. */
static str path_of(arena *a, const list *l, uint32_t id) {
    size_t n = 0;
    for (uint32_t at = id; at != NONE; at = l->spots[at].folder) n += name_of(l, at).n + 1;
    char *path = take(a, n + 2);
    path[n] = 0;
    str is = {path, n};
    for (uint32_t at = id; at != NONE; at = l->spots[at].folder) {
        str name = name_of(l, at);
        n -= name.n;
        memcpy(path + n, name.at, name.n);
        path[--n] = '/';
    }
    if (id == NONE) path[0] = '/', path[1] = 0, is.n = 1;
    return is;
}

#endif
