/* Reads what is on the disk: everything, on several threads, or only some folders. */
#ifndef FINDER_READ_H
#define FINDER_READ_H

#include "list.h"
#include <dirent.h>
#include <sys/resource.h>
#ifdef __APPLE__
#include <sys/attr.h>
#else
#include <sys/statfs.h>
#include <sys/syscall.h>
#endif

/* ---- What to stay out of ---- */

/* Not on any disk. */
static const char *const UNREAL[] = {"/proc", "/sys", "/dev", "/run", NULL};
/* Belongs to the Mac itself, or is somewhere else. Nobody has anything of their own in there. */
static const char *const OF_THE_MAC[] = {
    "/System/Library", "/System/Volumes",    "/System/Cryptexes", "/System/iOSSupport", "/System/DriverKit", "/System/Developer",
    "/private/var",    "/cores",             "/Volumes",          "/net",               "/.nofollow",        "/.resolve",
    "/.vol",           NULL};

/* Reading these makes macOS ask for permission in the user's face, each time anew. By where they are at home. */
static const char *const PRIVATE[] = {"Pictures/Photo Booth Library",
                                      "Library/Photos",
                                      "Music/Music",
                                      "Music/iTunes",
                                      "Movies/TV",
                                      "Library/Containers",
                                      "Library/Group Containers",
                                      "Library/Daemon Containers",
                                      "Library/Calendars",
                                      "Library/Reminders",
                                      "Library/Application Support/AddressBook",
                                      "Library/Application Support/com.apple.TCC",
                                      "Library/Application Support/MobileSync",
                                      /* Files that are really somewhere else, and may be fetched. */
                                      "Library/Mobile Documents",
                                      "Library/CloudStorage",
                                      NULL};
static const char *const LIBRARIES[] = {".photoslibrary", ".musiclibrary", ".tvlibrary", ".aplibrary", ".photolibrary",
                                        NULL};
/* macOS asks about these once, and holds the app up until there is an answer. In the order of FINDER_DESKTOP and so on. */
static const char *const ASKED[] = {"Desktop", "Documents", "Downloads", NULL};

typedef struct {
    arena in;
    /* Folders and files that aren't even mentioned. */
    MANY(str) skip;
    str home, root;
    /* Which of ASKED nobody allowed. */
    uint32_t left_out;
    /* A Mac lets this app read everything. */
    bool may_everywhere;
} rules;

/* Whether it is this folder, or somewhere below it. */
static bool is_in(str path, str folder) {
    if (folder.n == 1) return true;
    return path.n >= folder.n && !memcmp(path.at, folder.at, folder.n) &&
           (path.n == folder.n || path.at[folder.n] == '/');
}

static str joined(arena *a, str folder, const char *name) {
    size_t n = strlen(name), at = folder.n - (folder.n == 1);
    char *path = take(a, at + n + 2);
    memcpy(path, folder.at, at);
    path[at] = '/';
    memcpy(path + at + 1, name, n + 1);
    return (str){path, at + 1 + n};
}

static rules rules_for(str root, const str *skip, size_t skips, uint32_t allowed) {
    rules r = {.root = root};
    str home = r.home = home_folder(&r.in);
    MANY(str) skip_all = {0};
    for (const char *const *p = UNREAL; *p; p++) ADD(&r.in, &skip_all, str_of(*p));
    for (const char *const *p = OF_THE_MAC; MAC && *p; p++) ADD(&r.in, &skip_all, str_of(*p));
    ADD(&r.in, &skip_all, joined(&r.in, home, MAC ? ".Trash" : ".local/share/Trash"));
    /* Whoever wants to search in there, means it. */
    for (uint32_t i = 0; i < skip_all.n; i++)
        if (!is_in(root, skip_all.at[i])) ADD(&r.in, &r.skip, skip_all.at[i]);
    for (size_t i = 0; i < skips; i++) ADD(&r.in, &r.skip, skip[i]);
    if (!MAC) return r;
    /* Only an app that may read everything can open this one. macOS never asks about it, it just says no. */
    int file = open(joined(&r.in, home, "Library/Application Support/com.apple.TCC/TCC.db").at, O_RDONLY | O_CLOEXEC);
    r.may_everywhere = file >= 0;
    if (file >= 0) close(file);
    for (int i = 0; ASKED[i] && !r.may_everywhere; i++) {
        str folder = joined(&r.in, home, ASKED[i]);
        if (!(allowed & 1u << i) && is_in(folder, root) && !same(folder, root)) r.left_out |= 1u << i;
    }
    return r;
}

static bool is_skipped(const rules *r, str path) {
    for (uint32_t i = 0; i < r->skip.n; i++)
        if (same(r->skip.at[i], path)) return true;
    return false;
}

/* Whether anything below this folder may be skipped. */
static bool is_watched(const rules *r, str folder) {
    for (uint32_t i = 0; i < r->skip.n; i++)
        if (is_in(r->skip.at[i], folder)) return true;
    return false;
}

/* The bit of the one of ASKED that has this name, or 0. */
static uint32_t which_asked(str name) {
    for (int i = 0; ASKED[i]; i++)
        if (same_letters(name, ASKED[i])) return 1u << i;
    return 0;
}

static bool may_open(const rules *r, str path) {
    if (!MAC || r->may_everywhere || is_in(r->root, path)) return true;
    /* A Mac's disk doesn't care about capitals. */
    for (const char *const *l = LIBRARIES; *l; l++) {
        size_t n = strlen(*l);
        if (path.n >= n && same_letters((str){path.at + path.n - n, n}, *l)) return false;
    }
    if (!is_in(path, r->home) || path.n == r->home.n) return true;
    size_t start = r->home.n == 1 ? 1 : r->home.n + 1;
    str inner = {path.at + start, path.n - start};
    for (const char *const *p = PRIVATE; *p; p++)
        if (same_letters(inner, *p)) return false;
    return !(r->left_out & which_asked(inner));
}

/* Whether nobody looks into this folder, or it isn't one of those that are searched. */
static bool stays_out(const rules *r, str folder) {
    if (!is_in(folder, r->root)) return true;
    for (uint32_t i = 0; i < r->skip.n; i++)
        if (is_in(folder, r->skip.at[i])) return true;
    for (str at = folder; at.n > 1 && MAC; at.n--)
        if ((at.n == folder.n || folder.at[at.n] == '/') && !may_open(r, at)) return true;
    return false;
}

/* ---- One folder ---- */

typedef struct {
    str name;
    uint64_t hash;
    facts facts;
    /* It is a folder on the same disk. */
    bool here;
    /* Something about it changed after the reader's `since`, such as who may read it. */
    bool touched;
    /* Which file it is, if it has other names, too. Otherwise 0. */
    uint64_t linked;
} entry;

/* The disks something is searched on: a Mac shows two as one. */
typedef struct {
    dev_t all[2];
} disks;

/* Of the folder that is searched: which one it is, and on which disk. The first folder of every disk may have the same
 * number. 0 if there is none. */
static uint32_t number_of_root(const char *root) {
    struct stat is;
    uint64_t disk = 0;
    if (stat(root, &is) || !S_ISDIR(is.st_mode)) return 0;
#ifdef __APPLE__
    struct attrlist want = {.bitmapcount = ATTR_BIT_MAP_COUNT, .volattr = ATTR_VOL_INFO | ATTR_VOL_UUID};
    struct {
        uint32_t size;
        uint8_t is[16];
    } number;
    if (!getattrlist(root, &want, &number, sizeof number, 0) && number.size == sizeof number)
        disk = hash_of((const char *)number.is, sizeof number.is);
#else
    struct statfs on;
    if (!statfs(root, &on)) disk = hash_of((const char *)&on.f_fsid, sizeof on.f_fsid);
#endif
    return folder_number(is.st_ino ^ disk);
}

static disks disks_of(const char *root) {
    struct stat is;
    disks d = {{(dev_t)-1, (dev_t)-1}};
    if (!stat(root, &is)) d.all[0] = d.all[1] = is.st_dev;
    if (MAC && !stat("/System/Volumes/Data", &is)) d.all[1] = is.st_dev;
    return d;
}

static inline bool is_on(const disks *d, dev_t disk) { return disk == d->all[0] || disk == d->all[1]; }

enum { ROOM_FOR_ENTRIES = 64 << 10 };

typedef struct {
    int folder;
    disks disks;
    /* 0 if nobody asks for `touched`. */
    int64_t since;
    char *room;
    DIR *slowly;
    /* Something in there isn't told of. */
    bool missed;
    /* Those that were read last. */
    MANY(entry) are;
    arena in;
} reader;

static kind kind_of(mode_t mode) {
    return S_ISDIR(mode) ? FOLDER : S_ISREG(mode) ? PLAIN_FILE : S_ISLNK(mode) ? LINK : OTHER;
}

/* What a list knows of it. */
static facts facts_from(const struct stat *is) {
    uint64_t length = (uint64_t)is->st_size;
    return (facts){kind_of(is->st_mode), length, is->st_mtime, holes_in(length, 512 * (uint64_t)is->st_blocks)};
}

static void take_entry(reader *r, str name, facts f, bool here, uint64_t inode, uint64_t names, int64_t touched) {
    if (!name.n || (*name.at == '.' && (name.n == 1 || (name.n == 2 && name.at[1] == '.')))) return;
    if (f.kind != PLAIN_FILE) f.size = f.kind == FOLDER ? folder_number(inode) : 0, f.holes = 0;
    ADD(&r->in, &r->are, (entry){name, hash_of(name.at, name.n), f, here && f.kind == FOLDER, r->since && touched >= r->since,
                                 f.kind == PLAIN_FILE && names > 1 ? inode : 0});
}

static void look_at(reader *r, const char *name) {
    struct stat is;
    if (fstatat(r->folder, name, &is, AT_SYMLINK_NOFOLLOW)) {
        /* It may be gone since. */
        r->missed = r->missed || errno != ENOENT;
        return;
    }
    take_entry(r, str_of(name), facts_from(&is), is_on(&r->disks, is.st_dev), is.st_ino, is.st_nlink, is.st_ctime);
}

/* Whether it may work later: while macOS waits for someone to answer whether an app may look into a folder, it ends each
 * attempt after some seconds. That says nothing about what is in there. */
static bool is_held_up(int error) { return error == EINTR || error == EMFILE || error == ENFILE; }

/* The next few in a folder: 1, or 0 if there are no more, or -1 if it can't be listed, and `errno` says why. */
#ifdef __APPLE__
/* As in <sys/vnode.h>. */
enum { A_PLAIN_ONE = 1, A_DIRECTORY = 2, A_LINK = 5 };

static int next_few(reader *r) {
    r->are.n = 0;
    if (r->slowly) {
        /* Some disks from elsewhere can't do it the other way. */
        drop(&r->in);
        memset(&r->are, 0, sizeof r->are);
        struct dirent *e = NULL;
        while (r->are.n < 1000 && (errno = 0, e = readdir(r->slowly))) {
            size_t n = strlen(e->d_name) + 1;
            look_at(r, memcpy(take(&r->in, n), e->d_name, n));
        }
        int error = e ? 0 : errno;
        r->missed = r->missed || error;
        if (r->are.n) return 1;
        closedir(r->slowly);
        r->slowly = NULL;
        errno = error;
        return error ? -1 : 0;
    }
    struct attrlist want = {.bitmapcount = ATTR_BIT_MAP_COUNT,
                            .commonattr = ATTR_CMN_RETURNED_ATTRS | ATTR_CMN_ERROR | ATTR_CMN_NAME | ATTR_CMN_DEVID |
                                          ATTR_CMN_OBJTYPE | ATTR_CMN_MODTIME | ATTR_CMN_FILEID,
                            .dirattr = ATTR_DIR_MOUNTSTATUS,
                            .fileattr = ATTR_FILE_LINKCOUNT | ATTR_FILE_ALLOCSIZE | ATTR_FILE_DATALENGTH};
    if (r->since) want.commonattr |= ATTR_CMN_CHGTIME;
    int n = getattrlistbulk(r->folder, &want, r->room, ROOM_FOR_ENTRIES, 0);
    const char *at = r->room, *end = r->room + ROOM_FOR_ENTRIES;
    /* They come in this order, and only those that `has` tells of. */
#define NEXT(has_it, type, to) \
    if ((has_it) && at + sizeof(type) <= end) memcpy(&(to), at, sizeof(type)), at += sizeof(type)
    for (int i = 0; i < n && at + 24 <= end; i++) {
        const char *start = at;
        uint32_t size, error = 0;
        attribute_set_t has;
        attrreference_t name = {0, 0};
        dev_t disk = r->disks.all[0];
        fsobj_type_t type = 0;
        struct timespec changed = {0, 0}, touched = {0, 0};
        uint64_t inode = 0;
        uint32_t mounted = 0, names = 1;
        off_t length = 0, room = 0;
        memcpy(&size, at, 4), at += 4;
        memcpy(&has, at, sizeof has), at += sizeof has;
        NEXT(has.commonattr & ATTR_CMN_ERROR, uint32_t, error);
        const char *name_at = at;
        NEXT(has.commonattr & ATTR_CMN_NAME, attrreference_t, name);
        NEXT(has.commonattr & ATTR_CMN_DEVID, dev_t, disk);
        NEXT(has.commonattr & ATTR_CMN_OBJTYPE, fsobj_type_t, type);
        NEXT(has.commonattr & ATTR_CMN_MODTIME, struct timespec, changed);
        NEXT(has.commonattr & ATTR_CMN_CHGTIME, struct timespec, touched);
        NEXT(has.commonattr & ATTR_CMN_FILEID, uint64_t, inode);
        if (type == A_DIRECTORY) {
            NEXT(has.dirattr & ATTR_DIR_MOUNTSTATUS, uint32_t, mounted);
        } else {
            NEXT(has.fileattr & ATTR_FILE_LINKCOUNT, uint32_t, names);
            NEXT(has.fileattr & ATTR_FILE_ALLOCSIZE, off_t, room);
            NEXT(has.fileattr & ATTR_FILE_DATALENGTH, off_t, length);
        }
        if (size < 24 || size > (size_t)(end - start)) return errno = EIO, -1;
        at = start + size;
        if (error || !name.attr_length || name_at + name.attr_dataoffset + name.attr_length > at) {
            r->missed = true;
            continue;
        }
        facts f = {type == A_DIRECTORY ? FOLDER : type == A_PLAIN_ONE ? PLAIN_FILE : type == A_LINK ? LINK : OTHER, (uint64_t)length,
                   changed.tv_sec, has.fileattr & ATTR_FILE_ALLOCSIZE ? holes_in((uint64_t)length, (uint64_t)room) : 0};
        /* Where another disk is attached, macOS gives the number of the disk around it. */
        bool here = is_on(&r->disks, disk) && !(mounted & DIR_MNTSTATUS_MNTPOINT);
        take_entry(r, (str){name_at + name.attr_dataoffset, name.attr_length - 1}, f, here, inode, names, touched.tv_sec);
    }
#undef NEXT
    return n > 0 ? 1 : n;
}
#else
static int next_few(reader *r) {
    r->are.n = 0;
    long n = syscall(SYS_getdents64, r->folder, r->room, ROOM_FOR_ENTRIES);
    for (long at = 0; at < n;) {
        const struct dirent64 *e = (const void *)(r->room + at);
        at += e->d_reclen;
        look_at(r, e->d_name);
    }
    return n > 0 ? 1 : (int)n;
}
#endif

static void begin_reading(reader *r, int folder) { r->folder = folder, r->slowly = NULL, r->missed = false; }

/* Calls with each few. 0 if that was all, or why it can't be listed. */
static int read_folder(reader *r, void (*take_them)(void *with, reader *r), void *with) {
    for (int got, times = 0; (got = next_few(r)); times++) {
        if (got < 0) {
            int error = errno;
#ifdef __APPLE__
            /* Starting over would list what was read already a second time. */
            int again = times || r->slowly ? -1 : dup(r->folder);
            if (again >= 0 && (r->slowly = fdopendir(again))) continue;
            if (again >= 0) close(again);
#else
            (void)times;
#endif
            return error ? error : EIO;
        }
        take_them(with, r);
    }
    return 0;
}

static reader new_reader(disks d) { return (reader){.disks = d, .room = pages(ROOM_FOR_ENTRIES)}; }
static void end_reader(reader *r) { munmap(r->room, ROOM_FOR_ENTRIES), drop(&r->in); }

/* ---- Everything ---- */

/* A folder that is open until all in it are, as what is in an open one is found sooner. */
typedef struct {
    atomic_int users;
    int file;
    bool watched;
    str path;
} opened_folder;

typedef struct {
    opened_folder *in;
    uint32_t id;
} to_read;

typedef struct {
    const rules *rules;
    list *list;
    disks disks;
    /* All of this belongs to who has the lock. */
    pthread_mutex_t lock;
    pthread_cond_t more;
    to_read *todo;
    size_t n, room;
    int busy, waiting;
    /* Folders that couldn't be read now, but maybe later. */
    MANY(uint32_t) held_up;
    arena in;
    atomic_int open, most_open;
    _Atomic uint64_t unread;
    atomic_bool stop;
} walk;

/* Of what is in one folder. */
typedef struct {
    walk *walk;
    opened_folder *folder;
    uint32_t id;
} walk_folder;

static void close_folder(walk *w, opened_folder *f) {
    if (!f || atomic_fetch_sub(&f->users, 1) > 1) return;
    if (f->file >= 0) close(f->file), atomic_fetch_sub(&w->open, 1);
    free(f);
}

static void take_all(void *with, reader *r) {
    walk_folder *in = with;
    walk *w = in->walk;
    opened_folder *f = in->folder;
    char path[LONGEST_PATH];
    size_t start = f->path.n - (f->path.n == 1);
    memcpy(path, f->path.at, start);
    uint32_t kept = 0;
    for (uint32_t i = 0; i < r->are.n; i++) {
        entry *e = r->are.at + i;
        str full = {path, start + 1 + e->name.n};
        if (full.n >= sizeof path) {
            r->missed = true;
            continue;
        }
        if (f->watched || (MAC && e->here)) {
            path[start] = '/';
            memcpy(path + start + 1, e->name.at, e->name.n);
            if (f->watched && is_skipped(w->rules, full)) continue;
            e->here = e->here && may_open(w->rules, full);
        }
        r->are.at[kept++] = *e;
    }
    pthread_mutex_lock(&w->lock);
    for (uint32_t i = 0; i < kept; i++) {
        const entry *e = r->are.at + i;
        uint32_t id = add_hashed(w->list, in->id, e->name, e->hash, e->facts);
        r->missed = r->missed || id == NONE;
        if (id != NONE && e->linked) add_linked(w->list, id, e->linked);
        if (id == NONE || !e->here) continue;
        if (w->n == w->room) w->todo = must(realloc(w->todo, (w->room = w->room * 2 + 64) * sizeof *w->todo));
        w->todo[w->n++] = (to_read){f, id};
        atomic_fetch_add(&f->users, 1);
    }
    /* This thread takes one itself. */
    if (w->waiting && w->n > 1) pthread_cond_broadcast(&w->more);
    pthread_mutex_unlock(&w->lock);
}

static void not_read(walk *w, uint32_t id, bool held_up) {
    atomic_fetch_add(&w->unread, 1);
    if (!held_up) return;
    pthread_mutex_lock(&w->lock);
    ADD(&w->in, &w->held_up, id);
    pthread_mutex_unlock(&w->lock);
}

static opened_folder *open_folder(walk *w, to_read t) {
    list *l = w->list;
    bool is_root = !t.in;
    str name = is_root ? w->rules->root : name_of(l, t.id), up = is_root ? (str){0} : t.in->path;
    size_t start = up.n - (up.n == 1), n = is_root ? name.n : start + 1 + name.n;
    opened_folder *f = must(malloc(sizeof *f + n + 1));
    char *path = (char *)(f + 1);
    if (!is_root) memcpy(path, up.at, start), path[start] = '/';
    memcpy(path + n - name.n, name.at, name.n);
    path[n] = 0;
    *f = (opened_folder){1, -1, false, {path, n}};
    f->watched = is_root || (t.in->watched && is_watched(w->rules, f->path));
    /* The root may be a link, anything below it may not. */
    int flags = O_RDONLY | O_DIRECTORY | O_CLOEXEC | (is_root ? 0 : O_NOFOLLOW);
    int error = 0;
    for (int tries = 0; tries < 200 && !atomic_load(&w->stop); tries++) {
        f->file = !is_root && t.in->file >= 0 ? openat(t.in->file, name.at, flags) : open(path, flags);
        error = errno;
        if (f->file >= 0 || (error != EMFILE && error != ENFILE)) break;
        /* With no more files to open, others are about to close theirs. */
        nap(.005);
    }
    if (f->file < 0) {
        not_read(w, t.id, is_held_up(error));
        free(f);
        return NULL;
    }
    atomic_fetch_add(&w->open, 1);
    return f;
}

static void *walk_on(void *of) {
    walk *w = of;
    reader r = new_reader(w->disks);
    pthread_mutex_lock(&w->lock);
    for (;;) {
        while (!w->n && w->busy && !atomic_load(&w->stop)) {
            w->waiting++;
            pthread_cond_wait(&w->more, &w->lock);
            w->waiting--;
        }
        if (!w->n || atomic_load(&w->stop)) break;
        to_read t = w->todo[--w->n];
        w->busy++;
        pthread_mutex_unlock(&w->lock);

        opened_folder *f = open_folder(w, t);
        close_folder(w, t.in);
        if (f) {
            begin_reading(&r, f->file);
            /* With too many open, those in it are opened by their whole path. */
            bool close_soon = atomic_load(&w->open) > w->most_open;
            if (close_soon) f->file = -1;
            int error = read_folder(&r, take_all, &(walk_folder){w, f, t.id});
            if (error) not_read(w, t.id, is_held_up(error));
            else if (!r.missed) set_unread(w->list, t.id, false);
            if (close_soon) close(r.folder), atomic_fetch_sub(&w->open, 1);
            close_folder(w, f);
        }
        pthread_mutex_lock(&w->lock);
        w->busy--;
        if (!w->busy && !w->n) pthread_cond_broadcast(&w->more);
    }
    pthread_cond_broadcast(&w->more);
    pthread_mutex_unlock(&w->lock);
    end_reader(&r);
    return NULL;
}

/* A Mac with ten cores reads twice as fast with four threads as with ten: more of them get in each other's way. */
static size_t readers(void) { return min_of(cores(), MAC ? 4 : 16); }

static walk new_walk(const rules *r, list *l) {
    struct rlimit files = {256, 256};
    getrlimit(RLIMIT_NOFILE, &files);
    /* Some are left to the app. */
    int most = files.rlim_cur > 2048 ? 1024 : files.rlim_cur > 192 ? (int)files.rlim_cur - 96 : (int)files.rlim_cur / 2;
    return (walk){.rules = r, .list = l, .disks = disks_of(r->root.at), .most_open = most - (int)readers()};
}

/* Puts all there is below the root into the list, each folder before what is in it. */
static void read_everything(walk *w) {
    pthread_mutex_init(&w->lock, NULL), pthread_cond_init(&w->more, NULL);
    /* The way to the root. */
    uint32_t id = NONE;
    set_unread(w->list, NONE, true);
    for (const char *at = w->rules->root.at; *at;) {
        size_t n = strcspn(at, "/");
        if (n) id = add(w->list, id, (str){at, n}, (facts){FOLDER, 0, 0, 0});
        at += n + (at[n] == '/');
    }
    w->todo = must(malloc(64 * sizeof *w->todo)), w->room = 64, w->n = 1;
    w->todo[0] = (to_read){NULL, id};
    pthread_t all[16];
    size_t n = 0;
    while (n + 1 < readers() && start(all + n, walk_on, w)) n++;
    walk_on(w);
    while (n) pthread_join(all[--n], NULL);
    while (w->n) close_folder(w, w->todo[--w->n].in);
    free(w->todo);
    pthread_mutex_destroy(&w->lock), pthread_cond_destroy(&w->more);
}

#endif
