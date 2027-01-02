/* How much is in each folder, with all that is below it. Counted anew from the list whenever something changed, which is
 * one way through it, so that nothing can add up wrong over time. */
#ifndef FINDER_TOTALS_H
#define FINDER_TOTALS_H

#include "list.h"

typedef struct {
    arena in;
    /* For each thing in the list, one place later. The first one is for the folder everything is in. */
    uint64_t *size;
    /* Of that, what takes no room on the disk. Only written where there is any. */
    uint64_t *holes;
    uint32_t *files;
    /* A bit for each name of a file but one, if it has several. Its room is counted at that one. */
    uint64_t *others;
} totals;

/* Set in `files` where something below isn't known. */
#define UNSURE (1u << 31)

static void let_go_of_totals(totals *t) {
    if (t) drop(&t->in), free(t);
}

typedef struct {
    uint64_t inode;
    uint32_t id;
} other_name;

static int by_inode(const void *a, const void *b) {
    const other_name *x = a, *y = b;
    return x->inode != y->inode ? (x->inode > y->inode) - (x->inode < y->inode) : (x->id > y->id) - (x->id < y->id);
}

static inline void count_file(totals *t, uint32_t in, const list *l, uint32_t id) {
    uint64_t none = holes(l, id);
    t->size[in] += noted_size(l, id), t->files[in]++;
    if (none) t->holes[in] += none;
}

/* Files with several names: each folder around any of those has the file once. */
static void count_linked(totals *t, arena *a, const list *l, uint32_t n, other_name *all, uint32_t many) {
    qsort(all, many, sizeof *all, by_inode);
    /* Which file was last counted in each folder. */
    uint32_t *met = ZEROS(a, uint32_t, n + 1);
    for (uint32_t from = 0, to; from < many; from = to) {
        for (to = from + 1; to < many && all[to].inode == all[from].inode;) to++;
        t->others[all[from].id / 64] &= ~(1ull << (all[from].id % 64));
        for (uint32_t i = from; i < to; i++)
            for (uint32_t at = all[i].id; at != NONE;) {
                at = l->spots[at].folder;
                if (met[at + 1] == to) break;
                met[at + 1] = to, count_file(t, at + 1, l, all[from].id);
            }
    }
}

/* Of the first so many things in the list, without those that have a bit in `gone`. */
static totals *new_totals(const list *l, uint32_t n, const uint64_t *gone) {
#define IS_GONE(id) (gone[(id) / 64] >> ((id) % 64) & 1)
    totals *t = must(calloc(1, sizeof *t));
    t->size = ZEROS(&t->in, uint64_t, n + 1ull), t->holes = ZEROS(&t->in, uint64_t, n + 1ull), t->files = ZEROS(&t->in, uint32_t, n + 1ull);
    arena a = {0};
    uint32_t many = 0, most = atomic_load_explicit(&l->linked_n, memory_order_acquire);
    uint64_t *apart = t->others = ZEROS(&t->in, uint64_t, n / 64 + 1);
    other_name *linked = TAKE(&a, other_name, most);
    for (uint32_t i = 0; i < most; i++) {
        other_name it = {atomic_load_explicit(&l->linked[i].inode, memory_order_relaxed), l->linked[i].id};
        if (!it.inode || it.id >= n || IS_GONE(it.id)) continue;
        apart[it.id / 64] |= 1ull << (it.id % 64), linked[many++] = it;
    }
    /* What is in a folder comes after it. */
    for (uint32_t id = n; id--;) {
        uint32_t up = l->spots[id].folder + 1;
        if (l->kinds[id] > PLAIN_FILE || IS_GONE(id) || apart[id / 64] >> (id % 64) & 1) continue;
        if (l->kinds[id] == PLAIN_FILE) {
            count_file(t, up, l, id);
            continue;
        }
        if (t->holes[id + 1]) t->holes[up] += t->holes[id + 1];
        uint32_t files = t->files[id + 1] |= is_unread(l, id) ? UNSURE : 0;
        t->size[up] += t->size[id + 1], t->files[up] = (t->files[up] + (files & ~UNSURE)) | (files & UNSURE);
    }
    t->files[0] |= is_unread(l, NONE) ? UNSURE : 0;
    if (many) count_linked(t, &a, l, n, linked, many);
#undef IS_GONE
    drop(&a);
    return t;
}

#endif
