/* Letters without what makes no difference to anyone who looks for a name: case and accents. */
#ifndef FINDER_LETTERS_H
#define FINDER_LETTERS_H

#include "core.h"
#include "letters_data.h"

#define COUNT(all) (sizeof(all) / sizeof *(all))
/* The last one of some in order that starts at `c` or before. */
#define LAST_BEFORE(all, start, c, found) \
    size_t found = 0; \
    for (size_t end_ = COUNT(all), half_; end_ - found > 1;) { \
        half_ = (found + end_) / 2; \
        if ((all)[half_] start <= (c)) found = half_; \
        else end_ = half_; \
    }

/* Reads one, and how long it is. Each byte that isn't text is a U+FFFD. */
static uint32_t letter_at(const char *text, size_t left, int *len) {
    const uint8_t *b = (const uint8_t *)text;
    *len = 1;
    if (*b < 0x80) return *b;
    int n = *b >= 0xF0 ? 4 : *b >= 0xE0 ? 3 : 2;
    if (*b < 0xC2 || *b > 0xF4 || left < (size_t)n) return 0xFFFD;
    uint32_t c = *b & (0x7Fu >> n);
    for (int i = 1; i < n; i++) {
        if ((b[i] & 0xC0) != 0x80) return 0xFFFD;
        c = c << 6 | (b[i] & 0x3F);
    }
    if ((n == 3 && c < 0x800) || (n == 4 && c < 0x10000) || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) return 0xFFFD;
    return *len = n, c;
}

static int put_letter(uint32_t c, uint8_t *to) {
    if (c < 0x80) return *to = (uint8_t)c, 1;
    int n = c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    for (int i = n - 1; i; i--, c >>= 6) to[i] = 0x80 | (c & 0x3F);
    *to = (uint8_t)(0xF00 >> n | c);
    return n;
}

/* What sort of character it is, to tell where words start. LETTER is one that is neither small nor a capital. */
typedef enum { SIGN, SMALL, CAPITAL, LETTER, DIGIT } sort;

static sort sort_of(uint32_t c) {
    if (c < 0x80) return c - 'a' < 26 ? SMALL : c - 'A' < 26 ? CAPITAL : c - '0' < 10 ? DIGIT : SIGN;
    LAST_BEFORE(SORTS, >> 3, c, i);
    uint32_t of = SORTS[i] & 7;
    return of < 5 ? (sort)of : (c - (SORTS[i] >> 3) + of) & 1 ? CAPITAL : SMALL;
}

/* In "my_FileName2", at m, F, N and 2. */
static inline bool starts_word(sort before, sort it, sort after) {
    if (before == SIGN) return it != SIGN;
    if (before == DIGIT) return it != SIGN && it != DIGIT;
    return it == DIGIT || (it == CAPITAL && (before == SMALL || (before == CAPITAL && after == SMALL)));
}

/* What is left of it, and how many that is: é, É, E and an e with an accent after it, as macOS may write it, are all an e.
 * None if it is only an accent. */
static int bare(uint32_t c, uint32_t to[3]) {
    *to = c;
    if (c < 0x80) return *to += c - 'A' < 26 ? 32 : 0, 1;
    /* Those after U+0362 are small letters. */
    if ((c >= 0x300 && c <= 0x362) || c == 0x3099 || c == 0x309A) return 0;
    /* Korean syllables are made of letters by rule. */
    uint32_t korean = c - 0xAC00;
    if (korean < 19 * 21 * 28) {
        to[0] = 0x1100 + korean / (21 * 28), to[1] = 0x1161 + korean / 28 % 21, to[2] = 0x11A7 + korean % 28;
        return korean % 28 ? 3 : 2;
    }
    LAST_BEFORE(ROWS, .first, c, row);
    uint32_t at = c - ROWS[row].first;
    if (at < ROWS[row].many && ROWS[row].is[at] != '.') return *to = ROWS[row].add + (uint8_t)ROWS[row].is[at], 1;
    LAST_BEFORE(STEPS, .first, c, i);
    at = c - STEPS[i].first;
    if (at % STEPS[i].step == 0 && at / STEPS[i].step <= STEPS[i].more) return *to = c + (uint32_t)STEPS[i].add, 1;
    LAST_BEFORE(SEVERAL, .it, c, one);
    if (SEVERAL[one].it != c) return 1;
    memcpy(to, SEVERAL[one].are, sizeof SEVERAL[one].are);
    return to[2] ? 3 : 2;
}

#endif
