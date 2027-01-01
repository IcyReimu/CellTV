/*
 * This file is part of CellTV, a PlayStation 3 IPTV player based on OpenTV
 * (https://github.com/opentvproject/opentv, Copyright (C) 2026 The OpenTV Contributors).
 * Licensed under the GNU General Public License v3.0 or later.
 */
/* One session thread opens and reads the stream, one thread decodes audio and one feeds the video
 * decoder. The audio output pulls sound; its position is the clock that pictures follow. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>
#include "libavformat/avformat.h"
#include "libavcodec/avcodec.h"
#include "libavcodec/bsf.h"
#include "libavutil/channel_layout.h"
#include "libavutil/mem.h"
#include "celltv.h"

#define RATE      48000
#define RING      (RATE * 2)              /* two seconds of sound */
#define QMAX      (10 * 1024 * 1024)
#define QHARD     (20 * 1024 * 1024)
#define SPARE     (2048 * 1024)            /* of one other version of the sound */
#define JUMP      5000000LL
#define NOPTS     AV_NOPTS_VALUE

/* change: from this piece on another decoder (sound) or filter (picture, may be none) is to be used */
typedef struct Pkt { struct Pkt *next; AVPacket *p; int64_t pts, dts; int serial, change; AVCodecContext *actx; AVBSFContext *bsf; } Pkt;
typedef struct { Pkt *head, *tail; int bytes, count; int64_t last; } Queue;

static struct {
    Mutex *m;
    Thread *session;
    /* request */
    char spec[URL_SIZE]; int live, pending; int64_t start;
    volatile int abort;                   /* ends the current session */
    volatile int quit, gone;              /* the program ends; the session thread has ended */
    /* session */
    int active, state; char msg[ERR_SIZE];
    int has_a, has_v, eof, serial, seekable;
    volatile int threads_stop;
    int adone, vdone;
    Queue a, v;
    int64_t t0, dur;                      /* start time and length of the stream */
    int64_t seek; int seek_req;
    char headers[1024]; int pieces;
    Http *ready; char ready_url[URL_SIZE];    /* already connected, for the first who asks for this address */
    Dash *dash;                           /* the channel is DASH; FFmpeg gets playlists made here */
    AVCodecContext *actx; VDec *vd; AVBSFContext *bsf; int mpeg2;
    char vinfo[96], ainfo[96];
    /* sound */
    float ring[RING * 2]; int rd, fill; int64_t endpts;
    float gain;                           /* what the user wants */
    int playing, paused, aserial;
    /* clock without sound */
    int64_t wpts, wtime;
    int64_t delay;                        /* of the sound against the pictures */
    /* pictures */
    Frame f[NFRAMES]; Frame *cur, *prev;
    /* the sound: all versions of it, and the one that is played. apart: each has a list of its own, so that another one
     * means to open the channel again. pick: chosen by the user for what is playing now, or -1 */
    SoundTrack snd[SOUNDS_MAX]; int snd_stream[SOUNDS_MAX], nsnd, snd_on, snd_apart, snd_pick, snd_req; Queue spare[SOUNDS_MAX]; char snd_lang[16], pick_lang[16];
    int64_t last_shown; int shown, dropped, late, refused, passing, pictured, nopic;
    /* pictured: 1 = the playlist promises a picture, 2 = it does not say. nopic: opened again so often because it was missing */
    int64_t fps_t; int fps_n; float fps;
    /* subtitles: of all languages if they lie between the pictures anyway, otherwise only of the chosen one */
    SubTrack sub[SUBS_MAX]; int sub_stream[SUBS_MAX], nsub, sub_pics, sub_on, sub_all, sub_req; char sub_lang[16];
} P;

/* ---- FFmpeg's network, see libavformat/celltvproto.c ---- */
int celltv_net_aborted(void) { return P.abort; }
static char g_neterr[ERR_SIZE];
typedef struct { Http *h; char *text; int n, at; char *url; } Net;         /* a connection, or a playlist made here */
#define MADE_HERE "http://celltv.invalid/"
static const char *const dash_url[2] = { MADE_HERE "picture.m3u8", MADE_HERE "sound.m3u8" };

static void *net_new(Http *h, char *text, const char *url)
{
    Net *n = calloc(1, sizeof *n);
    if (!n) { if (h) http_close(h); free(text); return NULL; }
    n->h = h; n->text = text; n->n = text ? strlen(text) : 0; n->url = text ? strdup(url) : NULL;
    return n;
}
void *celltv_net_open(const char *url, int64_t off, int64_t end, int64_t *size, int *seekable, int *status)
{
    if (P.dash && !strncmp(url, MADE_HERE, sizeof MADE_HERE - 1)) {
        char *t = dash_list(P.dash, !strcmp(url, dash_url[1]));
        *size = 0; *seekable = 0; *status = 0;
        return t ? net_new(NULL, t, url) : NULL;
    }
    /* a channel sent in short pieces (HLS) asks the same server again every few seconds */
    size_t n = strcspn(url, "?#"); Http *h;
    if (n > 5 && !strncasecmp(url + n - 5, ".m3u8", 5)) P.pieces = 1;
    if (P.ready && !off && !end && !strcmp(url, P.ready_url)) { h = P.ready; P.ready = NULL; *status = 200; g_neterr[0] = 0; }
    else h = http_open(url, P.headers, off, end, P.pieces ? HTTP_KEEP : 0, &P.abort, status, g_neterr, sizeof g_neterr);
    if (h) { *size = http_size(h); *seekable = http_seekable(h); }
    else if (!P.abort) LOG("open failed: %s", g_neterr);
    return h ? net_new(h, NULL, NULL) : NULL;
}
int celltv_net_read(void *x, unsigned char *b, int n)
{
    Net *f = x;
    if (f->h) return http_read(f->h, b, n);
    if (n > f->n - f->at) n = f->n - f->at;
    memcpy(b, f->text + f->at, n); f->at += n;
    return n;
}
void celltv_net_close(void *x) { Net *f = x; if (f->h) http_close(f->h); free(f->text); free(f->url); free(f); }
const char *celltv_net_url(void *x) { Net *f = x; return f->h ? http_url(f->h) : f->url ? f->url : ""; }

/* ---- queues ---- */
static void pkt_free(Pkt *k) { av_packet_free(&k->p); avcodec_free_context(&k->actx); av_bsf_free(&k->bsf); free(k); }
/* A change of decoder that is thrown away unused has to be made again: returns 1 then. */
static int q_clear(Queue *q)
{
    Pkt *k, *n; int lost = 0;
    for (k = q->head; k; k = n) { n = k->next; lost |= k->change; pkt_free(k); }
    memset(q, 0, sizeof *q);
    return lost;
}
static Pkt *q_put(Queue *q, AVPacket *p, int64_t pts, int64_t dts, int serial)
{
    Pkt *k = calloc(1, sizeof *k);
    if (!k) { av_packet_free(&p); return NULL; }
    k->p = p; k->pts = pts; k->dts = dts; k->serial = serial;
    if (q->tail) q->tail->next = k; else q->head = k;
    q->tail = k; q->bytes += p->size + 200; q->count++;
    if (pts != NOPTS) q->last = pts;
    return k;
}
/* forgets what is over */
static void q_drop(Queue *q, int64_t before)
{
    Pkt *k;
    while ((k = q->head) && ((k->pts != NOPTS && k->pts < before) || q->bytes > SPARE)) { q->head = k->next; if (!q->head) q->tail = NULL; q->bytes -= k->p->size + 200; q->count--; pkt_free(k); }
}
static void spare_clear(void) { int i; for (i = 0; i < SOUNDS_MAX; i++) q_clear(&P.spare[i]); }
static Pkt *q_get(Queue *q)
{
    Pkt *k;
    mutex_lock(P.m);
    k = q->head;
    if (k) { q->head = k->next; if (!q->head) q->tail = NULL; q->bytes -= k->p->size + 200; q->count--; }
    mutex_unlock(P.m);
    return k;
}
static void set_state(int st, const char *fmt, const char *arg)
{
    mutex_lock(P.m);
    if (P.abort) { mutex_unlock(P.m); return; }     /* already being replaced */
    P.state = st;
    snprintf(P.msg, sizeof P.msg, fmt ? fmt : "", arg ? arg : "");
    mutex_unlock(P.m);
}

/* ---- sound ---- */
static float within(float v) { return v > 1 ? 1 : v < -1 ? -1 : v; }
static void ring_write(const float *s, int n, int64_t endpts, int serial)
{
    while (n > 0 && !P.threads_stop && serial == P.serial) {
        int k;
        mutex_lock(P.m);
        k = RING - P.fill;
        if (k > n) k = n;
        if (k > 0) {
            int w = (P.rd + P.fill) % RING, a = RING - w;
            if (a > k) a = k;
            memcpy(P.ring + w * 2, s, a * 8);
            memcpy(P.ring, s + a * 2, (k - a) * 8);
            P.fill += k; s += k * 2; n -= k;
            P.endpts = endpts - (int64_t)n * 1000000 / RATE;
        }
        mutex_unlock(P.m);
        if (n > 0) sleep_us(5000);
    }
}

void player_volume(float gain) { mutex_lock(P.m); P.gain = gain; mutex_unlock(P.m); }

/* Above the normal volume, loud parts would be cut off, which sounds harsh. They are turned down instead, at
 * once, and slowly up again. */
static void loudness(float *o, int n, float gain)
{
    static float now = 1; float to = gain, top = 0, step; int i, m = n < 64 ? n : 64;
    if (gain == 1 && now == 1) return;
    if (gain > 1) {
        for (i = 0; i < n * 2; i++) { float v = fabsf(o[i]); if (v > top) top = v; }
        if (top * to > 1) to = 1 / top;
        if (to > now && to - now > now * .02f) to = now * 1.02f + .0001f;        /* some 200 ms for all of it */
    }
    step = (to - now) / m;                          /* never in one step: that would click */
    for (i = 0; i < n; i++) {
        if (i < m) now += step;
        o[i * 2] = within(o[i * 2] * now); o[i * 2 + 1] = within(o[i * 2 + 1] * now);
    }
    now = to;
}

void player_audio_pull(float *o, int n)
{
    int k = 0; float gain;
    mutex_lock(P.m);
    gain = P.gain;
    if (P.active && P.playing && !P.paused && P.has_a) {
        k = n < P.fill ? n : P.fill;
        if (k) {
            int a = RING - P.rd;
            if (a > k) a = k;
            memcpy(o, P.ring + P.rd * 2, a * 8);
            memcpy(o + a * 2, P.ring, (k - a) * 8);
            P.rd = (P.rd + k) % RING; P.fill -= k;
        }
        if (k < n && !P.adone) P.playing = 0;            /* ran dry: buffer again */
    }
    mutex_unlock(P.m);
    if (k < n) memset(o + k * 2, 0, (n - k) * 8);
    if (k) loudness(o, n, gain);
    sounds_mix(o, n, k > 0);
}

/* Adds one channel to a stereo mix. */
static void mix_channel(float *o, const AVFrame *f, int ch, float l, float r)
{
    int planar = av_sample_fmt_is_planar(f->format), step = planar ? 1 : f->channels, i, n = f->nb_samples;
    const uint8_t *d = planar ? f->extended_data[ch] : f->data[0] + ch * av_get_bytes_per_sample(f->format);
#define ADD(type, full) { const type *s = (const type *)d; l *= full; r *= full; for (i = 0; i < n; i++, s += step) { o[i * 2] += *s * l; o[i * 2 + 1] += *s * r; } }
    switch (av_get_packed_sample_fmt(f->format)) {
    case AV_SAMPLE_FMT_FLT: ADD(float, 1.f) break;
    case AV_SAMPLE_FMT_S16: ADD(int16_t, 1.f / 32768) break;
    case AV_SAMPLE_FMT_S32: ADD(int32_t, 1.f / 2147483648.f) break;
    default: break;
    }
}

typedef struct { float l, r; double pos; float *mix, *out; int mixcap, cap; } Resamp;

/* Any layout to stereo at 48 kHz, linear interpolation. Returns frames in r->out. */
static int convert(Resamp *r, const AVFrame *f)
{
    int c = f->channels, i, n = 0, ns = f->nb_samples, need = (int)((int64_t)ns * RATE / f->sample_rate) + 8, ch;
    float gl[8] = {0}, gr[8] = {0}, sum = 0, *m;
    uint64_t lay = f->channel_layout && av_get_channel_layout_nb_channels(f->channel_layout) == c ? f->channel_layout : av_get_default_channel_layout(c);
    if (c > 8) c = 8;
    if (need > r->cap) { free(r->out); r->out = malloc(need * 8); r->cap = r->out ? need : 0; }
    if (ns > r->mixcap) { free(r->mix); r->mix = malloc(ns * 8); r->mixcap = r->mix ? ns : 0; }
    if (!r->out || !r->mix) return 0;
    if (c == 1) gl[0] = gr[0] = 1;
    else for (ch = 0; ch < c; ch++) {
        uint64_t b = av_channel_layout_extract_channel(lay, ch);
        if (b == AV_CH_FRONT_LEFT) gl[ch] = 1;
        else if (b == AV_CH_FRONT_RIGHT) gr[ch] = 1;
        else if (b == AV_CH_FRONT_CENTER || b == AV_CH_BACK_CENTER) gl[ch] = gr[ch] = .707f;
        else if (b & (AV_CH_SIDE_LEFT | AV_CH_BACK_LEFT)) gl[ch] = .707f;
        else if (b & (AV_CH_SIDE_RIGHT | AV_CH_BACK_RIGHT)) gr[ch] = .707f;       /* the deep effects channel is left out */
    }
    for (ch = 0; ch < c; ch++) sum += gl[ch];
    sum = sum > 1 ? 1 / sqrtf(sum) : 1;
    m = r->mix; memset(m, 0, ns * 8);
    for (ch = 0; ch < c; ch++) if (gl[ch] || gr[ch]) mix_channel(m, f, ch, gl[ch] * sum, gr[ch] * sum);
    if (f->sample_rate == RATE && r->pos == 0) {                /* nearly always: nothing to interpolate */
        for (i = 0; i < ns; i++) { r->out[i * 2] = within(r->l); r->out[i * 2 + 1] = within(r->r); r->l = m[i * 2]; r->r = m[i * 2 + 1]; }
        return ns;
    }
    for (i = 0; i < ns; i++) {
        float L = m[i * 2], R = m[i * 2 + 1];
        while (r->pos < 1 && n < r->cap) {
            float t = r->pos;
            r->out[n * 2] = within(r->l + (L - r->l) * t); r->out[n * 2 + 1] = within(r->r + (R - r->r) * t);
            n++; r->pos += (double)f->sample_rate / RATE;
        }
        r->pos -= 1; r->l = L; r->r = R;
    }
    return n;
}

static void audio_thread(void *arg)
{
    AVFrame *f = av_frame_alloc();
    Resamp rs; int serial = -1; int64_t next = NOPTS;
    memset(&rs, 0, sizeof rs);
    while (!P.threads_stop) {
        Pkt *k = q_get(&P.a);
        int r;
        if (!k) { if (P.eof) P.adone = 1; sleep_us(4000); continue; }
        P.adone = 0;
        if (k->change) { avcodec_free_context(&P.actx); P.actx = k->actx; k->actx = NULL; }
        if (k->serial != serial) {
            avcodec_flush_buffers(P.actx); serial = k->serial; next = NOPTS;
            mutex_lock(P.m);
            if (serial == P.serial) { P.rd = P.fill = 0; P.aserial = serial; }
            mutex_unlock(P.m);
        }
        k->p->pts = k->pts;
        r = avcodec_send_packet(P.actx, k->p);
        pkt_free(k);
        if (r < 0 && r != AVERROR(EAGAIN)) continue;
        while (avcodec_receive_frame(P.actx, f) >= 0) {
            int n;
            int64_t pts = f->pts;
            if (f->sample_rate <= 0 || f->channels <= 0) { av_frame_unref(f); continue; }
            n = convert(&rs, f);
            if (pts == NOPTS) pts = next;
            if (pts == NOPTS) { av_frame_unref(f); continue; }
            /* where sound is missing it stays silent, so that the clock keeps in step with what is heard */
            if (next != NOPTS && pts - next > 30000 && pts - next < 3000000) {
                static const float none[960]; int left = (int)((pts - next) * RATE / 1000000), c;
                for (; left > 0; left -= c) { c = left < 480 ? left : 480; ring_write(none, c, pts - (int64_t)(left - c) * 1000000 / RATE, serial); }
            }
            next = pts + (int64_t)f->nb_samples * 1000000 / f->sample_rate;
            av_frame_unref(f);
            ring_write(rs.out, n, next, serial);
        }
    }
    av_frame_free(&f); free(rs.out); free(rs.mix);
}

/* ---- pictures ---- */
static Frame *frame_get(void *ctx)
{
    int i; Frame *f = NULL;
    mutex_lock(P.m);
    for (i = 0; i < NFRAMES && !f; i++) if (P.f[i].state == 0) { f = &P.f[i]; f->state = 1; }
    mutex_unlock(P.m);
    return f;
}
static void frame_put(void *ctx, Frame *f, int ok)
{
    static int64_t last;
    mutex_lock(P.m);
    if (!ok) { f->state = 0; mutex_unlock(P.m); return; }
    if (f->pts == VD_NOPTS) f->pts = last + 40000;
    last = f->pts;
    f->state = f->serial == P.serial ? 2 : 0;
    mutex_unlock(P.m);
}

/* ---- checking the video before the decoder sees it ----
 * Joining a live channel, or losing data, can leave pieces that hold no complete picture or refer to
 * settings that never arrived. The decoder must not get those. */
static struct {
    int started;                        /* a full picture went in since the last start */
    unsigned pps[8];                    /* picture settings (PPS) seen, one bit each */
    uint8_t set[2048]; int nset;        /* the latest SPS and PPS, to repeat at a start */
    uint8_t sps[256]; int nsps, other;  /* the SPS in use; another one came, so the decoder has to start anew */
    int skipped;
} H;

typedef struct { const uint8_t *p, *e; int bit; } Bits;
static unsigned bit1(Bits *b) { unsigned v; if (b->p >= b->e) return 1; v = *b->p >> (7 - b->bit) & 1; if (++b->bit == 8) { b->bit = 0; b->p++; } return v; }
static unsigned ue(Bits *b) { int z = 0, i; unsigned v = 0; while (!bit1(b) && z < 31) z++; for (i = 0; i < z; i++) v = v << 1 | bit1(b); return (1u << z) - 1 + v; }

/* Next start code at or after p: returns the byte after 00 00 01, or NULL. */
static const uint8_t *nal(const uint8_t *p, const uint8_t *e)
{
    for (; p + 3 < e; p++) if (p[2] > 1) p += 2; else if (!p[0] && !p[1] && p[2] == 1) return p + 3;
    return NULL;
}

/* Returns 1 if this piece may go to the decoder. *need: put the saved settings in front of it. */
static int au_ok(const uint8_t *d, int n, int key, int *need)
{
    const uint8_t *e = d + n, *p, *q;
    int sps = 0, pps = 0, slices = 0, first = 0, bad = 0;
    *need = 0;
    if (P.mpeg2) {
        int pic = 0, seq = 0;
        for (p = nal(d, e); p; p = nal(p, e)) { if (*p == 0x00) pic = 1; else if (*p == 0xB3) seq = 1; else if (*p >= 1 && *p <= 0xAF) slices++; }
        if (!pic || !slices || (!H.started && !seq)) return 0;
        H.started = 1;
        return 1;
    }
    for (p = nal(d, e); p; p = q) {
        int t = *p & 31;
        q = nal(p, e);
        if (t == 7 || t == 8) {
            const uint8_t *z = q ? q - 3 : e; int len = (int)(z - p);
            Bits b = { p + 1, z, 0 };
            if (t == 7) {
                if (!sps) {
                    H.nset = 0; memset(H.pps, 0, sizeof H.pps);
                    if (len <= (int)sizeof H.sps && (len != H.nsps || memcmp(H.sps, p, len))) { H.other = H.nsps > 0; memcpy(H.sps, p, len); H.nsps = len; }
                }
                sps = 1;
            }
            else { unsigned id = ue(&b); if (id < 256) H.pps[id >> 5] |= 1u << (id & 31); pps = 1; }
            if (H.nset + len + 4 <= (int)sizeof H.set) { memcpy(H.set + H.nset, "\0\0\0\1", 4); memcpy(H.set + H.nset + 4, p, len); H.nset += len + 4; }
        } else if (t == 1 || t == 5) {
            Bits b = { p + 1, q ? q - 3 : e, 0 };
            unsigned mb = ue(&b), type = ue(&b), id = ue(&b);
            if (!slices && !mb) first = 1;
            slices++;
            if (type > 9 || id > 255 || !(H.pps[id >> 5] >> (id & 31) & 1)) bad = 1;
        }
    }
    if (!slices || bad) return 0;
    if (!H.started) {
        if (!first || !key || (!sps && !H.nset)) return 0;
        *need = !(sps && pps);
        H.started = 1;
    }
    return 1;
}

static void video_one(uint8_t *d, int n, int64_t pts, int64_t dts, int serial, int key)
{
    int need;
    if (!au_ok(d, n, key, &need)) { H.skipped++; return; }
    /* another size or format, for instance in advertisements: first all pictures of the old one have to come out */
    if (H.other) { vdec_drain(P.vd); H.other = 0; }
    if (H.skipped) { LOG("left out %d unusable pieces of video", H.skipped); H.skipped = 0; }
    if (need) {
        uint8_t *b = malloc(H.nset + n);
        if (!b) return;
        memcpy(b, H.set, H.nset); memcpy(b + H.nset, d, n);
        vdec_decode(P.vd, b, H.nset + n, pts == NOPTS ? VD_NOPTS : pts, dts == NOPTS ? VD_NOPTS : dts, serial, &P.threads_stop);
        free(b);
    } else vdec_decode(P.vd, d, n, pts == NOPTS ? VD_NOPTS : pts, dts == NOPTS ? VD_NOPTS : dts, serial, &P.threads_stop);
}

static void video_thread(void *arg)
{
    int serial = -1, waited = 0;
    AVPacket *o = av_packet_alloc();
    memset(&H, 0, sizeof H);
    while (!P.threads_stop) {
        Pkt *k = q_get(&P.v);
        if (!k) {
            if (P.eof && !P.vdone) { vdec_drain(P.vd); P.vdone = 1; }
            sleep_us(3000); continue;
        }
        P.vdone = 0;
        if (k->change) { av_bsf_free(&P.bsf); P.bsf = k->bsf; k->bsf = NULL; }
        if (k->serial != serial) { if (serial >= 0) vdec_flush(P.vd); if (P.bsf) av_bsf_flush(P.bsf); serial = k->serial; H.started = 0; waited = 0; }
        /* the decoder needs a key picture to start; some channels never mark one, so do not wait forever */
        /* and leave out damaged pictures, unless they are key pictures, which are worth a try */
        int key = (k->p->flags & AV_PKT_FLAG_KEY) || (!H.started && ++waited > 250);
        if ((k->p->flags & AV_PKT_FLAG_CORRUPT) && !(k->p->flags & AV_PKT_FLAG_KEY)) { H.skipped++; pkt_free(k); continue; }
        if (serial == P.serial) {
            if (P.bsf) {
                if (av_bsf_send_packet(P.bsf, k->p) >= 0)
                    while (av_bsf_receive_packet(P.bsf, o) >= 0) { video_one(o->data, o->size, k->pts, k->dts, serial, key); av_packet_unref(o); }
            } else video_one(k->p->data, k->p->size, k->pts, k->dts, serial, key);
        }
        pkt_free(k);
    }
    av_packet_free(&o);
}

/* The time that the pictures have to show. With the lock held. */
static int64_t clock_now(void)
{
    if (P.has_a && !(P.adone && P.fill == 0))
        return P.endpts - (int64_t)P.fill * 1000000 / RATE - audio_out_latency_us + P.delay;
    return P.paused || !P.playing ? P.wpts : P.wpts + now_us() - P.wtime;
}

static void set_wall(int64_t pts) { P.wpts = pts; P.wtime = now_us(); }

static Frame *lowest(int *n)
{
    int i; Frame *b = NULL; *n = 0;
    for (i = 0; i < NFRAMES; i++) if (P.f[i].state == 2) { ++*n; if (!b || P.f[i].pts < b->pts) b = &P.f[i]; }
    return b;
}

static void show(Frame *f)
{
    int64_t t = now_us();
    if (P.prev) P.prev->state = 0;
    P.prev = P.cur; P.cur = f; f->state = 3;
    P.last_shown = t; P.shown++;
    if (++P.fps_n >= 50) { P.fps = P.fps_n * 1e6f / (t - P.fps_t + 1); P.fps_n = 0; P.fps_t = t; }
}

/* how much is loaded and not yet played */
static int64_t loaded(void)
{
    if (P.has_a) return (int64_t)P.fill * 1000000 / RATE + (P.a.count && P.a.last > P.endpts ? P.a.last - P.endpts : 0);
    return P.v.head && P.v.head->pts != NOPTS && P.v.last > P.v.head->pts ? P.v.last - P.v.head->pts : 0;
}

/* Decides when enough is loaded to start or go on after running dry. */
static void check_start(int nframes)
{
    /* if the sound comes later, the pictures use up what is loaded that much earlier */
    int64_t want = (P.live ? 1200000 : 400000) + (P.has_a && P.has_v && P.delay > 0 ? P.delay : 0);
    int full = P.a.bytes + P.v.bytes > QMAX * 9 / 10 || P.eof;
    if (P.playing || P.paused || (P.state != PL_BUFFERING && P.state != PL_PLAYING)) return;
    if (P.has_a && (P.aserial != P.serial || (P.fill < RATE / 5 && !P.adone))) return;
    if (P.has_v && !nframes && !P.vdone && !P.cur) return;
    if (loaded() < want && !full) return;
    P.playing = 1; P.state = PL_PLAYING;
    P.wtime = now_us();
}

Frame *player_frame(void)
{
    Frame *f, *ret;
    int n, i;
    mutex_lock(P.m);
    if (!P.active) {
        /* let the screen finish with the old pictures: one is released per refresh */
        if (P.prev) { P.prev->state = 0; P.prev = NULL; }
        else if (P.cur) { P.cur->state = 0; P.cur = NULL; }
        mutex_unlock(P.m);
        return NULL;
    }
    for (i = 0; i < NFRAMES; i++) if (P.f[i].state == 2 && P.f[i].serial != P.serial) P.f[i].state = 0;
    f = lowest(&n);
    check_start(n);
    if (P.state == PL_PLAYING && !P.playing && !P.eof) P.state = PL_BUFFERING;
    if (f && (!P.cur || P.cur->serial != P.serial)) {
        if (!P.has_a) set_wall(f->pts);
        show(f);                                   /* first picture right away */
    } else if (f && P.playing && !P.paused) {
        int64_t c = clock_now(), d = f->pts - c;
        if (d > JUMP || d < -JUMP) {               /* timestamps jumped: keep a steady pace */
            if (now_us() - P.last_shown > 38000) { show(f); if (!P.has_a) set_wall(f->pts); }
        } else if (d <= 8000) {
            for (;;) {                             /* late: skip to the newest one that is due */
                Frame *g; int s = f->state;
                f->state = 1; g = lowest(&n); f->state = s;
                if (!g || g->pts > c) break;
                f->state = 0; P.dropped++; f = g;
            }
            if (f->pts < c - 25000) P.late++;       /* more than one refresh after its time */
            show(f);
        }
    }
    if (P.eof && P.state == PL_PLAYING && (!P.has_a || (P.adone && !P.fill)) && (!P.has_v || (P.vdone && !lowest(&n)))) P.state = PL_ENDED;
    ret = P.cur;
    mutex_unlock(P.m);
    return ret;
}

/* ---- opening ---- */

/* The value of a name in a line of a playlist, such as BANDWIDTH=1200000 or AUDIO="main". */
static int attr(const char *l, const char *name, char *out, size_t osz)
{
    size_t n = strlen(name), k = 0; const char *p = l; int quoted;
    while ((p = strstr(p, name)) && !(p > l && strchr(":, ", p[-1]) && p[n] == '=')) p++;
    out[0] = 0;
    if (!p) return 0;
    p += n + 1; quoted = *p == '"'; p += quoted;
    for (; *p && *p != '"' && (quoted || *p != ',') && k < osz - 1; p++) out[k++] = *p;
    out[k] = 0;
    return 1;
}

#define ADDR URL_SIZE                     /* room for an address */
/* a playlist with one picture and its sound: address of the sound, data rate, address of the picture */
#define TWO_STREAMS "#EXTM3U\n#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"a\",NAME=\"a\",DEFAULT=YES,URI=\"%s\"\n#EXT-X-STREAM-INF:BANDWIDTH=%ld,AUDIO=\"a\"\n%s\n"

/* Which of the n versions of the sound to play: the one that was chosen, otherwise one in the preferred language, and a
 * commentary only if there is nothing else. */
static int pick_sound(int n, int standard)
{
    int i, best = -1;
    if (P.snd_pick >= 0 && P.snd_pick < n && !strcmp(P.snd[P.snd_pick].lang, P.pick_lang)) return P.snd_pick;
    for (i = 0; i < n && P.snd_lang[0]; i++) if (subs_same_language(P.snd_lang, P.snd[i].lang) && (best < 0 || (P.snd[best].other && !P.snd[i].other))) best = i;
    return best >= 0 ? best : standard;
}
static void sound_form(char *o, size_t n, const AVCodecParameters *c)
{
    const char *name = c->codec_id == AV_CODEC_ID_AC3 ? "Dolby Digital" : c->codec_id == AV_CODEC_ID_EAC3 ? "Dolby Digital Plus" : c->codec_id == AV_CODEC_ID_AAC || c->codec_id == AV_CODEC_ID_AAC_LATM ? "AAC" :
                       c->codec_id == AV_CODEC_ID_MP3 ? "MP3" : c->codec_id == AV_CODEC_ID_MP2 ? "MP2" : avcodec_get_name(c->codec_id);
    snprintf(o, n, "%s%s", name, c->channels == 1 ? ", mono" : c->channels == 2 ? ", stereo" : c->channels == 6 ? ", 5.1" : c->channels == 8 ? ", 7.1" : "");
}

/* A playlist (t, which is changed) often offers several versions of a channel, some with the sound as a stream
 * of its own. FFmpeg would open them all, which is slow and can exceed the account's connection limit. Puts the
 * address of the best one that the PS3 can play into url. If its sound is separate, returns a small playlist
 * with just these two instead. Without versions, url stays as it is. */
static char *best_version(char *t, const char *base, char *url)
{
    char *l, *save, *copy = strdup(t), *out = NULL, best[ADDR] = "", v[ADDR], g[128] = "", group[128] = "", what[64] = "", size[64] = ""; long bw = -1, most = -1; long long rank = -1; int pic = 0, n = 0;
    for (l = strtok_r(t, "\r\n", &save); l; l = strtok_r(NULL, "\r\n", &save)) {
        if (!strncmp(l, "#EXT-X-STREAM-INF", 17)) {
            char *x; int named; n++;
            bw = attr(l, "BANDWIDTH", v, sizeof v) ? atol(v) : 1;
            /* a picture goes before a higher rate: some lists also have a version with only the sound */
            pic = bw > 400000 ? 1 : 2;
            if ((named = attr(l, "CODECS", v, sizeof v))) pic = strstr(v, "avc") || strstr(v, "mp4v");
            if (named && (strstr(v, "hvc1") || strstr(v, "hev1") || strstr(v, "dvh") || strstr(v, "av01") || strstr(v, "vp09"))) bw = 0;
            if (attr(l, "RESOLUTION", what, sizeof what)) { pic = 1; if ((x = strchr(what, 'x')) && atoi(x + 1) > 1088) bw = 0; }
            attr(l, "AUDIO", g, sizeof g);
        } else if (*l != '#' && bw >= 0) {
            long long r = bw + (bw > 0 && pic == 1 ? 1LL << 40 : 0);
            if (r > rank) { rank = r; most = bw; P.pictured = pic; snprintf(size, sizeof size, "%s", what); url_resolve(best, sizeof best, base, l); snprintf(group, sizeof group, "%s", g); }
            bw = -1;
        }
    }
    if (best[0]) {
        char *sound[SOUNDS_MAX]; int standard = 0, ns = 0, apart = 0;
        if (copy && group[0]) for (l = strtok_r(copy, "\r\n", &save); l; l = strtok_r(NULL, "\r\n", &save)) {
            SoundTrack *k = &P.snd[ns];
            if (ns == SOUNDS_MAX || strncmp(l, "#EXT-X-MEDIA:", 13) || !attr(l, "TYPE", v, sizeof v) || strcmp(v, "AUDIO") || !attr(l, "GROUP-ID", v, sizeof v) || strcmp(v, group)) continue;
            if (attr(l, "DEFAULT", v, sizeof v) && !strcmp(v, "YES")) standard = ns;
            mutex_lock(P.m);
            memset(k, 0, sizeof *k); attr(l, "LANGUAGE", k->lang, sizeof k->lang); attr(l, "NAME", k->title, sizeof k->title);
            k->other = attr(l, "CHARACTERISTICS", v, sizeof v) && strstr(v, "describes-video");
            mutex_unlock(P.m);
            apart |= attr(l, "URI", v, sizeof v); sound[ns++] = l;
        }
        mutex_lock(P.m); P.nsnd = ns; P.snd_on = standard = pick_sound(ns, standard); P.snd_apart = apart; mutex_unlock(P.m);
        /* without an address of its own, the sound is in the same stream as the picture */
        if (ns && attr(sound[standard], "URI", v, sizeof v) && (out = malloc(2 * ADDR + 256))) {
            char a[ADDR];
            url_resolve(a, sizeof a, base, v); P.pictured = 1;
            snprintf(out, 2 * ADDR + 256, TWO_STREAMS, a, most + 1, best);
        } else snprintf(url, ADDR, "%s", best);
    }
    if (best[0]) LOG("%d versions, taking %ld kbit/s %s%s%s", n, most / 1000, size, P.pictured == 1 ? "" : P.pictured ? ", picture unknown" : ", no picture", out ? ", sound apart" : "");
    free(copy);
    return out;
}

/* If a playlist comes from h, reads it, closes h, and sets url and *text as look_ahead does. */
static int take_playlist(Http *h, char *url, char **text)
{
    enum { MOST = 512 * 1024 }; char first[8], *t; int n = 0, r;
    if (http_peek(h, first, 7) < 7 || memcmp(first, "#EXTM3U", 7) || !(t = malloc(MOST))) return 0;
    while (n < MOST - 1 && (r = http_read(h, t + n, MOST - 1 - n)) > 0) n += r;
    t[n] = 0;
    P.pieces = 1;                                  /* its server will be asked again every few seconds */
    snprintf(url, ADDR, "%s", http_url(h));
    if (strstr(t, "#EXT-X-STREAM-INF")) { char *base = strdup(url); if (base) *text = best_version(t, base, url); free(base); free(t); }
    else if (n < MOST - 1 && strstr(t, "#EXTINF")) *text = realloc(t, n + 1);
    else free(t);                                  /* FFmpeg reads it again, whole */
    http_close(h);
    return 1;
}

/* For FFmpeg: the list of the channel has died. Its own address may lead to a new one. */
static const char *g_channel;
int celltv_net_live(void) { return P.live; }
int celltv_net_again(int two, char **picture, char **sound)
{
    char err[ERR_SIZE], *url, *text = NULL, *l, *save; Http *h;
    if (!g_channel || P.dash || !(url = malloc(ADDR))) return -1;
    snprintf(url, ADDR, "%s", g_channel);
    if ((h = http_open(url, P.headers, 0, 0, HTTP_KEEP, &P.abort, NULL, err, sizeof err))) {
        if (!take_playlist(h, url, &text)) http_close(h);
        else if (!text || !strstr(text, "#EXT-X-STREAM-INF")) { if (!two) *picture = av_strdup(url); }
        else if (two) for (l = strtok_r(text, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {       /* see TWO_STREAMS */
            if (*l != '#') *picture = av_strdup(l);
            else if (attr(l, "URI", url, ADDR)) *sound = av_strdup(url);
        }
    } else if (!P.abort) LOG("no new list: %s", err);
    free(text); free(url);
    return *picture && (!two || *sound) ? 0 : -1;
}

static const char *host_name(const char *url, char *o, size_t n)
{
    const char *a = strstr(url, "://"), *at; size_t k;
    a = a ? a + 3 : url; k = strcspn(a, "/?#");
    if ((at = memchr(a, '@', k))) { k -= at + 1 - a; a = at + 1; }      /* never a login */
    snprintf(o, n, "%.*s", (int)k, a);
    return o;
}

/* Free channels often come with a pass in their address (a JWT) that is only good for a day or so. If the server says
 * no, a look inside tells whether that is why. */
static long long pass_ends(const char *url)
{
    const char *p = strstr(url, "eyJ"), *x; char t[ADDR]; int n = 0, bits = 0; unsigned v = 0;
    if (!p || !(p = strchr(p, '.'))) return 0;
    for (p++; n < ADDR - 1; p++) {
        int c = *p, d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '-' || c == '+' ? 62 : c == '_' || c == '/' ? 63 : -1;
        if (d < 0) break;
        v = v << 6 | d; bits += 6;
        if (bits >= 8) { bits -= 8; t[n++] = v >> bits & 255; }
    }
    t[n] = 0; x = strstr(t, "\"exp\":");
    return x ? atoll(x + 6) : 0;
}

/* Finds out what an address leads to: many forward to another server, and what comes back can be the stream
 * itself or a playlist. Afterwards url is what FFmpeg should open; if *text is set, that is the playlist to
 * begin with. Returns -1 if there is nothing to play. */
static int look_ahead(char *url, char **text, char *err, size_t esz)
{
    char first[512], h1[100], h2[100]; Http *h; int n, dash, status; size_t pl = strcspn(url, "?#");
    *text = NULL;
    if (strncasecmp(url, "http://", 7) && strncasecmp(url, "https://", 8)) return 0;
    if (pl > 5 && !strncasecmp(url + pl - 5, ".m3u8", 5)) P.pieces = 1;
    host_name(url, h1, sizeof h1);
    h = http_open(url, P.headers, 0, 0, P.pieces ? HTTP_KEEP : 0, &P.abort, &status, err, esz);
    if (!h) {
        P.passing = status <= 0 || status == 408 || status == 429 || (status >= 500 && status < 600);
        if (status == 401 || status == 403) {
            long long left = pass_ends(url), m; P.refused = 1;
            if (left > 0) {
                const char *more = strchr(err, '\n'); char kept[200];
                left -= time(NULL); m = llabs(left) / 60; snprintf(kept, sizeof kept, "%s", more ? more + 1 : "");
                if (left < 0) { P.refused = 2; snprintf(err, esz, "This playlist has expired. Its channels only work for a limited time, often one day."); err_more(err, esz, "%s", kept); }
                if (m >= 2880) err_more(err, esz, left < 0 ? "The pass in the address (JWT) ran out %lld days ago." : "The pass in the address (JWT) is good for another %lld days.", m / 1440);
                else err_more(err, esz, left < 0 ? "The pass in the address (JWT) ran out %lld h %lld min ago." : "The pass in the address (JWT) is good for another %lld h %lld min.", m / 60, m % 60);
            }
        }
        if (!P.abort) LOG("%s: %s", h1, err);
        return -1;
    }
    host_name(http_url(h), h2, sizeof h2);
    if (strcmp(h1, h2)) LOG("%s forwards to %s", h1, h2);
    if (strcasestr(http_url(h), "video_no_available")) {
        http_close(h); snprintf(err, esz, "The broadcaster does not offer this channel in your country."); err_more(err, esz, "%.80s sent the clip \"video_no_available\" instead of the channel.", h2); LOG("%s: not in this country", h1);
        return -1;
    }
    if (take_playlist(h, url, text)) { LOG("%s: a playlist", h2); return 0; }
    n = http_peek(h, first, sizeof first - 1); first[n > 0 ? n : 0] = 0;
    dash = strstr(first, "<MPD") || (strstr(first, "<?xml") && pl > 4 && !strncasecmp(url + pl - 4, ".mpd", 4));
    if (dash) {
        char try[ADDR], e[ERR_SIZE]; const char *isml = strstr(url, ".isml/"), *dir = strstr(url, "/DASH/"); int i, base = (int)pl - 4;
        P.dash = dash_open(url, P.headers, h, &P.abort, err, esz);
        if (P.dash) {
            int v = dash_has(P.dash, 0), a = dash_has(P.dash, 1);
            P.pieces = 1;
            snprintf(url, ADDR, "%s", dash_url[!v]);
            if (v && a && (*text = malloc(512))) snprintf(*text, 512, TWO_STREAMS, dash_url[1], 1L, dash_url[0]);
            return 0;
        }
        /* some servers offer the same channel as HLS under a similar name */
        for (i = 0; i < 4 && !P.abort; i++) {
            if (i < 2 && (pl < 5 || strncasecmp(url + base, ".mpd", 4))) continue;
            if (i == 0) snprintf(try, sizeof try, "%.*s.m3u8%s", base, url, url + pl);
            else if (i == 1 && dir && dir < url + base) snprintf(try, sizeof try, "%.*s/HLS/%.*s.m3u8%s", (int)(dir - url), url, (int)(url + base - dir - 6), dir + 6, url + pl);
            else if (i > 1 && isml) snprintf(try, sizeof try, "%.*s/%s.m3u8%s", (int)(isml + 5 - url), url, i == 2 ? "index" : "", url + pl);
            else continue;
            h = http_open(try, P.headers, 0, 0, HTTP_KEEP, &P.abort, NULL, e, sizeof e);
            if (!h) continue;
            if (take_playlist(h, url, text)) { LOG("%s: DASH, but also HLS", h2); return 0; }
            http_close(h);
        }
    } else if (strcasestr(first, "<html") || strcasestr(first, "<!doctype")) {
        http_close(h); snprintf(err, esz, "This address leads to a web page, not to a channel."); err_more(err, esz, "%.80s sent HTML instead of video. Often a login page, a block or a notice.", h2);
    } else {
        /* the stream itself: FFmpeg goes on with this connection, as many accounts allow only one */
        P.ready = h; snprintf(P.ready_url, sizeof P.ready_url, "%s", url);
        return 0;
    }
    LOG("%s: %s", h2, err);
    return -1;
}

static int64_t open_until;                         /* a live channel has to show what it is by then */
static int interrupted(void *x) { return P.abort || (open_until && now_us() > open_until); }

/* A copy that may be freed on another thread. FFmpeg takes some packets from stores of buffers, and is built
 * without threads, so nothing protects those stores: such a buffer has to go back on the thread it came to. */
static AVPacket *own_copy(const AVPacket *p)
{
    AVPacket *o = av_packet_alloc();
    if (!o) return NULL;
    if (av_new_packet(o, p->size) < 0 || av_packet_copy_props(o, p) < 0) { av_packet_free(&o); return NULL; }
    memcpy(o->data, p->data, p->size);
    return o;
}

typedef struct { char *t; int n, at; } Text;
static int text_read(void *x, uint8_t *b, int n)
{
    Text *t = x;
    if (n > t->n - t->at) n = t->n - t->at;
    if (n <= 0) return AVERROR_EOF;
    memcpy(b, t->t + t->at, n); t->at += n;
    return n;
}

static AVFormatContext *open_input(const char *address, char *err, size_t esz)
{
    char *url = malloc(ADDR), *text = NULL; AVFormatContext *f = NULL; AVIOContext *pb = NULL; AVDictionary *o = NULL; Text t; int r;
    if (!url) { snprintf(err, esz, "Out of memory."); return NULL; }
    snprintf(url, ADDR, "%s", address); err[0] = 0;
    dash_close(P.dash); P.dash = NULL;                       /* of the connection before */
    P.passing = P.pictured = P.snd_apart = 0;
    if (look_ahead(url, &text, err, esz) || P.abort || !(f = avformat_alloc_context())) goto out;
    f->interrupt_callback.callback = interrupted;
    f->probesize = P.live ? 2000000 : 5000000;
    f->max_analyze_duration = P.live ? 2000000 : 5000000;
    av_dict_set(&o, "http_persistent", "0", 0);
    av_dict_set(&o, "http_multiple", "0", 0);
    if (text) {
        uint8_t *b = av_malloc(4096);
        t.t = text; t.n = strlen(text); t.at = 0;
        pb = b ? avio_alloc_context(b, 4096, 0, &t, text_read, NULL, NULL) : NULL;
        if (!pb) { av_free(b); avformat_free_context(f); f = NULL; goto out; }
        f->pb = pb;
    }
    g_neterr[0] = 0; open_until = P.live ? now_us() + 15000000 : 0;
    r = avformat_open_input(&f, url, text ? av_find_input_format("hls") : NULL, &o);
    if (r < 0) {
        char e[64]; P.passing = 1; av_strerror(r, e, sizeof e);
        if (!P.abort) LOG("open_input: %s", e);
        snprintf(err, esz, "%s", g_neterr[0] ? g_neterr : "This stream has a format that CellTV cannot read.");
        if (!g_neterr[0]) err_more(err, esz, "FFmpeg: %s (%d)", e, r);
        f = NULL;
    } else if (avformat_find_stream_info(f, NULL) < 0) LOG("find_stream_info failed");
    open_until = 0;
    /* the text was only needed to get started */
    if (f && text) f->pb = NULL;
out:
    if (pb) { av_freep(&pb->buffer); avio_context_free(&pb); }
    if (P.ready) { http_close(P.ready); P.ready = NULL; }
    if (!f && !err[0]) { snprintf(err, esz, "This channel could not be opened."); err_more(err, esz, "FFmpeg gave no reason."); }
    av_dict_free(&o); free(text); free(url);
    return f;
}

static int sub_kind(int codec)
{
    switch (codec) {
    case AV_CODEC_ID_SUBRIP: case AV_CODEC_ID_SRT: case AV_CODEC_ID_TEXT: case AV_CODEC_ID_WEBVTT: return SUB_TEXT;
    case AV_CODEC_ID_ASS: case AV_CODEC_ID_SSA: return SUB_ASS;
    case AV_CODEC_ID_MOV_TEXT: return SUB_MOV;
    }
    return -1;
}

static int choose(AVFormatContext *f, int *vi, int *ai, char *verr, size_t vsz)
{
    int i, n = 0; long best = -1;
    *vi = *ai = -1; verr[0] = 0;
    for (i = 0; i < (int)f->nb_streams; i++) {
        AVCodecParameters *c = f->streams[i]->codecpar;
        if (c->codec_type == AVMEDIA_TYPE_VIDEO && !(f->streams[i]->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
            if (c->codec_id != AV_CODEC_ID_H264 && c->codec_id != AV_CODEC_ID_MPEG2VIDEO)
                snprintf(verr, vsz, "This video is in %s format, which the PS3 cannot decode. Try another version of the channel.",
                         c->codec_id == AV_CODEC_ID_HEVC ? "HEVC (H.265)" : avcodec_get_name(c->codec_id));
            else if (c->width > 1920 || c->height > 1088) snprintf(verr, vsz, "This video is larger than 1080p, which the PS3 cannot decode.");
            else if (c->codec_id == AV_CODEC_ID_H264 && c->profile > 0 && (c->profile & 0xff) >= FF_PROFILE_H264_HIGH_10)
                snprintf(verr, vsz, "This video uses 10-bit colour, which the PS3 cannot decode.");
            else if ((long)c->width * c->height > best) { best = (long)c->width * c->height; *vi = i; }
        } else if (c->codec_type == AVMEDIA_TYPE_AUDIO && avcodec_find_decoder(c->codec_id)) {
            const AVDictionaryEntry *l = av_dict_get(f->streams[i]->metadata, "language", NULL, 0), *t = av_dict_get(f->streams[i]->metadata, "title", NULL, 0); SoundTrack k;
            if (*ai < 0) *ai = i;
            else if (!c->sample_rate) continue;    /* announced, but nothing comes */
            if (P.snd_apart || n == SOUNDS_MAX) continue;
            snprintf(k.lang, sizeof k.lang, "%.*s", l ? (int)strcspn(l->value, ",") : 0, l ? l->value : ""); snprintf(k.title, sizeof k.title, "%s", t ? t->value : "");
            sound_form(k.form, sizeof k.form, c);
            k.other = (f->streams[i]->disposition & (AV_DISPOSITION_COMMENT | AV_DISPOSITION_VISUAL_IMPAIRED | AV_DISPOSITION_DESCRIPTIONS)) != 0;
            mutex_lock(P.m); P.snd[n] = k; P.snd_stream[n++] = i; mutex_unlock(P.m);
        }
    }
    if (!P.snd_apart) { mutex_lock(P.m); P.nsnd = n; P.snd_on = pick_sound(n, 0); if (n) *ai = P.snd_stream[P.snd_on]; mutex_unlock(P.m); }
    for (i = 0; i < (int)f->nb_streams; i++) if (i != *vi && i != *ai) f->streams[i]->discard = AVDISCARD_ALL;
    /* The other versions of a channel's sound are loaded too, so that a change needs no waiting. A file can go back for them. */
    if (P.live && !P.snd_apart) for (i = 0; i < n; i++) f->streams[P.snd_stream[i]]->discard = AVDISCARD_DEFAULT;
    if (*vi < 0 && verr[0]) {
        for (i = 0; i < (int)f->nb_streams; i++) { AVCodecParameters *c = f->streams[i]->codecpar; if (c->codec_type == AVMEDIA_TYPE_VIDEO) { char size[24] = ""; if (c->width > 0) snprintf(size, sizeof size, " %dx%d", c->width, c->height); err_more(verr, vsz, "%s%s, profile %d, in %.40s", avcodec_get_name(c->codec_id), size, c->profile, f->iformat ? f->iformat->name : "?"); break; } }
        for (i = 0; i < (int)f->nb_streams; i++) if (f->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) snprintf(P.vinfo, sizeof P.vinfo, "%s", avcodec_get_name(f->streams[i]->codecpar->codec_id));
        return -1;
    }
    if (*vi < 0 && *ai < 0) { snprintf(verr, vsz, "No picture or sound found in this stream."); err_more(verr, vsz, "%.40s, %u streams, none of them of use", f->iformat ? f->iformat->name : "?", f->nb_streams); return -2; }
    return 0;
}

/* Which subtitles there are, and the ones to begin with. */
static void find_subs(AVFormatContext *f)
{
    int i, best = -1;
    mutex_lock(P.m);
    P.nsub = P.sub_pics = P.sub_req = 0;
    for (i = 0; !P.live && i < (int)f->nb_streams; i++) {
        AVStream *s = f->streams[i]; const AVDictionaryEntry *l, *t; SubTrack *k = &P.sub[P.nsub];
        if (s->codecpar->codec_type != AVMEDIA_TYPE_SUBTITLE) continue;
        if (sub_kind(s->codecpar->codec_id) < 0) { P.sub_pics++; continue; }
        if (P.nsub == SUBS_MAX) break;
        l = av_dict_get(s->metadata, "language", NULL, 0); t = av_dict_get(s->metadata, "title", NULL, 0);
        snprintf(k->lang, sizeof k->lang, "%s", l && l->value[0] ? l->value : "und"); snprintf(k->title, sizeof k->title, "%s", t ? t->value : "");
        k->forced = (s->disposition & AV_DISPOSITION_FORCED) != 0;
        if (P.sub_lang[0] && (best < 0 || (P.sub[best].forced && !k->forced)) && (!strcmp(P.sub_lang, "und") || subs_same_language(P.sub_lang, k->lang))) best = P.nsub;
        P.sub_stream[P.nsub++] = i;
    }
    P.sub_on = best; P.sub_all = !strncmp(f->iformat->name, "matroska", 8);
    mutex_unlock(P.m);
    for (i = 0; i < P.nsub; i++) f->streams[P.sub_stream[i]]->discard = P.sub_all || i == best ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
    if (P.nsub || P.sub_pics) LOG("subtitles: %d as text, %d as pictures", P.nsub, P.sub_pics);
}

static AVCodecContext *sound_decoder(const AVCodecParameters *c)
{
    const AVCodec *d = avcodec_find_decoder(c->codec_id);
    AVCodecContext *x = d ? avcodec_alloc_context3(d) : NULL;
    if (!x) return NULL;
    avcodec_parameters_to_context(x, c); x->pkt_timebase = AV_TIME_BASE_Q;
    if (avcodec_open2(x, d, NULL) < 0) avcodec_free_context(&x);
    return x;
}

/* H.264 out of MP4 has to be put into another form for the decoder. Returns -1 if that is not possible. */
static int picture_filter(const AVStream *s, AVBSFContext **o)
{
    const AVCodecParameters *c = s->codecpar; const AVBitStreamFilter *b;
    *o = NULL;
    if (c->codec_id != AV_CODEC_ID_H264 || c->extradata_size <= 4 || c->extradata[0] != 1) return 0;
    if (!(b = av_bsf_get_by_name("h264_mp4toannexb")) || av_bsf_alloc(b, o) < 0) return -1;
    avcodec_parameters_copy((*o)->par_in, c);
    (*o)->time_base_in = s->time_base;
    if (av_bsf_init(*o) < 0) { av_bsf_free(o); return -1; }
    return 0;
}

/* What the decoders in use were made for. A channel can change that at any time, for instance in advertisements. */
typedef struct { int codec, n; uint8_t *extra; } Made;
static void made_for(Made *m, const AVCodecParameters *c)
{
    av_freep(&m->extra); m->codec = c->codec_id; m->n = c->extradata_size;
    if (m->n > 0 && !(m->extra = av_memdup(c->extradata, m->n))) m->n = 0;
}
static int made_differs(const Made *m, const AVCodecParameters *c)
{
    /* a transport stream carries the details along with the data, and here they come and go */
    int mp4 = c->extradata_size > 0 && (c->codec_type == AVMEDIA_TYPE_AUDIO || c->extradata[0] == 1), was = m->n > 0 && (c->codec_type == AVMEDIA_TYPE_AUDIO || m->extra[0] == 1);
    return m->codec != c->codec_id || mp4 != was || (mp4 && (m->n != c->extradata_size || memcmp(m->extra, c->extradata, m->n)));
}

static void sound_info(const AVCodecParameters *c)
{
    if (!c->sample_rate) snprintf(P.ainfo, sizeof P.ainfo, "%s", avcodec_get_name(c->codec_id));
    else snprintf(P.ainfo, sizeof P.ainfo, "%s %d Hz, %d ch", avcodec_get_name(c->codec_id), c->sample_rate, c->channels);
}
static int setup(AVFormatContext *f, int vi, int ai, char *err, size_t esz)
{
    P.vinfo[0] = P.ainfo[0] = 0;
    if (ai >= 0) {
        AVCodecParameters *c = f->streams[ai]->codecpar;
        if (!(P.actx = sound_decoder(c))) ai = -1;
        else sound_info(c);
    }
    if (vi >= 0) {
        AVCodecParameters *c = f->streams[vi]->codecpar;
        VDecOut o = { frame_get, frame_put, NULL };
        P.mpeg2 = c->codec_id == AV_CODEC_ID_MPEG2VIDEO;
        if (picture_filter(f->streams[vi], &P.bsf)) { snprintf(err, esz, "This video's header is damaged."); err_more(err, esz, "FFmpeg: the SPS and PPS of the H.264 video cannot be read."); return -1; }
        P.vd = vdec_open(P.mpeg2, &o, err, esz);
        if (!P.vd) return -1;
        snprintf(P.vinfo, sizeof P.vinfo, "%s", avcodec_get_name(c->codec_id));
    }
    LOG("video: %s, audio: %s", P.vinfo, P.ainfo);
    mutex_lock(P.m);
    P.has_a = ai >= 0; P.has_v = vi >= 0;
    mutex_unlock(P.m);
    return 0;
}

/* Returns 1 if the channel has to be opened again from the beginning, as it has become something else. */
static int run_session(char *url)
{
    AVFormatContext *f;
    Thread *ta = NULL, *tv = NULL;
    AVPacket *p = av_packet_alloc();
    char err[ERR_SIZE] = "";
    int found, vi, ai, tries = 0, vi2, ai2, used, heap, again = 0, known = 0, astale = 0, vstale = 0;
    int64_t good = now_us(), begun = good, other = 0, came = 0;
    Made am = {0}, vm = {0};

    g_channel = P.live ? url : NULL;
    plat_memory(&used, &heap);
    LOG("memory: %d kB used of %d kB", used, heap);
    /* The first piece of a free channel can be without picture or sound, right between two of its parts. A moment later
     * it is there, so this is no reason to give up. */
    for (used = 0; !P.abort; used++) {
        int w, r;
        f = open_input(url, err, sizeof err);
        if (!P.live || used >= 5 || now_us() - begun > 6000000 || (!f && !(P.passing && P.pieces && used < 2))) break;
        r = f ? choose(f, &vi, &ai, err, sizeof err) : -2;
        if (r != -2 && (r || vi >= 0 || !P.pictured || (P.pictured == 2 && used > 1))) break;
        LOG("%s, asking again", !f ? "could not be opened" : r ? "nothing in it yet" : "no picture yet");
        avformat_close_input(&f);
        for (w = 0; w <= used * 2 && !P.abort; w++) sleep_us(150000);
    }
    if (!f || !p) { if (!P.abort) set_state(PL_ERROR, "%s", f ? "Out of memory." : err); goto out; }
    found = choose(f, &vi, &ai, err, sizeof err); P.passing = found == -2;
    if (found || setup(f, vi, ai, err, sizeof err)) { if (!P.abort) { LOG("cannot play: %s", err); set_state(PL_ERROR, "%s", err); } goto out; }
    find_subs(f);
    if (P.has_a) made_for(&am, f->streams[ai]->codecpar);
    if (P.has_v) made_for(&vm, f->streams[vi]->codecpar);
    known = f->nb_streams;
    mutex_lock(P.m);
    P.t0 = f->start_time == NOPTS ? 0 : f->start_time;
    P.dur = f->duration == NOPTS || P.live ? 0 : f->duration;
    P.seekable = P.dur > 0 && (!f->pb || (f->pb->seekable & AVIO_SEEKABLE_NORMAL) || !strcmp(f->iformat->name, "hls"));
    if (P.start > 0 && P.seekable) { P.seek = P.start; P.seek_req = 1; }
    if (!P.abort) P.state = PL_BUFFERING;
    mutex_unlock(P.m);
    P.threads_stop = 0;
    if (P.has_a) ta = thread_start(audio_thread, NULL, 1, "audio");
    if (P.has_v) tv = thread_start(video_thread, NULL, 1, "video");

    while (!P.abort) {
        int r, total, stuck;
        /* whatever the reason: the channel has a picture, so do not leave it at the sound */
        if (P.live && !P.has_v && P.pictured == 1 && P.nopic < 3 && now_us() - begun > 8000000) { P.nopic++; LOG("still no picture, opening the channel again"); again = 1; break; }
        if (P.sub_req) {                           /* other subtitles, which the file has only been passing by so far */
            int i;
            P.sub_req = 0;
            for (i = 0; i < P.nsub; i++) f->streams[P.sub_stream[i]]->discard = i == P.sub_on ? AVDISCARD_DEFAULT : AVDISCARD_ALL;
        }
        if (P.snd_req) {                           /* another version of the sound */
            P.snd_req = 0;
            if (P.snd_apart) { LOG("sound %d of %d, opening again", P.snd_on + 1, P.nsnd); again = 1; break; }
            if (P.has_a && P.snd_on < P.nsnd && P.snd_stream[P.snd_on] != ai) {
                int i, was = -1, now = P.snd_on; AVCodecContext *d = NULL; Queue q;
                for (i = 0; i < P.nsnd; i++) if (P.snd_stream[i] == ai) was = i;
                if (!P.live) f->streams[ai]->discard = AVDISCARD_ALL;
                ai = P.snd_stream[now]; f->streams[ai]->discard = AVDISCARD_DEFAULT; sound_info(f->streams[ai]->codecpar);
                astale = 1;                        /* it needs a decoder of its own */
                if (was >= 0 && P.spare[now].count) d = sound_decoder(f->streams[ai]->codecpar);
                if (d) {
                    mutex_lock(P.m);
                    q_drop(&P.spare[now], P.endpts);       /* what comes before is on its way to the loudspeakers already */
                    if (!P.spare[now].count || P.spare[now].head->pts > P.endpts + 1000000) q_clear(&P.spare[now]);      /* not all of it is there: it begins after what is loaded */
                    else {
                        q = P.a; P.a = P.spare[now]; P.spare[was] = q; memset(&P.spare[now], 0, sizeof q);
                        avcodec_free_context(&P.a.head->actx); P.a.head->actx = d; P.a.head->change = 1; d = NULL;
                        astale = 0; made_for(&am, f->streams[ai]->codecpar);
                    }
                    mutex_unlock(P.m); avcodec_free_context(&d);
                }
                LOG("sound %d of %d: %s", P.snd_on + 1, P.nsnd, P.ainfo);
            }
        }
        if (P.seek_req) {
            int64_t to;
            mutex_lock(P.m); to = P.seek + P.t0; P.seek_req = 0; mutex_unlock(P.m);
            if (av_seek_frame(f, -1, to, AVSEEK_FLAG_BACKWARD) >= 0) {
                subs_clear();
                mutex_lock(P.m);
                astale |= q_clear(&P.a); vstale |= q_clear(&P.v);
                P.serial++; P.eof = P.adone = P.vdone = 0; P.playing = 0; P.wpts = to;
                if (!P.abort) P.state = PL_BUFFERING;
                mutex_unlock(P.m);
            }
        }
        total = P.a.bytes + P.v.bytes;
        /* full, but with one of the two missing: they arrive too far apart */
        stuck = P.live && total > QHARD && ((P.has_a && !P.a.count) || (P.has_v && !P.v.count)) && now_us() - good > 3000000;
        if (P.eof || (total > QHARD && !stuck) || (total > QMAX && (!P.has_a || P.a.count) && (!P.has_v || P.v.count))) { sleep_us(10000); continue; }
        if (stuck) { LOG("sound and picture are too far apart"); mutex_lock(P.m); astale |= q_clear(&P.a); vstale |= q_clear(&P.v); mutex_unlock(P.m); r = AVERROR_INVALIDDATA; }
        else r = av_read_frame(f, p);
        if (r >= 0) {
            AVStream *s = f->streams[p->stream_index]; int v = p->stream_index == vi && P.has_v, a = p->stream_index == ai && P.has_a;
            int other_sound = -1; AVPacket *o;
            int64_t pts = p->pts == NOPTS ? NOPTS : av_rescale_q(p->pts, s->time_base, AV_TIME_BASE_Q);
            int64_t dts = p->dts == NOPTS ? NOPTS : av_rescale_q(p->dts, s->time_base, AV_TIME_BASE_Q);
            AVCodecContext *actx = NULL; AVBSFContext *bsf = NULL; int change = 0;
            if (P.live && !v && !a && !P.snd_apart && P.nsnd > 1) for (other_sound = P.nsnd - 1; other_sound >= 0 && P.snd_stream[other_sound] != p->stream_index; ) other_sound--;
            o = v || a || other_sound >= 0 ? own_copy(p) : NULL;
            good = now_us();
            if (v || a) { tries = 0; if (v || !P.has_v) other = 0; }
            /* the channel went on with another track than the one that is played */
            else if (P.live && p->stream_index >= known && s->codecpar->codec_type == (P.has_v ? AVMEDIA_TYPE_VIDEO : AVMEDIA_TYPE_AUDIO)) {
                if (!other) other = good;
                if (good - other > 1500000 && !(P.has_v ? P.v.count : P.a.count)) { LOG("the channel changed its tracks"); av_packet_unref(p); other = 0; r = AVERROR_INVALIDDATA; goto reopen; }
            }
            /* it began with sound only, and now there is a picture too */
            if (P.live && !P.has_v && p->stream_index >= known && (s->codecpar->codec_id == AV_CODEC_ID_H264 || s->codecpar->codec_id == AV_CODEC_ID_MPEG2VIDEO)) {
                if (!came) came = good;
                if (good - came > 300000) { LOG("now there is a picture too"); again = 1; av_packet_free(&o); av_packet_unref(p); break; }
            }
            if (o && v && s->codecpar->codec_id != vm.codec) { LOG("the picture is now %s", avcodec_get_name(s->codecpar->codec_id)); again = 1; av_packet_free(&o); av_packet_unref(p); break; }
            if (o && v && (vstale || made_differs(&vm, s->codecpar)) && !picture_filter(s, &bsf)) { change = 1; vstale = 0; made_for(&vm, s->codecpar); }
            if (o && a && (astale || made_differs(&am, s->codecpar)) && (actx = sound_decoder(s->codecpar))) {
                change = 1; astale = 0; made_for(&am, s->codecpar);
                LOG("the sound is now %s", avcodec_get_name(s->codecpar->codec_id));
            }
            if (s->codecpar->codec_type == AVMEDIA_TYPE_SUBTITLE && pts != NOPTS) {
                int i;
                for (i = 0; i < P.nsub; i++) if (P.sub_stream[i] == p->stream_index)
                    subs_add(i, sub_kind(s->codecpar->codec_id), p->data, p->size, pts, av_rescale_q(p->duration, s->time_base, AV_TIME_BASE_Q));
            }
            if (o) {
                Pkt *k;
                mutex_lock(P.m);
                if (other_sound >= 0) { q_drop(&P.spare[other_sound], clock_now()); q_put(&P.spare[other_sound], o, pts, dts, P.serial); }
                else if ((k = q_put(v ? &P.v : &P.a, o, pts, dts, P.serial))) { k->change = change; k->actx = actx; k->bsf = bsf; actx = NULL; bsf = NULL; }
                mutex_unlock(P.m);
                avcodec_free_context(&actx); av_bsf_free(&bsf);
            }
            av_packet_unref(p);
            continue;
        }
        if (r == AVERROR(EAGAIN)) { sleep_us(5000); continue; }
        if (P.abort) break;
        if (!P.live) { P.eof = 1; continue; }
        /* live channels should never end: connect again, a few times */
reopen:
        LOG("live stream dropped (%d), reconnecting", r);
        mutex_lock(P.m); spare_clear(); mutex_unlock(P.m);
        avformat_close_input(&f);
        while (!P.abort && !f) {
            int w;
            if (++tries > 6 || now_us() - good > 60000000LL) {
                char m[ERR_SIZE]; int first = strcspn(err, "\n");
                snprintf(m, sizeof m, "The channel stopped sending. %.*s", first, err);
                if (err[first]) err_more(m, sizeof m, "%s", err + first + 1);
                err_more(m, sizeof m, "%d attempts to connect again in %d s.", tries - 1, (int)((now_us() - good) / 1000000));
                P.passing = 1; set_state(PL_ERROR, "%s", m); goto out;
            }
            for (w = 0; w < tries * 5 && !P.abort; w++) sleep_us(100000);
            if (!P.abort) f = open_input(url, err, sizeof err);
            /* between two parts of a channel there can be a moment without picture or sound: ask once more */
            if (f && (choose(f, &vi2, &ai2, err, sizeof err) || (vi2 < 0 && P.has_v) || (ai2 < 0 && P.has_a))) {
                LOG("incomplete: %s", err[0] ? err : vi2 < 0 ? "no picture" : "no sound");
                /* it really is something else now */
                if (tries >= 3 && (vi2 >= 0 || ai2 >= 0) && now_us() - begun > 10000000) { again = 1; break; }
                avformat_close_input(&f);
            }
        }
        if (!f || again) break;
        vi = vi2; ai = ai2; known = f->nb_streams;
        if (P.has_v && f->streams[vi]->codecpar->codec_id != vm.codec) { again = 1; break; }
        mutex_lock(P.m); P.serial++; P.playing = 0; mutex_unlock(P.m);
    }
out:
    P.threads_stop = 1;
    if (ta) thread_join(ta);
    if (tv) thread_join(tv);
    mutex_lock(P.m);
    P.has_a = P.has_v = P.playing = P.nsub = P.sub_pics = 0; P.sub_on = -1;
    q_clear(&P.a); q_clear(&P.v); spare_clear(); P.rd = P.fill = 0;
    { int i; for (i = 0; i < NFRAMES; i++) if (P.f[i].state != 3) P.f[i].state = 0; }
    mutex_unlock(P.m);
    subs_clear();
    if (P.vd) { vdec_close(P.vd); P.vd = NULL; }
    if (P.bsf) av_bsf_free(&P.bsf);
    if (P.actx) avcodec_free_context(&P.actx);
    if (f) avformat_close_input(&f);
    dash_close(P.dash); P.dash = NULL;
    av_packet_free(&p); av_freep(&am.extra); av_freep(&vm.extra);
    return again && !P.abort;
}

static void session_thread(void *arg)
{
    static char spec[URL_SIZE], url[URL_SIZE];
    int again = 0;
    while (!P.quit) {
        int go = 0;
        mutex_lock(P.m);
        if (P.pending || (again && !P.abort)) {
            if (P.pending) { snprintf(spec, sizeof spec, "%s", P.spec); P.nopic = 0; P.snd_pick = -1; P.nsnd = 0; }
            P.pending = 0; go = 1; P.abort = 0;
            P.eof = P.adone = P.vdone = P.snd_req = P.seek_req = P.seekable = P.playing = 0;
            P.vinfo[0] = P.ainfo[0] = 0; P.pieces = 0;
            P.serial++; P.shown = P.dropped = P.late = P.refused = P.fps_n = 0; P.fps = 0; P.fps_t = now_us();
            P.state = PL_OPENING; P.t0 = P.dur = 0; P.endpts = P.wpts = 0;
        }
        mutex_unlock(P.m);
        again = 0;
        if (go) { url_split_headers(spec, url, sizeof url, P.headers, sizeof P.headers); again = run_session(url); }
        else sleep_us(5000);
    }
    P.gone = 1;
}

/* A damaged channel causes hundreds of messages a second that nobody sees. Only our own additions to FFmpeg
 * may speak, and not without end. */
static void quiet(void *a, int level, const char *f, va_list v)
{
    static int64_t t; static int n; char s[200];
    if (strncmp(f, "CellTV: ", 8)) return;
    if (now_us() - t > 60000000) { t = now_us(); n = 0; }
    if (++n > 20) return;
    vsnprintf(s, sizeof s, f + 8, v); s[strcspn(s, "\n")] = 0;
    LOG("%s", s);
}

int player_init(void)
{
    P.m = mutex_new(); P.sub_on = P.snd_pick = -1; P.gain = 1; subs_init();
    if (frames_alloc(P.f, NFRAMES)) return -1;
    av_log_set_callback(quiet);
    /* damaged data can ask for absurd amounts; the heap never gives memory back to the system */
    av_max_alloc(16 << 20);
    P.session = thread_start(session_thread, NULL, 1, "session");
    return P.session ? 0 : -1;
}

void player_play(const char *spec, int live, int64_t start)
{
    mutex_lock(P.m);
    snprintf(P.spec, sizeof P.spec, "%s", spec);
    P.live = live; P.start = start; P.pending = 1; P.active = 1; P.paused = 0;
    P.state = PL_OPENING; P.msg[0] = 0; P.abort = 1;
    mutex_unlock(P.m);
}

void player_stop(void)
{
    mutex_lock(P.m);
    if (P.active && P.shown) LOG("%d pictures shown, %d skipped, %d late", P.shown, P.dropped, P.late);
    P.pending = 0; P.active = 0; P.state = PL_IDLE; P.abort = 1;
    mutex_unlock(P.m);
}

/* Decoder and connection should be closed before the program ends, if that does not take too long. */
void player_exit(void)
{
    int i;
    player_stop(); P.quit = 1;
    for (i = 0; i < 300 && !P.gone; i++) sleep_us(10000);
    if (P.gone) thread_join(P.session);
}

void player_pause(int on)
{
    mutex_lock(P.m);
    if (!P.has_a) { if (on && !P.paused) P.wpts = clock_now(); if (!on) P.wtime = now_us(); }
    P.paused = on;
    mutex_unlock(P.m);
}

void player_seek(int64_t to)
{
    mutex_lock(P.m);
    if (P.seekable) { if (to < 0) to = 0; if (P.dur && to > P.dur - 2000000) to = P.dur - 2000000; P.seek = to < 0 ? 0 : to; P.seek_req = 1; }
    mutex_unlock(P.m);
}

/* where the pictures are, on the clock of the stream; with the lock held */
static int64_t position(void) { return P.has_a && P.aserial != P.serial ? P.wpts : clock_now(); }

int player_subs(SubTrack *t, int *chosen, int *pictures)
{
    int n;
    mutex_lock(P.m);
    n = P.nsub; *chosen = P.sub_on; *pictures = P.sub_pics;
    if (t) memcpy(t, P.sub, n * sizeof *t);
    mutex_unlock(P.m);
    return n;
}
void player_subs_choose(int i)
{
    mutex_lock(P.m);
    if (i < P.nsub && i != P.sub_on) {
        P.sub_on = i;
        /* read again from here: what is loaded already came without them */
        if (!P.sub_all) { P.sub_req = 1; if (i >= 0 && P.seekable && !P.seek_req) { P.seek = position() - P.t0; if (P.seek < 0) P.seek = 0; P.seek_req = 1; } }
    }
    mutex_unlock(P.m);
}
int player_sounds(SoundTrack *t, int *chosen)
{
    int n;
    mutex_lock(P.m);
    n = P.active ? P.nsnd : 0; *chosen = P.snd_on;
    if (t) memcpy(t, P.snd, n * sizeof *t);
    mutex_unlock(P.m);
    return n;
}
void player_sounds_choose(int i)
{
    mutex_lock(P.m);
    if (i >= 0 && i < P.nsnd && i != P.snd_on) {
        int64_t at = position() - P.t0;
        P.snd_on = P.snd_pick = i; snprintf(P.pick_lang, sizeof P.pick_lang, "%s", P.snd[i].lang); P.snd_req = 1;
        /* a file goes on from here with it */
        if (at < 0) at = 0;
        if (!P.live && P.snd_apart) P.start = at;
        else if (P.seekable && !P.seek_req) { P.seek = at; P.seek_req = 1; }
    }
    mutex_unlock(P.m);
}
void player_sounds_language(const char *code) { mutex_lock(P.m); snprintf(P.snd_lang, sizeof P.snd_lang, "%s", code); mutex_unlock(P.m); }
void player_subs_language(const char *code) { mutex_lock(P.m); snprintf(P.sub_lang, sizeof P.sub_lang, "%s", code); mutex_unlock(P.m); }
int player_subs_text(const char **text)
{
    int on; int64_t t;
    mutex_lock(P.m);
    on = P.active ? P.sub_on : -1; t = on >= 0 ? position() : 0;
    mutex_unlock(P.m);
    return subs_at(on, t, text);
}

void player_info(PlayerInfo *i)
{
    memset(i, 0, sizeof *i);
    mutex_lock(P.m);
    i->state = P.state; i->refused = P.refused; i->passing = P.passing; memcpy(i->msg, P.msg, sizeof i->msg);
    i->dur = P.dur; i->paused = P.paused; i->seekable = P.seekable;
    i->pos = P.seek_req ? P.seek : P.state == PL_PLAYING || P.state == PL_BUFFERING ? position() - P.t0 : 0;
    if (P.state == PL_ENDED) i->pos = P.dur;
    if (i->pos < 0) i->pos = 0;
    if (P.cur && P.vinfo[0]) snprintf(i->video, sizeof i->video, "%.60s %dx%d%s", P.vinfo, P.cur->w, P.cur->h, P.cur->interlaced ? " interlaced" : "");
    else memcpy(i->video, P.vinfo, sizeof i->video);
    memcpy(i->audio, P.ainfo, sizeof i->audio);
    i->dropped = P.dropped; i->shown = P.shown; i->fps = P.fps;
    i->vq = P.v.bytes / 1024; i->aq = P.fill * 1000 / RATE;
    mutex_unlock(P.m);
}

void player_delay(int ms)
{
    mutex_lock(P.m);
    P.delay = ms * 1000LL;
    /* not enough loaded for this: wait a moment now, instead of showing every picture too late from now on */
    if (P.active && P.playing && P.has_a && P.has_v && !P.eof && P.delay > 0 && loaded() < P.delay + 200000) P.playing = 0;
    mutex_unlock(P.m);
}
