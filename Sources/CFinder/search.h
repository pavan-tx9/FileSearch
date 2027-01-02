/* What a person looking for a file means: the likeliest first, and typos forgiven.
 *
 * A word is looked for in names and in those of the folders above. If that finds little that fits well, it may have a
 * typo in it, or be a few letters of a longer one. Each way to look for something begins with what costs least itself,
 * and none that costs more than what was found already is tried. */
#ifndef FINDER_SEARCH_H
#define FINDER_SEARCH_H

#include "totals.h"
#include "words.h"

/* All that is known about some paths to find them at once. Never changes, but for `totals`, which come once asked for. */
typedef struct {
    atomic_int users;
    list *list;
    table *names;
    /* What came later, and what was used since. Those are looked at one by one. */
    table fresh;
    arena in;
    /* The first of those that came later. They come first in `fresh`, and then those that were used. */
    uint32_t from;
    uint32_t n;
    /* What isn't there. What is crossed out in the list later is still here, or what is in a folder that gets another name
     * would be nowhere until it was found again. */
    uint64_t *gone;
    /* When the many were looked at. */
    int64_t made;
    _Atomic(totals *) totals;
    /* Everything is still being read. */
    bool is_part;
} view;

static void let_go_of_view(view *v) {
    if (!v || atomic_fetch_sub(&v->users, 1) > 1) return;
    let_go_of_list(v->list), let_go_of_table(v->names), let_go_of_totals(atomic_load(&v->totals));
    drop(&v->in);
    free(v);
}

static inline bool was_gone(const view *v, uint32_t id) { return v->gone[id / 64] >> (id % 64) & 1; }

/* From any thread, the first one of which counts. */
static const totals *totals_of(view *v) {
    totals *t = atomic_load(&v->totals), *none = NULL;
    if (t) return t;
    t = new_totals(v->list, v->n, v->gone);
    if (atomic_compare_exchange_strong(&v->totals, &none, t)) return t;
    let_go_of_totals(t);
    return none;
}

/* The room of all files adds up to what is on the disk, so a file with several names has it at one of them. */
static finder_total total_of_file(const view *v, const totals *t, uint32_t id) {
    uint64_t size = size_of(v->list, id);
    return (finder_total){size, t->others[id / 64] >> (id % 64) & 1 ? 0 : size - holes(v->list, id), v->list->kinds[id] == PLAIN_FILE, 0};
}

static finder_total total_in(const view *v, const totals *t, uint32_t id) {
    uint32_t files = t->files[id + 1];
    return (finder_total){t->size[id + 1], t->size[id + 1] - t->holes[id + 1], files & ~UNSURE, files & UNSURE || v->is_part};
}

/* What to leave out, whatever was typed. */
typedef struct {
    /* Only what is somewhere below this folder. Not the folder itself. */
    uint32_t below;
    /* A kind, or -1. */
    int kind;
    uint64_t min_size;
    /* Only files are smaller than something: how much is in a folder isn't known. 0 if that doesn't matter. */
    uint64_t smaller_than;
    /* Changed at this moment or later, and before that one, and it is known when it was. 0 if that doesn't matter. */
    int64_t since, before;
    /* And nothing that is further down than right in `below`, nor what programs keep for themselves. */
    bool directly, no_programs, likely, no_hidden;
} only;

typedef struct {
    uint32_t cost, id;
} found;
typedef MANY(found) finds;

/* What a search may still do. Without an end to it, a page of text that lands in the search field, or a million names that
 * are all but the same, would hold up whoever waits. Few searches need a hundredth of it. */
enum { MOST_EFFORT = 5000000 };
typedef struct {
    int64_t left;
    /* Not 0 any more once nobody needs what is found. */
    const int32_t *stop;
    /* It was over before all that has just these words was looked at. */
    bool cut_short;
    /* Nothing has all of the words, and what was found has all but one. */
    bool lacks_one;
} effort;

static inline bool is_stopped(const effort *e) { return e->stop && __atomic_load_n(e->stop, __ATOMIC_RELAXED); }

/* Whether there is enough left for this. */
static inline bool spend(effort *e, size_t n) {
    e->left -= (int64_t)n;
    if (is_stopped(e)) e->left = 0;
    return e->left > 0;
}

/* ---- Where things are ---- */

/* What is right in a folder, among the many: starts with `NONE` for the first one. */
static uint32_t next_inside(const view *v, uint32_t folder, uint32_t last) {
    const table *t = v->names;
    if (folder != NONE && folder >= v->from) return NONE;
    uint32_t at = last != NONE ? t->at[last] + 1 + t->below[last] : folder == NONE ? 0 : t->at[folder] + 1;
    uint32_t end = folder == NONE ? t->entries : t->at[folder] + 1 + t->below[folder];
    return at < end ? t->nested[at] : NONE;
}

/* The one in this folder that is called this. */
static uint32_t find_inside(const view *v, uint32_t folder, str name) {
    const list *l = v->list;
    for (uint32_t id = NONE; (id = next_inside(v, folder, id)) != NONE;)
        if (!was_gone(v, id) && same(name_of(l, id), name)) return id;
    for (uint32_t id = v->from; id < v->n; id++)
        if (l->spots[id].folder == folder && !was_gone(v, id) && same(name_of(l, id), name)) return id;
    return NONE;
}

/* The folders on the way to what was looked up last. The next one is often close to it. */
typedef struct {
    str path;
    uint32_t n;
    struct {
        uint32_t id, end;
    } at[32];
} trail;

/* Finds something by its path. False if it isn't there. */
static bool find_path(const view *v, trail *way, str path, uint32_t *id) {
    size_t alike = 0, at = 0;
    while (alike < path.n && alike < way->path.n && path.at[alike] == way->path.at[alike]) alike++;
    while (way->n && (way->at[way->n - 1].end > alike ||
                      (way->at[way->n - 1].end < path.n && path.at[way->at[way->n - 1].end] != '/')))
        way->n--;
    *id = NONE, way->path = path;
    if (way->n) *id = way->at[way->n - 1].id, at = way->at[way->n - 1].end + 1;
    for (size_t n; at < path.n; at += n + 1) {
        const char *slash = memchr(path.at + at, '/', path.n - at);
        n = slash ? (size_t)(slash - path.at) - at : path.n - at;
        if (!n) continue;
        if ((*id = find_inside(v, *id, (str){path.at + at, n})) == NONE) return false;
        if (way->n < 32) way->at[way->n].id = *id, way->at[way->n++].end = (uint32_t)(at + n);
    }
    return true;
}

/* Whether they differ in no more than capitals, and in how an é is made up. */
static bool is_same_name(str x, str y) {
    size_t alike = 0, less = min_of(x.n, y.n);
#define IS_PLAIN(s, i) ((uint8_t)(s).at[i] < 128)
    while (alike < less && IS_PLAIN(x, alike) && IS_PLAIN(y, alike) && small(x.at[alike]) == small(y.at[alike])) alike++;
    if (alike == x.n || alike == y.n) return x.n == y.n;
    if (IS_PLAIN(x, alike) && IS_PLAIN(y, alike)) return false;
#undef IS_PLAIN
    /* The accent may be behind a letter that is the same. */
    alike -= alike > 0;
    x = (str){x.at + alike, x.n - alike}, y = (str){y.at + alike, y.n - alike};
    if (x.n > 1024 || y.n > 1024) return false;
    arena some = {0}, *a = &some;
    bool is = false;
    letter_place *of_x = TAKE(a, letter_place, x.n + 1), *of_y = TAKE(a, letter_place, y.n + 1);
    uint8_t *text_x = take(a, FOLDED_ROOM(x.n)), *text_y = take(a, FOLDED_ROOM(y.n));
    uint32_t many_x, many_y, n = fold(x, text_x, of_x, &many_x);
    if (fold(y, text_y, of_y, &many_y) == n && !memcmp(text_x, text_y, n) && many_x == many_y) {
        is = true;
        for (uint32_t i = 0; i < many_x && is; i++) {
            uint32_t of[] = {of_x[i].is, of_y[i].is};
            /* An accent of its own comes right behind its letter. */
#define IS_BARE(s, each, many) \
    (each[i].is < 128 && (i + 1 < many ? each[i + 1].from : (uint32_t)(s).n) == each[i].from + 1)
            is = IS_BARE(x, of_x, many_x) == IS_BARE(y, of_y, many_y) &&
                 (of[0] >= 128 || of[1] >= 128 || small((char)of[0]) == small((char)of[1])) &&
                 (of[0] < 128 || of[1] < 128 || of[0] == of[1] || sort_of(of[0]) != sort_of(of[1]));
#undef IS_BARE
        }
    }
    drop(&some);
    return is;
}

/* The same where it was written in another way: a Mac's disk doesn't care about capitals, nor about how an é is made up. */
static bool any_way = MAC;
static bool find_loosely(const view *v, str path, uint32_t *id) {
    const list *l = v->list;
    *id = NONE;
    for (size_t at = 0, n; at < path.n && any_way; at += n + 1) {
        const char *slash = memchr(path.at + at, '/', path.n - at);
        n = slash ? (size_t)(slash - path.at) - at : path.n - at;
        if (!n) continue;
        str name = {path.at + at, n};
        uint32_t folder = *id;
        if ((*id = find_inside(v, folder, name)) != NONE) continue;
#define IS_IT(it) (!was_gone(v, it) && is_same_name(name_of(l, it), name))
        for (uint32_t it = NONE; *id == NONE && (it = next_inside(v, folder, it)) != NONE;)
            if (IS_IT(it)) *id = it;
        for (uint32_t it = v->from; *id == NONE && it < v->n; it++)
            if (l->spots[it].folder == folder && IS_IT(it)) *id = it;
#undef IS_IT
        if (*id == NONE) return false;
    }
    return any_way;
}

static bool is_below(const view *v, uint32_t id, uint32_t folder) {
    while (id >= v->from) {
        id = v->list->spots[id].folder;
        if (id == folder) return true;
        if (id == NONE) return false;
    }
    const table *t = v->names;
    return folder < v->from && t->at[id] > t->at[folder] && t->at[id] - t->at[folder] <= t->below[folder];
}

static uint32_t standing(const view *v, uint32_t id);

/* Whether it, or a folder on the way to it, has a dot in front. */
static bool is_hidden(const list *l, uint32_t id, uint32_t below) {
    for (; id != NONE && id != below; id = l->spots[id].folder)
        if (*name_of(l, id).at == '.') return true;
    return false;
}

static bool allows(const only *o, const view *v, uint32_t id) {
    const list *l = v->list;
    return !was_gone(v, id) && (o->kind < 0 || o->kind == l->kinds[id]) && (!o->min_size || size_of(l, id) >= o->min_size) &&
           (!o->smaller_than || (l->kinds[id] == PLAIN_FILE && size_of(l, id) < o->smaller_than)) &&
           (!o->since || (modified(l, id) && modified(l, id) >= o->since)) &&
           (!o->before || (modified(l, id) && modified(l, id) < o->before)) &&
           (!o->no_programs || standing(v, id) < PROGRAMS) &&
           (o->directly ? l->spots[id].folder == o->below : o->below == NONE || is_below(v, id, o->below)) &&
           (!o->no_hidden || !is_hidden(l, id, o->below));
}

/* Where its name is. */
static const table *names_of(const view *v, uint32_t id, uint32_t *name) {
    bool old = id < v->from;
    *name = old ? v->list->spots[id].name : id - v->from;
    return old ? v->names : &v->fresh;
}

/* What it costs whatever is looked for. */
static uint32_t standing(const view *v, uint32_t id) {
    if (id >= v->from) return v->fresh.costs[id - v->from];
    /* Those that were used lately come last, in order. */
    uint32_t from = v->n - v->from, to = v->fresh.len;
    while (from < to) {
        uint32_t half = (from + to) / 2;
        if (v->fresh.ids[half] < id) from = half + 1;
        else to = half;
    }
    if (from < v->fresh.len && v->fresh.ids[from] == id) return v->fresh.costs[from];
    return v->names->nested_costs[v->names->at[id]];
}

/* ---- Places in the order ---- */

static inline bool is_nothing(stretch s) { return s.from >= s.to; }

/* How what is after `skip` characters at a place compares with this. */
static int compare_at(const table *t, uint32_t at, size_t skip, const uint8_t *with, size_t n) {
    size_t from = min_of(at + skip, t->text_len + 16), there = min_of(n, t->text_len + 16 - from);
    int is = memcmp(t->text + from, with, there);
    return is ? is : there < n ? -1 : 0;
}

/* The part of this stretch where after `skip` characters, that are all the same, these follow. */
static stretch narrow(const table *t, stretch s, size_t skip, const uint8_t *next, size_t n) {
    size_t from = s.from, to = s.to;
    while (from < to) {
        size_t half = from + (to - from) / 2;
        if (compare_at(t, t->order[half], skip, next, n) < 0) from = half + 1;
        else to = half;
    }
    /* Mostly there are only a few. */
    size_t most = 1, low = from;
    while (from + most < s.to && compare_at(t, t->order[from + most], skip, next, n) <= 0) most *= 2;
    for (to = min_of(s.to, from + most); low < to;) {
        size_t half = low + (to - low) / 2;
        if (compare_at(t, t->order[half], skip, next, n) <= 0) low = half + 1;
        else to = half;
    }
    return (stretch){from, low};
}

/* All places where this is. */
static stretch find_places(const table *t, const uint8_t *text, size_t n) {
    if (!t->is_all) return (stretch){0, 0};
    if (!n) return (stretch){0, t->least_len[0]};
    uint32_t two = (uint32_t)text[0] << 8;
    if (n == 1) return (stretch){t->pairs[two], t->pairs[two + 256]};
    two |= text[1];
    stretch s = {t->pairs[two], t->pairs[two + 1]};
    return n == 2 ? s : narrow(t, s, 2, text + 2, n - 2);
}

/* Where in this stretch what follows after `skip` characters is this code or a higher one. */
static size_t split(const table *t, stretch s, size_t skip, uint8_t code) {
    while (s.from < s.to) {
        size_t half = s.from + (s.to - s.from) / 2;
        if (t->text[t->order[half] + skip] < code) s.from = half + 1;
        else s.to = half;
    }
    return s.from;
}

/* The first of the lowest ones in a row of costs, if it is lower than the best one so far. */
static void lowest(const table *t, int level, size_t from, size_t to, uint32_t *best, size_t *at, int *best_level) {
    const uint16_t *costs = t->least[level];
    uint16_t least = UINT16_MAX;
    for (size_t i = from; i < to; i++) least = costs[i] < least ? costs[i] : least;
    if (least >= *best) return;
    while (costs[from] != least) from++;
    *best = least, *at = from, *best_level = level;
}

/* The place in this stretch, which isn't empty, that costs the least, and what that is. */
static uint32_t cheapest(const table *t, stretch s, size_t *at) {
    uint32_t best = UINT16_MAX;
    int best_level = 0;
    *at = s.from;
    for (int level = 0; level < t->levels; level++) {
        if (s.to - s.from <= 2 * WIDTH || level + 1 == t->levels) {
            lowest(t, level, s.from, s.to, &best, at, &best_level);
            break;
        }
        size_t up = (s.from + WIDTH - 1) / WIDTH * WIDTH, down = s.to / WIDTH * WIDTH;
        lowest(t, level, s.from, up, &best, at, &best_level);
        lowest(t, level, down, s.to, &best, at, &best_level);
        s = (stretch){up / WIDTH, down / WIDTH};
    }
    while (best_level > 0) {
        const uint16_t *costs = t->least[--best_level];
        *at *= WIDTH;
        while (costs[*at] != best) ++*at;
    }
    return best;
}

/* ---- Names, those first that cost the least ---- */

typedef struct {
    stretch s;
    size_t at;
    uint32_t more, cost;
} open_stretch;

typedef struct {
    arena *in;
    const table *t;
    MANY(open_stretch) open;
    /* A heap of numbers of those, with what they cost in front. */
    MANY(uint64_t) next;
    map seen;
} by_cost;

static void add_stretch(by_cost *b, stretch s, uint32_t more) {
    if (is_nothing(s)) return;
    open_stretch o = {.s = s, .more = more};
    o.cost = cheapest(b->t, s, &o.at) + more;
    ADD(b->in, &b->next, (uint64_t)o.cost << 32 | b->open.n);
    ADD(b->in, &b->open, o);
    uint64_t *heap = b->next.at, it = heap[b->next.n - 1];
    uint32_t i = b->next.n - 1;
    for (; i && heap[(i - 1) / 2] > it; i = (i - 1) / 2) heap[i] = heap[(i - 1) / 2];
    heap[i] = it;
}

/* What it costs with the best file of that name, and which name. False if there are no more. */
static bool next_cheapest(by_cost *b, uint32_t *cost, uint32_t *name) {
    while (b->next.n) {
        uint64_t *heap = b->next.at;
        open_stretch o = b->open.at[(uint32_t)heap[0]];
        uint64_t last = heap[--b->next.n];
        uint32_t i = 0, n = b->next.n;
        for (uint32_t k; (k = 2 * i + 1) < n; i = k) {
            k += k + 1 < n && heap[k + 1] < heap[k];
            if (heap[k] >= last) break;
            heap[i] = heap[k];
        }
        heap[i] = last;
        add_stretch(b, (stretch){o.s.from, o.at}, o.more);
        add_stretch(b, (stretch){o.at + 1, o.s.to}, o.more);
        *cost = o.cost, *name = name_at(b->t, b->t->order[o.at]);
        bool is_new;
        map_at(&b->seen, *name, &is_new);
        if (is_new) return true;
    }
    return false;
}

/* ---- The best so many ---- */

typedef struct {
    arena *in;
    size_t most;
    /* A heap with the worst one first. Some of it is out of date, as `costs` tells. */
    MANY(uint64_t) heap;
    uint32_t living;
    /* What each costs, or NONE if it isn't among them any more. */
    map costs;
} top;

static bool is_living(const top *t, uint64_t it) { return *map_find(&t->costs, (uint32_t)it) == it >> 32; }

static void take_worst(top *t) {
    uint64_t *heap = t->heap.at, last = heap[--t->heap.n];
    uint32_t i = 0, n = t->heap.n;
    for (uint32_t k; (k = 2 * i + 1) < n; i = k) {
        k += k + 1 < n && heap[k + 1] > heap[k];
        if (heap[k] <= last) break;
        heap[i] = heap[k];
    }
    heap[i] = last;
}

/* What it has to be cheaper than. */
static uint32_t worst(top *t) {
    if (t->living < t->most) return NONE;
    if (!t->most) return 0;
    while (!is_living(t, t->heap.at[0])) take_worst(t);
    return (uint32_t)(t->heap.at[0] >> 32);
}

static uint32_t best(const top *t) {
    uint64_t best = UINT64_MAX;
    for (uint32_t i = 0; i < t->heap.n; i++) best = min_of(best, t->heap.at[i]);
    return (uint32_t)(best >> 32);
}

static void put(top *t, uint32_t cost, uint32_t id) {
    uint64_t it = (uint64_t)cost << 32 | id;
    uint32_t *known = map_find(&t->costs, id);
    if (known && *known <= cost) return;
    if (!known || *known == NONE) {
        if (t->living >= t->most) {
            worst(t);
            if (!t->most || it >= t->heap.at[0]) return;
            *map_find(&t->costs, (uint32_t)t->heap.at[0]) = NONE;
            take_worst(t);
            t->living--;
        }
        t->living++;
    }
    *map_at(&t->costs, id, NULL) = cost;
    ADD(t->in, &t->heap, it);
    uint64_t *heap = t->heap.at;
    uint32_t i = t->heap.n - 1;
    for (; i && heap[(i - 1) / 2] < it; i = (i - 1) / 2) heap[i] = heap[(i - 1) / 2];
    heap[i] = it;
}

static int by_find(const void *a, const void *b) {
    const found *x = a, *y = b;
    return x->cost != y->cost ? (x->cost > y->cost) - (x->cost < y->cost) : (x->id > y->id) - (x->id < y->id);
}

/* Best first. */
static finds in_order(const top *t, arena *a) {
    finds all = {0};
    for (uint32_t i = 0; i < t->heap.n; i++)
        if (is_living(t, t->heap.at[i])) ADD(a, &all, (found){(uint32_t)(t->heap.at[i] >> 32), (uint32_t)t->heap.at[i]});
    if (all.n) qsort(all.at, all.n, sizeof(found), by_find);
    return all;
}

/* ---- How well a word fits ---- */

/* What it costs that a word that ends with this is followed by that. */
static uint32_t end_cost(uint8_t last, uint8_t next) {
    if (last == END || next == END) return 0;
    if (next == DOT) return BEFORE_DOT;
    if (next < '0') return BEFORE_WORD;
    bool digit = is_from(last, '0', 10);
    if (next < 'a') return digit ? CUT_OFF : BEFORE_WORD;
    return last < 'a' ? BEFORE_WORD : CUT_OFF;
}

/* What the end of a word costs, if this much of it was typed. Who has typed only "de" is about to go on, so it says little
 * that a name ends or has a dot there. */
static inline uint32_t so_far(const way *way, uint32_t cost) { return cost * (uint32_t)min_of(way->n, 6) / 6; }

/* What the best place in a name costs, and where in the text it is. NONE if it isn't in there. */
static uint32_t best_place(const table *t, const way *way, const word *w, uint32_t name, uint32_t *where) {
    uint32_t from = t->first[name], best = NONE;
    *where = from;
    if (!way->n) return 0;
    /* With its end, which may be looked for, too. */
    const uint8_t *text = t->text + from, *end = t->text + t->first[name + 1], *at = text;
    uint8_t first = way->text[0], last = way->text[way->n - 1];
    for (; at < end && (at = memchr(at, first, (size_t)(end - at))); at++) {
        uint32_t place = (uint32_t)(at - t->text);
        if (w->at_start && at > text) break;
        if (way->n > (size_t)(end - at)) break;
        if (memcmp(at, way->text, way->n) || !(w->anywhere || is_place(t, place))) continue;
        bool begins = has_bit(t->begins, place);
        uint32_t cost = end_cost(last, at + way->n < end ? at[way->n] : END);
        if (w->whole && (cost >= CUT_OFF || (!begins && first >= '0'))) continue;
        cost = so_far(way, cost) + (at == text ? 0 : begins ? AT_WORD : INSIDE);
        if (cost < best) best = cost, *where = place;
    }
    return best;
}

static uint32_t in_name(const table *t, const word *w, uint32_t name) {
    uint32_t best = NONE, where;
    for (uint32_t i = 0; i < w->ways.n; i++) {
        const way *way = w->ways.at + i;
        if (!may_be_in(way, t->letters[name])) continue;
        uint32_t cost = best_place(t, way, w, name, &where);
        if (cost != NONE) best = (uint32_t)min_of(best, cost + way->cost);
    }
    return best;
}

/* What it costs that a part of a word is in or above a folder, NONE if it isn't. */
typedef struct {
    map all;
    /* Everything that is searched is in this folder, so that a word is in its name, or above it, tells nothing. */
    uint32_t around;
    /* Many follow each other that are in the same one. */
    struct {
        uint64_t key;
        uint32_t cost;
    } last[8];
    /* Folders on the way up that aren't known yet. */
    MANY(uint32_t) todo;
} known;

static void forget(known *k) {
    map_clear(&k->all);
    for (int i = 0; i < 8; i++) k->last[i].key = UINT64_MAX;
}

static known new_known(arena *a, uint32_t around) {
    known k = {.all = {.in = a}, .around = around};
    return forget(&k), k;
}

static bool is_known(known *k, uint64_t key, uint32_t *cost) {
    __auto_type last = k->last + ((key >> 47) + (key >> 32)) % 8;
    if (last->key != key) {
        const uint32_t *there = map_find(&k->all, key);
        if (!there) return false;
        last->key = key, last->cost = *there;
    }
    return *cost = last->cost, true;
}

/* What it costs that the first so many parts of a word are in the names of this folder and those above it. If folders were
 * typed with it, they may be anywhere on the way. */
static uint32_t in_above(const view *v, const word *w, uint32_t number, uint32_t parts, uint32_t folder, known *k) {
    if (!parts) return w->from_top && folder != NONE ? NONE : 0;
    bool own = parts > w->above_n;
    uint32_t end = is_only_name(w) ? k->around : NONE;
    if (folder == NONE || folder == end || (w->at_end && own)) return NONE;
    const spot *spots = v->list->spots;
    /* With a sign, each has to be right in the one before. Those in between may be thousands. */
    bool apart = w->loosely || own;
    uint64_t key = ((uint64_t)number << 16 | parts) << 32;
    uint32_t from = k->todo.n, up = folder, best = NONE;
    for (; up != NONE && up != end && !is_known(k, key | up, &best); up = spots[up].folder) ADD(k->all.in, &k->todo, up);
    while (k->todo.n > from) {
        uint32_t it = k->todo.at[--k->todo.n], name, here = NONE, where;
        const table *t = names_of(v, it, &name);
        if (!own) here = best_place(t, w->above + parts - 1, w, name, &where);
        else if (any_may_be_in(w, t->letters[name])) here = in_name(t, w, name);
        if (here != NONE) {
            uint32_t above = in_above(v, w, number, parts - 1, up, k);
            here = above == NONE ? NONE : here + above;
        }
        if (apart && best != NONE) here = (uint32_t)min_of(here, best + APART);
        *map_at(&k->all, key | it, NULL) = best = here;
        up = it;
    }
    return best;
}

/* ---- One search ---- */

/* With this many found, and good ones among them, nothing else is looked for. So few letters are often typed for something
 * that is used all the time. More files than this aren't looked at one after another. */
enum { PLENTY = 8, FEW_LETTERS = 5, LONGEST_NAME = 256, MANY_FILES = 1 << 15 };

typedef struct {
    arena *in;
    const view *v;
    effort *effort;
    only only;
    /* What has none of these. */
    words not_these;
    /* Which folders have those in or above them. */
    known barred;
    /* How many were turned away for that or for `only`, and once they are many, a bit for each that isn't. */
    uint32_t turned_away, left_n;
    uint64_t *left;
    /* What the last pass used, for the next one. */
    known spare;
    top top;
} run;

static bool is_empty(const run *r) { return !r->top.living; }
static bool has_few(const run *r) { return r->top.living < min_of(r->top.most, PLENTY); }

/* Moves what is at this place down in a heap that has the best one first. */
static void sink(found *heap, uint32_t n, uint32_t i) {
    found it = heap[i];
    for (uint32_t k; (k = 2 * i + 1) < n; i = k) {
        k += k + 1 < n && by_find(heap + k + 1, heap + k) < 0;
        if (by_find(heap + k, &it) >= 0) break;
        heap[i] = heap[k];
    }
    heap[i] = it;
}

/* Takes the best of them, each more expensive the more there are with the same name. Mostly those are few of many, so
 * they aren't all sorted. */
static void take_finds(run *r, finds *f) {
    if (!f->n) return;
    map copies = {.in = r->in};
    for (uint32_t i = f->n / 2; i--;) sink(f->at, f->n, i);
    found last = {NONE, NONE};
    for (uint32_t n = f->n; n; sink(f->at, n, 0)) {
        found it = f->at[0];
        f->at[0] = f->at[--n];
        if (!by_find(&it, &last)) continue;
        if (it.cost >= worst(&r->top)) break;
        uint32_t *before = map_at(&copies, r->v->list->spots[it.id].name, NULL);
        put(&r->top, it.cost + copies_cost((*before)++), it.id);
        last = it;
    }
}

/* Whether a word that isn't wanted is in one of the folders from this one up, and so in the path of all that is in it. */
static bool is_barred_folder(run *r, uint32_t folder) {
    for (uint32_t i = 0; i < r->not_these.n; i++) {
        const word *w = r->not_these.at + i;
        if (in_above(r->v, w, i, w->above_n + 1, folder, &r->barred) != NONE) return true;
    }
    return false;
}

static bool is_barred(run *r, uint32_t id) {
    uint32_t name, folder = r->v->list->spots[id].folder;
    const table *t = names_of(r->v, id, &name);
    for (uint32_t i = 0; i < r->not_these.n; i++) {
        const word *w = r->not_these.at + i;
        if (in_name(t, w, name) != NONE && in_above(r->v, w, i, w->above_n, folder, &r->barred) != NONE) return true;
    }
    return is_barred_folder(r, folder);
}

/* Looks at everything once. What is in a folder that is barred is passed over as a whole. */
static void mark_left(run *r) {
    const table *t = r->v->names;
    uint32_t below = r->only.below, at = 0, end = t->entries;
    r->left = ZEROS(r->in, uint64_t, t->entries / 64 + 1);
    if (below != NONE) at = below < r->v->from ? t->at[below] + 1 : 0, end = below < r->v->from ? at + t->below[below] : 0;
    /* This is done to its end, or little would be found of what is wanted. */
    spend(r->effort, (end - at) / 4);
    for (uint32_t n = 0; at < end; at++) {
        uint32_t id = t->nested[at];
        if (!(++n % 4096) && is_stopped(r->effort)) return;
        if (r->only.no_hidden && *name_of(r->v->list, id).at == '.') { at += t->below[id]; continue; }
        if (!allows(&r->only, r->v, id)) continue;
        if (!is_barred(r, id)) r->left[id / 64] |= 1ull << (id % 64), r->left_n++;
        else if (t->below[id] && is_barred_folder(r, id)) at += t->below[id];
    }
}

/* Whether everything has a word that isn't wanted, but for what came later. */
static bool is_nothing_left(const run *r) { return r->left && !r->left_n; }

/* Whether so few are left that looking at each of them is the shortest way. */
static bool is_little_left(const run *r) {
    return r->left && r->left_n <= max_of(MANY_FILES, r->v->names->entries / 4);
}

static bool is_marked_out(const run *r, uint32_t id) {
    return r->left && id < r->v->names->entries && !(r->left[id / 64] >> (id % 64) & 1);
}

static bool turn_away(run *r) {
    if (++r->turned_away == MANY_FILES / 8) mark_left(r);
    return true;
}

/* Whether this is left out, whatever was typed. */
static bool is_not_allowed(run *r, uint32_t id) {
    if (r->left && id < r->v->names->entries) return is_marked_out(r, id);
    return !allows(&r->only, r->v, id) && turn_away(r);
}

/* Whether this has a word that isn't wanted. */
static bool is_out(run *r, uint32_t id) {
    if (!r->not_these.n) return false;
    if (r->left && id < r->v->names->entries) return is_marked_out(r, id);
    return is_barred(r, id) && turn_away(r);
}

/* What it costs that all of these are in the name, as `here` has it, or in the folders above. With `below`, only those that
 * have none of them in their name count. NONE if some aren't. */
static uint32_t total(run *r, const words *all, const uint32_t *here, uint32_t id, bool below, known *k) {
    const view *v = r->v;
    bool any = !all->n;
    for (uint32_t i = 0; i < all->n; i++) any |= here[i] != NONE;
    if ((all->n && any == below) || is_not_allowed(r, id)) return NONE;
    uint32_t folder = v->list->spots[id].folder, sum = 0;
    for (uint32_t i = 0; i < all->n; i++) {
        const word *w = all->at + i;
        uint32_t cost = here[i];
        if (cost != NONE && !is_only_name(w)) {
            uint32_t rest = in_above(v, w, i, w->above_n, folder, k);
            cost = rest == NONE ? NONE : cost + rest;
        }
        /* A folder may fit much better, if it is for the other words that this one is here. */
        if (cost == NONE || (cost > ABOVE && all->n > 1)) {
            uint32_t above = in_above(v, w, i, w->above_n + 1, folder, k);
            if (above != NONE) cost = (uint32_t)min_of(cost, above + ABOVE);
        }
        if (cost == NONE) return NONE;
        sum += cost;
    }
    return is_out(r, id) ? NONE : sum;
}

static uint32_t *in_name_each(run *r, const words *all, const table *t, uint32_t name, uint32_t *here) {
    if (!here) here = TAKE(r->in, uint32_t, all->n);
    for (uint32_t i = 0; i < all->n; i++) here[i] = in_name(t, all->at + i, name);
    return here;
}

/* The files with this name, from the likeliest on, but none that are as unlikely as `junk`. */
static void take_files(run *r, const words *all, const uint32_t *here, const table *t, uint32_t name, uint32_t more,
                       uint32_t junk, known *k) {
    uint32_t least = more, copies = 0, passed = 0;
    for (uint32_t i = 0; i < all->n; i++) least += (uint32_t)min_of(here[i], ABOVE);
    /* Those that are found in their folders too aren't in order. */
    bool ordered = all->n == 1 && is_only_name(all->at);
    finds f = {0};
    for (uint32_t i = t->ids_from[name]; i < t->ids_from[name + 1] && t->costs[i] < junk; i++) {
        uint32_t copy = copies_cost(copies), own = t->costs[i] + more;
        if (least + t->costs[i] + copy >= worst(&r->top)) break;
        if (is_marked_out(r, t->ids[i])) {
            if (++passed % 16 || spend(r->effort, 1)) continue;
            break;
        }
        if (!spend(r->effort, all->n + 1)) break;
        uint32_t cost = total(r, all, here, t->ids[i], false, k);
        if (cost == NONE) continue;
        if (ordered) put(&r->top, cost + own + copy, t->ids[i]), copies++;
        else ADD(r->in, &f, (found){cost + own, t->ids[i]});
    }
    take_finds(r, &f);
}

/* How much work it is to look at one name for all of these. */
static uint32_t work_of(const words *all) {
    uint32_t n = 1;
    for (uint32_t i = 0; i < all->n; i++) n += all->at[i].ways.n;
    return n;
}

/* Looks at each of those that came later. */
static void look_at_fresh(run *r, const words *all, bool below, known *k) {
    const table *t = &r->v->fresh;
    finds f = {0};
    uint32_t *here = TAKE(r->in, uint32_t, all->n), each = work_of(all);
    for (uint32_t name = 0; name < t->len && spend(r->effort, each); name++) {
        uint32_t cost = total(r, all, in_name_each(r, all, t, name, here), t->ids[name], below, k);
        if (cost != NONE) ADD(r->in, &f, (found){cost + t->costs[name] + length_cost(t, name), t->ids[name]});
    }
    take_finds(r, &f);
}

/* Looks for the words from the place on that costs the least. Whether that came to an end after so many names, and there
 * is no shorter way. */
static bool best_first(run *r, const words *all, size_t most, known *k) {
    const table *t = r->v->names;
    static const uint8_t NEXT[] = {DOT, GAP, '0', 'a', UINT8_MAX};
    uint32_t *here = TAKE(r->in, uint32_t, all->n), each = work_of(all);
    for (uint32_t anchor = 0; anchor < all->n; anchor++) {
        const word *w = all->at + anchor;
        by_cost places = {.in = r->in, .t = t, .seen = {.in = r->in}};
        for (uint32_t i = 0; i < w->ways.n; i++) {
            const way *way = w->ways.at + i;
            stretch s = find_places(t, way->text, way->n);
            if (!way->n) {
                add_stretch(&places, s, 0);
                continue;
            }
            for (int n = 0; n < 5; n++) {
                size_t to = split(t, s, way->n, NEXT[n]);
                add_stretch(&places, (stretch){s.from, to}, so_far(way, end_cost(way->text[way->n - 1], NEXT[n] - 1)) + way->cost);
                s.from = to;
            }
        }
        bool strict = w->whole || w->at_start;
        for (uint32_t cost, name; next_cheapest(&places, &cost, &name);) {
            if (cost >= worst(&r->top) || is_nothing_left(r) || !spend(r->effort, each + 4)) break;
            if (!most-- || is_little_left(r)) return false;
            uint32_t more = length_cost(t, name);
            in_name_each(r, all, t, name, here);
            /* Not quite, or found by another one already. */
            bool is_no = here[anchor] == NONE && strict;
            for (uint32_t i = 0; i < anchor; i++) is_no |= here[i] != NONE;
            if (is_no) continue;
            if (!strict) here[anchor] = cost - best_of(t, name) - more;
            take_files(r, all, here, t, name, more, NONE, k);
        }
    }
    return true;
}

typedef struct {
    stretch *at;
    size_t n;
    uint32_t number;
} word_places;

static int by_how_many(const void *a, const void *b) {
    const word_places *x = a, *y = b;
    return x->n != y->n ? (x->n > y->n) - (x->n < y->n) : (x->number > y->number) - (x->number < y->number);
}

typedef MANY(uint32_t) names;

/* Some of many numbers: a bit for each. */
static inline bool put_in(uint64_t *some, uint32_t it) {
    uint64_t bit = 1ull << (it % 64);
    bool is_new = !(some[it / 64] & bit);
    some[it / 64] |= bit;
    return is_new;
}

/* Sorts numbers that are all different and below this. */
static void sort_numbers(arena *a, names *all, uint32_t below) {
    if (all->n < 512) {
        if (all->n) qsort(all->at, all->n, sizeof *all->at, by_number);
        return;
    }
    uint64_t *are = ZEROS(a, uint64_t, below / 64 + 1);
    for (uint32_t i = 0; i < all->n; i++) put_in(are, all->at[i]);
    uint32_t n = 0;
    for (uint32_t i = 0; i <= below / 64; i++)
        for (uint64_t bits = are[i]; bits; bits &= bits - 1) all->at[n++] = i * 64 + (uint32_t)__builtin_ctzll(bits);
}

/* The names with the word in them that the fewest files have or are below. False if those aren't fewer than so many. */
static bool with_the_rarest(run *r, const words *all, size_t most, names *rarest) {
    const table *t = r->v->names;
    /* The one in the fewest places is most likely the rarest, and the others only have to be found worse. */
    word_places *places = TAKE(r->in, word_places, all->n);
    for (uint32_t i = 0; i < all->n; i++) {
        const word *w = all->at + i;
        places[i] = (word_places){TAKE(r->in, stretch, w->ways.n), 0, i};
        for (uint32_t k = 0; k < w->ways.n; k++) {
            stretch s = places[i].at[k] = find_places(t, w->ways.at[k].text, w->ways.at[k].n);
            places[i].n += s.to - s.from;
        }
    }
    qsort(places, all->n, sizeof *places, by_how_many);
    bool any = false;
    for (uint32_t i = 0; i < all->n; i++) {
        names some = {0};
        uint64_t *seen = ZEROS(r->in, uint64_t, t->len / 64 + 1);
        size_t count = 0;
        for (uint32_t k = 0; k < all->at[places[i].number].ways.n; k++)
            for (size_t at = places[i].at[k].from; at < places[i].at[k].to && count < most && spend(r->effort, 1); at++) {
                uint32_t name = name_at(t, t->order[at]);
                if (!put_in(seen, name)) continue;
                ADD(r->in, &some, name);
                count++;
                for (uint32_t e = t->ids_from[name], n = 0; e < t->ids_from[name + 1] && n < most && spend(r->effort, 1); e++, n++)
                    count += 1 + t->below[t->ids[e]];
            }
        if (count < most) most = count, *rarest = some, any = true;
    }
    return any;
}

/* Everything with one of these names, and all that is below it. */
static void take_any(run *r, const words *all, const names *some, bool below, known *k) {
    const view *v = r->v;
    const table *t = v->names;
    uint32_t limit = worst(&r->top), least = 0, of = NONE, from = 0;
    uint32_t *here = TAKE(r->in, uint32_t, all->n), *least_each = TAKE(r->in, uint32_t, all->n), each = work_of(all);
    for (uint32_t i = 0; i < all->n; i++) least += least_each[i] = least_of(all->at + i);
    names starts = {0};
    finds f = {0};
    for (uint32_t i = 0; i < some->n; i++)
        for (uint32_t e = t->ids_from[some->at[i]]; e < t->ids_from[some->at[i] + 1]; e++)
            ADD(r->in, &starts, t->at[t->ids[e]]);
    sort_numbers(r->in, &starts, t->entries);
    for (uint32_t i = 0; i < starts.n; i++) {
        uint32_t end = starts.at[i] + 1 + t->below[t->nested[starts.at[i]]];
        for (uint32_t at = (uint32_t)max_of(starts.at[i], from); at < end && spend(r->effort, 1); at++) {
            /* Most of them can't be among the best wherever the words are, or don't even have the letters. */
            uint32_t cost = t->nested_costs[at], letters = t->nested_letters[at];
            if (least + cost >= limit) continue;
            bool any = below;
            for (uint32_t n = 0; n < all->n && !any; n++) any = any_may_be_in(all->at + n, letters);
            if (!any) continue;
            /* What can't be in the name has to be above, and seldom is. */
            uint32_t id = t->nested[at];
            spot s = v->list->spots[id];
            bool missing = false;
            for (uint32_t n = 0; n < all->n && !missing; n++)
                missing = !any_may_be_in(all->at + n, letters) &&
                          in_above(v, all->at + n, n, all->at[n].above_n + 1, s.folder, k) == NONE;
            if (missing) continue;
            if (s.name != of && spend(r->effort, each)) in_name_each(r, all, t, of = s.name, here);
            if (s.name != of) break;
            cost += length_cost(t, s.name);
            uint32_t fits = cost;
            for (uint32_t n = 0; n < all->n; n++) fits += (uint32_t)min_of(here[n], ABOVE + least_each[n]);
            if (fits >= limit || !spend(r->effort, all->n)) continue;
            uint32_t words_cost = total(r, all, here, id, below, k);
            if (words_cost != NONE) ADD(r->in, &f, (found){words_cost + cost, id});
        }
        from = (uint32_t)max_of(from, end);
    }
    take_finds(r, &f);
}

/* Looks at each that is left. */
static void look_at_left(run *r, const words *all, known *k) {
    const view *v = r->v;
    const table *t = v->names;
    uint32_t limit = worst(&r->top), least = 0, of = NONE, *here = TAKE(r->in, uint32_t, all->n), each = work_of(all);
    for (uint32_t i = 0; i < all->n; i++) least += least_of(all->at + i);
    finds f = {0};
    for (uint32_t i = 0; i <= t->entries / 64; i++)
        for (uint64_t bits = r->left[i]; bits && spend(r->effort, 1); bits &= bits - 1) {
            uint32_t id = i * 64 + (uint32_t)__builtin_ctzll(bits), name = v->list->spots[id].name;
            uint32_t own = t->nested_costs[t->at[id]] + length_cost(t, name);
            if (least + own >= limit) continue;
            if (name != of) {
                if (!spend(r->effort, each)) break;
                in_name_each(r, all, t, of = name, here);
            }
            uint32_t cost = total(r, all, here, id, false, k);
            if (cost != NONE) ADD(r->in, &f, (found){cost + own, id});
        }
    take_finds(r, &f);
}

/* The likeliest of what is left, if nothing was typed but words that aren't wanted. */
static void take_left(run *r, const words *all, known *k) {
    const table *t = r->v->names;
    if (!r->left) mark_left(r);
    uint64_t *seen = ZEROS(r->in, uint64_t, t->len / 64 + 1);
    finds names = {0};
    for (uint32_t i = 0; i <= t->entries / 64; i++)
        for (uint64_t bits = r->left[i]; bits; bits &= bits - 1) {
            uint32_t id = i * 64 + (uint32_t)__builtin_ctzll(bits), name = r->v->list->spots[id].name;
            if (put_in(seen, name)) ADD(r->in, &names, (found){best_of(t, name) + length_cost(t, name), name});
        }
    for (uint32_t i = names.n / 2; i--;) sink(names.at, names.n, i);
    for (uint32_t n = names.n; n && names.at->cost < worst(&r->top); sink(names.at, n, 0)) {
        uint32_t name = names.at->id, none = 0;
        *names.at = names.at[--n];
        take_files(r, all, &none, t, name, length_cost(t, name), NONE, k);
    }
}

/* Finds what has all of these, at least one in its name and the others there or above. */
static void pass(run *r, const words *all) {
    known *k = &r->spare;
    if (!spend(r->effort, 100)) return;
    look_at_fresh(r, all, false, k);
    if (r->v->names->len) {
        names some = {0};
        bool alone = all->n == 1 && is_only_name(all->at), any = alone && all->at->ways.n == 1 && !all->at->ways.at->n;
        if (is_little_left(r)) look_at_left(r, all, k);
        else if (alone) {
            if (best_first(r, all, any ? MANY_FILES / 8 : SIZE_MAX, k)) ;
            else if (is_little_left(r)) look_at_left(r, all, k);
            else take_left(r, all, k);
        }
        /* Whatever has them all has the rarest one, so all that has that is looked at. If that is much, enough good ones
         * are found sooner from the best one on. If they aren't after a while, few have them all. */
        else if (with_the_rarest(r, all, MANY_FILES, &some)) take_any(r, all, &some, false, k);
        else if (best_first(r, all, MANY_FILES / 8, k)) ;
        else if (is_little_left(r)) look_at_left(r, all, k);
        else {
            with_the_rarest(r, all, SIZE_MAX, &some);
            take_any(r, all, &some, false, k);
        }
    }
    forget(k);
}

/* The same words. Those can be changed. */
static words copy_words(arena *a, const words *all) {
    words new = {TAKE(a, word, all->n), all->n, all->n};
    for (uint32_t i = 0; i < all->n; i++) {
        new.at[i] = all->at[i];
        way *ways = TAKE(a, way, all->at[i].ways.n);
        new.at[i].ways.at = memcpy(ways, all->at[i].ways.at, all->at[i].ways.n * sizeof(way));
        new.at[i].ways.room = all->at[i].ways.n;
    }
    return new;
}

static void pass_one(run *r, const uint8_t *text, uint32_t n, uint32_t cost) {
    word w = plain_word(r->in, text, n, cost);
    pass(r, &(words){&w, 1, 1});
}

/* Of a number no person made up, as in "S0095447023000781", somebody may still know a part. The names with the longest word
 * in them, however it is written, are found by going through all there are. */
static void pass_anywhere(run *r, const words *all) {
    const table *t = r->v->names;
    words changed = copy_words(r->in, all);
    const word *longest = NULL;
    uint32_t len = 0;
    for (uint32_t i = 0; i < changed.n; i++) {
        word *w = changed.at + i;
        if (!(w->anywhere = may_be_in_number(w))) continue;
        uint32_t least = NONE;
        for (uint32_t k = 0; k < w->ways.n; k++) least = (uint32_t)min_of(least, w->ways.at[k].n);
        if (!longest || least > len) longest = w, len = least;
    }
    if (!longest) return;
    known *k = &r->spare;
    look_at_fresh(r, &changed, false, k);
    names some = {0};
    uint64_t *seen = ZEROS(r->in, uint64_t, t->len / 64 + 1);
    for (uint32_t i = 0; i < longest->ways.n && spend(r->effort, t->text_len / 32); i++) {
        const way *way = longest->ways.at + i;
        for (const uint8_t *at = t->text, *end = at + t->text_len; at < end; at++) {
            if (!(at = memmem(at, (size_t)(end - at), way->text, way->n)) || !spend(r->effort, 4)) break;
            uint32_t name = name_at(t, (uint32_t)(at - t->text));
            if (put_in(seen, name)) ADD(r->in, &some, name);
            at = t->text + t->first[name + 1] - 1;
        }
    }
    if (some.n) take_any(r, &changed, &some, false, k);
    forget(k);
}

/* ---- With typos ---- */

typedef MANY(str) texts;

static bool is_among(const texts *all, str one) {
    for (uint32_t i = 0; i < all->n; i++)
        if (same(all->at[i], one)) return true;
    return false;
}

/* Looks for words that are this but for one typo, or just this if `itself`. */
typedef struct {
    arena *in;
    effort *effort;
    const table *t;
    str word;
    bool itself;
    texts *to;
} starts_run;

static bool is_start_of_some(const table *t, str start, effort *e) {
    stretch s = find_places(t, (const uint8_t *)start.at, start.n);
    for (size_t i = s.from; i < s.to && spend(e, 4); i++)
        if (is_start(t, t->order[i])) return true;
    return false;
}

static void try_start(const starts_run *s, str there) {
    if (!is_one_off(s->word, there) && !(s->itself && same(s->word, there))) return;
    if (!spend(s->effort, 4 + s->to->n / 2) || is_among(s->to, there)) return;
    if (s->t->is_all && !is_start_of_some(s->t, there, s->effort)) return;
    ADD(s->in, s->to, (str){copy_of(s->in, there), there.n});
}

static void try_joined(const starts_run *s, const uint8_t *front, size_t n, const uint8_t *some, size_t many,
                       const uint8_t *back, size_t rest) {
    uint8_t there[LONGEST + 2];
    memcpy(there, front, n), memcpy(there + n, some, many), memcpy(there + n + many, back, rest);
    try_start(s, (str){(char *)there, n + many + rest});
}

static bool may_start(const table *t, uint64_t number) {
    uint64_t these;
    size_t at = bits_of(number, t->starts_len, &these);
    return (atomic_load_explicit(&t->starts[at], memory_order_relaxed) & these) == these;
}

static void add_starts(arena *a, effort *e, const table *t, str typed, bool itself, texts *to) {
    starts_run s = {a, e, t, typed, itself, to};
    size_t n = typed.n;
    const uint8_t *w = (const uint8_t *)typed.at;
    if (!t->is_all) {
        for (uint32_t at = 0; at < t->text_len; at++) {
            if (!is_start(t, at)) continue;
            str most = start_at(t, at, n + 1);
            for (size_t len = n - (n > 0); len <= most.n; len++) try_start(&s, (str){most.at, len});
        }
        return;
    }
    if (n > LONGEST) return;
    /* The number of all up to each place, and of what is from there on. */
    uint64_t up_to[LONGEST + 2] = {0}, from[LONGEST + 2] = {0};
    for (size_t i = 0; i < n; i++) up_to[i + 1] = with_code(up_to[i], w[i], i);
    for (size_t i = 0; i < n; i++) from[i] = up_to[n] - up_to[i];
    if (may_start(t, up_to[n])) try_start(&s, typed);
    for (size_t i = 0; i <= n; i++) {
        for (int c = 0; c < t->codes_n; c++) {
            const uint8_t *code = t->codes + c;
            uint64_t number = with_code(up_to[i], *code, i);
            if (may_start(t, number + from[i] * BY)) try_joined(&s, w, i, code, 1, w + i, n - i);
            if (i < n && may_start(t, number + from[i + 1])) try_joined(&s, w, i, code, 1, w + i + 1, n - i - 1);
        }
        if (i < n && may_start(t, up_to[i] + from[i + 1] * OFF)) try_joined(&s, w, i, w, 0, w + i + 1, n - i - 1);
        if (i + 1 < n && may_start(t, with_code(with_code(up_to[i], w[i + 1], i), w[i], i + 1) + from[i + 2]))
            try_joined(&s, w, i, (uint8_t[]){w[i + 1], w[i]}, 2, w + i + 2, n - i - 2);
    }
}

/* Adds what starts like one of these and has no more than so many typos. */
static void add_like(arena *a, effort *e, const table *t, const texts *starts, str typed, size_t most, texts *to) {
    for (uint32_t i = 0; i < starts->n; i++) {
        str start = starts->at[i], before = {0};
        stretch s = t->is_all ? find_places(t, (const uint8_t *)start.at, start.n) : (stretch){0, t->text_len};
        for (size_t k = s.from; k < s.to && spend(e, 8); k++) {
            size_t at = t->is_all ? t->order[k] : k;
            if (!t->is_all && (!is_place(t, at) || compare_at(t, (uint32_t)at, 0, (const uint8_t *)start.at, start.n))) continue;
            str there = start_at(t, at, typed.n + most);
            if (before.at && same(there, before)) continue;
            before = there;
            if (!spend(e, typed.n * there.n / 8 + to->n / 2)) return;
            size_t n = like(typed, there, most);
            if (n && !is_among(to, (str){there.at, n})) ADD(a, to, (str){there.at, n});
        }
    }
}

/* Where to cut a word, but not in the middle of a character. */
static size_t cut_at(str w, size_t at) {
#define ENDS(i) ((i) >= w.n || (w.at[i] & 0xC0) != 0x80)
    for (size_t i = at; i <= LONGEST; i++)
        if (ENDS(i)) return min_of(i, w.n);
    for (size_t i = at; i--;)
        if (ENDS(i)) return min_of(i, w.n);
#undef ENDS
    return 0;
}

/* What is in some of the names that is this word but for one typo, or for two of which no more than one is in its first
 * half. */
static texts almost(arena *a, effort *e, const view *v, str typed, size_t most) {
    texts all = {0}, starts = {0};
    const table *both[] = {v->names, &v->fresh};
    if (most > 1) {
        str half = {typed.at, cut_at(typed, max_of(SHORTEST, min_of(typed.n / 2, LONGEST)))};
        for (int i = 0; i < 2; i++) add_starts(a, e, both[i], half, true, &starts);
        for (int i = 0; i < 2; i++) add_like(a, e, both[i], &starts, typed, 2, &all);
        return all;
    }
    str start = {typed.at, cut_at(typed, LONGEST)};
    for (int i = 0; i < 2; i++) add_starts(a, e, both[i], start, false, start.n < typed.n ? &starts : &all);
    if (start.n == typed.n) return all;
    /* The typo is there, or behind what is looked up. */
    ADD(a, &starts, start);
    for (int i = 0; i < 2; i++) add_like(a, e, both[i], &starts, typed, 1, &all);
    return all;
}

static str typed_text(const word *w) { return (str){(const char *)w->ways.at->text, w->ways.at->n}; }

/* Adds what else the word may have been, with so many typos in it. Whether there is anything like it. */
static bool add_typos(run *r, word *w, uint32_t most) {
    if (typos_in(w) < most) return false;
    str typed = typed_text(w);
    texts like = almost(r->in, r->effort, r->v, typed, most);
    for (uint32_t k = 0; k < like.n; k++) {
        uint32_t cost = TYPO + (most > 1 ? SECOND_TYPO : 0) + (*like.at[k].at == *typed.at ? 0 : FIRST_LETTER);
        ADD(r->in, &w->ways, new_way((const uint8_t *)like.at[k].at, (uint32_t)like.at[k].n, cost));
    }
    return like.n;
}

/* With so many typos in one of the words. */
static void with_typos(run *r, const words *all, uint32_t most) {
    for (uint32_t i = 0; i < all->n; i++) {
        words changed = copy_words(r->in, all);
        word *w = changed.at + i;
        uint32_t before = w->ways.n;
        if (!add_typos(r, w, most)) continue;
        /* Without those it was looked for already. */
        w->ways.at += before, w->ways.n -= before;
        pass(r, &changed);
    }
}

/* With a typo in more than one of the words. */
static void with_typos_in_some(run *r, const words *all) {
    words changed = copy_words(r->in, all);
    uint32_t some = 0;
    for (uint32_t i = 0; i < all->n; i++) some += add_typos(r, changed.at + i, 1);
    if (some > 1) pass(r, &changed);
}

/* The words with what else each of them may have been. False if that is nothing. */
static bool all_with_typos(run *r, const words *all, words *changed) {
    bool any = false;
    *changed = copy_words(r->in, all);
    for (uint32_t i = 0; i < all->n; i++) any |= add_typos(r, changed->at + i, 1) || add_typos(r, changed->at + i, 2);
    return any;
}

/* ---- With only some of the letters ---- */

/* Which names are looked at one by one. */
typedef enum { THOSE_IN_PIECES, THE_LIKELY, ALL_KNOWN } which;

static bool is_vowel(uint8_t c) { return c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u'; }

static bool is_app_name(str name) { return name.n > 4 && name.at[name.n - 4] == DOT && ends_with(name, "app", 3); }

/* A few letters of each word of a name. */
static uint32_t pieces_cost(const table *t, str typed, uint32_t name) {
    for (size_t i = 0; i < typed.n; i++)
        if (!letter_bit((uint8_t)typed.at[i])) return NONE;
    pieces_work w = {t, folded_name(t, name), t->first[name], MOST_STEPS};
    in_pieces p = pieces_of(&w, typed, 0, MOST_PIECES);
    if (p.pieces == NONE) return NONE;
    /* The first letters of an app are its nickname, all of them or as many as somebody types: "fc" is Final Cut Pro. */
    uint32_t cost = !p.skipped && is_app_name(w.text) ? APP_INITIALS : p.skipped + p.after ? IN_PIECES : INITIALS;
    return cost + (p.pieces + p.after + 2 * p.skipped) * PIECE / 2;
}

/* Letters in order, wherever they are. Nobody looks for junk that way. Every long name has some letters somewhere, so no
 * more than one of its words may be left out in between, and not much of the others. */
static uint32_t letters_cost(const table *t, str typed, uint32_t name, which those) {
    str text = folded_name(t, name);
    const char *end = text.at + text.n;
    uint32_t best = NONE;
    for (const char *start = text.at; start < end && (start = memchr(start, *typed.at, (size_t)(end - start))); start++) {
        bool begins = has_bit(t->begins, t->first[name] + (size_t)(start - text.at)), only_vowels = true;
        if (!begins && those == THE_LIKELY) continue;
        const char *at = start + 1;
        uint32_t gaps = 0, left_out = 0, words = 0;
        for (size_t i = 1; i < typed.n; i++) {
            const char *next = memchr(at, typed.at[i], (size_t)(end - at));
            if (!next) return best;
            gaps += next > at;
            if (!has_bit(t->begins, t->first[name] + (size_t)(next - text.at))) left_out += (uint32_t)(next - at);
            for (; at < next; at++) {
                only_vowels = only_vowels && is_vowel((uint8_t)*at);
                words += has_bit(t->begins, t->first[name] + (size_t)(at - text.at));
            }
            at = next + 1;
        }
        uint32_t far = (uint32_t)((size_t)(at - start) - typed.n);
        if (words > 1 || left_out > 2 * typed.n) continue;
        uint32_t cost = (only_vowels ? INITIALS : LETTERS) + (start == text.at ? 0 : begins ? AT_WORD : INSIDE) +
                        (gaps * 2 + far) * PIECE / 8;
        best = (uint32_t)min_of(best, cost);
    }
    return best;
}

typedef struct {
    uint32_t cost, name, own;
} named;

static int by_named(const void *a, const void *b) {
    const named *x = a, *y = b;
    return x->cost != y->cost ? (x->cost > y->cost) - (x->cost < y->cost) : (x->name > y->name) - (x->name < y->name);
}

typedef struct {
    arena *in;
    effort *effort;
    const table *t;
    str typed;
    which those;
    uint32_t letters, least, worst;
    MANY(named) found;
} names_run;

static void look_at_name(names_run *n, uint32_t name) {
    const table *t = n->t;
    if (n->letters & ~t->letters[name]) return;
    uint32_t best = best_of(t, name);
    if (best == UINT16_MAX || best + n->least >= n->worst || !spend(n->effort, 10)) return;
    uint32_t cost = n->those == THOSE_IN_PIECES ? pieces_cost(t, n->typed, name) : letters_cost(t, n->typed, name, n->those);
    if (cost != NONE) ADD(n->in, &n->found, (named){cost + best + length_cost(t, name), name, cost});
}

/* Those people know that may have it in a few pieces that each start a word. */
static void look_in_rows(names_run *n) {
    enum { AT_ONCE = 64 };
    const table *t = n->t;
    for (size_t i = 0; i < n->typed.n; i++)
        if (letter_number((uint8_t)n->typed.at[i]) < 0) return;
    int first = letter_number((uint8_t)n->typed.at[0]);
    for (size_t from = 0; from < t->width && spend(n->effort, AT_ONCE); from += AT_ONCE) {
        size_t some = min_of(AT_ONCE, t->width - from);
        uint64_t left[AT_ONCE];
        memcpy(left, t->rows + (size_t)first * t->width + from, some * 8);
        for (size_t i = 1, last = (size_t)first; i < n->typed.n; i++) {
            int it = letter_number((uint8_t)n->typed.at[i]);
            const uint64_t *one = t->rows + (size_t)it * t->width + from;
            const uint64_t *two = t->rows + (size_t)row_of_two((int)last, it) * t->width + from;
            for (size_t k = 0; k < some; k++) left[k] &= one[k] | two[k];
            last = (size_t)it;
        }
        for (size_t k = 0; k < some; k++)
            for (uint64_t bits = left[k]; bits; bits &= bits - 1)
                look_at_name(n, t->known[(from + k) * 64 + (size_t)__builtin_ctzll(bits)]);
    }
}

/* The letters that are in there and not in something no person made up. */
static uint32_t sound_letters(const table *t, uint32_t name) {
    uint32_t letters = 0;
    for (uint32_t at = t->first[name]; at < t->first[name + 1]; at++)
        if (!has_bit(t->made_up, at)) letters |= letter_bit(t->text[at]);
    return letters;
}

static void look_at_those(names_run *n) {
    const table *t = n->t;
    if (!t->is_all) {
        for (uint32_t name = 0; name < t->len; name++)
            if (best_of(t, name) < KNOWN && (n->those != ALL_KNOWN || !(n->letters & ~sound_letters(t, name))))
                look_at_name(n, name);
    } else if (n->those == THOSE_IN_PIECES) look_in_rows(n);
    else if (n->those == THE_LIKELY) {
        for (uint32_t i = 0; i < t->likely_n && t->likely[i].cost + n->least < n->worst; i++)
            if (!(n->letters & ~t->likely[i].letters)) look_at_name(n, t->likely[i].name);
    } else
        for (uint32_t i = 0; i < t->known_n && spend(n->effort, 1); i++)
            if (!(n->letters & ~t->known_letters[i])) look_at_name(n, t->known[i]);
}

/* Looks at names one by one for one of the words, and for the others there and above. */
static void each_name(run *r, const words *all, which those) {
    /* The word may be in a folder above as well, for less. */
    uint32_t above = all->n == 1 && is_only_name(all->at) ? NONE : ABOVE;
    uint32_t *here = TAKE(r->in, uint32_t, all->n), each = work_of(all);
    for (uint32_t anchor = 0; anchor < all->n; anchor++) {
        const word *w = all->at + anchor;
        if (!may_differ(w) || w->ways.at->n < 2) continue;
        known *k = &r->spare;
        const table *both[] = {&r->v->fresh, r->v->names};
        for (int i = 0; i < 2; i++) {
            const table *t = both[i];
            names_run n = {.in = r->in, .effort = r->effort, .t = t, .typed = typed_text(w), .those = those, .letters = w->ways.at->letters};
            n.least = (uint32_t)min_of(APP_INITIALS, above), n.worst = worst(&r->top);
            look_at_those(&n);
            if (n.found.n) qsort(n.found.at, n.found.n, sizeof(named), by_named);
            finds f = {0};
            for (uint32_t j = 0; j < n.found.n; j++) {
                named it = n.found.at[j];
                if (it.cost - it.own + min_of(it.own, above) >= worst(&r->top)) continue;
                if (!spend(r->effort, each)) break;
                in_name_each(r, all, t, it.name, here);
                here[anchor] = it.own;
                uint32_t more = length_cost(t, it.name);
                if (t->is_all) {
                    take_files(r, all, here, t, it.name, more, KNOWN, k);
                    continue;
                }
                /* Each of those has a name of its own here, even if it is the same. */
                uint32_t cost = total(r, all, here, t->ids[it.name], false, k);
                if (cost != NONE) ADD(r->in, &f, (found){cost + t->costs[it.name] + more, t->ids[it.name]});
            }
            take_finds(r, &f);
        }
        forget(k);
    }
}

/* ---- What else could be meant ---- */

/* Where all the words are in the folders above. */
static void below_all(run *r, const words *all) {
    words changed = copy_words(r->in, all);
    for (uint32_t i = 0; i < changed.at->ways.n; i++) changed.at->ways.at[i].cost += INNER;
    look_at_fresh(r, &changed, true, &r->spare);
    names some = {0};
    if (r->v->names->len && with_the_rarest(r, &changed, SIZE_MAX, &some)) take_any(r, &changed, &some, true, &r->spare);
    forget(&r->spare);
}

/* One of the words may be of no use. */
static void without_one(run *r, const words *all) {
    for (uint32_t i = 0; i < all->n; i++) {
        if (!all->at[i].loosely) continue;
        words others = copy_words(r->in, all);
        memmove(others.at + i, others.at + i + 1, (--others.n - i) * sizeof(word));
        for (uint32_t k = 0; k < others.at->ways.n; k++) others.at->ways.at[k].cost += LEFT_OUT;
        pass(r, &others);
    }
}

/* Little was found, so what is in the folders among it may help. */
static void what_is_inside(run *r) {
    const view *v = r->v;
    if (!has_few(r) || r->only.likely) return;
    finds all = in_order(&r->top, r->in);
    for (uint32_t i = 0; i < all.n; i++) {
        uint32_t folder = all.at[i].id, own = standing(v, folder);
        if (v->list->kinds[folder] != FOLDER) continue;
#define PUT_INSIDE(id) \
    if (total(r, &(words){0}, NULL, id, false, &r->spare) != NONE) { \
        uint32_t is = standing(v, id); \
        put(&r->top, all.at[i].cost + (is > own ? is - own : 0) + INNER, id); \
    }
        for (uint32_t id = NONE; (id = next_inside(v, folder, id)) != NONE && spend(r->effort, 2);) PUT_INSIDE(id)
        for (uint32_t k = 0; k < v->fresh.len; k++)
            if (v->list->spots[v->fresh.ids[k]].folder == folder) PUT_INSIDE(v->fresh.ids[k])
#undef PUT_INSIDE
    }
}

/* Whether what was found so far may not be what was meant: it is little, and hardly fits. */
static bool wants_more(const run *r, const words *all) {
    uint32_t good = USED + NEAR + TYPO * 2 / 3 + (all->n - 1) * ABOVE, is = best(&r->top);
    return (is >= good && has_few(r)) || is >= good + TYPO / 2;
}

/* Whether something was found that is called just that. */
static bool is_there(const run *r, str typed) {
    if (is_empty(r)) return false;
    const table *t = r->v->names, *fresh = &r->v->fresh;
    uint8_t *whole = memcpy(take(r->in, typed.n + 1), typed.at, typed.n);
    whole[typed.n] = END;
    stretch s = find_places(t, whole, typed.n + 1);
    for (size_t i = s.from; i < s.to; i++)
        if (t->first[name_at(t, t->order[i])] == t->order[i]) return true;
    for (uint32_t i = 0; i < fresh->len; i++)
        if (same(folded_name(fresh, i), typed)) return true;
    return false;
}

static bool has_no_vowels(const word *w) {
    str typed = typed_text(w);
    for (size_t i = 0; i < typed.n; i++)
        if (typed.at[i] < 'a' || typed.at[i] > 'z' || is_vowel((uint8_t)typed.at[i])) return false;
    return typed.n > 2 && may_differ(w);
}

static void search_all(run *r, const words *all) {
    if (!all->n) {
        pass_one(r, (const uint8_t *)"", 0, 0);
        return;
    }
    /* If there are only letters to go by. */
    bool alone = all->n == 1 && is_only_name(all->at) && may_differ(all->at);
    str typed = typed_text(all->at);
    const uint8_t *text = (const uint8_t *)typed.at;
    pass(r, all);
    r->effort->cut_short |= r->effort->left <= 0;
    if (is_nothing_left(r) && !r->v->fresh.len) return;
    if (is_empty(r)) pass_anywhere(r, all);
    /* Typed "main-window" for "MainWindow". */
    if (alone && memchr(text, GAP, typed.n)) {
        uint8_t *joined = take(r->in, typed.n);
        uint32_t n = 0;
        for (size_t i = 0; i < typed.n; i++)
            if (text[i] != GAP) joined[n++] = text[i];
        if (n) pass_one(r, joined, n, PIECE);
    }
    bool is_short = alone && typed.n <= FEW_LETTERS, no_vowels = false;
    if (is_short) each_name(r, all, THE_LIKELY);
    /* Whoever typed a whole name meant that one. */
    if (alone && !is_short && is_there(r, typed)) {
        /* Or the app that isn't quite called that, as "vscode". */
        each_name(r, all, THOSE_IN_PIECES);
        what_is_inside(r);
        return;
    }
    /* Several words that something has all of have no typos in them. */
    if (wants_more(r, all) && (all->n == 1 || is_empty(r))) with_typos(r, all, 1);
    if (alone || wants_more(r, all)) each_name(r, all, THOSE_IN_PIECES);
    for (uint32_t i = 0; i < all->n; i++) no_vowels |= has_no_vowels(all->at + i);
    if (no_vowels && wants_more(r, all)) each_name(r, all, ALL_KNOWN);
    if (is_empty(r)) with_typos(r, all, 2);
    if (is_empty(r) && all->n > 1) with_typos_in_some(r, all);
    if (is_empty(r) && alone && typed.n < LONGEST_NAME)
        /* The first part of it is a folder. */
        for (uint32_t i = 2; i + 1 < typed.n; i++) {
            if ((text[i] & 0xC0) == 0x80) continue;
            word two[] = {plain_word(r->in, text, i, IN_PIECES), plain_word(r->in, text + i, (uint32_t)typed.n - i, 0)};
            pass(r, &(words){two, 2, 2});
        }
    if (is_empty(r)) each_name(r, all, ALL_KNOWN);
    if (all->n > 1 && has_few(r)) {
        words changed;
        below_all(r, all);
        /* One has a typo in it, and of another one some letters are missing. */
        bool typos = is_empty(r) && all_with_typos(r, all, &changed);
        if (typos) each_name(r, &changed, ALL_KNOWN);
        bool none = is_empty(r);
        if (none) without_one(r, all);
        if (is_empty(r) && typos) without_one(r, &changed);
        if (none && !is_empty(r)) r->effort->lacks_one = true;
    }
    what_is_inside(r);
}

/* ---- One answer for each folder ---- */

static bool is_app(const list *l, uint32_t id) { return l->kinds[id] == FOLDER && what_it_says(name_of(l, id)) & IS_APP; }

/* Whether a folder has all of the words, one of them at the start of a word in its own name, and which of the folders from
 * this one up is the uppermost that has. NONE if none does. */
static uint32_t whole_answer(run *r, const question *q, uint32_t folder, map *seen, known *k) {
    const view *v = r->v;
    if (folder == NONE) return NONE;
    bool is_new;
    uint32_t *at = map_at(seen, folder, &is_new);
    if (!is_new) return *at;
    uint32_t answer = whole_answer(r, q, v->list->spots[folder].folder, seen, k), name;
    const table *t = names_of(v, folder, &name);
    for (uint32_t i = 0; answer == NONE && i < q->wanted.n; i++) {
        const words *all = q->wanted.at + i;
        if (!all->n || !spend(r->effort, work_of(all))) continue;
        uint32_t *here = in_name_each(r, all, t, name, NULL);
        bool starts = false;
        for (uint32_t w = 0; w < all->n; w++) starts |= here[w] < INSIDE && all->at[w].ways.at->n;
        if (starts && total(r, all, here, folder, false, k + i) != NONE) answer = folder;
    }
    return *map_at(seen, folder, NULL) = answer;
}

/* Whether its own name has something of what was typed, and not just a folder above. */
static bool names_some(run *r, const question *q, uint32_t id) {
    uint32_t name;
    const table *t = names_of(r->v, id, &name);
    for (uint32_t i = 0; i < q->wanted.n; i++)
        for (uint32_t w = 0; w < q->wanted.at[i].n; w++)
            if (in_name(t, q->wanted.at[i].at + w, name) != NONE) return true;
    return false;
}

/* A folder that is what was typed is one answer, with all that is in it: whoever sees it has found the rest, too. So it comes
 * first, then the best thing in it, and all others in there come after whatever else was found. A short list only has those
 * that are called so themselves. But for apps: nobody goes through "Applications" for "App Store". */
static finds one_for_each(run *r, const question *q, const finds *all) {
    known *k = TAKE(r->in, known, q->wanted.n);
    for (uint32_t i = 0; i < q->wanted.n; i++) k[i] = new_known(r->in, r->only.below);
    map seen = {.in = r->in}, shown = {.in = r->in};
    finds first = {0}, rest = {0};
    for (uint32_t i = 0; i < all->n; i++) {
        found it = all->at[i];
        uint32_t folder = whole_answer(r, q, r->v->list->kinds[it.id] == FOLDER ? it.id : r->v->list->spots[it.id].folder, &seen, k);
        /* How many of the folder are there: itself, and one in it. */
        uint32_t *many = folder == NONE ? NULL : map_at(&shown, folder, NULL);
        if (many && !*many) {
            /* Nobody means the folder that an app came in. */
            bool is_it = it.id != folder && is_app(r->v->list, it.id);
            if (is_it) ADD(r->in, &first, it);
            ADD(r->in, &first, (found){it.cost, folder});
            *many = is_it ? 2 : 1;
            if (is_it) continue;
        }
        if (it.id == folder || (many && r->only.likely && !names_some(r, q, it.id))) continue;
        if (!many || ++*many == 2 || is_app(r->v->list, it.id)) ADD(r->in, &first, it);
        else ADD(r->in, &rest, it);
    }
    for (uint32_t i = 0; i < rest.n; i++) ADD(r->in, &first, rest.at[i]);
    return first;
}

static run found_for(arena *a, const view *v, const question *q, only o, size_t most, effort *e) {
    run r = {.in = a, .v = v, .effort = e, .only = o, .not_these = q->not_these,
             .barred = new_known(a, o.below), .spare = new_known(a, o.below)};
    r.top = (top){.in = a, .most = most, .costs = {.in = a}};
    for (uint32_t i = 0; i < q->wanted.n; i++) search_all(&r, q->wanted.at + i);
    /* These are several searches, as for "a | 'b", and another one may have found what has all of its words. */
    if (q->wanted.n > 1) e->lacks_one = false;
    return r;
}

/* Whatever the case, and with 2 before 10, but apps come first, and the later one of two versions. */
static int by_name(str a, str b) {
    bool apps = ends_with(a, ".app", 4);
    if (apps != ends_with(b, ".app", 4)) return apps ? -1 : 1;
#define IS_DIGIT(s) ((s).n && *(s).at >= '0' && *(s).at <= '9')
#define ON(s) (s).at++, (s).n--
    while (a.n && b.n) {
        if (!IS_DIGIT(a) || !IS_DIGIT(b)) {
            int is = (uint8_t)small(*a.at) - (uint8_t)small(*b.at);
            if (is) return is;
            ON(a), ON(b);
            continue;
        }
        while (a.n && *a.at == '0') ON(a);
        while (b.n && *b.at == '0') ON(b);
        int is = 0;
        for (; IS_DIGIT(a) && IS_DIGIT(b); ON(a), ON(b))
            if (!is) is = *a.at - *b.at;
        /* The longer one is more. */
        if (IS_DIGIT(a) || IS_DIGIT(b)) is = IS_DIGIT(a) ? 1 : -1;
        if (is) return apps ? -is : is;
    }
#undef ON
#undef IS_DIGIT
    return (a.n > 0) - (b.n > 0);
}

/* Of two that fit as well, a folder comes first, and then the one that was changed last. Apps are by name. */
static int newer(const list *l, uint32_t a, uint32_t b) {
    if ((l->kinds[a] == FOLDER) != (l->kinds[b] == FOLDER) && !is_app(l, a) && !is_app(l, b)) return l->kinds[a] == FOLDER ? -1 : 1;
    int64_t is = modified(l, a), other = modified(l, b);
    return is_app(l, a) || is_app(l, b) || is == other ? by_name(name_of(l, a), name_of(l, b)) : is > other ? -1 : 1;
}

static void show_in_order(arena *a, const list *l, finds *all) {
    found *room = TAKE(a, found, all->n);
    for (uint32_t from = 0, to; from < all->n; from = to) {
        for (to = from + 1; to < all->n && all->at[to].cost == all->at[from].cost;) to++;
        /* By halves that are in order already. */
        for (uint32_t each = 1; each < to - from; each *= 2) {
            for (uint32_t at = from; at < to; at += 2 * each) {
                uint32_t i = at, half = (uint32_t)min_of(at + each, to), k = half, end = (uint32_t)min_of(at + 2 * each, to);
                for (uint32_t n = at; n < end; n++) {
                    bool first = k == end ||
                                 (i < half && newer(l, all->at[i].id, all->at[k].id) <= 0);
                    room[n] = first ? all->at[i++] : all->at[k++];
                }
            }
            memcpy(all->at + from, room + from, (to - from) * sizeof(found));
        }
    }
}

/* The same without a look at the folders, for tests. */
static finds search_only(arena *a, const view *v, const question *q, only o, size_t most, effort *e) {
    run r = found_for(a, v, q, o, most, e);
    return in_order(&r.top, a);
}

/* So many are looked at, so that a folder with hundreds of things of one name leaves room for others. */
enum { LOOKED_AT = 500 };

/* What costs so much more than the best is nothing that anybody meant. Measured: nothing that was looked for is lost once
 * all is typed, and four of five rows go that nobody had a use for. */
enum { UNLIKELY = 120 };

static void only_likely(finds *all) {
    uint32_t best = NONE, n = 0;
    for (uint32_t i = 0; i < all->n; i++) best = min_of(best, all->at[i].cost);
    for (uint32_t i = 0; i < all->n; i++)
        if (all->at[i].cost - best <= UNLIKELY) all->at[n++] = all->at[i];
    all->n = n;
}

/* What programs keep for themselves is an answer when there is no other. It comes last by itself, as it costs so much. */
static void leave_programs(const view *v, finds *all) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < all->n; i++)
        if (standing(v, all->at[i].id) < PROGRAMS) all->at[n++] = all->at[i];
    if (n) all->n = n;
}

/* The best `most` of what was probably meant, as it is shown. With nothing typed, all that is left. */
static finds search(arena *a, const view *v, const question *q, only o, size_t most, effort *e) {
    bool no_programs = o.no_programs;
    o.no_programs = false;
    /* The first ones are the same however many are wanted. */
    run r = found_for(a, v, q, o, max_of(most, LOOKED_AT), e);
    finds all = in_order(&r.top, a);
    show_in_order(a, v->list, &all);
    all = one_for_each(&r, q, &all);
    if (no_programs) leave_programs(v, &all);
    if (o.likely) only_likely(&all);
    all.n = (uint32_t)min_of(all.n, most);
    return all;
}

/* ---- Making one ---- */

/* So many later ones are too many. */
enum { STALE = 2048 };

/* What was opened, and when. */
typedef struct {
    str path;
    int64_t at;
} opening;
typedef MANY(opening) openings;

/* Which ones those are. */
static uses find_used(arena *a, const view *v, const openings *opened) {
    uses all = {0};
    trail way = {0};
    uint32_t id;
    for (uint32_t i = 0; i < opened->n; i++)
        if (find_path(v, &way, opened->at[i].path, &id) && id != NONE) ADD(a, &all, (use){id, opened->at[i].at});
    return all;
}

/* The first so many things of a list. */
static view *new_view(list *l, uint32_t n, int64_t now, const openings *opened) {
    view *v = must(calloc(1, sizeof *v));
    arena a = {0};
    /* Only to look up what was opened. */
    table tree = {.entries = n};
    nest(&tree, &a, l);
    atomic_fetch_add(&l->users, 1);
    *v = (view){.users = 1, .list = l, .names = &tree, .from = n, .n = n, .made = now};
    v->gone = gone_now(&v->in, l, n);
    uses used = find_used(&a, v, opened);
    v->names = new_table(l, n, now, &used);
    drop(&a);
    return v;
}

/* The same with what was added since, and what was used. NULL if so much is new that it is better to start over. */
static view *renewed(const view *old, int64_t now, const openings *opened) {
    uint32_t n = how_many(old->list), new = n - old->from;
    if (new > STALE) return NULL;
    view *v = must(calloc(1, sizeof *v));
    *v = (view){.users = 1, .list = old->list, .names = old->names, .from = old->from, .n = n, .made = old->made};
    v->gone = gone_now(&v->in, v->list, n);
    atomic_fetch_add(&v->list->users, 1), atomic_fetch_add(&v->names->users, 1);
    uses used = find_used(&v->in, v, opened);
    uint32_t *ids = TAKE(&v->in, uint32_t, new + used.n), count = new, k = new;
    for (uint32_t i = 0; i < new; i++) ids[i] = v->from + i;
    for (uint32_t i = 0; i < used.n; i++)
        if (used.at[i].at >= v->made && used.at[i].id < v->from) ids[count++] = used.at[i].id;
    if (count > new) qsort(ids + new, count - new, sizeof *ids, by_number);
    for (uint32_t i = new; i < count; i++)
        if (i == new || ids[i] != ids[i - 1]) ids[k++] = ids[i];
    if (k > STALE) {
        let_go_of_view(v);
        return NULL;
    }
    habits h = habits_of(&v->in, v->list, now, &used);
    v->fresh = table_of_few(&v->in, &h, ids, k);
    return v;
}

#endif
