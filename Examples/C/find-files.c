/* A search in the terminal: find-files [folder]
 *
 *     cc -O2 -ISources/CFinder/include Examples/C/find-files.c Sources/CFinder/finder.c -framework CoreServices   on a Mac
 *     cc -O2 -ISources/CFinder/include Examples/C/find-files.c Sources/CFinder/finder.c -lpthread -lm             on Linux
 */
#include "finder.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t news = PTHREAD_COND_INITIALIZER;

/* Called from a thread of the library. An app would have its main thread search again. */
static void changed(void *context) {
    (void)context;
    pthread_mutex_lock(&lock);
    pthread_cond_signal(&news);
    pthread_mutex_unlock(&lock);
}

static finder_status status_of(finder *f) {
    finder_status status;
    finder_get_status(f, &status);
    return status;
}

/* The path, with what was meant in bold. */
static void print_hit(const finder_hit *hit) {
    size_t at = 0;
    printf("  ");
    for (size_t i = 0; i < hit->mark_count; i++) {
        finder_range mark = hit->marks[i];
        printf("%.*s\033[1m%.*s\033[0m", (int)(mark.start - at), hit->path + at, (int)(mark.end - mark.start),
               hit->path + mark.start);
        at = mark.end;
    }
    printf("%s%s\n", hit->path + at, hit->kind == FINDER_FOLDER ? "/" : "");
}

int main(int n, char **arguments) {
    /* No `store`, so everything is read each time this starts. An app has one. */
    finder *f = finder_new(&(finder_options){.root = n > 1 ? arguments[1] : NULL, .changed = changed});
    if (!f) return fprintf(stderr, "The folder has to be a path from / on.\n"), 1;
    finder_begin(f);

    /* An app wouldn't wait: it searches at once, and again each time it is told of something new. */
    pthread_mutex_lock(&lock);
    while (status_of(f).state < FINDER_READY) pthread_cond_wait(&news, &lock);
    pthread_mutex_unlock(&lock);
    if (status_of(f).state == FINDER_FAILED) return fprintf(stderr, "That folder can't be read.\n"), finder_free(f), 1;
    printf("%llu files and folders. Type something, and nothing to end.\n", (unsigned long long)status_of(f).count);

    char typed[4096];
    while (fgets(typed, sizeof typed, stdin) && *typed != '\n') {
        typed[strcspn(typed, "\n")] = 0;
        finder_results *results = finder_search(f, typed, NULL, 10);
        size_t count;
        const finder_hit *hits = finder_results_hits(results, &count);
        for (size_t i = 0; i < count; i++) print_hit(hits + i);
        if (finder_results_more(results)) puts("  …");
        finder_results_free(results);
    }
    finder_end(f);
    finder_free(f);
}
