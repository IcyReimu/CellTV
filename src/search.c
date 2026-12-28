/* Finding names in the lists while ignoring case, accents and punctuation. GPL-3.0-or-later. */
#include <string.h>
#include "celltv.h"

/* U+00C0 to U+017F without their accents; space: leave it out */
static const char plain[] =
    "aaaaaaaceeeeiiiidnooooo ouuuuytsaaaaaaaceeeeiiiidnooooo ouuuuyty"
    "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkklllllll"
    "lllnnnnnnnnnoooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";

/* Small letters and digits stay, accents go, and signs that people leave out become spaces. */
static void simplify(const char *s, char *o, size_t n)
{
    const unsigned char *p = (const unsigned char *)s; size_t k = 0;
    while (*p && k + 4 < n) {
        unsigned c = *p++;
        if (c < 0x80) { o[k++] = c >= 'A' && c <= 'Z' ? c + 32 : (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '&' ? c : ' '; continue; }
        if (c >= 0xC3 && c <= 0xC5 && (*p & 0xC0) == 0x80) { char a = plain[((c & 31) << 6 | (*p++ & 63)) - 0xC0]; if (a != ' ') o[k++] = a; continue; }
        /* capitals of Greek and Cyrillic */
        if ((c == 0xCE || c == 0xD0) && (*p & 0xC0) == 0x80) {
            unsigned u = (c & 31) << 6 | (*p++ & 63);
            if ((u >= 0x391 && u <= 0x3A9) || (u >= 0x410 && u <= 0x42F)) u += 32; else if (u >= 0x400 && u <= 0x40F) u += 80;
            o[k++] = 0xC0 | u >> 6; o[k++] = 0x80 | (u & 63); continue;
        }
        o[k++] = c;
        while ((*p & 0xC0) == 0x80 && k + 4 < n) o[k++] = *p++;
    }
    o[k] = 0;
}

/* Prepares what was typed; returns 0 if there is nothing to look for. */
int search_begin(Search *q, const char *text)
{
    char *s = q->text; size_t i = 0, n;
    simplify(text, q->text, sizeof q->text); q->n = 0;
    while (q->n < SEARCH_WORDS) {
        while (s[i] == ' ') i++;
        n = strcspn(s + i, " ");
        if (!n) break;
        q->word[q->n++] = s + i; i += n;
        if (!s[i]) break;
        s[i++] = 0;
    }
    return q->n;
}

/* 0: no. 1: all the words are in it. 2: and it begins with the first one. */
int search_match(const Search *q, const char *name)
{
    char b[256]; const char *s = b; int i;
    simplify(name, b, sizeof b);
    for (i = 0; i < q->n; i++) if (!strstr(b, q->word[i])) return 0;
    while (*s == ' ') s++;
    return strncmp(s, q->word[0], strlen(q->word[0])) ? 1 : 2;
}
