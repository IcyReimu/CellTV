/*
 * This file is part of CellTV, a PlayStation 3 IPTV player based on OpenTV
 * (https://github.com/opentvproject/opentv, Copyright (C) 2026 The OpenTV Contributors).
 * Licensed under the GNU General Public License v3.0 or later.
 */
/* PlayStation 3: start-up, screen, controller, sound output, keyboard and threads. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdarg.h>
#include <malloc.h>
#include <ppu-types.h>
#include <ppu-lv2.h>
#include <ppu-asm.h>
#include <sys/process.h>
#include <sys/thread.h>
#include <sys/mutex.h>
#include <sys/memory.h>
#include <sys/systime.h>
#include <sys/event_queue.h>
#include <sysmodule/sysmodule.h>
#include <lv2/system.h>
#include <sysutil/sysutil.h>
#include <sysutil/video.h>
#include <sysutil/osk.h>
#include <rsx/rsx.h>
#include <io/pad.h>
#include <audio/audio.h>
#include <net/net.h>
#include <net/netctl.h>
#include "celltv.h"

SYS_PROCESS_PARAM(1001, 0x100000);

const char *plat_data_dir = "/dev_hdd0/game/" APPID_STR "/USRDIR/";
const char *plat_usb_path(int i)
{
    static char p[32];
    if (i > 8) return NULL;
    if (i == 8) return "/dev_hdd0/tmp";                 /* also reachable by FTP */
    snprintf(p, sizeof p, "/dev_usb%03d", i);
    return p;
}

/* ---- log: USRDIR/log.txt, a new one each start ---- */
static FILE *g_log; static Mutex *g_loglock;
void plat_log(const char *f, ...)
{
    va_list a; static int lines; static char l[1024]; char *p;
    if (!g_log || lines > 3000) return;
    mutex_lock(g_loglock);
    fprintf(g_log, "%6lld ", (long long)(now_us() / 1000 % 10000000));
    va_start(a, f); vsnprintf(l, sizeof l, f, a); va_end(a);
    for (p = l; *p; p++) if (*p == '\n') *p = ' ';                /* one line each */
    fputs(l, g_log); fputc('\n', g_log); fflush(g_log); lines++;
    mutex_unlock(g_loglock);
}

int64_t plat_local_time(int *h12, int *mdy)
{
    volatile s32 zone = 0, summer = 0; s32 v; int64_t t = time(NULL);
    { lv2syscall2(144, (u64)(u32)(u64)&zone, (u64)(u32)(u64)&summer); if ((s32)p1) zone = summer = 0; }        /* in minutes */
    *h12 = !sysUtilGetSystemParamInt(SYSUTIL_SYSTEMPARAM_ID_TIME_FORMAT, &v) && v == 0;
    *mdy = !sysUtilGetSystemParamInt(SYSUTIL_SYSTEMPARAM_ID_DATE_FORMAT, &v) && v == 2;
    return t > 0 ? t + (zone + summer) * 60 : 0;
}
void plat_memory(int *used, int *heap) { struct mallinfo m = mallinfo(); *used = (int)((unsigned)m.uordblks >> 10); *heap = (int)((unsigned)m.arena >> 10); }

/* ---- threads ---- */
struct Mutex { sys_mutex_t m; };
struct Thread { sys_ppu_thread_t t; void (*fn)(void *); void *a; };
Mutex *mutex_new(void)
{
    Mutex *m = malloc(sizeof *m);
    sys_mutex_attr_t at;
    sysMutexAttrInitialize(at);
    if (!m || sysMutexCreate(&m->m, &at)) { free(m); return NULL; }
    return m;
}
void mutex_free(Mutex *m) { sysMutexDestroy(m->m); free(m); }
void mutex_lock(Mutex *m) { sysMutexLock(m->m, 0); }
void mutex_unlock(Mutex *m) { sysMutexUnlock(m->m); }
int netFreethreadContext(s64 thread, int self);       /* exists, but PSL1GHT's headers do not mention it */
static void tramp(void *a)
{
    Thread *t = a;
    t->fn(t->a);
    /* The network library keeps some of its 128 kB for each thread that used it, until told otherwise. */
    netFreethreadContext(0, 1);
    sysThreadExit(0);
}
Thread *thread_start(void (*fn)(void *), void *a, int prio, const char *name)
{
    static const int pr[3] = { 1500, 1002, 200 };       /* lower number = more urgent */
    Thread *t = malloc(sizeof *t);
    if (!t) return NULL;
    t->fn = fn; t->a = a;
    if (sysThreadCreate(&t->t, tramp, t, pr[prio], 512 * 1024, THREAD_JOINABLE, (char *)name)) { LOG("cannot start thread %s", name); free(t); return NULL; }
    return t;
}
void thread_join(Thread *t) { u64 r; if (!t) return; sysThreadJoin(t->t, &r); free(t); }
int64_t now_us(void)
{
    static u64 f;
    if (!f) f = sysGetTimebaseFrequency();
    { u64 t = __gettime(); return (int64_t)(t / f * 1000000 + t % f * 1000000 / f); }
}
void sleep_us(int u) { sysUsleep(u); }
int plat_random(unsigned char *b, size_t n)
{
    while (n) {
        /* volatile: the kernel writes here, which the compiler cannot see */
        volatile u8 t[16] __attribute__((aligned(16))); size_t k = n < 16 ? n : 16, i; int any = 0;
        for (i = 0; i < 16; i++) t[i] = 0;
        if (!sysGetRandomNumber((void *)&t[0], 16)) for (i = 0; i < 16; i++) any |= t[i];
        if (!any) {              /* second source, as used by Movian */
            { lv2syscall2(984, (u64)&t[0], 16); }
            for (i = 0; i < 16; i++) any |= t[i];
        }
        if (!any) return -1;
        for (i = 0; i < k; i++) b[i] = t[i];
        b += k; n -= k;
    }
    return 0;
}

/* ---- large memory blocks, in 1 MB pages ---- */
void *big_alloc(size_t n)
{
    volatile u32 at = 0; s32 r;
    n = (n + 0xFFFFF) & ~(size_t)0xFFFFF;
    { lv2syscall3(348, n, 0x400, (u64)&at); r = (s32)p1; }
    if (r) { LOG("no memory for %u bytes: 0x%x", (unsigned)n, (unsigned)r); return NULL; }
    return (void *)(u64)at;
}
void big_free(void *p) { if (p) { lv2syscall1(349, (u64)p); } }

/* ---- screen ---- */
#define CB_SIZE   0x100000
#define LABEL     255
#define BLACK_H   80            /* black lines kept below the first canvas */
static gcmContextData *ctx;
static u32 dw, dh, dpitch, doff[2], fb, first = 1, label = 1;
static float daspect = 16.f / 9;
static uint32_t *canvas[2]; static u32 canvas_off[2]; static int cv;

static void wait_label(void)
{
    rsxSetWriteBackendLabel(ctx, LABEL, label);
    rsxFlushBuffer(ctx);
    while (*(vu32 *)gcmGetLabelAddress(LABEL) != label) sysUsleep(30);
    label++;
}
static void wait_idle(void)
{
    rsxSetWriteBackendLabel(ctx, LABEL, label);
    rsxSetWaitLabel(ctx, LABEL, label);
    label++;
    wait_label();
}

static int screen_init(void)
{
    void *host = memalign(1024 * 1024, CB_SIZE * 2);
    videoState st; videoResolution r; videoConfiguration c;
    int i;
    if (!host || rsxInit(&ctx, CB_SIZE, CB_SIZE * 2, host)) return -1;
    if (videoGetState(0, 0, &st) || videoGetResolution(st.displayMode.resolution, &r)) return -1;
    memset(&c, 0, sizeof c);
    c.resolution = st.displayMode.resolution; c.format = VIDEO_BUFFER_FORMAT_XRGB; c.pitch = r.width * 4; c.aspect = st.displayMode.aspect;
    wait_idle();
    if (videoConfigure(0, &c, NULL, 0)) return -1;
    videoGetState(0, 0, &st);
    gcmSetFlipMode(GCM_FLIP_VSYNC);
    dw = r.width; dh = r.height; dpitch = dw * 4;
    daspect = st.displayMode.aspect == VIDEO_ASPECT_4_3 ? 4.f / 3 : 16.f / 9;
    for (i = 0; i < 2; i++) {
        void *b = rsxMemalign(64, dh * dpitch);
        if (!b) return -1;
        rsxAddressToOffset(b, &doff[i]);
        gcmSetDisplayBuffer(i, doff[i], dpitch, dw, dh);
    }
    LOG("screen %ux%u", (unsigned)dw, (unsigned)dh);
    canvas[0] = big_alloc(8 * 1024 * 1024);
    if (!canvas[0] || gcmMapMainMemory(canvas[0], 8 * 1024 * 1024, &canvas_off[0])) return -1;
    memset(canvas[0] + UI_W * UI_H, 0, UI_W * 4 * BLACK_H);
    canvas[1] = canvas[0] + 1024 * 1024; canvas_off[1] = canvas_off[0] + 4 * 1024 * 1024;
    return 0;
}

int frames_alloc(Frame *f, int n)
{
    size_t one = (FRAME_W * FRAME_H * 4 + 0xFFFF) & ~0xFFFF, all = (one * n + 0xFFFFF) & ~(size_t)0xFFFFF;
    u32 off; int i;
    u8 *m = big_alloc(all);
    if (!m) return -1;
    if (gcmMapMainMemory(m, all, &off)) { LOG("cannot map picture memory"); return -1; }
    for (i = 0; i < n; i++) { f[i].pix = (uint32_t *)(m + one * i); f[i].gpu = off + one * i; }
    return 0;
}

/* Scales a rectangle with the RSX. from: where it is, GCM_TRANSFER_MAIN_TO_LOCAL or GCM_TRANSFER_LOCAL_TO_LOCAL */
static void copy(u32 from, u32 off, u32 pitch, int sx, int sy, int sw, int sh, u32 to, u32 tpitch, int dx, int dy, int w, int h)
{
    gcmTransferScale s; gcmTransferSurface d;
    if (w < 2 || h < 2 || sw < 2 || sh < 2) return;
    memset(&s, 0, sizeof s); memset(&d, 0, sizeof d);
    s.conversion = GCM_TRANSFER_CONVERSION_TRUNCATE;
    s.format = GCM_TRANSFER_SCALE_FORMAT_X8R8G8B8;
    s.operation = GCM_TRANSFER_OPERATION_SRCCOPY;
    s.origin = GCM_TRANSFER_ORIGIN_CORNER;
    s.interp = sw == w && sh == h ? GCM_TRANSFER_INTERPOLATOR_NEAREST : GCM_TRANSFER_INTERPOLATOR_LINEAR;
    s.clipX = s.outX = dx; s.clipY = s.outY = dy; s.clipW = s.outW = w; s.clipH = s.outH = h;
    s.ratioX = rsxGetFixedSint32((float)sw / w); s.ratioY = rsxGetFixedSint32((float)sh / h);
    s.inX = 0; s.inY = 0; s.inW = sw & ~1; s.inH = sh & ~1;
    s.pitch = pitch; s.offset = off + sy * pitch + sx * 4;            /* sx: a multiple of 16 */
    d.format = GCM_TRANSFER_SURFACE_FORMAT_A8R8G8B8; d.pitch = tpitch; d.offset = to;
    rsxSetTransferScaleMode(ctx, from, GCM_TRANSFER_SURFACE);
    rsxSetTransferScaleSurface(ctx, &s, &d);
}
/* From main memory to the screen */
static void blit(u32 off, u32 pitch, int sx, int sy, int sw, int sh, int dx, int dy, int w, int h)
{ copy(GCM_TRANSFER_MAIN_TO_LOCAL, off, pitch, sx, sy, sw, sh, doff[fb], dpitch, dx, dy, w, h); }

/* The same for a much smaller size: by half as often as needed, because the chip looks at no more than four pixels
 * for each new one. Going there in one step would leave lines out, and fine details would flicker. */
static void blit_small(u32 off, u32 pitch, int sx, int sy, int sw, int sh, int dx, int dy, int w, int h)
{
    enum { TW = 1024, TH = FRAME_H }; static u32 at[2]; static int state; u32 from = GCM_TRANSFER_MAIN_TO_LOCAL; int i;
    if (!state) {
        void *m = rsxMemalign(64, 2 * TW * TH * 4);
        state = m ? 1 : -1;
        if (m) { rsxAddressToOffset(m, &at[0]); at[1] = at[0] + TW * TH * 4; }
    }
    for (i = 0; state > 0 && (sw > 2 * w || (sh > 2 * h && sw <= TW)); i ^= 1) {
        int tw = sw > 2 * w ? sw / 2 & ~1 : sw, th = sh > 2 * h ? sh / 2 & ~1 : sh;
        copy(from, off, pitch, sx, sy, sw, sh, at[i], TW * 4, 0, 0, tw, th);
        from = GCM_TRANSFER_LOCAL_TO_LOCAL; off = at[i]; pitch = TW * 4; sx = sy = 0; sw = tw; sh = th;
    }
    copy(from, off, pitch, sx, sy, sw, sh, doff[fb], dpitch, dx, dy, w, h);
}

/* Black, copied from unused lines below the first canvas. Clearing the screen instead had no effect in
 * RPCS3, so old pieces of the bar stayed in the black strips beside wide films. */
static void black(int x, int y, int w, int h) { blit(canvas_off[0], UI_W * 4, 0, UI_H, UI_W, BLACK_H, x, y, w, h); }

/* Puts the bar over the picture so that the picture shines through its background. The copying above cannot do that,
 * and for the processor it would be a lot of work, but the 3D part of the chip has nothing else to do. */
static struct { rsxVertexProgram *v; rsxFragmentProgram *f; void *vcode; u32 at; rsxProgramConst *back; } glass;
extern const unsigned char bar_v_shader[], bar_f_shader[];
static int glass_init(void)
{
    static int tried; void *code, *mem; u32 n;
    if (tried) return glass.back != NULL;
    tried = 1;
    glass.v = (rsxVertexProgram *)bar_v_shader; glass.f = (rsxFragmentProgram *)bar_f_shader;
    rsxVertexProgramGetUCode(glass.v, &glass.vcode, &n);
    rsxFragmentProgramGetUCode(glass.f, &code, &n);
    if (!(mem = rsxMemalign(64, n))) return 0;
    memcpy(mem, code, n); rsxAddressToOffset(mem, &glass.at);
    glass.back = rsxFragmentProgramGetConst(glass.f, "back");
    return glass.back != NULL;
}
static void bar_glass(u32 off, int sy, int sh, int dx, int dy, int w, int h, float solid)
{
    const float scale[4] = { dw * .5f, dh * -.5f, .5f, 0 }, move[4] = { dw * .5f, dh * .5f, .5f, 0 };
    const float x0 = dx * 2.f / dw - 1, x1 = (dx + w) * 2.f / dw - 1, y0 = 1 - dy * 2.f / dh, y1 = 1 - (dy + h) * 2.f / dh, t0 = sy / (float)UI_H, t1 = (sy + sh) / (float)UI_H;
    const float corner[4][4] = { { x0, y0, 0, 1 }, { x1, y0, 0, 1 }, { x1, y1, 0, 1 }, { x0, y1, 0, 1 } }, tex[4][2] = { { 0, t0 }, { 1, t0 }, { 1, t1 }, { 0, t1 } };
    uint32_t c = C_SURFACE; const float back[4] = { (c >> 16 & 255) / 255.f, (c >> 8 & 255) / 255.f, (c & 255) / 255.f, solid };
    gcmSurface s; gcmTexture t; int i;
    memset(&s, 0, sizeof s); memset(&t, 0, sizeof t);
    s.type = GCM_SURFACE_TYPE_LINEAR; s.antiAlias = GCM_SURFACE_CENTER_1; s.colorFormat = GCM_SURFACE_X8R8G8B8; s.colorTarget = GCM_SURFACE_TARGET_0;
    s.colorOffset[0] = doff[fb]; s.colorPitch[0] = dpitch;
    for (i = 0; i < GCM_MAX_MRT_COUNT; i++) { s.colorLocation[i] = GCM_LOCATION_RSX; if (i) s.colorPitch[i] = 64; }
    s.depthFormat = GCM_SURFACE_ZETA_Z16; s.depthLocation = GCM_LOCATION_RSX; s.depthPitch = 64;      /* there is none: it is neither read nor written */
    s.width = dw; s.height = dh;
    rsxSetWaitForIdle(ctx);                         /* the picture has to be there first */
    rsxSetSurface(ctx, &s);
    /* all of this every time: not everything stays as it was until the next picture */
    rsxSetViewport(ctx, 0, 0, dw, dh, 0, 1, scale, move); rsxSetScissor(ctx, 0, 0, dw, dh);
    for (i = 0; i < 8; i++) rsxSetViewportClip(ctx, i, dw, dh);
    rsxSetColorMask(ctx, GCM_COLOR_MASK_R | GCM_COLOR_MASK_G | GCM_COLOR_MASK_B | GCM_COLOR_MASK_A); rsxSetColorMaskMrt(ctx, 0);
    rsxSetDepthTestEnable(ctx, GCM_FALSE); rsxSetDepthWriteEnable(ctx, 0); rsxSetZMinMaxControl(ctx, GCM_FALSE, GCM_TRUE, GCM_FALSE);
    rsxSetCullFaceEnable(ctx, GCM_FALSE); rsxSetAlphaTestEnable(ctx, GCM_FALSE); rsxSetShadeModel(ctx, GCM_SHADE_MODEL_SMOOTH);
    rsxSetUserClipPlaneControl(ctx, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE);
    rsxSetBlendEnable(ctx, GCM_TRUE); rsxSetBlendEquation(ctx, GCM_FUNC_ADD, GCM_FUNC_ADD);
    rsxSetBlendFunc(ctx, GCM_SRC_ALPHA, GCM_ONE_MINUS_SRC_ALPHA, GCM_ONE, GCM_ZERO);

    t.format = GCM_TEXTURE_FORMAT_A8R8G8B8 | GCM_TEXTURE_FORMAT_LIN | GCM_TEXTURE_FORMAT_NRM; t.mipmap = 1; t.dimension = GCM_TEXTURE_DIMS_2D; t.cubemap = GCM_FALSE;
    t.remap = GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_B_SHIFT | GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_G_SHIFT
            | GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_R_SHIFT | GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_A_SHIFT
            | GCM_TEXTURE_REMAP_COLOR_B << GCM_TEXTURE_REMAP_COLOR_B_SHIFT | GCM_TEXTURE_REMAP_COLOR_G << GCM_TEXTURE_REMAP_COLOR_G_SHIFT
            | GCM_TEXTURE_REMAP_COLOR_R << GCM_TEXTURE_REMAP_COLOR_R_SHIFT | GCM_TEXTURE_REMAP_COLOR_A << GCM_TEXTURE_REMAP_COLOR_A_SHIFT;
    t.width = UI_W; t.height = UI_H; t.depth = 1; t.location = GCM_LOCATION_CELL; t.pitch = UI_W * 4; t.offset = off;
    rsxInvalidateTextureCache(ctx, GCM_INVALIDATE_TEXTURE);
    rsxLoadTexture(ctx, 0, &t); rsxTextureControl(ctx, 0, GCM_TRUE, 0, 0, GCM_TEXTURE_MAX_ANISO_1);
    rsxTextureFilter(ctx, 0, 0, GCM_TEXTURE_LINEAR, GCM_TEXTURE_LINEAR, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    rsxTextureWrapMode(ctx, 0, GCM_TEXTURE_CLAMP_TO_EDGE, GCM_TEXTURE_CLAMP_TO_EDGE, GCM_TEXTURE_CLAMP_TO_EDGE, 0, GCM_TEXTURE_ZFUNC_LESS, 0);

    rsxLoadVertexProgram(ctx, glass.v, glass.vcode);
    rsxSetFragmentProgramParameter(ctx, glass.f, glass.back, back, glass.at, GCM_LOCATION_RSX);
    rsxLoadFragmentProgramLocation(ctx, glass.f, glass.at, GCM_LOCATION_RSX);
    rsxDrawVertexBegin(ctx, GCM_TYPE_QUADS);
    for (i = 0; i < 4; i++) { rsxDrawVertex2f(ctx, GCM_VERTEX_ATTRIB_TEX0, tex[i]); rsxDrawVertex4f(ctx, GCM_VERTEX_ATTRIB_POS, corner[i]); }
    rsxDrawVertexEnd(ctx);
}

/* The picture in an area of the screen, with black where it does not reach. shape: of the area */
static void picture(Frame *f, int x, int y, int w, int h, float shape)
{
    int half = f->interlaced && f->h > 400; Place p;                  /* one field: no combing */
    app_place(f, w, h, shape, &p);
    blit_small(f->gpu, f->stride << half, p.fx, p.fy, p.fw, p.fh, x + p.x, y + p.y, p.w, p.h);
    black(x, y, w, p.y); black(x, y + p.y + p.h, w, h - p.y - p.h);
    black(x, y + p.y, p.x, p.h); black(x + p.x + p.w, y + p.y, w - p.x - p.w, p.h);
}

static void present(Frame *f)
{
    enum { RIM = 16 };
    int y0 = 0, dy = 0, o = app_overlay(&y0, &dy), x, y, w, h, r, b; u32 c = canvas_off[cv], cp = UI_W * 4; float shape; Rect m;
    /* the area that is used: all of the screen, or less if the television hides the edges */
    app_screen_size(&w, &h);
    w = (int)dw * w / 100 & ~3; h = (int)dh * h / 100 & ~3; x = ((int)dw - w) / 2 & ~1; y = ((int)dh - h) / 2 & ~1;
    r = (int)dw - x - w; b = (int)dh - y - h; shape = app_shape() * w * dh / ((float)h * dw);
    if (o == 2) {
        blit(c, cp, 0, 0, UI_W, UI_H, x, y, w, h);
        /* the outermost pixels are stretched to the edge, so that the menu does not look cut out */
        blit(c, cp, 0, 0, RIM, UI_H, 0, y, x, h); blit(c, cp, UI_W - RIM, 0, RIM, UI_H, x + w, y, r, h);
        blit(c, cp, 0, 0, UI_W, 4, 0, 0, dw, y); blit(c, cp, 0, UI_H - 4, UI_W, 4, 0, y + h, dw, b);
        if (f && app_mini(&m)) {
            int l = m.x * w / UI_W & ~1, t = m.y * h / UI_H & ~1;
            picture(f, x + l, y + t, ((m.x + m.w) * w / UI_W & ~1) - l, ((m.y + m.h) * h / UI_H & ~1) - t, shape);
        }
    } else {
        int n;
        if (f) picture(f, x, y, w, h, shape); else black(x, y, w, h);
        /* everything around it */
        black(0, 0, dw, y); black(0, y + h, dw, b); black(0, y, x, h); black(x + w, y, r, h);
        if ((n = app_toast()) > 1) blit(c, cp, TOAST_X, TOAST_H - n, TOAST_W, n, x + TOAST_X * w / UI_W, y, TOAST_W * w / UI_W, n * h / UI_H);
        { const Rect *s; for (n = app_subs(&s, &dy); n > 0; n--, s++) { int l = s->x * w / UI_W, t = (s->y + dy) * h / UI_H; blit(c, cp, s->x, s->y, s->w, s->h, x + l, y + t, (s->x + s->w) * w / UI_W - l, (s->y + dy + s->h) * h / UI_H - t); } }
        if (o == 1) {
            int a = (y0 + dy) * h / UI_H & ~1; float solid = app_bar_solid();
            if (app_bar_blend() && glass_init()) bar_glass(c, y0, UI_H - y0 - dy, x, y + a, w, h - a, solid);
            else blit(c, cp, 0, y0, UI_W, UI_H - y0 - dy, x, y + a, w, h - a);
        }
    }

    if (!first) while (gcmGetFlipStatus()) sysUsleep(200);
    gcmResetFlipStatus();
    first = 0;
    gcmSetFlip(ctx, fb);
    rsxFlushBuffer(ctx);
    gcmSetWaitFlip(ctx);
    fb ^= 1;
}

/* ---- about the console ---- */
static void size_text(char *o, size_t n, double mb) { snprintf(o, n, mb >= 1000 ? "%.1f GB" : "%.0f MB", mb >= 1000 ? mb / 1000 : mb); }
void plat_about(int what, char *o, size_t n)
{
    union net_ctl_info i; s32 state = 0; int on = !netCtlGetState(&state) && state == NET_CTL_STATE_IPObtained; FILE *f; char l[64]; const char *p;
    o[0] = 0; memset(&i, 0, sizeof i);
    switch (what) {
    case ABOUT_LINK:
        if (!on) { snprintf(o, n, state > 0 ? "Connecting…" : "Not connected"); break; }
        if (netCtlGetInfo(NET_CTL_INFO_DEVICE, &i)) { snprintf(o, n, "Connected"); break; }
        if (i.device != NET_CTL_DEVICE_WIRELESS) { snprintf(o, n, "Cable"); break; }
        memset(&i, 0, sizeof i);
        if (netCtlGetInfo(NET_CTL_INFO_RSSI, &i) || !i.rssi || i.rssi > 100) snprintf(o, n, "Wi-Fi"); else snprintf(o, n, "Wi-Fi, signal %d%%", i.rssi);
        break;
    case ABOUT_IP: if (on && !netCtlGetInfo(NET_CTL_INFO_IP_ADDRESS, &i)) snprintf(o, n, "%.15s", i.ip_address); break;
    case ABOUT_ROUTER: if (on && !netCtlGetInfo(NET_CTL_INFO_DEFAULT_ROUTE, &i)) snprintf(o, n, "%.15s", i.default_route); break;
    case ABOUT_DNS: if (on && !netCtlGetInfo(NET_CTL_INFO_PRIMARY_DNS, &i)) snprintf(o, n, "%.15s", i.primary_dns); break;
    case ABOUT_HEAT: {
        /* only with custom firmware; the degrees are in the highest byte */
        volatile u32 cpu = 0, rsx = 0; s32 a, b;
        { lv2syscall2(383, 0, (u64)&cpu); a = (s32)p1; } { lv2syscall2(383, 1, (u64)&rsx); b = (s32)p1; }
        if (!a && !b && cpu >> 24 > 9 && cpu >> 24 < 120 && rsx >> 24 > 9 && rsx >> 24 < 120) snprintf(o, n, "CPU %u °C, RSX %u °C", (unsigned)(cpu >> 24), (unsigned)(rsx >> 24));
        break;
    }
    case ABOUT_SYSTEM:
        if (!(f = fopen("/dev_flash/vsh/etc/version.txt", "r"))) break;
        /* release:04.9100: */
        if (fgets(l, sizeof l, f) && (p = strchr(l, ':')) && atof(p + 1) > 0) snprintf(o, n, "%.2f", atof(p + 1));
        fclose(f); break;
    case ABOUT_SCREEN: snprintf(o, n, "%u x %u, %s", (unsigned)dw, (unsigned)dh, daspect < 1.5f ? "4:3" : "16:9"); break;
    case ABOUT_SPACE: { volatile u64 all = 0, room = 0; { lv2syscall3(840, (u64)"/dev_hdd0", (u64)&all, (u64)&room); if (p1) break; } if (room) size_text(o, n, room / 1e6); break; }
    case ABOUT_MEMORY: { volatile u32 m[2] = { 0, 0 }; { lv2syscall1(352, (u64)&m[0]); if (p1) break; } if (m[0]) snprintf(o, n, "%u of %u MB", (unsigned)(m[1] >> 20), (unsigned)(m[0] >> 20)); break; }
    }
}

/* ---- sound ---- */
int audio_out_latency_us = 2 * 1000000 / 187;
static u32 aport; static audioPortConfig acfg;
static sys_event_queue_t aq; static sys_ipc_key_t akey;
static volatile int aquit; static Thread *athread;
static void audio_loop(void *x)
{
    /* float is what the audio port takes; the block being played must not be touched */
    u32 w = 1;
    while (!aquit) {
        sys_event_t e; u32 rd; int guard = 8;
        sysEventQueueReceive(aq, &e, 20 * 1000);
        rd = (u32)*(volatile u64 *)(u64)acfg.readIndex;
        /* keep two blocks (about 11 ms) queued ahead of the hardware */
        while (((w - rd) & 7) != 3 && guard--) {
            player_audio_pull((float *)(u64)acfg.audioDataStart + 2 * AUDIO_BLOCK_SAMPLES * w, AUDIO_BLOCK_SAMPLES);
            w = (w + 1) & 7;
        }
    }
}
int audio_out_start(void)
{
    audioPortParam p;
    if (audioInit()) return -1;
    memset(&p, 0, sizeof p);
    p.numChannels = AUDIO_PORT_2CH; p.numBlocks = AUDIO_BLOCK_8; p.attrib = 0; p.level = 1.0f;
    if (audioPortOpen(&p, &aport) || audioGetPortConfig(aport, &acfg)) return -1;
    if (audioCreateNotifyEventQueue(&aq, &akey) || audioSetNotifyEventQueue(akey)) return -1;
    sysEventQueueDrain(aq);
    memset((void *)(u64)acfg.audioDataStart, 0, acfg.portSize);
    if (audioPortStart(aport)) return -1;
    athread = thread_start(audio_loop, NULL, 2, "sound");
    return athread ? 0 : -1;
}

/* ---- keyboard ---- */
#define OSK_MAX 511            /* the system refuses to open for more than 512 characters */
static struct { int state; u16 title[128], init[OSK_MAX + 1], out[OSK_MAX + 1]; oskCallbackReturnParam ret; sys_mem_container_t mem; } K;
enum { OSK_OFF, OSK_RUNNING, OSK_FINISHED, OSK_UNLOADING, OSK_DONE };
static void to16(const char *s, u16 *d, int n)
{
    while (*s && n > 1) {
        unsigned c = (unsigned char)*s++;
        if (c >= 0xE0) { c = (c & 15) << 12 | (s[0] & 63) << 6; if (!s[0]) break; c |= s[1] & 63; if (!s[1]) break; s += 2; }
        else if (c >= 0xC0) { if (!s[0]) break; c = (c & 31) << 6 | (*s++ & 63); }
        *d++ = c; n--;
    }
    *d = 0;
}
static void to8(const u16 *s, char *d, size_t n)
{
    size_t k = 0;
    for (; *s && k + 4 < n; s++) {
        unsigned c = *s;
        if (c < 0x80) d[k++] = c; else if (c < 0x800) { d[k++] = 0xC0 | c >> 6; d[k++] = 0x80 | (c & 63); }
        else { d[k++] = 0xE0 | c >> 12; d[k++] = 0x80 | (c >> 6 & 63); d[k++] = 0x80 | (c & 63); }
    }
    d[k] = 0;
}
void plat_text_begin(const char *title, const char *initial, int kind)
{
    oskParam p; oskInputFieldInfo f; s32 r;
    memset(&p, 0, sizeof p); memset(&f, 0, sizeof f); memset(K.out, 0, sizeof K.out);
    to16(title, K.title, 128); to16(initial && strlen(initial) <= OSK_MAX ? initial : "", K.init, OSK_MAX + 1);
    f.message = K.title; f.startText = K.init; f.maxLength = kind == TEXT_NAME ? 30 : kind == TEXT_PASSWORD ? 255 : OSK_MAX;
    p.allowedPanels = kind == TEXT_PASSWORD ? OSK_PANEL_TYPE_PASSWORD : OSK_PANEL_TYPE_URL | OSK_PANEL_TYPE_ALPHABET;
    p.firstViewPanel = kind == TEXT_PASSWORD ? OSK_PANEL_TYPE_PASSWORD : kind == TEXT_NAME ? OSK_PANEL_TYPE_ALPHABET : OSK_PANEL_TYPE_URL;
    p.prohibitFlags = OSK_PROHIBIT_RETURN;
    memset(&K.ret, 0, sizeof K.ret);
    K.ret.res = OSK_OK; K.ret.len = OSK_MAX; K.ret.str = K.out;
    if (sysMemContainerCreate(&K.mem, 4 * 1024 * 1024)) { LOG("keyboard: no memory"); app_text_done(NULL); app_say("Not enough memory to open the keyboard."); return; }
    oskSetInitialInputDevice(OSK_DEVICE_PAD);
    oskSetKeyLayoutOption(OSK_FULLKEY_PANEL);
    oskSetLayoutMode(OSK_LAYOUTMODE_HORIZONTAL_ALIGN_CENTER | OSK_LAYOUTMODE_VERTICAL_ALIGN_CENTER);
    r = oskLoadAsync(K.mem, &p, &f);
    if (r) { sysMemContainerDestroy(K.mem); LOG("keyboard failed to open: 0x%x", (unsigned)r); app_text_done(NULL); app_say("The keyboard could not be opened. Try importing from a USB drive."); return; }
    K.state = OSK_RUNNING;
}
static void osk_poll(void)
{
    if (K.state == OSK_FINISHED) { K.state = OSK_UNLOADING; oskUnloadAsync(&K.ret); }
    else if (K.state == OSK_DONE) {
        static char t[3072];
        K.state = OSK_OFF;
        sysMemContainerDestroy(K.mem);
        to8(K.out, t, sizeof t);
        app_text_done(K.ret.res == OSK_OK ? t : K.ret.res == OSK_NO_TEXT ? "" : NULL);   /* may open the next one */
    }
}

/* ---- system events ---- */
static void on_event(u64 st, u64 param, void *u)
{
    switch (st) {
    case SYSUTIL_EXIT_GAME: app_quit = 1; if (K.state == OSK_RUNNING) oskAbort(); break;
    case SYSUTIL_OSK_DONE: K.state = OSK_FINISHED; break;
    case SYSUTIL_OSK_UNLOADED: K.state = OSK_DONE; break;
    }
}

/* ---- controller, with repeat for the arrows and paging ---- */
/* The BD remote control, and television remotes that control the PS3 over HDMI. They send a code for the button
 * that is down, and 0xFF when it is released. */
static void remote_read(int port, unsigned *level)
{
    static unsigned was[7]; static int told, known; padData d; u32 type = PAD_TYPE_REMOTE; unsigned code;
    if (!known) { known = 1; LOG("remote control connected"); }
    memset(&d, 0, sizeof d); d.button[25] = 0xFFFF;
    if (ioPadGetDataExtra(port, &type, &d)) return;
    code = d.button[25];
    if (code == 0xFFFF || (d.len <= 0 && !code)) return;         /* nothing new */
    if (code != was[port] && code != 0xFF && told < 40) { told++; LOG("remote button 0x%02x", code); }
    was[port] = code; *level = remote_key(code);
}
static unsigned pad_read(void)
{
    static unsigned held; static int64_t next;
    static unsigned level[7];
    padInfo inf; padInfo2 inf2; unsigned now = 0, out; int i; int64_t t = now_us();
    ioPadGetInfo(&inf);
    memset(&inf2, 0, sizeof inf2); if (ioPadGetInfo2(&inf2)) memset(&inf2, 0, sizeof inf2);
    for (i = 0; i < 7; i++) {
        padData d;
        if ((inf2.port_status[i] & 1) && inf2.device_type[i] == PAD_TYPE_REMOTE) { remote_read(i, &level[i]); now |= level[i]; continue; }
        if (!inf.status[i]) { level[i] = 0; continue; }
        memset(&d, 0, sizeof d);
        if (!ioPadGetData(i, &d) && d.len > 0) {
            unsigned k = 0;
            if (d.BTN_UP) k |= K_UP;
            if (d.BTN_DOWN) k |= K_DOWN;
            if (d.BTN_LEFT) k |= K_LEFT;
            if (d.BTN_RIGHT) k |= K_RIGHT;
            if (d.BTN_CROSS) k |= K_OK;
            if (d.BTN_CIRCLE) k |= K_BACK;
            if (d.BTN_SQUARE) k |= K_SQUARE;
            if (d.BTN_TRIANGLE) k |= K_TRI;
            if (d.BTN_L1) k |= K_L1;
            if (d.BTN_R1) k |= K_R1;
            if (d.BTN_L2) k |= K_L2;
            if (d.BTN_R2) k |= K_R2;
            if (d.BTN_START) k |= K_START;
            if (d.BTN_SELECT) k |= K_SELECT;
            if (d.ANA_L_V < 0x30) k |= K_UP;
            if (d.ANA_L_V > 0xD0) k |= K_DOWN;
            if (d.ANA_L_H < 0x30) k |= K_LEFT;
            if (d.ANA_L_H > 0xD0) k |= K_RIGHT;
            level[i] = k;                 /* no new data means nothing changed */
        }
        now |= level[i];
    }
    if (K.state != OSK_OFF) { held = now; return 0; }
    out = now & ~held;
    if (out) next = t + 400000;
    else if ((now & K_REPEAT) && t > next) { out = now & K_REPEAT; next = t + 70000; }
    held = now;
    return out;
}

static void fatal_exit(const char *why) { LOG("cannot start: %s", why); if (g_log) fclose(g_log); exit(1); }

int main(void)
{
    char p[128];
    g_loglock = mutex_new();
    /* the log of the time before stays: after a crash, that is the one that matters */
    { char q[300]; snprintf(p, sizeof p, "%slog.txt", plat_data_dir); snprintf(q, sizeof q, "%slog-before.txt", plat_data_dir); remove(q); rename(p, q); }
    g_log = fopen(p, "w");
    LOG(APP_NAME " " APP_VERSION);
    if (screen_init()) fatal_exit("screen");
    ioPadInit(7);
    sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, on_event, NULL);
    sysModuleLoad(SYSMODULE_NET);
    if (netInitialize() < 0) LOG("network did not start");
    sysModuleLoad(SYSMODULE_NETCTL); netCtlInit();
    if (net_init()) LOG("HTTPS did not start");
    if (player_init()) fatal_exit("player");
    sounds_init();
    /* after these two: the sound thread runs at once and uses their locks */
    if (audio_out_start()) LOG("sound did not start");
    LOG("sound ready");
    /* tube televisions hide a strip along every edge */
    if (daspect < 1.5f || dh <= 576) app_size_usual = 90;
    app_shape_usual = daspect;
    app_init();
    LOG("ready");
    while (!app_quit) {
        Frame *f;
        sysUtilCheckCallback();
        osk_poll();
        app_input(pad_read());
        f = player_frame();                            /* before drawing: always at the same moment of a refresh, or pictures get skipped */
        if (app_draw(canvas[cv ^ 1])) cv ^= 1;
        present(f);
    }
    LOG("leaving");
    app_shutdown();
    player_exit();
    aquit = 1; thread_join(athread);
    audioPortStop(aport); audioRemoveNotifyEventQueue(akey); audioPortClose(aport); sysEventQueueDestroy(aq, 0); audioQuit();
    gcmSetWaitFlip(ctx); rsxFinish(ctx, 1);
    sysUtilUnregisterCallback(SYSUTIL_EVENT_SLOT0);
    LOG("done");
    if (g_log) fclose(g_log);
    /* Not exit(): that gives back the memory first, and a thread can still be busy looking up a name. */
    sysProcessExit(0);
}
