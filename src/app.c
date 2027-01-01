/*
 * This file is part of CellTV, a PlayStation 3 IPTV player based on OpenTV
 * (https://github.com/opentvproject/opentv, Copyright (C) 2026 The OpenTV Contributors).
 * Licensed under the GNU General Public License v3.0 or later.
 */
/* Screens and navigation. Runs on the main thread; loading happens on a worker thread. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <math.h>
#include "celltv.h"

enum { SCR_SETUP, SCR_BROWSE, SCR_EPISODES, SCR_GUIDE, SCR_PLAY };
enum { TAB_LIVE, TAB_MOVIE, TAB_SERIES, TAB_FAV, TAB_RECENT, TAB_SETTINGS, NTABS };
static const char *tabname[NTABS] = { "Live TV", "Movies", "Series", "Favourites", "Recently viewed", "Settings" };

int app_quit;
static int scr, dirty = 1, tab, col;              /* col: 0 tabs, 1 groups, 2 items */
#define MAXLISTS 20
static Source lists[MAXLISTS]; static int nlists, cur;      /* the saved playlists, and which one is in use */
static Source src;                                /* what is in use; differs from the saved one while another way in is tried */
static Catalog cat[KIND_COUNT], eps;
static int gsel[NTABS], isel[NTABS], epsel;
static int *view, nview, cview, view_tab = -1, view_group = -1, view_gen, gen;
static char notice[320]; static int64_t notice_until;
static char account[32];                      /* see xtream_login */
static int opt_anim = 1, opt_update = 1, opt_icons = 1, opt_mini = 1, opt_next = 1;     /* settings */
static int changed;                            /* some are not saved yet: that waits until the page is left */
/* size of the whole program in percent of the screen; 0: whatever this screen needs */
int app_size_usual = 100;
static int size_w, size_h, fitting;           /* fitting: the user is adjusting it */
void app_screen_size(int *w, int *h) { *w = size_w ? size_w : app_size_usual; *h = size_h ? size_h : app_size_usual; }
float app_shape_usual = 16.f / 9;
enum { TV_AUTO, TV_16_9, TV_4_3, NTV };
static const char *const tvname[NTV] = { "auto", "16:9", "4:3" };
static int tv;
float app_shape(void) { return tv == TV_16_9 ? 16.f / 9 : tv == TV_4_3 ? 4.f / 3 : app_shape_usual; }
/* the picture: its shape on the screen, then its size in percent */
enum { PIC_ORIGINAL, PIC_FILL, PIC_STRETCH, PIC_14_9, PIC_ZOOM, PIC_WIDE, PIC_16_9, PIC_4_3, NPIC };
static const char *const picname[NPIC] = { "Original", "Fill", "Stretch", "14:9", "Zoom", "Wide", "16:9", "4:3" };
static const char *const picwhat[NPIC] = {
    "The whole picture in its own shape, with black bars if needed.",
    "Zoomed in until no black bars are left. Cuts off some edges.",
    "Pulled to fill the screen. The picture can look too wide or tall.",
    "Zoomed in a little: smaller black bars, less cut off.",
    "Zoomed in a lot, to remove black bars inside the channel.",
    "Only wider, for old shows with black bars at the sides.",
    "Always widescreen, for channels that look too narrow.",
    "Always 4:3, for channels that look too wide." };
static int bar_clear;                                   /* how see-through the bar is, in percent of the most that is allowed */
static int pic, pic_w = 100, pic_h = 100;
/* theme and accent; times in minutes after midnight */
enum { TH_DARK, TH_LIGHT, TH_TIMED, NTHEME };
static const char *const themename[NTHEME] = { "Dark", "Light", "Scheduled" };
static int theme, light_from = 7 * 60, dark_from = 19 * 60, accent;
static const struct { const char *name; uint32_t main, dim, text; } accents[] = {      /* text: on a light background */
    { "Blue", 0x7C93FF, 0x4B5DB8, 0x4B5DB8 }, { "Purple", 0xB48CFF, 0x7450BD, 0x7450BD }, { "Pink", 0xF58AC6, 0xAF4A85, 0xA83F7C }, { "Red", 0xFF7F7F, 0xB84545, 0xB03A3A },
    { "Orange", 0xFF9F5E, 0xB4602A, 0xA5521E }, { "Yellow", 0xF2C750, 0xA17A1E, 0x866308 }, { "Green", 0x72D18C, 0x38854F, 0x2C7743 }, { "Teal", 0x52D1C2, 0x2A877C, 0x1D776C } };
#define NACCENT (int)(sizeof accents / sizeof *accents)
static const uint32_t themes[2][NPAL] = {       /* background, bar, card, line, text, dim text; the accent comes in between; error */
    { 0x07080C, 0x0D0F16, 0x171A24, 0x2A2F3D, 0xE8EAF0, 0xA8AEC0, 0, 0, 0, 0xFF6B6B },
    { 0xF3F5FA, 0xFFFFFF, 0xE1E6F2, 0xC5CCDC, 0x171A24, 0x566078, 0, 0, 0, 0xC02F3A } };
static int look_light;                         /* the light theme is on now */
static uint32_t pal_from[NPAL], pal_to[NPAL]; static int64_t pal_t0;      /* the colours glide over */
static int64_t clock_s; static int clock_12, clock_mdy;      /* the console's local time */
/* the panel for picture and sound that takes the place of the bar while watching */
enum { T_SHAPE, T_WIDTH, T_HEIGHT, T_DELAY, T_VOICE, T_SUBS, T_BAR, NTUNE };      /* see tune_cells */
static char opt_voice[16];                     /* preferred language of the sound; "": none */
static char opt_subs[16];                      /* language of the subtitles; "": off, "und": any */
static int tuning, tune_sel, tune_ms, tune_dirty;
static int64_t tune_t0;
static int64_t toast_until; static float toast_v;      /* the label at the top; how far it has come in, 0..1 */
/* how loud: in percent, or in decibels, where 0 is the original and more is possible. The least is silence. */
#define DB_MIN -60
#define DB_MAX 12
static int vol = 100, vol_db, opt_db, toast_vol;        /* toast_vol: the label shows this, not the shape */
static int silent(void) { return opt_db ? vol_db <= DB_MIN : !vol; }
/* percent follow the ear, so that the steps feel even: 50% is a quarter of the voltage */
static void vol_apply(void) { player_volume(silent() ? 0 : opt_db ? powf(10, vol_db / 20.f) : vol * vol / 10000.f); }
static void vol_step(int d)
{
    if (opt_db) { vol_db += d; if (vol_db < DB_MIN) vol_db = DB_MIN; if (vol_db > DB_MAX) vol_db = DB_MAX; }
    else { vol += d * 5; if (vol < 0) vol = 0; if (vol > 100) vol = 100; }
    vol_apply();
}
/* The other way to count, at the same loudness; percent end at the original. */
static void vol_switch(void)
{
    if (opt_db) { vol = silent() ? 0 : vol_db >= 0 ? 100 : (int)(powf(10, vol_db / 40.f) * 20 + .5f) * 5; if (!vol && !silent()) vol = 5; }
    else { vol_db = vol ? (int)floorf(40 * log10f(vol / 100.f) + .5f) : DB_MIN; if (vol && vol_db <= DB_MIN) vol_db = DB_MIN + 1; }
    opt_db = !opt_db; vol_apply();
}
/* The menu's own sounds: 50% is how they were made, at 100% they are four times that. */
static int snd_vol = 50;
static void snd_apply(void) { sounds_volume(snd_vol * snd_vol / 2500.f); }
static void vol_text(char *o, size_t n) { if (silent()) snprintf(o, n, "Muted"); else if (!opt_db) snprintf(o, n, "%d%%", vol); else snprintf(o, n, vol_db ? "%+d dB" : "%d dB", vol_db); }

/* Channels, films and series that are remembered, by a stable key: "live:123" for Xtream; for playlists, whose
 * addresses may change, it holds the name. The table finds them; at: number + 1. gen changes with every change. */
typedef struct { const char *file; char **key; int n, gen; struct { unsigned hash; int at; } *tab; int tabn, tab_gen; } Keys;
static Keys fav = { "favourites.txt" };         /* in the order they were added */
static Keys recent = { "recent.txt" };          /* the last one viewed first */
#define RECENT_MAX 50                          /* of each kind */
/* What is remembered for single channels and films: a number for each key, the oldest first. */
typedef struct { const char *file; struct { char *key; int val; } *e; int n; } Notes;
static Notes resume = { "resume.txt" };         /* where to go on with films and episodes, in seconds */
static Notes delays = { "sound.txt" };          /* how much later the sound comes, in ms */
#define DELAY_MAX 3000

/* playing */
static char find[100]; static int finding, find_col, find_sel;      /* what is searched for in this section; where the user was before */
static int dead_end; static int64_t nudge_t0;  /* the last press wanted to go on where nothing is; when that was */
static int go_in;                              /* enter the section once its list is here */
static int64_t tab_t0;                         /* when it was chosen */
static int nsub;                               /* lines of subtitles on the screen */
/* The channel before this one, to go back and forth between two, and the list each was chosen from. Only what was
 * watched for a moment counts, not what one passes on the way. */
static Item last_ch; static int last_list = -1, last_tab, last_group, from_tab, from_group;
static int64_t next_at;                        /* when the next episode begins by itself, 0: it does not */
static int64_t viewed_at;                      /* when it counts as viewed; 0: not on yet, -1: done */
static Item play; static int play_kind, play_list, play_back, play_idx, stats; static int64_t last_save, play_t0;      /* play_list: the kind of list it is from */
/* the bar at the bottom while watching: goes away by itself, or at once when asked to */
#define BAR_TIME 5000000
static float bar_v;                            /* 0 = the bar is away, 1 = fully there */
static int64_t bar_until, buffering_since; static int bar_off;
static void bar_show(void) { bar_until = now_us() + BAR_TIME; bar_off = 0; }
static void bar_hide(void) { bar_until = 0; bar_off = 1; }
static int last_state = -1;
/* After an error that may pass, CellTV tries again by itself: how often it did so far, and when the next time is */
enum { RETRIES = 3 };
static int retry_n; static int64_t retry_at;
/* The mini player: a channel that goes on in a corner while the menus are used. The picture shrinks into its place,
 * and grows again before it fills the screen. It is copied over the menu by the graphics chip, which costs next to nothing. */
enum { MINI_OFF, MINI_ON, MINI_GROWS };
static int mini, mini_waits;                   /* waits: nothing comes in at the moment */
static float mini_v, mini_spot, mini_in;       /* 0 = fills the screen, 1 = is small; 0 = left, 1 = right; how far the lists have made room */
static int64_t mini_t0, mini_gone;             /* when it came, and when it was closed: then a copy of the last picture fades away */
enum { MINI_W = 288, MINI_H = 162, MINI_Y = 362, MINI_LEFT = 48, MINI_RIGHT = UI_W - 58 - 4 - MINI_W };      /* its place */
static void mini_begin(void), mini_grow(void), mini_full(void), mini_close(void);

/* work for a thread; one that is given up ends by itself, without anybody waiting for it */
enum { JOB_LOGIN = 1, JOB_LOAD, JOB_EPISODES, JOB_EPG, JOB_GUIDE, JOB_WEB };
typedef struct Job {
    struct Job *next; Thread *t; int type, kind, icons, ok, status; volatile int done, abort, progress;
    Source s; Catalog c; char err[ERR_SIZE], info[32], arg[128]; Guide g; int64_t now; int table;
} Job;
static Job *job, *given_up;
static Source sw_from; static int switched; static char sw_err[ERR_SIZE];   /* playlist being tried as a login */

/* ---- files ---- */
static char *path(const char *n) { static char p[512]; snprintf(p, sizeof p, "%s%s", plat_data_dir, n); return p; }
static void say(const char *s) { snprintf(notice, sizeof notice, "%.*s", (int)strcspn(s, "\n"), s); notice_until = now_us() + 6000000; dirty = 1; }

void app_say(const char *s) { say(s); }

static int percent(const char *s, int least, int most, int otherwise) { int v = atoi(s); return v >= least && v <= most ? v : otherwise; }
static int minutes(const char *s, int otherwise) { int h, m; return sscanf(s, "%d:%d", &h, &m) == 2 && h >= 0 && h < 24 && m >= 0 && m < 60 ? h * 60 + m : otherwise; }
static int one_of(const char *s, const char *const *name, int n, int otherwise) { int i; for (i = 0; i < n; i++) if (!strcasecmp(s, name[i])) return i; return otherwise; }

/* Reads settings and up to MAXLISTS playlists. A key that the current playlist has already begins the next one.
 * Returns the number of playlists; *use is the one that was in use. */
static int read_config(const char *file, Source *list, int *use)
{
    static const char *const part[] = { "id", "name", "type", "url", "username", "password" }; enum { NPART = sizeof part / sizeof *part };
    FILE *f = fopen(file, "r"); char s[1200], *l, *v; int i, n = 0, k = 0, seen = 0, active = 0; Source *p;
    if (!f) return 0;
    while (fgets(s, sizeof s, f)) {
        l = strncmp(s, "\xEF\xBB\xBF", 3) ? s : s + 3;          /* some editors put this at the start */
        l[strcspn(l, "\r\n")] = 0;
        v = strchr(l, '='); if (!v || l[0] == '#') continue;
        *v++ = 0;
        for (i = 0; i < NPART && strcmp(l, part[i]); i++) ;
        if (i < NPART) {
            if (!n || seen >> i & 1) {
                if (n == MAXLISTS) { seen = -1; continue; }
                memset(&list[n++], 0, sizeof *list); seen = 0;
            }
            seen |= 1 << i; p = &list[n - 1];
            switch (i) {
            case 0: p->id = atoi(v); break;
            case 1: snprintf(p->name, sizeof p->name, "%s", v); break;
            case 2: p->type = !strcmp(v, "xtream") ? SRC_XTREAM : !strcmp(v, "m3u") ? SRC_M3U : SRC_NONE; break;
            case 3: snprintf(p->url, sizeof p->url, "%s", v); break;
            case 4: snprintf(p->user, sizeof p->user, "%s", v); break;
            case 5: snprintf(p->pass, sizeof p->pass, "%s", v); break;
            }
        }
        else if (!strcmp(l, "active")) active = atoi(v);
        else if (!strcmp(l, "allow_untrusted_https")) net_insecure = atoi(v) != 0;
        else if (!strcmp(l, "animations")) opt_anim = atoi(v) != 0;
        else if (!strcmp(l, "mini_player")) opt_mini = atoi(v) != 0;
        else if (!strcmp(l, "next_episode")) opt_next = atoi(v) != 0;
        else if (!strcmp(l, "audio_language")) snprintf(opt_voice, sizeof opt_voice, "%s", v);
        else if (!strcmp(l, "subtitles")) snprintf(opt_subs, sizeof opt_subs, "%s", strcmp(v, "off") ? v : "");
        else if (!strcmp(l, "volume")) vol = percent(v, 0, 100, 100);
        else if (!strcmp(l, "volume_db")) vol_db = percent(v, DB_MIN, DB_MAX, 0);
        else if (!strcmp(l, "volume_in_db")) opt_db = atoi(v) != 0;
        else if (!strcmp(l, "menu_sounds")) { if (!atoi(v)) snd_vol = 0; }        /* until 0.7.0 */
        else if (!strcmp(l, "menu_volume")) snd_vol = percent(v, 0, 100, 50);
        else if (!strcmp(l, "bar_transparency")) bar_clear = (percent(v, 0, 100, 0) + 10) / 20 * 20;
        else if (!strcmp(l, "check_for_updates")) opt_update = atoi(v) != 0;
        else if (!strcmp(l, "channel_icons")) opt_icons = atoi(v) != 0;
        else if (!strcmp(l, "theme")) theme = one_of(v, themename, NTHEME, theme);
        else if (!strcmp(l, "accent")) { for (i = 0; i < NACCENT; i++) if (!strcasecmp(v, accents[i].name)) accent = i; }
        else if (!strcmp(l, "light_from")) light_from = minutes(v, light_from);
        else if (!strcmp(l, "dark_from")) dark_from = minutes(v, dark_from);
        else if (!strcmp(l, "screen_width")) size_w = percent(v, 70, 100, 0);
        else if (!strcmp(l, "screen_height")) size_h = percent(v, 70, 100, 0);
        else if (!strcmp(l, "tv_shape")) tv = one_of(v, tvname, NTV, tv);
        else if (!strcmp(l, "picture")) pic = one_of(v, picname, NPIC, pic);
        else if (!strcmp(l, "picture_width")) pic_w = percent(v, 50, 200, 100);
        else if (!strcmp(l, "picture_height")) pic_h = percent(v, 50, 200, 100);
    }
    fclose(f);
    for (*use = i = 0; i < n; i++) {
        p = &list[i];
        if (!p->url[0]) continue;
        if (!p->type) p->type = p->user[0] ? SRC_XTREAM : SRC_M3U;
        if (active && p->id == active) *use = k;
        if (k != i) list[k] = *p;
        k++;
    }
    return k;
}

/* Writes to a temporary file first, so that a power cut cannot destroy the old one. */
static FILE *save_open(const char *n) { char t[64]; snprintf(t, sizeof t, "%s.new", n); return fopen(path(t), "w"); }
static void save_close(FILE *f, const char *n)
{
    char t[600], d[600]; int bad = ferror(f);
    if (fclose(f)) bad = 1;
    snprintf(d, sizeof d, "%s%s", plat_data_dir, n); snprintf(t, sizeof t, "%s.new", d);
    if (bad) { remove(t); say("Could not save. Is the hard drive full?"); return; }
    remove(d); if (rename(t, d)) say("Could not save.");
}

static void save_config(void)
{
    FILE *f = save_open("source.txt"); int i;
    changed = 0;
    if (!f) { say("Could not save your settings."); return; }
    fprintf(f, "allow_untrusted_https=%d\nanimations=%d\nmini_player=%d\nnext_episode=%d\naudio_language=%s\nmenu_volume=%d\nbar_transparency=%d\ncheck_for_updates=%d\nchannel_icons=%d\n", net_insecure, opt_anim, opt_mini, opt_next, opt_voice, snd_vol, bar_clear, opt_update, opt_icons);
    fprintf(f, "theme=%s\naccent=%s\nlight_from=%02d:%02d\ndark_from=%02d:%02d\n", themename[theme], accents[accent].name, light_from / 60, light_from % 60, dark_from / 60, dark_from % 60);
    fprintf(f, "screen_width=%d\nscreen_height=%d\ntv_shape=%s\npicture=%s\npicture_width=%d\npicture_height=%d\nsubtitles=%s\n", size_w, size_h, tvname[tv], picname[pic], pic_w, pic_h, opt_subs[0] ? opt_subs : "off");
    fprintf(f, "volume=%d\nvolume_db=%d\nvolume_in_db=%d\n", vol, vol_db, opt_db);
    if (nlists) fprintf(f, "active=%d\n", lists[cur].id);
    for (i = 0; i < nlists; i++) {
        const Source *p = &lists[i];
        fprintf(f, "\nid=%d\nname=%s\ntype=%s\nurl=%s\nusername=%s\npassword=%s\n", p->id, p->name, p->type == SRC_XTREAM ? "xtream" : "m3u", p->url, p->user, p->pass);
    }
    save_close(f, "source.txt");
}

/* Favourites and notes belong to a playlist, as its channels have numbers of their own. The first one has
 * the plain names, which older versions used. */
static const char *own(const char *name, int id)
{
    static char b[40];
    if (id <= 1) return name;
    snprintf(b, sizeof b, "%.*s-%d.txt", (int)strlen(name) - 4, name, id);
    return b;
}

static int notes_get(const Notes *l, const char *key) { int i; for (i = 0; i < l->n; i++) if (!strcmp(l->e[i].key, key)) return l->e[i].val; return 0; }
/* Replaces what was there; 0 forgets it. */
static void notes_put(Notes *l, const char *key, int val)
{
    void *e; int i;
    for (i = 0; i < l->n && strcmp(l->e[i].key, key); i++) ;
    if (i < l->n) { free(l->e[i].key); memmove(l->e + i, l->e + i + 1, (l->n - i - 1) * sizeof *l->e); l->n--; }
    if (!val || !(e = realloc(l->e, (l->n + 1) * sizeof *l->e))) return;
    l->e = e; l->e[l->n].val = val;
    if ((l->e[l->n].key = strdup(key))) l->n++;
}
static void notes_save(const Notes *l)
{
    const char *n = own(l->file, src.id); FILE *f = save_open(n); int i;
    if (!f) { say("Could not save. Is the hard drive full?"); return; }
    for (i = l->n > 1000 ? l->n - 1000 : 0; i < l->n; i++) fprintf(f, "%d\t%s\n", l->e[i].val, l->e[i].key);
    save_close(f, n);
}
static void notes_load(Notes *l)
{
    FILE *f = fopen(path(own(l->file, src.id)), "r"); char s[1200], *t;
    while (l->n) free(l->e[--l->n].key);
    if (!f) return;
    while (fgets(s, sizeof s, f)) { s[strcspn(s, "\r\n")] = 0; if ((t = strchr(s, '\t'))) notes_put(l, t + 1, atoi(s)); }
    fclose(f);
}

static const char *const kinds[KIND_COUNT] = { "live", "movie", "series" };
static const char *keyof(const Item *it) { const char *id = item_id(it); return *id ? id : it->name; }
/* what follows "live:" and so on, or NULL if it is of another kind */
static const char *key_of_kind(const char *key, int kind) { size_t n = strlen(kinds[kind]); return !strncmp(key, kinds[kind], n) && key[n] == ':' ? key + n + 1 : NULL; }

static void keys_insert(Keys *l, int at, const char *key)
{
    char *c = strdup(key), **p = c ? realloc(l->key, (l->n + 1) * sizeof *p) : NULL;
    if (!p) { free(c); return; }
    l->key = p; memmove(p + at + 1, p + at, (l->n - at) * sizeof *p); p[at] = c; l->n++; l->gen++;
}
static void keys_delete(Keys *l, int at) { free(l->key[at]); memmove(l->key + at, l->key + at + 1, (--l->n - at) * sizeof *l->key); l->gen++; }
static void keys_clear(Keys *l) { while (l->n) keys_delete(l, l->n - 1); }
static int keys_count(const Keys *l, int kind) { int i, n = 0; for (i = 0; i < l->n; i++) n += key_of_kind(l->key[i], kind) != NULL; return n; }
static void keys_save(const Keys *l)
{
    const char *n = own(l->file, src.id); FILE *f = save_open(n); int i;
    if (!f) { say("Could not save. Is the hard drive full?"); return; }
    for (i = 0; i < l->n; i++) fprintf(f, "%s\n", l->key[i]);
    save_close(f, n);
}
static void keys_load(Keys *l)
{
    FILE *f = fopen(path(own(l->file, src.id)), "r"); char s[1200];
    keys_clear(l); l->gen++;
    if (!f) return;
    while (fgets(s, sizeof s, f)) { s[strcspn(s, "\r\n")] = 0; if (*s) keys_insert(l, l->n, s); }
    fclose(f);
}
/* Returns its number + 1, or 0. */
static int keys_find(Keys *l, int kind, const Item *it)
{
    unsigned h; int i, k; const char *t;
    if (!l->n) return 0;
    if (!l->tab || l->tab_gen != l->gen) {
        for (l->tabn = 64; l->tabn < l->n * 3; l->tabn *= 2) ;
        free(l->tab); l->tab = calloc(l->tabn, sizeof *l->tab); if (!l->tab) return 0;
        for (i = 0; i < l->n; i++) for (k = 0; k < KIND_COUNT; k++) {
            if (!(t = key_of_kind(l->key[i], k))) continue;
            for (h = text_hash(t) + k; l->tab[h & (l->tabn - 1)].at; h++) ;
            l->tab[h & (l->tabn - 1)].hash = text_hash(t) + k; l->tab[h & (l->tabn - 1)].at = i + 1;
        }
        l->tab_gen = l->gen;
    }
    for (h = it->key + kind; (i = l->tab[h & (l->tabn - 1)].at); h++)
        if (l->tab[h & (l->tabn - 1)].hash == it->key + kind && (t = key_of_kind(l->key[i - 1], kind)) && !strcmp(t, keyof(it))) return i;
    return 0;
}

/* what the user did with the playlist in use */
static void load_own(void) { keys_load(&fav); keys_load(&recent); notes_load(&resume); notes_load(&delays); }

static void toggle_fav(int kind, const Item *it)
{
    int i = keys_find(&fav, kind, it);
    if (i) { keys_delete(&fav, i - 1); say("Removed from favourites."); }
    else { char k[600]; snprintf(k, sizeof k, "%s:%s", kinds[kind], keyof(it)); keys_insert(&fav, fav.n, k); say("Added to favourites."); }
    gen++; keys_save(&fav);
}

/* What is playing has been on for a while: it goes to the top of what was viewed. Of an episode, that is its series. */
static char playing_series[600];
static void viewed(void)
{
    char k[600]; int i, n = 0;
    if (play_list == KIND_SERIES) snprintf(k, sizeof k, "%s", playing_series); else snprintf(k, sizeof k, "%s:%s", kinds[play_list], keyof(&play));
    if (recent.n && !strcmp(recent.key[0], k)) return;
    for (i = 0; i < recent.n; i++) if (!strcmp(recent.key[i], k)) { keys_delete(&recent, i); break; }
    keys_insert(&recent, 0, k);
    for (i = 0; i < recent.n; i++) if (key_of_kind(recent.key[i], play_list) && ++n > RECENT_MAX) { keys_delete(&recent, i); break; }
    gen++; keys_save(&recent);
}

/* the key of what is playing */
static const char *play_key(void)
{
    static char k[600];
    snprintf(k, sizeof k, "%s:%s", play_kind == KIND_LIVE ? "live" : play_kind == KIND_MOVIE ? "movie" : "episode", keyof(&play));
    return k;
}
static void resume_save(void)
{
    PlayerInfo p;
    if (play_kind == KIND_LIVE) return;
    player_info(&p);
    if (p.state != PL_PLAYING && p.state != PL_ENDED) return;
    if (p.state == PL_ENDED || (p.dur && p.pos > p.dur - p.dur / 20)) p.pos = 0;      /* finished */
    else if (p.pos < 30000000) return;
    notes_put(&resume, play_key(), (int)(p.pos / 1000000)); notes_save(&resume);
    last_save = now_us();
}

static char loaderr[KIND_COUNT][ERR_SIZE]; static int icons_told, icons_failed;      /* told: the user waits for them */

/* ---- the guide ----
 * Asked for one channel at a time and only when the user stays on it, so it costs nothing while moving through
 * the lists. The last ones are remembered, each with what comes next, so most of them are asked for only once. */
static int64_t zone;                           /* of the console, in seconds */
static int64_t utc(void) { return clock_s ? clock_s - zone : time(NULL); }
#define KNOWN 64
static struct { char id[24]; Guide g; int64_t at; } known[KNOWN];
static int guide_table;                        /* this provider only gets it right when asked for everything */
static void known_clear(void) { int i; guide_table = 0; for (i = 0; i < KNOWN; i++) { guide_free(&known[i].g); known[i].id[0] = 0; } }
static int known_find(const char *id) { int i; for (i = 0; i < KNOWN; i++) if (*id && !strcmp(known[i].id, id)) return i; return -1; }
static void known_put(const char *id, Guide *g)
{
    int i = known_find(id), k;
    if (i < 0) for (i = 0, k = 1; k < KNOWN; k++) if (!known[k].id[0] ? known[i].id[0] != 0 : known[i].id[0] && known[k].at < known[i].at) i = k;
    guide_free(&known[i].g); known[i].g = *g; memset(g, 0, sizeof *g);
    snprintf(known[i].id, sizeof known[i].id, "%s", id); known[i].at = now_us();
}
/* What is on now, or -1. If the console's clock is far off, the server knows better: it sends that one first. */
static int on_now(const Guide *g)
{
    int64_t t = utc(); int i;
    if (!g->n) return -1;
    if (!g->p[0].from || t < g->p[0].from - 43200 || t > g->p[g->n - 1].to + 43200) return 0;
    for (i = 0; i < g->n; i++) if (t >= g->p[i].from && t < g->p[i].to) return i;
    return -1;
}
/* not asked yet, or not up to date */
static int known_old(const char *id)
{
    int i = known_find(id); int64_t age;
    if (i < 0) return 1;
    age = now_us() - known[i].at;
    return age > (on_now(&known[i].g) < 0 ? known[i].g.n ? 60000000LL : 600000000LL : known[i].g.n > 3 ? 7200000000LL : 1800000000LL);
}

/* The channel whose guide is of interest: the one that plays, or on which the highlight rests. "" for none. */
static const char *guide_of(void);

static struct { char id[24], name[200]; Guide g; int64_t at; int sel, back; char err[ERR_SIZE]; } sched;     /* of one channel, for a screen of its own */

static struct { int busy, ms; char err[ERR_SIZE]; } web;     /* the last test of the internet connection; ms: 0 = none yet, -1 = failed */

/* ---- worker ---- */
static int web_test(Job *j)
{
    int64_t t = now_us(); Http *h = http_open("https://github.com/robots.txt", NULL, 0, 0, HTTP_QUICK, &j->abort, &j->status, j->err, sizeof j->err);
    j->progress = (int)((now_us() - t) / 1000) + 1;
    if (h) http_close(h);
    return h || j->status > 0;                     /* any answer will do */
}
static void job_run(void *a)
{
    Job *j = a;
    switch (j->type) {
    case JOB_LOGIN: j->ok = !xtream_login(&j->s, j->info, sizeof j->info, &j->abort, j->err, sizeof j->err); break;
    case JOB_LOAD: {
        int64_t t = now_us(); int used, heap;
        j->ok = !(j->s.type == SRC_XTREAM ? xtream_load(&j->c, &j->s, j->kind, j->icons, &j->abort, &j->progress, j->err, sizeof j->err)
                                          : load_m3u(&j->c, &j->s, j->icons, &j->abort, &j->progress, &j->status, j->err, sizeof j->err));
        if (j->ok) { plat_memory(&used, &heap); LOG("%s list: %d entries, %d with an icon, in %.1f s; %d kB of memory used", kinds[j->kind], j->c.nitems, j->c.icons, (now_us() - t) / 1e6, used); }
        break;
    }
    case JOB_EPISODES: j->ok = !xtream_episodes(&j->c, &j->s, j->arg, &j->abort, j->err, sizeof j->err); break;
    case JOB_EPG: j->ok = !xtream_guide(&j->g, &j->s, j->arg, j->table ? 12 : 3, j->now, &j->table, &j->abort, j->err, sizeof j->err); break;
    case JOB_WEB: j->ok = web_test(j); break;
    case JOB_GUIDE: j->ok = !xtream_guide(&j->g, &j->s, j->arg, 60, j->now, &j->table, &j->abort, j->err, sizeof j->err); break;
    }
    j->done = 1;
}

static void job_free(Job *j) { cat_free(&j->c); guide_free(&j->g); free(j); }        /* its thread has been joined */
static void job_drop(void) { if (job) { if (job->type == JOB_WEB) web.busy = web.ms = 0; job->abort = 1; job->next = given_up; given_up = job; job = NULL; } }
static void job_start(int type, int kind, const char *arg)
{
    job_drop();
    job = calloc(1, sizeof *job);
    if (job) {
        job->type = type; job->kind = kind; job->icons = opt_icons && kind == KIND_LIVE; job->s = src; job->now = utc(); job->table = guide_table; snprintf(job->arg, sizeof job->arg, "%s", arg ? arg : "");
        job->t = thread_start(job_run, job, 0, "worker");
    }
    if (!job || !job->t) {
        free(job); job = NULL; say("Out of memory.");
        if (type == JOB_LOAD) { snprintf(loaderr[kind], sizeof loaderr[0], "Out of memory."); icons_failed = 1; }      /* do not try again and again */
    }
    dirty = 1;
}

/* The kind of list on the screen; -1 for favourites, which mix them, and settings */
static int shown_kind(void) { return tab < TAB_FAV ? tab : tab == TAB_RECENT ? gsel[tab] : -1; }

/* Loads the list of the section on the screen, unless it is only passed by. */
static void open_tab_data(void)
{
    int k = shown_kind();
    if (scr != SCR_BROWSE || k < 0 || src.type == SRC_NONE || cat[k].loaded || loaderr[k][0] || (src.type == SRC_M3U && k)) return;
    if (tab == TAB_RECENT && !keys_count(&recent, k)) return;
    if (job && (job->type == JOB_LOGIN || (job->type == JOB_LOAD && job->kind == k))) return;
    if (now_us() - tab_t0 > 300000 || go_in) job_start(JOB_LOAD, k, NULL);
}

enum { PG_SETUP, PG_ROOT, PG_LISTS, PG_MINE, PG_ONE, PG_ADD, PG_LOOK, PG_PLAY, PG_SOUND, PG_SCREEN, PG_UPDATES, PG_ABOUT, NPAGE };
static int page = PG_ROOT;                     /* of the settings */

/* Begins again with what src says. show: go to its channels. */
static void source_changed(int show)
{
    int i;
    mini_close(); job_drop(); switched = 0; last_list = -1; viewed_at = 0;
    for (i = 0; i < KIND_COUNT; i++) { cat_free(&cat[i]); loaderr[i][0] = 0; }
    cat_free(&eps); gen++; view_tab = -1; finding = 0;
    icons_told = icons_failed = 0; known_clear(); guide_free(&sched.g); sched.id[0] = 0;
    memset(gsel, 0, sizeof gsel); memset(isel, 0, sizeof isel); account[0] = 0;
    go_in = show;
    if (show) { scr = SCR_BROWSE; tab = TAB_LIVE; col = 0; page = PG_ROOT; }
    if (src.type) job_start(src.type == SRC_XTREAM ? JOB_LOGIN : JOB_LOAD, 0, NULL);
}

/* ---- saved playlists ---- */
static void use_list(int i, int show) { cur = i; src = lists[i]; load_own(); save_config(); source_changed(show); }

static int free_id(void) { int id, i; for (id = 1; ; id++) { for (i = 0; i < nlists && lists[i].id != id; i++) ; if (i == nlists) return id; } }

/* a file that was copied from a USB drive */
static int from_usb(const Source *s) { return !strncmp(s->url, plat_data_dir, strlen(plat_data_dir)); }
/* The server without the login that some addresses hold; "" for a file on the console. */
static void server_name(const Source *s, char *o, size_t n)
{
    const char *a = strstr(s->url, "://"), *at; size_t k;
    if (from_usb(s)) { o[0] = 0; return; }
    a = a ? a + 3 : s->url; k = strcspn(a, "/?#");
    while ((at = memchr(a, '@', k))) { k -= at + 1 - a; a = at + 1; }
    snprintf(o, n, "%.*s", (int)k, a);
}
/* a name nobody has yet */
static void suggest_name(Source *s)
{
    char b[80]; int i, k;
    server_name(s, b, sizeof b); b[strcspn(b, ":")] = 0;
    if (!b[0]) strcpy(b, "USB playlist");
    for (k = 1; ; k++) {
        if (k == 1) snprintf(s->name, sizeof s->name, "%s", b); else snprintf(s->name, sizeof s->name, "%s %d", b, k);
        for (i = 0; i < nlists && (&lists[i] == s || strcasecmp(lists[i].name, s->name)); i++) ;
        if (i == nlists) return;
    }
}

static int list_full(void) { if (nlists < MAXLISTS) return 0; say("You have 20 playlists, which is the most. Remove one first."); return 1; }
/* Returns its place, or -1. One that is there already only gets the new password and name. */
static int add_list(const Source *s)
{
    int i; Source *p;
    for (i = 0; i < nlists; i++) {
        p = &lists[i];
        if (p->type != s->type || strcmp(p->url, s->url) || strcmp(p->user, s->user)) continue;
        strcpy(p->pass, s->pass); if (s->name[0]) strcpy(p->name, s->name);
        return i;
    }
    if (list_full()) return -1;
    i = free_id(); p = &lists[nlists]; *p = *s; p->id = i;
    if (!p->name[0]) suggest_name(p);
    return nlists++;
}

static void remove_list(int i)
{
    static const char *const file[] = { "favourites.txt", "recent.txt", "resume.txt", "sound.txt" }; size_t k;
    for (k = 0; k < sizeof file / sizeof *file; k++) remove(path(own(file[k], lists[i].id)));
    if (from_usb(&lists[i])) remove(lists[i].url);
    memmove(lists + i, lists + i + 1, (--nlists - i) * sizeof *lists);
    if (i < cur) cur--;
    else if (i == cur) {
        if (nlists) { use_list(0, 0); return; }
        cur = 0; memset(&src, 0, sizeof src); load_own(); source_changed(0); scr = SCR_SETUP; page = PG_SETUP;
    }
    save_config();
}

/* Is it time to ask for it? */
static int guide_due(void)
{
    static char last[24]; static int64_t from; const char *id = guide_of();
    if (strcmp(id, last)) { snprintf(last, sizeof last, "%s", id); from = now_us(); }
    return *id && now_us() - from > (scr == SCR_PLAY ? 700000 : 350000) && known_old(id);
}

static int about_shown(void) { return scr == SCR_BROWSE && tab == TAB_SETTINGS && col && page == PG_ABOUT; }
/* What could be done now, if nothing else is going on */
static void job_next(void)
{
    int k;
    if (scr == SCR_PLAY) {
        if (guide_due()) job_start(JOB_EPG, 0, guide_of());
        return;
    }
    if (scr == SCR_GUIDE) return;                  /* something may be playing */
    if (about_shown() && !web.ms) { web.busy = 1; job_start(JOB_WEB, 0, NULL); return; }
    if (guide_due()) { job_start(JOB_EPG, 0, guide_of()); return; }
    /* favourites can only be shown once their lists are here */
    if (scr == SCR_BROWSE && tab == TAB_FAV)
        for (k = 0; k < (src.type == SRC_XTREAM ? KIND_COUNT : 1); k++) if (!cat[k].loaded && !loaderr[k][0] && (!k || cat[0].loaded))
            if (keys_count(&fav, k)) { job_start(JOB_LOAD, k, NULL); return; }
    /* icons were switched on: the list has to be read again for their addresses, but stays usable meanwhile */
    if (opt_icons && cat[0].loaded && !cat[0].with_icons && !icons_failed) job_start(JOB_LOAD, KIND_LIVE, NULL);
}

static void build_view(void);
static void job_done(Job *j)
{
    if (j->type == JOB_LOGIN) {
        if (switched) {
            switched = 0;
            if (j->ok) { strcpy(src.name, lists[cur].name); lists[cur] = src; save_config(); say("Your provider blocks playlist downloads, so CellTV logged in with the same details."); }
            else { src = sw_from; snprintf(loaderr[0], sizeof loaderr[0], "%.*s The login in your link did not work either: %s", (int)strcspn(sw_err, "\n"), sw_err, j->err); return; }
        }
        if (j->ok) { snprintf(account, sizeof account, "%s", j->info); loaderr[0][0] = 0; job_start(JOB_LOAD, KIND_LIVE, NULL); }
        else snprintf(loaderr[0], sizeof loaderr[0], "%s", j->err);
    } else if (j->type == JOB_LOAD) {
        Source x; Catalog *c = &cat[j->kind];
        if (c->loaded) {                       /* only the icons were missing */
            if (!j->ok) { icons_failed = 1; if (icons_told) { char m[300]; snprintf(m, sizeof m, "The icons could not be loaded. %.240s", j->err); say(m); } return; }
        } else if (!j->ok && j->status >= 400 && m3u_to_xtream(&src, &x)) {
            /* the download was refused, but the link holds a login: try that before giving up */
            LOG("playlist refused with error %d, trying the login in the link", j->status);
            snprintf(sw_err, sizeof sw_err, "Your provider blocks the playlist download (error %d).", j->status);
            sw_from = src; x.id = src.id; src = x; switched = 1; job_start(JOB_LOGIN, 0, NULL);
            return;
        }
        cat_free(c); *c = j->c; memset(&j->c, 0, sizeof j->c); gen++;
        if (gsel[j->kind] > c->ngroups) gsel[j->kind] = 0;
        if (icons_told && c->with_icons && !c->icons) say("Your provider lists no channel icons.");
        icons_told = 0;
        snprintf(loaderr[j->kind], sizeof loaderr[0], "%s", j->ok ? "" : j->err[0] ? j->err : "The list could not be loaded.");
        if (go_in && j->ok && scr == SCR_BROWSE && col < 2) {
            if (j->kind == tab) col = 1; else if (tab == TAB_FAV || j->kind == shown_kind()) { build_view(); if (nview) col = 2; }
        }
    } else if (j->type == JOB_EPISODES) {
        if (j->ok) { cat_free(&eps); eps = j->c; memset(&j->c, 0, sizeof j->c); epsel = 0; notice_until = 0; if (scr == SCR_BROWSE) scr = SCR_EPISODES; }
        else say(j->err);
    } else if (j->type == JOB_WEB) { web.busy = 0; web.ms = j->ok ? j->progress : -1; snprintf(web.err, sizeof web.err, "%s", j->err); }
    else if (j->type == JOB_EPG) { guide_table |= j->table; known_put(j->arg, &j->g);         }      /* also if there is none: not to ask again and again */
    else if (j->type == JOB_GUIDE) {
        guide_table |= j->table; guide_free(&sched.g); sched.g = j->g; memset(&j->g, 0, sizeof j->g);
        sched.at = now_us(); snprintf(sched.err, sizeof sched.err, "%s", j->ok ? "" : j->err);
        sched.sel = on_now(&sched.g); if (sched.sel < 0) sched.sel = 0;
    }
}

static void job_poll(void)
{
    Job **p = &given_up, *j;
    while ((j = *p)) if (j->done) { *p = j->next; thread_join(j->t); job_free(j); } else p = &j->next;
    open_tab_data();
    if (!job) job_next();
    if (!job || !job->done) return;
    j = job; job = NULL; dirty = 1;
    thread_join(j->t);                             /* before looking at anything it wrote */
    job_done(j); job_free(j);
}

/* ---- lists ---- */
/* view[] holds what the item column shows: index, plus the kind in the high bits */
#define VI(k, i) ((k) << 28 | (i))
static void vpush(int v) { if (nview == cview) { int n = cview ? cview * 2 : 4096; int *p = realloc(view, n * sizeof *p); if (!p) return; view = p; cview = n; } view[nview++] = v; }
static Item *vitem(int n, int *kind) { int k = view[n] >> 28, i = view[n] & 0xFFFFFFF; if (kind) *kind = k; return &cat[k].items[i]; }

/* The remembered ones that are in the lists from kind k to last, in their own order. */
static void view_keys(Keys *l, int k, int last)
{
    int i, f, *pos = l->n ? malloc(l->n * sizeof *pos) : NULL;
    if (!pos) return;
    for (i = 0; i < l->n; i++) pos[i] = -1;
    for (; k <= last; k++) for (i = 0; i < cat[k].nitems; i++) if ((f = keys_find(l, k, &cat[k].items[i])) && pos[f - 1] < 0) pos[f - 1] = VI(k, i);
    for (i = 0; i < l->n; i++) if (pos[i] >= 0) vpush(pos[i]);
    free(pos);
}

/* Those that begin with what was typed come first. */
static void view_found(void)
{
    Search q; const Catalog *c = &cat[tab]; int i, k, pass;
    static unsigned char *hit; static int chit;
    if (!search_begin(&q, find)) return;
    if (c->nitems > chit) { free(hit); hit = malloc(c->nitems); chit = hit ? c->nitems : 0; if (!hit) return; }
    for (i = 0; i < c->nitems; i++) hit[i] = search_match(&q, c->items[i].name);
    for (pass = 2; pass; pass--) for (i = 0, k = c->nitems; i < k; i++) if (hit[i] == pass) vpush(VI(tab, i));
}

static void build_view(void)
{
    int i, same = view_tab == tab && view_group == gsel[tab], was;
    if (same && view_gen == gen) return;
    was = same && tab == TAB_RECENT && isel[tab] < nview ? view[isel[tab]] : -1;
    view_tab = tab; view_group = gsel[tab]; view_gen = gen; nview = 0;
    if (tab == TAB_FAV) view_keys(&fav, 0, KIND_COUNT - 1);
    else if (tab == TAB_RECENT) view_keys(&recent, gsel[tab], gsel[tab]);
    else if (finding) view_found();
    else if (tab < TAB_FAV) for (i = 0; i < cat[tab].nitems; i++) if (!gsel[tab] || cat[tab].items[i].group == gsel[tab] - 1) vpush(VI(tab, i));
    if (was >= 0) for (i = 0; i < nview; i++) if (view[i] == was) isel[tab] = i;       /* what was watched moved to the top: go with it */
    if (isel[tab] >= nview) isel[tab] = nview ? nview - 1 : 0;
}

/* how many rows the middle column has; 0: there is none */
static int groups(void) { return finding ? 0 : tab == TAB_RECENT ? KIND_COUNT : tab < TAB_FAV && cat[tab].nitems ? cat[tab].ngroups + 1 : 0; }

static void find_end(void) { if (!finding) return; finding = 0; col = find_col; isel[tab] = find_sel; view_tab = -1; }
static void find_start(const char *text)
{
    if (!finding) { find_col = col; find_sel = isel[tab]; }
    snprintf(find, sizeof find, "%s", text); finding = 1; col = 2; isel[tab] = 0; view_tab = -1; go_in = 0;
}

/* Does it go on to the right? 0: no, there is nothing. 1: yes, or as soon as the list is here. 2: it failed, but can be tried again. */
static int ahead(void)
{
    int k = shown_kind();
    if (tab == TAB_SETTINGS) return 1;
    build_view();
    if (nview || (col < 2 && tab < TAB_FAV && groups())) return 1;
    if (col == 2) return 0;
    if (tab == TAB_RECENT && !col) return recent.n > 0;
    if (tab == TAB_FAV) { for (k = 0; k < KIND_COUNT; k++) if (keys_count(&fav, k) && !cat[k].loaded && !loaderr[k][0]) return 1; return 0; }
    if ((tab == TAB_RECENT && !keys_count(&recent, k)) || (src.type == SRC_M3U && k)) return 0;
    return loaderr[k][0] ? 2 : !cat[k].loaded;
}

static const char *guide_of(void)
{
    int k; const Item *it;
    if (scr == SCR_PLAY) return play_kind == KIND_LIVE ? item_id(&play) : "";
    if (scr != SCR_BROWSE || col != 2 || tab == TAB_SETTINGS) return "";
    build_view();
    if (isel[tab] >= nview) return "";
    it = vitem(isel[tab], &k);
    return k == KIND_LIVE ? item_id(it) : "";
}
static void guide_open(const Item *it)
{
    if (!*item_id(it)) { say("The guide needs an Xtream Codes login."); return; }
    sched.back = scr; if (scr == SCR_PLAY) mini_begin();
    scr = SCR_GUIDE; snprintf(sched.name, sizeof sched.name, "%s", it->name);
    if (!strcmp(sched.id, item_id(it)) && sched.g.n && now_us() - sched.at < 900000000LL) { sched.sel = on_now(&sched.g); if (sched.sel < 0) sched.sel = 0; return; }
    guide_free(&sched.g); sched.sel = 0; sched.err[0] = 0; snprintf(sched.id, sizeof sched.id, "%s", item_id(it));
    job_start(JOB_GUIDE, 0, sched.id);
}

static int clampi(int v, int n) { return n <= 0 ? 0 : v < 0 ? 0 : v >= n ? n - 1 : v; }
static int limit(int v, int least, int most) { return v < least ? least : v > most ? most : v; }
static int wrapi(int v, int d, int n) { v += d; return n <= 0 ? 0 : v < 0 ? n - 1 : v >= n ? 0 : v; }

/* ---- playing ---- */
/* Playlists mix films in with the channels; a film has an end and can be skipped through. */
static int is_file(const char *u)
{
    static const char *e[] = { ".mp4", ".mkv", ".avi", ".m4v", ".mov", ".flv", ".mpg" };
    size_t n = strcspn(u, "?#|"), i;
    for (i = 0; i < sizeof e / sizeof *e; i++) if (n > 4 && !strncasecmp(u + n - 4, e[i], 4)) return 1;
    return 0;
}

static void last_keep(void) { item_keep(&last_ch, &play); last_list = play_list; last_tab = from_tab; last_group = from_group; }
static void start_play(const Item *it, int kind, int back)
{
    static char url[URL_SIZE];
    job_drop(); nsub = 0;                          /* the stream comes first */
    if (viewed_at < 0 && play_kind == KIND_LIVE && !item_same(it, &play)) last_keep();
    if (it != &play) { item_keep(&play, it); from_tab = tab; from_group = gsel[tab]; }
    mini = MINI_OFF; mini_gone = 0;
    item_address(&src, kind, it, url, sizeof url);
    play_list = kind;
    if (kind == KIND_LIVE && is_file(url)) kind = KIND_MOVIE;
    play_kind = kind; play_back = back; scr = SCR_PLAY; last_state = -1;
    retry_n = 0; retry_at = next_at = 0;
    bar_show(); buffering_since = 0; last_save = play_t0 = now_us(); viewed_at = 0;
    icons_pause(1);
    tuning = 0; toast_until = 0; toast_v = 0; tune_ms = limit(notes_get(&delays, play_key()), -DELAY_MAX, DELAY_MAX); player_delay(tune_ms);
    player_play(url, kind == KIND_LIVE, kind == KIND_LIVE ? 0 : notes_get(&resume, play_key()) * 1000000LL);
    dirty = 1;
}

static void activate(int n)
{
    int k; Item *it;
    if (n < 0 || n >= nview) return;
    it = vitem(n, &k);
    if (k == KIND_SERIES) { char m[320]; snprintf(m, sizeof m, "Loading %.250s…", it->name); say(m); snprintf(playing_series, sizeof playing_series, "%s:%s", kinds[k], keyof(it)); job_start(JOB_EPISODES, 0, item_id(it)); return; }
    if (mini && k == play_list && item_same(it, &play)) { mini_grow(); return; }      /* it plays already */
    play_idx = n; start_play(it, k, SCR_BROWSE);
}

static void zap(int d)
{
    int n = play_idx, k, tries = 0;
    if (play_back != SCR_BROWSE || !nview) return;
    do { n = wrapi(n, d, nview); vitem(n, &k); } while (k != KIND_LIVE && ++tries < nview);
    if (k != KIND_LIVE) return;
    isel[tab] = n; activate(n);
}

static void tune_close(void);
static void stop_play(void) { tune_close(); resume_save(); player_stop(); icons_pause(0); scr = play_back; dirty = 1; }

/* ---- the mini player ---- */
static int spot_wanted(void) { return scr == SCR_GUIDE || scr == SCR_EPISODES; }      /* their lists begin at the left edge */
/* Takes over what is playing, if that is a channel that has come on. The caller changes the screen. */
static void mini_begin(void)
{
    PlayerInfo p;
    player_info(&p);
    if (!opt_mini || play_kind != KIND_LIVE || play_back != SCR_BROWSE || !(p.state == PL_PLAYING || (p.state == PL_BUFFERING && p.shown))) return;
    tune_close(); icons_pause(2);
    mini = MINI_ON; mini_waits = 0; mini_v = 0; mini_in = 1; mini_spot = -1; mini_t0 = now_us(); dirty = 1;
}
static void mini_grow(void) { mini = MINI_GROWS; dirty = 1; }
/* The graphics chip can only copy the picture. For fading it is drawn into the menu, and only the last one. */
static uint32_t mini_last[MINI_W * MINI_H]; static int mini_at;       /* at: how far from the left it was */
static void mini_keep(void);
static void mini_close(void)
{
    if (!mini) return;
    mini_keep(); mini_gone = opt_anim && mini == MINI_ON && scr != SCR_PLAY ? now_us() : 0;
    mini = MINI_OFF; player_stop(); icons_pause(0); dirty = 1;
    if (sched.back == SCR_PLAY) sched.back = SCR_BROWSE;
}
/* The place of the channel in the list on the screen, or -1 */
static int play_find(void)
{
    int i, k; const Item *it;
    if (tab == TAB_SETTINGS) return -1;
    build_view();
    if (isel[tab] < nview && (it = vitem(isel[tab], &k)) && k == play_list && item_same(it, &play)) return isel[tab];
    for (i = 0; i < nview; i++) if ((it = vitem(i, &k)) && k == play_list && item_same(it, &play)) return i;
    return -1;
}
/* Up and down go through the list on the screen, or through the one that the channel is from if it is not in there. */
static void play_locate(int t, int g)
{
    int i = play_find();
    if (i < 0) { find_end(); tab = t; gsel[tab] = g; page = PG_ROOT; i = play_find(); }
    if (i < 0) { tab = TAB_LIVE; gsel[tab] = 0; i = play_find(); }
    if (i >= 0) isel[tab] = i;
    play_idx = isel[tab]; col = 2; go_in = 0; from_tab = tab; from_group = gsel[tab];
}
/* The channel before this one. The two change places. */
static void last_channel(void)
{
    static Item it; int list = last_list, t = last_tab, g = last_group;
    if (list < 0 || item_same(&last_ch, &play)) { say("There is no other channel to go back to yet."); return; }
    item_keep(&it, &last_ch); last_keep(); viewed_at = 0;
    start_play(&it, list, SCR_BROWSE); play_locate(t, g);
}
/* The episode after this one, or NULL */
static const Item *ep_next(void) { return play_list == KIND_SERIES && play_back == SCR_EPISODES && epsel + 1 < eps.nitems ? &eps.items[epsel + 1] : NULL; }
static void ep_go(void)
{
    if (!ep_next()) return;
    tune_close(); resume_save(); epsel++; start_play(&eps.items[epsel], KIND_SERIES, SCR_EPISODES);
}
/* It fills the screen again. */
static void mini_full(void)
{
    play_locate(from_tab, from_group);
    if (changed) save_config();
    mini = MINI_OFF; mini_gone = 0; icons_pause(1);
    scr = SCR_PLAY; last_state = -1; bar_v = 0; bar_show(); toast_until = 0; toast_v = 0; dirty = 1;
}

/* ---- time, theme and accent ---- */
static void time_text(char *o, size_t n, int min)
{
    int h = min / 60;
    if (clock_12) snprintf(o, n, "%d:%02d %s", h % 12 ? h % 12 : 12, min % 60, h < 12 ? "am" : "pm"); else snprintf(o, n, "%02d:%02d", h, min % 60);
}
static int now_min(void) { return (int)(clock_s / 60 % 1440); }

/* Starts the change to the colours that are wanted now. */
static void look_update(int at_once)
{
    uint32_t p[NPAL]; int m = now_min();
    look_light = theme == TH_LIGHT;
    if (theme == TH_TIMED && clock_s) look_light = light_from < dark_from ? m >= light_from && m < dark_from : light_from > dark_from && (m >= light_from || m < dark_from);
    memcpy(p, themes[look_light], sizeof p);
    p[P_ACCENT] = accents[accent].main; p[P_ACCDIM] = accents[accent].dim; p[P_ACCTEXT] = look_light ? accents[accent].text : accents[accent].main;
    if (!memcmp(p, pal_to, sizeof p)) return;
    memcpy(pal_from, ui_pal, sizeof pal_from); memcpy(pal_to, p, sizeof pal_to);
    if (at_once) memcpy(ui_pal, p, sizeof p); else pal_t0 = now_us();
    dirty = 1;
}
/* once a second */
static void clock_tick(void)
{
    int64_t before = clock_s;
    clock_s = plat_local_time(&clock_12, &clock_mdy); zone = lround((clock_s - time(NULL)) / 900.) * 900;
    if (clock_s / 60 != before / 60) { dirty = 1; look_update(0); }
}
/* ---- typing in a playlist ---- */
enum { F_NONE, F_XTREAM, F_M3U, F_RENAME, F_SEARCH };
enum { ASK_URL, ASK_USER, ASK_PASS, ASK_LABEL };
static int form, fstep, target; static Source draft;      /* target: the playlist that is changed, or -1 for a new one */
static void form_next(void)
{
    static const char *const t[] = { "Server address (example: http://server.com:8080)", "Username", "Password", "Name of this playlist" };
    if (fstep == ASK_LABEL && target < 0) suggest_name(&draft);
    plat_text_begin(form == F_M3U && !fstep ? "Playlist address (M3U)" : t[fstep], fstep == ASK_URL ? draft.url[0] ? draft.url : "http://" : fstep == ASK_USER ? draft.user : fstep == ASK_PASS ? draft.pass : draft.name,
                    fstep == ASK_PASS ? TEXT_PASSWORD : fstep == ASK_LABEL ? TEXT_NAME : TEXT_ADDRESS);
}
static void form_start(int what, int of)
{
    if (of < 0 && list_full()) return;
    form = what; target = of; fstep = what == F_RENAME ? ASK_LABEL : ASK_URL;
    if (of < 0) { memset(&draft, 0, sizeof draft); draft.type = what == F_XTREAM ? SRC_XTREAM : SRC_M3U; } else draft = lists[of];
    form_next();
}
void app_text_done(const char *s)
{
    int f = form, n, optional = fstep == ASK_LABEL && target < 0;      /* a new one has a name already */
    dirty = 1;
    if (f == F_SEARCH) {
        Search q;
        form = F_NONE;
        if (s && search_begin(&q, s)) find_start(s); else if (s) find_end();
        return;
    }
    if (!f || (!s && !optional)) { form = F_NONE; return; }
    if (!s) s = "";
    while (*s == ' ') s++;
    n = strlen(s); while (n && s[n - 1] == ' ') n--;
    if (!n || (n == 7 && !strncmp(s, "http://", 7))) { if (!optional) { say("Nothing entered."); form = F_NONE; return; } }
    else switch (fstep) {
    case ASK_URL: snprintf(draft.url, sizeof draft.url, "%.*s", n, s); break;
    case ASK_USER: snprintf(draft.user, sizeof draft.user, "%.*s", n, s); break;
    case ASK_PASS: snprintf(draft.pass, sizeof draft.pass, "%.*s", n, s); break;
    case ASK_LABEL: snprintf(draft.name, sizeof draft.name, "%.*s", n, s); break;
    }
    fstep = f == F_M3U && fstep == ASK_URL ? ASK_LABEL : fstep + 1;
    if (fstep < (target < 0 ? ASK_LABEL + 1 : ASK_LABEL)) { form_next(); return; }
    form = F_NONE;
    if (target < 0) { if ((n = add_list(&draft)) >= 0) use_list(n, 1); return; }
    lists[target] = draft;
    if (target == cur && f != F_RENAME) use_list(cur, 1); else save_config();
}

/* into: the playlist whose file is copied again, or -1 to add what is on the drive */
static void usb_import(int into)
{
    int i, k, n, use, to = -1, added = 0; const char *d; char p[256], m[96]; FILE *f; Source *in;
    if (into < 0 && list_full()) return;
    for (i = 0; (d = plat_usb_path(i)); i++) {
        if (into < 0 && (in = malloc(MAXLISTS * sizeof *in))) {
            snprintf(p, sizeof p, "%s/celltv.txt", d); n = read_config(p, in, &use);
            for (k = 0; k < n; k++) { int at = add_list(&in[k]); if (at >= 0) added++; if (k == use || to < 0) to = at; }
            free(in);
            if (n) {
                look_update(0);
                if (to >= 0) use_list(to, 1); else save_config();
                snprintf(m, sizeof m, added < n ? "%d of %d playlists imported. There is no room for more." : n > 1 ? "%d playlists imported from the USB drive." : "Playlist imported from the USB drive.", added, n);
                say(m); return;
            }
        }
        snprintf(p, sizeof p, "%s/playlist.m3u", d);
        f = fopen(p, "rb");
        if (f) {
            char *b = malloc(65536), name[40]; size_t got; int bad; FILE *o; Source s;
            memset(&s, 0, sizeof s); s.type = SRC_M3U;
            if (into < 0) snprintf(name, sizeof name, "playlist-%d.m3u", free_id()); else snprintf(name, sizeof name, "%s", lists[into].url + strlen(plat_data_dir));
            o = save_open(name); bad = !o || !b;
            while (!bad && (got = fread(b, 1, 65536, f)) > 0) bad = fwrite(b, 1, got, o) != got;
            bad |= ferror(f);
            fclose(f); free(b);
            if (bad) {             /* a copy from before stays */
                if (o) { fclose(o); snprintf(p, sizeof p, "%s.new", name); remove(path(p)); }
                say("Could not copy the playlist."); return;
            }
            save_close(o, name);
            snprintf(s.url, sizeof s.url, "%s", path(name));
            if (into < 0) use_list(add_list(&s), 1); else if (into == cur) use_list(cur, 1);
            say("Playlist copied from the USB drive."); return;
        }
    }
    say(into < 0 ? "No celltv.txt or playlist.m3u found on a USB drive." : "No playlist.m3u found on a USB drive.");
}

/* ---- settings ---- */
enum { S_END, S_PLAYLISTS, S_LOOK, S_PLAY, S_SOUND, S_SCREEN, S_UPDATES, S_MINE, S_ADD, S_RELOAD, S_CERT, S_XTREAM, S_M3U, S_USB, S_USE, S_RENAME, S_EDIT, S_REMOVE,
       S_THEME, S_LIGHT, S_DARK, S_ACCENT, S_ICONS, S_ANIM, S_MINI, S_NEXT, S_VOLUME, S_DB, S_SOUNDS, S_FIT, S_TV, S_UPDATE, S_AUTO, S_ABOUT,
       S_LINK, S_WEB, S_IP, S_ROUTER, S_DNS, S_PLAN, S_HEAT, S_SYSTEM, S_TVMODE, S_SPACE, S_MEMORY, S_VERSION, S_LIST };      /* S_LIST + i: a saved playlist */
_Static_assert(MAXLISTS >= 8, "arrays for rows have this size");
static const struct { const char *title; int up; uint8_t row[13]; } pages[NPAGE] = {      /* up: where Back leads */
    [PG_SETUP]   = { "", PG_SETUP, { S_XTREAM, S_M3U, S_USB, S_FIT, S_TV } },
    [PG_ROOT]    = { "Settings", PG_ROOT, { S_PLAYLISTS, S_LOOK, S_PLAY, S_SOUND, S_SCREEN, S_UPDATES, S_ABOUT } },
    [PG_LISTS]   = { "Playlists", PG_ROOT, { S_MINE, S_ADD, S_RELOAD, S_CERT } },
    [PG_MINE]    = { "My playlists", PG_LISTS, { S_END } },
    [PG_ONE]     = { "", PG_MINE, { S_USE, S_RELOAD, S_RENAME, S_EDIT, S_REMOVE } },
    [PG_ADD]     = { "Add a playlist", PG_LISTS, { S_XTREAM, S_M3U, S_USB } },
    [PG_LOOK]    = { "Appearance", PG_ROOT, { S_THEME, S_LIGHT, S_DARK, S_ACCENT, S_ICONS, S_ANIM } },
    [PG_PLAY]    = { "Playback", PG_ROOT, { S_MINI, S_NEXT } },
    [PG_SOUND]   = { "Sound", PG_ROOT, { S_VOLUME, S_DB, S_SOUNDS } },
    [PG_SCREEN]  = { "Screen", PG_ROOT, { S_FIT, S_TV } },
    [PG_UPDATES] = { "Updates", PG_ROOT, { S_UPDATE, S_AUTO } },
    [PG_ABOUT]   = { "Information", PG_ROOT, { S_LINK, S_WEB, S_IP, S_ROUTER, S_DNS, S_PLAN, S_HEAT, S_SYSTEM, S_TVMODE, S_SPACE, S_MEMORY, S_VERSION } } };
/* opens: a page. value: to go through with left and right. help: for the card next to it */
static const struct { const char *name; int opens, value; const char *help; } sets[S_LIST] = {
    [S_PLAYLISTS] = { "Playlists", PG_LISTS, 0, "Switch between your TV providers and playlists, add new ones, or reload the channels." },
    [S_LOOK]   = { "Appearance", PG_LOOK, 0, "Light or dark mode, the accent colour, channel icons and animations." },
    [S_PLAY]   = { "Playback", PG_PLAY, 0, "The mini player, and what happens at the end of an episode." },
    [S_SOUND]  = { "Sound", PG_SOUND, 0, "The volume of what you watch, and the sounds of the menu." },
    [S_SCREEN] = { "Screen", PG_SCREEN, 0, "For televisions that cut off the edges or show the picture too wide or too thin." },
    [S_UPDATES] = { "Updates", PG_UPDATES, 0, "Get the newest version of CellTV." },
    [S_MINE]   = { "My playlists", PG_MINE, 0, "Everything you have added. Switch to another one here, or rename, change and remove them." },
    [S_ADD]    = { "Add a playlist", PG_ADD, 0, "Log in to a provider, type an address or import from a USB drive. The ones you have now stay." },
    [S_RELOAD] = { "Reload channels", 0, 0, "Gets the channel list again, with anything your provider has added. Icons are downloaded again too." },
    [S_CERT]   = { "Allow untrusted HTTPS certificates", 0, 1, "Connects even if a server cannot prove who it is. This is less secure, so only turn it on if your provider does not work without it." },
    [S_XTREAM] = { "Log in with Xtream Codes", 0, 0, "Sign in with the server address, username and password from your TV provider." },
    [S_M3U]    = { "Enter a playlist address (M3U)", 0, 0, "Type the web address of a playlist, often ending in .m3u or .m3u8." },
    [S_USB]    = { "Import from a USB drive", 0, 0, "Reads celltv.txt or playlist.m3u from a USB drive, so you don't have to type long addresses with the controller." },
    [S_USE]    = { "Use this playlist", 0, 0, "Switches to this playlist and loads its channels." },
    [S_RENAME] = { "Rename", 0, 0, "Give it a name that you recognise." },
    [S_EDIT]   = { NULL, 0, 0, NULL },
    [S_REMOVE] = { "Remove", 0, 0, "Removes this playlist from CellTV together with its favourites and what you viewed. Nothing changes at your provider." },
    [S_THEME]  = { "Theme", 0, 1, "Scheduled is light during the day and dark at night, at the times you choose." },
    [S_LIGHT]  = { "Light mode starts", 0, 1, "The time of day when light mode begins, by the clock of your PS3." },
    [S_DARK]   = { "Dark mode starts", 0, 1, "The time of day when dark mode begins, by the clock of your PS3." },
    [S_ACCENT] = { "Accent colour", 0, 1, "The colour of the highlight, the titles and the logo." },
    [S_ICONS]  = { "Channel icons", 0, 1, "Shows the logo of each channel in the lists. The first time, they take a moment to appear. Turn them off if the lists feel slow." },
    [S_ANIM]   = { "Animations", 0, 1, "Smooth movements and fades. Turn them off if the menu feels slow." },
    [S_MINI]   = { "Mini player", 0, 1, "Going back from a channel keeps it playing in a small picture while you use the menus. Off stops the channel instead." },
    [S_NEXT]   = { "Next episode by itself", 0, 1, "At the end of an episode the next one starts after ten seconds." },
    [S_VOLUME] = { "Volume", 0, 1, "How loud channels, movies and series play. You can also change it while you watch." },
    [S_DB]     = { "Advanced volume (dB)", 0, 1, "Shows the volume in decibels instead of percent, and goes up to +12 dB, which is louder than the original. Good for channels that are too quiet." },
    [S_SOUNDS] = { "Menu sounds", 0, 1, "How loud the sounds are as you move through the menus, or off. They never play while you watch something." },
    [S_FIT]    = { "Screen size", 0, 0, "Makes all of CellTV smaller, including the picture. Use this if your TV cuts off the edges." },
    [S_TV]     = { "Aspect ratio", 0, 1, "Automatic follows the display settings of the PS3. Change this if the picture looks too wide or too thin on every channel." },
    [S_UPDATE] = { NULL, 0, 0, NULL },
    [S_AUTO]   = { "Look for updates at start", 0, 1, "Looks for a new version each time CellTV starts and tells you if there is one. It never installs anything by itself." },
    [S_ABOUT]  = { "Information", PG_ABOUT, 0, "Your network, your subscription and your PS3 at a glance. Good to look at when something does not work." },
    [S_LINK]   = { "Network", 0, 0, "How your PS3 is connected to your router. With Wi-Fi, a signal below 50% can make channels stop and load. A cable is always better." },
    [S_WEB]    = { "Internet", 0, 0, NULL },
    [S_IP]     = { "IP address", 0, 0, "The address of your PS3 in your home network. You need it for FTP, for example." },
    [S_ROUTER] = { "Router", 0, 0, "The address of your router. Opening it in a browser usually shows the router's settings." },
    [S_DNS]    = { "DNS server", 0, 0, "Finds the servers of your channels by their names. If names are not found, try another one in the network settings of your PS3." },
    [S_PLAN]   = { "Subscription", 0, 0, "What your provider says about your login: when it ends, and how many devices can watch at the same time." },
    [S_HEAT]   = { "Temperature", 0, 0, "The two main chips of your PS3. Up to about 75 °C is normal. Above 80 °C, look for dust and give it more air." },
    [S_SYSTEM] = { "System software", 0, 0, "The version of the software on your PS3." },
    [S_TVMODE] = { "Video output", 0, 0, "What your PS3 sends to the TV. To change it, close CellTV and go to Settings, Display Settings, Video Output Settings on your PS3." },
    [S_SPACE]  = { "Free space", 0, 0, "What is left on the hard drive. CellTV itself needs very little: at most 32 MB for channel icons." },
    [S_MEMORY] = { "Free memory", 0, 0, "What CellTV could still use at the moment. Very large channel lists need more of it." },
    [S_VERSION] = { APP_NAME, 0, 0, "The version you are using. You can look for a newer one under Updates." } };
/* what is on the information page: asked for once a second while it is on the screen */
static char about[NABOUT][48]; static int64_t about_t;
static int about_of(int i) { return i == S_LINK ? ABOUT_LINK : i == S_IP ? ABOUT_IP : i == S_ROUTER ? ABOUT_ROUTER : i == S_DNS ? ABOUT_DNS : i == S_HEAT ? ABOUT_HEAT : i == S_SYSTEM ? ABOUT_SYSTEM : i == S_TVMODE ? ABOUT_SCREEN : i == S_SPACE ? ABOUT_SPACE : i == S_MEMORY ? ABOUT_MEMORY : -1; }
static int psel[NPAGE], one, sure;             /* one: the playlist on PG_ONE. sure: Remove was pressed once */

/* What is on the page now; returns the number of rows. */
static int set_rows(int *id)
{
    int i, n = 0; const uint8_t *r = pages[page].row;
    if (page == PG_MINE) { for (i = 0; i < nlists; i++) id[i] = S_LIST + i; return nlists; }
    for (; *r; r++) if (!((*r == S_LIGHT || *r == S_DARK) && theme != TH_TIMED) && !(*r == S_USE && one == cur) && !(*r == S_RELOAD && page == PG_ONE && one != cur) && !(about_of(*r) >= 0 && !about[about_of(*r)][0]) && !(*r == S_PLAN && !account[0])) id[n++] = *r;
    return n;
}

/* The text of an entry, and what stands at its right end. */
static const char *set_name(int i, char *right, size_t rsz)
{
    static char b[80]; UpdateInfo u; int w, h; size_t n;
    right[0] = 0;
    if (i >= S_LIST) { if (i - S_LIST == cur) snprintf(right, rsz, "In use"); return lists[i - S_LIST].name; }
    switch (i) {
    case S_PLAYLISTS: snprintf(right, rsz, "%s", lists[cur].name); break;
    case S_MINE: snprintf(right, rsz, "%d saved, using %s", nlists, lists[cur].name); break;
    case S_TV: case S_SCREEN: case S_FIT:
        if (i != S_FIT) snprintf(right, rsz, tv ? "%s" : "Automatic (%s)", tvname[tv ? tv : app_shape_usual < 1.5f ? TV_4_3 : TV_16_9]);
        if (i == S_TV) break;
        n = strlen(right); app_screen_size(&w, &h);
        snprintf(right + n, rsz - n, w == h ? "%s%d%%" : "%s%d%% x %d%%", n ? ", " : "", w, h);
        break;
    case S_SOUND: snprintf(right, rsz, "%s", silent() ? "" : "Volume "); n = strlen(right); vol_text(right + n, rsz - n); break;
    case S_VOLUME: vol_text(right, rsz); break;
    case S_SOUNDS: if (snd_vol) snprintf(right, rsz, "%d%%", snd_vol); else snprintf(right, rsz, "Off"); break;
    case S_LOOK: snprintf(right, rsz, "%s, %s", themename[theme], accents[accent].name); break;
    case S_THEME: snprintf(right, rsz, "%s", themename[theme]); break;
    case S_LIGHT: time_text(right, rsz, light_from); break;
    case S_DARK: time_text(right, rsz, dark_from); break;
    case S_ACCENT: snprintf(right, rsz, "%s", accents[accent].name); break;
    case S_ICONS: case S_ANIM: case S_MINI: case S_NEXT: case S_DB: case S_AUTO: case S_CERT: snprintf(right, rsz, "%s", (i == S_DB ? opt_db : i == S_ICONS ? opt_icons : i == S_ANIM ? opt_anim : i == S_MINI ? opt_mini : i == S_NEXT ? opt_next : i == S_AUTO ? opt_update : net_insecure) ? "On" : "Off"); break;
    case S_WEB:
        if (web.busy || !web.ms) snprintf(right, rsz, "Testing…"); else if (web.ms < 0) snprintf(right, rsz, "Not working"); else snprintf(right, rsz, "Working, %d ms", web.ms);
        break;
    case S_PLAN: {
        long end = 0, most = 0; sscanf(account, "%ld %ld", &end, &most);
        if (end > 0) { time_t t = end; strftime(right, rsz, end < utc() ? "Ended %d %b %Y" : "Until %d %b %Y", gmtime(&t)); } else snprintf(right, rsz, "Active");
        n = strlen(right); if (most > 0) snprintf(right + n, rsz - n, most == 1 ? ", 1 device" : ", %ld devices", most);
        break;
    }
    case S_VERSION: snprintf(right, rsz, APP_VERSION); break;
    case S_REMOVE: if (sure) return "Press " I_CROSS "again to remove it"; break;
    case S_EDIT: return from_usb(&lists[one]) ? "Copy again from a USB drive" : lists[one].type == SRC_XTREAM ? "Change the login" : "Change the address";
    case S_UPDATES: case S_UPDATE:
        update_info(&u);
        snprintf(right, rsz, "%s", u.state == UP_CHECKING ? "Checking…" : u.state == UP_CURRENT ? "Up to date" : "");
        if (i == S_UPDATES) { if (u.state == UP_AVAILABLE) snprintf(right, rsz, "Version %s", u.version); break; }
        if (u.state == UP_AVAILABLE) { snprintf(b, sizeof b, "Install version %s", u.version); return b; }
        if (u.state == UP_LOADING) { snprintf(b, sizeof b, "Installing version %s", u.version); snprintf(right, rsz, "%d%%", u.percent); return b; }
        return u.state == UP_DONE ? "Close CellTV to finish the update" : "Check for updates";
    }
    if (about_of(i) >= 0) snprintf(right, rsz, "%s", about[about_of(i)]);
    if (sets[i].opens) { n = strlen(right); snprintf(right + n, rsz - n, "%s\xE2\x80\xBA", n ? "  " : ""); }
    return sets[i].name;
}
static void set_help(int i, char *o, size_t n)
{
    UpdateInfo u; const char *s = i < S_LIST ? sets[i].help : NULL;
    if (i >= S_LIST) {
        const Source *p = &lists[i - S_LIST]; char h[80], e[48] = ""; int now = i - S_LIST == cur;
        server_name(p, h, sizeof h);
        if (now && atol(account) > 0) { time_t x = atol(account); strftime(e, sizeof e, " Subscription ends %d %b %Y.", gmtime(&x)); }
        snprintf(o, n, "%s%s%s.%s Press %s" I_SQUARE "to rename, change or remove it.", p->type == SRC_XTREAM ? "Xtream Codes login" : from_usb(p) ? "Playlist from a USB drive" : "Playlist", h[0] ? " at " : "", h, e, now ? "" : I_CROSS "to use it, or ");
        return;
    }
    if (i == S_WEB) {
        const char *e = web.ms < 0 && !web.busy ? web.err : "Asks a server on the internet and measures how long the answer takes."; int f = strcspn(e, "\n");
        snprintf(o, n, "%.*s Press " I_CROSS "to test again.%s", f, e, e + f); return;
    }
    if (i == S_EDIT) s = from_usb(&lists[one]) ? "Reads playlist.m3u from a USB drive again. Your favourites stay." : "For a new password or address. Your favourites stay.";
    if (i == S_UPDATE) {
        update_info(&u);
        s = u.state == UP_AVAILABLE ? "Downloads and installs the new version. Your channels and settings stay." : u.state == UP_DONE ? "The new version is used the next time you start CellTV." : "Looks for a new version of CellTV now. You decide whether to install it.";
    }
    snprintf(o, n, "%s", s);
}
static int up_asked;                            /* the user pressed the button, so report the result */
static int64_t up_due;                          /* when to look for updates by itself, or 0 */
static void about_ask(void) { int i; for (i = 0; i < NABOUT; i++) plat_about(i, about[i], sizeof about[i]); about_t = now_us(); dirty = 1; }
static void set_open(int to) { if (changed) save_config(); if (to == PG_ABOUT) { about_ask(); if (!web.busy) web.ms = 0; } if (to != pages[page].up) psel[to] = to == PG_MINE ? cur : 0; page = to; sure = 0; }
/* The list on the screen could not be loaded */
static int trouble_here(void) { int k = tab == TAB_SETTINGS ? -1 : shown_kind(); return k >= 0 && !job && loaderr[k][0]; }
/* To the page of the playlist in use, where its login or address can be changed */
static void playlist_open(void)
{
    if (!nlists) return;
    scr = SCR_BROWSE; find_end(); tab = TAB_SETTINGS; col = 1; go_in = 0;
    one = cur; page = PG_MINE; psel[PG_MINE] = cur; set_open(PG_ONE);
}
static void set_act(int i)
{
    UpdateInfo u;
    if (sets[i].opens) { set_open(sets[i].opens); return; }
    if (about_of(i) >= 0 || i == S_PLAN || i == S_VERSION) { dead_end = 1; return; }      /* only to look at */
    switch (i) {
    case S_XTREAM: form_start(F_XTREAM, -1); break;
    case S_M3U: form_start(F_M3U, -1); break;
    case S_USB: usb_import(-1); break;
    case S_USE: use_list(one, 1); break;
    case S_RENAME: form_start(F_RENAME, one); break;
    case S_EDIT: if (from_usb(&lists[one])) usb_import(one); else form_start(lists[one].type == SRC_XTREAM ? F_XTREAM : F_M3U, one); break;
    case S_REMOVE: if (sure) { set_open(PG_MINE); remove_list(one); psel[PG_MINE] = cur; } else sure = 1; break;
    case S_RELOAD: icons_refresh(); source_changed(1); break;
    case S_WEB: if (!web.busy) web.ms = 0; break;
    case S_FIT: fitting = 1; app_screen_size(&size_w, &size_h); break;
    case S_UPDATE:
        update_info(&u); up_asked = 1; up_due = 0;
        if (u.state == UP_DONE) app_quit = 1;
        else if (u.state == UP_AVAILABLE) update_install();
        else if (u.state != UP_LOADING && u.state != UP_CHECKING) update_check();
    }
}
static void set_value(int i, int step)
{
    changed = 1;
    switch (i) {
    case S_THEME: theme = wrapi(theme, step, NTHEME); break;
    case S_LIGHT: light_from = (light_from + step * 15 + 1440) % 1440; break;
    case S_DARK: dark_from = (dark_from + step * 15 + 1440) % 1440; break;
    case S_ACCENT: accent = wrapi(accent, step, NACCENT); break;
    case S_ANIM: opt_anim = !opt_anim; break;
    case S_MINI: opt_mini = !opt_mini; break;
    case S_NEXT: opt_next = !opt_next; break;
    case S_SOUNDS: snd_vol = limit(snd_vol + step * 10, 0, 100); snd_apply(); break;
    case S_VOLUME: vol_step(step); break;
    case S_DB: vol_switch(); break;
    case S_TV: tv = wrapi(tv, step, NTV); break;
    case S_AUTO: opt_update = !opt_update; break;
    case S_CERT: net_insecure = !net_insecure; break;
    case S_ICONS:
        opt_icons = !opt_icons; icons_told = icons_failed = 0;
        if (opt_icons && cat[0].loaded && !cat[0].with_icons) { icons_told = 1; say("Getting the icons for your channels."); }
        break;
    }
    look_update(0);
}
static void set_input(unsigned k)
{
    int id[MAXLISTS], n = set_rows(id), row = psel[page], d = (k & K_DOWN ? 1 : 0) - (k & K_UP ? 1 : 0), step = (k & (K_RIGHT | K_OK) ? 1 : 0) - (k & K_LEFT ? 1 : 0);
    if (d) { psel[page] = wrapi(row, d, n); sure = 0; }
    else if ((k & K_BACK) || (page == PG_ROOT && (k & K_LEFT))) { if (page == PG_ROOT) col = 0; else set_open(pages[page].up); }
    else if (page == PG_MINE) {
        if (k & K_SQUARE) { one = row; set_open(PG_ONE); }
        else if (k & K_OK) { if (row != cur) use_list(row, 1); else { tab = TAB_LIVE; col = 0; page = PG_ROOT; } }
    }
    else if (sets[id[row]].value) { if (step) set_value(id[row], step); }
    else if ((k & K_OK) || ((k & K_RIGHT) && sets[id[row]].opens)) set_act(id[row]);
}

/* Tells the user about updates, but never while something is playing. */
static void update_poll(void)
{
    static int last = UP_NONE, told; UpdateInfo u; char m[300];
    /* the channel list comes first: loading both at once would take longer */
    if (up_due && now_us() > up_due && !job && scr != SCR_PLAY) { up_due = 0; if (opt_update) update_check(); }
    update_info(&u);
    if (u.state != last || u.state == UP_LOADING) { static int pct; if (u.state != last || u.percent != pct) dirty = 1; pct = u.percent; }
    if (scr == SCR_PLAY) return;
    if (u.state == UP_AVAILABLE && last != u.state && (!told || up_asked)) {
        snprintf(m, sizeof m, "Version %s is available. %s", u.version, scr == SCR_SETUP ? "You can install it later." : up_asked ? u.notes : "You can install it under Settings, Updates.");
        say(m); told = 1;
    } else if (u.state == UP_FAILED && last != u.state && up_asked) say(u.msg);
    else if (u.state == UP_DONE && last != u.state) say("The update is installed. Close CellTV and start it again to use it.");
    if (u.state != last && u.state != UP_CHECKING && u.state != UP_LOADING) up_asked = 0;
    last = u.state;
}

/* ---- picture and sound ---- */
/* the picture and the area it was shown in last, to compare shapes */
static Frame last_f; static int last_w, last_h; static float last_shape;

static void place(const Frame *f, int mode, int sw, int sh, float shape, Place *p)
{
    /* both shapes measured on the real screen, whose pixels are not always square */
    float dar = mode == PIC_16_9 ? 16.f / 9 : mode == PIC_4_3 ? 4.f / 3 : mode == PIC_STRETCH ? shape : f->dar, w = sw, h = sh, lines = f->interlaced && f->h > 400 ? f->h / 2 : f->h;
    /* 14:9 lies halfway between 4:3 and 16:9; a zoom of 4/3 turns one into the other */
    float zoom = mode == PIC_14_9 ? 7.f / 6 : mode == PIC_ZOOM ? 4.f / 3 : 1;
    if ((dar > shape) != (mode == PIC_FILL)) h = sh * shape / dar; else w = sw * dar / shape;
    w *= zoom * (mode == PIC_WIDE ? 4.f / 3 : 1) * pic_w * .01f; h *= zoom * pic_h * .01f;
    p->fx = p->fy = 0; p->fw = f->w; p->fh = lines;
    /* what does not fit is left out on both sides alike; the graphics chip wants to begin at every 16th pixel */
    if (w > sw) { p->fw = (int)(f->w * sw / w + .5f); p->fx = ((f->w - p->fw) / 2 + 8) & ~15; if (p->fx + p->fw > f->w) p->fx -= 16; if (p->fx < 0) p->fx = 0; w = sw; }
    if (h > sh) { p->fh = (int)(lines * sh / h + .5f); p->fy = ((int)lines - p->fh) / 2; h = sh; }
    p->w = (int)(w + .5f) & ~3; p->h = (int)(h + .5f) & ~3; p->x = (sw - p->w) / 2; p->y = (sh - p->h) / 2;
}
void app_place(const Frame *f, int sw, int sh, float shape, Place *p)
{
    last_f = *f; last_w = sw; last_h = sh; last_shape = shape;
    place(f, pic, sw, sh, shape, p);
}

/* The first shape that looks like this one with what is on the screen now. Many do: a 16:9 channel on a
 * 16:9 television has nothing to fill or to stretch. */
static int same_as(int mode)
{
    int i; Place a, b;
    if (!last_w || !last_f.w || !(last_f.dar > 0)) return mode;
    place(&last_f, mode, last_w, last_h, last_shape, &a);
    for (i = 0; i < mode; i++) {
        place(&last_f, i, last_w, last_h, last_shape, &b);
        if (abs(a.w - b.w) <= 8 && abs(a.h - b.h) <= 8 && abs(a.fw - b.fw) <= last_f.w / 100 && abs(a.fh - b.fh) <= last_f.h / 100) return i;
    }
    return mode;
}

#define TOAST_TIME 3000000
/* L2: the next shape that makes a difference */
static void next_shape(void)
{
    int i;
    for (i = 0; i < NPIC; i++) { pic = wrapi(pic, 1, NPIC); if (same_as(pic) == pic) break; }
    toast_until = now_us() + TOAST_TIME; tune_dirty = 1; toast_vol = 0;
}
static void louder(int d) { vol_step(d); toast_until = now_us() + TOAST_TIME * 2 / 3; tune_dirty = toast_vol = 1; }

static void tune_close(void)
{
    if (tune_dirty) { save_config(); if (tune_ms != notes_get(&delays, play_key())) { notes_put(&delays, play_key(), tune_ms); notes_save(&delays); } }
    tuning = tune_dirty = 0;
}
/* What there is to choose at the moment, in this order */
static int tune_cells(int *id)
{
    int i, n = 0, on;
    for (i = 0; i < NTUNE; i++) if (!(i == T_SUBS && play_kind == KIND_LIVE) && !(i == T_VOICE && player_sounds(NULL, &on) < 2)) id[n++] = i;
    return n;
}
static int tune_place(const int *id, int n) { int i; for (i = 0; i < n; i++) if (id[i] == tune_sel) return i; return 0; }
static void tune_input(unsigned k)
{
    int id[NTUNE], nc = tune_cells(id); SoundTrack sn[SOUNDS_MAX];
    int d = (k & K_UP ? 1 : 0) - (k & K_DOWN ? 1 : 0), ms = tune_ms, n, on, pics; SubTrack t[SUBS_MAX];
    if (k & (K_BACK | K_R2 | K_TRI | K_OK)) { tune_close(); bar_hide(); return; }
    if (k & (K_LEFT | K_RIGHT)) { tune_sel = id[wrapi(tune_place(id, nc), k & K_RIGHT ? 1 : -1, nc)]; tune_t0 = now_us(); }
    if (k & K_L2) { tune_sel = T_SHAPE; d = -1; }
    if (d) switch (tune_sel) {
    case T_SHAPE: pic = wrapi(pic, -d, NPIC); tune_t0 = now_us(); break;
    case T_WIDTH: pic_w = limit(pic_w + d, 50, 200); break;
    case T_HEIGHT: pic_h = limit(pic_h + d, 50, 200); break;
    case T_DELAY: ms = limit(ms + d * 50, -DELAY_MAX, DELAY_MAX); break;
    case T_BAR: bar_clear = limit(bar_clear + d * 20, 0, 100); break;
    case T_VOICE:
        n = player_sounds(sn, &on);
        if (n < 2) break;
        on = wrapi(on, -d, n);
        if (sn[on].lang[0] && strcmp(sn[on].lang, "und") && !sn[on].other) { snprintf(opt_voice, sizeof opt_voice, "%s", sn[on].lang); player_sounds_language(opt_voice); }
        player_sounds_choose(on); tune_t0 = now_us(); break;
    case T_SUBS:
        n = player_subs(t, &on, &pics);
        if (!n) break;
        on = wrapi(on + 1, -d, n + 1) - 1;
        snprintf(opt_subs, sizeof opt_subs, "%s", on < 0 ? "" : t[on].lang);
        player_subs_choose(on); player_subs_language(opt_subs); tune_t0 = now_us(); break;
    }
    if (k & K_SQUARE) { pic = PIC_ORIGINAL; pic_w = pic_h = 100; ms = bar_clear = 0; }
    if (ms != tune_ms) player_delay(tune_ms = ms);
    if (d || (k & K_SQUARE)) tune_dirty = 1;
}

static void fit_input(unsigned k)
{
    int w = (k & K_RIGHT ? 1 : 0) - (k & K_LEFT ? 1 : 0), h = (k & K_UP ? 1 : 0) - (k & K_DOWN ? 1 : 0);
    size_w = limit(size_w + w, 70, 100); size_h = limit(size_h + h, 70, 100);
    if (k & K_SQUARE) size_w = size_h = app_size_usual;
    if (!(k & (K_OK | K_BACK))) return;
    /* unchanged: keep following the screen */
    if (size_w == app_size_usual && size_h == app_size_usual) size_w = size_h = 0;
    fitting = 0; save_config();
}

/* ---- input ---- */
static int bar_wanted(int64_t t)
{
    if (tuning) return 1;
    if (bar_off) return 0;
    return t < bar_until || last_state == PL_ENDED || (last_state == PL_BUFFERING && buffering_since && t - buffering_since > 700000);
}
static int64_t clear_until;                    /* until then, a second press clears what was viewed */
static void press(unsigned k)
{
    int d = (k & K_DOWN ? 1 : 0) - (k & K_UP ? 1 : 0);
    if (fitting) { fit_input(k); return; }
    if (scr == SCR_PLAY) {
        PlayerInfo p; int seek, n, shown = bar_wanted(now_us());
        player_info(&p);
        if (tuning && p.state == PL_ERROR) tune_close();
        if (tuning) { tune_input(k); return; }
        if ((k & K_BACK) && p.state == PL_ENDED && ep_next()) { stop_play(); epsel++; return; }
        if (k & K_BACK) { mini_begin(); if (mini) scr = play_back; else stop_play(); return; }
        if ((k & K_R2) && p.state != PL_ERROR) { tuning = 1; tune_sel = 0; tune_t0 = now_us(); toast_until = 0; return; }
        if ((k & K_L2) && p.state != PL_ERROR) { next_shape(); return; }
        n = play_kind == KIND_LIVE ? (k & K_RIGHT ? 1 : 0) - (k & K_LEFT ? 1 : 0) : -d;        /* films skip with left and right */
        if (n) { louder(n); return; }
        if ((k & K_TRI) || (play_kind == KIND_LIVE && (k & K_OK) && p.state != PL_ERROR)) { if (shown) bar_hide(); else bar_show(); return; }
        if ((k & K_START) && play_kind == KIND_LIVE && p.state != PL_ERROR) { guide_open(&play); return; }
        bar_show();
        if ((k & K_SELECT) && p.state == PL_ERROR && p.refused) { stop_play(); playlist_open(); return; }
        if (k & K_SELECT) stats = !stats;
        if ((k & K_SQUARE) && ep_next()) { ep_go(); return; }
        if ((k & K_SQUARE) && play_back == SCR_BROWSE) toggle_fav(play_list, &play);
        if (play_kind == KIND_LIVE) {
            if (k & K_UP) zap(-1); else if (k & K_DOWN) zap(1);
            else if (k & (K_L1 | K_R1)) last_channel();
            else if (k & K_OK) start_play(&play, play_list, play_back);      /* after an error */
            return;
        }
        if (k & (K_OK | K_START)) { if (p.state == PL_ERROR) start_play(&play, play_list, play_back); else if (p.state != PL_ENDED) player_pause(!p.paused); else if (ep_next()) ep_go(); else stop_play(); if (p.state == PL_ENDED) return; }
        seek = k & K_LEFT ? -10 : k & K_RIGHT ? 30 : k & K_L1 ? -300 : k & K_R1 ? 300 : 0;
        if (seek && p.seekable) player_seek(p.pos + seek * 1000000LL);
        else if (seek) say("You cannot skip within this file.");
        return;
    }
    if (mini == MINI_GROWS) return;
    if (mini && (k & K_L2)) { mini_grow(); return; }
    if (mini && (k & K_R2)) { mini_close(); return; }
    if (scr == SCR_GUIDE) {
        int back = sched.back;
        if (d) sched.sel = wrapi(sched.sel, d, sched.g.n);
        if (k & (K_L1 | K_R1)) sched.sel = clampi(sched.sel + (k & K_R1 ? 10 : -10), sched.g.n);
        if (!(k & (K_BACK | K_LEFT | K_OK | K_START))) return;
        if (mini && back == SCR_PLAY && !job) { mini_grow(); return; }
        if (job && job->type == JOB_GUIDE) { job_drop(); sched.id[0] = 0; }
        scr = back;
        if (scr == SCR_PLAY && mini) mini_full(); else if (scr == SCR_PLAY) bar_show(); else if (k & K_OK) activate(isel[tab]);
        return;
    }
    if ((k & K_SELECT) && scr != SCR_SETUP) {              /* straight to the settings, from anywhere */
        if (job && job->type == JOB_EPISODES) { job_drop(); notice_until = 0; }      /* they would take over the screen */
        if (scr == SCR_BROWSE && trouble_here()) { playlist_open(); return; }
        scr = SCR_BROWSE; find_end(); tab = TAB_SETTINGS; col = 1; go_in = 0; set_open(PG_ROOT); return;
    }
    if (scr == SCR_SETUP || (scr == SCR_BROWSE && tab == TAB_SETTINGS && col)) { set_input(k); return; }
    if (scr == SCR_EPISODES) {
        if (d) epsel = wrapi(epsel, d, eps.nitems);
        if (k & K_L1) epsel = clampi(epsel - 10, eps.nitems);
        if (k & K_R1) epsel = clampi(epsel + 10, eps.nitems);
        if (k & (K_BACK | K_LEFT)) { scr = SCR_BROWSE; return; }
        if ((k & K_OK) && eps.nitems) start_play(&eps.items[epsel], KIND_SERIES, SCR_EPISODES);
        return;
    }
    /* browse */
    build_view();
    if (tab == TAB_RECENT && col && (k & K_R2)) {
        if (!recent.n) return;
        if (now_us() > clear_until) { say("Press " I_R2 "again to clear all channels, movies and series you viewed."); clear_until = notice_until; return; }
        keys_clear(&recent); keys_save(&recent); gen++; clear_until = 0; col = 0; say("Recently viewed is empty now."); return;
    }
    if (clear_until) { if (now_us() < clear_until) notice_until = 0; clear_until = 0; }        /* something else was pressed */
    if (k & (K_UP | K_DOWN | K_LEFT)) go_in = 0;
    if ((k & K_TRI) && tab < TAB_FAV && cat[tab].nitems) {
        static char title[40];
        snprintf(title, sizeof title, "Search %s", tabname[tab]);
        form = F_SEARCH; plat_text_begin(title, finding ? find : "", TEXT_NAME); return;
    }
    if (finding && (k & (K_LEFT | K_BACK))) { find_end(); return; }
    if (k & K_START) {
        int kd; Item *it = col == 2 && tab != TAB_SETTINGS && isel[tab] < nview ? vitem(isel[tab], &kd) : NULL;
        if (it && kd == KIND_LIVE) guide_open(it);
        return;
    }
    if ((k & K_OK) || ((k & K_RIGHT) && col < 2)) { if (!ahead()) { dead_end = 1; return; } go_in = !nview; }     /* pressed while it still loads: open it when it is there */
    if (k & K_LEFT) { if (col == 2 && tab == TAB_FAV) col = 0; else if (col) col--; }
    if (k & K_RIGHT) { if (tab == TAB_SETTINGS) col = 1; else if (tab == TAB_FAV) col = nview ? 2 : 0; else if (col == 0 ? groups() : col == 1 && nview) { col++; go_in = 0; } }
    if (k & K_BACK) { if (col) col = col == 2 && tab == TAB_FAV ? 0 : col - 1; }
    if (tab == TAB_SETTINGS && col) return;
    if (col == 0) {
        if (d) { tab = wrapi(tab, d, NTABS); tab_t0 = now_us(); }
        else if (k & K_OK) {
            if (tab == TAB_SETTINGS) col = 1;
            else if (tab == TAB_FAV) col = nview ? 2 : 0;
            else if (groups()) { col = 1; go_in = 0; }
            else if (!job && src.type) { if (tab == 0) source_changed(1); loaderr[tab][0] = 0; }
        }
    } else if (col == 1) {
        int n = groups(), o = gsel[tab], kind;
        if (d) gsel[tab] = wrapi(gsel[tab], d, n);
        if (k & K_L1) gsel[tab] = clampi(gsel[tab] - 10, n);
        if (k & K_R1) gsel[tab] = clampi(gsel[tab] + 10, n);
        if (o != gsel[tab]) { isel[tab] = 0; tab_t0 = now_us(); }
        if (k & K_OK) {
            build_view(); kind = shown_kind();
            if (nview) col = 2;
            else if (!job && loaderr[kind][0]) { if (kind == KIND_LIVE) source_changed(0); loaderr[kind][0] = 0; }      /* once more */
        }
    } else {
        if (d) isel[tab] = wrapi(isel[tab], d, nview);
        if (k & K_L1) isel[tab] = clampi(isel[tab] - 12, nview);
        if (k & K_R1) isel[tab] = clampi(isel[tab] + 12, nview);
        if (k & K_SQUARE && nview) { int kd; Item *it = vitem(isel[tab], &kd); toggle_fav(kd, it); build_view(); if (!nview) col = 0; }
        else if (k & K_TRI && tab == TAB_RECENT && nview) {
            int kd, at; Item *it = vitem(isel[tab], &kd);
            if (!(at = keys_find(&recent, kd, it))) return;
            keys_delete(&recent, at - 1); keys_save(&recent); gen++; say("Removed from recently viewed.");
            build_view(); if (!nview) col = recent.n > 0;
        }
        else if (k & K_OK) activate(isel[tab]);
    }
}

/* Changes with everything a button can move or set in the menus. */
static unsigned situation(void)
{
    const int v[] = { scr, tab, col, page, psel[page], gsel[tab], isel[tab], finding, epsel, sched.sel, fav.gen, recent.gen, fitting, size_w, size_h, theme, accent, light_from, dark_from, tv,
                      opt_anim, snd_vol, vol, vol_db, opt_db, opt_update, opt_icons, net_insecure };
    unsigned h = 0; size_t i;
    for (i = 0; i < sizeof v / sizeof *v; i++) h = h * 1000003 + v[i];
    return h;
}

/* What the extra buttons of a remote control mean here, as buttons of the controller. */
static unsigned remote(unsigned k)
{
    unsigned o = k & (K_PLAY - 1); PlayerInfo p; int i, live = play_kind == KIND_LIVE;
    if (scr != SCR_PLAY) {
        if (k & K_PLAY) o |= K_OK;
        if (k & (K_REW | K_PREV | K_CH_UP)) o |= K_L1;
        if (k & (K_FWD | K_NEXT | K_CH_DOWN)) o |= K_R1;
        if (k & (K_MENU | K_HOME)) o |= K_SELECT;
        if (mini && (k & K_STOP)) o |= K_R2;
        return o;
    }
    player_info(&p);
    if (k & K_STOP) { stop_play(); return 0; }
    if (k & K_HOME) { tune_close(); o |= K_BACK; }
    if (k & K_INFO) o |= K_SELECT;
    if (k & K_MENU) o |= K_TRI;
    if (live && !tuning && (k & (K_CH_UP | K_PREV))) o |= K_UP;
    if (live && !tuning && (k & (K_CH_DOWN | K_NEXT))) o |= K_DOWN;
    if (!live && (k & K_NEXT)) o |= ep_next() && !tuning ? K_SQUARE : K_R1;
    if (!live && (k & K_PREV)) o |= K_L1;
    if (!live && !tuning && (k & K_REW)) o |= K_LEFT;
    if (!live && !tuning && (k & K_FWD)) o |= K_RIGHT;
    if (!tuning && ((k & K_PLAY) ? p.state == PL_ERROR || (!live && (p.paused || p.state == PL_ENDED)) : (k & K_PAUSE) && !live && p.state != PL_ERROR && p.state != PL_ENDED)) o |= K_OK;
    if ((k & (live ? K_AUDIO : K_AUDIO | K_SUBS)) && p.state != PL_ERROR) {
        if (!tuning) press(K_R2);
        tune_sel = k & K_SUBS ? T_SUBS : player_sounds(NULL, &i) > 1 ? T_VOICE : T_DELAY; tune_t0 = now_us(); dirty = 1;
    }
    return o;
}

void app_input(unsigned k)
{
    int watching = scr == SCR_PLAY || mini; unsigned was;
    if (k >= K_PLAY) k = remote(k);
    if (!k) return;
    dirty = 1; dead_end = 0; was = situation();
    press(k);
    if (dead_end) nudge_t0 = now_us();
    if (watching) return;
    if (dead_end) sounds_play(SND_BACK);
    else if (k & K_OK) sounds_play(SND_ENTER);
    else if (was != situation()) sounds_play(k & K_BACK ? SND_BACK : k & (K_SQUARE | K_TRI | K_R2 | K_SELECT | K_START) ? SND_ENTER : SND_MOVE);      /* silent at the end of the road */
}

/* ---- drawing ---- */
/* Movements follow the clock, not the number of pictures, so they last equally long when the console
 * is busy. Nothing is drawn while nothing moves. */
#define ROW 44
#define ROWS 12
static float dt;                              /* seconds since the last picture */
static int moving;                            /* something still moves: draw again next time */
static int fading;                            /* an icon appears: the same, but without hurry */
static int64_t now_t;

static float ease_out(float t) { if (t >= 1 || !opt_anim) return 1; if (t < 0) t = 0; t = 1 - t; return 1 - t * t * t; }
/* 0..1 since t0, over ms */
static float since(int64_t t0, int ms) { float t = (now_t - t0) / (ms * 1000.f); if (t < 1 && opt_anim) moving = 1; return ease_out(t); }
static void glide(float *v, float to, float tau, float snap)
{
    float d = to - *v;
    if (!opt_anim || fabsf(d) < snap) { *v = to; return; }
    *v += d * (1 - expf(-dt / tau)); moving = 1;
}

/* the place of an icon, and the icon as soon as it is there */
static void draw_icon(int x, int y, const IconView *v)
{
    static uint32_t blank[2][ICON_W * ICON_H]; int light = look_light; float a = v->pix ? opt_anim ? (now_t - v->at) / 160000.f : 1 : 0;
    if (!blank[light][0]) blank_icon(blank[light], light);
    if (a < 1) ui_image(x, y, ICON_W, ICON_H, blank[light], 1);
    if (!v->pix) return;
    if (a < 1) fading = 1;
    ui_image(x, y, ICON_W, ICON_H, v->pix, a);
}

/* A list with a highlight that slides and rows that scroll. at: where the list is for the user: still
 * AHEAD, HERE, or PAST, to the left of what is used now, which greys it a little. focus and past follow, from 0 to 1. */
enum { AHEAD = -1, HERE, PAST };
typedef struct { float pos, scroll, focus, past; int ready, sel, up; } List;      /* up: the last step went up */
static List l_tab, l_group, l_item, l_set, l_ep, l_guide;
typedef struct { const char *text; char right[100]; int star; } Row;
typedef void (*RowFn)(int i, Row *r);
typedef const char *(*IconFn)(int i);          /* address of a row's icon */

/* A press that leads nowhere: the highlight tries to go, and springs back. */
static int nudge(void)
{
    float t = (now_t - nudge_t0) / 340000.f;
    if (!nudge_t0 || t < 0 || t >= 1 || !opt_anim) return 0;
    moving = 1;
    return lroundf(15 * expf(-4 * t) * sinf(t * 9.42f));
}

static int first_row(int sel, int n) { int f = sel - ROWS / 2; if (f > n - ROWS) f = n - ROWS; return f < 0 ? 0 : f; }
static void move_list(List *l, int n, int sel, int at)
{
    int first = first_row(sel, n); float d;
    if (!l->ready) { l->pos = l->sel = sel; l->scroll = first; l->focus = at == HERE; l->past = at == PAST; l->up = 0; l->ready = 1; }
    if (sel != l->sel) { l->up = sel < l->sel; l->sel = sel; }
    d = sel - l->pos;
    if (fabsf(d) > ROWS * 1.5f) {              /* far away: arrive from two rows off instead of racing past thousands */
        l->pos = sel - (d > 0 ? 2 : -2); l->scroll = first - (d > 0 ? 2 : -2);
        if (l->scroll > n - ROWS) l->scroll = n - ROWS;
        if (l->scroll < 0) l->scroll = 0;
    }
    glide(&l->pos, sel, .045f, .01f); glide(&l->scroll, first, .06f, .01f); glide(&l->focus, at == HERE, .05f, .02f); glide(&l->past, at == PAST, .05f, .02f);
}

static void draw_row(int x, int y, int w, const Row *r, const IconView *v, uint32_t text, uint32_t dim, uint32_t mark)
{
    int rw = 0, tx = x + 16;
    if (v) { draw_icon(x + 8, y + (ROW - ICON_H) / 2, v); tx += ICON_W + 4; }
    if (r->right[0]) { rw = ui_text_w(18, r->right) + 12; ui_text(x + w - rw - 4, y + 13, 18, dim, r->right, 0); }
    if (r->star) { ui_text(tx, y + 10, 22, mark, "\xE2\x98\x85", 0); tx += 28; }
    ui_text(tx, y + 10, 23, text, r->text, x + w - tx - rw - 12);
}

static void draw_list(List *l, int x, int y, int w, int n, int sel, int at, RowFn fn, IconFn icon)
{
    Row row[ROWS + 1]; IconView iv[ROWS + 1]; int sc, hy, top, bot, i, first, m, h = ROWS * ROW, nx = at == HERE ? x + nudge() : x; uint32_t grey;
    move_list(l, n, sel, at);
    sc = (int)(l->scroll * ROW + .5f); hy = y + (int)(l->pos * ROW + .5f) - sc + 2; first = sc / ROW;
    for (m = 0; first + m < n && (first + m) * ROW - sc < h; m++) { row[m].right[0] = 0; row[m].star = 0; fn(first + m, &row[m]); }
    if (icon) {
        const char *url[ICONS_MAX]; int k, all = m;
        for (i = 0; i < m; i++) url[i] = icon(first + i);
        /* and the ones that come next: three pages ahead, one behind */
        for (k = 0; k < ROWS * 4 && all < ICONS_MAX; k++) {
            int away = k < ROWS * 3 ? k + 1 : ROWS * 3 - k - 1;
            if (l->up) away = -away;
            i = away > 0 ? first + m - 1 + away : first + away;
            if (i >= 0 && i < n) url[all++] = icon(i);
        }
        icons_view(url, all, m, iv);
    }
    ui_clip(x, y, w, h); grey = ui_mix(C_TEXT, C_DIM, l->past);
    for (i = 0; i < m; i++) { int ry = y + (first + i) * ROW - sc; if (ry + 2 != hy) draw_row(x, ry, w, &row[i], icon ? &iv[i] : NULL, grey, C_DIM, C_ACCTEXT); }
    /* the highlight covers the rows, then their text again in dark, only inside it */
    ui_clip(x - 16, y, w + 32, h);
    ui_round(nx, hy, w, ROW - 4, 8, ui_mix(C_PANEL, C_ACCENT, l->focus));
    top = hy < y ? y : hy; bot = hy + ROW - 4 > y + h ? y + h : hy + ROW - 4;
    if (bot > top) {
        uint32_t c = ui_mix(C_TEXT, C_ONACC, l->focus), c2 = ui_mix(C_DIM, C_ONACC, l->focus), c3 = ui_mix(C_ACCTEXT, C_ONACC, l->focus);
        ui_clip(nx, top, w, bot - top);
        for (i = 0; i < m; i++) { int ry = y + (first + i) * ROW - sc; if (ry < bot && ry + ROW > top) draw_row(nx, ry, w, &row[i], icon ? &iv[i] : NULL, c, c2, c3); }
    }
    ui_noclip();
    if (n > ROWS) {
        int t = h * ROWS / n; if (t < 24) t = 24;
        ui_fill(x + w + 6, y, 4, h, C_PANEL); ui_fill(x + w + 6, y + (int)((h - t) * l->scroll / (n - ROWS)), 4, t, C_ACCDIM);
    }
}

static int64_t scr_t0, content_t0, items_t0, notice_t0;
static float scr_a = 1; static int scr_dir;      /* how far the current screen has arrived, and from which side */
static void fx(float a) { ui_alpha(scr_a * a); ui_offset((int)((1 - scr_a) * 48 * scr_dir), 0); }

/* ---- the buttons at the bottom ----
 * What one needs most and Back are always on the left, everything else on the right. When they change, those
 * that stay keep still; the others fade, and so does the text of one that now does something else. */
#define FADE_OUT 110
#define FADE_IN  180
typedef struct { char key[8], text[32], before[32]; int x; int64_t in, out, changed; } Button;       /* out: when it began to leave, or 0 */
typedef struct { Button b[16]; int n; } Buttons;
static Buttons menu_buttons, play_buttons;

/* Takes the next one, such as I_CROSS "Open     ", from a text. */
static const char *next_button(const char *s, char *key, size_t ksz, char *text, size_t tsz)
{
    size_t k = 0, n;
    while (s[k] == '\xEE') k += 3;
    n = strstr(s + k, "     ") ? (size_t)(strstr(s + k, "     ") - s - k) : strlen(s + k);
    snprintf(key, ksz, "%.*s", (int)k, s); snprintf(text, tsz, "%.*s", (int)n, s + k);
    s += k + n; while (*s == ' ') s++;
    return s;
}
static void want_button(Buttons *l, const char *key, const char *text, int x)
{
    int i; Button *b;
    for (i = 0; i < l->n; i++) {
        b = &l->b[i];
        if (b->x != x || b->out || strcmp(b->key, key)) continue;
        if (strcmp(b->text, text)) { strcpy(b->before, b->text); snprintf(b->text, sizeof b->text, "%s", text); b->changed = now_t; }
        b->in = b->in < 0 ? -b->in : b->in;                    /* still wanted */
        return;
    }
    if (l->n == 16) return;
    b = &l->b[l->n++]; memset(b, 0, sizeof *b);
    snprintf(b->key, sizeof b->key, "%s", key); snprintf(b->text, sizeof b->text, "%s", text); b->x = x; b->in = now_t;
}
static void buttons(Buttons *l, int y, int size, const char *left, const char *right)
{
    char key[8], text[32]; int i, x = 64, leaving = 0, first = l->n == 0; const char *s;
    for (i = 0; i < l->n; i++) l->b[i].in = -l->b[i].in;       /* negative: nobody asked for it yet */
    for (s = left; s && *s; ) {
        s = next_button(s, key, sizeof key, text, sizeof text); want_button(l, key, text, x);
        /* Cross has many meanings; the ones after it should not move because of that */
        x += ui_text_w(size, key) + ui_text_w(size, !strcmp(key, I_CROSS) ? "Select" : text) + size * 5 / 4;
    }
    if (right) for (x = UI_W - 64 - ui_text_w(size, right), s = right; *s; ) {
        const char *at = s;
        s = next_button(s, key, sizeof key, text, sizeof text); want_button(l, key, text, x);
        { char all[64]; snprintf(all, sizeof all, "%.*s", (int)(s - at), at); x += ui_text_w(size, all); }
    }
    for (i = 0; i < l->n; i++) {
        Button *b = &l->b[i];
        if (b->in < 0) { b->in = -b->in; if (!b->out) b->out = now_t; }
        if (b->out && since(b->out, FADE_OUT) >= 1) { memmove(b, b + 1, (--l->n - i) * sizeof *b); i--; continue; }
        leaving |= b->out || (b->changed && now_t - b->changed < FADE_OUT * 1000);
    }
    for (i = 0; i < l->n; i++) {
        Button *b = &l->b[i]; int kw = ui_text_w(size, b->key); float a, t = 1;
        if (leaving && b->in == now_t) b->in += FADE_OUT * 1000;       /* with the new texts, once the old ones are gone */
        a = b->out ? 1 - since(b->out, FADE_OUT) : since(b->in, first ? 240 : FADE_IN);
        s = b->text;
        if (b->changed) {
            if (now_t - b->changed < FADE_OUT * 1000 && opt_anim) { s = b->before; t = 1 - since(b->changed, FADE_OUT); }
            else t = since(b->changed + FADE_OUT * 1000, FADE_IN);
        }
        ui_alpha(a); ui_text(b->x, y, size, C_DIM, b->key, 0);
        ui_alpha(a * t); ui_text(b->x + kw, y, size, C_DIM, s, 0);
    }
    ui_alpha(1);
}

static void hint(const char *left, const char *right)
{
    int said = now_t < notice_until; float a;
    ui_offset(0, 0); ui_alpha(1);
    ui_fill(0, UI_H - 60, UI_W, 1, C_LINE);
    buttons(&menu_buttons, UI_H - 46, 19, said ? NULL : left, said ? NULL : right);
    a = said ? since(notice_t0 + FADE_OUT * 1000, FADE_IN) : 1 - since(notice_t0, FADE_OUT);
    ui_alpha(a); if (a > 0) ui_text(64, UI_H - 46, 19, C_TEXT, notice, UI_W - 128);
    fx(1);
}

/* the date in the order that the console is set to */
static void date_text(char *o, size_t n, int whole)
{
    time_t t = clock_s; struct tm *d = gmtime(&t); char day[16], mon[16];
    strftime(day, sizeof day, whole ? "%A" : "%a", d); strftime(mon, sizeof mon, whole ? "%B" : "%b", d);
    if (clock_mdy) snprintf(o, n, "%s, %s %d", day, mon, d->tm_mday); else snprintf(o, n, "%s %d %s", day, d->tm_mday, mon);
}
/* date and time, at the upper right of the menu */
static void draw_clock(void)
{
    char t[48];
    if (!clock_s) return;
    time_text(t, sizeof t, now_min()); ui_text(UI_W - 58 - ui_text_w(30, t), 28, 30, C_TEXT, t, 0);
    date_text(t, sizeof t, 1); ui_text(UI_W - 58 - ui_text_w(18, t), 62, 18, C_DIM, t, 0);
}

/* how much of a text fits into one line, broken at a space or a new line */
static int line_end(const char *s, int size, int w)
{
    char l[320]; int n, end = 0;
    for (n = 0; n < 319 && s[n] && s[n] != '\n'; n++) {
        l[n] = s[n]; l[n + 1] = 0;
        if (s[n + 1] && s[n + 1] != ' ' && s[n + 1] != '\n') continue;
        if (end && ui_text_w(size, l) > w) break;
        end = n + 1;
    }
    return end ? end : n;
}
/* From x on or, if centred, around x. c < 0: only measures. Returns the bottom. */
static int wrapped(int x, int y, int w, int size, int64_t c, const char *s, int centred)
{
    char l[320];
    while (*s) {
        int n = line_end(s, size, w);
        snprintf(l, sizeof l, "%.*s", n, s);
        if (c >= 0) ui_text(centred ? x - ui_text_w(size, l) / 2 : x, y, size, (uint32_t)c, l, w);
        s += n; while (*s == ' ' || *s == '\n') s++;
        y += size + 8;
    }
    return y;
}
static int para(int cx, int y, int w, int size, uint32_t c, const char *s) { return wrapped(cx, y, w, size, c, s, 1); }

/* Something that went wrong, and below it in small and grey what is behind it: see ERR_SIZE. hint: goes after the
 * first part, or "" */
static int trouble(int cx, int y, int w, int size, const char *s, const char *hint)
{
    char t[ERR_SIZE + 160]; int n = strcspn(s, "\n");
    snprintf(t, sizeof t, "%.*s%s%s", n, s, hint[0] ? " " : "", hint);
    y = para(cx, y, w, size, C_ERROR, t);
    return s[n] ? para(cx, y + 8, w, 19, ui_mix(C_BG, C_DIM, .72f), s + n + 1) : y;
}

static int spinning;
static void spinner(int cx, int cy, int r) { if (opt_anim) { ui_spinner(cx, cy, r, C_ACCTEXT, (now_t % 900000) / 900000.f); spinning = 1; } }

static void row_set(int i, Row *r) { int id[MAXLISTS]; set_rows(id); r->text = set_name(id[i], r->right, sizeof r->right); }
static void row_tab(int i, Row *r) { r->text = tabname[i]; }
static void row_group(int i, Row *r)
{
    const Catalog *c;
    if (tab == TAB_RECENT) { r->text = tabname[i]; snprintf(r->right, sizeof r->right, "%d", i == gsel[tab] && cat[i].loaded ? nview : keys_count(&recent, i)); return; }
    c = &cat[tab]; snprintf(r->right, sizeof r->right, "%d", i ? c->groups[i - 1].count : c->nitems); r->text = i ? c->groups[i - 1].name : "All";
}
static void row_item(int i, Row *r)
{
    int k; const Item *it = vitem(i, &k);
    if (finding) {                                 /* where it is from */
        const char *g = it->group < cat[k].ngroups ? cat[k].groups[it->group].name : ""; int n = strlen(g);
        if (n > 36) { n = 34; while (n && (g[n] & 0xC0) == 0x80) n--; }
        snprintf(r->right, sizeof r->right, "%.*s%s", n, g, g[n] ? "…" : "");
    } else if (k == KIND_LIVE && it->number > 0) snprintf(r->right, sizeof r->right, "%d", it->number);
    r->star = tab != TAB_FAV && keys_find(&fav, k, it); r->text = it->name;
}
static void row_ep(int i, Row *r) { const Item *it = &eps.items[i]; snprintf(r->right, sizeof r->right, "%s", eps.groups[it->group].name); r->text = it->name; }
static const char *icon_item(int i) { return vitem(i, NULL)->icon; }

/* What the chosen setting does: a card that fades in beside the list as soon as the highlight rests. */
static int help_id = -1; static int64_t help_t0;
static float help_fade(int id)
{
    if (id != help_id) { help_t0 = now_t + (help_id < 0 ? 0 : 120000); help_id = id; }
    return since(help_t0, 260);
}
static void draw_help(int y0, int id, int row, int shown)
{
    enum { X = 866, W = UI_W - 58 - X, PAD = 20 }; int i, bottom, h, y, x; char s[ERR_SIZE + 80]; float a, was = scr_a;
    if (!shown) { help_id = -1; return; }          /* before the fade begins: it asks for more pictures */
    a = help_fade(id);
    set_help(id, s, sizeof s);
    bottom = wrapped(0, 0, W - 2 * PAD, 20, -1, s, 0) - 8 + 2 * PAD; h = bottom + (id == S_ACCENT ? 42 : 0); y = y0 + row * ROW + 2; x = X + (int)((1 - a) * 16);
    if (y + h > y0 + ROWS * ROW - 10) y = y0 + ROWS * ROW - 10 - h;
    ui_alpha(was * a);
    ui_round(x, y, W, h, 8, C_PANEL); ui_round(x, y, 5, h, 2, C_ACCENT);
    wrapped(x + PAD, y + PAD - 2, W - 2 * PAD, 20, C_TEXT, s, 0);
    if (id == S_ACCENT) for (i = 0; i < NACCENT; i++) {
        int cx = x + PAD + 14 + i * 40, cy = y + bottom + 10;
        if (i == accent) { ui_round(cx - 16, cy - 16, 32, 32, 16, C_TEXT); ui_round(cx - 14, cy - 14, 28, 28, 14, C_PANEL); }
        ui_round(cx - 11, cy - 11, 22, 22, 11, accents[i].main);
    }
    ui_alpha(was);
}

static void draw_setup(void)
{
    float a; int id[MAXLISTS], n = set_rows(id), row = psel[page]; char s[320];
    ui_logo(338, 70, 72); ui_text(432, 80, 54, C_ACCTEXT, APP_NAME, 0);
    ui_text(340, 160, 24, C_TEXT, "Add your TV provider or playlist to begin.", 0);
    draw_list(&l_set, 324, 214, 620, n, row, HERE, row_set, NULL);
    a = help_fade(id[row]); ui_alpha(scr_a * a);
    set_help(id[row], s, sizeof s); wrapped(340 + (int)((1 - a) * 16), 462, 600, 21, C_DIM, s, 0);
    ui_alpha(scr_a);
    draw_clock();
    hint(sets[id[row]].value ? I_LEFTRIGHT "Change" : I_CROSS "Select", I_UPDOWN "Move");
}

static void draw_settings(int y0)
{
    int id[MAXLISTS], n = set_rows(id), row = psel[page], p, k = 0, way[4], in = (int)(mini_in * 82), x = 286 + in;
    for (p = page; ; p = pages[p].up) { way[k++] = p; if (p == PG_ROOT) break; }
    while (k--) {
        const char *s = way[k] == PG_ONE ? lists[one].name : pages[way[k]].title;
        ui_text(x, 44, 26, k ? C_DIM : C_TEXT, s, 1000 - x); x += ui_text_w(26, s) + 14;
        if (k) { ui_text(x, 44, 26, C_DIM, "\xE2\x80\xBA", 0); x += 24; }
    }
    draw_list(&l_set, 270 + in, y0, 566 - in + (int)(mini_in * 6), n, row, col ? HERE : AHEAD, row_set, NULL);
    if (page == PG_ROOT) ui_text(286, 622, 18, C_DIM, APP_NAME " " APP_VERSION " is based on OpenTV and is free software (GPL v3 or later). No warranty.", 0);
    draw_help(y0, id[row], row - first_row(row, n), col == 1);
    fx(1);
    if (!col) hint(I_CROSS "Open", NULL);
    else if (page == PG_MINE) hint(row == cur ? I_CROSS "Open     " I_CIRCLE "Back" : I_CROSS "Use     " I_CIRCLE "Back", I_SQUARE "Options");
    else if (page == PG_ABOUT) hint(id[row] == S_WEB ? I_CROSS "Test     " I_CIRCLE "Back" : I_CIRCLE "Back", NULL);
    else hint(sets[id[row]].value ? I_LEFTRIGHT "Change     " I_CIRCLE "Back" : I_CROSS "Select     " I_CIRCLE "Back", NULL);
}

static void utc_text(char *o, size_t n, int64_t t) { time_text(o, n, (int)((t + zone) / 60 % 1440)); }
static const char *title_of(const Programme *p) { return p->title ? p->title : "No title"; }
/* What the channel in question shows now and, below, what comes next. */
static void draw_now_next(int x, int y, int size, int step, int w, float a)
{
    static char last[24]; static int64_t t0; const char *id = guide_of(); int i = known_find(id), k, line; char t[32], until[48]; const Guide *g;
    if (i < 0 || !known[i].g.n) { last[0] = 0; return; }
    if (strcmp(last, id)) { t0 = now_t; snprintf(last, sizeof last, "%s", id); }
    g = &known[i].g; k = on_now(g); a *= since(t0, 200);
    if (scr == SCR_PLAY) ui_alpha(a); else fx(a);
    if (k < 0) while (k + 1 < g->n && g->p[k + 1].to <= utc()) k++;
    for (line = k >= 0 && k == on_now(g) ? 0 : 1; line < 2 && k + line < g->n; line++, y += step) {
        const Programme *p = &g->p[k + line]; int at = x + ui_text_w(size, "Next") + size * 2 / 3;
        ui_text(x, y, size, C_ACCTEXT, line ? "Next" : "Now", 0); until[0] = 0;
        if (p->from) { utc_text(t, sizeof t, p->from); ui_text(at, y, size, C_DIM, t, 0); at += ui_text_w(size, clock_12 ? "12:00 pm" : "00:00") + size * 2 / 3; }
        if (!line && p->to) { utc_text(t, sizeof t, p->to); snprintf(until, sizeof until, "until %s", t); }
        at += ui_text(at, y, size, C_TEXT, title_of(p), x + w - at - ui_text_w(size, until) - size) + size * 2 / 3;
        ui_text(at, y, size, C_DIM, until, 0);
    }
    if (scr != SCR_PLAY) fx(1);
}

static void row_sched(int i, Row *r)
{
    static char b[ROWS + 1][240]; static int at; const Programme *p = &sched.g.p[i]; char t[32]; int64_t day = (p->from + zone) / 86400, today = (utc() + zone) / 86400;
    at = (at + 1) % (ROWS + 1); t[0] = 0;
    if (p->from) utc_text(t, sizeof t, p->from);
    snprintf(b[at], sizeof b[at], "%s%s%s", t, t[0] ? "   " : "", title_of(p)); r->text = b[at];
    if (i == on_now(&sched.g)) strcpy(r->right, "Now");
    else if (p->from && day == today + 1) strcpy(r->right, "Tomorrow");
    else if (p->from && day != today) { time_t s = p->from + zone; strftime(r->right, sizeof r->right, "%A", gmtime(&s)); }
}
static void draw_guide(void)
{
    enum { X = 866, W = UI_W - 58 - X, PAD = 20, Y = 96 }; const Programme *p; char t[640], a1[32], a2[32]; int h, y, x, room, n; float a;
    static int shown_sel = -1; static int64_t at, had;
    x = 80 + ui_text(80, 40, 28, C_ACCTEXT, "Guide", 0) + 18;
    ui_text(x, 43, 24, C_TEXT, sched.name, 1000 - x);
    draw_clock();
    if (!sched.g.n) {
        int busy = job && job->type == JOB_GUIDE;
        if (busy) spinner(640, 280, 24);
        if (!busy && sched.err[0]) trouble(640, 290, 800, 25, sched.err, "");
        else para(640, 330, 800, 25, C_DIM, busy ? "Loading…" : "Your provider has no guide for this channel.");
        hint(I_CIRCLE "Back", NULL); return;
    }
    if (had != sched.at) { had = sched.at; l_guide.ready = 0; }
    draw_list(&l_guide, 64, Y, 772, sched.g.n, sched.sel, HERE, row_sched, NULL);
    /* what the chosen one is about, beside it */
    if (shown_sel != sched.sel) { shown_sel = sched.sel; at = now_t; }
    a = since(at + 100000, 200); p = &sched.g.p[sched.sel]; t[0] = 0;
    if (p->from) { utc_text(a1, sizeof a1, p->from); utc_text(a2, sizeof a2, p->to); snprintf(t, sizeof t, "%s – %s\n", a1, a2); }
    h = strlen(t); snprintf(t + h, sizeof t - h, "%s", p->text ? p->text : "No description.");
    /* above the mini player there is less room */
    room = mini ? MINI_Y - 14 - Y : ROWS * ROW - 10;
    while ((h = wrapped(0, 0, W - 2 * PAD, 20, -1, t, 0) - 8 + 2 * PAD) > room && (n = strlen(t)) > 40) { for (n -= 12; n > 0 && t[n] != ' '; n--) ; if (n < 1) break; strcpy(t + n, "…"); }
    y = Y + (sched.sel - first_row(sched.sel, sched.g.n)) * ROW + 2; x = X + (int)((1 - a) * 16);
    if (y + h > Y + room) y = Y + room - h;
    ui_alpha(scr_a * a);
    ui_round(x, y, W, h, 8, C_PANEL); ui_round(x, y, 5, h, 2, C_ACCENT); wrapped(x + PAD, y + PAD - 2, W - 2 * PAD, 20, C_TEXT, t, 0);
    ui_alpha(scr_a);
    hint(I_CROSS "Watch     " I_CIRCLE "Back", I_L1 I_R1 "Page");
}

static void draw_browse(void)
{
    static int last_tab = -1, last_group = -1, last_page; int i, y0 = 86, n, in = (int)(mini_in * 90), at = 278 + in; float a;      /* in: how far the lists make room */
    build_view();
    if (tab != last_tab || page != last_page) { last_tab = tab; last_page = page; last_group = gsel[tab]; content_t0 = now_t; l_group.ready = l_item.ready = l_set.ready = 0; }
    else if (gsel[tab] != last_group) { last_group = gsel[tab]; items_t0 = now_t; l_item.ready = 0; }
    ui_logo(62, 30, 42); ui_text(118, 34, 34, C_ACCTEXT, APP_NAME, 0);
    draw_clock();
    draw_list(&l_tab, 48, y0, 190, NTABS, tab, col ? PAST : HERE, row_tab, NULL);
    a = since(content_t0, 200);                    /* a new section fades in and rises a little */
    fx(a); y0 += (int)((1 - a) * 14);
    if (tab == TAB_SETTINGS) { draw_settings(y0); return; }
    ui_text(at, 44, 26, C_TEXT, tabname[tab], 0);
    if (finding) {
        char t[160];
        i = at + ui_text_w(26, tabname[tab]) + 14; ui_text(i, 44, 26, C_DIM, "\xE2\x80\xBA", 0);
        snprintf(t, sizeof t, "“%s”", find); i += 24; i += ui_text(i, 44, 26, C_TEXT, t, 520 - in) + 20;
        snprintf(t, sizeof t, "%d found", nview); ui_text(i, 49, 19, C_DIM, t, 0);
    } else if (nlists > 1) { i = at + ui_text_w(26, tabname[tab]) + 20; ui_text(i, 49, 19, C_DIM, lists[cur].name, 1000 - i); }
    if (groups()) draw_list(&l_group, 262 + in, y0, 330 - (int)(mini_in * 60), groups(), gsel[tab], col == 1 ? HERE : col ? PAST : AHEAD, row_group, NULL);
    if (nview) {
        int x = tab == TAB_FAV || finding ? 262 + in : 618 + (int)(mini_in * 22);
        fx(a * (.3f + .7f * since(items_t0, 150)));
        draw_list(&l_item, x, y0, UI_W - 58 - x, nview, isel[tab], col == 2 ? HERE : AHEAD, row_item, opt_icons && cat[0].icons && shown_kind() <= KIND_LIVE ? icon_item : NULL);
        fx(a);
    } else {
        int kind = shown_kind(), section = kind >= 0, some = tab == TAB_FAV ? fav.n : tab == TAB_RECENT ? keys_count(&recent, kind) : 1; const char *m; char b[80];
        int busy = some && job && (job->type == JOB_LOGIN || (job->type == JOB_LOAD && (section ? job->kind == kind : !cat[job->kind].loaded)));
        static const char *const none[] = { "No channels yet. They show up here once you have watched them for a few seconds.", "No movies yet. They show up here once you have watched them for a few seconds.", "No series yet. They show up here once you have watched an episode for a few seconds." };
        n = section ? kind : 0; if (!some) section = 0;
        if (busy) { if (job->type == JOB_LOGIN) m = "Connecting…"; else if (job->progress) { snprintf(b, sizeof b, "Loading… %d", job->progress); m = b; } else m = "Loading…"; spinner(760 + in / 2, 280, 24); }
        else if (section && loaderr[n][0]) m = loaderr[n];
        else if (src.type == SRC_M3U && kind > 0) m = "Playlists put everything under Live TV. Movies and series need an Xtream Codes login.";
        else if (tab == TAB_RECENT && !some) m = none[kind];
        else if (finding) { m = "Nothing found. Press " I_TRI "to search for something else."; section = 0; }
        else if (!section) m = "No favourites yet. Press " I_SQUARE "on a channel to add it.";
        else m = cat[kind].loaded ? tab == TAB_RECENT ? "Your provider no longer lists what you viewed here." : "Your provider lists nothing here." : "";
        if (!busy && section && loaderr[n][0]) {
            i = trouble(760 + in / 2, 260, 700, 25, m, "");
            para(760 + in / 2, i + 18, 700, 20, C_DIM, I_CROSS "Try again     " I_SELECT "Playlist settings");
        } else para(760 + in / 2, 330, 700, 25, C_DIM, m);
    }
    fx(1);
    draw_now_next(64, 614, 18, 21, UI_W - 128, 1);
    /* only what does something here */
    if (col == 2 && isel[tab] < nview) vitem(isel[tab], &i); else i = -1;
    n = ahead();
    {
        const char *back = I_CIRCLE "Back", *go = n == 2 ? "Try again" : mini && i == KIND_LIVE && item_same(vitem(isel[tab], NULL), &play) ? "Watch" : i >= 0 && i != KIND_SERIES ? "Play" : "Open"; char left[80];
        int list = tab < TAB_FAV && cat[tab].nitems; char right[120] = ""; const char *guide = i == KIND_LIVE && src.type == SRC_XTREAM ? I_START "Guide     " : "";
        if (col == 2 && nview) snprintf(right, sizeof right, I_SQUARE "Favourite     %s%s" I_L1 I_R1 "Page", tab == TAB_RECENT ? mini ? I_TRI "Remove     " : I_TRI "Remove     " I_R2 "Clear all     " : list ? I_TRI "Search     " : "", guide);
        snprintf(left, sizeof left, "%s%s%s%s", n ? I_CROSS : "", n ? go : "", n && col ? "     " : "", col ? back : "");
        hint(left, col == 2 && !nview ? list ? I_TRI "Search" : NULL
                 : col == 2 ? right
                 : tab == TAB_RECENT ? col && recent.n && !mini ? I_R2 "Clear all" : NULL
                 : !list ? NULL : col ? I_TRI "Search     " I_L1 I_R1 "Page" : I_TRI "Search");
    }
}

static void draw_episodes(void)
{
    ui_text(80, 40, 28, C_ACCTEXT, "Episodes", 0);
    draw_clock();
    draw_list(&l_ep, 64, 96, UI_W - 140 - (int)(mini_in * 296), eps.nitems, epsel, HERE, row_ep, NULL);
    hint(I_CROSS "Play     " I_CIRCLE "Back", I_L1 I_R1 "Page");
}

static void hms(char *o, size_t n, int64_t us) { int s = us / 1000000; if (s >= 3600) snprintf(o, n, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60); else snprintf(o, n, "%d:%02d", s / 60, s % 60); }

#define STRIP 560
/* all values side by side, so that the panel is no higher than the bar and most of the picture stays in view */
static void draw_tune(float fade)
{
    static const char *const what[NTUNE] = { I_SHAPE "Shape", I_WIDTH "Width", I_HEIGHT "Height", I_SOUND "Sound delay", I_VOICE "Audio", I_SUBS "Subtitles", I_CLEAR "Transparency" };
    SoundTrack sn[SOUNDS_MAX]; int voice, nsn = player_sounds(sn, &voice), id[NTUNE], cells = tune_cells(id), at = tune_place(id, cells);
    SubTrack st[SUBS_MAX]; int on, pics, nst = player_subs(st, &on, &pics), i, w = (UI_W - 128 - (cells - 1) * 16) / cells; char v[NTUNE][32], t[200]; const char *s; float a;
    snprintf(v[T_SHAPE], sizeof v[0], "%s", picname[pic]);
    snprintf(v[T_WIDTH], sizeof v[0], "%d%%", pic_w); snprintf(v[T_HEIGHT], sizeof v[0], "%d%%", pic_h);
    if (!tune_ms) snprintf(v[T_DELAY], sizeof v[0], "On time");
    else snprintf(v[T_DELAY], sizeof v[0], "%d.%02d s %s", abs(tune_ms) / 1000, abs(tune_ms) % 1000 / 10, tune_ms > 0 ? "later" : "earlier");
    snprintf(v[T_BAR], sizeof v[0], "%d%%", bar_clear);
    snprintf(v[T_SUBS], sizeof v[0], "%s", !nst ? "None" : on < 0 ? "Off" : *(s = subs_language(st[on].lang)) ? s : "On");
    v[T_VOICE][0] = 0;
    if (nsn > 1) { s = subs_language(sn[voice].lang); snprintf(v[T_VOICE], sizeof v[0], "%s", *s ? s : sn[voice].title); if (!v[T_VOICE][0]) snprintf(v[T_VOICE], sizeof v[0], "%d of %d", voice + 1, nsn); }
    ui_alpha(fade);
    for (i = 0; i < cells; i++) {
        int x = 64 + i * (w + 16), lit = i == at, big, c = id[i];
        ui_round(x, STRIP + 14, w, 74, 8, lit ? C_ACCENT : C_PANEL);
        ui_text(x + 16, STRIP + 22, 18, lit ? C_ONACC : C_DIM, what[c] + (cells > 6 ? 3 : 0), w - 24);      /* no symbols if there is little room */
        big = ui_text_w(28, v[c]) <= w - 32;
        ui_text(x + 16, STRIP + (big ? 47 : 51), big ? 28 : 21, lit ? C_ONACC : C_TEXT, v[c], w - 32);
        if (lit && bar_clear) ui_solid(x + 8, STRIP + 14, w - 16, 74);      /* its writing is as dark as the bar */
    }
    if (tune_sel == T_SHAPE && (i = same_as(pic)) != pic) { snprintf(t, sizeof t, "%s This channel already fits, so it looks the same as %s.", picwhat[pic], picname[i]); s = t; }
    else if (tune_sel == T_VOICE && nsn > 1) {
        const SoundTrack *k = &sn[voice]; const char *title = strcmp(k->title, v[T_VOICE]) ? k->title : "";
        snprintf(t, sizeof t, "%d of %d%s%.60s%s%s%s.%s", voice + 1, nsn, title[0] ? ": " : "", title, k->form[0] ? ", " : "", k->form, k->other && !title[0] ? ", with commentary" : "", k->lang[0] && !k->other ? " CellTV remembers the language." : ""); s = t;
    } else if (tune_sel == T_SUBS) {
        if (nst && on >= 0) snprintf(t, sizeof t, "%d of %d%s%.100s%s", on + 1, nst, st[on].title[0] ? ": " : "", st[on].title, st[on].forced ? " (only for foreign speech)" : "");
        else snprintf(t, sizeof t, nst ? "This file has subtitles in %d version%s. CellTV remembers the language you choose." : pics ? "The subtitles of this file are pictures instead of text, which CellTV cannot show." : "This file has no subtitles.", nst, nst == 1 ? "" : "s");
        s = t;
    } else s = tune_sel == T_SHAPE ? picwhat[pic] : tune_sel == T_WIDTH ? "Makes the picture wider or narrower, on top of the shape you chose." : tune_sel == T_HEIGHT ? "Makes the picture taller or flatter, on top of the shape you chose." : tune_sel == T_BAR ? "How much of the picture shines through this bar. Words and icons stay solid."
                         : "Only for this channel. If you hear people before their lips move, choose later.";
    a = since(tune_t0, 220);
    ui_alpha(a * fade); ui_text(64 + (int)((1 - a) * 12), STRIP + 97, 19, C_TEXT, s, UI_W - 128); ui_alpha(1);
    if (now_t < notice_until) ui_text(64, STRIP + 128, 18, C_TEXT, notice, UI_W - 128);
    else buttons(&play_buttons, STRIP + 128, 18, I_LEFTRIGHT "Choose     " I_UPDOWN "Change     " I_CIRCLE "Done", I_SQUARE "Reset all");
}

/* The label at the top that names the shape of the picture, or shows the volume. y: where its upper edge is. */
#define VOL_H 62
static void draw_volume(int y)
{
    enum { X = TOAST_X + 100, W = 408, ZERO = W * -DB_MIN / (DB_MAX - DB_MIN) };
    static float at; char t[32]; int n; float v = opt_db ? (vol_db - DB_MIN) / (float)(DB_MAX - DB_MIN) : vol / 100.f;
    if (toast_v <= .15f) at = v;                    /* it only just appears */
    glide(&at, v, .05f, .002f); n = (int)(at * W);
    ui_fill(TOAST_X, y, TOAST_W, VOL_H, C_SURFACE); ui_fill(TOAST_X, y + VOL_H - 2, TOAST_W, 2, C_ACCDIM);
    ui_text(TOAST_X + 28, y + 16, 26, silent() ? C_DIM : C_ACCTEXT, I_SOUND, 0);
    ui_round(X, y + 25, W, 10, 5, C_LINE);
    if (opt_db && n > ZERO) { if (n - ZERO > 9) ui_round(X, y + 25, n, 10, 5, 0xF2A33C); ui_round(X, y + 25, ZERO, 10, 5, C_ACCENT); }        /* louder than the original */
    else if (n > 9) ui_round(X, y + 25, n, 10, 5, C_ACCENT);
    if (opt_db) ui_fill(X + ZERO, y + 20, 2, 20, C_DIM);
    vol_text(t, sizeof t); ui_text(TOAST_X + TOAST_W - 26 - ui_text_w(24, t), y + 17, 24, C_TEXT, t, 0);
}
static void draw_toast(int y)
{
    char t[64];
    if (toast_vol) { draw_volume(y + TOAST_H - VOL_H); return; }
    ui_fill(TOAST_X, y, TOAST_W, TOAST_H, C_SURFACE); ui_fill(TOAST_X, y + TOAST_H - 2, TOAST_W, 2, C_ACCENT);
    if (pic_w == 100 && pic_h == 100) snprintf(t, sizeof t, "%s", picname[pic]); else snprintf(t, sizeof t, "%s     %d%% x %d%%", picname[pic], pic_w, pic_h);
    ui_text(UI_W / 2 - ui_text_w(33, t) / 2, y + 12, 33, C_ACCTEXT, t, TOAST_W - 32);
    ui_text(UI_W / 2 - ui_text_w(19, picwhat[pic]) / 2, y + 57, 19, C_TEXT, picwhat[pic], TOAST_W - 32);
}

/* The user makes the frame smaller until all of it is on the screen. */
static void draw_fit(void)
{
    /* not at the very edge, whose colour is spread over the rest of the screen */
    enum { E = 18, L = 72, R = UI_W - E, B = UI_H - E }; int i, w, h; char t[64];
    ui_fill(E, E, R - E, 2, C_ACCDIM); ui_fill(E, B - 2, R - E, 2, C_ACCDIM); ui_fill(E, E, 2, B - E, C_ACCDIM); ui_fill(R - 2, E, 2, B - E, C_ACCDIM);
    for (i = 0; i < 4; i++) { ui_fill(i & 1 ? R - L : E, i & 2 ? B - 10 : E, L, 10, C_ACCENT); ui_fill(i & 1 ? R - 10 : E, i & 2 ? B - L : E, 10, L, C_ACCENT); }
    ui_logo(UI_W / 2 - 43, 170, 80);
    para(UI_W / 2, 290, 900, 30, C_TEXT, "Make the frame smaller until you can see all four corners.");
    para(UI_W / 2, 505, 900, 19, C_DIM, "This changes the size of everything: the menu and the picture.");
    app_screen_size(&w, &h); snprintf(t, sizeof t, "Width %d%%     Height %d%%", w, h);
    para(UI_W / 2, 350, 900, 25, C_ACCTEXT, t);
    para(UI_W / 2, 430, 900, 21, C_DIM, I_LEFTRIGHT "Width     " I_UPDOWN "Height     " I_SQUARE "Reset     " I_CROSS "Done");
}

static void draw_play(const PlayerInfo *p, int whole)
{
    char t[320]; const char *st = p->state == PL_OPENING ? "Connecting…" : p->state == PL_ENDED ? "The end" : p->paused ? "Paused" : p->state == PL_BUFFERING ? "Loading…" : "";
    float a, fade; int x = 64, right = UI_W - 64; IconView v; static int tune_seen; static int64_t swapped;
    if (whole) {
        ui_offset(0, 0);
        if (p->state == PL_ERROR) { 
            int y = trouble(640, 200, 860, 27, p->msg, p->refused != 2 ? "" : from_usb(&src) ? "Download it again, or add it by its web address to always get the newest one." : "Reload the channels to get new ones.");
            if (retry_at) { snprintf(t, sizeof t, "Trying again in %d s (%d of %d)", (int)((retry_at - now_t + 999999) / 1000000), retry_n + 1, RETRIES); y = para(640, y + 12, 860, 21, C_TEXT, t); }
            else if (retry_n && p->passing) { snprintf(t, sizeof t, "CellTV tried %d more times.", retry_n); y = para(640, y + 12, 860, 21, C_TEXT, t); }
            snprintf(t, sizeof t, I_CROSS "Try again     %s%s" I_CIRCLE "Back", play_kind == KIND_LIVE ? I_UPDOWN "Other channel     " : "", p->refused ? I_SELECT "Playlist settings     " : "");
            para(640, y + 20, 900, 21, C_DIM, t);
        }
        else if (p->state == PL_ENDED && ep_next()) {
            const Item *it = ep_next(); int y = para(640, 200, 800, 22, C_DIM, "Next episode");
            y = para(640, y + 8, 900, 32, C_TEXT, it->name); y = para(640, y + 4, 800, 20, C_DIM, eps.groups[it->group].name);
            if (next_at) { snprintf(t, sizeof t, "Starts in %d s", (int)((next_at - now_t + 999999) / 1000000)); para(640, y + 18, 800, 22, C_ACCTEXT, t); }
        }
        else if (st[0]) { if (p->state == PL_OPENING || p->state == PL_BUFFERING) spinner(640, 260, 28); para(640, 316, 800, 25, C_DIM, st); }
        else para(640, 300, 800, 28, C_DIM, "Sound only");
        ui_offset(0, (int)((1 - scr_a) * (UI_H - STRIP)));
    }
    ui_alpha(1);
    ui_fill(0, STRIP, UI_W, UI_H - STRIP, C_SURFACE); ui_fill(0, STRIP, UI_W, 2, C_ACCDIM);
    if (tuning != tune_seen && (tuning || bar_wanted(now_t))) { tune_seen = tuning; swapped = now_t; }        /* the panel stays while it slides away */
    fade = since(swapped, 240);
    if (tune_seen && p->state != PL_ERROR) { draw_tune(fade); return; }
    ui_alpha(fade);
    if (clock_s) {
        time_text(t, sizeof t, now_min()); right -= ui_text_w(27, t); ui_text(right, STRIP + 20, 27, C_TEXT, t, 0); right -= 28;
        date_text(t, sizeof t, 0); ui_text(UI_W - 64 - ui_text_w(19, t), STRIP + 57, 19, C_DIM, t, 0);
    }
    if (!st[0] && silent()) st = "Muted";
    ui_text(right - ui_text_w(22, st), STRIP + 24, 22, C_ACCTEXT, st, 0);
    a = since(play_t0, 220) * fade; ui_alpha(a);          /* a new channel's name fades in */
    icons_view(&play.icon, 1, 1, &v);
    if (opt_icons && v.known) { draw_icon(x, STRIP + 21, &v); x += ICON_W + 16; }
    ui_text(x, STRIP + 20, 30, C_TEXT, play.name, 930 - x);
    ui_alpha(fade * since(notice_t0, 200));
    if (now_t < notice_until) ui_text(64, STRIP + 62, 20, C_TEXT, notice, 980);
    else if (stats) {
        snprintf(t, sizeof t, "%s  |  %s  |  %.1f fps  |  shown %d, skipped %d  |  buffer %d kB, sound %d ms", p->video[0] ? p->video : "no picture", p->audio[0] ? p->audio : "no sound", p->fps, p->shown, p->dropped, p->vq, p->aq);
        ui_text(64, STRIP + 62, 18, C_DIM, t, 1010);
    } else draw_now_next(64, STRIP + 61, 20, 28, 980, fade);
    ui_alpha(fade);
    if (play_kind != KIND_LIVE && p->dur > 0) {
        char e[32], b[32]; int w = UI_W - 128 - 220;
        hms(e, sizeof e, p->pos); hms(b, sizeof b, p->dur);
        ui_text(64, STRIP + 94, 20, C_TEXT, e, 0); ui_text(UI_W - 64 - ui_text_w(20, b), STRIP + 94, 20, C_DIM, b, 0);
        ui_round(174, STRIP + 100, w, 8, 4, C_LINE);
        w = (int)(w * (double)p->pos / p->dur); if (w > 8) ui_round(174, STRIP + 100, w > UI_W - 348 ? UI_W - 348 : w, 8, 4, C_ACCENT);
    }
    ui_alpha(1);
    if (p->state == PL_ERROR) return;               /* the buttons are explained above already */
    if (play_kind == KIND_LIVE) buttons(&play_buttons, STRIP + 128, 18, last_list >= 0 && !item_same(&last_ch, &play) ? I_UPDOWN "Channel     " I_R1 "Last     " I_LEFTRIGHT "Volume     " I_CIRCLE "Back" : I_UPDOWN "Channel     " I_LEFTRIGHT "Volume     " I_CIRCLE "Back", *item_id(&play) ? I_START "Guide     " I_SQUARE "Favourite     " I_L2 "Aspect ratio     " I_R2 "Picture and sound     " I_SELECT "Details     " I_TRI "Hide" : I_SQUARE "Favourite     " I_L2 "Aspect ratio     " I_R2 "Picture and sound     " I_SELECT "Details     " I_TRI "Hide");
    else {
        int on, pics, subs = player_subs(NULL, &on, &pics); const char *right_side = subs ? I_L2 "Aspect ratio     " I_R2 "Picture, sound, subtitles     " I_SELECT "Details     " I_TRI "Hide" : I_L2 "Aspect ratio     " I_R2 "Picture and sound     " I_SELECT "Details     " I_TRI "Hide";
        if (p->state == PL_ENDED && ep_next()) snprintf(t, sizeof t, I_CROSS "Play     " I_CIRCLE "Back");
        else if (ep_next()) snprintf(t, sizeof t, I_CROSS "%s     " I_CIRCLE "Back     " I_LEFTRIGHT "Skip     %s" I_UPDOWN "Volume     " I_SQUARE "Next episode", p->paused ? "Play" : "Pause", subs ? "" : I_L1 I_R1 "5 min     ");
        else snprintf(t, sizeof t, I_CROSS "%s     " I_CIRCLE "Back     " I_LEFTRIGHT "Skip     " I_L1 I_R1 "5 min     " I_UPDOWN "Volume", p->paused ? "Play" : p->state == PL_ENDED ? "Close" : "Pause");
        buttons(&play_buttons, STRIP + 128, 18, t, right_side);
    }
}

int app_toast(void) { float v = toast_v; return (int)(v * v * (3 - 2 * v) * (toast_vol ? VOL_H : TOAST_H)); }

static int video_on_screen;
float app_bar_solid(void) { return 1 - bar_clear * .006f; }        /* 100% is as far as it can still be read well */
/* The two ways to draw the bar place it up to half a pixel apart. So that nothing moves while one looks for the right
 * value, there is no change from one to the other before the panel has gone. */
static int bar_blend;
int app_bar_blend(void) { return bar_clear || bar_blend; }
int app_overlay(int *y0, int *dy)
{
    if (scr != SCR_PLAY || !video_on_screen) return 2;
    if (bar_v <= 0) return 0;
    *y0 = STRIP; *dy = (int)((1 - bar_v * bar_v * (3 - 2 * bar_v)) * (UI_H - STRIP));
    return UI_H - STRIP - *dy > 1 ? 1 : 0;
}

/* ---- subtitles ----
 * They are copied to the screen, which cannot blend, so every line has a dark box of its own. They are drawn above the
 * bar and shown lower down as long as it is away. */
#define SUB_LINES 4
#define SUB_H 48
static Rect sub_box[SUB_LINES]; static char sub_line[SUB_LINES][320];
static void layout_subs(const char *s)
{
    int i, w;
    for (nsub = 0; *s && nsub < SUB_LINES; nsub++) {
        i = line_end(s, 34, 1100);
        snprintf(sub_line[nsub], sizeof sub_line[0], "%.*s", i, s);
        s += i; while (*s == ' ' || *s == '\n') s++;
    }
    for (i = 0; i < nsub; i++) {
        w = ui_text_w(34, sub_line[i]) / 2 + 14; if (w > 600) w = 600;
        w = (w + 15) & ~15;
        sub_box[i] = (Rect){ UI_W / 2 - w, STRIP - 12 - (nsub - i) * SUB_H, 2 * w, SUB_H };
    }
}
static void draw_subs(void)
{
    int i;
    for (i = 0; i < nsub; i++) {
        const Rect *b = &sub_box[i]; int w = ui_text_w(34, sub_line[i]);
        ui_fill(b->x, b->y, b->w, b->h, 0x07080C); ui_text(UI_W / 2 - (w < 1180 ? w : 1180) / 2, b->y + 4, 34, 0xF4F5F8, sub_line[i], 1180);
    }
}
int app_subs(const Rect **box, int *down)
{
    float v = bar_v * bar_v * (3 - 2 * bar_v);
    *box = sub_box; *down = (int)((1 - v) * 132) & ~1;
    return scr == SCR_PLAY && video_on_screen ? nsub : 0;
}

/* The small picture has the proportions of the screen, so the shape that was chosen looks the same in it. Below it is
 * its name and what the two buttons do. */
static int mini_picture;                       /* there is one: not all channels have it */
static float smooth(float v) { return v * v * (3 - 2 * v); }
int app_mini(Rect *r)
{
    float v = smooth(mini_v), x = MINI_LEFT + (MINI_RIGHT - MINI_LEFT) * smooth(mini_spot < 0 ? 0 : mini_spot);
    if (!mini || !mini_picture || fitting || scr == SCR_PLAY) return 0;
    *r = (Rect){ (int)(x * v + .5f), (int)(MINI_Y * v + .5f), (int)(UI_W + (MINI_W - UI_W) * v + .5f), (int)(UI_H + (MINI_H - UI_H) * v + .5f) };
    return 1;
}
/* A small copy of the picture on the screen, each pixel the average of four */
static void mini_keep(void)
{
    Place p; int x, y, i; const Frame *f = &last_f;
    mini_at = spot_wanted() ? MINI_RIGHT : MINI_LEFT;
    for (i = 0; i < MINI_W * MINI_H; i++) mini_last[i] = 0xFF07080C;
    if (!mini_picture || !f->pix || !last_w) return;
    place(f, pic, MINI_W, MINI_H, last_shape, &p);
    for (y = 0; y < p.h; y++) for (x = 0; x < p.w; x++) {
        uint32_t hi = 0, lo = 0;
        for (i = 0; i < 4; i++) {
            int sx = p.fx + (4 * x + 1 + 2 * (i & 1)) * p.fw / (4 * p.w), sy = p.fy + (4 * y + 1 + (i & 2)) * p.fh / (4 * p.h);
            uint32_t v = f->pix[(f->interlaced && f->h > 400 ? sy * 2 : sy) * (f->stride / 4) + sx];
            hi += v >> 8 & 0xFF00FF; lo += v & 0xFF00FF;
        }
        mini_last[(p.y + y) * MINI_W + p.x + x] = 0xFF000000 | (hi << 6 & 0xFF00FF00) | (lo >> 2 & 0xFF00FF);
    }
}
#define MINI_FADE 220
static void draw_mini(void)
{
    int x = spot_wanted() ? MINI_RIGHT : MINI_LEFT; float a = scr_a * since(mini_t0 + 140000, 200);
    if (mini_gone) { x = mini_at; a = 1 - since(mini_gone, MINI_FADE); }
    else if (mini != MINI_ON) return;
    ui_offset(0, 0); ui_alpha(a);
    ui_round(x - 4, MINI_Y - 4, MINI_W + 8, MINI_H + 72, 8, C_PANEL); ui_fill(x, MINI_Y, MINI_W, MINI_H, 0x07080C);
    if (mini_gone && mini_picture) ui_image(x, MINI_Y, MINI_W, MINI_H, mini_last, 1);
    if (!mini_picture) ui_text(x + (MINI_W - ui_text_w(20, "Sound only")) / 2, MINI_Y + MINI_H / 2 - 12, 20, 0xA8AEC0, "Sound only", 0);
    ui_text(x + 10, MINI_Y + MINI_H + 9, 20, C_TEXT, mini_waits ? "Loading…" : play.name, MINI_W - 20);
    ui_text(x + 10, MINI_Y + MINI_H + 38, 17, C_DIM, I_L2 "Full screen     " I_R2 "Close", 0);
    ui_alpha(1);
}
/* Once per refresh. Its movements do not need the menu to be drawn again. */
static void mini_step(int64_t t)
{
    static int64_t since_when; PlayerInfo p; int wait, spot = spot_wanted(); float to = mini == MINI_ON;
    if (mini_gone && t - mini_gone < MINI_FADE * 1000) { dirty = 1; return; }
    if (mini_gone) { mini_gone = 0; dirty = 1; }
    if (!mini) { if (mini_in > 0) { glide(&mini_in, 0, .05f, .01f); dirty = 1; } return; }
    player_info(&p);
    if (p.state == PL_ERROR || p.state == PL_ENDED) { mini_close(); say(p.state == PL_ERROR && p.msg[0] ? p.msg : "The channel has stopped."); return; }
    if (p.state != PL_BUFFERING) since_when = 0; else if (!since_when) since_when = t;
    wait = since_when && t - since_when > 700000;
    if (wait != mini_waits || (p.shown > 0) != mini_picture) { mini_waits = wait; mini_picture = p.shown > 0; dirty = 1; }
    if (mini_spot < 0 || !opt_anim) mini_spot = spot;
    else if (mini_spot < spot) { mini_spot += dt / .24f; if (mini_spot > 1) mini_spot = 1; }
    else if (mini_spot > spot) { mini_spot -= dt / .24f; if (mini_spot < 0) mini_spot = 0; }
    if (!opt_anim) mini_v = to;
    else if (mini_v < to) { mini_v += dt / .28f; if (mini_v > 1) mini_v = 1; }
    else if (mini_v > to) { mini_v -= dt / .24f; if (mini_v < 0) mini_v = 0; }
    if (mini == MINI_GROWS && mini_v <= 0) { mini_full(); video_on_screen = mini_picture; }
}

/* on two days of the year, for a moment after the start */
static void greet(void)
{
    time_t t = clock_s; struct tm *d = gmtime(&t); int day = (d->tm_mon + 1) * 100 + d->tm_mday;
    if (!clock_s || (day != 101 && day != 1225) || now_t < notice_until) return;
    say(day == 101 ? "Happy New Year!" : "Merry Christmas!"); notice_until = now_t + 4500000;
}
/* how long drawing takes on this console, for the log and to slow the animations down if needed */
static struct { double sum; float avg, max; int n; } cost;

int app_draw(uint32_t *pix)
{
    static int64_t tick, last, tidied; static int greeted, was, fresh, drawn_scr = -1; int moved, spoken = 0; PlayerInfo p; int64_t t = now_us(), t2; float f;
    now_t = t;
    if (!greeted) { greeted = 1; greet(); }
    dt = last ? (t - last) / 1e6f : 0; last = t;
    if (dt > .05f) dt = .05f;
    job_poll(); update_poll();
    if (icons_poll(opt_icons)) fresh = 1;
    if (t - tidied > 1000000) { http_tidy(0); clock_tick(); tidied = t; }
    mini_step(t);
    if (about_shown() && t - about_t > 1000000) { int id[MAXLISTS], n, at, i; set_rows(id); at = id[psel[page]]; about_ask(); n = set_rows(id); for (i = 0; i < n; i++) if (id[i] == at) psel[page] = i; if (psel[page] >= n) psel[page] = n - 1; }
    if (scr == SCR_PLAY) {
        int v, bar; float to;
        if (retry_at) {
            static int shown; int left = (int)((retry_at - t + 999999) / 1000000);
            if (t >= retry_at) { int n = retry_n + 1; start_play(&play, play_list, play_back); retry_n = n; }
            else if (left != shown) { shown = left; dirty = 1; }
        }
        player_info(&p);
        if (retry_n && p.state == PL_PLAYING && p.pos > 0 && t - play_t0 > 20000000) retry_n = 0;      /* it is well again */
        if (next_at) {
            static int shown; int left = (int)((next_at - t + 999999) / 1000000);
            if (t >= next_at) { ep_go(); player_info(&p); } else if (left != shown) { shown = left; dirty = 1; }
        }
        v = p.shown > 0 && p.state != PL_ERROR && p.state != PL_OPENING && !(p.state == PL_ENDED && ep_next());
        if (p.state != last_state || v != video_on_screen) {
            if (p.state == PL_BUFFERING && last_state != PL_BUFFERING) buffering_since = t;
            if (v && !video_on_screen) { bar_v = 1; if (!bar_off) bar_show(); }        /* five seconds from the first picture */
            retry_at = p.state == PL_ERROR && p.passing && retry_n < RETRIES ? t + 5000000 : 0;
            next_at = p.state == PL_ENDED && opt_next && ep_next() ? t + 10000000 : 0;
            last_state = p.state; video_on_screen = v; dirty = 1;
        }
        { const char *s; if (play_kind != KIND_LIVE && player_subs_text(&s)) { layout_subs(s); spoken = 1; } }
        if (p.state == PL_PLAYING && !viewed_at) viewed_at = t + 5000000;         /* not what is only passed by */
        else if (p.state == PL_PLAYING && viewed_at > 0 && t > viewed_at) { viewed_at = -1; viewed(); }
        if (p.state == PL_PLAYING && play_kind != KIND_LIVE && t - last_save > 60000000) resume_save();
        bar = bar_wanted(t); to = bar;
        if (bar && bar_v <= 0) dirty = 1;           /* it may show old contents */
        if (!opt_anim) bar_v = to;
        else if (bar_v < to) { bar_v += dt / .22f; if (bar_v > 1) bar_v = 1; }
        else if (bar_v > to) { bar_v -= dt / .25f; if (bar_v < 0) bar_v = 0; }
        if (tuning) bar_blend = 1; else if (bar_v <= 0) bar_blend = 0;
        if (toast_until && t >= toast_until) { toast_until = 0; if (!tuning) tune_close(); }      /* also saves the choice */
        if (!opt_anim) toast_v = toast_until != 0;
        else if (toast_until) { toast_v += dt / .2f; if (toast_v > 1) toast_v = 1; }
        else { toast_v -= dt / .25f; if (toast_v < 0) toast_v = 0; }
        if (t - tick > 500000 && (bar || !v)) dirty = 1;
        if (!v && toast_v > 0 && toast_v < 1) dirty = 1;
        if (v && !bar && toast_v <= 0 && !toast_until) { was = t < notice_until; if (!dirty || bar_v <= 0) dirty = moving = fading = fresh = 0; }        /* nothing of it can be seen */
        dirty |= spoken;
    } else if (video_on_screen) { video_on_screen = 0; dirty = 1; }
    if (job && job->type != JOB_EPG && scr != SCR_PLAY && t - tick > 300000) dirty = 1;       /* its progress */
    if ((t < notice_until) != was) { was = t < notice_until; notice_t0 = t; dirty = 1; }
    if (moving && t - tick > (mini && cost.avg > 14 ? 100000 : cost.avg > (mini ? 5 : 11) ? 30000 : 0)) dirty = 1;      /* a slow console gets fewer steps, and beside the mini player the picture comes first */
    if ((spinning || fading || fresh) && t - tick > 32000) dirty = 1;
    if (!dirty) return 0;
    moved = moving; dirty = moving = spinning = fading = fresh = 0;
    /* movements go on from the last picture, which a slow console may have skipped some refreshes ago */
    if (moved && t - tick > dt * 1e6f) dt = t - tick < 50000 ? (t - tick) / 1e6f : .05f;
    tick = t;
    if (scr != drawn_scr) {
        if (scr == SCR_PLAY || drawn_scr == SCR_PLAY) menu_buttons.n = play_buttons.n = 0;
        scr_dir = scr == SCR_EPISODES || (scr == SCR_GUIDE && drawn_scr == SCR_BROWSE) ? 1 : (drawn_scr == SCR_EPISODES || drawn_scr == SCR_GUIDE) && scr == SCR_BROWSE ? -1 : 0;
        l_ep.ready = l_guide.ready = 0; drawn_scr = scr; scr_t0 = t;
    }
    if (pal_t0) { float a = since(pal_t0, 350); int i; for (i = 0; i < NPAL; i++) ui_pal[i] = ui_mix(pal_from[i], pal_to[i], a); if (a >= 1) pal_t0 = 0; }
    ui_target(pix); ui_noclip(); ui_alpha(1); ui_offset(0, 0);
    scr_a = since(scr_t0, 240);
    if (scr != SCR_PLAY || !video_on_screen) ui_fill(0, 0, UI_W, UI_H, C_BG);
    fx(1);
    if (fitting) { fx(1); ui_alpha(1); ui_offset(0, 0); draw_fit(); }
    else if (scr == SCR_SETUP) draw_setup();
    else if (scr == SCR_BROWSE) draw_browse();
    else if (scr == SCR_EPISODES) draw_episodes();
    else if (scr == SCR_GUIDE) draw_guide();
    else {
        if (!video_on_screen || bar_v > 0 || bar_wanted(t)) { ui_offset(0, 0); draw_play(&p, !video_on_screen); }
        ui_offset(0, 0); ui_alpha(1);
        if (video_on_screen) { draw_subs(); if (toast_v > 0 || toast_until) draw_toast(0); } else if (toast_v > 0) draw_toast(app_toast() - TOAST_H);
    }
    if (scr != SCR_PLAY && !fitting) draw_mini();
    t2 = now_us(); f = (t2 - t) / 1000.f;
    cost.sum += f; cost.n++; cost.avg += (f - cost.avg) * .1f;
    if (f > cost.max && cost.n > 30) cost.max = f;      /* the first ones load letters */
    if (cost.n == 300) LOG("drawing takes %.1f ms on average, %.1f ms at most", cost.sum / cost.n, cost.max);
    return 1;
}

void app_init(void)
{
    int i, j;
    ui_init();
    nlists = read_config(path("source.txt"), lists, &cur);
    for (i = 0; i < nlists; i++) {
        for (j = 0; j < i && lists[j].id != lists[i].id; j++) ;
        if (lists[i].id < 1 || j < i) lists[i].id = free_id();
        if (!lists[i].name[0]) suggest_name(&lists[i]);
    }
    if (nlists) src = lists[cur]; else { scr = SCR_SETUP; page = PG_SETUP; }
    load_own();
    if (nlists) source_changed(1);
    vol_apply(); snd_apply(); clock_tick(); look_update(1); player_subs_language(opt_subs); player_sounds_language(opt_voice);
    up_due = now_us() + 3000000;
}

void app_shutdown(void)
{
    int i; Job *j;
    if (scr == SCR_PLAY) stop_play();
    mini_close();
    if (changed) save_config();
    job_drop(); update_stop(); icons_stop();
    /* a thread can be stuck looking up a name: that is not worth waiting for */
    for (i = 0; i < 200 && (j = given_up); ) if (j->done) { given_up = j->next; thread_join(j->t); job_free(j); } else { sleep_us(10000); i++; }
    http_tidy(1);
    if (cost.n) LOG("drawing: %d times, %.1f ms on average, %.1f ms at most", cost.n, cost.sum / cost.n, cost.max);
}
