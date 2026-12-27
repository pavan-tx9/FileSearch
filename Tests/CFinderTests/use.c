/* How much memory and processor time it takes while someone searches, while totals are shown, and once nobody does. The
 * first argument is the folder to look at. It only reads, and says no names. */
#include "finder.h"
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#ifdef __APPLE__
#include <mach/mach.h>
#endif

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}
static void nap(double s) { nanosleep(&(struct timespec){(time_t)s, (long)((s - (double)(time_t)s) * 1e9)}, NULL); }
static double seconds(struct timeval t) { return (double)t.tv_sec + (double)t.tv_usec / 1e6; }
static double worked(void) {
    struct rusage all;
    getrusage(RUSAGE_SELF, &all);
    return seconds(all.ru_utime) + seconds(all.ru_stime);
}
/* As Activity Monitor has it. */
static double memory(void) {
    double all = 0;
#ifdef __APPLE__
    task_vm_info_data_t is;
    mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
    if (!task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&is, &n)) all = (double)is.phys_footprint / (1 << 20);
#else
    char line[256];
    double some;
    FILE *f = fopen("/proc/self/status", "r");
    while (f && fgets(line, sizeof line, f))
        if (sscanf(line, "RssAnon: %lf", &some) == 1) all = some / 1024;
    if (f) fclose(f);
#endif
    return all;
}

enum { NOTHING, SEARCHES, TOTALS };
static void look(finder *f, const char *root, const char *what, int use, int for_seconds) {
    finder_total total = {0};
    double took = worked(), start = now(), asked = 0;
    for (int i = 0; i < for_seconds; i++) {
        double from = now();
        if (use != NOTHING) finder_results_free(finder_search(f, "report", NULL, 100));
        if (use == TOTALS) finder_total_of(f, root, &total);
        if (use == TOTALS) finder_results_free(finder_list(f, FINDER_BIGGEST, &(finder_filter){.below = root, .directly = 1}, 1000));
        asked += now() - from, nap(1);
    }
    printf("%-36s %6.1f MB, %6.2f %% of one core, %.2f ms each time\n", what, memory(), 100 * (worked() - took) / (now() - start),
           1e3 * asked / for_seconds);
    if (use == TOTALS) printf("    %llu files%s\n", (unsigned long long)total.files, total.incomplete ? ", and some that can't be read" : "");
    fflush(stdout);
}

int main(int n, char **a) {
    const char *root = n > 1 ? a[1] : "/";
    finder *f = finder_new(&(finder_options){.root = root, .hold_seconds = 5});
    finder_status s;
    double start = now();
    if (!f) return puts("no such folder"), 1;
    finder_begin(f);
    do nap(.01), finder_get_status(f, &s);
    while (s.state != FINDER_READY && now() - start < 300);
    if (s.state != FINDER_READY) return puts("not ready after five minutes"), 1;
    printf("ready after %.1f s\n", now() - start);
    look(f, root, "right after that", SEARCHES, 10);
    look(f, root, "a search each second", SEARCHES, 20);
    look(f, root, "and totals each second", TOTALS, 20);
    look(f, root, "nothing asked, the first 10 s", NOTHING, 10);
    look(f, root, "nothing asked, after that", NOTHING, 15);
    finder_end(f), nap(6);
    look(f, root, "closed", NOTHING, 10);
    finder_free(f);
}
