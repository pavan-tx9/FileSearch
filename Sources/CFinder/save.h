/* Puts a list on the disk, and gets it from there. A file is a header, how large each block is and what it adds up to,
 * and the blocks: the fields of the list one after the other, each block packed on its own, so that all cores can work
 * on them. Whatever isn't just as it was written isn't used. */
#ifndef FINDER_SAVE_H
#define FINDER_SAVE_H

#include "list.h"

/* ---- A packer, in the way of LZ4 ---- */

enum { BLOCK = 256 << 10, HASHES = 1 << 13, SHORTEST_MATCH = 4, LAST_ONES = 12 };

static inline uint32_t four_at(const uint8_t *at) {
    uint32_t n;
    return memcpy(&n, at, 4), n;
}

static uint8_t *put_length(uint8_t *to, size_t n) {
    for (; n >= 255; n -= 255) *to++ = 255;
    *to++ = (uint8_t)n;
    return to;
}

/* How long it is now, or 0 if it wouldn't get any shorter. There is as much room as before. */
static size_t pack(const uint8_t *from, size_t n, uint8_t *to) {
    uint32_t seen[HASHES] = {0};
    size_t at = 0, done = 0, misses = 0;
    uint8_t *start = to, *end = to + n;
    for (;;) {
        size_t before = 0, len = 0;
        while (at + LAST_ONES < n) {
            uint32_t *last = seen + (four_at(from + at) * 2654435761u >> 19);
            before = *last, *last = (uint32_t)at;
            if (before < at && at - before < 65536 && four_at(from + before) == four_at(from + at)) {
                len = SHORTEST_MATCH;
                while (at + len + 5 < n && from[at + len] == from[before + len]) len++;
                break;
            }
            /* Where nothing repeats, it goes on faster. */
            at += 1 + (misses++ >> 6);
        }
        misses = 0;
        size_t plain = (len ? at : n) - done;
        if (to + plain + plain / 255 + len / 255 + 8 > end) return 0;
        uint8_t *token = to++;
        *token = (uint8_t)(min_of(plain, 15) << 4 | min_of(len ? len - SHORTEST_MATCH : 0, 15));
        if (plain >= 15) to = put_length(to, plain - 15);
        memcpy(to, from + done, plain);
        to += plain;
        if (!len) return (size_t)(to - start);
        *to++ = (uint8_t)(at - before), *to++ = (uint8_t)((at - before) >> 8);
        if (len - SHORTEST_MATCH >= 15) to = put_length(to, len - SHORTEST_MATCH - 15);
        done = at += len;
    }
}

static bool get_length(const uint8_t **from, const uint8_t *end, size_t *n) {
    if (*n < 15) return true;
    for (uint8_t more = 255; more == 255; *n += more) {
        if (*from == end) return false;
        more = *(*from)++;
    }
    return true;
}

/* Whether it was exactly so much. */
static bool unpack(const uint8_t *from, size_t n, uint8_t *to, size_t many) {
    const uint8_t *end = from + n, *start = to, *full = to + many;
    while (from < end) {
        uint8_t token = *from++;
        size_t plain = token >> 4, len = token & 15;
        if (!get_length(&from, end, &plain) || plain > (size_t)(end - from) || plain > (size_t)(full - to)) return false;
        memcpy(to, from, plain);
        to += plain, from += plain;
        if (from == end) break;
        if (end - from < 2) return false;
        size_t back = from[0] | (size_t)from[1] << 8;
        from += 2;
        if (!get_length(&from, end, &len)) return false;
        len += SHORTEST_MATCH;
        if (!back || back > (size_t)(to - start) || len > (size_t)(full - to)) return false;
        const uint8_t *was = to - back;
        if (back >= len) memcpy(to, was, len);
        else if (back == 1) memset(to, *was, len);
        else for (size_t i = 0; i < len; i++) to[i] = was[i];
        to += len;
    }
    return to == full;
}

/* ---- The file ---- */

/* How everything was last read, and until when all that changed is in the list, in seconds since 1970. */
typedef struct {
    int64_t read, seen;
    uint64_t unread;
    /* What the options were. With others, it is another list. */
    uint64_t options;
    uint32_t left_out;
    /* The number of the root, as another disk may be there the next time. */
    uint32_t root;
    /* All that a Mac noted until then is in the list. */
    moment noted;
} about;

typedef struct {
    char what[8];
    uint32_t n, names, bigs, linked;
    uint64_t text;
    about about;
    /* Of the sizes of the blocks, and of all this. */
    uint64_t blocks_hash, hash;
} header;

typedef struct {
    uint32_t packed, hash;
} block;

static const char WHAT[8] = "FINDER5";

/* What is saved, one after the other. Numbers are split up into all their first bytes, all their second ones and so on,
 * and if they are much like the one before, only how much they differ is kept. */
enum { COLUMNS = 10 };
typedef struct {
    struct {
        void *at;
        size_t bytes;
        /* How large a number is, and from one to the next of this column. */
        uint8_t size, apart;
        bool differ;
    } all[COLUMNS];
    size_t first[COLUMNS + 1];
} columns;

static columns columns_of(list *l, uint32_t n, uint32_t bigs, size_t text, uint32_t linked_n) {
    columns c = {.all = {{l->text, text, 1, 1, false},
                         {l->spots, n * sizeof(spot), 4, 8, true},
                         {(char *)l->spots + 4, n * sizeof(spot), 4, 8, true},
                         {l->kinds, n, 1, 1, false},
                         {l->sizes, n * 4ull, 4, 4, false},
                         {l->times, n * 4ull, 4, 4, true},
                         {l->holes, n * 4ull, 4, 4, false},
                         {l->big, bigs * 8ull, 1, 1, false},
                         {l->unread, n / 8 + 1, 1, 1, false},
                         {l->linked, linked_n * sizeof(linked), 1, 1, false}}};
    for (int i = 0; i < COLUMNS; i++) {
        size_t each = (size_t)BLOCK / c.all[i].size * c.all[i].apart;
        c.first[i + 1] = c.first[i] + (c.all[i].bytes + each - 1) / each;
    }
    return c;
}

/* Which part of which column a block is, and how many numbers. */
static uint8_t *place_of(const columns *c, size_t block, int *column, size_t *many) {
    int i = 0;
    while (c->first[i + 1] <= block) i++;
    size_t most = BLOCK / c->all[i].size, from = (block - c->first[i]) * most;
    *column = i, *many = min_of(c->all[i].bytes / c->all[i].apart - from, most);
    return (uint8_t *)c->all[i].at + from * c->all[i].apart;
}

typedef struct {
    columns c;
    int file;
    block *blocks;
    off_t *from;
    uint8_t **packed;
    size_t done;
    atomic_bool wrong;
} blocks_work;

static void pack_block(void *of, size_t i) {
    blocks_work *w = of;
    int column;
    size_t many;
    const uint8_t *from = place_of(&w->c, w->done + i, &column, &many);
    size_t size = w->c.all[column].size, apart = w->c.all[column].apart, bytes = many * size;
    uint8_t *split = pages(2 * BLOCK);
    if (size == 4) {
        for (size_t k = 0, last = 0; k < many; k++) {
            uint32_t it = four_at(from + k * apart), put = it - (uint32_t)last;
            if (w->c.all[column].differ) last = it;
            for (int b = 0; b < 4; b++) split[many * (size_t)b + k] = (uint8_t)(put >> 8 * b);
        }
        from = split;
    }
    size_t packed = pack(from, bytes, split + BLOCK);
    if (packed) from = split + BLOCK;
    else packed = bytes;
    w->packed[i] = memcpy(must(malloc(packed)), from, packed);
    w->blocks[w->done + i] = (block){(uint32_t)packed, (uint32_t)hash_of(from, packed)};
    munmap(split, 2 * BLOCK);
}

static void unpack_block(void *of, size_t i) {
    blocks_work *w = of;
    int column;
    size_t many;
    uint8_t *to = place_of(&w->c, i, &column, &many);
    size_t size = w->c.all[column].size, apart = w->c.all[column].apart, bytes = many * size, n = w->blocks[i].packed;
    if (n > bytes || atomic_load(&w->wrong)) {
        atomic_store(&w->wrong, true);
        return;
    }
    uint8_t *room = pages(2 * BLOCK), *split = size == 4 ? room + BLOCK : to;
    bool fine = pread(w->file, room, n, w->from[i]) == (ssize_t)n && (uint32_t)hash_of(room, n) == w->blocks[i].hash;
    if (fine && n == bytes) memcpy(split, room, n);
    else fine = fine && unpack(room, n, split, bytes);
    if (fine && size == 4) {
        uint32_t last = 0;
        for (size_t k = 0; k < many; k++) {
            uint32_t it = 0;
            for (int b = 0; b < 4; b++) it |= (uint32_t)split[many * (size_t)b + k] << 8 * b;
            it += last;
            if (w->c.all[column].differ) last = it;
            if (it) memcpy(to + k * apart, &it, 4); /* there are zeros already, and what isn't written takes no memory */
        }
    }
    if (!fine) atomic_store(&w->wrong, true);
    munmap(room, 2 * BLOCK);
}

static bool write_all(int file, const void *from, size_t n) {
    for (const char *at = from; n;) {
        ssize_t done = write(file, at, n);
        if (done < 0 && errno == EINTR) continue;
        if (done <= 0) return false;
        at += done, n -= (size_t)done;
    }
    return true;
}

/* A new file that nobody else can read, which takes the place of the old one when it is done. -1 also if another finder is
 * just writing one: its list is as good. */
static int half_of(const char *path, char half[], size_t room) {
    if (snprintf(half, room, "%s.new", path) >= (int)room) return -1;
    int file = open(half, O_WRONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (file < 0) return -1;
    struct stat mine, there;
    /* The other one may have finished in between, and then this is the file that everybody loads. */
    bool is_ours = !(flock(file, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK) && !fstat(file, &mine) && !lstat(half, &there) &&
                   mine.st_dev == there.st_dev && mine.st_ino == there.st_ino && !fchmod(file, 0600) && !ftruncate(file, 0);
    if (!is_ours) close(file);
    return is_ours ? file : -1;
}
/* It is ours until it is closed. */
static bool finish(int file, const char *path, const char *half, bool fine) {
    fine = fine && !rename(half, path);
    if (!fine) unlink(half);
    return !close(file) && fine;
}

static bool save(list *l, const char *path, about about) {
    list *living_ones = atomic_load(&l->gone_n) ? without_gone(l) : NULL;
    if (living_ones) l = living_ones;
    header h = {.n = l->n, .names = l->names, .bigs = l->bigs, .text = l->first[l->names], .linked = l->linked_n, .about = about};
    memcpy(h.what, WHAT, sizeof h.what);
    blocks_work w = {.c = columns_of(l, h.n, h.bigs, h.text, h.linked)};
    size_t count = w.c.first[COLUMNS], bytes = count * sizeof(block);
    enum { AT_ONCE = 64 };
    uint8_t *packed[AT_ONCE];
    char half[4096];
    int file = half_of(path, half, sizeof half);
    bool fine = file >= 0;
    if (fine) {
        w.blocks = must(calloc(count + 1, sizeof(block))), w.packed = packed;
        fine = lseek(file, (off_t)(sizeof h + bytes), SEEK_SET) >= 0;
        for (; w.done < count; w.done += AT_ONCE) {
            size_t some = min_of(count - w.done, AT_ONCE);
            share(some, 6, pack_block, &w);
            for (size_t i = 0; i < some; i++) {
                fine = fine && write_all(file, packed[i], w.blocks[w.done + i].packed);
                free(packed[i]);
            }
        }
        h.blocks_hash = hash_of(w.blocks, bytes), h.hash = hash_of(&h, offsetof(header, hash));
        fine = fine && !lseek(file, 0, SEEK_SET) && write_all(file, &h, sizeof h) && write_all(file, w.blocks, bytes);
        fine = finish(file, path, half, fine);
        free(w.blocks);
    }
    let_go_of_list(living_ones);
    return fine;
}

/* No disk has names that are any longer. */
enum { LONGEST_NAME_SAVED = 1 << 10 };

/* What a path is made of, and nothing that leads out of its folder. */
static bool is_name(str name) {
    bool dots = name.n < 3 && !memcmp(name.at, "..", name.n);
    return name.n && name.n < LONGEST_NAME_SAVED && !dots && !memchr(name.at, '/', name.n);
}

/* Whether everything in it leads to something that is there and below this folder, whoever wrote it. */
static bool is_sound(list *l, const header *h, str root) {
    size_t at = 0;
    if (h->text && l->text[h->text - 1]) return false;
    get_ready(l, FIRST, (h->names + 1ull) * 4);
    for (uint32_t i = 0; i < h->names; i++) {
        if (at >= h->text) return false;
        size_t n = strlen(l->text + at);
        if (!is_name((str){l->text + at, n})) return false;
        at += n + 1;
        l->first[i + 1] = (uint32_t)at;
    }
    if (at != h->text) return false;
    arena a = {0};
    uint32_t *len = TAKE(&a, uint32_t, h->n), up = NONE, way = 0;
    bool fine = true;
    for (uint32_t id = 0; id < h->n && fine; id++) {
        uint32_t folder = l->spots[id].folder, size = l->sizes[id], time = l->times[id], none = l->holes[id];
        if ((folder != NONE && (folder >= id || l->kinds[folder] != FOLDER)) || l->spots[id].name >= h->names || l->kinds[id] > OTHER ||
            (size >= BIG && size - BIG >= h->bigs) || (time >= BIG && time - BIG >= h->bigs) ||
            (none >= BIG && none - BIG >= h->bigs) || (none && (l->kinds[id] != PLAIN_FILE || holes(l, id) > noted_size(l, id)))) {
            fine = false;
            break;
        }
        uint32_t name = l->spots[id].name;
        len[id] = (folder == NONE ? 0 : len[folder]) + l->first[name + 1] - l->first[name];
        fine = len[id] < LONGEST_PATH;
        /* First comes the way to the folder that is searched, and then only what is in it. */
        while (way < root.n && root.at[way] == '/') way++;
        if (way == root.n) {
            fine = fine && (up == NONE || (folder != NONE && folder >= up));
            continue;
        }
        size_t n = 0;
        while (way + n < root.n && root.at[way + n] != '/') n++;
        fine = fine && folder == up && l->kinds[id] == FOLDER && same((str){root.at + way, n}, (str){l->text + l->first[name], strlen(l->text + l->first[name])});
        up = id, way += (uint32_t)n;
    }
    drop(&a);
    for (uint32_t i = 0; i < h->linked && fine; i++) fine = l->linked[i].id < h->n && l->kinds[l->linked[i].id] == PLAIN_FILE;
    return fine && way == root.n;
}

/* NULL if there is none that is any good. */
static list *load(const char *path, uint64_t options, str root, about *about) {
    int file = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (file < 0) return NULL;
    header h;
    struct stat is;
    list *l = NULL;
    blocks_work w = {.file = file};
    if (fstat(file, &is) || !S_ISREG(is.st_mode) || pread(file, &h, sizeof h, 0) != sizeof h || memcmp(h.what, WHAT, sizeof WHAT) ||
        h.hash != hash_of(&h, offsetof(header, hash)) || h.about.options != options || h.n > MOST_THINGS ||
        !h.n || h.names > h.n || h.names >= MOST_THINGS || h.bigs > MOST_BIG || h.linked > h.n || h.text > min_of(h.names * (uint64_t)LONGEST_NAME_SAVED, ROOM[TEXT] - 1))
        goto done;
    l = new_list();
    w.c = columns_of(l, h.n, h.bigs, h.text, h.linked);
    size_t count = w.c.first[COLUMNS], bytes = count * sizeof(block);
    off_t at = (off_t)(sizeof h + bytes);
    if (at > is.st_size) goto wrong;
    w.blocks = must(malloc(bytes + 1)), w.from = must(malloc(count * sizeof(off_t) + 1));
    if (pread(file, w.blocks, bytes, sizeof h) != (ssize_t)bytes || hash_of(w.blocks, bytes) != h.blocks_hash) goto wrong;
    for (size_t i = 0; i < count; i++) w.from[i] = at, at += w.blocks[i].packed;
    if (at != is.st_size) goto wrong;
    get_ready(l, SPOTS, h.n * sizeof(spot)), get_ready(l, KINDS, h.n), get_ready(l, SIZES, h.n * 4ull);
    get_ready(l, TIMES, h.n * 4ull), get_ready(l, HOLES, h.n * 4ull), get_ready(l, GONE, (h.n / 64 + 1) * 8ull), get_ready(l, BIGS, h.bigs * 8ull);
    get_ready(l, TEXT, h.text + 1), get_ready(l, UNREAD, (h.n / 64 + 1) * 8ull), get_ready(l, LINKED, h.linked * sizeof(linked));
    share(count, 64, unpack_block, &w);
    if (atomic_load(&w.wrong) || !is_sound(l, &h, root)) goto wrong;
    atomic_store(&l->names, h.names), atomic_store(&l->n, h.n);
    l->bigs = h.bigs, l->linked_n = h.linked;
    *about = h.about;
    goto done;
wrong:
    let_go_of_list(l);
    l = NULL;
done:
    free(w.blocks), free(w.from);
    close(file);
    return l;
}

#endif
