/* Every different name there is, and every place in them, in an order in which whatever starts with the same letters is
 * next to each other. So all that has a word in it is one stretch, and the likeliest of it are found without looking at
 * the rest. */
#ifndef FINDER_TABLE_H
#define FINDER_TABLE_H

#include "letters.h"
#include "standing.h"

/* How characters are noted: those between words come before digits, and those before letters. - and _ and a space are
 * the same. END is behind each name. */
enum { END = 0, DOT = 1, GAP = 2 };

static uint8_t code_of(uint8_t c) {
    /* Signs have the numbers from 3 on, in the order of ASCII. */
    static const uint8_t signs[128] = {
        ['!'] = 3,  ['"'] = 4,  ['#'] = 5,  ['$'] = 6,  ['%'] = 7,  ['&'] = 8,  ['\''] = 9, ['('] = 10, [')'] = 11,
        ['*'] = 12, ['+'] = 13, [','] = 14, [':'] = 15, [';'] = 16, ['<'] = 17, ['='] = 18, ['>'] = 19, ['?'] = 20,
        ['@'] = 21, ['['] = 22, ['\\'] = 23, [']'] = 24, ['^'] = 25, ['`'] = 26, ['{'] = 27, ['|'] = 28, ['}'] = 29,
        ['~'] = 30, ['.'] = DOT};
    if (is_from(c, 'a', 26) || is_from(c, '0', 10)) return c;
    if (is_from(c, 'A', 26)) return c + 32;
    return signs[c] ? signs[c] : GAP;
}

/* A character of a name, and where it starts in what the name is compared as. */
typedef struct {
    uint32_t to, from, is;
} letter_place;

/* Room for that, for a name with so many bytes. */
#define FOLDED_ROOM(n) (6 * (n) + 2)

/* Notes a name the way it is compared: without case and accents. Says how long that is. */
static uint32_t fold(str name, uint8_t *to, letter_place *each, uint32_t *count) {
    uint32_t n = 0, k = 0;
    for (size_t i = 0; i < name.n;) {
        uint8_t b = (uint8_t)name.at[i];
        if (b < 128) {
            if (each) each[k++] = (letter_place){n, (uint32_t)i, b};
            to[n++] = code_of(b), i++;
            continue;
        }
        int len;
        uint32_t c = letter_at(name.at + i, name.n - i, &len), are[3], start = n;
        for (int j = 0, many = bare(c, are); j < many; j++) {
            if (are[j] < 128) to[n++] = code_of((uint8_t)are[j]);
            else n += (uint32_t)put_letter(are[j], to + n);
        }
        if (n > start && each) each[k++] = (letter_place){start, (uint32_t)i, c};
        i += (size_t)len;
    }
    /* A lone accent still has to be somewhere. */
    if (!n && name.n) to[n++] = GAP;
    if (count) *count = k;
    return n;
}

/* A bit for a letter, one for each two digits, and one for all else but what is between words. */
static inline uint32_t letter_bit(uint8_t code) {
    if (code >= 128) return 1u << 31;
    if (is_from(code, 'a', 26)) return 1u << (code - 'a');
    return is_from(code, '0', 10) ? 1u << (26 + (code - '0') / 2) : 0;
}

/* Or the number of a letter or digit, one for all other letters, and -1 for what isn't one. */
static inline int letter_number(uint8_t code) {
    if (is_from(code, 'a', 26)) return code - 'a';
    if (is_from(code, '0', 10)) return code - '0' + 26;
    return code >= 128 ? 36 : -1;
}

/* Places in the order of a table. */
typedef struct {
    size_t from, to;
} stretch;

/* A name that is wanted often: what the best entry of it costs, and the letters in it. */
typedef struct {
    uint32_t cost, letters, name;
} likely_name;

enum {
    /* For how much text there is a note of which name it is in. */
    HINT = 64,
    /* How many places share a note of the lowest cost among them. */
    WIDTH = 32,
    LEVELS = 8,
    /* Words are looked up by a start that is no longer than this, and typos only in those that are no shorter. */
    LONGEST = 8,
    SHORTEST = 4,
    /* So many are done at once by one thread. */
    PART = 1 << 14,
    ROWS_OF_ONE = 37,
    ROWS_OF_TWO = 251,
    ALL_ROWS = ROWS_OF_ONE + ROWS_OF_TWO
};

typedef struct {
    atomic_int users;
    arena in;
    uint32_t len;
    /* All names the way they are compared, each with an END after it. */
    uint8_t *text;
    uint32_t text_len;
    /* A bit for each place where a word starts, and for what no person made up, such as 0ac1b2f3. That is only looked for
     * from its start. */
    _Atomic uint64_t *begins, *made_up;
    /* Where each name starts in there, and at last where it all ends. */
    uint32_t *first;
    /* Which letters are in each name. */
    uint32_t *letters;
    /* Where the entries of each name start, and those from the likeliest to the least likely one, with what they cost
     * whatever is looked for. */
    uint32_t *ids_from, *ids;
    uint16_t *costs;

    /* The rest is only there for the many, and not for the few that came later. */
    bool is_all;
    /* The first name that starts in each `HINT` bytes of the text, or after. */
    uint32_t *hint;
    /* All entries, each folder followed by all that is below it, where each is in there, and how many are below it. */
    uint32_t entries, *nested, *at, *below;
    /* In the same order: the letters in the name of each, and what it costs. */
    uint32_t *nested_letters;
    uint16_t *nested_costs;
    /* Every place where something that is looked for may start, in the order of what is there, and where in that order
     * each two characters start. */
    uint32_t *order, *pairs;
    /* The least that something found there costs, then the lowest of each `WIDTH` of those, and so on. */
    uint16_t *least[LEVELS];
    size_t least_len[LEVELS];
    int levels;
    /* A few bits for everything that words start with, and all that is in those starts. So it is told right away that
     * something isn't there, and all that a word may be but for one typo can be tried. */
    _Atomic uint64_t *starts;
    size_t starts_len;
    uint8_t codes[256];
    int codes_n;
    /* Which two letters are next to each other in names people know, and which ones words start with: a bit for each such
     * name in a row for each of these. So it is told for 64 names at once that they don't have what is looked for. */
    uint32_t *known, *known_letters, known_n;
    uint64_t *rows;
    size_t width;
    /* Those that are wanted most, whatever is typed, and those first of all. */
    likely_name *likely;
    uint32_t likely_n;
} table;

static void let_go_of_table(table *t) {
    if (!t || atomic_fetch_sub(&t->users, 1) > 1) return;
    drop(&t->in);
    free(t);
}

static inline bool has_bit(const _Atomic uint64_t *bits, size_t i) {
    return atomic_load_explicit(&bits[i / 64], memory_order_relaxed) >> (i % 64) & 1;
}
static inline void set_bit(_Atomic uint64_t *bits, size_t i) {
    atomic_fetch_or_explicit(&bits[i / 64], 1ull << (i % 64), memory_order_relaxed);
}

/* Whether something may be found here: not in the middle of a character, or of what was made up. */
static inline bool is_place(const table *t, size_t at) {
    return (t->text[at] & 0xC0) != 0x80 && (!has_bit(t->made_up, at) || has_bit(t->begins, at));
}
/* Whether a word that someone made up starts here. */
static inline bool is_start(const table *t, size_t at) { return has_bit(t->begins, at) && !has_bit(t->made_up, at); }

static inline uint32_t best_of(const table *t, uint32_t name) {
    uint32_t from = t->ids_from[name];
    return from == t->ids_from[name + 1] ? UINT16_MAX : t->costs[from];
}
static inline uint32_t length_cost(const table *t, uint32_t name) {
    return (uint32_t)min_of(t->first[name + 1] - t->first[name], 60) * LENGTH / 4;
}
/* The text of a name, without the END. */
static inline str folded_name(const table *t, uint32_t name) {
    return (str){(const char *)t->text + t->first[name], t->first[name + 1] - t->first[name] - 1};
}

/* Which name this place in the text is in. */
static inline uint32_t name_at(const table *t, uint32_t at) {
    uint32_t name = (uint32_t)min_of(t->hint[at / HINT], t->len - 1);
    while (t->first[name + 1] <= at) name++;
    while (t->first[name] > at) name--;
    return name;
}

/* What is there, but not more than so much, and not beyond the end of the name. */
static inline str start_at(const table *t, size_t at, size_t most) {
    most = min_of(most, t->text_len - at);
    const char *there = (const char *)t->text + at;
    return (str){there, strnlen(there, most)};
}

/* ---- The names ---- */

/* Whether a run of letters and digits is no word anyone would type, but a number of some kind. In a name that is one
 * as a whole, all with a digit in them are. */
static bool is_made_up(const uint8_t *run, uint32_t n, bool is_code) {
    uint32_t digits = 0, changes = 0;
    if (n < 8 && !is_code) return false;
    for (uint32_t i = 0; i < n; i++) digits += run[i] == DIGIT;
    if (is_code && digits) return true;
    /* The "Max" in "iPhone15ProMax" is one word. */
    for (uint32_t i = 1; i < n; i++)
        changes += run[i - 1] != run[i] && !(run[i - 1] == CAPITAL && i + 1 < n && run[i] == SMALL && run[i + 1] == SMALL);
    /* "0ac1b2f3" and "aG9xQz", but not "Report2024FinalV2" or "20240131". */
    return n >= 8 && digits < n && ((digits && changes >= 5 && changes * 3 >= n) || changes * 5 >= n * 3);
}

/* Such as 0ac1b2f3..., or a long one with dashes. */
static bool is_code(str name) {
    size_t digits = 0;
    if (name.n < 32) return false;
    for (size_t i = 0; i < name.n; i++) digits += (uint8_t)(name.at[i] - '0') < 10;
    return digits * 4 > name.n;
}

enum { NAMES_AT_ONCE = 4096 };
typedef struct {
    table *t;
    const list *list;
    /* Whose names these are, or NULL if it is all names. */
    const uint32_t *ids;
    struct names_part {
        arena in;
        uint8_t *text;
        uint32_t len, room;
        MANY(uint32_t) begins;
        MANY(stretch) made_up;
    } *parts;
} names_work;

static void fold_part(void *of, size_t part) {
    names_work *w = of;
    struct names_part *p = w->parts + part;
    table *t = w->t;
    letter_place *each = NULL;
    uint8_t *sorts = NULL;
    size_t most = 0;
    uint32_t to = (uint32_t)min_of((part + 1) * NAMES_AT_ONCE, t->len);
    for (uint32_t i = (uint32_t)part * NAMES_AT_ONCE; i < to; i++) {
        str name = w->ids ? name_of(w->list, w->ids[i]) : name_number(w->list, i);
        if (name.n > most || !each) {
            most = max_of(2 * name.n, 256);
            each = TAKE(&p->in, letter_place, most), sorts = TAKE(&p->in, uint8_t, most + 1);
        }
        while (p->room - p->len < FOLDED_ROOM(name.n)) {
            if (!p->room) p->room = 1 << 10;
            p->text = more_room(&p->in, p->text, p->len, &p->room, 1);
        }
        uint32_t n, from = p->len, letters = 0;
        p->len += fold(name, p->text + from, each, &n);
        for (uint32_t k = 0; k < n; k++) sorts[k] = (uint8_t)sort_of(each[k].is);
        bool code = is_code(name);
        for (uint32_t a = 0, b; a < n; a = b) {
            for (b = a + 1; b < n && (sorts[b] == SIGN) == (sorts[a] == SIGN);) b++;
            uint32_t starts = from + each[a].to, ends = b < n ? from + each[b].to : p->len;
            for (uint32_t k = starts; k < ends; k++) letters |= letter_bit(p->text[k]);
            if (sorts[a] == SIGN) {
                if (starts == from) ADD(&p->in, &p->begins, starts);
                continue;
            }
            /* Nobody is shown that an app ends so, or "app" would find them all. */
            if (b == n && a && ends_with(name, ".app", 4)) continue;
            ADD(&p->in, &p->begins, starts);
            if (is_made_up(sorts + a, b - a, code)) {
                ADD(&p->in, &p->made_up, (stretch){starts, ends});
                continue;
            }
            for (uint32_t k = a + 1; k < b; k++)
                if (starts_word(sorts[k - 1], sorts[k], k + 1 < b ? sorts[k + 1] : SIGN))
                    ADD(&p->in, &p->begins, from + each[k].to);
        }
        t->letters[i] = letters;
        p->text[p->len++] = END;
        /* From the start of this part, for now. */
        t->first[i + 1] = p->len;
    }
}

static void join_part(void *of, size_t part) {
    names_work *w = of;
    struct names_part *p = w->parts + part;
    table *t = w->t;
    uint32_t from = (uint32_t)p->room, to = (uint32_t)min_of((part + 1) * NAMES_AT_ONCE, t->len);
    for (uint32_t i = (uint32_t)part * NAMES_AT_ONCE; i < to; i++) t->first[i + 1] += from;
    memcpy(t->text + from, p->text, p->len);
    for (uint32_t i = 0; i < p->begins.n; i++) set_bit(t->begins, from + p->begins.at[i]);
    for (uint32_t i = 0; i < p->made_up.n; i++)
        for (size_t k = p->made_up.at[i].from; k < p->made_up.at[i].to; k++) set_bit(t->made_up, from + k);
    drop(&p->in);
}

/* Notes how these are called. */
static void take_names(table *t, arena *a, const list *l, const uint32_t *ids, uint32_t n) {
    t->len = n;
    t->first = TAKE(a, uint32_t, n + 1), t->letters = TAKE(a, uint32_t, n);
    t->first[0] = 0;
    size_t parts = (n + NAMES_AT_ONCE - 1) / NAMES_AT_ONCE;
    names_work w = {t, l, ids, must(calloc(parts + 1, sizeof(struct names_part)))};
    share(parts, 64, fold_part, &w);
    for (size_t i = 0; i < parts; i++) w.parts[i].room = t->text_len, t->text_len += w.parts[i].len;
    /* So that some more can always be read. */
    t->text = ZEROS(a, uint8_t, t->text_len + 16);
    t->begins = ZEROS(a, _Atomic uint64_t, t->text_len / 64 + 1);
    t->made_up = ZEROS(a, _Atomic uint64_t, t->text_len / 64 + 1);
    share(parts, 64, join_part, &w);
    free(w.parts);
}

/* A table of a few, each with a name of its own, and only what is needed to look at one after another. */
static table table_of_few(arena *a, const habits *h, uint32_t *ids, uint32_t n) {
    table t = {0};
    take_names(&t, a, h->list, ids, n);
    t.ids = ids, t.ids_from = TAKE(a, uint32_t, n + 1), t.costs = TAKE(a, uint16_t, n);
    for (uint32_t i = 0; i <= n; i++) t.ids_from[i] = i;
    standing_of_few(a, h, ids, n, t.costs);
    return t;
}

/* ---- The entries ---- */

typedef struct {
    table *t;
    const list *list;
    habits habits;
    uint16_t *says;
    inside *inside;
    uint16_t *cost_of;
} entries_work;

static void say_part(void *of, size_t part) {
    entries_work *w = of;
    size_t to = min_of((part + 1) * NAMES_AT_ONCE, w->t->len);
    for (size_t i = part * NAMES_AT_ONCE; i < to; i++) w->says[i] = what_it_says(name_number(w->list, (uint32_t)i));
}

static void cost_part(void *of, size_t part) {
    entries_work *w = of;
    uint32_t to = (uint32_t)min_of((part + 1) * PART, w->t->entries);
    for (uint32_t id = (uint32_t)part * PART; id < to; id++) {
        spot s = w->list->spots[id];
        inside in = s.folder == NONE ? AT_THE_TOP : w->inside[s.folder];
        w->cost_of[id] = (uint16_t)standing_of(&w->habits, id, in, w->says[s.name]);
    }
}

static int by_number(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}

static void line_up_part(void *of, size_t part) {
    entries_work *w = of;
    table *t = w->t;
    uint32_t to = (uint32_t)min_of((part + 1) * NAMES_AT_ONCE, t->len);
    /* By what they cost, and those that cost the same as they come. */
    enum { FEW = 24 };
    uint32_t many = 0;
    uint64_t *room = NULL;
    for (uint32_t name = (uint32_t)part * NAMES_AT_ONCE; name < to; name++) {
        uint32_t *ids = t->ids + t->ids_from[name], n = t->ids_from[name + 1] - t->ids_from[name];
        uint16_t *costs = t->costs + t->ids_from[name];
        if (n > FEW) {
            /* Those with the same cost are put behind each other, for each cost there is. */
            if (n > many) free(room), room = must(malloc((many = n) * sizeof *room));
            uint32_t starts[1025] = {0};
            for (uint32_t i = 0; i < n; i++) starts[min_of(w->cost_of[ids[i]], 1023) + 1]++;
            for (int c = 0; c < 1024; c++) starts[c + 1] += starts[c];
            for (uint32_t i = 0; i < n; i++) room[starts[min_of(w->cost_of[ids[i]], 1023)]++] = ids[i];
            for (uint32_t i = 0; i < n; i++) ids[i] = (uint32_t)room[i];
        } else
            for (uint32_t i = 1; i < n; i++) {
                uint32_t id = ids[i], at = i;
                for (; at && w->cost_of[ids[at - 1]] > w->cost_of[id]; at--) ids[at] = ids[at - 1];
                ids[at] = id;
            }
        for (uint32_t i = 0; i < n; i++) costs[i] = w->cost_of[ids[i]];
    }
    free(room);
}

static void nested_part(void *of, size_t part) {
    entries_work *w = of;
    table *t = w->t;
    size_t to = min_of((part + 1) * PART, t->entries);
    for (size_t i = part * PART; i < to; i++) {
        t->nested_letters[i] = t->letters[w->list->spots[t->nested[i]].name];
        t->nested_costs[i] = w->cost_of[t->nested[i]];
    }
}

/* Puts each folder before all that is below it. */
static void nest(table *t, arena *a, const list *l) {
    uint32_t n = t->entries, at_top = 0;
    t->nested = TAKE(a, uint32_t, n), t->at = TAKE(a, uint32_t, n), t->below = ZEROS(a, uint32_t, n);
    /* A folder always has a lower number than what is in it. */
    for (uint32_t id = n; id--;)
        if (l->spots[id].folder != NONE) t->below[l->spots[id].folder] += t->below[id] + 1;
    /* Where the next one in each folder goes. */
    uint32_t *next = t->nested;
    for (uint32_t id = 0; id < n; id++) {
        uint32_t *to = l->spots[id].folder == NONE ? &at_top : &next[l->spots[id].folder];
        t->at[id] = *to;
        *to += t->below[id] + 1;
        next[id] = t->at[id] + 1;
    }
    for (uint32_t id = 0; id < n; id++) t->nested[t->at[id]] = id;
}

/* Lines up the entries of each name. */
static void take_entries(table *t, const list *l, int64_t now, const uses *used) {
    arena a = {0};
    uint32_t n = t->entries, names = t->len;
    nest(t, &t->in, l);
    entries_work w = {.t = t, .list = l, .habits = habits_of(&a, l, now, used)};
    w.says = TAKE(&a, uint16_t, names), w.inside = TAKE(&a, inside, n), w.cost_of = TAKE(&a, uint16_t, n);
    share((names + NAMES_AT_ONCE - 1) / NAMES_AT_ONCE, 64, say_part, &w);
    for (uint32_t id = 0; id < n; id++)
        if (l->kinds[id] == FOLDER) {
            uint32_t up = l->spots[id].folder;
            w.inside[id] = go_inside(&w.habits, up == NONE ? AT_THE_TOP : w.inside[up], id, w.says[l->spots[id].name]);
        }
    share((n + PART - 1) / PART, 64, cost_part, &w);
    uint32_t *from = t->ids_from = ZEROS(&t->in, uint32_t, names + 2);
    t->ids = TAKE(&t->in, uint32_t, n), t->costs = TAKE(&t->in, uint16_t, n);
    for (uint32_t id = 0; id < n; id++) from[l->spots[id].name + 2] += !is_gone(l, id);
    for (uint32_t i = 0; i < names; i++) from[i + 2] += from[i + 1];
    /* `from` is one ahead until each has moved on by all that it has. */
    for (uint32_t id = 0; id < n; id++)
        if (!is_gone(l, id)) t->ids[from[l->spots[id].name + 1]++] = id;
    share((names + NAMES_AT_ONCE - 1) / NAMES_AT_ONCE, 64, line_up_part, &w);
    t->nested_letters = TAKE(&t->in, uint32_t, n), t->nested_costs = TAKE(&t->in, uint16_t, n);
    share((n + PART - 1) / PART, 64, nested_part, &w);
    drop(&a);
}

/* ---- The order ---- */

typedef struct {
    uint64_t eight;
    uint32_t at;
} place;

typedef struct {
    table *t;
    size_t parts;
    /* For each part, how many places start with each two characters, and then where the next one of those goes. */
    uint32_t *counts;
    /* What something costs that is found at each place. */
    uint16_t *cost_at;
    const uint32_t *used;
} order_work;

static inline uint64_t eight_at(const table *t, size_t at) {
    uint64_t n;
    if (at + 8 > t->text_len + 16) return 0;
    return memcpy(&n, t->text + at, 8), __builtin_bswap64(n);
}
static inline uint32_t two_at(const table *t, size_t at) { return (uint32_t)t->text[at] << 8 | t->text[at + 1]; }
static inline bool has_end(uint64_t eight) { return (eight - 0x0101010101010101) & ~eight & 0x8080808080808080; }

/* The names of a part are one piece of the text. */
static void part_text(const order_work *w, size_t part, uint32_t *name, uint32_t *to) {
    size_t each = w->t->len / w->parts + 1;
    *name = (uint32_t)min_of(part * each, w->t->len), *to = (uint32_t)min_of((part + 1) * each, w->t->len);
}

static void count_part(void *of, size_t part) {
    order_work *w = of;
    table *t = w->t;
    uint32_t *counts = w->counts + (part << 16), name, to;
    for (part_text(w, part, &name, &to); name < to; name++) {
        uint32_t cost = best_of(t, name) + length_cost(t, name), first = t->first[name];
        for (uint32_t at = first, end = t->first[name + 1] - 1; at < end; at++) {
            if (!is_place(t, at)) continue;
            counts[two_at(t, at)]++;
            uint32_t all = cost + (at == first ? 0 : has_bit(t->begins, at) ? AT_WORD : INSIDE);
            w->cost_at[at] = (uint16_t)min_of(all, UINT16_MAX);
        }
    }
}

static void place_part(void *of, size_t part) {
    order_work *w = of;
    table *t = w->t;
    uint32_t *next = w->counts + (part << 16), name, to;
    for (part_text(w, part, &name, &to); name < to; name++)
        for (uint32_t at = t->first[name], end = t->first[name + 1] - 1; at < end; at++)
            if (is_place(t, at)) t->order[next[two_at(t, at)]++] = at;
}

/* Sorts places by what comes from `skip` on. Those that are the same up to the end of the name stay as they come. */
static void sort_places(const table *t, place *all, size_t n, size_t skip) {
    while (n > 1) {
        if (n <= 16) {
            for (size_t i = 1; i < n; i++) {
                place it = all[i];
                size_t at = i;
                for (; at; at--) {
                    place *b = all + at - 1;
                    if (b->eight < it.eight) break;
                    if (b->eight == it.eight) {
                        bool after = it.at > b->at;
                        size_t on = skip;
                        for (uint64_t x = it.eight, y; !has_end(x); x = y) {
                            on += 8;
                            y = eight_at(t, b->at + on), x = eight_at(t, it.at + on);
                            if (x != y) {
                                after = y < x;
                                break;
                            }
                        }
                        if (after) break;
                    }
                    all[at] = *b;
                }
                all[at] = it;
            }
            return;
        }
        uint64_t a = all[n / 8].eight, b = all[n / 2].eight, c = all[n - 1 - n / 8].eight;
        uint64_t half = a < b ? (b < c ? b : a < c ? c : a) : (a < c ? a : b < c ? c : b);
        /* Lower ones, the same ones, those that weren't looked at yet, and higher ones. */
        size_t lower = 0, i = 0, higher = n;
        while (i < higher) {
            place it = all[i];
            if (it.eight < half) all[i++] = all[lower], all[lower++] = it;
            else if (it.eight == half) i++;
            else all[i] = all[--higher], all[higher] = it;
        }
        place *equal = all + lower;
        size_t many = higher - lower;
        if (many > 1) {
            /* The end was reached, or it goes on behind this. */
            bool end = has_end(half) || skip == SIZE_MAX;
            for (size_t k = 0; k < many; k++) equal[k].eight = end ? equal[k].at : eight_at(t, equal[k].at + skip + 8);
            sort_places(t, equal, many, end ? SIZE_MAX : skip + 8);
        }
        /* The shorter one apart, so that this never gets deep. */
        if (lower < n - higher) {
            sort_places(t, all, lower, skip);
            all += higher, n -= higher;
        } else {
            sort_places(t, all + higher, n - higher, skip);
            n = lower;
        }
    }
}

static void order_part(void *of, size_t part) {
    order_work *w = of;
    table *t = w->t;
    uint32_t two = w->used[part], from = t->pairs[two], n = t->pairs[two + 1] - from;
    size_t bytes = n * sizeof(place);
    place *all = bytes >= LARGE_PIECE ? pages(bytes) : must(malloc(bytes));
    for (uint32_t i = 0; i < n; i++) all[i] = (place){eight_at(t, t->order[from + i] + 2ull), t->order[from + i]};
    sort_places(t, all, n, 2);
    for (uint32_t i = 0; i < n; i++) t->order[from + i] = all[i].at, t->least[0][from + i] = w->cost_at[all[i].at];
    if (bytes >= LARGE_PIECE) munmap(all, bytes);
    else free(all);
}

static void put_in_order(table *t) {
    arena a = {0};
    order_work w = {.t = t, .parts = min_of(cores() * 2, t->len / 64 + 1)};
    w.counts = ZEROS(&a, uint32_t, w.parts << 16), w.cost_at = TAKE(&a, uint16_t, t->text_len + 1);
    share(w.parts, 64, count_part, &w);
    t->pairs = TAKE(&t->in, uint32_t, (1 << 16) + 1);
    uint32_t *used = TAKE(&a, uint32_t, 1 << 16), used_n = 0, sum = 0;
    for (uint32_t two = 0; two < 1 << 16; two++) {
        uint32_t before = sum;
        t->pairs[two] = sum;
        for (size_t part = 0; part < w.parts; part++) {
            uint32_t *count = &w.counts[(part << 16) + two], n = *count;
            *count = sum, sum += n;
        }
        if (sum > before) used[used_n++] = two;
    }
    t->pairs[1 << 16] = sum, w.used = used;
    t->order = TAKE(&t->in, uint32_t, sum), t->least[0] = TAKE(&t->in, uint16_t, sum), t->least_len[0] = sum;
    share(w.parts, 64, place_part, &w);
    share(used_n, 64, order_part, &w);
    drop(&a);
    for (t->levels = 1; t->least_len[t->levels - 1] > WIDTH; t->levels++) {
        const uint16_t *of = t->least[t->levels - 1];
        size_t n = t->least_len[t->levels - 1], up = (n + WIDTH - 1) / WIDTH;
        uint16_t *to = t->least[t->levels] = TAKE(&t->in, uint16_t, up);
        t->least_len[t->levels] = up;
        for (size_t i = 0; i < up; i++) {
            uint16_t least = UINT16_MAX;
            for (size_t k = i * WIDTH; k < min_of((i + 1) * WIDTH, n); k++) least = of[k] < least ? of[k] : least;
            to[i] = least;
        }
    }
}

/* ---- What words start with ---- */

/* A number for some codes is the sum of one for each, by where it is. So the number of what differs in one place is made
 * of what is known already. BY is one place later, and OFF one place earlier: together they are 1. */
#define BY 0x9E3779B97F4A7C15ull
#define OFF 0xF1DE83E19937733Dull
static uint64_t with_code(uint64_t number, uint8_t code, size_t at) {
    static const uint64_t powers[] = {1, BY, BY *BY, BY *BY *BY, BY *BY *BY *BY, BY *BY *BY *BY *BY,
                                      BY *BY *BY *BY *BY *BY, BY *BY *BY *BY *BY *BY *BY,
                                      BY *BY *BY *BY *BY *BY *BY *BY, BY *BY *BY *BY *BY *BY *BY *BY *BY};
    return number + (code + 1ull) * powers[at];
}

/* Which 64 bits of so many, and which three of those. */
static size_t bits_of(uint64_t number, size_t len, uint64_t *these) {
    uint64_t m = (number ^ number >> 32) * 0xD6E8FEB86659FD93ull;
    *these = 1ull << (m >> 14 & 63) | 1ull << (m >> 20 & 63) | 1ull << (m >> 26 & 63);
    return (size_t)(m >> 32) & (len - 1);
}

typedef struct {
    table *t;
    struct starts_part {
        arena in;
        MANY(uint64_t) found;
        bool codes[256];
    } *parts;
} starts_work;

static void starts_part(void *of, size_t part) {
    starts_work *w = of;
    struct starts_part *p = w->parts + part;
    const table *t = w->t;
    size_t from = part * PART, to = min_of(from + PART, t->least_len[0]);
    str before = {0};
    for (size_t i = from; i > 0 && from - i < 4096; i--)
        if (is_start(t, t->order[i - 1])) {
            before = start_at(t, t->order[i - 1], LONGEST + 1);
            break;
        }
    for (size_t i = from; i < to; i++) {
        if (!is_start(t, t->order[i])) continue;
        str it = start_at(t, t->order[i], LONGEST + 1);
        size_t alike = 0;
        while (alike < it.n && alike < before.n && it.at[alike] == before.at[alike]) alike++;
        uint64_t number = 0;
        for (size_t k = 0; k < it.n; k++) {
            number = with_code(number, (uint8_t)it.at[k], k);
            if (k < alike || k + 1 < SHORTEST - 1) continue;
            ADD(&p->in, &p->found, number);
            for (size_t c = 0; c <= k; c++) p->codes[(uint8_t)it.at[c]] = true;
        }
        before = it;
    }
}

static void note_part(void *of, size_t part) {
    starts_work *w = of;
    struct starts_part *p = w->parts + part;
    for (uint32_t i = 0; i < p->found.n; i++) {
        uint64_t these;
        size_t at = bits_of(p->found.at[i], w->t->starts_len, &these);
        atomic_fetch_or_explicit(&w->t->starts[at], these, memory_order_relaxed);
    }
    drop(&p->in);
}

static void note_starts(table *t) {
    size_t parts = (t->least_len[0] + PART - 1) / PART, count = 0;
    starts_work w = {t, must(calloc(parts + 1, sizeof(struct starts_part)))};
    share(parts, 64, starts_part, &w);
    for (size_t i = 0; i < parts; i++) count += w.parts[i].found.n;
    /* Four starts share 64 bits, of which each sets three. */
    for (t->starts_len = 1; t->starts_len * 4 < count;) t->starts_len *= 2;
    t->starts = ZEROS(&t->in, _Atomic uint64_t, t->starts_len);
    share(parts, 64, note_part, &w);
    for (int c = 0; c < 256; c++)
        for (size_t i = 0; i < parts; i++)
            if (w.parts[i].codes[c]) {
                t->codes[t->codes_n++] = (uint8_t)c;
                break;
            }
    free(w.parts);
}

/* ---- The letters of names people know ---- */

static inline int row_of_two(int a, int b) { return ROWS_OF_ONE + (a * ROWS_OF_ONE + b) % ROWS_OF_TWO; }

/* So many times 64 names. */
enum { WORDS_AT_ONCE = 32 };

static void rows_part(void *of, size_t part) {
    table *t = of;
    size_t to = min_of((part + 1) * WORDS_AT_ONCE * 64, t->known_n);
    for (size_t i = part * WORDS_AT_ONCE * 64; i < to; i++) {
        uint32_t name = t->known[i], from = t->first[name], letters = 0;
        int last = -1;
        for (uint32_t at = from, end = t->first[name + 1] - 1; at < end; at++) {
            int it = letter_number(t->text[at]);
            if (!has_bit(t->made_up, at)) {
                letters |= letter_bit(t->text[at]);
                if (it >= 0 && has_bit(t->begins, at)) t->rows[(size_t)it * t->width + i / 64] |= 1ull << (i % 64);
            }
            if (it >= 0 && last >= 0) t->rows[(size_t)row_of_two(last, it) * t->width + i / 64] |= 1ull << (i % 64);
            last = it;
        }
        t->known_letters[i] = letters;
    }
}

static int by_likely(const void *a, const void *b) {
    const likely_name *x = a, *y = b;
    return x->cost != y->cost ? (x->cost > y->cost) - (x->cost < y->cost) : (x->name > y->name) - (x->name < y->name);
}

static void note_known(table *t) {
    enum { SO_MANY = 2000 };
    uint32_t *with_cost = must(calloc(UINT16_MAX + 1, 4)), below = 0, limit = 0;
    for (uint32_t name = 0; name < t->len; name++) {
        uint32_t best = best_of(t, name);
        with_cost[best]++;
        t->known_n += best < KNOWN;
    }
    t->known = TAKE(&t->in, uint32_t, t->known_n), t->known_letters = TAKE(&t->in, uint32_t, t->known_n);
    /* Up to which cost the likeliest are, and how many with that. */
    while (limit < UINT16_MAX && below + with_cost[limit] < SO_MANY) below += with_cost[limit++];
    free(with_cost);
    uint32_t k = 0, more = SO_MANY - below;
    t->likely = TAKE(&t->in, likely_name, SO_MANY);
    for (uint32_t name = 0; name < t->len; name++) {
        uint32_t best = best_of(t, name);
        if (best < KNOWN) t->known[k++] = name;
        if (best < limit || (best == limit && more && more--))
            t->likely[t->likely_n++] = (likely_name){best, t->letters[name], name};
    }
    qsort(t->likely, t->likely_n, sizeof *t->likely, by_likely);
    t->width = (t->known_n + 63) / 64;
    t->rows = ZEROS(&t->in, uint64_t, ALL_ROWS * t->width);
    share((t->width + WORDS_AT_ONCE - 1) / WORDS_AT_ONCE, 64, rows_part, t);
}

/* Of the first so many things in the list. */
static table *new_table(const list *l, uint32_t n, int64_t now, const uses *used) {
    table *t = must(calloc(1, sizeof *t));
    atomic_store(&t->users, 1), t->entries = n, t->is_all = n > 0;
    if (!n) return t;
    /* Whatever has been counted has its name. */
    take_names(t, &t->in, l, NULL, atomic_load_explicit(&l->names, memory_order_acquire));
    t->hint = TAKE(&t->in, uint32_t, t->text_len / HINT + 1);
    for (uint32_t at = 0, name = 0; at <= t->text_len; at += HINT) {
        while (t->first[name] < at) name++;
        t->hint[at / HINT] = name;
    }
    take_entries(t, l, now, used);
    put_in_order(t);
    note_starts(t);
    note_known(t);
    return t;
}

#endif
