/* The sounds of the menu: calculated at the start, so there are no files to load. GPL-3.0-or-later. */
#include <stdlib.h>
#include <math.h>
#include "celltv.h"

#define RATE 48000
#define VOICES 4
#define PI 3.14159265f
/* Two tones that fade in and die away. tau, rise and ms (the length) are in milliseconds. */
typedef struct { float hz, tau, level, rise; } Tone;
static const struct { int ms; float peak; Tone t[2]; } def[SND_COUNT] = {
    [SND_MOVE]  = {  80, .10f, { { 330,    14, 1, 8 },  { 0, 1, 0, 1 } } },
    [SND_ENTER] = { 340, .17f, { { 440,    75, 1, 30 }, { 660, 55, .15f, 34 } } },
    [SND_BACK]  = { 260, .16f, { { 293.7f, 55, 1, 14 }, { 440, 35, .15f, 18 } } } };
static struct { float *s; int n; } snd[SND_COUNT];
static struct { const float *s; int n; float gain; } voice[VOICES];      /* what is left to play */
static float loud = 1;
static int turn; static volatile int active; static Mutex *lock;

static float ramp(float x) { return x >= 1 ? 1 : .5f - .5f * cosf(PI * x); }

void sounds_init(void)
{
    int i, k, j;
    lock = mutex_new();
    for (i = 0; i < SND_COUNT; i++) {
        int n = def[i].ms * RATE / 1000; float *s = calloc(n, sizeof *s), top = 0;
        if (!s) continue;
        for (k = 0; k < 2; k++) for (j = 0; j < n; j++) {
            const Tone *t = &def[i].t[k]; float ms = j * 1000.f / RATE;
            s[j] += t->level * expf(-ms / t->tau) * ramp(ms / t->rise) * sinf(2 * PI * fmodf(t->hz * j / RATE, 1));
        }
        for (j = 0; j < n; j++) { s[j] *= ramp((n - 1 - j) / (.03f * RATE)); if (fabsf(s[j]) > top) top = fabsf(s[j]); }
        for (j = 0; j < n; j++) s[j] *= def[i].peak / top;
        snd[i].s = s; snd[i].n = n;
    }
}

void sounds_volume(float gain) { loud = gain; }
void sounds_play(int which)
{
    static int64_t last; int64_t t = now_us();
    if (!snd[which].s || loud <= 0) return;
    if (which == SND_MOVE) { if (t - last < 100000) return; last = t; }      /* no buzzing while a button is held */
    mutex_lock(lock);
    voice[turn].s = snd[which].s; voice[turn].n = snd[which].n; voice[turn].gain = loud; turn = (turn + 1) % VOICES; active = 1;
    mutex_unlock(lock);
}

/* Adds them to what is about to be heard. over: a channel or film has begun, so they fade away at once. */
void sounds_mix(float *o, int n, int over)
{
    int i, j, left = 0;
    if (!active) return;
    mutex_lock(lock);
    for (i = 0; i < VOICES; i++) {
        int m = voice[i].n < n ? voice[i].n : n; const float *s = voice[i].s, g = voice[i].gain;
        for (j = 0; j < m; j++) { float v = over ? g * s[j] * (n - j) / n : g * s[j]; o[j * 2] += v; o[j * 2 + 1] += v; }
        voice[i].s += m; voice[i].n = over ? 0 : voice[i].n - m; left += voice[i].n;
    }
    active = left > 0;
    mutex_unlock(lock);
}
