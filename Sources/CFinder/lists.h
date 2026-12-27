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

/* Those that are alike come as a folder shows them. */
static bool comes_before(const list *l, ranked a, ranked b) {
    if (a.is != b.is) return a.is > b.is;
    int is = by_name(name_of(l, a.id), name_of(l, b.id));
    return is ? is < 0 : a.id < b.id;
}

/* Puts this into a heap that has the last one on top, from the top on. */
static void put_down(const list *l, ranked *heap, uint32_t n, ranked it) {
    uint32_t at = 0;
    for (uint32_t k; (k = 2 * at + 1) < n; at = k) {
        k += k + 1 < n && comes_before(l, heap[k], heap[k + 1]);
        if (!comes_before(l, it, heap[k])) break;
        heap[at] = heap[k];
    }
    heap[at] = it;
}

/* Keeps the first `most`. */
static void offer(arena *a, const list *l, ranking *all, size_t most, ranked it) {
    if (all->n >= most) {
        if (comes_before(l, it, all->at[0])) put_down(l, all->at, all->n, it);
        return;
    }
    uint32_t at = all->n;
    ADD(a, all, it);
    for (uint32_t up; at && comes_before(l, all->at[up = (at - 1) / 2], it); at = up) all->at[at] = all->at[up];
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
        offer(a, l, &all, most, (ranked){order == FINDER_BIGGEST ? (int64_t)size : modified(l, id), id});
    }
    finds first = {TAKE(a, found, all.n), all.n, all.n};
    for (uint32_t n = all.n; n--;) {
        first.at[n] = (found){0, all.at[0].id};
        put_down(l, all.at, n, all.at[n]);
    }
    return first;
}

#endif
