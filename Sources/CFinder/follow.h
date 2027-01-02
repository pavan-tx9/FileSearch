/* What changed on this computer since its paths were read, so that a search has what was made a moment ago.
 *
 * Whatever is added to a folder, taken out of it or renamed in it changes the folder itself. So it is enough to look at
 * the folders that are known, which takes a fraction of the time it takes to read what is in them. A Mac notes the
 * changes itself, also while nobody asks, and then even those are few. */
#ifndef FINDER_FOLLOW_H
#define FINDER_FOLLOW_H

#include "read.h"
#include "search.h"

enum {
    /* If more folders than this changed, reading everything again is no more work. */
    MOST_CHANGED = 20000,
    /* How many threads go through the folders. */
    LOOKERS = 6,
    /* And where nobody waits for it. */
    GENTLE = 2,
    /* Clocks and disks aren't more exact than so many seconds. */
    SLACK = 2
};

typedef MANY(uint32_t) folders;

/* ---- What a Mac noted ---- */

/* `NOT_TOLD`: nothing is noted, or not all of it has come yet. `MISSED`: some of it never will. */
typedef enum { ALL_TOLD, NOT_TOLD, MISSED } telling;

#ifdef __APPLE__
/* A few of Apple's functions, so that nothing else of theirs is needed. */
extern const char kCFTypeArrayCallBacks[];
extern const void *CFStringCreateWithCString(const void *, const char *, uint32_t);
extern const void *CFArrayCreate(const void *, const void **, long, const void *);
extern void CFRelease(const void *);
typedef struct {
    uint8_t is[16];
} uuid_bytes;
extern uuid_bytes CFUUIDGetUUIDBytes(const void *);
typedef void on_change(const void *, void *, size_t, void *, const uint32_t *, const uint64_t *);
extern const void *FSEventsCopyUUIDForDevice(dev_t);
extern uint64_t FSEventsGetCurrentEventId(void);
extern void *FSEventStreamCreate(const void *, on_change *, const void *, const void *, uint64_t, double, uint32_t);
extern void FSEventStreamSetDispatchQueue(void *, void *);
extern unsigned char FSEventStreamStart(void *);
extern void FSEventStreamFlushSync(void *);
extern void FSEventStreamStop(void *);
extern void FSEventStreamInvalidate(void *);
extern void FSEventStreamRelease(void *);
extern void *dispatch_queue_create(const char *, const void *);
extern void dispatch_sync_f(void *, void *, void (*)(void *));
extern void dispatch_release(void *);
extern int pthread_cond_timedwait_relative_np(pthread_cond_t *, pthread_mutex_t *, const struct timespec *);

typedef struct {
    void *stream, *queue;
    /* Which notes these are, or 0 if none are kept for later. */
    uint64_t kept;
    pthread_mutex_t lock;
    pthread_cond_t came;
    /* The folders something changed in since they were last taken. `missed`: there are more. `is_late`: what was noted
     * before this began is still to come. */
    arena in;
    MANY(str) all;
    map by_hash;
    bool missed, is_late;
} notes;

static void drop_notes(notes *n, bool missed) {
    drop(&n->in);
    memset(&n->all, 0, sizeof n->all);
    n->by_hash = (map){.in = &n->in}, n->missed = missed;
}

/* `missed`: the list lacks something that was noted. Otherwise, all until now will be read. */
static void begin_anew(notes *n, bool missed) {
    pthread_mutex_lock(&n->lock);
    drop_notes(n, missed);
    pthread_mutex_unlock(&n->lock);
}

static void on_changes(const void *stream, void *with, size_t count, void *paths, const uint32_t *flags, const uint64_t *ids) {
    enum { MUST_LOOK_BELOW = 1, COUNT_STARTED_AGAIN = 8, ALL_FROM_BEFORE = 16 };
    notes *n = with;
    (void)stream, (void)ids;
    pthread_mutex_lock(&n->lock);
    for (size_t i = 0; i < count; i++) {
        str path = str_of(((const char **)paths)[i]), data = str_of("/System/Volumes/Data");
        if (flags[i] & ALL_FROM_BEFORE) {
            n->is_late = false, pthread_cond_broadcast(&n->came);
            continue;
        }
        /* It isn't known what changed, or it is too much. */
        if (flags[i] & (MUST_LOOK_BELOW | COUNT_STARTED_AGAIN) || n->all.n > MOST_CHANGED) drop_notes(n, true);
        if (is_in(path, data)) path.at += data.n, path.n -= data.n;
        while (path.n > 1 && path.at[path.n - 1] == '/') path.n--;
        bool is_new;
        map_at(&n->by_hash, hash_of(path.at, path.n), &is_new);
        if (is_new) ADD(&n->in, &n->all, (str){copy_of(&n->in, path), path.n});
    }
    pthread_mutex_unlock(&n->lock);
}

static void nothing(void *with) { (void)with; }

static void end_stream(notes *n) {
    FSEventStreamInvalidate(n->stream);
    /* Whatever `on_changes` was in the middle of is done after this. */
    dispatch_sync_f(n->queue, NULL, nothing);
    FSEventStreamRelease(n->stream), dispatch_release(n->queue);
    n->stream = NULL;
}

/* Only for the disk the Mac started from. Another one may have been changed by another computer. */
static uint64_t notes_kept(const char *root) {
    struct stat is;
    disks own = disks_of("/");
    if (stat(root, &is) || !is_on(&own, is.st_dev)) return 0;
    const void *uuid = FSEventsCopyUUIDForDevice(own.all[1]);
    if (!uuid) return 0;
    uuid_bytes bytes = CFUUIDGetUUIDBytes(uuid);
    CFRelease(uuid);
    return hash_of((const char *)bytes.is, sizeof bytes.is);
}

/* Before anything is read, so that nothing is missed. */
static moment last_change(const notes *n) { return n->kept ? (moment){FSEventsGetCurrentEventId(), n->kept} : (moment){0}; }

/* From now on, all changes are noted, and so are those since `from` if they are still known and no more than `most`. */
static void start_notes(notes *n, const char *root_is, moment from, uint64_t most) {
    enum { UTF8 = 0x08000100, AT_ONCE = 2 };
    pthread_mutex_init(&n->lock, NULL), pthread_cond_init(&n->came, NULL);
    n->kept = notes_kept(root_is);
    uint64_t last = last_change(n).change;
    n->is_late = from.notes && from.notes == n->kept && from.change <= last && last - from.change <= most;
    drop_notes(n, !n->is_late);
    const void *root = CFStringCreateWithCString(NULL, "/", UTF8);
    const void *roots = CFArrayCreate(NULL, &root, 1, kCFTypeArrayCallBacks);
    struct {
        long version;
        void *with;
        const void *others[3];
    } context = {0, n, {NULL}};
    n->stream = FSEventStreamCreate(NULL, on_changes, &context, roots, n->is_late ? from.change : UINT64_MAX, 0.5, AT_ONCE);
    CFRelease(roots), CFRelease(root);
    if (!n->stream) return;
    n->queue = dispatch_queue_create("finder.changes", NULL);
    FSEventStreamSetDispatchQueue(n->stream, n->queue);
    if (!FSEventStreamStart(n->stream)) {
        end_stream(n);
        return;
    }
    /* What was noted since a moment ago comes sooner than every folder could be looked at. Anything longer is taken when it
     * is there. */
    static const struct timespec A_MOMENT = {0, 200000000};
    pthread_mutex_lock(&n->lock);
    while (n->is_late && !pthread_cond_timedwait_relative_np(&n->came, &n->lock, &A_MOMENT)) {}
    pthread_mutex_unlock(&n->lock);
}

static void end_notes(notes *n) {
    if (n->stream) FSEventStreamStop(n->stream), end_stream(n);
    pthread_mutex_destroy(&n->lock), pthread_cond_destroy(&n->came);
    drop(&n->in);
}

/* Takes the folders something changed in since the last time. */
static telling take_notes(notes *n, const view *v, arena *a, folders *to) {
    if (!n->stream) return NOT_TOLD;
    pthread_mutex_lock(&n->lock);
    bool is_late = n->is_late;
    pthread_mutex_unlock(&n->lock);
    /* That would wait for all of it. */
    if (is_late) return NOT_TOLD;
    /* Waits until all is noted that macOS told of. What it tells later is there the next time. */
    FSEventStreamFlushSync(n->stream);
    pthread_mutex_lock(&n->lock);
    telling is = n->missed ? MISSED : ALL_TOLD;
    trail way = {0};
    uint32_t id;
    for (uint32_t i = 0; i < n->all.n && is == ALL_TOLD; i++)
        if (find_path(v, &way, n->all.at[i], &id)) ADD(a, to, id);
    drop_notes(n, false);
    pthread_mutex_unlock(&n->lock);
    return is;
}
#else
typedef struct {
    int none;
} notes;
static void begin_anew(notes *n, bool missed) { (void)n, (void)missed; }
static moment last_change(const notes *n) { return (void)n, (moment){0}; }
static void start_notes(notes *n, const char *root, moment from, uint64_t most) { (void)n, (void)root, (void)from, (void)most; }
static void end_notes(notes *n) { (void)n; }
static telling take_notes(notes *n, const view *v, arena *a, folders *to) {
    (void)n, (void)v, (void)a, (void)to;
    return NOT_TOLD;
}
#endif

/* ---- Looking at each folder ---- */

typedef struct {
    const view *v;
    disks disks;
    int64_t since;
    size_t each;
    pthread_mutex_t lock;
    arena *to_in;
    folders *to;
} look_work;

static void look_if_new(look_work *w, const char *path, uint32_t id) {
    struct stat is;
    if (lstat(path, &is) || is.st_ctime < w->since || !S_ISDIR(is.st_mode) || !is_on(&w->disks, is.st_dev)) return;
    pthread_mutex_lock(&w->lock);
    ADD(w->to_in, w->to, id);
    pthread_mutex_unlock(&w->lock);
}

/* Those are in an order in which each folder comes right before what is in it, so only a little of the path changes. */
static void look_part(void *of, size_t part) {
    look_work *w = of;
    const list *l = w->v->list;
    const table *t = w->v->names;
    /* Of the folders above: how long their paths are, and where what is in them ends. */
    enum { DEEPEST = 2048 };
    struct {
        uint32_t end, len;
    } way[DEEPEST];
    char path[LONGEST_PATH];
    uint32_t deep = 0, at = (uint32_t)(part * w->each), end = (uint32_t)min_of(at + w->each, t->entries);
    arena a = {0};
    folders above = {0};
    if (at < end)
        for (uint32_t up = l->spots[t->nested[at]].folder; up != NONE; up = l->spots[up].folder) ADD(&a, &above, up);
    /* First the way to where this part starts. */
    for (uint32_t next = above.n; at < end || next;) {
        bool is_way = next;
        uint32_t id = is_way ? above.at[--next] : t->nested[at], place = t->at[id], below = place + 1 + t->below[id];
        while (deep && way[deep - 1].end <= place) deep--;
        uint32_t from = deep ? way[deep - 1].len : 0;
        str name = name_of(l, id);
        if (l->kinds[id] != FOLDER) {
            at++;
            continue;
        }
        if (is_gone(l, id) || deep == DEEPEST || from + name.n + 2 > sizeof path) {
            /* Nor is anything in it. */
            at = (uint32_t)max_of(at, below), next = 0;
            continue;
        }
        path[from] = '/';
        memcpy(path + from + 1, name.at, name.n + 1);
        way[deep].end = below, way[deep++].len = from + 1 + (uint32_t)name.n;
        if (is_way) continue;
        look_if_new(w, path, id);
        at++;
    }
    drop(&a);
}

static void look_at_all(const view *v, disks d, double since, arena *a, folders *to) {
    enum { PARTS = 64 };
    look_work w = {.v = v, .disks = d, .since = (int64_t)since - SLACK, .to_in = a, .to = to};
    pthread_mutex_init(&w.lock, NULL);
    w.each = v->names->entries / PARTS + 1;
    share(PARTS, LOOKERS, look_part, &w);
    arena some = {0};
    for (uint32_t id = v->from; id < v->n; id++)
        if (v->list->kinds[id] == FOLDER && !is_gone(v->list, id)) look_if_new(&w, path_of(&some, v->list, id).at, id);
    look_if_new(&w, "/", NONE);
    drop(&some);
    pthread_mutex_destroy(&w.lock);
}

/* ---- Putting in what changed ---- */

/* All that is in a folder now. */
typedef struct {
    arena in;
    MANY(entry) are;
    str path;
    uint32_t id;
    /* Whether it could be looked into, or may be later, and whether something in there isn't told of. */
    bool fine, held_up, unread;
} listing;

typedef struct {
    const rules *rules;
    const list *list;
    disks disks;
    int64_t since;
    listing *all;
    uint32_t n;
    _Atomic uint32_t next;
} listing_work;

static void keep_entries(void *with, reader *r) {
    listing *to = with;
    for (uint32_t i = 0; i < r->are.n; i++) {
        entry e = r->are.at[i];
        e.name.at = copy_of(&to->in, e.name);
        ADD(&to->in, &to->are, e);
    }
}

/* It is the same whether it can't be opened or can't be listed. */
static void not_listed(listing *to, int error) {
    /* If it isn't there any more, or something else is, the folder around it tells. */
    bool is_there = error != ENOENT && error != ENOTDIR && error != ELOOP;
    to->unread = is_there, to->held_up = is_held_up(error);
    /* What is in there isn't for this app any more. */
    to->fine = error == EACCES || error == EPERM;
}

static void list_some(void *of, size_t part) {
    listing_work *w = of;
    reader r = new_reader(w->disks);
    r.since = w->since;
    (void)part;
    for (uint32_t i; (i = atomic_fetch_add(&w->next, 1)) < w->n;) {
        listing *to = w->all + i;
        struct stat is;
        to->path = path_of(&to->in, w->list, to->id);
        /* Those that aren't there any more are left out. */
        if (stays_out(w->rules, to->path)) continue;
        int flags = O_RDONLY | O_DIRECTORY | O_CLOEXEC | (same(to->path, w->rules->root) ? 0 : O_NOFOLLOW);
        int folder = open(to->path.at, flags);
        if (folder < 0) {
            not_listed(to, errno);
            continue;
        }
        if (!fstat(folder, &is) && is_on(&w->disks, is.st_dev)) {
            begin_reading(&r, folder);
            int error = read_folder(&r, keep_entries, to);
            if (error) not_listed(to, error);
            else to->fine = true, to->unread = r.missed;
        }
        close(folder);
    }
    end_reader(&r);
}

typedef struct {
    arena in;
    const rules *rules;
    const view *v;
    disks disks;
    /* What is in the list is from then. */
    int64_t since;
    folders look;
    /* Those that have to be looked at another time. */
    folders held_up;
    /* Those that were listed or will be, and in which round. */
    map met;
    /* Where in the list's `linked` each one is, and those in there that are new or other than before. */
    map linked;
    folders with_names;
    uint32_t asked, round;
    /* What is read for the first time may be as much as there is. */
    bool any_number;
    /* Nobody waits for it. */
    bool gently;
    /* Whether anything changed, or there is no more room. */
    bool news, full;
} catching_up;

static void look_into(catching_up *c, uint32_t folder) {
    bool is_new;
    uint32_t *round = map_at(&c->met, folder, &is_new);
    if (is_new) *round = c->round + 1;
    if (is_new) ADD(&c->in, &c->look, folder);
}

/* Notes which file this is, if it has other names, too. */
static void note_linked(catching_up *c, uint32_t id, uint64_t inode, bool changed) {
    list *l = c->v->list;
    if (!c->linked.in) {
        c->linked.in = &c->in;
        for (uint32_t i = 0; i < l->linked_n; i++) *map_at(&c->linked, l->linked[i].id, NULL) = i;
    }
    const uint32_t *at = map_find(&c->linked, id);
    bool known = at ? l->linked[*at].inode == inode : !inode;
    if (inode && (changed || !known)) ADD(&c->in, &c->with_names, id);
    if (known) return;
    if (at) atomic_store_explicit(&l->linked[*at].inode, inode, memory_order_relaxed);
    else *map_at(&c->linked, id, NULL) = l->linked_n, add_linked(l, id, inode);
    c->news = true;
}

/* What was noticed of a file by one name is so by its others. Where it had only one until now, nothing tells of the new
 * one. But that is just as large and as old. */
static void find_other_names(catching_up *c) {
    list *l = c->v->list;
    map like = {.in = &c->in}, last = {.in = &c->in};
#define LIKE(id) (mixed(noted_size(l, id)) ^ (uint64_t)modified(l, id))
    for (uint32_t i = 0; i < c->with_names.n; i++) {
        uint32_t id = c->with_names.at[i];
        *map_at(&last, l->linked[*map_find(&c->linked, id)].inode, NULL) = id, map_at(&like, LIKE(id), NULL);
    }
    for (uint32_t i = 0; last.n && i < l->linked_n; i++) {
        const uint32_t *id = map_find(&last, l->linked[i].inode);
        if (id && l->linked[i].inode) set_facts(l, l->linked[i].id, facts_of(l, *id));
    }
    for (uint32_t id = 0, n = like.n ? how_many(l) : 0; id < n; id++) {
        struct stat is;
        if (l->kinds[id] != PLAIN_FILE || is_gone(l, id) || !map_find(&like, LIKE(id))) continue;
        const uint32_t *at = map_find(&c->linked, id);
        if (at && l->linked[*at].inode) continue;
        if (!lstat(path_of(&c->in, l, id).at, &is) && S_ISREG(is.st_mode) && is.st_nlink > 1) note_linked(c, id, is.st_ino, false);
    }
#undef LIKE
}

/* It is gone, with all that was in it when the many were looked at. */
static void cross_out_all(const view *v, uint32_t id) {
    cross_out(v->list, id);
    if (id >= v->from) return;
    const table *t = v->names;
    for (uint32_t at = t->at[id] + 1, end = at + t->below[id]; at < end; at++) cross_out(v->list, t->nested[at]);
}

/* Whether these are still what they were. What is in a file can change without anything else that tells of it. */
static void look_at_these(catching_up *c, const uint32_t *ids, uint32_t n) {
    list *l = c->v->list;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t id = ids[i];
        struct stat is;
        if (id >= c->v->n || l->kinds[id] != PLAIN_FILE || is_gone(l, id)) continue;
        if (lstat(path_of(&c->in, l, id).at, &is) || !S_ISREG(is.st_mode)) {
            look_into(c, l->spots[id].folder);
            continue;
        }
        facts now = facts_from(&is);
        bool changed = noted_size(l, id) != now.size || modified(l, id) != now.modified || holes(l, id) != now.holes;
        note_linked(c, id, is.st_nlink > 1 ? is.st_ino : 0, changed);
        if (!changed) continue;
        set_facts(l, id, now);
        c->news = true;
    }
}

/* Compares something that was in the folder with what is there now. */
static void compare(catching_up *c, listing *now, const map *by_hash, bool *met, uint32_t id) {
    list *l = c->v->list;
    if (is_gone(l, id)) return;
    str name = name_of(l, id);
    uint64_t hash = hash_of(name.at, name.n);
    const uint32_t *at;
    while ((at = map_find(by_hash, hash)) && !same(now->are.at[*at].name, name)) hash++;
    const entry *e = at ? now->are.at + *at : NULL;
    /* If it is something else now, it comes back as that. */
    if (!e || e->facts.kind != l->kinds[id]) {
        cross_out_all(c->v, id);
        c->news = true;
        return;
    }
    met[*at] = true;
    /* Another folder may have taken its place, and be as old. */
    facts was = facts_of(l, id);
    bool other_time = was.modified != e->facts.modified && (e->facts.modified || was.kind == PLAIN_FILE);
    bool changed = (was.kind == PLAIN_FILE || was.kind == FOLDER) && (other_time || was.size != e->facts.size || was.holes != e->facts.holes);
    if (was.kind == PLAIN_FILE) note_linked(c, id, e->linked, changed);
    /* If it is only that someone may read it now, a Mac tells of the folder around it. */
    if (was.kind == FOLDER && e->here && (changed || e->touched)) look_into(c, id);
    if (!changed) return;
    set_facts(l, id, e->facts);
    c->news = true;
}

static void put_in_list(catching_up *c, listing *now, const folders *later) {
    list *l = c->v->list;
    /* Something above it is gone. */
    if (now->id != NONE && is_gone(l, now->id)) return;
    if (now->held_up) ADD(&c->in, &c->held_up, now->id);
    if (!now->fine) {
        /* What was in it stays until it is known better. */
        if (now->unread && !is_unread(l, now->id)) set_unread(l, now->id, true), c->news = true;
        return;
    }
    map by_hash = {.in = &now->in};
    bool *met = ZEROS(&now->in, bool, now->are.n + 1), watched = is_watched(c->rules, now->path);
    for (uint32_t i = 0; i < now->are.n; i++) {
        const entry *e = now->are.at + i;
        uint64_t hash = e->hash;
        bool is_new;
        uint32_t *at;
        if ((met[i] = now->path.n + 1 + e->name.n >= LONGEST_PATH)) {
            now->unread = true;
            continue;
        }
        if ((met[i] = watched && is_skipped(c->rules, joined(&now->in, now->path, e->name.at)))) continue;
        while (at = map_at(&by_hash, hash, &is_new), !is_new && !same(now->are.at[*at].name, e->name)) hash++;
        /* Some disks tell of the same one twice while it changes. */
        if (!is_new) met[i] = true;
        else *at = i;
    }
    for (uint32_t id = NONE; (id = next_inside(c->v, now->id, id)) != NONE;) compare(c, now, &by_hash, met, id);
    for (uint32_t i = 0; i < later->n; i++)
        if (l->spots[later->at[i]].folder == now->id) compare(c, now, &by_hash, met, later->at[i]);
    for (uint32_t i = 0; i < now->are.n && !c->full; i++) {
        const entry *e = now->are.at + i;
        if (met[i]) continue;
        uint32_t id = add_hashed(l, now->id, e->name, e->hash, e->facts);
        c->news = true;
        if (id == NONE) c->full = true;
        else if (e->here && e->facts.kind == FOLDER) look_into(c, id);
        else if (e->linked) note_linked(c, id, e->linked, true);
    }
    if (is_unread(l, now->id) != now->unread) set_unread(l, now->id, now->unread), c->news = true;
}

/* Lists the folders in `look`, and those in them that are new, and puts what changed into the list. False if that is too
 * much. */
static bool catch_up(catching_up *c) {
    list *l = c->v->list;
    while (c->look.n && !c->full) {
        folders some = c->look;
        memset(&c->look, 0, sizeof c->look);
        if ((c->asked += some.n) > MOST_CHANGED && !c->any_number) return false;
        c->round++;
        listing_work w = {.rules = c->rules, .list = l, .disks = c->disks, .since = c->since, .n = some.n};
        w.all = ZEROS(&c->in, listing, some.n);
        for (uint32_t i = 0; i < some.n; i++) w.all[i].id = some.at[i];
        share(min_of(some.n, LOOKERS), c->gently ? GENTLE : LOOKERS, list_some, &w);
        /* What came later is in no order. Of that, only what is in one of these matters. */
        folders later = {0};
        for (uint32_t id = c->v->from, n = how_many(l); id < n; id++) {
            const uint32_t *round = map_find(&c->met, l->spots[id].folder);
            if (round && *round == c->round) ADD(&c->in, &later, id);
        }
        for (uint32_t i = 0; i < some.n; i++) put_in_list(c, w.all + i, &later), drop(&w.all[i].in);
        /* All that is in something that is gone. A folder comes before that. */
        for (uint32_t id = c->v->from, n = how_many(l); id < n; id++) {
            uint32_t folder = l->spots[id].folder;
            if (folder != NONE && is_gone(l, folder)) cross_out(l, id);
        }
    }
    find_other_names(c);
    return !c->full;
}

#endif
