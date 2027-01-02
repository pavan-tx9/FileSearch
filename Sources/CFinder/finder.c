/* What `finder.h` promises. Everything is said there, for those who call it.
 *
 * There is one list of paths, and one thread that looks after it: loads it when someone searches, keeps it up to date,
 * and lets go of it when nobody does any more. Whoever searches only takes what is ready.
 *
 * This is the only file that has to be compiled. The others are parts of it. */
#include "follow.h"
#include "lists.h"
#include "marks.h"
#include "same.h"
#include "save.h"

/* In seconds. */
static const double
    /* How often what has come in so far is made ready. */
    TICK = .1,
    /* Everything is looked at again after this long, for the sizes of files that were written to in place, and so much at a
     * time: nobody waits for it, and what changed is still told of soon. */
    REREAD = 6 * 60 * 60, A_LITTLE = .25,
    /* The same where it can't be told what changed or a Mac missed something, and never more often than that. */
    REREAD_UNTOLD = 5 * 60,
    /* While someone searches, what changed is asked for this often, or less often if it takes long. For as long as
     * nothing is typed, each time after twice as long, up to so long if something did change and if nothing did. */
    AGAIN = 2, LONGEST_WITH_NEWS = 15, LONGEST_AGAIN = 5 * 60,
    /* When the list on the disk is older than this, it is replaced by the one in memory before that goes. */
    OLD_ON_DISK = 15 * 60,
    /* Whether folders that couldn't be read are ready now is tried this often. It may take some seconds each time. */
    HELD_UP = 60;
enum {
    /* A Mac takes about as long to tell of so many changes as to read one thing again. */
    CHANGES_FOR_ONE = 3,
    /* Things that were opened longer ago hardly count. */
    MOST_OPENED = 2000,
    /* So many of what was found last are looked at again, for their sizes. */
    MOST_SHOWN = 50,
    /* The same for so many of those that changed last, while someone wants to know how much is in folders. */
    MOST_WRITTEN = 1000
};

struct finder {
    arena in;
    const char *store;
    str root;
    str *skip;
    size_t skips;
    /* `root` and `skip` are without links, as they were looked up. */
    bool found_folders;
    double hold;
    void (*changed)(void *);
    void *context;
    pthread_t thread;

    /* Whoever takes what was opened and saves it, or forgets it. Never taken by who has the lock. */
    pthread_mutex_t writing;
    pthread_mutex_t lock;
    pthread_cond_t wake;
    /* All of this belongs to who has the lock. */
    view *view;
    int state;
    uint64_t unread;
    uint32_t left_out, allowed;
    /* What is being read for the first time. */
    list *reading;
    /* `behind`: so much changed that it only gets in when everything is read again. */
    bool was_read, behind;
    /* How many search fields are open, and until when it is kept in memory without one. */
    size_t open;
    double until;
    uint64_t typed;
    /* When the app was told of something new. */
    double told;
    /* Until when changes are looked for as often as while someone types. */
    double counted;
    /* What was found last, and in which list. */
    const list *shown_of;
    uint32_t shown[MOST_SHOWN], shown_n;
    /* Asks for what changed soon. */
    bool stirred, quit;
    openings opened;
    MANY(str) touched;
    arena opened_in, touched_in;
};

static bool is_wanted(const finder *f) { return !f->quit && (f->open || now() < f->until); }

/* Waits until something is different, but not longer than so many seconds. */
static void wait_for(finder *f, double s) {
#ifdef __APPLE__
    extern int pthread_cond_timedwait_relative_np(pthread_cond_t *, pthread_mutex_t *, const struct timespec *);
#else
    s += now();
#endif
    struct timespec t = {(time_t)s, (long)((s - (double)(time_t)s) * 1e9)};
#ifdef __APPLE__
    pthread_cond_timedwait_relative_np(&f->wake, &f->lock, &t);
#else
    pthread_cond_timedwait(&f->wake, &f->lock, &t);
#endif
}

static void let_go(finder *f) { pthread_cond_broadcast(&f->wake), pthread_mutex_unlock(&f->lock); }

/* ---- What was opened: a time and a path in each line. ---- */

static void in_store(const finder *f, const char *name, char path[4096]) { snprintf(path, 4096, "%s/%s", f->store, name); }

static void make_store(const finder *f) {
    char path[4096];
    in_store(f, "", path);
    for (char *at = path + 1; *at; at++)
        if (*at == '/') *at = 0, mkdir(path, 0700), *at = '/';
}

static openings load_opened(const finder *f, arena *a) {
    openings all = {0};
    char path[4096];
    struct stat is;
    if (!f->store) return all;
    in_store(f, "opened", path);
    int file = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (file >= 0 && !fstat(file, &is) && S_ISREG(is.st_mode) && is.st_size < 1 << 26) {
        char *text = take(a, (size_t)is.st_size + 1), *at = text;
        ssize_t n = read(file, text, (size_t)is.st_size);
        for (text[n > 0 ? n : 0] = 0; *at;) {
            char *end = at + strcspn(at, "\n"), *path;
            long long time = strtoll(at, &path, 10);
            if (*path == '\t' && path < end) ADD(a, &all, (opening){{path + 1, (size_t)(end - path - 1)}, time});
            at = end + (*end == '\n');
        }
    }
    if (file >= 0) close(file);
    return all;
}

/* Without links on the way, as that is how the list has it, and how a Mac tells of changes. */
static str in_full(arena *a, const char *path) {
    char *real = realpath(path, NULL);
    str is = str_of(real ? real : path);
    while (is.n > 1 && is.at[is.n - 1] == '/') is.n--;
    is.at = copy_of(a, is);
    free(real);
    return is;
}

/* Takes what was opened since, and writes it down if there is a store. Nobody waits for that. */
static openings take_opened(finder *f, arena *in) {
    arena a = {0};
    /* From here on, or what is forgotten meanwhile would be written once more. */
    pthread_mutex_lock(&f->writing);
    pthread_mutex_lock(&f->lock);
    openings new = f->opened;
    *in = f->opened_in, f->opened_in = (arena){0};
    memset(&f->opened, 0, sizeof f->opened);
    pthread_mutex_unlock(&f->lock);
    /* If it is a link itself, that is what was opened. */
    for (uint32_t i = 0; i < new.n; i++) {
        if (!new.at[i].path.n) continue;
        str path = new.at[i].path, name = {last_of(path, '/') + 1, 0};
        name.n = (size_t)(path.at + path.n - name.at);
        if (name.n) new.at[i].path = joined(in, in_full(&a, copy_of(&a, (str){path.at, path.n - name.n})), name.at);
    }
    char path[4096], half[4096];
    if (!f->store || !new.n) return pthread_mutex_unlock(&f->writing), drop(&a), new;
    openings all = load_opened(f, &a);
    for (uint32_t i = 0; i < new.n; i++) ADD(&a, &all, new.at[i]);
    uint32_t from = all.n > MOST_OPENED ? all.n - MOST_OPENED : 0;
    for (uint32_t i = from; i < all.n; i++)
        if (!all.at[i].path.n) from = i + 1;
    make_store(f), in_store(f, "opened", path);
    size_t room = 1, n = 0;
    for (uint32_t i = from; i < all.n; i++) room += all.at[i].path.n + 24;
    char *text = take(&a, room);
    for (uint32_t i = from; i < all.n; i++) {
        n += (size_t)snprintf(text + n, room - n, "%lld\t", (long long)all.at[i].at);
        memcpy(text + n, all.at[i].path.at, all.at[i].path.n), n += all.at[i].path.n;
        text[n++] = '\n';
    }
    /* Nothing is left of what was forgotten, not even an empty file. */
    int file = n ? half_of(path, half, sizeof half) : -1;
    if (file >= 0) finish(file, path, half, write_all(file, text, n));
    if (!n) unlink(path);
    pthread_mutex_unlock(&f->writing);
    drop(&a);
    return new;
}

/* ---- From when someone searches until nobody does any more ---- */

typedef struct {
    finder *f;
    list *list;
    about about;
    /* The same as in there, but more exactly. */
    double seen;
    notes notes;
    /* Not all that a Mac noted is in the list. A file that was written to in place may be larger now. */
    bool missed;
    openings used;
    arena used_in;
    /* Folders that couldn't be read, but may be later, and when to try again. */
    MANY(str) held_up;
    arena held_up_in;
    double try_at;
    /* The list differs from the one on the disk, which has everything until then. */
    bool unsaved;
    int64_t saved;
    /* Everything is being looked at again since then, and so many of the list have been. 0: it isn't. */
    double again;
    uint32_t again_n;
} work;

/* Any change to this makes older lists useless, which costs no more than reading everything once. */
static uint64_t options_of(const finder *f) {
    uint64_t all = hash_of(f->root.at, f->root.n);
    for (size_t i = 0; i < f->skips; i++) all = mixed(all ^ hash_of(f->skip[i].at, f->skip[i].n));
    for (int i = 0; OF_THE_MAC[i]; i++) all = mixed(all ^ hash_of(OF_THE_MAC[i], strlen(OF_THE_MAC[i])));
    return all;
}

/* Nothing is searched any more. */
static void hide(work *w) {
    finder *f = w->f;
    pthread_mutex_lock(&f->lock);
    view *old = f->view;
    f->view = NULL, f->shown_n = 0;
    pthread_mutex_unlock(&f->lock);
    let_go_of_view(old), let_go_of_list(w->list);
    w->list = NULL;
}

/* The number of the folder that is searched, or 0 if it isn't there. */
static uint32_t root_now(const finder *f) { return number_of_root(f->root.at); }

static void tell(finder *f);

/* What was opened since. Whether all before was to be forgotten. */
static bool add_opened(work *w) {
    arena in;
    openings new = take_opened(w->f, &in);
    bool forgets = false;
    for (uint32_t i = 0; i < new.n; i++) {
        opening is = new.at[i];
        if (!is.path.n) {
            w->used.n = 0, forgets = true;
            continue;
        }
        is.path.at = copy_of(&w->used_in, is.path);
        ADD(&w->used_in, &w->used, is);
    }
    drop(&in);
    return forgets;
}

/* Has the list searched from now on, as it is now. What is to be forgotten is in the names of the old one. */
static void show_as(work *w, int state) {
    finder *f = w->f;
    bool forgets = add_opened(w);
    int64_t at = (int64_t)clock_now();
    view *old = f->view, *new = old && old->list == w->list && !forgets ? renewed(old, at, &w->used) : NULL;
    if (!new) new = new_view(w->list, how_many(w->list), at, &w->used);
    new->is_part = f->reading;
    /* Someone asked how much is in a folder, and will again. */
    if (old && atomic_load(&old->totals)) totals_of(new);
    pthread_mutex_lock(&f->lock);
    f->view = new, f->state = state;
    pthread_mutex_unlock(&f->lock);
    let_go_of_view(old);
    tell(f);
}

/* Only this thread changes the state. */
static void show(work *w) { show_as(w, w->f->state); }

static void use_list(work *w, list *l) {
    if (w->list) let_go_of_list(w->list);
    w->list = l;
}

/* Tells the app. What it searches for right after that is what it searched for before, and says nothing new. */
static void tell(finder *f) {
    if (!f->changed) return;
    pthread_mutex_lock(&f->lock);
    f->told = now();
    pthread_mutex_unlock(&f->lock);
    f->changed(f->context);
}

static void set_state(finder *f, int state) {
    pthread_mutex_lock(&f->lock);
    bool other = f->state != state;
    f->state = state;
    pthread_mutex_unlock(&f->lock);
    if (other) tell(f);
}

/* Without what is in those of ASKED that this app may not see now. It is read again once someone allows them. */
static void forget_left_out(work *w, const rules *rules) {
    uint32_t gone = rules->left_out & ~w->about.left_out;
    list *l = w->list;
    arena a = {0};
    folders closed = {0};
    /* A folder comes before what is in it. */
    for (uint32_t id = 0, n = gone ? how_many(l) : 0; id < n; id++) {
        uint32_t folder = l->spots[id].folder;
        bool is_inside = folder != NONE && is_gone(l, folder);
        for (uint32_t i = 0; i < closed.n && !is_inside; i++) is_inside = folder == closed.at[i];
        if (is_inside) {
            cross_out(l, id);
        } else if (l->kinds[id] == FOLDER && which_asked(name_of(l, id)) & gone && same(path_of(&a, l, folder), rules->home)) {
            set_unread(l, id, true);
            ADD(&a, &closed, id);
        }
    }
    drop(&a);
    w->about.left_out |= gone, w->unsaved |= !!gone;
}

static void load_list(work *w, uint32_t root, const rules *rules) {
    finder *f = w->f;
    char path[4096];
    if (!f->store) return;
    in_store(f, "list", path);
    if (!(w->list = load(path, options_of(f), f->root, &w->about))) return;
    if (w->about.root != root) {
        let_go_of_list(w->list);
        w->list = NULL;
        return;
    }
    forget_left_out(w, rules);
    w->saved = w->about.seen, w->seen = (double)w->about.seen;
    pthread_mutex_lock(&f->lock);
    f->unread = w->about.unread, f->left_out = w->about.left_out;
    pthread_mutex_unlock(&f->lock);
    show_as(w, FINDER_READY);
}

/* The next one can do without it: everything is read again. */
static void save_list(work *w) {
    char path[4096];
    if (!w->f->store || !w->list) return;
    make_store(w->f), in_store(w->f, "list", path);
    about about = w->about;
    /* Nobody would know any more which folders are missing in it. */
    if (w->held_up.n) about.read = 0;
    if (save(w->list, path, about)) w->unsaved = false, w->saved = w->about.seen;
}

/* From now on these are tried again. */
static void hold_up(work *w, const list *l, const uint32_t *ids, uint32_t n, double try_at) {
    for (uint32_t i = 0; i < n; i++) ADD(&w->held_up_in, &w->held_up, path_of(&w->held_up_in, l, ids[i]));
    if (n) w->try_at = try_at;
}

static void hold_none(work *w) {
    drop(&w->held_up_in);
    memset(&w->held_up, 0, sizeof w->held_up);
}

typedef struct {
    finder *f;
    walk walk;
} reading;

static void *read_all(void *of) {
    reading *r = of;
    read_everything(&r->walk);
    pthread_mutex_lock(&r->f->lock);
    r->f->was_read = true;
    let_go(r->f);
    return NULL;
}

/* Reads everything. Whether there was something, and nobody stopped it. */
static bool read_again(work *w, const rules *rules, uint32_t root) {
    finder *f = w->f;
    list *l = new_list(), *before = w->list;
    double started = clock_now();
    moment noted = last_change(&w->notes);
    begin_anew(&w->notes, false);
    reading r = {f, new_walk(rules, l)};
    pthread_t thread;
    bool first = !before, stop = false;
    uint32_t shown = 0;
    pthread_mutex_lock(&f->lock);
    f->state = FINDER_READING, f->was_read = false, f->reading = first ? l : NULL;
    bool is_reading = start(&thread, read_all, &r);
    if (!is_reading) f->was_read = stop = true;
    while (!f->was_read) {
        wait_for(f, min_of(TICK * 1000, 5 + shown) / 1000.);
        if (!is_wanted(f)) atomic_store(&r.walk.stop, stop = true);
        uint32_t n = how_many(l);
        /* Each time there are four times as many: all of them together take less than the last one, and the one before it,
         * which is there until the last one is ready, is small. What was opened or forgotten counts at once, also in the
         * list from before. */
        bool grown = first && n >= max_of(shown * 4ull, 1);
        if (f->was_read || stop || !(grown || (n && f->opened.n))) continue;
        pthread_mutex_unlock(&f->lock);
        if (first) shown = n, w->list = l;
        show(w);
        pthread_mutex_lock(&f->lock);
    }
    f->reading = NULL;
    /* Nothing but the way there, as the root can't be read. */
    uint32_t n = how_many(l);
    uint64_t unread = atomic_load(&r.walk.unread);
    bool fine = !stop && n && !(unread && l->spots[n - 1].folder == n - 2 && same(path_of(&w->used_in, l, n - 1), f->root));
    view *old = NULL;
    if (fine) f->unread = unread, f->left_out = rules->left_out;
    else if (first) old = f->view, f->view = NULL;
    pthread_mutex_unlock(&f->lock);
    if (is_reading) pthread_join(thread, NULL);
    if (fine) hold_none(w), hold_up(w, l, r.walk.held_up.at, r.walk.held_up.n, now());
    drop(&r.walk.in);
    if (!fine) {
        let_go_of_view(old), let_go_of_list(l);
        w->list = before;
        begin_anew(&w->notes, true);
        return false;
    }
    w->list = before;
    use_list(w, l);
    w->seen = started, w->missed = false, w->again = 0;
    w->about = (about){.read = (int64_t)started, .seen = (int64_t)started, .unread = unread, .left_out = rules->left_out,
                       .options = options_of(f), .root = root, .noted = noted};
    w->unsaved = true;
    show(w);
    return true;
}

/* The folder this is about. False if there is none. */
static bool find_below(arena *a, const view *v, str path, uint32_t *id) {
    if (*path.at != '/') return false;
#define IS_FOLDER (*id == NONE || v->list->kinds[*id] == FOLDER)
    if ((find_path(v, &(trail){0}, path, id) || find_loosely(v, path, id)) && IS_FOLDER) return true;
    /* There may be a link on the way. */
    path = in_full(a, copy_of(a, path));
    return (find_path(v, &(trail){0}, path, id) || find_loosely(v, path, id)) && IS_FOLDER;
#undef IS_FOLDER
}

typedef enum { NOTHING_NEW, NEWS, CANT_TELL } told;

/* Looks into the next few folders, whatever anybody tells of them. False if there is no more room. */
static bool look_again(work *w, catching_up *c) {
    enum { FEW = 1000 };
    list *l = w->list;
    uint32_t n = how_many(l);
    bool fine = true;
    c->any_number = c->gently = true;
    if (!w->again_n) look_into(c, NONE);
    for (double until = now() + A_LITTLE; fine && w->again_n < n && now() < until; fine = catch_up(c))
        for (uint32_t few = 0; few < FEW && w->again_n < n; w->again_n++)
            if (l->kinds[w->again_n] == FOLDER && !is_gone(l, w->again_n)) look_into(c, w->again_n), few++;
    if (!fine || w->again_n < n) return fine;
    w->about.read = (int64_t)w->again, w->again = 0, w->unsaved = true;
    return true;
}

/* Those that were held up, if they aren't any more. As long as one of them is, the others mostly are, too, and nobody waits
 * for any of them again. */
static void look_at_held_up(work *w, catching_up *c, folders *look) {
    uint32_t id;
    bool ready = w->held_up.n && now() >= w->try_at;
    if (ready) {
        int folder = open(w->held_up.at[0].at, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        ready = folder >= 0 || !is_held_up(errno);
        if (folder >= 0) close(folder);
        if (!ready) w->try_at = now() + HELD_UP;
    }
    for (uint32_t i = 0; i < w->held_up.n; i++) {
        if (!find_below(&c->in, c->v, w->held_up.at[i], &id)) continue;
        if (ready) ADD(&c->in, look, id);
        else map_at(&c->met, id, NULL);
    }
    if (ready) hold_none(w);
}

/* Puts in what changed. */
static told follow(work *w, const rules *rules) {
    finder *f = w->f;
    double started = clock_now();
    moment noted = last_change(&w->notes);
    catching_up c = {.rules = rules, .v = f->view, .disks = disks_of(f->root.at), .since = (int64_t)w->seen - SLACK};
    c.met.in = &c.in;
    folders look = {0};
    uint32_t id, shown[MOST_SHOWN], shown_n = 0;
    pthread_mutex_lock(&f->lock);
    __typeof__(f->touched) touched = f->touched;
    arena touched_in = f->touched_in;
    f->touched_in = (arena){0};
    memset(&f->touched, 0, sizeof f->touched);
    if (f->shown_of == w->list) memcpy(shown, f->shown, (shown_n = f->shown_n) * sizeof *shown);
    pthread_mutex_unlock(&f->lock);
    for (uint32_t i = 0; i < touched.n; i++)
        if (find_below(&c.in, c.v, touched.at[i], &id)) ADD(&c.in, &look, id);
    drop(&touched_in);
    /* Those that nobody was asked about before. */
    uint32_t newly = w->about.left_out & ~rules->left_out;
    c.any_number = newly;
    for (int i = 0; ASKED[i]; i++)
        if (newly & 1u << i && find_below(&c.in, c.v, joined(&c.in, rules->home, ASKED[i]), &id)) ADD(&c.in, &look, id);
    look_at_these(&c, shown, shown_n);
    if (c.v->totals) {
        /* Nothing tells when these are written to, or only once that is over. */
        finds last = list_of_first(&c.in, c.v, NULL, FINDER_NEWEST, (only){.below = NONE, .kind = PLAIN_FILE}, MOST_WRITTEN, &(effort){0});
        for (uint32_t i = 0; i < last.n; i++) look_at_these(&c, &last.at[i].id, 1);
    }
    bool known = w->seen <= started;
    telling is = known ? take_notes(&w->notes, c.v, &c.in, &look) : NOT_TOLD;
    if (known && is != ALL_TOLD) look_at_all(c.v, c.disks, w->seen, &c.in, &look);
    if (known) look_at_held_up(w, &c, &look);
    for (uint32_t i = 0; i < look.n; i++) look_into(&c, look.at[i]);
    known = known && catch_up(&c) && (!w->again || look_again(w, &c));
    hold_up(w, w->list, c.held_up.at, c.held_up.n, now() + HELD_UP);
    bool news = c.news;
    drop(&c.in);
    if (known) {
        w->seen = started, w->about.seen = (int64_t)started, w->about.left_out &= rules->left_out;
        w->unsaved |= !!newly, w->missed |= is == MISSED;
        if (is == ALL_TOLD && !w->missed && !w->again) w->about.noted = noted;
        /* Before the app is told, as it may ask right then. */
        pthread_mutex_lock(&f->lock);
        f->left_out = w->about.left_out;
        pthread_mutex_unlock(&f->lock);
    }
    if (!known) begin_anew(&w->notes, true);
    if (news) {
        list *l = w->list;
        w->unsaved = true;
        /* What is crossed out still has to be gone through. */
        if (how_many(l) > 4096 && living(l) < how_many(l) / 4 * 3) use_list(w, without_gone(l)), w->again_n = 0;
        show(w);
    } else if (known && newly) {
        tell(f);
    }
    if (!known) return CANT_TELL;
    return news ? NEWS : NOTHING_NEW;
}

typedef enum { STIRRED, ONCE_MORE, NOBODY } next;

/* Until it is time to look again, and never before `soonest`, however fast someone types. */
static next wait_until(work *w, double soonest, double until, uint32_t allowed) {
    finder *f = w->f;
    next is = NOBODY;
    pthread_mutex_lock(&f->lock);
    while (is_wanted(f)) {
        double at = now();
        /* What was opened counts from the next search on. */
        if (f->opened.n) {
            pthread_mutex_unlock(&f->lock);
            show(w);
            pthread_mutex_lock(&f->lock);
            continue;
        }
        if (f->stirred && at >= soonest) {
            f->stirred = false, is = STIRRED;
            break;
        }
        double end = f->stirred ? fmin(until, soonest) : until;
        if (f->touched.n || f->allowed != allowed || (f->open && at >= end)) {
            is = ONCE_MORE;
            break;
        }
        /* While nobody has a search field open, it only stays for a while. */
        if (!f->open) end = f->stirred ? fmin(end, f->until) : f->until;
        wait_for(f, fmax(end - at, .001));
    }
    pthread_mutex_unlock(&f->lock);
    return is;
}

/* There was nothing to read. Waits until something else is there, or someone tries again with what is. */
static void wait_for_root(finder *f, uint32_t root) {
    pthread_mutex_lock(&f->lock);
    if (is_wanted(f)) {
        f->state = FINDER_FAILED, f->stirred = false;
        pthread_mutex_unlock(&f->lock);
        tell(f);
        bool could = !access(f->root.at, R_OK | X_OK);
        pthread_mutex_lock(&f->lock);
        while (is_wanted(f) && !(f->stirred && root)) {
            wait_for(f, AGAIN);
            pthread_mutex_unlock(&f->lock);
            bool other = root_now(f) != root || !access(f->root.at, R_OK | X_OK) != could;
            pthread_mutex_lock(&f->lock);
            if (other) break;
        }
    }
    pthread_mutex_unlock(&f->lock);
}

/* The app doesn't wait for this. */
static void find_folders(finder *f) {
    str root = in_full(&f->in, f->root.at);
    for (size_t i = 0; i < f->skips; i++) f->skip[i] = in_full(&f->in, f->skip[i].at);
    pthread_mutex_lock(&f->lock);
    f->root = root;
    pthread_mutex_unlock(&f->lock);
}

static bool is_counted(finder *f) {
    pthread_mutex_lock(&f->lock);
    bool is = now() < f->counted;
    pthread_mutex_unlock(&f->lock);
    return is;
}

/* Whether everything has to be looked at again, however little changed. */
static bool is_old(const work *w) {
    double age = clock_now() - (double)w->about.read;
    return age < 0 || age >= (w->missed ? REREAD_UNTOLD : REREAD);
}

/* Little by little from now on. Whatever a Mac misses from here on is missed again. */
static void begin_again(work *w) { w->again = clock_now(), w->again_n = 0, w->missed = false; }

static void look_after(work *w) {
    finder *f = w->f;
    double full_at = -REREAD_UNTOLD;
    uint32_t root = root_now(f);
    pthread_mutex_lock(&f->lock);
    uint32_t allowed = f->allowed;
    pthread_mutex_unlock(&f->lock);
    if (root) {
        rules rules = rules_for(f->root, f->skip, f->skips, allowed);
        load_list(w, root, &rules);
        drop(&rules.in);
    }
    /* If everything is read anyway, or that is less work, nobody asks for what was noted before. */
    if (!w->list) start_notes(&w->notes, f->root.at, (moment){0}, 0);
    else start_notes(&w->notes, f->root.at, w->about.noted, CHANGES_FOR_ONE * (uint64_t)how_many(w->list));
    for (int quiet = 1;; quiet++) {
        if ((root = root_now(f)) != w->about.root) {
            /* It was taken away, or something else is there now. */
            if (w->list) hide(w);
            if (!root) {
                wait_for_root(f, root);
                return;
            }
        }
        pthread_mutex_lock(&f->lock);
        allowed = f->allowed;
        pthread_mutex_unlock(&f->lock);
        rules rules = rules_for(f->root, f->skip, f->skips, allowed);
        double started = now();
        bool full = !w->list, fine = true;
        if (!full && !w->again && is_old(w)) begin_again(w);
        bool again = w->again;
        told is = full ? NOTHING_NEW : follow(w, &rules);
        if (again && !w->again) save_list(w);
        bool behind = is == CANT_TELL;
        if (full || (is == CANT_TELL && started - full_at >= REREAD_UNTOLD)) {
            if (read_again(w, &rules, root)) {
                full_at = now();
                save_list(w);
                /* What changed in the meantime. */
                behind = follow(w, &rules) == CANT_TELL;
            } else fine = w->list;
        }
        pthread_mutex_lock(&f->lock);
        f->behind = behind;
        pthread_mutex_unlock(&f->lock);
        drop(&rules.in);
        give_back();
        if (!fine) {
            /* Nothing to search, or nobody waits for it any more. */
            wait_for_root(f, root);
            return;
        }
        set_state(f, FINDER_READY);
        double wait = fmax(AGAIN, (now() - started) * 20) * (double)(1 << min_of((uint64_t)quiet - 1, 10));
        next then = wait_until(w, started + AGAIN, now() + fmin(wait, is == NEWS ? LONGEST_WITH_NEWS : LONGEST_AGAIN), allowed);
        if (then == NOBODY) break;
        if (then == STIRRED || is_counted(f) || w->again) quiet = 0;
    }
    if (w->unsaved && w->about.seen - w->saved >= OLD_ON_DISK) save_list(w);
}

static void *run_finder(void *of) {
    finder *f = of;
    pthread_mutex_lock(&f->lock);
    for (;;) {
        while (!is_wanted(f) && !f->quit) {
            if (!f->opened.n || !f->store) {
                pthread_cond_wait(&f->wake, &f->lock);
                continue;
            }
            pthread_mutex_unlock(&f->lock);
            arena in;
            take_opened(f, &in), drop(&in);
            pthread_mutex_lock(&f->lock);
        }
        if (f->quit) break;
        f->state = FINDER_LOADING;
        pthread_mutex_unlock(&f->lock);

        if (!f->found_folders) find_folders(f), f->found_folders = true;
        work w = {.f = f};
        w.used = load_opened(f, &w.used_in);
        look_after(&w);
        end_notes(&w.notes);
        pthread_mutex_lock(&f->lock);
        view *old = f->view;
        f->view = NULL, f->state = FINDER_RESTING, f->shown_n = 0;
        drop(&f->touched_in);
        memset(&f->touched, 0, sizeof f->touched);
        pthread_mutex_unlock(&f->lock);
        let_go_of_view(old), let_go_of_list(w.list);
        drop(&w.used_in), drop(&w.held_up_in);
        give_back();
        pthread_mutex_lock(&f->lock);
    }
    pthread_mutex_unlock(&f->lock);
    arena in;
    take_opened(f, &in), drop(&in);
    return NULL;
}

/* ---- For the app ---- */

static str without_slash(str path) {
    while (path.n > 1 && path.at[path.n - 1] == '/') path.n--;
    return path;
}

finder *finder_new(const finder_options *options) {
    static const finder_options none;
    const finder_options *o = options ? options : &none;
    /* With only a part of a path, something else would be searched than was meant. */
    if (o->root && (*o->root != '/' || strlen(o->root) >= LONGEST_PATH)) return NULL;
    for (size_t i = 0; o->skip && i < o->skip_count; i++)
        if (o->skip[i] && *o->skip[i] != '/') return NULL;
    finder *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    if (o->store && *o->store) f->store = copy_of(&f->in, str_of(o->store));
    f->root = o->root ? without_slash(str_of(o->root)) : str_of("/");
    f->root.at = copy_of(&f->in, f->root);
    str *skip = TAKE(&f->in, str, o->skip ? o->skip_count : 0);
    for (size_t i = 0; o->skip && i < o->skip_count; i++)
        if (o->skip[i]) skip[f->skips++] = (str){copy_of(&f->in, str_of(o->skip[i])), strlen(o->skip[i])};
    f->skip = skip, f->allowed = o->allowed, f->hold = o->hold_seconds ? o->hold_seconds : 60;
    f->changed = o->changed, f->context = o->context;
    pthread_condattr_t how;
    pthread_condattr_init(&how);
#ifndef __APPLE__
    pthread_condattr_setclock(&how, CLOCK_MONOTONIC);
#endif
    pthread_mutex_init(&f->lock, NULL), pthread_mutex_init(&f->writing, NULL), pthread_cond_init(&f->wake, &how);
    pthread_condattr_destroy(&how);
    if (start(&f->thread, run_finder, f)) return f;
    drop(&f->in);
    free(f);
    return NULL;
}

void finder_free(finder *f) {
    if (!f) return;
    pthread_mutex_lock(&f->lock);
    f->quit = true;
    let_go(f);
    pthread_join(f->thread, NULL);
    pthread_mutex_destroy(&f->lock), pthread_mutex_destroy(&f->writing), pthread_cond_destroy(&f->wake);
    drop(&f->opened_in), drop(&f->touched_in), drop(&f->in);
    free(f);
}

void finder_begin(finder *f) {
    if (!f) return;
    pthread_mutex_lock(&f->lock);
    f->open++, f->stirred = true;
    let_go(f);
}

void finder_end(finder *f) {
    if (!f) return;
    pthread_mutex_lock(&f->lock);
    /* Without a `finder_begin` before it, it means nothing. */
    if (f->open) f->open--, f->until = now() + f->hold;
    let_go(f);
}

void finder_allow(finder *f, uint32_t folders) {
    if (!f) return;
    pthread_mutex_lock(&f->lock);
    f->allowed |= folders;
    let_go(f);
}

void finder_opened(finder *f, const char *path) {
    if (!f || !path || *path != '/' || strchr(path, '\n')) return;
    str is = without_slash(str_of(path));
    pthread_mutex_lock(&f->lock);
    is.at = copy_of(&f->opened_in, is);
    ADD(&f->opened_in, &f->opened, (opening){is, (int64_t)clock_now()});
    let_go(f);
}

/* One without a path: all before it doesn't count any more. The disk has it when this returns, whatever the list is doing. */
bool finder_forget_opened(finder *f) {
    if (!f) return true;
    pthread_mutex_lock(&f->lock);
    ADD(&f->opened_in, &f->opened, (opening){{"", 0}, (int64_t)clock_now()});
    let_go(f);
    if (!f->store) return true;
    char path[4096];
    pthread_mutex_lock(&f->writing);
    in_store(f, "opened", path);
    bool is_gone = !unlink(path) || errno == ENOENT || errno == ENOTDIR;
    pthread_mutex_unlock(&f->writing);
    return is_gone;
}

void finder_touched(finder *f, const char *folder) {
    if (!f || !folder || *folder != '/') return;
    str is = without_slash(str_of(folder));
    pthread_mutex_lock(&f->lock);
    /* Whatever isn't in memory is looked up when it is loaded. */
    if (f->state != FINDER_RESTING) {
        is.at = copy_of(&f->touched_in, is);
        ADD(&f->touched_in, &f->touched, is);
    }
    let_go(f);
}

struct finder_results {
    size_t n;
    bool more, partial;
    finder_total *totals;
    finder_hit hits[];
};

/* All in one piece: the hits, how much they are, what to highlight, and the paths. Without a question there is nothing to
 * highlight, but how much is in folders. */
static finder_results *results_of(arena *a, const view *v, const question *q, const finds *all, size_t n, bool cut_short,
                                  effort *e) {
    const totals *t = q ? NULL : totals_of((view *)(uintptr_t)v);
    ranges marks = {0};
    uint32_t *marks_from = TAKE(a, uint32_t, n + 1);
    str *paths = TAKE(a, str, n);
    size_t text = 0;
    for (size_t i = 0; i < n; i++) {
        /* Nobody looks at these any more. */
        if (is_stopped(e)) n = i;
        if (i == n) break;
        marks_from[i] = marks.n, paths[i] = path_of(a, v->list, all->at[i].id), text += paths[i].n + 1;
        if (q) add_marks(a, &marks, v, all->at[i].id, q, e);
    }
    marks_from[n] = marks.n;
    finder_results *r = must(malloc(sizeof *r + n * sizeof(finder_hit) + (t ? n * sizeof(finder_total) : 0) +
                                    marks.n * sizeof(finder_range) + text));
    r->totals = t ? (finder_total *)(r->hits + n) : NULL;
    finder_range *all_marks = t ? (finder_range *)(r->totals + n) : (finder_range *)(r->hits + n);
    char *at = (char *)(all_marks + marks.n);
    r->n = n, r->more = all->n > n || cut_short, r->partial = false;
    if (marks.n) memcpy(all_marks, marks.at, marks.n * sizeof(finder_range));
    for (size_t i = 0; i < n; at += paths[i++].n + 1) {
        uint32_t id = all->at[i].id;
        memcpy(at, paths[i].at, paths[i].n + 1);
        r->hits[i] = (finder_hit){.path = at,
                                  .path_len = paths[i].n,
                                  .name_start = paths[i].n - name_of(v->list, id).n,
                                  .marks = all_marks + marks_from[i],
                                  .mark_count = marks_from[i + 1] - marks_from[i],
                                  .size = size_of(v->list, id),
                                  .modified = modified(v->list, id),
                                  .kind = v->list->kinds[id] + 1};
        if (!t) continue;
        bool folder = v->list->kinds[id] == FOLDER;
        r->totals[i] = folder ? total_in(v, t, id) : total_of_file(v, t, id);
        r->hits[i].size = r->totals[i].size;
    }
    return r;
}

void finder_stop(int32_t *stop) {
    if (stop) __atomic_store_n(stop, 1, __ATOMIC_RELAXED);
}

/* What is searched now, and the root. Someone waits for it, so it is loaded if it isn't there, and looked after. */
static view *in_use(finder *f, str *root) {
    f->until = now() + f->hold;
    view *v = f->view;
    if (v) atomic_fetch_add(&v->users, 1);
    if (root) *root = f->root;
    return v;
}

static void stir(finder *f) { f->stirred = true, pthread_cond_broadcast(&f->wake); }

/* The same for whoever wants to know how much there is. Asking again because of something new must not go on forever. */
static view *in_use_to_count(finder *f, str *root, bool *behind) {
    pthread_mutex_lock(&f->lock);
    view *v = in_use(f, root);
    if (f->state == FINDER_RESTING || now() - f->told > 1) f->counted = f->until, stir(f);
    *behind = f->behind;
    pthread_mutex_unlock(&f->lock);
    return v;
}

/* What `filter` leaves out. False if nothing can be left. */
static bool read_filter(arena *a, const view *v, str root, const finder_filter *filter, only *o) {
    str below = filter && filter->below && *filter->below ? without_slash(str_of(filter->below)) : root;
    *o = (only){.kind = -1};
    if (filter) {
        o->min_size = filter->min_size, o->smaller_than = filter->smaller_than, o->directly = filter->directly;
        o->since = filter->changed_since, o->before = filter->unchanged_since;
        if (filter->kind > 0 && filter->kind <= OTHER + 1) o->kind = filter->kind - 1;
    }
    /* There is nothing outside of it but the way there. */
    if (is_in(root, below) && !same(root, below)) {
        if (o->directly) return false;
        below = root;
    }
    if (!find_below(a, v, below, &o->below)) return false;
    o->likely = filter && filter->likely, o->no_hidden = filter && filter->no_hidden;
    o->no_programs = filter && filter->no_programs && !is_programs(v->list, o->below);
    return true;
}

bool finder_is_programs(const char *folder) {
    inside in = AT_THE_TOP;
    for (const char *at = folder; at && *at;) {
        size_t n = strcspn(at, "/");
        if (n) in = step_inside(in, (str){at, n}, what_it_says((str){at, n}));
        at += n + (at[n] == '/');
    }
    return in.cost >= PROGRAMS;
}

/* The first ones of these are looked at again, for their sizes. */
static void note_shown(finder *f, const view *v, const finds *all, size_t n) {
    pthread_mutex_lock(&f->lock);
    f->shown_of = v->list, f->shown_n = (uint32_t)min_of(n, MOST_SHOWN);
    for (uint32_t i = 0; i < f->shown_n; i++) f->shown[i] = all->at[i].id;
    pthread_mutex_unlock(&f->lock);
}

finder_results *finder_search(finder *f, const char *typed, const finder_filter *filter, size_t most) {
    if (!f) return NULL;
    if (!typed) typed = "";
    uint64_t hash = hash_of(typed, strlen(typed));
    str root;
    pthread_mutex_lock(&f->lock);
    view *v = in_use(f, &root);
    /* Searching for the same again because of something new must not lead to the next search. */
    if (f->state == FINDER_RESTING || f->typed != hash || now() - f->told > 1) f->typed = hash, stir(f);
    pthread_mutex_unlock(&f->lock);

    arena a = {0};
    finder_results *r = NULL;
    question q;
    only o;
    effort e = {.left = MOST_EFFORT, .stop = filter ? filter->stop : NULL};
    if (v && most && !is_stopped(&e) && read_question(&a, typed, &q) && read_filter(&a, v, root, filter, &o)) {
        most = min_of(most, UINT32_MAX - 1);
        /* Whoever wants more waits longer. */
        e.left += (int64_t)min_of(most, v->n) * 16;
        finds all = search(&a, v, &q, o, most + 1, &e);
        effort more = {.left = MOST_EFFORT, .stop = e.stop};
        r = results_of(&a, v, &q, &all, min_of(all.n, most), e.cut_short, &more);
        r->partial = e.lacks_one;
        note_shown(f, v, &all, r->n);
    }
    drop(&a);
    let_go_of_view(v);
    return r ? r : must(calloc(1, sizeof *r));
}

bool finder_total_of(finder *f, const char *folder, finder_total *total) {
    if (!f || !folder || *folder != '/') return false;
    bool behind;
    view *v = in_use_to_count(f, NULL, &behind);
    arena a = {0};
    uint32_t id;
    bool known = v && find_below(&a, v, without_slash(str_of(folder)), &id);
    if (known && total) *total = total_in(v, totals_of(v), id), total->incomplete |= behind;
    drop(&a);
    let_go_of_view(v);
    return known;
}

finder_results *finder_list(finder *f, int32_t order, const finder_filter *filter, size_t most) {
    if (!f) return NULL;
    bool behind;
    str root;
    view *v = in_use_to_count(f, &root, &behind);
    arena a = {0};
    finder_results *r = NULL;
    only o;
    effort e = {.left = MOST_EFFORT, .stop = filter ? filter->stop : NULL};
    if (v && most && (order == FINDER_BIGGEST || order == FINDER_NEWEST) && read_filter(&a, v, root, filter, &o)) {
        most = min_of(most, UINT32_MAX - 1);
        finds all = list_of_first(&a, v, totals_of(v), order, o, most + 1, &e);
        r = results_of(&a, v, NULL, &all, min_of(all.n, most), false, &e);
        for (size_t i = 0; i < r->n; i++) r->totals[i].incomplete |= behind && r->hits[i].kind == FINDER_FOLDER;
        note_shown(f, v, &all, r->n);
    }
    drop(&a);
    let_go_of_view(v);
    return r ? r : must(calloc(1, sizeof *r));
}

finder_duplicates *finder_find_duplicates(finder *f, const finder_filter *filter,
                                          void (*progress)(void *context, uint64_t done, uint64_t all), void *context) {
    if (!f) return NULL;
    str root;
    pthread_mutex_lock(&f->lock);
    view *v = in_use(f, &root);
    if (f->state == FINDER_RESTING) stir(f);
    pthread_mutex_unlock(&f->lock);
    arena a = {0};
    only o;
    finder_duplicates *d = NULL;
    if (v && !read_filter(&a, v, root, filter, &o)) d = must(calloc(1, sizeof *d));
    else if (v) d = find_same(v, o, filter ? filter->stop : NULL, progress, context);
    drop(&a);
    let_go_of_view(v);
    return d;
}

const finder_group *finder_duplicates_groups(const finder_duplicates *d, size_t *count) {
    if (count) *count = d ? d->groups.n : 0;
    return d ? d->groups.at : NULL;
}

uint64_t finder_duplicates_skipped(const finder_duplicates *d) { return d ? d->skipped : 0; }

void finder_duplicates_free(finder_duplicates *d) {
    if (d) drop(&d->in), free(d);
}

const finder_total *finder_results_totals(const finder_results *r) { return r && r->n ? r->totals : NULL; }

const finder_hit *finder_results_hits(const finder_results *r, size_t *count) {
    if (count) *count = r ? r->n : 0;
    return r && r->n ? r->hits : NULL;
}

bool finder_results_more(const finder_results *r) { return r && r->more; }

bool finder_results_partial(const finder_results *r) { return r && r->partial; }

void finder_results_free(finder_results *r) { free(r); }

void finder_get_status(const finder *f, finder_status *status) {
    if (!status) return;
    *status = (finder_status){0};
    if (!f) return;
    pthread_mutex_t *lock = (pthread_mutex_t *)(uintptr_t)&f->lock;
    pthread_mutex_lock(lock);
    const list *l = f->reading ? f->reading : f->view ? f->view->list : NULL;
    *status = (finder_status){.count = l ? living(l) : 0, .unread = f->unread, .left_out = f->left_out, .state = f->state};
    pthread_mutex_unlock(lock);
}
