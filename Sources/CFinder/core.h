/* What everything else is made of: memory, threads, tables of numbers, text and time. */
#ifndef FINDER_CORE_H
#define FINDER_CORE_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "finder.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <malloc/malloc.h>
enum { MAC = 1 };
#else
#include <malloc.h>
enum { MAC = 0 };
#endif

/* No such thing, or more than anything costs. As a folder, the one that everything is in. */
#define NONE UINT32_MAX

static inline uint64_t min_of(uint64_t a, uint64_t b) { return a < b ? a : b; }
static inline uint64_t max_of(uint64_t a, uint64_t b) { return a > b ? a : b; }
/* How many bits a number has: 0 for 0, 1 for 1, 2 for 2 and 3. */
static inline int bits_in(uint64_t n) { return n ? 64 - __builtin_clzll(n) : 0; }

/* ---- Memory ----
 *
 * Without memory nothing goes on, here as in every other part of an app. Large pieces come straight from the system,
 * and go back to it the moment they aren't needed any more: what the usual functions are given back, they keep. */

static inline void *must(void *there) {
    if (!there) abort();
    return there;
}

static void *pages(size_t size) {
    void *new = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return must(new == MAP_FAILED ? NULL : new);
}

/* Hands what is left over back to the system, too. */
static void give_back(void) {
#ifdef __APPLE__
    malloc_zone_pressure_relief(NULL, 0);
#elif defined __GLIBC__
    malloc_trim(0);
#endif
}

/* Memory that is all given back at once. */
typedef struct piece {
    struct piece *before;
    size_t size;
} piece;
typedef struct {
    piece *last;
    char *at, *end;
} arena;

enum { SMALLEST_PIECE = 8 << 10, LARGE_PIECE = 64 << 10 };

static void *take(arena *a, size_t size) {
    size = (max_of(size, 1) + 15) & ~(size_t)15;
    /* Whatever is large has a piece of its own, and that one is all zeros. */
    bool alone = size >= LARGE_PIECE / 2;
    if (alone || size > (size_t)(a->end - a->at)) {
        size_t all = a->last ? min_of(2 * a->last->size, 16 * LARGE_PIECE) : SMALLEST_PIECE;
        all = alone ? size + sizeof(piece) : max_of(all, 2 * size);
        piece *new = all >= LARGE_PIECE ? pages(all) : must(malloc(all));
        *new = (piece){a->last, all};
        a->last = new;
        if (alone) {
            if (all < LARGE_PIECE) memset(new + 1, 0, size);
            return new + 1;
        }
        a->at = (char *)(new + 1), a->end = (char *)new + all;
    }
    void *there = a->at;
    a->at += size;
    return there;
}

static void *take_zeros(arena *a, size_t size) {
    void *there = take(a, size);
    return size >= LARGE_PIECE / 2 ? there : memset(there, 0, size);
}

static void drop(arena *a) {
    for (piece *p = a->last, *before; p; p = before) {
        before = p->before;
        if (p->size >= LARGE_PIECE) munmap(p, p->size);
        else free(p);
    }
    *a = (arena){0};
}

#define TAKE(a, type, count) ((type *)take(a, (size_t)(count) * sizeof(type)))
#define ZEROS(a, type, count) ((type *)take_zeros(a, (size_t)(count) * sizeof(type)))

/* As many as there turn out to be. */
#define MANY(type) \
    struct { \
        type *at; \
        uint32_t n, room; \
    }

static void *more_room(arena *a, void *at, uint32_t n, uint32_t *room, size_t each) {
    *room = *room ? *room * 2 : 8;
    void *new = take(a, *room * each);
    return n ? memcpy(new, at, n * each) : new;
}
#define ADD(a, to, ...) \
    do { \
        if ((to)->n == (to)->room) (to)->at = more_room(a, (to)->at, (to)->n, &(to)->room, sizeof *(to)->at); \
        (to)->at[(to)->n++] = (__VA_ARGS__); \
    } while (0)

/* ---- Text: some bytes, which needn't be valid. ---- */

typedef struct {
    const char *at;
    size_t n;
} str;

static inline str str_of(const char *text) { return (str){text, text ? strlen(text) : 0}; }
static inline bool same(str a, str b) { return a.n == b.n && (!a.n || !memcmp(a.at, b.at, a.n)); }
/* Whether this is one of the so many characters from that one on. */
static inline bool is_from(int c, char first, unsigned n) { return (unsigned)(c - first) < n; }
static inline char small(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static bool ends_with(str a, const char *end, size_t n) { return a.n >= n && !memcmp(a.at + a.n - n, end, n); }

/* Where this comes last, or NULL. */
static const char *last_of(str in, char c) {
    while (in.n--)
        if (in.at[in.n] == c) return in.at + in.n;
    return NULL;
}

static bool same_letters(str a, const char *b) {
    if (a.n && small(*a.at) != small(*b)) return false;
    size_t i = 0;
    while (i < a.n && b[i] && small(a.at[i]) == small(b[i])) i++;
    return i == a.n && !b[i];
}

/* A copy with a zero at the end. */
static char *copy_of(arena *a, str of) {
    char *new = take(a, of.n + 1);
    if (of.n) memcpy(new, of.at, of.n);
    new[of.n] = 0;
    return new;
}

/* Where the user's own files are, without links on the way, or "/" if nobody says. */
static str home_folder(arena *a) {
    const char *is = getenv("HOME");
    char *real = is && *is == '/' ? realpath(is, NULL) : NULL;
    str home = str_of(real ? real : is && *is == '/' ? is : "/");
    while (home.n > 1 && home.at[home.n - 1] == '/') home.n--;
    home.at = copy_of(a, home);
    free(real);
    return home;
}

/* ---- Numbers for anything. ---- */

static inline uint64_t mixed(uint64_t n) {
    __extension__ typedef unsigned __int128 wide;
    wide m = (wide)n * (((wide)0x9E3779B97F4A7C15 << 64) | 0xF39CC0605CEDC835);
    return (uint64_t)m ^ (uint64_t)(m >> 64);
}

static uint64_t hash_of(const void *of, size_t n) {
    uint64_t hash = n * 0x9E3779B97F4A7C15, eight = 0;
    const char *at = of;
    for (; n >= 8; at += 8, n -= 8) memcpy(&eight, at, 8), hash = mixed(hash ^ eight);
    eight = 0;
    if (n) memcpy(&eight, at, n);
    return mixed(hash ^ eight);
}

/* A number for each of some numbers. */
typedef struct {
    arena *in;
    struct pair {
        uint64_t key;
        /* It is there if this is the round of the map. */
        uint32_t value, round;
    } *all;
    uint32_t room, n, round;
} map;

static struct pair *map_place(const map *m, uint64_t key) {
    uint32_t i = (uint32_t)mixed(key) & (m->room - 1);
    while (m->all[i].round == m->round && m->all[i].key != key) i = (i + 1) & (m->room - 1);
    return m->all + i;
}

static uint32_t *map_find(const map *m, uint64_t key) {
    if (!m->n) return NULL;
    struct pair *p = map_place(m, key);
    return p->round == m->round ? &p->value : NULL;
}

/* Its number, which is 0 if it is new. */
static uint32_t *map_at(map *m, uint64_t key, bool *is_new) {
    if (m->n * 4 >= m->room * 3) {
        map old = *m;
        m->room = old.room ? old.room * 2 : 64, m->round = 1;
        m->all = ZEROS(m->in, struct pair, m->room);
        for (uint32_t i = 0; i < old.room; i++) {
            if (old.all[i].round != old.round) continue;
            struct pair *to = map_place(m, old.all[i].key);
            *to = old.all[i], to->round = 1;
        }
    }
    struct pair *p = map_place(m, key);
    bool new = p->round != m->round;
    if (new) *p = (struct pair){key, 0, m->round}, m->n++;
    if (is_new) *is_new = new;
    return &p->value;
}

static void map_clear(map *m) { m->n = 0, m->round++; }

static float as_float(uint32_t bits) {
    float it;
    return memcpy(&it, &bits, 4), it;
}
static uint32_t as_bits(float it) {
    uint32_t bits;
    return memcpy(&bits, &it, 4), bits;
}

/* ---- Threads ---- */

typedef void part_of(void *with, size_t part);
typedef struct {
    part_of *each;
    void *with;
    size_t parts;
    atomic_size_t next;
} shared_work;

static void *do_parts(void *of) {
    shared_work *w = of;
    for (size_t i; (i = atomic_fetch_add_explicit(&w->next, 1, memory_order_relaxed)) < w->parts;) w->each(w->with, i);
    return NULL;
}

static size_t cores(void) {
    static atomic_size_t known;
    size_t n = atomic_load_explicit(&known, memory_order_relaxed);
    if (!n) {
        long are = sysconf(_SC_NPROCESSORS_ONLN);
        atomic_store_explicit(&known, n = are < 1 ? 4 : min_of((uint64_t)are, 64), memory_order_relaxed);
    }
    return n;
}

static bool start(pthread_t *thread, void *(*what)(void *), void *with) {
    pthread_attr_t how;
    pthread_attr_init(&how);
    pthread_attr_setstacksize(&how, 1 << 20);
    int failed = pthread_create(thread, &how, what, with);
    pthread_attr_destroy(&how);
    return !failed;
}

/* Does all parts of something, on as many threads as there are cores, but no more than so many. */
static void share(size_t parts, size_t most, part_of *each, void *with) {
    shared_work w = {each, with, parts, 0};
    size_t threads = min_of(min_of(parts, most), cores()), n = 0;
    pthread_t all[64];
    while (n + 1 < threads && start(all + n, do_parts, &w)) n++;
    do_parts(&w);
    while (n) pthread_join(all[--n], NULL);
}

/* ---- Time, in seconds ---- */

/* Since some moment. */
static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* Since 1970. */
static double clock_now(void) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void nap(double s) { nanosleep(&(struct timespec){(time_t)s, (long)((s - (double)(time_t)s) * 1e9)}, NULL); }

#endif
