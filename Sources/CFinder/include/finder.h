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

/* FileSearch 1.0.0. MIT licence, see LICENSE. */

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

/* The user was asked about these folders and said yes. They are read, too. */
void finder_allow(finder *f, uint32_t folders);

/* The user opened this. What is used is put first. */
void finder_opened(finder *f, const char *path);

/* The app itself just changed something in this folder. A search has it at once, instead of a few seconds later. */
void finder_touched(finder *f, const char *folder);

enum { FINDER_ANY = 0, FINDER_FOLDER = 1, FINDER_FILE = 2, FINDER_LINK = 3, FINDER_OTHER = 4 };

/* What to leave out, whatever is typed. All zeros leaves out nothing. */
typedef struct {
    /* Only what is somewhere below this folder. */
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
} finder_filter;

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
    /* 0 for folders. Of the first 50 it is looked up again after a search, and `changed` is called if it is another one. */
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
void finder_results_free(finder_results *r);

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
