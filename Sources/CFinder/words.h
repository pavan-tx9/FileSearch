/* What was typed, as it is looked for.
 *
 * Words are separated by spaces and all have to fit. "\ " is a space that is part of a word.
 *
 *     sbtrkt          this, or what is much like it
 *     'wild           exactly this, anywhere
 *     'wild'          exactly this, as a word of its own
 *     ^music          the path starts with it
 *     .mp3$           the path ends with it
 *     !fire           leaves out what has exactly this in it, and !^music and !.mp3$ what starts or ends with it
 *     ~/Music         in the home folder
 *     a | b           either */
#ifndef FINDER_WORDS_H
#define FINDER_WORDS_H

#include "table.h"

/* Nobody types more than this. Of more words than that, the first ones are enough to tell what is meant. */
enum { MOST_TYPED = 4096, MOST_LISTS = 64, MOST_PARTS = 256, MOST_WORDS = 24 };

/* One way to write a word. */
typedef struct {
    const uint8_t *text;
    uint32_t n;
    /* What it costs that it was not written the way it was typed. */
    uint32_t cost;
    uint32_t letters;
} way;

/* What was typed between two spaces. */
typedef struct {
    /* How it may be written in a name, first of all the way it was typed. */
    MANY(way) ways;
    /* What came before the last slash: names of folders above. */
    way *above;
    uint32_t above_n;
    /* Those start at the very top. */
    bool from_top;
    /* Nothing may come before it in the name. */
    bool at_start;
    /* Nothing may come after it, so being in a folder like that isn't enough. */
    bool at_end;
    /* No letters or digits next to it. */
    bool whole;
    /* It may be written in other ways, or left out if nothing has it. */
    bool loosely;
    /* It is looked for in the middle of what no person made up, too. */
    bool anywhere;
} word;

typedef MANY(word) words;

/* Any one of the lists has to be there with all its words, and none of the others. */
typedef struct {
    MANY(words) wanted;
    words not_these;
} question;

static way new_way(const uint8_t *text, uint32_t n, uint32_t cost) {
    way w = {text, n, cost, 0};
    for (uint32_t i = 0; i < n; i++) w.letters |= letter_bit(text[i]);
    return w;
}

/* Whether it can be in something with these letters. */
static inline bool may_be_in(const way *w, uint32_t letters) { return !(w->letters & ~letters); }
static bool any_may_be_in(const word *w, uint32_t letters) {
    for (uint32_t i = 0; i < w->ways.n; i++)
        if (may_be_in(w->ways.at + i, letters)) return true;
    return false;
}

static word plain_word(arena *a, const uint8_t *text, uint32_t n, uint32_t cost) {
    word w = {0};
    ADD(a, &w.ways, new_way(text, n, cost));
    return w;
}

/* What it costs at least. */
static uint32_t least_of(const word *w) {
    uint32_t least = NONE;
    for (uint32_t i = 0; i < w->ways.n; i++) least = (uint32_t)min_of(least, w->ways.at[i].cost);
    return least;
}

/* Whether it may have typos in it, or be some letters of a longer one. A number that is off by a little is another
 * number. */
static bool may_differ(const word *w) {
    for (uint32_t i = 0; w->loosely && i < w->ways.at->n; i++)
        if (w->ways.at->text[i] >= 'a') return true;
    return false;
}

/* Whether it is only the name that it has to be in, and not some folder too. */
static bool is_only_name(const word *w) { return !w->above_n && !w->from_top; }

/* Whether it may be a part of some long number. */
static bool may_be_in_number(const word *w) {
    bool any = false;
    for (uint32_t i = 0; i < w->ways.at->n; i++) any |= (uint8_t)(w->ways.at->text[i] - '0') < 10;
    return any && w->ways.at->n >= 4;
}

/* How many typos are fine. */
static uint32_t typos_in(const word *w) {
    uint32_t n = w->ways.at->n;
    return n < 4 || !may_differ(w) ? 0 : n < 8 ? 1 : 2;
}

/* What else may be meant by a word, before the bar and after it. With a $, names have to end there. */
static const char *const MEANINGS[] = {
    "photo photos picture pictures image images pic pics "
    "| photo picture image .jpg$ .jpeg$ .heic$ .png$ .webp$ .gif$ .tiff$ .raw$",
    "video videos movie movies film films clip | video movie film .mp4$ .mkv$ .mov$ .avi$ .webm$ .m4v$",
    "song songs music audio track | music audio .mp3$ .flac$ .m4a$ .wav$ .ogg$ .aac$",
    "doc docs document documents word | document docs .docx$ .doc$ .odt$ .pdf$ .rtf$ .pages$",
    "excel sheet sheets spreadsheet table | sheet .xlsx$ .xls$ .csv$ .ods$ .numbers$",
    "slides presentation powerpoint deck | slides presentation .pptx$ .ppt$ .key$ .odp$",
    "old | archive backup",
    "backup backups dump dumps | backup dump .sql$ .bak$",
    "zip archive | archive old .zip$ .tar$ .gz$ .tgz$ .7z$ .rar$ .xz$",
    "config settings conf | config settings .conf$ .cfg$ .ini$ .toml$ .yaml$ .yml$",
    "notebook jupyter | .ipynb$",
    "python | .py$",
    "script | .sh$ .py$",
    "font fonts | .ttf$ .otf$ .woff2$",
    "screenshot | screen_shot",
    "resume cv | resume cv curriculum",
    "log logs | log .log$",
    "yaml yml | .yaml$ .yml$",
    "jpg jpeg | .jpg$ .jpeg$",
    "markdown | .md$",
    NULL};

/* The next one in there, and moves on behind it. */
static str next_word(const char **at, char between) {
    while (**at == between) ++*at;
    str w = {*at, strcspn(*at, (char[]){between, 0})};
    *at += w.n;
    return w;
}

static way folded_way(arena *a, str text, bool at_end, uint32_t cost) {
    uint8_t *to = take(a, FOLDED_ROOM(text.n) + 1);
    uint32_t n = fold(text, to, NULL, NULL);
    if (at_end) to[n++] = END;
    return new_way(to, n, cost);
}

static void add_meanings(arena *a, word *w, str typed) {
    for (const char *const *kind = MEANINGS; *kind; kind++) {
        bool is = false;
        const char *at = *kind;
        for (str one; (one = next_word(&at, ' ')).n && *one.at != '|';) is |= same(one, typed);
        if (!is) continue;
        for (str one; (one = next_word(&at, ' ')).n;) {
            if (same(one, typed)) continue;
            bool at_end = one.at[one.n - 1] == '$';
            one.n -= at_end;
            ADD(a, &w->ways, folded_way(a, one, at_end, OTHER_WORD));
        }
        break;
    }
    /* Without the s at its end. */
    if (typed.n >= 4 && typed.at[typed.n - 1] == 's' && typed.at[typed.n - 2] != 's')
        ADD(a, &w->ways, folded_way(a, (str){typed.at, typed.n - 1}, false, OTHER_WORD));
}

/* "~/Music" and what else starts in the home folder, as the whole path. */
static str from_home(arena *a, str typed) {
    if (typed.n < 2 || memcmp(typed.at, "~/", 2)) return typed;
    str home = home_folder(a);
    if (home.n == 1) return (str){typed.at + 1, typed.n - 1};
    char *path = take(a, home.n + typed.n);
    memcpy(path, home.at, home.n), memcpy(path + home.n, typed.at + 1, typed.n - 1);
    return (str){path, home.n + typed.n - 1};
}

/* Reads one word with its signs. False if there are only signs. It has no way to be written if there are only slashes. */
static bool read_word(arena *a, str typed, word *w, bool *is_not) {
    bool end = false, front = false, plain = true;
    *w = (word){0};
#define FROM_SECOND(s) ((str){(s).at + 1, (s).n - 1})
    if ((*is_not = typed.n && *typed.at == '!')) plain = false, typed = FROM_SECOND(typed);
    if (typed.n > 1 && typed.at[typed.n - 1] == '$') end = true, plain = false, typed.n--;
    if (typed.n > 2 && *typed.at == '\'' && typed.at[typed.n - 1] == '\'') {
        /* 'this' as a whole. */
        w->whole = true, end = plain = false;
        typed = (str){typed.at + 1, typed.n - 2};
    } else if (typed.n && *typed.at == '\'') plain = false, typed = FROM_SECOND(typed);
    else if (typed.n && *typed.at == '^') front = true, plain = false, typed = FROM_SECOND(typed);
#undef FROM_SECOND
    if (!typed.n) return false;
    typed = from_home(a, typed);
    w->from_top = front || *typed.at == '/';
    w->at_start = front, w->at_end = end, w->loosely = plain;
    const char *last = last_of(typed, '/'), *at = typed.at;
    str behind = last ? (str){last + 1, (size_t)(typed.at + typed.n - last - 1)} : typed;
    MANY(way) parts = {0};
    for (const char *stop = typed.at + typed.n; at < stop;) {
        const char *slash = memchr(at, '/', (size_t)(stop - at));
        size_t n = (size_t)((slash ? slash : stop) - at);
        /* Nothing is as deep as that. */
        if (n && parts.n == MOST_PARTS) return true;
        if (n) ADD(a, &parts, folded_way(a, (str){at, n}, false, 0));
        at += n + 1;
    }
    if (!parts.n) return true;
    way name = parts.at[--parts.n];
    /* There is room for that. */
    if (end) ((uint8_t *)(uintptr_t)name.text)[name.n++] = END;
    ADD(a, &w->ways, name);
    w->above = parts.at, w->above_n = parts.n;
    if (plain) add_meanings(a, w, behind);
    return true;
}

/* Whether they differ in no more than how they are written. */
static bool are_alike(const word *a, const word *b) {
    if (a->above_n != b->above_n || a->from_top != b->from_top || a->at_start != b->at_start ||
        a->at_end != b->at_end || a->whole != b->whole)
        return false;
    for (uint32_t i = 0; i < a->above_n; i++)
        if (!same((str){(const char *)a->above[i].text, a->above[i].n}, (str){(const char *)b->above[i].text, b->above[i].n}))
            return false;
    return true;
}

/* Whether this is among them, letter by letter. */
static bool is_known_word(const words *all, const word *w) {
    if (!w->ways.n) return false;
    for (uint32_t i = 0; i < all->n; i++) {
        const word *is = all->at + i;
        bool same_ways = are_alike(is, w) && is->loosely == w->loosely && is->ways.n == w->ways.n;
        for (uint32_t k = 0; k < w->ways.n && same_ways; k++) {
            way x = is->ways.at[k], y = w->ways.at[k];
            same_ways = x.cost == y.cost && same((str){(const char *)x.text, x.n}, (str){(const char *)y.text, y.n});
        }
        if (same_ways) return true;
    }
    return false;
}

/* Puts those between bars into the question. */
static void add_group(arena *a, question *q, const words *group, const bool *is_not) {
    words any = {0};
    if (group->n == 1 && *is_not) {
        if (group->at->ways.n && !is_known_word(&q->not_these, group->at)) ADD(a, &q->not_these, *group->at);
        return;
    }
    for (uint32_t i = 0; i < group->n; i++) {
        if (is_not[i] || !group->at[i].ways.n) continue;
        word w = group->at[i];
        w.loosely = w.loosely && group->n == 1;
        uint32_t k = 0;
        while (k < any.n && !are_alike(any.at + k, &w)) k++;
        if (k == any.n) ADD(a, &any, w);
        /* Those that differ in nothing else are ways to write the same. */
        else for (uint32_t j = 0; j < w.ways.n; j++) ADD(a, &any.at[k].ways, w.ways.at[j]);
    }
    if (!any.n) return;
    __typeof__(q->wanted) before = q->wanted;
    q->wanted = (__typeof__(q->wanted)){0};
    for (uint32_t i = 0; i < before.n; i++)
        for (uint32_t k = 0; k < any.n && q->wanted.n < MOST_LISTS; k++) {
            /* Whoever types a word twice doesn't want more than who types it once. */
            if (is_known_word(before.at + i, any.at + k)) {
                ADD(a, &q->wanted, before.at[i]);
                continue;
            }
            words list = {TAKE(a, word, before.at[i].n + 1), before.at[i].n, before.at[i].n + 1};
            if (list.n) memcpy(list.at, before.at[i].at, list.n * sizeof(word));
            list.at[list.n++] = any.at[k];
            ADD(a, &q->wanted, list);
        }
}

/* Whether anything was asked for, and not only signs were typed. */
static bool read_question(arena *a, const char *typed, question *q) {
    *q = (question){0};
    ADD(a, &q->wanted, (words){0});
    str all = {typed, strnlen(typed, MOST_TYPED)};
    char *text = copy_of(a, all);
    size_t n = 0;
    /* A space that belongs to a word is a tab for now. */
    for (size_t i = 0; i < all.n; i++) {
        bool is_space = typed[i] == '\\' && i + 1 < all.n && typed[i + 1] == ' ';
        text[n++] = is_space ? '\t' : typed[i];
        i += is_space;
    }
    text[n] = 0;
    words group = {0};
    MANY(bool) is_not = {0};
    bool after_bar = false, any = false;
    uint32_t count = 0;
    const char *at = text;
    for (str one; (one = next_word(&at, ' ')).n;) {
        if (one.n == 1 && *one.at == '|' && !after_bar && any) {
            after_bar = true;
            continue;
        }
        for (size_t i = 0; i < one.n; i++)
            if (one.at[i] == '\t') text[one.at + i - text] = ' ';
        word w;
        bool not;
        if (!read_word(a, one, &w, &not)) continue;
        if (count++ == MOST_WORDS) break;
        if (!after_bar && group.n) {
            add_group(a, q, &group, is_not.at);
            group = (words){0}, is_not.n = 0;
        }
        ADD(a, &group, w);
        ADD(a, &is_not, not);
        after_bar = false, any = true;
    }
    if (group.n) add_group(a, q, &group, is_not.at);
    return q->wanted.at->n || q->not_these.n;
}

/* ---- What was typed otherwise ---- */

/* One wrong, too many, missing, or two swapped. */
static bool is_one_off(str a, str b) {
    while (a.n && b.n && *a.at == *b.at) a.at++, a.n--, b.at++, b.n--;
#define BEHIND(s, k) ((str){(s).at + (k), (s).n - (k)})
    if (a.n == b.n)
        return a.n && (same(BEHIND(a, 1), BEHIND(b, 1)) ||
                       (a.n > 1 && a.at[0] == b.at[1] && a.at[1] == b.at[0] && same(BEHIND(a, 2), BEHIND(b, 2))));
    return (a.n == b.n + 1 && same(BEHIND(a, 1), b)) || (b.n == a.n + 1 && same(BEHIND(b, 1), a));
#undef BEHIND
}

/* How much of the start of this is the word, with the fewest typos and no more than so many. 0 if it isn't, or if there
 * is no typo in it. */
static size_t like(str word, str there, size_t most) {
    enum { ROOM = 72 };
    size_t rows[3][ROOM] = {{0}}, width = there.n + 1, least = 0, best = 0;
    if (width > ROOM) return 0;
    for (size_t k = 0; k < width; k++) rows[0][k] = k;
    for (size_t i = 0; i < word.n; i++) {
        size_t *now = rows[(i + 1) % 3], *before = rows[i % 3], *earlier = rows[(i + 2) % 3];
        least = now[0] = i + 1;
        for (size_t k = 1; k < width; k++) {
            size_t n = min_of(before[k - 1] + (word.at[i] != there.at[k - 1]), min_of(before[k], now[k - 1]) + 1);
            if (i && k > 1 && word.at[i] == there.at[k - 2] && word.at[i - 1] == there.at[k - 1])
                n = min_of(n, earlier[k - 2] + 1);
            now[k] = n, least = min_of(least, n);
        }
        if (least > most) return 0;
    }
    if (!least) return 0;
    /* Of those that are as good, the one that is as long as what was typed. */
    const size_t *last = rows[word.n % 3];
#define APART_BY(k) ((k) > word.n ? (k) - word.n : word.n - (k))
    for (size_t k = 0, found = 0; k < width; k++)
        if (last[k] == least && (!found++ || APART_BY(k) < APART_BY(best))) best = k;
#undef APART_BY
    return best;
}

/* In few pieces that each start a word. After so many tries there is no use in it, and more pieces than that aren't an
 * abbreviation any more. */
enum { MOST_PIECES = 6, MOST_STEPS = 500 };

/* In how few pieces it is in there, in order, how many words lie between them, and how many come after, up to the
 * ending. `pieces` is NONE if it isn't. */
typedef struct {
    uint32_t pieces, skipped, after;
} in_pieces;

typedef struct {
    const table *t;
    str text;
    uint32_t from, steps;
} pieces_work;

static in_pieces pieces_of(pieces_work *w, str word, size_t from, int left) {
    in_pieces best = {NONE, 0, 0};
    if (!word.n) {
        const char *dot = last_of(w->text, DOT);
        best.pieces = 0;
        for (size_t i = from, end = dot ? (size_t)(dot - w->text.at) : w->text.n; i < end; i++)
            best.after += has_bit(w->t->begins, w->from + i);
        return best;
    }
    if (!left) return best;
    uint32_t passed = 0;
    for (size_t at = from; at < w->text.n; at++) {
        if (!has_bit(w->t->begins, w->from + at)) continue;
        size_t alike = 0;
        while (alike < word.n && at + alike < w->text.n && word.at[alike] == w->text.at[at + alike]) alike++;
        for (size_t n = alike; n; n--) {
            if (!w->steps) return (in_pieces){NONE, 0, 0};
            w->steps--;
            in_pieces more = pieces_of(w, (str){word.at + n, word.n - n}, at + n, left - 1);
            if (more.pieces == NONE) continue;
            more.pieces++, more.skipped += passed;
            if (best.pieces == NONE || more.pieces * 2 + more.skipped * 2 + more.after <
                                           best.pieces * 2 + best.skipped * 2 + best.after)
                best = more;
            break;
        }
        passed++;
    }
    return best;
}

#endif
