/* Tests the parts of the library from the inside. The arguments are a folder of its own to work in, what to test, and
 * how much and from which seed on of what is random. */
#include "../../Sources/CFinder/core.h"
#include <stdarg.h>

/* What a Mac does while it waits for someone to answer: folders with this in their name can't be opened. */
static _Atomic(const char *) held_up;
static atomic_int held_up_times;
static int open_or_not(int in, const char *path, int flags, ...) {
    const char *name = atomic_load(&held_up), *last = strrchr(path, '/');
    va_list more;
    va_start(more, flags);
    int mode = flags & O_CREAT ? va_arg(more, int) : 0;
    va_end(more);
    if (!name || !strstr(last ? last : path, name)) return openat(in, path, flags, mode);
    atomic_fetch_add(&held_up_times, 1);
    return errno = EINTR, -1;
}
/* This folder can be opened, but not listed, for this reason. */
static _Atomic(uint64_t) unlisted;
static atomic_int unlisted_for;
static bool is_unlisted(int folder) {
    struct stat is;
    return atomic_load(&unlisted) && !fstat(folder, &is) && is.st_ino == atomic_load(&unlisted) && (errno = atomic_load(&unlisted_for));
}
#define open(...) open_or_not(AT_FDCWD, __VA_ARGS__)
#define openat(...) open_or_not(__VA_ARGS__)
#ifdef __APPLE__
#include <dirent.h>
#include <sys/attr.h>
#define getattrlistbulk(folder, ...) (is_unlisted(folder) ? -1 : getattrlistbulk(folder, __VA_ARGS__))
#define readdir(d) (is_unlisted(dirfd(d)) ? NULL : (errno = 0, readdir(d)))
#else
#include <sys/syscall.h>
#define syscall(what, folder, ...) (is_unlisted(folder) ? -1 : syscall(what, folder, __VA_ARGS__))
#endif
#include "../../Sources/CFinder/finder.c"
#include <limits.h>

#define CHECK(what) ((what) ? (void)0 : (printf("line %d: not so: %s\n", __LINE__, #what), fflush(stdout), exit(1)))
enum { NOON = 1800000000, DAY = 86400 };
static const only ANY = {.below = NONE, .kind = -1};
static uint64_t rng;
static size_t below(size_t n) {
    rng = rng * 0x5851F42D4C957F2D + 0x14057B7EF767814F;
    return (size_t)(rng >> 33) % n;
}
static void seed_with(uint64_t seed) { rng = mixed(seed + 1), below(2); }

/* However long it takes. */
static finds find(arena *a, const view *v, const question *q, only o, size_t most) {
    return search(a, v, q, o, most, &(effort){.left = INT64_MAX});
}
/* By what they cost alone. If not all are asked for, some that cost the same may be others. */
static finds find_only(arena *a, const view *v, const question *q, only o, size_t most) {
    return search_only(a, v, q, o, most, &(effort){.left = INT64_MAX});
}

/* ---- Lists made up for a test ---- */

/* Paths with a bar between them. What ends with a slash is a folder. */
static list *list_of(const char *paths) {
    list *l = new_list();
    arena a = {0};
    map known = {.in = &a};
    for (const char *at = paths; *at;) {
        size_t n = strcspn(at, "|");
        uint32_t up = NONE;
        for (size_t from = 0, to; from < n; from = to + 1) {
            for (to = from; to < n && at[to] != '/';) to++;
            bool is_new, folder = to < n;
            uint32_t *id = map_at(&known, hash_of(at, to), &is_new);
            if (is_new) *id = add(l, up, (str){at + from, to - from}, (facts){folder ? FOLDER : PLAIN_FILE, 0, 0, 0});
            up = *id;
        }
        at += n + (at[n] == '|');
    }
    drop(&a);
    return l;
}

typedef struct {
    arena in;
    list *list;
    view *view;
    openings used;
} world;

static world world_of(list *l) { return (world){.list = l, .view = new_view(l, how_many(l), NOON, &(openings){0})}; }
static void end_world(world *w) { let_go_of_view(w->view), let_go_of_list(w->list), drop(&w->in); }

/* The paths found, best first, with a bar between them. */
static const char *ask_for(world *w, const char *typed, only o, size_t most) {
    question q;
    read_question(&w->in, typed, &q);
    finds all = find(&w->in, w->view, &q, o, most);
    show_in_order(&w->in, w->list, &all);
    size_t n = 1;
    for (uint32_t i = 0; i < all.n; i++) n += path_of(&w->in, w->list, all.at[i].id).n;
    char *text = take(&w->in, n), *at = text;
    *at = 0;
    for (uint32_t i = 0; i < all.n; i++)
        at += snprintf(at, n - (size_t)(at - text), "%s%s", i ? "|" : "", path_of(&w->in, w->list, all.at[i].id).at + 1);
    return text;
}
static const char *ask(world *w, const char *typed) { return ask_for(w, typed, ANY, 100); }

static void is(int line, world *w, const char *typed, const char *want) {
    const char *got = ask(w, typed);
    if (!strcmp(got, want)) return;
    printf("line %d: \"%s\" finds %s, not %s\n", line, typed, got, want);
    exit(1);
}
#define IS(w, typed, want) is(__LINE__, w, typed, want)

static void is_first(int line, world *w, const char *typed, const char *want) {
    const char *got = ask(w, typed);
    size_t n = strlen(want);
    if (n ? !strncmp(got, want, n) && (!got[n] || got[n] == '|') : !*got) return;
    printf("line %d: \"%s\" finds %s, not first %s\n", line, typed, got, want);
    exit(1);
}
#define FIRST(w, typed, want) is_first(__LINE__, w, typed, want)
#define FIRST_OF(paths, typed, want) \
    do { \
        world one = world_of(list_of(paths)); \
        FIRST(&one, typed, want); \
        end_world(&one); \
    } while (0)

static int by_text(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
/* The same paths in any order. */
static bool are_same(const char *a, const char *b) {
    char *two[2] = {strdup(a), strdup(b)}, *all[2][200];
    size_t n[2] = {0};
    for (int i = 0; i < 2; i++) {
        for (char *at = strtok(two[i], "|"); at && n[i] < 200; at = strtok(NULL, "|")) all[i][n[i]++] = at;
        qsort(all[i], n[i], sizeof(char *), by_text);
    }
    bool same = n[0] == n[1];
    for (size_t i = 0; i < n[0] && same; i++) same = !strcmp(all[0][i], all[1][i]);
    free(two[0]), free(two[1]);
    return same;
}

/* ---- What is found first ---- */

static void test_likely(void) {
    /* The whole name, its start, the start of a word in it, any place in it, and a typo. */
    const char *names = "readme|readme.md|readme_guide.md|my_readme.md|xreadme.md|raedme";
    world w = world_of(list_of(names));
    CHECK(!strncmp(ask(&w, "readme"), names, 55));
    FIRST(&w, "raedme", "raedme");
    end_world(&w);
    FIRST_OF("dm/xe/ax/dx.txt|readme", "raedme", "readme");
    /* Not what was made by a program, or lies around. But it is found, and first if it is named. */
    const char *bad[][2] = {{"node_modules", "node_modules/readme"}, {"target", "a/target/readme"}, {"share", "usr/share/readme"},
                            {"downloads", "downloads/readme"},       {"old", "old/readme"},         {".x", ".x/readme"}};
    for (int i = 0; i < 6; i++) {
        char paths[99], typed[99];
        snprintf(paths, 99, "%s|a/b/readme", bad[i][1]), snprintf(typed, 99, "%s readme", bad[i][0]);
        FIRST_OF(paths, "readme", "a/b/readme");
        FIRST_OF(paths, typed, bad[i][1]);
        w = world_of(list_of(paths));
        CHECK(are_same(ask(&w, "readme"), paths));
        end_world(&w);
    }
    FIRST_OF("a/b/c/d/report.pdf|a/report.pdf", "report", "a/report.pdf");
    /* What it is, and not only how it is called. */
    FIRST_OF("pets/list.txt|pets/cat.jpg", "pets photo", "pets/cat.jpg");
    FIRST_OF("a/invoice.pdf|a/invoices/b.pdf", "invoices", "a/invoices");

    w = world_of(list_of("src/main.rs|src/view/main_window.rs|assets/domain.svg|SpiroApp.swift|spiral/apple.txt|docker-compose.yml"));
    const char *window = "src/view/main_window.rs", *docker = "docker-compose.yml";
    FIRST(&w, "srcmain", "src/main.rs"), FIRST(&w, "spiapp", "SpiroApp.swift"), FIRST(&w, "mwin", window);
    FIRST(&w, "mainwindow", window), FIRST(&w, "main-window", window), FIRST(&w, "dc", docker);
    FIRST(&w, "dcyml", docker), FIRST(&w, "dckr", docker), FIRST(&w, "src win", window);
    FIRST(&w, "view/main", window), FIRST(&w, "view / main", window);
    end_world(&w);

    w = world_of(list_of("iPhone15ProMax.jpg|Report2024FinalV2.pdf|0ac1b2f3final9e8d7c.bin|xY7pro2QzK9.dat"));
    IS(&w, "pro max", "iPhone15ProMax.jpg"), IS(&w, "pro", "iPhone15ProMax.jpg");
    IS(&w, "final", "Report2024FinalV2.pdf"), IS(&w, "0ac1b2", "0ac1b2f3final9e8d7c.bin");
    end_world(&w);
}

/* A Mac, where most of what there is belongs to some app. */
static void test_mac(void) {
    const char *paths = "Users/sam/Desktop/"
                      "|Users/sam/Documents/"
                      "|Users/sam/Downloads/"
                      "|Users/sam/Pictures/"
                      "|Users/sam/Library/Application Support/chat/Code Cache/js/de66cab1dcd13ae0_0"
                      "|Users/sam/Library/Application Support/browser/ublock/_locales/de/"
                      "|Users/sam/Library/Logs/deckd.log"
                      "|Users/sam/Library/Mobile Documents/com~apple~CloudDocs/delta.txt"
                      "|Applications/Chat.app/Contents/Resources/server-compile-cache/de5c1690"
                      "|Applications/Quiz.app/Contents/Resources/flags/de.png"
                      "|Applications/Quiz.app/Contents/Resources/de.lproj/"
                      "|Applications/Quiz.app/Contents/Resources/picker/pi.js"
                      "|Applications/Quiz.app/Contents/Frameworks/Sa.framework/Sa"
                      "|Applications/Safari.app/"
                      "|System/Applications/Calculator.app/Contents/Resources/calc.png"
                      "|usr/lib/de/"
                      "|Users/sam/code/demo/de.rs";
    const char *want[][2] = {{"De", "Users/sam/Desktop"},
                             {"d", "Users/sam/Desktop"},
                             {"des", "Users/sam/Desktop"},
                             {"do", "Users/sam/Documents"},
                             {"doc", "Users/sam/Documents"},
                             {"dow", "Users/sam/Downloads"},
                             {"pi", "Users/sam/Pictures"},
                             {"sa", "Applications/Safari.app"},
                             {"calc", "System/Applications/Calculator.app"},
                             {"safar", "Applications/Safari.app"},
                             {"delta", "Users/sam/Library/Mobile Documents/com~apple~CloudDocs/delta.txt"},
                             {"flags de", "Applications/Quiz.app/Contents/Resources/flags/de.png"},
                             {"de.png", "Applications/Quiz.app/Contents/Resources/flags/de.png"},
                             {"de5c", "Applications/Chat.app/Contents/Resources/server-compile-cache/de5c1690"}};
    world w = world_of(list_of(paths));
    for (size_t i = 0; i < sizeof want / sizeof *want; i++) FIRST(&w, want[i][0], want[i][1]);
    /* The rest is still found, and what is in the cloud comes before what is in an app. */
    const char *all = ask(&w, "de");
    CHECK(strstr(all, "de5c1690") && strstr(all, "de66cab1") && strstr(all, "de.lproj") && strstr(all, "deckd.log"));
    CHECK(strstr(all, "delta.txt") < strstr(all, "de.png"));
    /* However well it fits, it comes after what people have, and may be left out, but not where it is searched itself. */
    CHECK(strstr(all, "demo") < strstr(all, "de.lproj"));
    only theirs = ANY;
    theirs.no_programs = true;
    all = ask_for(&w, "de", theirs, 100);
    CHECK(strstr(all, "Desktop") && strstr(all, "de.rs") && strstr(all, "delta.txt"));
    CHECK(!strstr(all, "usr") && !strstr(all, "Contents") && !strstr(all, "Logs") && !strstr(all, "Support"));
    CHECK(strstr(ask_for(&w, "de5c", theirs, 100), "de5c1690"));
    /* A list that is short because it knows: "delta" is all that was meant, and an extension isn't. */
    CHECK(strstr(ask(&w, "delta"), "delta.txt"));
    only sure = ANY;
    sure.likely = true;
    all = ask_for(&w, "safari", sure, 100);
    CHECK(strstr(all, "Safari.app") && !strstr(all, "Contents"));
    arena a = {0};
    uint32_t id;
    CHECK(find_path(w.view, &(trail){0}, str_of("/Applications/Quiz.app/Contents"), &id) && is_programs(w.list, id));
    CHECK(find_path(w.view, &(trail){0}, str_of("/Users/sam/Library"), &id) && is_programs(w.list, id));
    CHECK(find_path(w.view, &(trail){0}, str_of("/Users/sam/code"), &id) && !is_programs(w.list, id) && !is_programs(w.list, NONE));
    drop(&a), end_world(&w);
    CHECK(is_cache(str_of("GPUCache")) && is_cache(str_of("Code Caches")) && is_cache(str_of("a-cache")));
    CHECK(!is_cache(str_of("memcache")) && !is_cache(str_of("ache")) && !is_cache(str_of("cached")));
    CHECK(is_number(str_of("de5c1690")) && is_number(str_of("3f2a77c0-91de-4b0c-8a55-0c9d1e2f3a4b")));
    CHECK(!is_number(str_of("20240131")) && !is_number(str_of("decade90")) && !is_number(str_of("2024-01-31")));
}

static void test_hidden(void) {
    world w = world_of(list_of("Users/sam/.ssh/config|Users/sam/work/config.txt|Users/sam/work/.env|Applications/A.app/Contents/config"));
    only seen = ANY;
    seen.no_hidden = seen.no_programs = true;
    const char *all = ask_for(&w, "config", seen, 100);
    CHECK(strstr(all, "config.txt") && !strstr(all, ".ssh") && !strstr(all, "A.app"));
    CHECK(!strstr(ask_for(&w, "env", seen, 100), ".env"));
    /* What is searched itself may be hidden. */
    arena a = {0};
    CHECK(find_path(w.view, &(trail){0}, str_of("/Users/sam/.ssh"), &seen.below));
    CHECK(strstr(ask_for(&w, "config", seen, 100), ".ssh/config") && allows(&seen, w.view, 0) == false);
    drop(&a), end_world(&w);
    /* However many there are, they take no place from what is seen. */
    MANY(char) names = {0};
    for (int i = 0; i < 3000; i++) {
        char name[64];
        int n = snprintf(name, sizeof name, "Users/sam/.keep/%d/plan.txt|", i);
        for (int k = 0; k < n; k++) ADD(&a, &names, name[k]);
    }
    for (const char *c = "Users/sam/a/b/c/d/e/f/some plan of old.txt"; *c; c++) ADD(&a, &names, *c);
    ADD(&a, &names, 0);
    w = world_of(list_of(names.at)), seen.below = NONE;
    CHECK(strstr(ask_for(&w, "plan", seen, 100), "some plan") && !strstr(ask_for(&w, "plan", seen, 100), ".keep"));
    drop(&a), end_world(&w);
    CHECK(finder_is_programs("/Users/sam/Library/Caches") && finder_is_programs("/usr/bin") && finder_is_programs("/Applications/A.app/Contents/"));
    CHECK(!finder_is_programs("/") && !finder_is_programs("/Applications") && !finder_is_programs("/Users/sam/Library/Mobile Documents/x"));
}

/* What was tried out by people who hadn't seen any of this. */
static void test_meant(void) {
    FIRST_OF("Code/harbor/harbor.conf|Code/harbor/src/main.rs", "harb", "Code/harbor");
    FIRST_OF("src/zed/crates/zed/src/zed.rs|src/zed/crates/other/", "zed", "src/zed");
    FIRST_OF("Code/harbor/|Code/harbor/src/|Code/harbor/src/main.rs", "main", "Code/harbor/src/main.rs");
    FIRST_OF("usr/share/terminfo/v/vscode|Applications/Visual Studio Code.app/", "vscode", "Applications/Visual Studio Code.app");
    FIRST_OF("Applications/iTerm.app/|System/Applications/Utilities/Terminal.app/", "term", "System/Applications/Utilities/Terminal.app");
    FIRST_OF("Applications/Zed.app/|Applications/Arc.app/|Users/sam/code/app/", "app", "Applications");
    /* What is only in a folder that is called so is found with it. */
    world inside = world_of(list_of("Users/sam/Kitchen/Paint.md|Users/sam/Kitchen/Kitchen plan.pdf|Users/sam/a.txt"));
    only sure = ANY;
    sure.likely = true;
    CHECK(strstr(ask_for(&inside, "kitch", ANY, 100), "Paint") && !strstr(ask_for(&inside, "kitch", sure, 100), "Paint"));
    CHECK(strstr(ask_for(&inside, "kitch", sure, 100), "Kitchen plan") && strstr(ask_for(&inside, "kitch paint", sure, 100), "Paint"));
    end_world(&inside);
    /* The folder of all apps isn't the answer for one that is called so. */
    world many = world_of(list_of("Applications/Zed.app/|System/Applications/App Store.app/|System/Applications/Apps.app/|Applications/Arc.app/|Users/sam/x/app.txt"));
    const char *apps = ask(&many, "app");
    CHECK(strstr(apps, "App Store") && strstr(apps, "Apps.app") && strstr(apps, "App Store") < strstr(apps, "app.txt") && strstr(apps, "Apps.app") < strstr(apps, "app.txt"));
    /* That all of them end so doesn't count for much, but whoever types it finds them. */
    CHECK(strstr(apps, "Zed.app") > strstr(apps, "app.txt") && strstr(ask(&many, "zed.app"), "Zed.app") && strstr(ask(&many, ".app"), "Zed.app"));
    end_world(&many);
    /* Every long name has some letters in it somewhere. */
    world far = world_of(list_of("Harbour in the evening light, seen from the old pier, third try with the long lens and the red boat in front.jpg|Applications/Visual Studio Code.app/"));
    CHECK(!*ask(&far, "delete") && strstr(ask(&far, "vscd"), "Visual Studio Code"));
    end_world(&far);
    world w = world_of(list_of("Users/sam/Documents/Portfolio links.md|Users/sam/Documents/Taxes/2024.pdf|opt/Documents/Taxes/|"
                               "Users/sam/Documents/other links.md"));
    IS(&w, "portfloio lniks", "Users/sam/Documents/Portfolio links.md");
    IS(&w, "portfolio portfolio links portfolio", "Users/sam/Documents/Portfolio links.md");
    FIRST_OF("Clients/brightleaf/billing/page.tsx|Clients/brightleaf/readme.md", "brighleaf bilng", "Clients/brightleaf/billing");
    FIRST_OF("Users/sam/Sites/home/.vscode/|Applications/Visual Studio Code.app/", "vscode", "Applications/Visual Studio Code.app");
    FIRST_OF("Phonologie Hausarbeit.doc|other.doc", "phonolgie hausarbiet", "Phonologie Hausarbeit.doc");
    FIRST_OF("1-s2.0-S0095447023000781-main.pdf|1-s2.0-S0095447023000111-main.pdf", "23000781", "1-s2.0-S0095447023000781-main.pdf");
    FIRST_OF("1-s2.0-S0095447023000781-main.pdf|1-s2.0-S0095447023000111-main.pdf", "99999999 | 23000781", "1-s2.0-S0095447023000781-main.pdf");
    FIRST_OF("1-s2.0-S0095447023000781-main.pdf|main.pdf", "'3000781 main", "1-s2.0-S0095447023000781-main.pdf");
    /* A folder that is called what was typed comes first, and right after it the best thing in it. */
    list *l = list_of("Films/The Last Ferry (1997)/The Last Ferry.mkv|Shoots/2022-05-21 Hochzeit Anna & Jonas/03 Export/");
    uint32_t export = how_many(l) - 1;
    for (int i = 0; i < 300; i++) {
        char name[64];
        snprintf(name, sizeof name, "Anna-Jonas-%04d.jpg", i);
        add(l, export, str_of(name), (facts){PLAIN_FILE, 9, NOON, 0});
    }
    world shoots = world_of(l);
    FIRST(&shoots, "anna jonas", "Shoots/2022-05-21 Hochzeit Anna & Jonas");
    FIRST(&shoots, "jonas export", "Shoots/2022-05-21 Hochzeit Anna & Jonas/03 Export");
    CHECK(!strcmp(ask_for(&shoots, "last ferry", (only){.below = NONE, .kind = PLAIN_FILE}, 9), "Films/The Last Ferry (1997)/The Last Ferry.mkv"));
    IS(&shoots, "last ferry", "Films/The Last Ferry (1997)|Films/The Last Ferry (1997)/The Last Ferry.mkv");
    end_world(&shoots);
    l = list_of("Users/sam/Invoices/");
    for (int i = 0; i < 300; i++) {
        char name[64];
        snprintf(name, sizeof name, "invoice %d.pdf", i);
        add(l, 2, str_of(name), (facts){PLAIN_FILE, 9, 0, 0});
    }
    shoots = world_of(l);
    FIRST(&shoots, "invoi", "Users/sam/Invoices"), FIRST(&shoots, "invoice 7", "Users/sam/Invoices/invoice 7.pdf");
    end_world(&shoots);
    FIRST_OF("Applications/Visual Studio Code.app/|Users/sam/Archive/Downloads/vscope.txt", "vsc", "Applications/Visual Studio Code.app");
    const char *home = getenv("HOME");
    char *before = home ? strdup(home) : NULL;
    setenv("HOME", "/Users/sam", 1);
    FIRST(&w, "~/Documents/Taxes", "Users/sam/Documents/Taxes"), FIRST(&w, "~/docu", "Users/sam/Documents"), FIRST(&w, "~/", "Users/sam");
    CHECK(!strstr(ask(&w, "~/taxes"), "opt/") && !strcmp(ask(&w, "taxes !~/documents"), "opt/Documents/Taxes"));
    IS(&w, "~", "");
    if (before) setenv("HOME", before, 1);
    else unsetenv("HOME");
    free(before);
    end_world(&w);

    /* A Mac takes these for the same. */
    w = world_of(list_of("Users/sam/Que\u0301bec/a.txt|Users/sam/que-bec/"));
    uint32_t id;
    str typed = str_of("/users/SAM/Qu\u00e9bec");
    CHECK(!find_path(w.view, &(trail){0}, typed, &id) && (any_way = true) && find_loosely(w.view, typed, &id));
    CHECK(!strcmp(path_of(&w.in, w.list, id).at, "/Users/sam/Que\u0301bec"));
    CHECK(find_loosely(w.view, str_of("/"), &id) && id == NONE && !find_loosely(w.view, str_of("/Users/sam/que_bec"), &id));
    CHECK(!find_loosely(w.view, str_of("/Users/sam/Quebec"), &id));
    CHECK(!is_same_name(str_of("caf\u00e9"), str_of("caf\u00e8")) && is_same_name(str_of("caf\u00e9"), str_of("CAFE\u0301")));
    any_way = MAC;
    CHECK(MAC || !find_loosely(w.view, typed, &id));
    end_world(&w);
}

static const char *first_used(const char *used[], const int days[], int n) {
    static char is[99];
    list *l = list_of("a/notes.txt|b/notes.txt|c/d/notes.txt|c/d/other.txt");
    openings all = {0};
    arena a = {0};
    for (int i = 0; i < n; i++) ADD(&a, &all, (opening){str_of(used[i]), NOON - days[i] * DAY});
    world w = {.list = l, .view = new_view(l, how_many(l), NOON, &all)};
    snprintf(is, sizeof is, "%s", ask_for(&w, "notes", ANY, 1));
    /* The same if it was used after the many were looked at. */
    view *old = new_view(l, how_many(l), NOON, &(openings){0});
    old->made = 0;
    let_go_of_view(w.view), w.view = renewed(old, NOON, &all), let_go_of_view(old);
    if (!w.view) w.view = new_view(l, how_many(l), NOON, &all); /* as the finder does */
    CHECK(!strcmp(is, ask_for(&w, "notes", ANY, 1)));
    end_world(&w), drop(&a);
    return is;
}

static void test_used(void) {
#define USED(...) (const char *[]){__VA_ARGS__}
#define AGO(...) (int[]){__VA_ARGS__}
    CHECK(!strcmp(first_used(NULL, NULL, 0), "a/notes.txt"));
    CHECK(!strcmp(first_used(USED("/b/notes.txt"), AGO(0), 1), "b/notes.txt"));
    CHECK(!strcmp(first_used(USED("/c/d/notes.txt", "/gone"), AGO(1, 1), 2), "c/d/notes.txt"));
    /* Lately rather than long ago, and often rather than once. */
    CHECK(!strcmp(first_used(USED("/b/notes.txt", "/c/d/notes.txt"), AGO(90, 1), 2), "c/d/notes.txt"));
    const char *b = "/b/notes.txt";
    CHECK(!strcmp(first_used(USED("/a/notes.txt", b, b, b), AGO(3, 3, 4, 5), 4), "b/notes.txt"));
    /* A new habit wins over an old one, however often that was. */
    const char *a = "/a/notes.txt";
    CHECK(!strcmp(first_used(USED(a, a, a, a, a, a, a, a, b, b), AGO(16, 16, 15, 15, 15, 14, 14, 14, 0, 0), 10), "b/notes.txt"));
    list *l = new_list();
    add(l, NONE, str_of("budget-old.xls"), (facts){PLAIN_FILE, 1, NOON - 900ll * DAY, 0});
    add(l, NONE, str_of("budget-new.xls"), (facts){PLAIN_FILE, 1, NOON - DAY, 0});
    world w = world_of(l);
    FIRST(&w, "budget", "budget-new.xls");
    end_world(&w);
}

/* In a folder, its own name and those above it say nothing. */
static void test_around(void) {
    world w = world_of(list_of("work/tide/notes/tide table.txt|work/tide/notes/list.txt|work/tide/src/main.c|work/tide/tide|work/other.txt"));
    only in = ANY;
    arena a = {0};
    CHECK(find_path(w.view, &(trail){0}, str_of("/work/tide"), &in.below));
#define FINDS(typed, want) CHECK(are_same(ask_for(&w, typed, in, 100), want))
    FINDS("'tide", "work/tide/notes/tide table.txt|work/tide/tide");
    FINDS("'work", "");
    FINDS("'notes", "work/tide/notes|work/tide/notes/list.txt|work/tide/notes/tide table.txt");
    FINDS("'notes 'tide", "work/tide/notes/tide table.txt");
    FINDS("!tide", "work/tide/notes|work/tide/notes/list.txt|work/tide/src|work/tide/src/main.c");
    /* But a folder that is typed as one may be anywhere. */
    FINDS("tide/src", "work/tide/src|work/tide/src/main.c");
    FINDS("^/work/tide/src", "work/tide/src|work/tide/src/main.c");
#undef FINDS
    drop(&a), end_world(&w);
}

static void test_words(void) {
    world w = world_of(list_of("cat.md|main.rs|best.rs|test.rs|finder.rs|benchmark.rs|report-2024.pdf"));
    IS(&w, "cxt", ""), IS(&w, "mian", "main.rs"), IS(&w, "maim", "main.rs"), IS(&w, "amin", "main.rs");
    IS(&w, "fnder", "finder.rs"), IS(&w, "inder", "finder.rs"), IS(&w, "fndxr", ""), IS(&w, "bnchmark", "benchmark.rs");
    IS(&w, "benhcmrak", "benchmark.rs"), IS(&w, "raport", "report-2024.pdf");
    /* Another number is another file. */
    IS(&w, "2025", ""), IS(&w, "report 2025", "report-2024.pdf");
    end_world(&w);

    w = world_of(list_of("src/readme.md|src/main.rs|src/helper.rs|tests/readme.md"));
    const char *none[] = {"'raedme", "^srb", "raedme.md$", "raedme | hleper", "!src !tests", "'read'", "readme$", "^main.rs$"};
    for (int i = 0; i < 8; i++) IS(&w, none[i], "");
    IS(&w, "'readme' ^src", "src/readme.md"), IS(&w, "readme !tests", "src/readme.md"), IS(&w, ".rs$ hleper", "src/helper.rs");
    IS(&w, "^/src/main.rs$", "src/main.rs"), IS(&w, "^src/main.rs$", "src/main.rs"), IS(&w, "/src/main.rs", "src/main.rs");
    IS(&w, "md$ ^src", "src/readme.md"), IS(&w, "!readme !^src", "tests");
    CHECK(are_same(ask(&w, "!readme !^src$"), "src/main.rs|src/helper.rs|tests"));
    CHECK(are_same(ask(&w, "main | helper"), "src/main.rs|src/helper.rs"));
    CHECK(are_same(ask(&w, ""), "src|src/readme.md|src/main.rs|src/helper.rs|tests|tests/readme.md"));
    end_world(&w);

    w = world_of(list_of("main|main.rs|overview|a/main"));
    CHECK(are_same(ask(&w, "^main$ | view"), "main|overview"));
    end_world(&w);

    w = world_of(list_of("docs/report-2024.pdf|src/main_window.rs|README.md|home/me/old report backup.pdf|pics/beach.jpg|"
                         "pics/beach.heic|pics/icon.png|invoice-2025.txt|with space/x.y"));
    FIRST(&w, "rprt24 pdf", "docs/report-2024.pdf"), FIRST(&w, "rprt24", "docs/report-2024.pdf"), FIRST(&w, "raedme", "README.md");
    FIRST(&w, "MAIN-WINDOW", "src/main_window.rs"), FIRST(&w, "'report !backup", "docs/report-2024.pdf");
    FIRST(&w, "^home/ .pdf$", "home/me/old report backup.pdf"), FIRST(&w, "png$", "pics/icon.png");
    FIRST(&w, "'h\\ space/", "with space"), IS(&w, "'raedme", ""), IS(&w, "2026", "");
    CHECK(are_same(ask(&w, "jpg$ | png$"), "pics/beach.jpg|pics/icon.png"));
    CHECK(are_same(ask(&w, "photo"), "pics/beach.jpg|pics/icon.png|pics/beach.heic"));
    IS(&w, "invoice 2026", "invoice-2025.txt");
    end_world(&w);

    question q;
    arena a = {0};
    const char *nothing[] = {"", "  ", "'", "!", "^", "! ^", "/", "///", "!links | !taxes"};
    for (int i = 0; i < 9; i++) CHECK(!read_question(&a, nothing[i], &q));
    const char *something[] = {"|", "$", "!a", " a\\ b ", "| a |", "a | | b"};
    for (int i = 0; i < 6; i++) CHECK(read_question(&a, something[i], &q));
    drop(&a);

    const char *in_order[] = {"", "9", "10", "a", "a2", "a02b", "A10", "a10b", "b"};
    for (int i = 0; i < 9; i++)
        for (int k = 0; k < 9; k++) {
            int is = by_name(str_of(in_order[i]), str_of(in_order[k]));
            CHECK((is > 0) - (is < 0) == (i > k) - (i < k));
        }
    CHECK(!by_name(str_of("a2"), str_of("A2")));
    CHECK(by_name(str_of("Photo 2025.app"), str_of("Photo 2024.app")) < 0 && by_name(str_of("b.app"), str_of("a.txt")) < 0);
    w = world_of(list_of("s/Shot 022.png|s/Shot 100.png|s/Shot 036.png|s/Shot 009.png|s/Shot 010.png"));
    IS(&w, "shot", "s/Shot 009.png|s/Shot 010.png|s/Shot 022.png|s/Shot 036.png|s/Shot 100.png");
    end_world(&w);
}

/* Zeros are zeros, also if there is room for them in what was used for something else. */
static void test_zeros(void) {
    arena a = {0};
    take(&a, 11000), take(&a, 11000);
    CHECK((size_t)(a.end - a.at) >= LARGE_PIECE / 2);
    memset(a.at, 0xA5, (size_t)(a.end - a.at));
    const char *all = take_zeros(&a, LARGE_PIECE / 2);
    for (size_t i = 0; i < LARGE_PIECE / 2; i++) CHECK(!all[i]);
    drop(&a);
}

static void test_letters(void) {
    char long_name[300], typed[300];
    const char *part = "abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyzabcdefghijklmnopqr";
    memset(long_name, 'a', 200), snprintf(long_name + 200, 100, "_%s.txt", part), snprintf(typed, 300, "%s.txt$", part);
    char paths[600];
    snprintf(paths, 600, "café.txt|cafe\u0301.md|cafe.rs|привет.txt|日本語ファイル.txt|한글.txt|%s", long_name);
    world w = world_of(list_of(paths));
    const char *coffee[] = {"cafe", "café", "cafe\u0301", "CAFÉ", "caef"};
    for (int i = 0; i < 5; i++) CHECK(are_same(ask(&w, coffee[i]), "café.txt|cafe\u0301.md|cafe.rs"));
    IS(&w, "ПРИВЕТ", "привет.txt"), IS(&w, "првиет", "привет.txt"), IS(&w, "本語", "日本語ファイル.txt");
    IS(&w, "한그", "한글.txt"), IS(&w, part, long_name), IS(&w, typed, long_name);
    end_world(&w);
}

static void test_marks(void) {
    static const char *const all[][3] = {
        {"src/main.rs", "main", "src/[main].rs"},
        {"src/main.rs", "src main", "[src]/[main].rs"},
        {"src/main.rs", "src/main", "[src]/[main].rs"},
        {"src/main.rs", "srcmain", "[src]/[main].rs"},
        {"src/main.rs", "mian", "src/[main].rs"},
        {"src/main.rs", "maon", "src/[ma]i[n].rs"},
        {"src/MainWindow.rs", "mwin", "src/[M]ain[Win]dow.rs"},
        {"src/MainWindow.rs", "main-window", "src/[MainWindow].rs"},
        {"pets/cat.jpg", "photo", "pets/cat[.jpg]"},
        {"x/Café.txt", "cafe", "x/[Café].txt"},
        {"x/Cafe\u0301.txt", "café", "x/[Cafe\u0301].txt"},
        {"x/\xff\xfeodd\xff", "odd", "x/\xff\xfe[odd]\xff"},
        {"a/b/c.txt", "a", "[a]/b/c.txt"},
        {"a/b/c.txt", ".txt$ !zz", "a/b/c[.txt]"},
        {"a/b/c.txt", "zz | c", "a/b/[c].txt"},
        {"notes.txt", "nts", "[n]o[t]e[s].txt"},
        {"notes.txt", "", "notes.txt"},
    };
    for (size_t i = 0; i < sizeof all / sizeof *all; i++) {
        world w = world_of(list_of(all[i][0]));
        ranges marks = {0};
        question q;
        char text[99] = "", *to = text;
        read_question(&w.in, all[i][1], &q);
        add_marks(&w.in, &marks, w.view, how_many(w.list) - 1, &q, &(effort){.left = INT64_MAX});
        for (size_t at = 0, m = 0; at <= strlen(all[i][0]); at++) {
            if (m < marks.n && marks.at[m].end == at + 1) *to++ = ']', m++;
            if (m < marks.n && marks.at[m].start == at + 1) *to++ = '[';
            *to++ = all[i][0][at];
        }
        if (strcmp(text, all[i][2])) printf("\"%s\" marks %s, not %s\n", all[i][1], text, all[i][2]), exit(1);
        end_world(&w);
    }
}

/* ---- Whatever the tables say, looking at one after the other says too ---- */

static size_t random_name(char *to) {
    static const char *const BITS[] = {"src", "main", "view", "test", "note", "a",    "b",   "ab",   "Foto", "READ",       "me",
                                       "café", "cafe\u0301", "über", "日本", "2024", "7", "json", "rs", "txt", "-", "_",
                                       ".",   " ",    ".",    "node", "Mode", "İ",    "index", "лес",  "(",    "x1",         "\xff"};
    size_t n = 0;
    if (!below(40)) {
        while (n < 36) to[n++] = "0159aec"[below(7)];
        return n;
    }
    for (size_t k = 1 + below(5); k--;) {
        const char *bit = BITS[below(33)];
        memcpy(to + n, bit, strlen(bit)), n += strlen(bit);
    }
    /* Those two are no names. */
    if (n < 3 && !memcmp(to, "..", n)) to[n++] = 'a';
    return n;
}

static void add_random(list *l, size_t count) {
    arena a = {0};
    map seen = {.in = &a};
    folders all = {0};
    ADD(&a, &all, NONE);
    while (count--) {
        /* Deep down if there are few, and side by side if there are many. */
        uint32_t up = all.at[all.n - 1 - below(min_of(all.n, count < 100 ? 9 : SIZE_MAX))];
        char name[64];
        size_t n = random_name(name);
        bool is_new;
        map_at(&seen, hash_of(name, n) ^ mixed(up), &is_new);
        facts f = {below(4) ? PLAIN_FILE : FOLDER, below(5) * 1000, (int64_t)below(4) * 100, 0};
        if (f.kind == PLAIN_FILE && f.size && !below(3)) f.holes = below(f.size + 1);
        if (!is_new) continue;
        uint32_t id = add(l, up, (str){name, n}, f);
        if (f.kind == FOLDER) ADD(&a, &all, id);
    }
    drop(&a);
}

/* Something somebody might type looking for one of these. */
static size_t random_word(arena *a, const list *l, char *to) {
    static const char *const AROUND[][2] = {{"'", ""}, {"'", "'"}, {"^", ""}, {"", "$"}, {"^", "$"}, {"!", ""}, {"!", "$"}, {"/", ""}, {"", "/"}, {"", " | ab"}};
    str path = path_of(a, l, (uint32_t)below(how_many(l)));
    size_t from = below(path.n), n = min_of(1 + below(10), path.n - from), k = 0;
    char word[16];
    bool lose = !below(3);
    for (size_t i = from; i < from + n; i++)
        if (!strchr(" !'^$|\\", path.at[i]) && !(lose && !below(4))) word[k++] = path.at[i];
    if (k > 1 && !below(4)) {
        size_t i = below(k - 1);
        char was = word[i];
        if (below(2)) word[i] = 'e';
        else word[i] = word[i + 1], word[i + 1] = was;
    }
    size_t what = below(14);
    const char *const *around = what < 10 ? AROUND[what] : (const char *const[]){"", ""};
    return (size_t)snprintf(to, 60, "%s%.*s%s", around[0], (int)k, word, around[1]);
}

/* One that has no tables. */
static view *slow_view(list *l, int64_t at, const openings *opened) {
    view *v = must(calloc(1, sizeof *v)), *quick = new_view(l, how_many(l), at, &(openings){0});
    arena a = {0};
    uses used = find_used(&a, quick, opened);
    let_go_of_view(quick);
    atomic_fetch_add(&l->users, 1);
    *v = (view){.users = 1, .list = l, .names = new_table(l, 0, at, &used), .n = how_many(l), .made = at};
    v->gone = gone_now(&v->in, l, v->n);
    uint32_t *ids = TAKE(&v->in, uint32_t, v->n);
    for (uint32_t i = 0; i < v->n; i++) ids[i] = i;
    habits h = habits_of(&v->in, l, at, &used);
    v->fresh = table_of_few(&v->in, &h, ids, v->n);
    drop(&a);
    return v;
}

static void test_random(uint64_t first, uint64_t rounds) {
    for (uint64_t seed = first; seed < first + rounds; seed++) {
        seed_with(seed);
        list *l = new_list();
        arena a = {0};
        openings opened = {0};
        add_random(l, (size_t[]){1, 8, 60, 900}[below(4)]);
        for (size_t i = below(5); i--;)
            ADD(&a, &opened, (opening){path_of(&a, l, (uint32_t)below(how_many(l))), NOON - (int64_t)below(5000000)});
        view *quick = new_view(l, how_many(l), NOON, &opened), *slow = slow_view(l, NOON, &opened);
        /* Half of it came later. What that is near to isn't known, so only what is found is compared. */
        view *half = new_view(l, how_many(l) / 2, NOON, &opened), *later = renewed(half, NOON, &opened);
        let_go_of_view(half);
        for (int k = 0; k < 12; k++) {
            char typed[200];
            size_t n = random_word(&a, l, typed), most = (size_t[]){1, 3, 10, 50, SIZE_MAX}[below(5)];
            if (!below(3)) typed[n++] = ' ', random_word(&a, l, typed + n);
            only o = ANY;
            size_t what = below(6);
            if (what == 0) o.below = (uint32_t)below(how_many(l));
            if (what == 1) o.kind = FOLDER;
            if (what == 2) o.min_size = 2000, o.before = 300;
            if (what == 3) o.smaller_than = 2000;
            if (what == 4) o.since = 300;
            question q;
            read_question(&a, typed, &q);
            finds want = find_only(&a, slow, &q, o, most), got = find_only(&a, quick, &q, o, most);
            bool fine = want.n == got.n;
            for (uint32_t i = 0; i < got.n && fine; i++)
                fine = got.at[i].cost == want.at[i].cost && (most != SIZE_MAX || got.at[i].id == want.at[i].id);
            if (!fine) printf("seed %llu, \"%s\", %zu: %u and %u\n", (unsigned long long)seed, typed, most, got.n, want.n), exit(1);
            finds some = find(&a, later, &q, o, most);
            finds *each[] = {&got, &some};
            for (int which = 0; which < 2; which++)
                for (uint32_t i = 0; i < each[which]->n; i++) {
                    uint32_t id = each[which]->at[i].id;
                    ranges marks = {0};
                    CHECK(allows(&o, quick, id));
                    add_marks(&a, &marks, which ? later : quick, id, &q, &(effort){.left = INT64_MAX});
                    size_t len = path_of(&a, l, id).n;
                    for (uint32_t m = 0; m < marks.n; m++)
                        CHECK(marks.at[m].start < marks.at[m].end && marks.at[m].end <= len &&
                              (!m || marks.at[m - 1].end < marks.at[m].start));
                }
        }
        let_go_of_view(quick), let_go_of_view(slow), let_go_of_view(later), let_go_of_list(l);
        drop(&a);
    }
}

/* ---- Nothing takes long ---- */

static void test_limits(void) {
    seed_with(5);
    list *l = new_list();
    add_random(l, 13000);
    world w = world_of(l);
    const char *typed[] = {"src", "e", "main view", "!src", "txt$", "^main", "foto", "ab/view", "nodejosn", "qqzz", "", "2024 | лес", "!e", "src !a !e"};
    for (int i = 0; i < 14; i++) {
        question q;
        arena a = {0};
        read_question(&a, typed[i], &q);
        /* Each once, the best first, and the same ones as they are shown. */
        finds all = find_only(&a, w.view, &q, ANY, SIZE_MAX), shown = find(&a, w.view, &q, ANY, SIZE_MAX);
        map seen = {.in = &a}, once = {.in = &a};
        bool is_new;
        for (uint32_t k = 0; k < all.n; k++) {
            map_at(&seen, all.at[k].id, &is_new);
            CHECK(is_new && (!k || by_find(all.at + k - 1, all.at + k) < 0));
        }
        CHECK(all.n == shown.n);
        for (uint32_t k = 0; k < shown.n; k++) map_at(&once, shown.at[k].id, &is_new), CHECK(is_new && map_find(&seen, shown.at[k].id));
        for (int k = 0; k < 5; k++) {
            size_t most = (size_t[]){0, 1, 10, 70, 500}[k];
            CHECK(find(&a, w.view, &q, ANY, most).n == min_of(most, all.n));
        }
        drop(&a);
    }
    end_world(&w);
    w = world_of(new_list());
    IS(&w, "src", ""), IS(&w, "", ""), IS(&w, "srcc mian", "");
    end_world(&w);

    /* As deep as it gets. */
    l = new_list();
    uint32_t at = NONE;
    for (int i = 0; i < 12000; i++) at = add(l, at, str_of("d"), (facts){FOLDER, 0, 0, 0});
    add(l, at, str_of("target_file.txt"), (facts){PLAIN_FILE, 0, 0, 0});
    view *both[] = {new_view(l, how_many(l), NOON, &(openings){0}), slow_view(l, NOON, &(openings){0})};
    const char *deep[] = {"d/target_file", "target", "tarqet_file", "d target", "target zzz", "^d/d/target"};
    for (int i = 0; i < 12; i++) {
        arena a = {0};
        question q;
        ranges marks = {0};
        read_question(&a, deep[i / 2], &q);
        finds all = find(&a, both[i % 2], &q, (only){.below = at, .kind = -1}, 9);
        CHECK(all.n == (i / 2 < 5));
        if (all.n) add_marks(&a, &marks, both[i % 2], all.at[0].id, &q, &(effort){.left = INT64_MAX});
        drop(&a);
    }
    let_go_of_view(both[0]), let_go_of_view(both[1]), let_go_of_list(l);

    /* How long it takes to say where a word was, is limited too. */
    w = world_of(list_of("a/report.txt"));
    char huge[4000] = "report | ";
    for (int i = 9; i < 3999; i++) huge[i] = (char)('a' + i % 23);
    question q;
    ranges marks = {0};
    read_question(&w.in, huge, &q);
    effort some = {.left = 200000, .stop = NULL};
    add_marks(&w.in, &marks, w.view, 1, &q, &some);
    CHECK(marks.n == 1 && some.left > 0);
    end_world(&w);

    /* What might be tried in endless ways. */
    enum { room = 200 };
    char *paths = must(calloc(1, 20000)), *to = paths, *long_ones[8];
    to += snprintf(to, room, "x/");
    for (int i = 0; i < 455; i++) to += snprintf(to, room, "aaaaaaaa/");
    to += snprintf(to, room, "aaaaaaaa|");
    for (int i = 0; i < 120; i++) to += snprintf(to, room, "a ");
    to += snprintf(to, room, "b.txt|a");
    for (int i = 0; i < 1200; i++) *to++ = 'x';
    to += snprintf(to, room, "b|");
    for (int i = 0; i < 131; i++) to += snprintf(to, room, i ? "/main" : "main");
    double start = now();
    w = world_of(list_of(paths));
    for (int i = 0; i < 8; i++) {
        static const struct {
            const char *first, *each, *last;
            int times;
        } made[] = {{"x", "a", "", 35},      {"", "a", "c", 40},   {"", "mian/", "x", 130}, {"", "main/", "main", 130},
                    {"", "mian ", "", 60}, {"", "a ", "", 200}, {"", "a/", "aaaa", 300},  {"", "x", "", 5000}};
        to = long_ones[i] = must(malloc(6000));
        to += snprintf(to, room, "%s", made[i].first);
        for (int k = 0; k < made[i].times; k++) to += snprintf(to, room, "%s", made[i].each);
        snprintf(to, room, "%s", made[i].last);
        question q;
        read_question(&w.in, long_ones[i], &q);
        finds all = find(&w.in, w.view, &q, ANY, 50);
        for (uint32_t k = 0; k < all.n; k++) add_marks(&w.in, &(ranges){0}, w.view, all.at[k].id, &q, &(effort){.left = INT64_MAX});
        free(long_ones[i]);
    }
    CHECK(now() - start < 5);
    end_world(&w), free(paths);

    /* Many that are all but the same. Whatever is typed, it ends soon, and one that is called just that is there. */
    l = new_list();
    uint32_t in = add(l, NONE, str_of("many"), (facts){FOLDER, 0, 0, 0});
    for (int i = 0; i < 200000; i++) {
        char name[80];
        size_t n = (size_t)snprintf(name, sizeof name, "Report-2026-12-Quarterly-Export-%06d.pdf", i);
        add(l, in, (str){name, n}, (facts){PLAIN_FILE, i == 199999 ? 500 : 0, 0, 0});
    }
    w = world_of(l);
    /* The one that isn't left out is found among all the others. */
    for (int i = 0; i < 4; i++) {
        const char *each[] = {"report", "'report", "pdf$", "reprot"};
        arena a = {0};
        question q;
        effort e = {.left = MOST_EFFORT / 5, .stop = NULL};
        only big = {.below = NONE, .kind = -1, .min_size = 100};
        read_question(&a, each[i], &q);
        finds all = search(&a, w.view, &q, big, 50, &e);
        CHECK(all.n == 1 && size_of(l, all.at[0].id) == 500 && !e.cut_short);
        drop(&a);
    }
    char page[5000] = "";
    for (int i = 0; i < 600; i++) snprintf(page + strlen(page), 20, "r%d q ", i);
    const char *hard[] = {"report-2026-12-quarterly-export-123456.pd", "reprot-2026-12-quarterly-exprot-1", "r e p o r t", "'e 'a 'o 'r 't",
                          "a | e r | o s | t 1 | 2 3 | 4 5 | 6 7 | 8", "/r/e/p", "!e", page};
    for (int i = 0; i < 8; i++) {
        arena a = {0};
        question q;
        effort e = {.left = MOST_EFFORT, .stop = NULL};
        read_question(&a, hard[i], &q);
        start = now();
        finds all = search(&a, w.view, &q, ANY, 50, &e);
        double took = now() - start;
        if (took > 1) printf("\"%.40s\" took %.2f s\n", hard[i], took), exit(1);
        CHECK(i || (all.n && !strcmp(path_of(&a, l, all.at[0].id).at, "/many/Report-2026-12-Quarterly-Export-123456.pdf")));
        /* Nor does it go on when nobody waits for it. */
        int32_t stop = 0;
        finder_stop(&stop);
        e = (effort){.left = MOST_EFFORT, .stop = &stop}, start = now();
        search(&a, w.view, &q, ANY, 50, &e);
        CHECK(now() - start < .3);
        drop(&a);
    }
    end_world(&w);
}

/* ---- What is on a disk ---- */

static char here[PATH_MAX];
static char *in_here(const char *name) {
    static char all[4][PATH_MAX + 99];
    static int i;
    i = (i + 1) % 4;
    snprintf(all[i], sizeof *all, "%s/%s", here, name);
    return all[i];
}

typedef MANY(char *) texts_of_all;

/* Everything in a list, sorted, to compare it. */
static texts_of_all all_in(arena *a, const list *l) {
    texts_of_all all = {0};
    for (uint32_t id = 0; id < how_many(l); id++) {
        if (is_gone(l, id)) continue;
        str path = path_of(a, l, id);
        char *text = take(a, path.n + 100);
        bool is_file = l->kinds[id] == PLAIN_FILE;
        snprintf(text, path.n + 100, "%s %d %llu %lld %llu", path.at, l->kinds[id], is_file ? (unsigned long long)size_of(l, id) : 0,
                is_file ? (long long)modified(l, id) : 0, (unsigned long long)holes(l, id));
        ADD(a, &all, text);
    }
    CHECK(all.n == living(l));
    if (all.n) qsort(all.at, all.n, sizeof(char *), by_text);
    return all;
}

static bool are_alike_now(const list *a, const list *b, bool say) {
    arena in = {0};
    texts_of_all x = all_in(&in, a), y = all_in(&in, b);
    bool alike = x.n == y.n;
    for (uint32_t i = 0; i < min_of(x.n, y.n); i++) {
        if (!strcmp(x.at[i], y.at[i])) continue;
        if (say) printf("%s is not %s\n", x.at[i], y.at[i]);
        alike = false;
        break;
    }
    drop(&in);
    return alike;
}

static list *read_now(const rules *r) {
    list *l = new_list();
    walk w = new_walk(r, l);
    read_everything(&w);
    CHECK(!w.open);
    return l;
}

static void remove_all(const char *path) {
    struct stat is;
    if (lstat(path, &is)) return;
    if (S_ISDIR(is.st_mode)) {
        DIR *d = opendir(path);
        CHECK(d);
        for (struct dirent *e; (e = readdir(d));) {
            char more[4096];
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            CHECK(snprintf(more, sizeof more, "%s/%s", path, e->d_name) < 4096);
            remove_all(more);
        }
        closedir(d);
        CHECK(!rmdir(path));
    } else CHECK(!unlink(path));
}

static void write_file(const char *path, size_t n) {
    int file = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    CHECK(file >= 0 && write_all(file, "................................................................", n));
    close(file);
}

/* Changes a random folder in some way. */
static void change_something(const char *root) {
    char path[4096], other[4096], name[80];
    list *l = new_list();
    rules r = rules_for((str){root, strlen(root)}, NULL, 0, 0);
    walk w = new_walk(&r, l);
    read_everything(&w);
    arena a = {0};
    folders all = {0};
    size_t root_n = strlen(root);
    for (uint32_t id = 0; id < how_many(l); id++)
        if (l->kinds[id] == FOLDER && path_of(&a, l, id).n >= root_n) ADD(&a, &all, id);
    for (size_t k = 1 + below(12); k--;) {
        const char *folder = path_of(&a, l, all.at[below(all.n)]).at;
        struct stat is;
        /* A file may have taken its place just now. */
        if (stat(folder, &is) || !S_ISDIR(is.st_mode) || strlen(folder) > LONGEST_PATH / 2) continue;
        name[random_name(name)] = 0;
        /* A Mac only takes names that are text. */
        if (!strcmp(name, ".") || !strcmp(name, "..") || (MAC && strchr(name, '\xff'))) continue;
        snprintf(path, sizeof path, "%s/%s", folder, name);
        snprintf(other, sizeof other, "%s/other %zu", path_of(&a, l, all.at[below(all.n)]).at, below(20));
        switch (below(8)) {
        case 0: case 1: remove_all(path), write_file(path, below(60)); break;
        case 2: case 3: remove_all(path), CHECK(!mkdir(path, 0755)); write_file(strcat(path, "/inner"), 5); break;
        case 4: remove_all(path), CHECK(!symlink("inner", path)); break;
        case 5: remove_all(path); break;
        case 6: if (strlen(folder) > root_n) remove_all(folder); break;
        /* It, and all in it, goes somewhere else. */
        default: if (strlen(folder) > root_n && strlen(other) < LONGEST_PATH / 4 && lstat(other, &is)) (void)!rename(folder, other);
        }
    }
    let_go_of_list(l), drop(&a), drop(&r.in);
}

/* Whoever searches while a folder that got another name is taken in finds all in it, as it was. */
static void test_moment(void) {
    char *root = strdup(in_here("moment"));
    char path[4096], other[4096];
    remove_all(root), CHECK(!mkdir(root, 0755));
    snprintf(path, sizeof path, "%s/old", root), CHECK(!mkdir(path, 0755));
    snprintf(path, sizeof path, "%s/old/report.txt", root), write_file(path, 5);
    finder f = {.root = str_of(root), .hold = 60, .until = now() + 1e6};
    pthread_mutex_init(&f.lock, NULL), pthread_cond_init(&f.wake, NULL);
    work w = {.f = &f};
    rules r = rules_for(f.root, NULL, 0, 0);
    start_notes(&w.notes, root, (moment){0}, 0);
    CHECK(read_again(&w, &r, root_now(&f)));
    world before = {.list = w.list, .view = f.view};
    atomic_fetch_add(&f.view->users, 1), atomic_fetch_add(&w.list->users, 1);
    snprintf(path, sizeof path, "%s/old", root), snprintf(other, sizeof other, "%s/new", root), CHECK(!rename(path, other));
    for (int tries = 0; tries < 100 && f.view == before.view; tries++) CHECK(follow(&w, &r) != CANT_TELL), nap(MAC ? .03 : .001);
    world after = {.list = w.list, .view = f.view};
    CHECK(strstr(ask_for(&before, "report", ANY, 9), "/old/report.txt") && !strstr(ask_for(&before, "report", ANY, 9), "/new/"));
    CHECK(strstr(ask_for(&after, "report", ANY, 9), "/new/report.txt") && !strstr(ask_for(&after, "report", ANY, 9), "/old/"));
    CHECK(totals_of(before.view)->files[0] == totals_of(after.view)->files[0]);
    end_world(&before), drop(&after.in), end_notes(&w.notes);
    let_go_of_view(f.view), let_go_of_list(w.list), drop(&w.used_in), drop(&w.held_up_in), drop(&r.in);
    remove_all(root), free(root);
}

static void test_follow(uint64_t first, uint64_t rounds) {
    for (uint64_t seed = first; seed < first + rounds; seed++) {
        seed_with(seed);
        char *root = strdup(in_here("world"));
        remove_all(root);
        CHECK(!mkdir(root, 0755));
        for (int i = 0; seed % 4 == 1 && i < 6000; i++) {
            char path[4096];
            if (!(i % 60)) snprintf(path, sizeof path, "%s/f%d", root, i / 60), CHECK(!mkdir(path, 0755));
            snprintf(path, sizeof path, "%s/f%d/file %d.txt", root, i / 60, i), write_file(path, (size_t)i % 50);
        }
        finder f = {.root = str_of(root), .hold = 60, .until = now() + 1e6};
        pthread_mutex_init(&f.lock, NULL), pthread_cond_init(&f.wake, NULL);
        work w = {.f = &f};
        str skip = str_of(strdup(in_here("world/src")));
        rules r = rules_for(f.root, &skip, 1, 0);
        change_something(root);
        start_notes(&w.notes, root, (moment){0}, 0);
        CHECK(read_again(&w, &r, root_now(&f)));
        for (int k = 0; k < 10; k++) {
            /* Only now and then all of it goes at once. */
            if (k == 7 && seed % 4 == 1)
                for (int i = 0; i < 60; i++) {
                    char path[4096];
                    snprintf(path, sizeof path, "%s/f%d", root, i), remove_all(path);
                }
            change_something(root);
            if (k % 3 == 2) begin_again(&w);
            CHECK(follow(&w, &r) != CANT_TELL && !w.again);
            list *l = read_now(&r);
            /* A Mac may tell of it a moment later. */
            for (int tries = 0; MAC && tries < 100 && !are_alike_now(w.list, l, false); tries++) {
                nap(.03);
                CHECK(follow(&w, &r) != CANT_TELL);
            }
            CHECK(are_alike_now(w.list, l, true));
            /* And it is searched like one that was made from nothing, but for words with a mistake in them, which new names are looked
             * through for more closely. */
            world old = {.list = w.list, .view = f.view};
            world new = {.list = l, .view = new_view(l, how_many(l), (int64_t)clock_now(), &(openings){0})};
            const char *typed[] = {"main", "src b", "innre", "!a", "other 1", "'me", "view/test"};
            for (int i = 0; i < 7; i++) {
                question q;
                read_question(&new.in, typed[i], &q);
                finds x = find(&new.in, new.view, &q, ANY, SIZE_MAX), y = find(&new.in, old.view, &q, ANY, SIZE_MAX);
                texts_of_all a = {0}, b = {0};
                CHECK(x.n == y.n);
                for (uint32_t n = 0; n < x.n; n++) {
                    ADD(&new.in, &a, (char *)(uintptr_t)path_of(&new.in, l, x.at[n].id).at);
                    ADD(&new.in, &b, (char *)(uintptr_t)path_of(&new.in, w.list, y.at[n].id).at);
                }
                if (x.n) qsort(a.at, a.n, sizeof(char *), by_text), qsort(b.at, b.n, sizeof(char *), by_text);
                for (uint32_t n = 0; n < x.n; n++) CHECK(!strcmp(a.at[n], b.at[n]));
            }
            end_world(&new);
        }
        CHECK(w.list->gone_n < 4096);
        end_notes(&w.notes);
        let_go_of_view(f.view), let_go_of_list(w.list), drop(&w.used_in), drop(&w.held_up_in), drop(&r.in);
        remove_all(root), free(root), free((char *)(uintptr_t)skip.at);
    }
}

/* What couldn't be read is missing, says so, and is there once it can be. */
static void test_held_up(void) {
    char *root = strdup(in_here("held"));
    const char *names[] = {"held/a", "held/a/slow one", "held/b", "held/b/slow two"};
    CHECK(!mkdir(root, 0755));
    for (int i = 0; i < 4; i++) CHECK(!mkdir(in_here(names[i]), 0755));
    write_file(in_here("held/a/slow one/first.txt"), 10), write_file(in_here("held/b/slow two/second.txt"), 20);
    finder f = {.root = str_of(root), .hold = 60, .until = now() + 1e6};
    pthread_mutex_init(&f.lock, NULL), pthread_cond_init(&f.wake, NULL);
    work w = {.f = &f};
    rules r = rules_for(f.root, NULL, 0, 0);
    finder_total t;
    start_notes(&w.notes, root, (moment){0}, 0);
#define TOTAL_IS(folder, bytes, part) \
    (finder_total_of(&f, in_here(folder), &t) && t.size == (bytes) && !t.incomplete == !(part))
#define FOLLOW_UNTIL(what) \
    do { \
        for (int tries = 0; tries < (MAC ? 100 : 1) && !(what); tries++) { \
            if (tries) nap(.03); \
            CHECK(follow(&w, &r) != CANT_TELL); \
        } \
        CHECK(what); \
    } while (0)
    /* When everything is read. */
    atomic_store(&held_up, "slow");
    CHECK(read_again(&w, &r, root_now(&f)));
    CHECK(f.unread == 2 && w.held_up.n == 2 && TOTAL_IS("held", 0, true));
    /* Only one of them is tried again, and only now and then. */
    atomic_store(&held_up_times, 0);
    for (int i = 0; i < 3; i++) CHECK(follow(&w, &r) == NOTHING_NEW);
    CHECK(held_up_times == 1 && w.held_up.n == 2);
    atomic_store(&held_up, NULL), w.try_at = 0;
    FOLLOW_UNTIL(TOTAL_IS("held", 30, false));
    CHECK(!w.held_up.n);
    /* When something changed in there. What was known of it stays. */
    atomic_store(&held_up, "slow two"), atomic_store(&held_up_times, 0);
    nap(MAC ? 0 : 1.1);
    write_file(in_here("held/b/slow two/third.txt"), 40);
    FOLLOW_UNTIL(w.held_up.n == 1);
    CHECK(TOTAL_IS("held", 30, true) && TOTAL_IS("held/a", 10, false));
    write_file(in_here("held/b/slow two/fourth.txt"), 50), write_file(in_here("held/a/fifth.txt"), 60);
    FOLLOW_UNTIL(TOTAL_IS("held/a", 70, false));
    CHECK(held_up_times == 1 && w.held_up.n == 1);
    atomic_store(&held_up, NULL), w.try_at = 0;
    FOLLOW_UNTIL(TOTAL_IS("held", 180, false));
    end_notes(&w.notes);
    let_go_of_view(f.view), let_go_of_list(w.list), drop(&w.used_in), drop(&w.held_up_in), drop(&r.in);
    remove_all(root), free(root);
}

/* Some folders open, but can't be listed. Only what may work later is tried again, and only for that the next app that starts
 * reads everything again. */
static void test_unlisted(void) {
    char *root = strdup(in_here("unlisted")), *store = strdup(in_here("unlisted store"));
    CHECK(!mkdir(root, 0755) && !mkdir(in_here("unlisted/shut"), 0755));
    write_file(in_here("unlisted/shut/first.txt"), 10), write_file(in_here("unlisted/second.txt"), 20);
    struct stat is;
    CHECK(!stat(in_here("unlisted/shut"), &is));
    rules r = rules_for(str_of(root), NULL, 0, 0);
    finder_total t;
    const int whys[] = {EPERM, EACCES, EIO, EINTR, EMFILE};
    for (int i = 0; i < 5; i++) {
        bool later = i > 2;
        finder f = {.root = str_of(root), .store = store, .hold = 60, .until = now() + 1e6};
        pthread_mutex_init(&f.lock, NULL), pthread_cond_init(&f.wake, NULL);
        work w = {.f = &f};
        start_notes(&w.notes, root, (moment){0}, 0);
        atomic_store(&unlisted_for, whys[i]), atomic_store(&unlisted, is.st_ino);
        CHECK(read_again(&w, &r, root_now(&f)));
        CHECK(f.unread == 1 && w.held_up.n == later && TOTAL_IS("unlisted", 20, true));
        save_list(&w);
        about about;
        char path[4096];
        in_store(&f, "list", path);
        list *l = load(path, options_of(&f), f.root, &about);
        CHECK(l && !about.read == later);
        let_go_of_list(l);
        /* It is there once it can be listed and something says so. */
        atomic_store(&unlisted, 0), w.try_at = 0;
        nap(MAC ? 0 : 1.1);
        write_file(in_here("unlisted/shut/other.txt"), 1);
        FOLLOW_UNTIL(TOTAL_IS("unlisted", 31, false));
        CHECK(!w.held_up.n);
        /* And if it can't be listed any more, only what isn't for this app is forgotten. */
        atomic_store(&unlisted, is.st_ino);
        nap(MAC ? 0 : 1.1);
        CHECK(!unlink(in_here("unlisted/shut/other.txt")));
        FOLLOW_UNTIL(TOTAL_IS("unlisted", i < 2 ? 20 : 31, true));
        CHECK(w.held_up.n == later);
        atomic_store(&unlisted, 0);
        end_notes(&w.notes);
        let_go_of_view(f.view), let_go_of_list(w.list), drop(&w.used_in), drop(&w.held_up_in);
    }
#undef TOTAL_IS
#undef FOLLOW_UNTIL
    drop(&r.in);
    remove_all(root), remove_all(store), free(root), free(store);
}

/* What changed while nobody searched is there without reading everything again. A Mac noted it, also in files that were
 * written to in place. Where notes are missing, that is known. */
static void test_started_again(void) {
    char *root = strdup(in_here("again")), *store = strdup(in_here("store"));
    CHECK(!mkdir(root, 0755) && !mkdir(in_here("again/a"), 0755) && !mkdir(in_here("again/b"), 0755));
    write_file(in_here("again/a/in place"), 10), write_file(in_here("again/a/gone"), 20), write_file(in_here("again/b/stays"), 40);
    finder f = {.root = str_of(root), .store = store, .hold = 60, .until = now() + 1e6};
    pthread_mutex_init(&f.lock, NULL), pthread_cond_init(&f.wake, NULL);
    rules r = rules_for(f.root, NULL, 0, 0);
    finder_total t;
    for (int time = 0; time < 4; time++) {
        work w = {.f = &f};
        load_list(&w, root_now(&f), &r);
        CHECK(!w.list == !time);
        /* The last time, as if they were other notes than the list knows of. */
        moment from = w.about.noted;
        if (time == 3) from.notes ^= 1;
        CHECK(!MAC || !time || (w.about.noted.change && w.about.noted.notes));
        start_notes(&w.notes, root, from, UINT64_MAX);
        if (!time) CHECK(read_again(&w, &r, root_now(&f)));
        uint64_t size = time == 0 ? 70 : time == 1 ? 1000 + 40 + 5 : 2000 + 40 + 5;
        told is = NOTHING_NEW;
        for (int tries = 0; tries < (MAC ? 100 : 1) && (!tries || !finder_total_of(&f, root, &t) || t.size != size); tries++) {
            if (tries) nap(.03);
            CHECK((is = follow(&w, &r)) != CANT_TELL);
        }
        CHECK(finder_total_of(&f, root, &t) && t.size == size && t.files == 3 && !t.incomplete);
        CHECK(w.missed == (MAC && time == 3) && !is_old(&w));
        if (time == 3) w.about.read -= (int64_t)REREAD_UNTOLD, CHECK(is_old(&w) == MAC);
        w.unsaved = true, save_list(&w), end_notes(&w.notes);
        view *old = f.view;
        f.view = NULL;
        let_go_of_view(old), let_go_of_list(w.list), drop(&w.used_in), drop(&w.held_up_in);
        if (time > 1) continue;
        /* So that nothing but the file itself is new. */
        nap(SLACK + 1.1);
        int file = open(in_here("again/a/in place"), O_WRONLY);
        CHECK(file >= 0 && !ftruncate(file, 1000 * (time + 1)) && !close(file));
        if (!time) unlink(in_here("again/a/gone")), write_file(in_here("again/b/new"), 5);
        /* Linux tells nothing of the file, so there the folder has to. */
        else if (!MAC) write_file(in_here("again/a/other"), 0), unlink(in_here("again/a/other"));
    }
    drop(&r.in), remove_all(store), remove_all(root), free(store), free(root);
}

/* Nothing tells of a file that was written to in place on Linux, or while a Mac missed something. It is found when everything
 * is looked at again, without another list. */
static void test_looked_at_again(void) {
    char *root = strdup(in_here("looked"));
    CHECK(!mkdir(root, 0755));
    for (int i = 0; i < 2500; i++) {
        char name[32];
        snprintf(name, sizeof name, "looked/%d", i), CHECK(!mkdir(in_here(name), 0755));
        snprintf(name, sizeof name, "looked/%d/file", i), write_file(in_here(name), 10);
    }
    nap(SLACK + 1.1);
    finder f = {.root = str_of(root), .hold = 60, .until = now() + 1e6};
    pthread_mutex_init(&f.lock, NULL), pthread_cond_init(&f.wake, NULL);
    rules r = rules_for(f.root, NULL, 0, 0);
    work w = {.f = &f};
    CHECK(read_again(&w, &r, root_now(&f)));
    list *l = w.list;
    uint32_t n = how_many(l);
    for (int i = 0; i < 2500; i += 7) {
        char name[32];
        snprintf(name, sizeof name, "looked/%d/file", i);
        int file = open(in_here(name), O_WRONLY);
        CHECK(file >= 0 && !ftruncate(file, 1000) && !close(file));
    }
    /* Without notes, as a Mac would have some of this. */
    CHECK(follow(&w, &r) == NOTHING_NEW && !is_old(&w));
    w.about.read -= (int64_t)REREAD;
    CHECK(is_old(&w));
    begin_again(&w);
    int turns = 0;
    for (; w.again; turns++) CHECK(turns < 1000 && follow(&w, &r) != CANT_TELL);
    CHECK(!is_old(&w) && w.unsaved && w.list == l && how_many(l) == n && !l->gone_n);
    uint64_t size = 0;
    for (uint32_t id = 0; id < n; id++) size += size_of(l, id);
    CHECK(size == 2500 * 10 + 358 * 990);
    let_go_of_view(f.view), let_go_of_list(w.list), drop(&w.used_in), drop(&w.held_up_in), drop(&r.in);
    remove_all(root), free(root);
}

/* What an app learns if it asks as soon as it is told. */
static void ask_what_is_left_out(void *of) {
    finder_status is;
    finder_get_status(((finder **)of)[0], &is);
    *((uint32_t **)of)[1] = is.left_out;
}
/* What the user hasn't allowed yet isn't in there. Once it is, only that is read. */
static void test_allowed(void) {
    if (!MAC) return;
    char *root = strdup(in_here("home")), *was = strdup(getenv("HOME")), *store = strdup(in_here("store"));
    const char *names[] = {"home/Desktop", "home/Documents", "home/Documents/Work", "home/Documents/Work/Documents", "home/Other", "home/Other/Documents"};
    CHECK(!mkdir(root, 0755));
    for (int i = 0; i < 6; i++) CHECK(!mkdir(in_here(names[i]), 0755));
    write_file(in_here("home/Desktop/a"), 1), write_file(in_here("home/Documents/b"), 2), write_file(in_here("home/Documents/Work/c"), 4);
    write_file(in_here("home/Documents/Work/Documents/d"), 8), write_file(in_here("home/Other/Documents/e"), 16);
    setenv("HOME", root, 1);
    finder f = {.root = str_of(root), .store = store, .hold = 60, .until = now() + 1e6};
    pthread_mutex_init(&f.lock, NULL), pthread_cond_init(&f.wake, NULL);
    uint32_t heard;
    void *asks[] = {&f, &heard};
    f.changed = ask_what_is_left_out, f.context = asks;
    finder_total t;
    uint32_t top = root_now(&f);
#define TOTAL_IS(folder, bytes, part) \
    (finder_total_of(&f, in_here(folder), &t) && t.size == (bytes) && !t.incomplete == !(part))
    /* Each time as when the app is opened again, with other folders allowed than the last time. */
    const uint32_t first[] = {0, FINDER_DOCUMENTS, 0, FINDER_DESKTOP, 7}, later[] = {FINDER_DOCUMENTS, 7, FINDER_DOWNLOADS, 7, 7};
    for (int i = 0; i < 5; i++) {
        work w = {.f = &f};
        start_notes(&w.notes, root, (moment){0}, 0);
        for (int step = 0; step < 2; step++) {
            uint32_t may = step ? later[i] : first[i];
            rules r = rules_for(f.root, NULL, 0, may);
            CHECK(r.left_out == (7u & ~may));
            if (!step) load_list(&w, top, &r);
            CHECK(!!w.list == (i || step));
            if (!w.list) CHECK(read_again(&w, &r, top));
            uint32_t before = f.left_out;
            heard = NONE;
            told is = follow(&w, &r);
            CHECK(heard == r.left_out || (before == r.left_out && heard == NONE));
            CHECK(is != CANT_TELL && (!step || !(later[i] & ~first[i] & 3) || is == NEWS));
            CHECK(f.left_out == r.left_out && w.about.left_out == r.left_out);
            CHECK(TOTAL_IS("home/Desktop", may & FINDER_DESKTOP ? 1 : 0, !(may & FINDER_DESKTOP)));
            CHECK(TOTAL_IS("home/Documents", may & FINDER_DOCUMENTS ? 14 : 0, !(may & FINDER_DOCUMENTS)));
            CHECK(TOTAL_IS("home/Other", 16, false));
            finder_results *found = finder_search(&f, "Work", NULL, 9);
            size_t n;
            finder_results_hits(found, &n), finder_results_free(found);
            CHECK(!n == !(may & FINDER_DOCUMENTS));
            drop(&r.in);
        }
        CHECK(w.unsaved || i == 4);
        save_list(&w), end_notes(&w.notes);
        view *old = f.view;
        f.view = NULL;
        let_go_of_view(old), let_go_of_list(w.list), drop(&w.used_in), drop(&w.held_up_in);
    }
#undef TOTAL_IS
    setenv("HOME", was, 1);
    remove_all(store), remove_all(root), free(store), free(was), free(root);
}

/* ---- How much is in each folder ---- */

/* What is plainly on the disk. Each folder is gone through on its own, with the files that were met in it. */
typedef struct {
    uint64_t size, files;
    bool incomplete;
} plain;
static void recount(arena *a, map *met, const char *path, plain *p) {
    DIR *d = opendir(path);
    if (!d) p->incomplete = true;
    for (struct dirent *e; d && (e = readdir(d));) {
        struct stat is;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        const char *inner = joined(a, str_of(path), e->d_name).at;
        if (lstat(inner, &is)) {
            p->incomplete = true;
            continue;
        }
        bool is_new = true;
        if (S_ISDIR(is.st_mode)) recount(a, met, inner, p);
        if (!S_ISREG(is.st_mode)) continue;
        map_at(met, is.st_ino, &is_new);
        if (is_new) p->files++, p->size += (uint64_t)is.st_size;
    }
    if (d) closedir(d);
}

/* Every folder in the list against the disk. */
static bool totals_are_right(finder *f, const char *root, bool say) {
    const view *v = f->view;
    bool right = true;
    for (uint32_t id = 0; id < v->n && right; id++) {
        if (v->list->kinds[id] != FOLDER || is_gone(v->list, id)) continue;
        arena a = {0};
        str path = path_of(&a, v->list, id);
        finder_total t = {0};
        plain p = {0};
        if (is_in(path, str_of(root))) {
            recount(&a, &(map){.in = &a}, path.at, &p);
            CHECK(finder_total_of(f, path.at, &t));
            right = t.size == p.size && t.files == p.files && !t.incomplete == !p.incomplete;
            if (!right && say)
                printf("%s: %llu bytes, %llu files, %d, but there are %llu, %llu, %d\n", path.at, (unsigned long long)t.size,
                       (unsigned long long)t.files, t.incomplete, (unsigned long long)p.size, (unsigned long long)p.files, p.incomplete);
        }
        drop(&a);
    }
    return right;
}

static void touch(finder *f, const char *folder) {
    str is = str_of(folder);
    is.at = copy_of(&f->touched_in, is);
    ADD(&f->touched_in, &f->touched, is);
}

/* One random change. If nothing but the file itself tells of it, the app does. */
static void change_a_size(finder *f, const char *root) {
    const list *l = f->view->list;
    arena a = {0};
    folders all = {0}, files = {0};
    for (uint32_t id = 0; id < how_many(l); id++) {
        if (is_gone(l, id) || path_of(&a, l, id).n < strlen(root)) continue;
        if (l->kinds[id] == FOLDER) ADD(&a, &all, id);
        if (l->kinds[id] == PLAIN_FILE) ADD(&a, &files, id);
    }
    uint32_t folder = all.at[below(all.n)], file = NONE, onto = NONE;
    /* Often the same few. */
    if (files.n) file = files.at[below(below(2) ? files.n : min_of(files.n, 4))], onto = files.at[below(min_of(files.n, 4))];
    const char *in = path_of(&a, l, folder).at, *of = file == NONE ? NULL : path_of(&a, l, file).at;
    char name[80], path[4096];
    name[random_name(name)] = 0;
    struct stat is;
    snprintf(path, sizeof path, "%s/%s", in, name);
    if (strlen(in) < LONGEST_PATH / 4 && !(MAC && strchr(name, '\xff'))) switch (below(14)) {
    case 0: case 1: case 2: if (lstat(path, &is)) write_file(path, below(60)); break;
    case 3: case 4: if (lstat(path, &is)) CHECK(!mkdir(path, 0755)); break;
    case 5: if (of) CHECK(!unlink(of)); break;
    /* A larger one than any that is written out. */
    case 6: if (of) CHECK(!truncate(of, (off_t)below(1000) << below(30))), touch(f, path_of(&a, l, l->spots[file].folder).at); break;
    case 7: case 11: if (of && lstat(path, &is)) CHECK(!link(of, path)); break;
    case 12: if (of) CHECK(!rename(of, path_of(&a, l, onto).at)); break;
    case 8: if (of && lstat(path, &is)) CHECK(!rename(of, path)); break;
    case 9: if (lstat(path, &is)) CHECK(!symlink(below(2) ? "." : "inner", path)); break;
    case 10: if (strlen(in) > strlen(root) && !below(3)) remove_all(in); break;
    /* A folder goes into another one, but not into itself. */
    default: {
        const char *what = path_of(&a, l, all.at[below(all.n)]).at;
        if (strlen(what) > strlen(root) && lstat(path, &is)) (void)!rename(what, path);
    }
    }
    drop(&a);
}

static void test_totals(uint64_t first, uint64_t rounds) {
    for (uint64_t seed = first; seed < first + rounds; seed++) {
        seed_with(seed);
        char *root = strdup(in_here("world"));
        remove_all(root);
        CHECK(!mkdir(root, 0755));
        finder f = {.root = str_of(root), .hold = 60, .until = now() + 1e6};
        pthread_mutex_init(&f.lock, NULL), pthread_cond_init(&f.wake, NULL);
        work w = {.f = &f};
        rules r = rules_for(f.root, NULL, 0, 0);
        for (int i = 0; i < 60; i++) {
            char path[4096];
            snprintf(path, sizeof path, "%s/f%d", root, i / 3);
            CHECK(i % 3 || !mkdir(path, 0755));
            snprintf(path, sizeof path, "%s/f%d/file %d.txt", root, i / 3, i), write_file(path, (size_t)i);
            char other[4096];
            snprintf(other, sizeof other, "%s/f%d/also %d", root, i / 6, i);
            if (i % 3 == 0) CHECK(!link(path, other));
        }
        for (int i = 0; i < 3; i++) change_something(root);
        /* Folders that changed just now are looked at anyway. Most aren't as new as that. */
        nap(SLACK + 1.1);
        start_notes(&w.notes, root, (moment){0}, 0);
        CHECK(read_again(&w, &r, root_now(&f)) && totals_are_right(&f, root, true));
        for (int k = 0; k < 200; k++) {
            if (k == 100) nap(SLACK + 1.1), follow(&w, &r);
            change_a_size(&f, root);
            CHECK(follow(&w, &r) != CANT_TELL);
            /* A Mac may tell of it a moment later. */
            for (int tries = 0; MAC && tries < 100 && !totals_are_right(&f, root, false); tries++) nap(.03), follow(&w, &r);
            if (!totals_are_right(&f, root, true)) printf("seed %llu, change %d\n", (unsigned long long)seed, k), exit(1);
        }
        /* The same from the disk. */
        char *path = strdup(in_here("saved"));
        about is, was = {.options = 4};
        CHECK(save(w.list, path, was));
        let_go_of_view(f.view), let_go_of_list(w.list);
        w.list = load(path, 4, f.root, &is);
        CHECK(w.list);
        f.view = new_view(w.list, how_many(w.list), NOON, &(openings){0});
        if (!totals_are_right(&f, root, true)) printf("seed %llu, saved\n", (unsigned long long)seed), exit(1);
        end_notes(&w.notes);
        let_go_of_view(f.view), let_go_of_list(w.list), drop(&w.used_in), drop(&w.held_up_in), drop(&r.in), drop(&f.touched_in);
        remove_all(root), unlink(path), free(path), free(root);
    }
}

/* ---- Damaged files ---- */

/* Lists that add up, by someone who means harm. */
static void test_forged(void) {
    char *path = strdup(in_here("forged")), long_name[2000];
    memset(long_name, 'a', sizeof long_name);
    str bad[] = {str_of(".."), str_of("."), str_of("../../etc"), str_of("/"), str_of(""), {long_name, sizeof long_name}};
    about is, was = {.read = 1, .seen = 2, .options = 4};
    /* Something that isn't in the folder that is searched, and what is deeper than any path. */
    for (int i = 0; i < 4; i++) {
        list *l = new_list();
        uint32_t at = add(l, add(l, NONE, str_of("home"), (facts){FOLDER, 0, 0, 0}), str_of("sam"), (facts){FOLDER, 0, 0, 0});
        if (i == 1) add(l, 0, str_of("else"), (facts){PLAIN_FILE, 0, 0, 0});
        if (i == 2) add(l, NONE, str_of("etc"), (facts){PLAIN_FILE, 0, 0, 0});
        for (int k = 0; i == 3 && k < 3000; k++) at = add(l, at, str_of("d"), (facts){FOLDER, 0, 0, 0});
        CHECK(save(l, path, was));
        list *got = load(path, 4, str_of("/home/sam"), &is);
        CHECK(!got == (i > 0));
        let_go_of_list(got), let_go_of_list(l);
    }
    for (int i = 0; i < 7; i++) {
        list *l = new_list();
        uint32_t home = add(l, NONE, str_of("home"), (facts){FOLDER, 0, 0, 0});
        if (i < 6) add(l, home, bad[i], (facts){FOLDER, 0, 0, 0});
        CHECK(save(l, path, was));
        list *got = load(path, 4, str_of("/"), &is);
        CHECK(!got == (i < 6));
        let_go_of_list(got), let_go_of_list(l);
    }
    list *none = new_list();
    CHECK(save(none, path, was) && !load(path, 4, str_of("/"), &is));
    let_go_of_list(none), unlink(path), free(path);
}

/* While another finder writes one, neither gets in the way of the other. One that was killed doesn't count. */
static void test_two_savers(void) {
    char *path = strdup(in_here("both")), half[4096];
    about is, was = {.options = 4};
    list *l = new_list(), *got;
    add(l, NONE, str_of("home"), (facts){FOLDER, 0, 0, 0});
    int other = half_of(path, half, sizeof half);
    CHECK(other >= 0 && write_all(other, "half", 4));
    CHECK(!save(l, path, was) && !access(half, F_OK) && access(path, F_OK));
    CHECK(!close(other) && save(l, path, was) && access(half, F_OK));
    CHECK((got = load(path, 4, str_of("/"), &is)));
    let_go_of_list(got), let_go_of_list(l), unlink(path), free(path);
}

static void test_damage(uint64_t first, uint64_t rounds) {
    test_forged(), test_two_savers();
    char *path = strdup(in_here("list"));
    for (uint64_t seed = first; seed < first + rounds; seed++) {
        seed_with(seed);
        list *l = new_list();
        add_random(l, 1 + below(seed % 16 ? 2000 : 80000));
        about was = {seed, 2, 3, 4, 5, 0, {6, 7}}, is;
        CHECK(save(l, path, was) && !load(path, 5, str_of("/"), &is));
        list *same_one = load(path, 4, str_of("/"), &is);
        CHECK(same_one && !memcmp(&was, &is, sizeof is));
        CHECK(are_alike_now(l, same_one, true));
        let_go_of_list(same_one), let_go_of_list(l);
        for (int k = 0; k < 40; k++) {
            int file = open(path, O_RDWR);
            struct stat at;
            CHECK(file >= 0 && !fstat(file, &at));
            uint8_t *all = must(malloc((size_t)at.st_size + 9)), *before = must(malloc((size_t)at.st_size));
            size_t n = (size_t)at.st_size;
            CHECK(pread(file, all, n, 0) == at.st_size);
            memcpy(before, all, n);
            header h;
            memcpy(&h, all, sizeof h);
            size_t blocks_from = sizeof h, count = 0, sum = 0;
            while (sizeof h + (count + 1) * sizeof(block) + sum < n) {
                block b;
                memcpy(&b, all + blocks_from + count * sizeof b, sizeof b);
                sum += b.packed, count++;
            }
            bool with_hashes = k % 2;
            size_t from = with_hashes && k % 4 == 1 ? blocks_from + count * sizeof(block) : 8;
            if (from >= n) from = 8;
            for (size_t i = 1 + below(3); i--;) all[from + below(n - from)] ^= (uint8_t)(1 << below(8));
            if (k % 8 == 6) n = below(n);
            if (k % 8 == 4) n += 3;
            /* Even if all adds up, what is in there needn't make sense. */
            if (with_hashes && n > blocks_from + count * sizeof(block)) {
                memcpy(&h, all, sizeof h);
                size_t block_at = blocks_from + count * sizeof(block);
                for (size_t i = 0; i < count; i++) {
                    block b;
                    memcpy(&b, all + blocks_from + i * sizeof b, sizeof b);
                    if (block_at + b.packed > n) break;
                    b.hash = (uint32_t)hash_of(all + block_at, b.packed), block_at += b.packed;
                    memcpy(all + blocks_from + i * sizeof b, &b, sizeof b);
                }
                h.blocks_hash = hash_of(all + blocks_from, count * sizeof(block));
                h.hash = hash_of(&h, offsetof(header, hash));
                memcpy(all, &h, sizeof h);
            }
            CHECK(!ftruncate(file, 0) && pwrite(file, all, n, 0) == (ssize_t)n);
            list *got = load(path, h.about.options, str_of("/"), &is);
            if (!with_hashes && got) printf("seed %llu, %d: a damaged file was taken\n", (unsigned long long)seed, k), exit(1);
            if (got) {
                world w = world_of(got);
                ask(&w, "src main"), ask(&w, "e"), ask(&w, "!test");
                end_world(&w);
            }
            CHECK(!ftruncate(file, 0) && pwrite(file, before, (size_t)at.st_size, 0) == at.st_size);
            close(file), free(all), free(before);
        }
    }
    unlink(path), free(path);
}

int main(int n, char **a) {
    CHECK(n > 2 && realpath(a[1], here));
    uint64_t rounds = n > 3 ? strtoull(a[3], NULL, 10) : 0, first = n > 4 ? strtoull(a[4], NULL, 10) : 0;
    if (!strcmp(a[2], "fixed")) test_likely(), test_mac(), test_hidden(), test_meant(), test_used(), test_words(), test_zeros(), test_letters(), test_marks(), test_around(), test_held_up(), test_unlisted(), test_started_again(), test_looked_at_again(), test_allowed(), test_moment(), test_limits();
    else if (!strcmp(a[2], "random")) test_random(first, rounds);
    else if (!strcmp(a[2], "follow")) test_follow(first, rounds);
    else if (!strcmp(a[2], "damage")) test_damage(first, rounds);
    else if (!strcmp(a[2], "totals")) test_totals(first, rounds);
    else return puts("not a test"), 1;
    printf("%s: all fine\n", a[2]);
}
