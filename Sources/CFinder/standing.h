/* How likely it is that something is wanted, whatever was typed: what people keep and work on comes before what
 * programs keep for themselves, and what is new before what is old. Everything has a price, and what costs the least
 * comes first. */
#ifndef FINDER_STANDING_H
#define FINDER_STANDING_H

#include "list.h"

/* What counts how much. Found by trying on some thousand questions of which the answer was known. */
enum {
    /* Where a word is: at the start of a word in the name, and not of the name itself, or inside of one. */
    AT_WORD = 36,
    INSIDE = 120,
    /* Where it ends, there is a dot, or another word starts, or the word goes on. */
    BEFORE_DOT = 12,
    BEFORE_WORD = 30,
    CUT_OFF = 48,
    /* For four characters of the name. */
    LENGTH = 4,
    /* In a folder above, and for each one that lies between. */
    ABOVE = 60,
    APART = 12,
    /* What is in a folder that was found. */
    INNER = 90,
    /* A word that means the same, as "photo" for .jpg, or without the s at its end. */
    OTHER_WORD = 90,
    TYPO = 153,
    SECOND_TYPO = 120,
    FIRST_LETTER = 60,
    IN_PIECES = 180,
    /* If that is the first letter of each word. */
    INITIALS = 72,
    /* Many know their programs that way, as "vsc". */
    APP_INITIALS = 15,
    PIECE = 53,
    LETTERS = 150,
    /* A word that is nowhere. */
    LEFT_OUT = 200,

    /* And whatever was typed: */
    DEPTH = 4,
    /* Dependencies, build output and caches. */
    JUNK = 120,
    HIDDEN = 27,
    SYSTEM = 160,
    /* Other folders at the very top, as "etc" and "srv", where nobody is at home. */
    OUTSIDE = 12,
    /* What was only put there for now. */
    SCRATCH = 31,
    OLD = 24,
    TESTS = 22,
    /* What programs write for themselves, and copies. */
    NOISE = 18,
    A_FILE = 9,
    A_FOLDER = 28,
    AGE = 9,
    /* For more with the same name. */
    COPY = 5,
    /* For what was opened lately, at most, and for once. */
    USED = 53,
    ONCE = 37,
    /* For what is near to something like that, at most. */
    NEAR = 14,

    /* What programs keep for themselves comes after all that people have, however well it fits: what is inside of an app, in
     * a Library, in the folders of the system, among dependencies or in a cache. Whoever wants none of it leaves it out. */
    PROGRAMS = 1000,

    /* Only what costs less than this is something people know the name of. */
    KNOWN = USED + NEAR + JUNK + A_FILE + 6 * AGE
};

/* What it costs to be the so-and-so-many-th with the same name. */
static inline uint32_t copies_cost(uint32_t before) { return COPY * (uint32_t)bits_in(before); }

/* ---- What a name says ---- */

enum {
    IS_JUNK = 1,
    IS_HIDDEN = 2,
    IS_SYSTEM = 4,
    IS_SCRATCH = 8,
    IS_OLD = 16,
    IS_TESTS = 32,
    IS_NOISE = 64,
    IS_TEST = 128,
    IS_PACKAGE = 256,
    IS_APP = 512
};

static const char *const JUNK_IS[] = {
    "node_modules", "target",      "__pycache__",   "dist",          "build",       "out",         "vendor",
    "site-packages", "dist-packages", "bower_components", "pods",     "deriveddata", "venv",        "virtualenv",
    "cache",        "caches",      "coverage",      "htmlcov",       "_build",      ".git",        ".hg",
    ".svn",         ".next",       ".nuxt",         ".svelte-kit",   ".cache",      ".venv",       ".tox",
    ".mypy_cache",  ".pytest_cache", ".ruff_cache", ".gradle",       ".parcel-cache", ".turbo",    ".npm",
    ".cargo",       ".rustup",     ".nvm",          ".pnpm-store",   ".yarn",       ".terraform",  ".ipynb_checkpoints",
    ".trash",       ".local",      NULL};
/* Folders that belong to one program, or to macOS itself, as "Sparkle.framework" and "de.lproj". */
static const char *const JUNK_ENDS[] = {"framework", "bundle", "plugin", "appex", "xpc", "kext", "lproj", "lrdata", NULL};
/* Folders that people know as one file, and never open to see what is inside. */
static const char *const PACKAGES[] = {"app",       "photoslibrary", "xcodeproj", "xcworkspace", "imovielibrary",
                                       "fcpbundle", "logicx",        "band",      "rtfd",        "sparsebundle", NULL};
/* What everyone has at home, and goes to all the time. */
static const char *const USUAL[] = {"desktop", "documents", "downloads", "pictures",     "music",
                                    "movies",  "videos",    "applications", NULL};
/* What is in the cloud, in the Library of a Mac. */
static const char *const CLOUDS[] = {"mobile documents", "cloudstorage", NULL};
/* At the very top. */
static const char *const SYSTEM_IS[] = {"usr", "lib", "lib32", "lib64", "libx32", "bin",    "sbin",    "boot",
                                        "var", "opt", "snap",  "nix",   "dev",    "run",    "sys",     "proc",
                                        "tmp", "system", "library", "private", "cores", NULL};
static const char *const SCRATCH_IS[] = {"downloads", "tmp", "temp", NULL};
static const char *const OLD_IS[] = {"archive", "archives", "archived", "old",        "backup",
                                     "backups", "forks",    "attic",    "deprecated", NULL};
static const char *const TESTS_ARE[] = {"test",      "tests",    "__tests__", "spec", "specs",
                                        "fixtures", "__mocks__", "testdata",  "e2e",  "__snapshots__", NULL};
static const char *const NOISE_ENDS[] = {
    "map",  "pyc", "pyo",         "o",   "a",    "d",   "rlib",      "rmeta", "lock", "tmp", "bak",      "swp",  "class",
    "snap", "cache", "tsbuildinfo", "idx", "pack", "rev", "timestamp", "srt",   "vtt",  "nfo", "ds_store", "part", "crdownload",
    NULL};
static const char *const PACKED[] = {"gz", "xz", "bz2", "zst", NULL};

static bool is_one_of(str name, const char *const *of) {
    for (; *of; of++)
        if (same_letters(name, *of)) return true;
    return false;
}

static bool has(str in, str what) { return in.n && memmem(in.at, in.n, what.at, what.n); }

/* Takes the ending off, and says what it was, without the dot between them. */
static str take_ending(str *name) {
    const char *dot = last_of(*name, '.');
    if (!dot || dot == name->at) return (str){0};
    str ending = {dot + 1, (size_t)(name->at + name->n - dot - 1)};
    name->n = (size_t)(dot - name->at);
    return ending;
}

static bool is_small_number(str s) {
    for (size_t i = 0; i < s.n; i++)
        if (s.at[i] < '0' || s.at[i] > '9') return false;
    return s.n && s.n < 4;
}

/* "Report (1).pdf", "Report copy.pdf", and "kern.log.2.gz", which was "kern.log" once. */
static bool is_copy(str stem, str ending) {
    if (stem.n && stem.at[stem.n - 1] == ')') {
        const char *open = last_of(stem, '(');
        if (open && is_small_number((str){open + 1, (size_t)(stem.at + stem.n - 1 - (open + 1))})) return true;
    }
    if (ends_with(stem, " copy", 5)) return true;
    str before = take_ending(&stem);
    return (is_small_number(ending) && before.n) || (is_one_of(ending, PACKED) && is_small_number(before));
}

/* "Code Cache", "GPUCache", "server-compile-cache", but not "memcache" */
static bool is_cache(str name) {
    if (name.n && name.at[name.n - 1] == 's') name.n--;
    if (name.n < 5 || !same_letters((str){name.at + name.n - 5, 5}, "cache")) return false;
    if (name.at[name.n - 5] == 'C') return true;
    if (name.n == 5) return false;
    char before = small(name.at[name.n - 6]);
    return !(before >= 'a' && before <= 'z') && !(before >= '0' && before <= '9');
}

/* "de5c1690", "3f2a77c0-91de-4b0c-8a55-0c9d1e2f3a4b", but not "20240131", "facade" or "decade90" */
static bool is_number(str stem) {
    if (stem.n < 8) return false;
    int changes = 0, letters = 0;
    bool before = false;
    for (size_t i = 0; i < stem.n; i++) {
        char c = small(stem.at[i]);
        bool digit = c >= '0' && c <= '9', letter = c >= 'a' && c <= 'f';
        if (!digit && !letter && c != '-' && c != '_') return false;
        letters += letter, changes += i && digit != before, before = digit;
    }
    return letters && changes > 2;
}

static uint16_t what_it_says(str name) {
    uint16_t is = 0;
    if (name.n > 1 && *name.at == '.') is |= IS_HIDDEN;
    if (name.n <= 18) {
        if (is_one_of(name, JUNK_IS)) is |= IS_JUNK;
        if (is_one_of(name, SYSTEM_IS)) is |= IS_SYSTEM;
        if (is_one_of(name, SCRATCH_IS)) is |= IS_SCRATCH;
        if (is_one_of(name, OLD_IS)) is |= IS_OLD;
        if (is_one_of(name, TESTS_ARE)) is |= IS_TESTS;
    }
    str stem = name, ending = take_ending(&stem);
    if (is_one_of(ending, NOISE_ENDS) || is_copy(stem, ending) || is_number(stem)) is |= IS_NOISE;
    if (is_one_of(ending, JUNK_ENDS) || is_cache(name)) is |= IS_JUNK;
    if (is_one_of(ending, PACKAGES)) is |= same_letters(ending, "app") ? IS_PACKAGE | IS_APP : IS_PACKAGE;
    /* "app.test.ts", "test_app.py", "app_test.go" */
    if ((name.n >= 5 && !memcmp(name.at, "test_", 5)) || has(name, str_of(".test.")) || has(name, str_of(".spec.")) ||
        has(name, str_of("_test.")))
        is |= IS_TEST;
    return is;
}

/* ---- What was opened ---- */

typedef struct {
    uint32_t id;
    int64_t at;
} use;
typedef MANY(use) uses;

/* Where a folder is, if that says something about what is in it: at the very top, in the System of macOS, where the homes
 * of all people are, in one of them, or in the Library of someone on a Mac. */
typedef enum { AT_TOP, ELSEWHERE, IN_SYSTEM, AT_HOMES, AT_HOME, IN_LIBRARY } where;

/* What it is to be in some folder: what that costs, and how much goes on around it. */
typedef struct {
    uint32_t cost;
    float busy;
    where where;
} inside;

typedef struct {
    const list *list;
    int64_t now;
    /* How often something was opened, and how much goes on in and below a folder. */
    map often, busy;
} habits;

static const inside AT_THE_TOP = {0, 0, AT_TOP};

/* One folder further down: where that is, and what it costs to be in there. `says` is what its name says. */
static inside step_inside(inside in, str name, uint16_t says) {
    where next = ELSEWHERE;
    bool top = in.where == AT_TOP;
    if (top && (same_letters(name, "users") || same_letters(name, "home"))) return (inside){0, 0, AT_HOMES};
    if (top && same_letters(name, "root")) return (inside){0, 0, AT_HOME};
    if (in.where == AT_HOMES && !(says & IS_HIDDEN)) return (inside){0, 0, AT_HOME};
    /* Also those that come with a Mac. */
    if ((top || in.where == IN_SYSTEM) && same_letters(name, "applications")) return (inside){DEPTH, 0, ELSEWHERE};
    if (in.where == IN_LIBRARY && is_one_of(name, CLOUDS)) return (inside){DEPTH, 0, ELSEWHERE};
    if (top && same_letters(name, "system")) next = IN_SYSTEM;
    if (in.where == AT_HOME && same_letters(name, "library")) next = IN_LIBRARY;
    uint32_t cost = says & (IS_JUNK | IS_PACKAGE) || next == IN_LIBRARY ? JUNK
                    : says & IS_HIDDEN                                  ? HIDDEN
                    : says & IS_SYSTEM && top                           ? SYSTEM
                    : says & IS_SCRATCH                                 ? SCRATCH
                    : says & IS_OLD                                     ? OLD
                    : says & IS_TESTS                                   ? TESTS
                    : top                                               ? OUTSIDE
                                                                        : 0;
    uint32_t programs = in.cost >= PROGRAMS || cost >= JUNK ? PROGRAMS : 0;
    return (inside){programs + (uint32_t)min_of(in.cost % PROGRAMS + DEPTH + cost, JUNK + SYSTEM + 12 * DEPTH), 0, next};
}

static habits habits_of(arena *a, const list *l, int64_t now, const uses *used) {
    /* After so many days it counts half. */
    const float half = 14;
    habits h = {.list = l, .now = now, .often = {.in = a}, .busy = {.in = a}};
    MANY(uint32_t) ids = {0};
    for (uint32_t i = 0; i < used->n; i++) {
        bool new;
        uint32_t *often = map_at(&h.often, used->at[i].id, &new);
        /* The older ones come first. As much as twice at the time of the last one is the most, so that a new habit soon wins
         * over an old one, however often that was. */
        float ago = now > used->at[i].at ? (float)(now - used->at[i].at) : 0, once = exp2f(-ago / 86400 / half);
        *often = as_bits(fminf(as_float(*often) + once, 2 * once));
        if (new) ADD(a, &ids, used->at[i].id);
    }
    for (uint32_t i = 0; i < ids.n; i++) {
        uint32_t id = ids.at[i], folder = l->kinds[id] == FOLDER ? id : l->spots[id].folder;
        float score = as_float(*map_find(&h.often, id));
        for (float part = score; folder != NONE && part > score / 16; part /= 2, folder = l->spots[folder].folder) {
            uint32_t *busy = map_at(&h.busy, folder, NULL);
            *busy = as_bits(as_float(*busy) + part);
        }
    }
    return h;
}

/* Whether what is in this folder is something that programs keep for themselves. */
static bool is_programs(const list *l, uint32_t folder) {
    uint32_t way[256], n = 0;
    for (; folder != NONE && n < 256; folder = l->spots[folder].folder) way[n++] = folder;
    inside in = AT_THE_TOP;
    while (n--) in = step_inside(in, name_of(l, way[n]), what_it_says(name_of(l, way[n])));
    return in.cost >= PROGRAMS;
}

static inline inside go_inside(const habits *h, inside in, uint32_t folder, uint16_t says) {
    inside next = step_inside(in, name_of(h->list, folder), says);
    const uint32_t *busy = map_find(&h->busy, folder);
    next.busy = fmaxf(busy ? as_float(*busy) : 0, in.busy / 2);
    return next;
}

static uint32_t standing_of(const habits *h, uint32_t id, inside in, uint16_t says) {
    const list *l = h->list;
    int64_t changed = modified(l, id);
    uint64_t days = changed > 0 ? (uint64_t)(h->now > changed ? h->now - changed : 0) / 86400 : 1 << 12;
    uint32_t age = (uint32_t)min_of((uint64_t)bits_in(days), 12);
    bool folder = l->kinds[id] == FOLDER, app = says & IS_APP && l->kinds[id] != PLAIN_FILE;
    /* An app was changed when it was made, which says nothing about whether somebody wants it. */
    uint32_t cost = in.cost + (app ? (uint32_t)min_of(age, 5) : age) * AGE / 2 + (says & IS_HIDDEN ? HIDDEN / 2 : 0);
    bool at_home = folder && in.where == AT_HOME, library = at_home && same_letters(name_of(l, id), "library");
    bool usual = (at_home && is_one_of(name_of(l, id), USUAL)) ||
                 (folder && in.where == AT_TOP && same_letters(name_of(l, id), "applications"));
    if (in.where == AT_TOP && says & IS_SYSTEM) cost += SYSTEM;
    if (!folder && !app) cost += A_FILE + (says & IS_NOISE ? NOISE : says & IS_TEST ? TESTS : 0);
    else if (says & IS_JUNK && !app) cost += A_FOLDER + JUNK / 2;
    else if (says & IS_PACKAGE) cost += app ? 0 : A_FILE;
    else if (library || !(at_home || usual || in.where == AT_HOMES) || says & IS_HIDDEN) cost += A_FOLDER;
    const uint32_t *often = map_find(&h->often, id);
    uint32_t near = in.busy > 0 ? (uint32_t)fminf((float)NEAR / 4 * log2f(1 + in.busy), NEAR) : 0;
    uint32_t used = often ? (uint32_t)fminf((float)ONCE * log2f(1 + as_float(*often)), USED) : 0;
    /* As if it had been opened today, for nobody has to tell that they want these. */
    if ((app && in.cost < JUNK) || usual) used = (uint32_t)max_of(used, ONCE);
    return cost + (NEAR - near) + (USED - used);
}

/* What a few of them cost, that are mostly next to each other. */
static void standing_of_few(arena *a, const habits *h, const uint32_t *ids, uint32_t n, uint16_t *costs) {
    const list *l = h->list;
    /* The folders it has been in, and where in `insides` each one is. */
    map known = {.in = a};
    MANY(inside) insides = {0};
    MANY(uint32_t) way = {0};
    inside in = AT_THE_TOP;
    for (uint32_t i = 0, last = NONE; i < n; i++) {
        uint32_t folder = l->spots[ids[i]].folder;
        if (folder != last) {
            const uint32_t *there = NULL;
            uint32_t up = folder;
            for (; up != NONE && !(there = map_find(&known, up)); up = l->spots[up].folder) ADD(a, &way, up);
            in = up == NONE ? AT_THE_TOP : insides.at[*there];
            while (way.n) {
                up = way.at[--way.n];
                in = go_inside(h, in, up, what_it_says(name_of(l, up)));
                *map_at(&known, up, NULL) = insides.n;
                ADD(a, &insides, in);
            }
            last = folder;
        }
        costs[i] = (uint16_t)standing_of(h, ids[i], in, what_it_says(name_of(l, ids[i])));
    }
}

#endif
