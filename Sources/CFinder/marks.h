/* Which letters of something that was found were meant, to highlight them. */
#ifndef FINDER_MARKS_H
#define FINDER_MARKS_H

#include "search.h"

/* Places in the text of the names. */
typedef MANY(uint32_t) places;

/* A path, from its last name to its first one. */
typedef struct {
    arena *in;
    effort *effort;
    table names;
    places found;
    /* For each number of parts of a word and each name: those parts aren't there from that name on. */
    bool *not_there;
} marking;

static void add_places(marking *m, uint32_t from, uint32_t to) {
    for (; from < to; from++) ADD(m->in, &m->found, from);
}

/* The first so many parts of the word, somewhere from this name on. */
static bool mark_above(marking *m, const word *w, uint32_t parts, uint32_t from) {
    uint32_t len = m->names.len, to = w->loosely ? len : (uint32_t)min_of(from + 1, len), at;
    if (!parts) return !w->from_top || from == len;
    bool *no = m->not_there + (size_t)parts * (len + 1) + from;
    for (uint32_t n = from; n < to && !*no; n++) {
        if (best_place(&m->names, w->above + parts - 1, w, n, &at) == NONE || !mark_above(m, w, parts - 1, n + 1)) continue;
        add_places(m, at, at + w->above[parts - 1].n);
        return true;
    }
    return !(*no = true);
}

/* In the first name that has it, with what is before the last slash above it. */
static bool mark_exactly(marking *m, const word *w) {
    if (!spend(m->effort, (size_t)w->ways.n * m->names.len + w->ways.at->n / 16)) return false;
    if (w->above_n) m->not_there = ZEROS(m->in, bool, (size_t)(w->above_n + 1) * (m->names.len + 1));
    for (uint32_t name = 0; name < m->names.len; name++) {
        uint32_t best = NONE, from = 0, to = 0, at;
        for (uint32_t i = 0; i < w->ways.n; i++) {
            const way *way = w->ways.at + i;
            uint32_t cost = best_place(&m->names, way, w, name, &at);
            if (cost == NONE || cost + way->cost >= best) continue;
            best = cost + way->cost, from = at, to = at + way->n - (way->n && !way->text[way->n - 1]);
        }
        if (best == NONE || !mark_above(m, w, w->above_n, name + 1)) continue;
        add_places(m, from, to);
        return true;
    }
    return false;
}

static bool mark_text(marking *m, str text) {
    word w = plain_word(m->in, (const uint8_t *)text.at, (uint32_t)text.n, 0);
    return mark_exactly(m, &w);
}

/* What of the second is in the first one too, if they are the same but for so many typos. */
static bool mark_same(arena *in, str a, str b, uint32_t at, uint32_t typos, places *to) {
    for (; a.n && b.n && *a.at == *b.at; a.at++, a.n--, b.at++, b.n--) ADD(in, to, at++);
    if (!a.n && !b.n) return true;
    if (!typos) return false;
    bool swapped = a.n > 1 && b.n > 1 && a.at[0] == b.at[1] && a.at[1] == b.at[0], any = false;
    static const uint8_t WAYS[][2] = {{2, 2}, {1, 1}, {1, 0}, {0, 1}};
    places best = {0};
    for (int k = !swapped; k < 4; k++) {
        size_t i = WAYS[k][0], j = WAYS[k][1];
        places some = {0};
        if (i > a.n || j > b.n) continue;
        if (!k) for (uint32_t two = 0; two < 2; two++) ADD(in, &some, at + two);
        if (!mark_same(in, (str){a.at + i, a.n - i}, (str){b.at + j, b.n - j}, at + (uint32_t)j, typos - 1, &some)) continue;
        if (some.n >= best.n) best = some;
        any = true;
    }
    for (uint32_t i = 0; i < best.n; i++) ADD(in, to, best.at[i]);
    return any;
}

static bool mark_almost(marking *m, const word *w, uint32_t most) {
    str typed = typed_text(w);
    if (typos_in(w) < most || !spend(m->effort, m->names.text_len)) return false;
    for (uint32_t name = 0; name < m->names.len; name++) {
        str text = folded_name(&m->names, name);
        places best = {0};
        bool any = false;
        for (uint32_t i = 0, from = m->names.first[name]; i < text.n; i++) {
            if (!has_bit(m->names.begins, from + i)) continue;
            str there = {text.at + i, min_of(text.n - i, typed.n + most)};
            places some = {0};
            there.n = like(typed, there, most);
            if (!there.n || !mark_same(m->in, typed, there, from + i, most, &some)) continue;
            if (some.n >= best.n) best = some;
            any = true;
        }
        if (!any) continue;
        for (uint32_t i = 0; i < best.n; i++) ADD(m->in, &m->found, best.at[i]);
        return true;
    }
    return false;
}

/* The rest of a word in no more than so many pieces, each at the start of a word. */
static bool mark_pieces(marking *m, str typed, uint32_t name, uint32_t from, uint32_t most, uint32_t *steps) {
    if (!typed.n) return true;
    if (!*steps) return false;
    --*steps;
    if (!most) return false;
    const table *t = &m->names;
    for (uint32_t at = from, end = t->first[name + 1] - 1; at < end; at++) {
        if (!has_bit(t->begins, at)) continue;
        uint32_t alike = 0;
        while (alike < typed.n && at + alike < end && (uint8_t)typed.at[alike] == t->text[at + alike]) alike++;
        for (uint32_t n = alike; n; n--) {
            if (!mark_pieces(m, (str){typed.at + n, typed.n - n}, name, at + n, most - 1, steps)) continue;
            add_places(m, at, at + n);
            return true;
        }
    }
    return false;
}

static bool mark_in_pieces(marking *m, str typed) {
    for (uint32_t name = 0; name < m->names.len; name++)
        for (uint32_t most = 2; most <= MOST_PIECES; most++) {
            uint32_t steps = MOST_STEPS;
            if (mark_pieces(m, typed, name, m->names.first[name], most, &steps)) return true;
        }
    return false;
}

/* The letters wherever they are, but rather from the start of a word on. */
static bool mark_letters(marking *m, str typed) {
    const table *t = &m->names;
    for (uint32_t name = 0; name < t->len; name++)
        for (int begins = 1; begins >= 0; begins--)
            for (uint32_t start = t->first[name], end = t->first[name + 1] - 1; start < end; start++) {
                if (t->text[start] != (uint8_t)*typed.at || has_bit(t->begins, start) != begins) continue;
                uint32_t at = start, before = m->found.n;
                for (size_t i = 0; i < typed.n; i++, at++) {
                    while (at < end && t->text[at] != (uint8_t)typed.at[i]) at++;
                    if (at == end) break;
                    ADD(m->in, &m->found, at);
                }
                if (m->found.n - before == typed.n) return true;
                m->found.n = before;
            }
    return false;
}

static void mark_word(marking *m, const word *w) {
    word number = *w;
    number.anywhere = may_be_in_number(w);
    if (mark_exactly(m, w) || (number.anywhere && mark_exactly(m, &number)) || !may_differ(w)) return;
    str typed = typed_text(w), joined = {copy_of(m->in, typed), 0};
    for (size_t i = 0; i < typed.n; i++)
        if (typed.at[i] != GAP) ((char *)(uintptr_t)joined.at)[joined.n++] = typed.at[i];
    if (mark_text(m, joined) || mark_in_pieces(m, typed) || mark_almost(m, w, 1) || mark_almost(m, w, 2)) return;
    for (size_t i = 2; i + 1 < typed.n && typed.n < LONGEST_NAME && m->effort->left > 0; i++) {
        uint32_t before = m->found.n;
        if ((typed.at[i] & 0xC0) == 0x80) continue;
        if (mark_text(m, (str){typed.at, i}) && mark_text(m, (str){typed.at + i, typed.n - i})) return;
        m->found.n = before;
    }
    mark_letters(m, typed);
}

typedef MANY(finder_range) ranges;

/* Adds which bytes of its path to highlight, for something that was found: what was meant, without letters that are
 * wrong or too many. In order and not touching. None once there is no effort left. */
static void add_marks(arena *to, ranges *all, const view *v, uint32_t id, const question *q, effort *e) {
    const list *l = v->list;
    arena a = {0};
    MANY(uint32_t) ids = {0};
    for (uint32_t up = id; up != NONE; up = l->spots[up].folder) ADD(&a, &ids, up);
    marking m = {.in = &a, .effort = e, .names = {0}};
    take_names(&m.names, &a, l, ids.at, ids.n);
    for (uint32_t i = 0; i < q->wanted.n; i++)
        for (uint32_t k = 0; k < q->wanted.at[i].n; k++) mark_word(&m, q->wanted.at[i].at + k);
    bool *marked = ZEROS(&a, bool, m.names.text_len + 1);
    for (uint32_t i = 0; i < m.found.n; i++) marked[m.found.at[i]] = true;
    size_t start = 0;
    uint32_t first = all->n;
    for (uint32_t n = ids.n; n--;) {
        str name = name_of(l, ids.at[n]);
        letter_place *each = TAKE(&a, letter_place, name.n + 1);
        uint32_t count, from = m.names.first[n];
        fold(name, take(&a, FOLDED_ROOM(name.n)), each, &count);
        start++;
        for (uint32_t i = 0; i < count; i++) {
            size_t at = start + each[i].from, end = start + (i + 1 < count ? each[i + 1].from : name.n);
            if (!marked[from + each[i].to]) continue;
            if (all->n > first && all->at[all->n - 1].end == at) all->at[all->n - 1].end = end;
            else ADD(to, all, (finder_range){at, end});
        }
        start += name.n;
    }
    drop(&a);
}

#endif
