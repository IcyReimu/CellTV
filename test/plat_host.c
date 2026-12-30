/* CellTV on a PC, for tests: threads, a clock and a script of button presses. GPL-3.0-or-later. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <pthread.h>
#include <time.h>
#include <malloc.h>
#include <unistd.h>
#include "../src/celltv.h"
#include "libavcodec/avcodec.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
struct Mutex { pthread_mutex_t m; }; struct Thread { pthread_t t; void (*fn)(void *); void *a; };
Mutex *mutex_new(void) { Mutex *m = malloc(sizeof *m); pthread_mutex_init(&m->m, 0); return m; }
void mutex_free(Mutex *m) { free(m); }
void mutex_lock(Mutex *m) { pthread_mutex_lock(&m->m); }
void mutex_unlock(Mutex *m) { pthread_mutex_unlock(&m->m); }
static void *tr(void *a) { Thread *t = a; t->fn(t->a); return 0; }
Thread *thread_start(void (*fn)(void *), void *a, int p, const char *n) { Thread *t = malloc(sizeof *t); t->fn = fn; t->a = a; pthread_create(&t->t, 0, tr, t); return t; }
void thread_join(Thread *t) { pthread_join(t->t, 0); free(t); }
static volatile int64_t held, behind;        /* the clock can be stopped to take every single picture of a movement */
int64_t now_us(void) { struct timespec t; if (held) return held; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000LL + t.tv_nsec / 1000 - behind; }
void sleep_us(int u) { usleep(u); }
/* CLOCK=HH:MM starts the day there, SPEED=n lets n seconds pass in one, US=1 is the American way to write it */
int64_t plat_local_time(int *h12, int *mdy)
{
    static time_t t0; static int64_t from; const char *c = getenv("CLOCK"); int h, m; time_t t = time(NULL);
    *h12 = *mdy = getenv("US") != NULL;
    if (!t0) { t0 = t; from = t + localtime(&t)->tm_gmtoff; if (c && sscanf(c, "%d:%d", &h, &m) == 2) from = 1798329600LL + h * 3600 + m * 60; }
    return from + (t - t0) * (getenv("SPEED") ? atoi(getenv("SPEED")) : 1);
}
int plat_random(unsigned char *b, size_t n) { FILE *f = fopen("/dev/urandom", "rb"); int r = fread(b, 1, n, f) != n; fclose(f); return r; }
void plat_log(const char *f, ...) { va_list a; va_start(a, f); vfprintf(stderr, f, a); va_end(a); fputc('\n', stderr); }
void plat_memory(int *u, int *h) { struct mallinfo2 m = mallinfo2(); *u = (int)(m.uordblks >> 10); *h = (int)(m.arena >> 10); }
void plat_about(int what, char *o, size_t n)
{
    static const char *const v[NABOUT] = { "Wi-Fi, signal 82%", "192.168.1.23", "192.168.1.1", "192.168.1.1", "CPU 62 °C, RSX 58 °C", "4.91", "1280 x 720, 16:9", "118.4 GB", "71 of 213 MB" };
    snprintf(o, n, "%s", what == ABOUT_HEAT && getenv("NOHEAT") ? "" : v[what]);
}
const char *plat_data_dir = "/tmp/celltv-data/";
const char *plat_usb_path(int i) { return i ? NULL : "usb"; }
int audio_out_latency_us = 20000;
static double energy; static int pulled;
/* SOUND=file keeps all that is heard: floats, stereo, 48 kHz */
static void at(void *x) { static float b[512]; int64_t t = now_us(); const char *name = getenv("SOUND"); FILE *rec = name ? fopen(name, "wb") : NULL; for (;;) { int i; player_audio_pull(b, 256); if (rec) fwrite(b, 1, sizeof b, rec); for (i = 0; i < 512; i++) energy += b[i] * b[i]; pulled += 256; t += 5333; { int64_t d = t - now_us(); if (d > 0) usleep(d); } } }
int audio_out_start(void) { thread_start(at, 0, 2, "a"); return 0; }
int frames_alloc(Frame *f, int n) { int i; for (i = 0; i < n; i++) f[i].pix = malloc(FRAME_W * FRAME_H * 4); return 0; }

struct VDec { AVCodecContext *c; VDecOut o; AVFrame *f; AVPacket *p; int fed; };
VDec *vdec_open(int m2, const VDecOut *o, char *e, size_t n) { VDec *d = calloc(1, sizeof *d); const AVCodec *c = avcodec_find_decoder(m2 ? AV_CODEC_ID_MPEG2VIDEO : AV_CODEC_ID_H264); d->c = avcodec_alloc_context3(c); d->o = *o; d->f = av_frame_alloc(); d->p = av_packet_alloc(); avcodec_open2(d->c, c, 0); return d; }
static int cl(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }
static int gser;
static void take(VDec *d, volatile int *ab)
{
    while (avcodec_receive_frame(d->c, d->f) >= 0) {
        Frame *f; int x, y;
        while (!(f = d->o.get(d->o.ctx))) { if (ab && *ab) { av_frame_unref(d->f); return; } usleep(2000); }
        f->w = d->f->width; f->h = d->f->height; f->stride = f->w * 4; f->dar = (float)f->w / f->h; f->interlaced = d->f->interlaced_frame; f->serial = gser;
        f->pts = d->f->pts == AV_NOPTS_VALUE ? VD_NOPTS : d->f->pts;
        for (y = 0; y < f->h; y += 1) for (x = 0; x < f->w; x++) { int Y = 298 * (d->f->data[0][y * d->f->linesize[0] + x] - 16), U = d->f->data[1][(y / 2) * d->f->linesize[1] + x / 2] - 128, V = d->f->data[2][(y / 2) * d->f->linesize[2] + x / 2] - 128;
            f->pix[y * f->w + x] = 0xFF000000 | cl((Y + 459 * V) >> 8) << 16 | cl((Y - 55 * U - 136 * V) >> 8) << 8 | cl((Y + 541 * U) >> 8); }
        d->o.put(d->o.ctx, f, 1); av_frame_unref(d->f);
    }
}
int vdec_decode(VDec *d, const uint8_t *b, int n, int64_t pts, int64_t dts, int serial, volatile int *ab)
{ gser = serial; av_new_packet(d->p, n); memcpy(d->p->data, b, n); d->p->pts = pts == VD_NOPTS ? AV_NOPTS_VALUE : pts; avcodec_send_packet(d->c, d->p); av_packet_unref(d->p); take(d, ab); return 0; }
void vdec_flush(VDec *d) { avcodec_flush_buffers(d->c); }
void vdec_drain(VDec *d) { avcodec_send_packet(d->c, 0); take(d, 0); avcodec_flush_buffers(d->c); }
void vdec_close(VDec *d) { avcodec_free_context(&d->c); av_frame_free(&d->f); av_packet_free(&d->p); free(d); }

static char *answers[16]; static int na, ia;
static int text_pending;
void plat_text_begin(const char *t, const char *i, int p) { printf("  [keyboard: %s | %s]\n", t, p == TEXT_PASSWORD ? "***" : i); text_pending = 1; }

static uint32_t canvas[UI_W * UI_H], out[UI_W * UI_H]; static unsigned char rgb[UI_W * UI_H * 3];
static Frame *cur;
static void shot(const char *n)
{
    int x, y, y0 = 0, y1 = UI_H, dy = 0, o = app_overlay(&y0, &dy);
    memset(out, 0, sizeof out);
    if (cur && o != 2) { Place p; int half = cur->interlaced && cur->h > 400; app_place(cur, UI_W, UI_H, app_shape(), &p); for (y = 0; y < p.h; y++) for (x = 0; x < p.w; x++) out[(y + p.y) * UI_W + x + p.x] = cur->pix[((y * p.fh / p.h + p.fy) << half) * (cur->stride / 4) + x * p.fw / p.w + p.fx]; }
    if (o == 2) {
        Rect r; Place p; memcpy(out, canvas, sizeof out);
        if (cur && app_mini(&r)) {
            int half = cur->interlaced && cur->h > 400; app_place(cur, r.w, r.h, app_shape(), &p);
            for (y = 0; y < r.h; y++) for (x = 0; x < r.w; x++) { int px = x - p.x, py = y - p.y;
                if (r.x + x < UI_W && r.y + y < UI_H) out[(r.y + y) * UI_W + r.x + x] = px < 0 || py < 0 || px >= p.w || py >= p.h ? 0 : cur->pix[((p.fy + py * p.fh / p.h) << half) * (cur->stride / 4) + p.fx + px * p.fw / p.w]; }
        }
    } else if (o == 1) {
        float solid = app_bar_solid(); uint32_t *d = out + (y0 + dy) * UI_W, *s = canvas + y0 * UI_W; int i, n = (y1 - y0 - dy) * UI_W, k;
        for (i = 0; i < n; i++) {               /* see bar.fcg */
            float a = 0, r = 0; uint32_t v = 0;
            for (k = 0; k < 24; k += 8) { r = ((int)(s[i] >> k & 255) - (int)(C_SURFACE >> k & 255)) / 255.f; a += r * r * 16; }
            a += solid + 1 - (s[i] >> 24) / 255.f; if (a > 1) a = 1;
            for (k = 0; k < 24; k += 8) v |= (uint32_t)((s[i] >> k & 255) * a + (d[i] >> k & 255) * (1 - a) + .5f) << k;
            d[i] = v;
        }
    }
    if (o != 2) { int n = app_toast(); for (y = 0; y < n; y++) memcpy(out + y * UI_W + TOAST_X, canvas + (y + TOAST_H - n) * UI_W + TOAST_X, TOAST_W * 4); }
    if (o != 2) { const Rect *s; int n = app_subs(&s, &dy); for (; n > 0; n--, s++) for (y = 0; y < s->h; y++) memcpy(out + (y + s->y + dy) * UI_W + s->x, canvas + (y + s->y) * UI_W + s->x, s->w * 4); }
    for (x = 0; x < UI_W * UI_H; x++) { rgb[x * 3] = out[x] >> 16; rgb[x * 3 + 1] = out[x] >> 8; rgb[x * 3 + 2] = out[x]; }
    stbi_write_png(n, UI_W, UI_H, 3, rgb, UI_W * 3); printf("  shot %s\n", n);
}
/* Icons come from strangers: whatever is in the file, reading it must not go wrong. */
static void damage(const char *name)
{
    static uint32_t tile[ICON_W * ICON_H]; volatile int stop = 0; int i, k, n, good = 0; uint8_t *d, *b; Shrinker *s = shrinker_new();
    FILE *f = fopen(name, "rb"); if (!f) { printf("  cannot open %s\n", name); free(s); return; }
    fseek(f, 0, SEEK_END); n = ftell(f); rewind(f); d = malloc(n); n = fread(d, 1, n, f); fclose(f); srand(n);
    for (i = 0; i < 5000; i++) {
        int m = i % 8 ? n : rand() % (n + 1);
        b = calloc(1, m + 64); memcpy(b, d, m);              /* ends right after the zero bytes that must follow */
        for (k = i % 8 && m ? rand() % (i % 7 ? 6 : 200) : 0; k > 0; k--) b[rand() & 1 && m > 200 ? rand() % 200 : rand() % m] = rand() & 1 ? rand() : 255;
        good += shrink_icon(s, b, m, tile, &stop); free(b);
    }
    free(d); free(s); printf("  %s: %d of 5000 damaged copies still gave a picture\n", name, good);
}
static int drawn;
static void run(double s)
{ int64_t e = now_us() + (int64_t)(s * 1e6); while (now_us() < e) { Place p; cur = player_frame(); drawn += app_draw(canvas); if (cur) app_place(cur, UI_W, UI_H, app_shape(), &p); if (text_pending) { text_pending = 0; app_text_done(ia < na ? answers[ia++] : NULL); } usleep(16000); } }
/* film:NAME:N:BUTTON presses a button and saves the next N pictures of 1/60 s as NAME00.png and so on */
static void film(const char *arg, unsigned button)
{
    char name[200], file[220]; int i, n = 0; int64_t real; sscanf(arg, "%199[^:]:%d", name, &n);
    real = now_us(); held = real; if (button) app_input(button);
    for (i = 0; i < n; i++) { cur = player_frame(); app_draw(canvas); snprintf(file, sizeof file, "%s%02d.png", name, i); shot(file); held += 16667; }
    real = held; held = 0; behind += now_us() - real;
}
int main(int c, char **v)
{
    int i; static const struct { char k; unsigned b; } km[] = { {'u',K_UP},{'d',K_DOWN},{'l',K_LEFT},{'r',K_RIGHT},{'x',K_OK},{'o',K_BACK},{'s',K_SQUARE},{'e',K_SELECT},{'1',K_L1},{'2',K_R1},{'3',K_L2},{'4',K_R2},{'t',K_TRI}, {'a',K_START} };
    setvbuf(stdout, 0, _IOLBF, 0);
    net_init(); player_init(); sounds_init(); audio_out_start(); app_init();
    for (i = 1; i < c; i++) {
        if (!strncmp(v[i], "text:", 5)) answers[na++] = v[i] + 5;
        else if (!strncmp(v[i], "wait:", 5)) run(atof(v[i] + 5));
        else if (!strncmp(v[i], "shot:", 5)) { run(.05); shot(v[i] + 5); }
        else if (!strncmp(v[i], "film:", 5)) { unsigned b = 0; size_t j; for (j = 0; j < sizeof km / sizeof *km; j++) if (km[j].k == v[i][strlen(v[i]) - 1]) b = km[j].b; film(v[i] + 5, b); }
        else if (!strncmp(v[i], "play:", 5)) player_play(v[i] + 5, 0, 0);         /* a film from any address */
        else if (!strncmp(v[i], "seek:", 5)) player_seek((int64_t)(atof(v[i] + 5) * 1e6));
        else if (!strncmp(v[i], "remote:", 7)) { app_input(remote_key(strtol(v[i] + 7, NULL, 16))); run(.04); }        /* a button of the BD remote control */
        else if (!strcmp(v[i], "memory")) { int used, heap; plat_memory(&used, &heap); printf("  memory: %d kB used\n", used); }
        else if (!strcmp(v[i], "idle")) { run(1); drawn = 0; run(2); printf("  idle: %d pictures drawn in 2 s\n", drawn); }
        else if (!strncmp(v[i], "damage:", 7)) damage(v[i] + 7);
        else if (!strcmp(v[i], "info")) { PlayerInfo p; player_info(&p); printf("  state %d pos %.2f/%.2f shown %d skipped %d fps %.1f [%s] [%s] vq %dk aq %dms loud %.1f msg '%s'\n", p.state, p.pos / 1e6, p.dur / 1e6, p.shown, p.dropped, p.fps, p.video, p.audio, p.vq, p.aq, energy, p.msg); energy = 0; }
        else { const char *k; size_t j; for (k = v[i]; *k; k++) for (j = 0; j < sizeof km / sizeof *km; j++) if (km[j].k == *k) { app_input(km[j].b); run(.04); } }
    }
    app_shutdown(); player_exit(); return 0;
}
