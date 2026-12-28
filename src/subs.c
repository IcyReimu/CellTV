/* Subtitles: takes the text out of what the file holds, and knows which lines belong on the screen now.
 * GPL-3.0-or-later. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "celltv.h"

#define MOST 1500                      /* lines that are kept, of all languages together */
#define ONE  1000                      /* bytes of a single one */
typedef struct { int64_t from, to; char *text; int track, open; } Cue;       /* open: nobody said when it ends */
static struct { Mutex *m; Cue c[MOST]; int n, gen; int64_t now; } S;

void subs_init(void) { S.m = mutex_new(); }

static void drop(int i) { free(S.c[i].text); memmove(S.c + i, S.c + i + 1, (--S.n - i) * sizeof *S.c); }
void subs_clear(void)
{
    mutex_lock(S.m);
    while (S.n) free(S.c[--S.n].text);
    S.gen++; S.now = INT64_MIN;
    mutex_unlock(S.m);
}

/* ---- the text ---- */
static int utf8_ok(const char *s)
{
    const unsigned char *p = (const unsigned char *)s; int n;
    while (*p) {
        n = *p < 0x80 ? 0 : *p >= 0xC2 && *p < 0xE0 ? 1 : (*p & 0xF0) == 0xE0 ? 2 : *p >= 0xF0 && *p < 0xF5 ? 3 : -1;
        if (n < 0) return 0;
        for (p++; n--; p++) if ((*p & 0xC0) != 0x80) return 0;
    }
    return 1;
}

/* Tags such as <i>, {\an8} and &amp; go; what is left are lines without anything around them. Returns its length. */
static int clean(int kind, const char *s, char *o, int size)
{
    static const struct { const char *name, *is; } sign[] = { { "&amp;", "&" }, { "&lt;", "<" }, { "&gt;", ">" }, { "&nbsp;", " " }, { "&quot;", "\"" }, { "&#39;", "'" }, { "&lrm;", "" }, { "&rlm;", "" } };
    int k = 0, i;
    if (kind == SUB_ASS) {             /* eight fields come before the text */
        for (i = 0; i < 8; i++) { s = strchr(s, ','); if (!s) return 0; s++; }
        /* signs that belong to a place in the picture, and drawings */
        if (strstr(s, "\\pos(") || strstr(s, "\\move(") || strstr(s, "\\p1") || strstr(s, "\\p2") || strstr(s, "\\p4")) return 0;
    }
    while (*s && k < size - 4) {
        const char *e; char c = *s;
        if (c == '{' && (s[1] == '\\' || kind == SUB_ASS) && (e = strchr(s, '}'))) { s = e + 1; continue; }
        if (c == '<' && (s[1] == '/' || (s[1] >= 'a' && s[1] <= 'z') || (s[1] >= 'A' && s[1] <= 'Z') || (s[1] >= '0' && s[1] <= '9')) && (e = strchr(s, '>'))) { s = e + 1; continue; }
        if (c == '\\' && kind != SUB_MOV && (s[1] == 'N' || s[1] == 'n' || s[1] == 'h')) { c = s[1] == 'h' ? ' ' : '\n'; s++; }
        if (c == '&') {
            for (i = 0; i < (int)(sizeof sign / sizeof *sign) && strncmp(s, sign[i].name, strlen(sign[i].name)); i++) ;
            if (i < (int)(sizeof sign / sizeof *sign)) { if (sign[i].is[0]) o[k++] = sign[i].is[0]; s += strlen(sign[i].name); continue; }
        }
        s++;
        if (c == '\t') c = ' ';
        if ((unsigned char)c < ' ' && c != '\n') continue;
        if ((c == ' ' || c == '\n') && (!k || o[k - 1] == '\n')) continue;             /* none at the beginning of a line */
        if (c == '\n') while (k && o[k - 1] == ' ') k--;
        o[k++] = c;
    }
    while (k && (o[k - 1] == ' ' || o[k - 1] == '\n')) k--;
    while (k && *s && (o[k - 1] & 0xC0) == 0x80) k--;                                 /* cut off: not within a letter */
    if (k && *s && (unsigned char)o[k - 1] >= 0xC0) k--;
    o[k] = 0;
    return k;
}

/* What a file holds for one moment. dur: 0 if unknown. */
void subs_add(int track, int kind, const uint8_t *d, int n, int64_t from, int64_t dur)
{
    char raw[ONE * 4], wide[ONE * 4], text[ONE]; const char *s = raw; Cue *c; int i;
    if (kind == SUB_MOV) { int len = n < 2 ? 0 : d[0] << 8 | d[1]; d += 2; n = len < n - 2 ? len : n - 2; }
    if (n > 6 && (d[0] & 15) == 8 && (d[0] << 8 | d[1]) % 31 == 0) n = unzip(d, n, (uint8_t *)raw, sizeof raw - 1);       /* packed, as some files have it */
    else { if (n > (int)sizeof raw - 1) n = sizeof raw - 1; if (n > 0) memcpy(raw, d, n); }
    if (n <= 0) n = 0;
    raw[n] = 0;
    if (n > 3 && !memcmp(raw, "\xEF\xBB\xBF", 3)) s += 3;
    if (!utf8_ok(s)) {                 /* an old file: Western European letters */
        const unsigned char *p = (const unsigned char *)s; int k = 0;
        for (; *p && k < (int)sizeof wide - 3; p++) if (*p < 0x80) wide[k++] = *p; else { wide[k++] = 0xC0 | *p >> 6; wide[k++] = 0x80 | (*p & 63); }
        wide[k] = 0; s = wide;
    }
    n = clean(kind, s, text, sizeof text);
    mutex_lock(S.m);
    for (i = S.n - 1; i >= 0; i--) if (S.c[i].track == track && S.c[i].open) { if (S.c[i].to > from && from > S.c[i].from) S.c[i].to = from; break; }
    if (n) {
        if (S.n == MOST) for (i = S.n - 1; i >= 0; i--) if (S.c[i].to < S.now) drop(i);
        if (S.n == MOST) drop(0);
        c = &S.c[S.n];
        if ((c->text = strdup(text))) { c->from = from; c->open = dur <= 0; c->to = from + (dur > 0 ? dur : 5000000); c->track = track; S.n++; }
    }
    S.gen++;
    mutex_unlock(S.m);
}

/* What belongs on the screen, "" for nothing. Returns 1 if that has changed since the last call. */
int subs_at(int track, int64_t t, const char **text)
{
    static char shown[ONE * 2], next[ONE * 2]; static int track_was = -1, gen_was = -1; static int64_t from, to; int i, k = 0;
    *text = shown;
    if (track < 0) { track_was = -1; if (!shown[0]) return 0; shown[0] = 0; return 1; }
    mutex_lock(S.m);
    S.now = t;
    if (track == track_was && S.gen == gen_was && t >= from && t < to) { mutex_unlock(S.m); return 0; }       /* nearly always */
    track_was = track; gen_was = S.gen; from = t; to = INT64_MAX; next[0] = 0;
    for (i = 0; i < S.n; i++) {
        const Cue *c = &S.c[i];
        if (c->track != track || c->to <= t) continue;
        if (c->from > t) { if (c->from < to) to = c->from; continue; }
        if (c->to < to) to = c->to;
        if (strstr(next, c->text) || k + strlen(c->text) + 2 > sizeof next) continue;       /* some files write each one twice */
        k += snprintf(next + k, sizeof next - k, "%s%s", k ? "\n" : "", c->text);
    }
    mutex_unlock(S.m);
    if (!strcmp(shown, next)) return 0;
    strcpy(shown, next);
    return 1;
}

/* ---- languages ---- */
static const struct { char code[4], other[4], two[3]; const char *name; } lang[] = {
    { "eng", "", "en", "English" }, { "spa", "", "es", "Spanish" }, { "fre", "fra", "fr", "French" }, { "ger", "deu", "de", "German" }, { "ita", "", "it", "Italian" },
    { "por", "pob", "pt", "Portuguese" }, { "dut", "nld", "nl", "Dutch" }, { "dan", "", "da", "Danish" }, { "swe", "", "sv", "Swedish" }, { "nor", "nob", "no", "Norwegian" },
    { "fin", "", "fi", "Finnish" }, { "ice", "isl", "is", "Icelandic" }, { "pol", "", "pl", "Polish" }, { "cze", "ces", "cs", "Czech" }, { "slo", "slk", "sk", "Slovak" },
    { "hun", "", "hu", "Hungarian" }, { "rum", "ron", "ro", "Romanian" }, { "bul", "", "bg", "Bulgarian" }, { "gre", "ell", "el", "Greek" }, { "tur", "", "tr", "Turkish" },
    { "rus", "", "ru", "Russian" }, { "ukr", "", "uk", "Ukrainian" }, { "hrv", "scr", "hr", "Croatian" }, { "srp", "scc", "sr", "Serbian" }, { "bos", "", "bs", "Bosnian" },
    { "slv", "", "sl", "Slovenian" }, { "alb", "sqi", "sq", "Albanian" }, { "mac", "mkd", "mk", "Macedonian" }, { "est", "", "et", "Estonian" }, { "lav", "", "lv", "Latvian" },
    { "lit", "", "lt", "Lithuanian" }, { "ara", "", "ar", "Arabic" }, { "heb", "", "he", "Hebrew" }, { "per", "fas", "fa", "Persian" }, { "hin", "", "hi", "Hindi" },
    { "chi", "zho", "zh", "Chinese" }, { "jpn", "", "ja", "Japanese" }, { "kor", "", "ko", "Korean" }, { "tha", "", "th", "Thai" }, { "vie", "", "vi", "Vietnamese" },
    { "ind", "", "id", "Indonesian" }, { "may", "msa", "ms", "Malay" }, { "cat", "", "ca", "Catalan" } };
static int find_lang(const char *c)
{
    int i, n = strcspn(c, "-_");
    for (i = 0; i < (int)(sizeof lang / sizeof *lang); i++)
        if (n == 3 ? !strncasecmp(c, lang[i].code, 3) || !strncasecmp(c, lang[i].other, 3) : n == 2 && !strncasecmp(c, lang[i].two, 2)) return i;
    return -1;
}
int subs_same_language(const char *a, const char *b) { int i = find_lang(a); return i >= 0 ? i == find_lang(b) : !strcasecmp(a, b); }
/* "English", or "" if the file does not say */
const char *subs_language(const char *code)
{
    int i = find_lang(code);
    return i >= 0 ? lang[i].name : !strcasecmp(code, "und") ? "" : code;
}
