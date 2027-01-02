/* finder.h: finds files by name and path, as they are typed.
 *
 * Every path on the computer is kept in one list. It is read in full the first time, saved, and from then on only what
 * changed is looked up. It is in memory while someone searches and for a short while after. When nobody does, the
 * library uses no processor time and next to no memory.
 *
 *     finder *f = finder_new(&(finder_options){ .store = "/Users/me/Library/Caches/my.app/finder" });
 *     finder_begin(f);                                       the search field opens
 *     finder_results *r = finder_search(f, "report pdf", NULL, 200);
 *     size_t n;
 *     const finder_hit *hit = finder_results_hits(r, &n);
 *     for (size_t i = 0; i < n; i++) puts(hit[i].path);
 *     finder_results_free(r);
 *     finder_end(f);                                         the search field closes
 *     finder_free(f);
 *
 * All functions may be called from any thread, also at the same time, except finder_free: nothing else may use a
 * `finder` during or after that. NULL is fine wherever a pointer is taken, and does nothing. All text is UTF-8, and paths
 * are whatever bytes the disk has.
 *
 * None of them waits for the disk, but finder_free to finish what is being written, and finder_search if `below` isn't the
 * path of a folder as the list has it. A search takes well under a millisecond, and on a computer with millions of files
 * up to a few tenths of a second for the strangest things someone may paste. So for each key, search on a thread of its
 * own, and stop the search before. */

/* FileSearch 1.4.2. MIT licence, see LICENSE. */

#ifndef FINDER_H
#define FINDER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct finder finder;
typedef struct finder_results finder_results;

/* Folders in the home folder that macOS asks its user about before an app may read them. */
enum { FINDER_DESKTOP = 1, FINDER_DOCUMENTS = 2, FINDER_DOWNLOADS = 4 };

/* All zeros is fine. The library keeps copies of the text. */
typedef struct {
    /* A folder for the list, which is made if it isn't there. Each finder needs its own. NULL: nothing is saved, and
     * everything is read again after each pause. */
    const char *store;
    /* Search only what is in this folder, a path from / on. NULL: the whole computer, without other disks and shares. */
    const char *root;
    /* Folders to leave out, with all that is in them. Paths from / on. */
    const char *const *skip;
    size_t skip_count;
    /* Which of FINDER_DESKTOP and the others may be read. Those that aren't named here are left out, so that a search
     * never makes macOS ask. Not needed for an app with Full Disk Access. */
    uint32_t allowed;
    /* How long the list stays in memory after the last search. 0: a minute. */
    uint32_t hold_seconds;
    /* There is something new, or the state is another one: search again, and ask for the status. Called from a thread of
     * the library, so don't stay long, and don't call finder_free in there. */
    void (*changed)(void *context);
    void *context;
} finder_options;

/* NULL if there is no memory for it, or a path doesn't start with /. */
finder *finder_new(const finder_options *options);
/* Waits for what is being read or written to end. */
void finder_free(finder *f);

/* The search field opens: the list is loaded and kept up to date until finder_end is called as often. What is new, gone
 * or renamed is there about two seconds after someone types. */
void finder_begin(finder *f);
void finder_end(finder *f);

/* The user was asked about these folders and said yes. They are read, too, and nothing else is read again for that. The
 * saved list serves whatever is allowed: what is in a folder that isn't, the next time, is forgotten. */
void finder_allow(finder *f, uint32_t folders);

/* The user opened this. What is used is put first. */
void finder_opened(finder *f, const char *path);

/* Forgets what was opened so far. The disk has forgotten it, too, when this returns, so it may take a moment. False if that
 * didn't work. */
bool finder_forget_opened(finder *f);

/* The app itself just changed something in this folder. A search has it at once, instead of a few seconds later. */
void finder_touched(finder *f, const char *folder);

enum { FINDER_ANY = 0, FINDER_FOLDER = 1, FINDER_FILE = 2, FINDER_LINK = 3, FINDER_OTHER = 4 };

/* What to leave out, whatever is typed. All zeros leaves out nothing. */
typedef struct {
    /* Only what is somewhere below this folder. A word that is in the name of this folder, or of one above it, finds nothing
     * by that. With folders typed before it, as in "src/main", those may be anywhere. */
    const char *below;
    /* At least this many bytes. */
    uint64_t min_size;
    /* Not changed since then, in seconds since 1970. */
    int64_t unchanged_since;
    int32_t kind;
    /* Once finder_stop was called with this, the search ends, and what it returns is of no use. It starts as 0, and has to
     * be there until the search is done. NULL: it can't be stopped. */
    const int32_t *stop;
    /* Smaller than this many bytes, and then only files. 0: of any size. */
    uint64_t smaller_than;
    /* Changed since then, in seconds since 1970. With `unchanged_since` too, it is what changed between the two. */
    int64_t changed_since;
    /* Not 0: only what is right in `below`, and nothing further down. */
    int32_t directly;
    /* Not 0: not what programs keep for themselves, as what is inside of an app, in a Library, in the folders of the system,
     * or among dependencies and caches. All that comes last anyway. A search still finds it if there is nothing else, and if
     * `below` is such a folder, this means nothing. */
    int32_t no_programs;
    /* Not 0: only what is about as likely to be meant as the likeliest, for a list that is short because it knows. */
    int32_t likely;
    /* Not 0: not what is hidden, or in something hidden, further down than `below`. */
    int32_t no_hidden;
} finder_filter;

/* Whether what is in this folder is something that programs keep for themselves, see `no_programs`. The path alone says so. */
bool finder_is_programs(const char *folder);

/* Nobody needs that search any more. From any thread. */
void finder_stop(int32_t *stop);

/* Some bytes of a path. */
typedef struct {
    size_t start;
    size_t end;
} finder_range;

typedef struct {
    /* In full, with a zero at the end, and without links on the way: a Mac has what is in /tmp in /private/tmp. */
    const char *path;
    size_t path_len;
    /* Where in the path the name starts. */
    size_t name_start;
    /* What to highlight in the path. */
    const finder_range *marks;
    size_t mark_count;
    /* 0 for folders, but in finder_list. Of the first 50 it is looked up again after a search, and `changed` is called if it is another one. */
    uint64_t size;
    /* In seconds since 1970. */
    int64_t modified;
    int32_t kind;
} finder_hit;

/* The best ones for what was typed, best first, and no more than `most`. Words can be in any order, incomplete, or have
 * a wrong, missing or extra letter. 'word is taken as it is, ^word is at the start, word$ at the end, !word is not in
 * there, a | between two means either, and ~/ is the home folder. With nothing typed there are none, and of more than 24
 * words the first ones count.
 *
 * Never waits: until the list is loaded, there are none, and `changed` is called when there are. Never NULL, unless `f`
 * is. The results stay as they are until they are freed, whatever happens to the finder. */
finder_results *finder_search(finder *f, const char *typed, const finder_filter *filter, size_t most);
const finder_hit *finder_results_hits(const finder_results *r, size_t *count);
/* Whether there were others, or may be: a search for very much ends before it has looked everywhere. */
bool finder_results_more(const finder_results *r);
/* Whether nothing has all of the words that were typed, so these are what has all but one. An app may say so, or look for
 * the words somewhere else first. */
bool finder_results_partial(const finder_results *r);
void finder_results_free(finder_results *r);

/* How much is in a folder, with all that is further down in it.
 *
 * `size` is the length of the files, as it is shown next to each of them. `room` leaves out what of that isn't on the disk:
 * empty stretches, as in the image of a disk, what the disk packs, and what a Mac only has in the cloud. So it is never
 * more than `size`, and a map of a disk should go by it. It doesn't count that most files take up a little more than their
 * length, and clones, which share their room, count in full each. A file with several names (hard
 * links) counts once in every folder that has any of them. So what is in two folders may be more than what is in the one
 * around them. For the files in a list it is different: there only one of those names has the room, and the others have
 * none, so the room of all files adds up to what they take on the disk. Links count as nothing, and what they lead to only where it is. What was left out with `skip` isn't in
 * there, nor is the trash. */
typedef struct {
    /* In bytes. */
    uint64_t size;
    uint64_t room;
    uint64_t files;
    /* Not 0: there is more, or may be. Something in there may not be read, is on another disk, or wasn't read yet. */
    int32_t incomplete;
} finder_total;

/* Whether it is known, and then how much is in this folder. Never waits: until the list is loaded nothing is known, and
 * `changed` is called when there is.
 *
 * For a minute after an app last asked (`hold_seconds`), and as long as finder_end wasn't called, it is right within three
 * seconds of a change on the disk, and `changed` is called. Then it is looked for less and less often, as for a search.
 * After finder_touched it is right at once.
 *
 * Linux doesn't tell when a file is written to in place, only when one is added, renamed or removed. It is noticed for the
 * thousand files that changed last, which has most of those that someone works on. For any other one, call finder_touched
 * with the folder it is in, or else it is noticed when everything is looked at again, after six hours. The same goes for
 * another disk that is attached inside of a folder. A Mac tells of a file once it is closed.
 *
 * With millions of files it takes longer to look for changes, and so that this never takes more than a twentieth of the
 * time, they are looked for less often. */
bool finder_total_of(finder *f, const char *folder, finder_total *total);

enum { FINDER_BIGGEST = 1, FINDER_NEWEST = 2 };

/* The biggest or the most recently changed ones of all that `filter` allows, without anything typed, and no more than
 * `most`. As in finder_search, `kind` says whether that is files or folders, and with neither it is both. Those that are
 * alike come by name.
 *
 * Here folders are as large as all that is in them: in `size` of a hit, in what `min_size` and `smaller_than` leave out,
 * and in the order. A folder changes when something is added to it, renamed or taken out, but not when that happens
 * further down. A file with several names is there with each of them.
 *
 * For what a file manager shows of a folder: `.below` that folder, `.directly` 1, and SIZE_MAX for `most`. It is kept up to
 * date in the same way as finder_total_of says, and like a search it never waits. */
finder_results *finder_list(finder *f, int32_t order, const finder_filter *filter, size_t most);
/* One for each hit of finder_list, in the same order. A file has itself as its total. NULL for those of finder_search. */
const finder_total *finder_results_totals(const finder_results *r);

typedef struct finder_duplicates finder_duplicates;

typedef struct {
    /* Of each one, in bytes. */
    uint64_t size;
    size_t count;
    /* In order. */
    const char *const *paths;
    /* At least this goes free, in bytes, when all but one of them are deleted, whichever stays. */
    uint64_t room;
} finder_group;

/* Looks for files that are the same to the last byte, among those `filter` allows. The groups that would free the most room
 * come first.
 *
 * Unlike all else here this reads files, all of those that may be the same, and only comes back when it is done: call it
 * on a thread of its own. It only reads, on several threads, and only while it runs. `progress` may be NULL. It is
 * called ten times a second at most, from any thread, but never from two at once. `done` never goes back, and is `all` at
 * the end. To stop it at once, call finder_stop with the filter's `stop`, also from in there.
 *
 * A copy of a file on a Mac is mostly a clone: it takes no room of its own until one of the two is written to. Clones are
 * the same files here, too, but `room` doesn't count what they share, as deleting one frees nothing. Nor does it count a
 * file that has other names. macOS tells of clones on its own disks (APFS), and of what is kept by a snapshot of Time
 * Machine. With some versions of it, what only goes free with the last one of several clones isn't known, and not counted.
 * On Linux nothing is known of clones (btrfs, XFS), and `room` is as if there were none.
 *
 * Names of one and the same file (hard links) are no duplicates, and only the first of them is told. Left out are files
 * that change while this goes on, that may not be read, and those a Mac only has in the cloud, which are never fetched:
 * macOS is told not to on each thread that reads.
 * Empty files are all the same: `min_size` 1 leaves them out. It is about the files that are in the list, so wait for
 * FINDER_READY. NULL if it was stopped, or nothing is loaded. */
finder_duplicates *finder_find_duplicates(finder *f, const finder_filter *filter,
                                          void (*progress)(void *context, uint64_t done, uint64_t all), void *context);
const finder_group *finder_duplicates_groups(const finder_duplicates *d, size_t *count);
/* How many files were left out for one of those reasons, though others are as large. */
uint64_t finder_duplicates_skipped(const finder_duplicates *d);
void finder_duplicates_free(finder_duplicates *d);

enum {
    /* Nothing is in memory. */
    FINDER_RESTING = 0,
    /* The saved list is being loaded. */
    FINDER_LOADING = 1,
    /* Everything is read, which is only needed the first time and now and then. What was found so far can be searched. */
    FINDER_READING = 2,
    FINDER_READY = 3,
    /* There is nothing to search: `root` isn't there, or can't be read. While someone searches, it is looked for again. */
    FINDER_FAILED = 4
};

typedef struct {
    /* How many files and folders there are, so far. */
    uint64_t count;
    /* Folders that couldn't be read when everything was. */
    uint64_t unread;
    /* Which of FINDER_DESKTOP and the others were left out. */
    uint32_t left_out;
    int32_t state;
} finder_status;

void finder_get_status(const finder *f, finder_status *status);

#ifdef __cplusplus
}
#endif

#endif
