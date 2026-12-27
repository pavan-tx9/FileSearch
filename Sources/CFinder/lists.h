/* The biggest or the newest of all there is, without anything typed. Each thing is looked at once, and the first few so
 * far are kept. */
#ifndef FINDER_LISTS_H
#define FINDER_LISTS_H

#include "search.h"

/* A size or a time, whatever the order is by. */
typedef struct {
    int64_t is;
    uint32_t id;
} ranked;
typedef MANY(ranked) ranking;

static bool comes_before(ranked a, ranked b) { return a.is != b.is ? a.is > b.is : a.id < b.id; }
static int by_rank(const void *a, const void *b) { return comes_before(*(const ranked *)a, *(const ranked *)b) ? -1 : 1; }

/* Keeps the first `most`, with the last one of them on top of a heap. */
static void offer(arena *a, ranking *all, size_t most, ranked it) {
    uint32_t at = all->n;
    if (all->n < most) {
        ADD(a, all, it);
        for (uint32_t up; at && comes_before(all->at[up = (at - 1) / 2], it); at = up) all->at[at] = all->at[up];
    } else {
        if (!comes_before(it, all->at[at = 0])) return;
        for (uint32_t k; (k = 2 * at + 1) < all->n; at = k) {
            k += k + 1 < all->n && comes_before(all->at[k], all->at[k + 1]);
            if (!comes_before(it, all->at[k])) break;
            all->at[at] = all->at[k];
        }
    }
    all->at[at] = it;
}

/* `t` is NULL if folders don't matter. */
static finds list_of_first(arena *a, const view *v, const totals *t, int32_t order, only o, size_t most, effort *e) {
    const list *l = v->list;
    const table *names = v->names;
    ranking all = {0};
    /* Those of the many that are below the folder are next to each other, and further on are those that came later. */
    bool some = o.below != NONE || o.directly, old = o.below == NONE || o.below < v->from;
    uint32_t from = o.below == NONE || !old ? 0 : names->at[o.below] + 1;
    uint32_t to = !old ? 0 : o.below == NONE ? v->from : from + names->below[o.below];
    uint64_t min_size = o.min_size, smaller_than = o.smaller_than;
    only later = o;
    o.below = NONE, o.directly = false, o.min_size = o.smaller_than = later.min_size = later.smaller_than = 0;
    for (uint32_t at = from, step, n = 0; at < to || at - to < v->n - v->from; at += step) {
        bool is_old = at < to;
        uint32_t id = !is_old ? v->from + (at - to) : some ? names->nested[at] : at;
        step = is_old && later.directly ? 1 + names->below[id] : 1;
        if (!(++n % 4096) && is_stopped(e)) break;
        if (!allows(is_old ? &o : &later, v, id)) continue;
        uint64_t size = l->kinds[id] != FOLDER ? size_of(l, id) : t ? t->size[id + 1] : 0;
        if (size < min_size || (smaller_than && (size >= smaller_than || l->kinds[id] > PLAIN_FILE))) continue;
        offer(a, &all, most, (ranked){order == FINDER_BIGGEST ? (int64_t)size : modified(l, id), id});
    }
    if (all.n) qsort(all.at, all.n, sizeof *all.at, by_rank);
    finds first = {0};
    /* Those that are alike come as a folder shows them. */
    for (uint32_t i = 0, place = 0; i < all.n; i++) {
        place += i && all.at[i].is != all.at[i - 1].is;
        ADD(a, &first, (found){place, all.at[i].id});
    }
    show_in_order(a, l, &first);
    return first;
}

#endif
