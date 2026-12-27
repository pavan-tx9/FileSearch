/* How often what somebody meant comes first: ranking HOME FILES QUESTIONS. See run.sh. */
#include "../../Sources/CFinder/finder.c"

static char *line;
static size_t room;

static bool next_line(FILE *file) {
    ssize_t n = getline(&line, &room, file);
    if (n > 0 && line[n - 1] == '\n') line[n - 1] = 0;
    return n > 0;
}

/* Each line has the number of the line of the folder it is in, or -1, what it is, its size, when it was changed, and its
 * name. The folder comes first. */
static list *files_in(const char *path) {
    FILE *file = fopen(path, "r");
    if (!file) perror(path), exit(2);
    list *l = new_list();
    while (next_line(file)) {
        char *at = line;
        long folder = strtol(at, &at, 10);
        int kind = (int)strtol(at, &at, 10);
        uint64_t size = strtoull(at, &at, 10);
        long long changed = strtoll(at, &at, 10);
        add(l, folder < 0 ? NONE : (uint32_t)folder, str_of(at + 1), (facts){kind, size, changed});
    }
    fclose(file);
    return l;
}

int main(int n, char **arguments) {
    if (n != 4) return fprintf(stderr, "ranking HOME FILES QUESTIONS\n"), 2;
    setenv("HOME", arguments[1], 1);
    list *l = files_in(arguments[2]);
    /* It is the 25th of December 2026 there. */
    view *v = new_view(l, how_many(l), 1798243200, &(openings){0});
    FILE *questions = fopen(arguments[3], "r");
    if (!questions) return perror(arguments[3]), 2;
    int all = 0, first = 0, in_five = 0, in_ten = 0;
    double took = 0;
    while (next_line(questions)) {
        arena a = {0};
        char *wanted = strchr(line, '\t');
        if (!wanted) continue;
        *wanted++ = 0;
        double from = now();
        question q;
        finds found = {0};
        effort e = {MOST_EFFORT, NULL, false};
        if (read_question(&a, line, &q)) found = search(&a, v, &q, (only){.below = NONE, .kind = -1}, 200, &e);
        show_in_order(&a, l, &found);
        took += now() - from;
        uint32_t place = 0;
        for (; place < found.n && place < 10; place++) {
            const char *path = path_of(&a, l, found.at[place].id).at + 1;
            bool is_it = false;
            for (const char *at = wanted; *at && !is_it; at += strcspn(at, "\t"), at += *at == '\t')
                is_it = strlen(path) == strcspn(at, "\t") && !strncmp(path, at, strlen(path));
            if (is_it) break;
        }
        bool there = place < found.n && place < 10;
        all++, first += there && !place, in_five += there && place < 5, in_ten += there;
        const char *instead = found.n ? path_of(&a, l, found.at[0].id).at : "nothing";
        if (!there) printf("  %-28s not in the first ten, but %s\n", line, instead);
        else if (place) printf("  %-28s at place %u, after %s\n", line, place + 1, instead);
        drop(&a);
    }
    printf("%d questions: %.1f %% first, %.1f %% in the first five, %.1f %% in the first ten. Score %.1f. %.3f ms each.\n", all,
           100. * first / all, 100. * in_five / all, 100. * in_ten / all, 100. * (first + in_five + in_ten) / 3 / all,
           1e3 * took / all);
}
