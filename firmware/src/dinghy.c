/* SPDX-License-Identifier: GPL-3.0-only */
/* SCORDATURA: an FM-1 firmware on Dinghy. A synth out of tune on purpose: every note of the keyboard has a tuning, an LFO, a
 * place in the stereo field and a tone of its own. The sound: scordatura.h.
 *
 *   HOME  TUNE, LFO, PAN, TONE of the note in coral (the key you played last; several keys held: all of them).
 *         Tap HOME: the keyboard, or all five octaves. Hold it: chance (this octave; on the second page, all of them).
 *         Hold OCT+: this octave copied to the others. Hold OCT-: it goes back to normal. HOME and OCT-: undo
 *   EDIT  the four knobs of the engine (SELECT picks it). Held: DICE
 *   ENV   ATTACK, DECAY, SUSTAIN, RELEASE
 *   FX    CRUSH, ECHO, TIME, HALL
 *   ARP   PATTERN, RATE, RANGE, GATE. ARP again: on / off
 *   SEQ   STEP, STEPS, SHIFT, GATE. REC records it (SEL: a rest), PLAY plays it; SEQ held: cleared
 *   LFO   TARGET, SPEED, DEPTH, SHAPE. LFO again: on / off
 *   GLO   KEY, SCALE, TEMPO, WIDTH (GLO again: MIDI CH, CONCERT, and how busy the chip is)
 *   SAVE  the eight SLOTS and MORPH. SAVE again: keep all the notes' settings in SLOT. Held: load it
 *   SEL   HOLD (the notes go on; tap again to let them go)
 *   SELECT  the engine.  ALGORITHM  the note, without playing it.  PRESETS  the sounds (they leave the notes' settings alone)
 *
 * The files: scordatura.h (the sound; the audio interrupt), scale.h (the scales), this file (the keys, the notes' settings,
 * the pages). platform.c and the kit_*.h are Dinghy's. */
#include <stdint.h>
#define APP_NAME "SCORDATURA"
static void app_idle(void);
static void clock_rt(uint32_t st);
#define LCD_IDLE app_idle                       /* while the screen's DMA runs: MIDI in */
#define MIDI_RT_HOOK(st) clock_rt(st)
#define LCD_MIRROR 1                            /* FM-1 Mirror: kit_mirror.h */
#define CV_MAX (240u * 150u)
#define BACKUP_TAG0 'S'
#define BACKUP_TAG1 'C'
#include "platform.c"
#if BOARD_SMK37
#include "smk_wheel.h"
#endif

#include "kit_clock.h"
#include "scordatura.h"
#include "scale.h"

static void live_note(uint32_t on, uint32_t note, uint32_t vel);
static void live_panic(void);
static void midi_program(uint32_t p);
static void midi_cc(uint32_t n, uint32_t v);
#define MIDI_NOTE(on, note, vel) live_note(on, note, vel)
#define MIDI_PANIC() live_panic()
#define MIDI_PROGRAM(p) midi_program(p)
#define MIDI_CC(n, v) midi_cc(n, v)
#include "kit_midi.h"

/* how busy the chip is: the time each block took, against the time it lasts. When it gets near the limit the eight voices
 * become six, then four: it never crackles */
static volatile uint32_t load_pub;              /* %, the busiest block of the last second or so */
#define BLOCK_TICKS 139320u                     /* 256 frames, in 24ths of a microsecond */
static void load_watch(uint32_t ticks)
{
    static uint32_t top, blocks, hot;
    if (ticks > top) top = ticks;
    if (ticks > BLOCK_TICKS * 80u / 100u) hot += 4u; else if (hot) hot--;
    if (hot > 40u) { hot = 0; if (nv_now > 4u) load_step(nv_now - 2u); }
    if (++blocks >= 172u) { blocks = 0; load_pub = top * 100u / BLOCK_TICKS; top = 0; }
}

static void app_audio(int32_t *out, uint32_t frames)
{
#ifndef DINGHY_HOST
    uint32_t t0 = fm1_ticks();
#endif
    clock_audio(frames);
    scordatura_block(out, frames);
    int32_t vol = midi_vol_q15();
    for (uint32_t i = 0; i < 2u * frames; i++) out[i] = (out[i] * (vol >> 2)) >> 13;
#ifndef DINGHY_HOST
    load_watch(fm1_ticks() - t0);
#else
    (void)load_watch;
#endif
}

#include "kit_mirror.h"
#define BACKUP_STOP() (live_panic(), clock_stop())
#include "kit_backup.h"

/* ---------------------------------------------------------------------------------------------- settings
 * How you play, not the sound: the key, the scale... SAVE keeps them. */
#define LONG_MS 700u
#define PUSH_MS 250u
#define SET_VER 1u
static struct {
    uint8_t ver, ch, key, scale, tempo, width;  /* WIDTH: how far PAN goes, % */
    int8_t octave, concert;                     /* OCT- / OCT+: -2 .. 2; CONCERT: the whole instrument, in cents */
} set = {SET_VER, 0, 0, 2, 100, 100, 0, 0};

static char *put_num(char *p, int32_t v, int sign)
{
    char tmp[12];
    uint32_t n = 0, u = (uint32_t)(v < 0 ? -v : v);
    if (v < 0) *p++ = '-';
    else if (sign && v > 0) *p++ = '+';
    do { tmp[n++] = (char)('0' + u % 10u); u /= 10u; } while (u);
    while (n) *p++ = tmp[--n];
    *p = 0;
    return p;
}

static char *put_str(char *p, const char *s)
{
    while (*s) *p++ = *s++;
    *p = 0;
    return p;
}

static const char *const pc_names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

static void scale_apply(void)
{
    scale_select(set.scale);
    scale_now.transpose = (int8_t)set.key;
    tune_seq++;
}
static int32_t step_pitch(int32_t step) { return scale_step_pitch(step) + set.concert * 256 / 100; }
static uint32_t step_key(int32_t step) { return key_index(scale_step_note(step)); }
/* the octave on the screen is the one in the middle of the keyboard: the lowest key is the F under its C */
static int32_t lowest_note(void) { return 41 + 12 * set.octave; }

static int32_t scale_near(int32_t step, int32_t want)   /* the step nearest to WANT (half semitones) above STEP */
{
    if (!want) return step;
    int32_t root = scale_step_pitch(step), best = step, best_d = 1 << 20;
    for (int32_t s = step + 1; s <= step + 36; s++) {
        int32_t d = scale_step_pitch(s) - root - want * 128;
        if (d > 1024) break;
        if (d < 0) d = -d;
        if (d < best_d) { best_d = d; best = s; }
    }
    return best;
}
/* ---------------------------------------------------------------------------------------------- the notes' settings */
typedef struct { nkey_t k[NKEY]; } map_t;
#define SLOTS 8u
static map_t map, map_undo;                     /* as they are; as they were */
static uint8_t undo_there;
static struct { uint32_t magic; uint8_t used[SLOTS]; map_t m[SLOTS]; } slots;
static uint8_t slot_now;                        /* SLOT */
static uint8_t sel_key = 33;                    /* the note the knobs turn (A3) */
static uint32_t map_rnd = 0x6C8E9CF5u;

static void map_keep(void) { map_undo = map; undo_there = 1; }   /* (before anything big: HOME and OCT- bring it back) */
static int map_undo_swap(void)
{
    if (!undo_there) return 0;
    map_t t = map;
    map = map_undo;
    map_undo = t;
    return 1;
}
static int key_ok(const nkey_t *k)
{
    return k->tune >= -50 && k->tune <= 50 && k->lfo <= 100u && k->pan >= -50 && k->pan <= 50 && k->tone >= -50 && k->tone <= 50;
}
static int map_ok(const map_t *m) { for (uint32_t i = 0; i < NKEY; i++) if (!key_ok(&m->k[i])) return 0; return 1; }
static int32_t rnd_pm(int32_t top)              /* -top .. top, small ones more often */
{
    int32_t u = (int32_t)rnd_next(&map_rnd) - 32768, m = u < 0 ? -u : u;
    return ((u * (m >> 1)) >> 14) * top / 32768;
}
static nkey_t key_chance(void)                  /* TUNE: mostly a little off, now and then a lot */
{
    nkey_t k;
    k.tune = (int8_t)rnd_pm(50);
    k.lfo = rnd_next(&map_rnd) < 16000u ? 0 : (uint8_t)(1u + rnd_next(&map_rnd) % 78u);
    k.pan = (int8_t)((int32_t)(rnd_next(&map_rnd) % 91u) - 45);
    k.tone = (int8_t)((int32_t)(rnd_next(&map_rnd) % 71u) - 35);
    return k;
}
static void map_chance(uint32_t from, uint32_t n) { map_keep(); map_rnd ^= fm1_ms * 2654435761u; for (uint32_t i = 0; i < n; i++) map.k[from + i] = key_chance(); }
static void map_flat(uint32_t from, uint32_t n) { map_keep(); for (uint32_t i = 0; i < n; i++) map.k[from + i] = (nkey_t){0, 0, 0, 0}; }
static void map_copy(uint32_t octave) { map_keep(); for (uint32_t i = 0; i < NKEY; i++) map.k[i] = map_undo.k[octave * 12u + i % 12u]; }
static void map_first(void)                     /* the very first start: a little out of tune, already */
{
    map_rnd = 0x5C0DA7u;
    for (uint32_t i = 0; i < NKEY; i++) {
        nkey_t k = key_chance();
        k.tune = (int8_t)(k.tune / 3); k.lfo = (uint8_t)(k.lfo / 2u); k.pan = (int8_t)(k.pan / 2); k.tone = (int8_t)(k.tone / 3);
        map.k[i] = k;
    }
}
static int key_in(uint32_t i) { return scale_contains((uint8_t)(KEY0 + i)); }
static void sel_settle(void)                    /* (the note chosen is always one of the scale's) */
{
    for (int32_t d = 0; d < 12; d++) {
        if ((int32_t)sel_key - d >= 0 && key_in((uint32_t)(sel_key - d))) { sel_key = (uint8_t)(sel_key - d); return; }
        if (sel_key + d < (int32_t)NKEY && key_in((uint32_t)(sel_key + d))) { sel_key = (uint8_t)(sel_key + d); return; }
    }
}

/* MORPH: from one SLOT to another, by hand or in TIME. It writes the notes' settings as it goes, so HOME shows it */
static uint8_t mo_to = 1;                       /* the other slot */
static uint8_t mo_at, mo_time;                  /* where to, %; how long, 0 .. 100 */
static int32_t mo_pos;                          /* where it is, Q16 of 0 .. 1 */
static uint32_t mo_seen;
static uint32_t mo_ms(void) { return mo_time ? time_ms[30u + mo_time * 7u / 10u] * 3u : 0; }   /* 180 ms .. a minute */
static int8_t mix8(int32_t a, int32_t b, int32_t t) { int32_t d = (b - a) * t; return (int8_t)(a + (d + (d < 0 ? -32768 : 32768)) / 65536); }
static void morph_poll(uint32_t now)
{
    uint32_t dt = now - mo_seen;
    int32_t want = mo_at * 65536 / 100;
    mo_seen = now;
    if (mo_pos == want || !dt) return;
    if (dt > 200u) dt = 200u;
    uint32_t ms = mo_ms();
    int32_t st = ms ? (int32_t)(65536u * dt / ms) : 65536;
    static uint32_t rest;                       /* (a minute is less than two steps a millisecond) */
    if (ms) { rest += 65536u * dt % ms; if (rest >= ms) { rest -= ms; st++; } }
    mo_pos = mo_pos < want ? (want - mo_pos <= st ? want : mo_pos + st) : (mo_pos - want <= st ? want : mo_pos - st);
    if (!slots.used[slot_now] || !slots.used[mo_to]) { mo_pos = want = 0; mo_at = 0; return; }
    const map_t *a = &slots.m[slot_now], *b = &slots.m[mo_to];
    for (uint32_t i = 0; i < NKEY; i++) {
        map.k[i].tune = mix8(a->k[i].tune, b->k[i].tune, mo_pos);
        map.k[i].lfo = (uint8_t)mix8(a->k[i].lfo, b->k[i].lfo, mo_pos);
        map.k[i].pan = mix8(a->k[i].pan, b->k[i].pan, mo_pos);
        map.k[i].tone = mix8(a->k[i].tone, b->k[i].tone, mo_pos);
    }
}
static void morph_rest(void) { mo_at = 0; mo_pos = 0; }

/* ---------------------------------------------------------------------------------------------- the sound
 * Every setting of a sound is one byte in pat.v[]: the pages and SAVE work on it by number. */
enum {
    PR_ENG = 0,
    PR_EDIT, PR_ENV = PR_EDIT + 12,             /* (three engines x four knobs, twice) */
    PR_CRUSH = PR_ENV + 12, PR_ECHO, PR_TIME, PR_HALL,
    PR_LFO_TGT, PR_LFO_SPEED, PR_LFO_DEPTH, PR_LFO_SHAPE, PR_LFO_ON,
    PR_PATTERN, PR_RATE, PR_RANGE, PR_GATE, PR_ARP_ON,
    NPARAM
};
enum { TIMES = 5 };
static const uint8_t time_div[TIMES] = {6, 8, 12, 18, 24};
static const char *const time_names[TIMES] = {"1/16", "1/8 T", "1/8", "1/8 DOT", "1/4"};
typedef struct { uint8_t lo, hi, step; } pdef_t;
static pdef_t pdef(uint32_t id)
{
    static const pdef_t tail[] = {{0, 100, 2}, {0, 100, 2}, {0, TIMES - 1, 1}, {0, 100, 2},
        {0, LFO_TARGETS - 1, 1}, {0, 100, 2}, {0, 100, 2}, {0, LFO_SHAPES - 1, 1}, {0, 1, 1},
        {0, ARP_PATTERNS - 1, 1}, {0, RATES - 1, 1}, {1, 4, 1}, {10, 100, 5}, {0, 1, 1}};
    if (id == PR_ENG) return (pdef_t){0, NENG - 1, 1};
    if (id == PR_EDIT + 2) return (pdef_t){0, OBJECTS - 1, 1};
    if (id == PR_EDIT + 4) return (pdef_t){0, RATIOS - 1, 1};
    if (id == PR_EDIT + 8) return (pdef_t){0, WV_TOP, 1};
    if (id >= PR_CRUSH) return tail[id - PR_CRUSH];
    return (pdef_t){0, 100, 2};
}
typedef struct { uint8_t v[NPARAM]; } patch_t;
static patch_t pat;
#define ENG (pat.v[PR_ENG] % NENG)

/* the factory sounds: the engine | PIANO: HAMMER RING OBJECT PREPARE | FM: RATIO BRIGHT FALL BELL | ANALOG: WAVE CUTOFF RESO
 * SWEEP | the three envelopes | FX: CRUSH ECHO TIME HALL | LFO: TARGET SPEED DEPTH SHAPE ON | ARP */
#define FACTORY 9u
#define E_FM 2, 40, 40, 20
#define E_AN WV_SAW, 46, 20, 30
#define E_PI 50, 70, OB_MIXED, 50
#define V_PI 0, 80, 100, 44
#define V_FM 0, 70, 0, 52
#define V_AN 20, 60, 70, 50
#define A_0 AP_UP, 3, 1, 60, 0
static const struct { const char *name; uint8_t v[NPARAM]; } factory[FACTORY] = {
    {"PREPARED", {EN_PIANO, 50, 72, OB_MIXED, 55, E_FM, E_AN, V_PI, V_FM, V_AN, 0, 0, 3, 30, LT_PITCH, 50, 26, LS_SINE, 1, A_0}},
    {"PARLOUR", {EN_PIANO, 34, 84, OB_NONE, 0, E_FM, E_AN, 0, 80, 100, 52, V_FM, V_AN, 0, 12, 3, 40, LT_PITCH, 40, 20, LS_WALK, 1, A_0}},
    {"SCREWS", {EN_PIANO, 74, 60, OB_SCREW, 80, E_FM, E_AN, V_PI, V_FM, V_AN, 14, 30, 2, 26, LT_VOLUME, 50, 40, LS_SINE, 1, AP_UPDOWN, 5, 2, 50, 0}},
    {"GLASS KEYS", {EN_FM, E_PI, 1, 34, 46, 44, E_AN, V_PI, 0, 74, 0, 56, V_AN, 0, 16, 3, 34, LT_VOLUME, 50, 34, LS_SINE, 1, A_0}},
    {"TIN BELLS", {EN_FM, E_PI, 5, 46, 62, 30, E_AN, V_PI, 0, 76, 0, 66, V_AN, 0, 26, 3, 46, LT_PITCH, 46, 22, LS_SINE, 1, AP_RANDOM, 3, 2, 80, 0}},
    {"WORN TAPE", {EN_FM, E_PI, 3, 28, 80, 0, E_AN, V_PI, 34, 70, 80, 64, V_AN, 30, 14, 4, 50, LT_PITCH, 38, 40, LS_WALK, 1, A_0}},
    {"SOFT FLOOR", {EN_ANALOG, E_PI, E_FM, WV_SAW_SUB, 38, 16, 16, V_PI, V_FM, 46, 70, 80, 66, 0, 10, 3, 50, LT_TONE, 44, 50, LS_SINE, 1, A_0}},
    {"SMALL ROOM BASS", {EN_ANALOG, E_PI, E_FM, WV_SQR_SUB, 26, 44, 50, V_PI, V_FM, 0, 50, 30, 36, 10, 0, 2, 8, LT_TONE, 50, 20, LS_RANDOM, 1, AP_PLAYED, 5, 1, 50, 0}},
    {"CROOKED LEAD", {EN_ANALOG, E_PI, E_FM, WV_SQUARE, 56, 30, 24, V_PI, V_FM, 14, 60, 80, 46, 0, 34, 3, 24, LT_PITCH, 62, 30, LS_SINE, 1, AP_UPDOWN, 5, 2, 70, 0}},
};

/* ---------------------------------------------------------------------------------------------- the SEQ
 * Steps of up to four notes, recorded one by one (REC, then the keys; keys held together are one step; SEL a rest). A step
 * keeps its keys and nothing else: their settings, the KEY and the SCALE are read as it plays. */
typedef struct { uint8_t note[SEQ_MAX][SEQ_POLY], cnt[SEQ_MAX], n, rate, gate; int8_t shift; } seq_t;
static seq_t seq = {{{0}}, {0}, 0, 3, 80, 0};
static uint8_t rec_on, rec_fresh, rec_open;
static void seq_record(uint8_t note)
{
    if (rec_fresh) { seq.n = 0; rec_fresh = 0; rec_open = 0; }
    if (!rec_open) { if (seq.n >= SEQ_MAX) return; seq.cnt[seq.n++] = 0; rec_open = 1; }
    uint32_t i = seq.n - 1u;
    if (seq.cnt[i] < SEQ_POLY) seq.note[i][seq.cnt[i]++] = note;
}
static void seq_rest(void)
{
    if (rec_fresh) { seq.n = 0; rec_fresh = 0; }
    if (seq.n < SEQ_MAX) seq.cnt[seq.n++] = 0;
    rec_open = 0;
}
static int seq_ok(const seq_t *q)
{
    if (q->n > SEQ_MAX || q->rate >= RATES || q->gate < 10u || q->gate > 100u || q->shift < -24 || q->shift > 24) return 0;
    for (uint32_t i = 0; i < q->n; i++) {
        if (q->cnt[i] > SEQ_POLY) return 0;
        for (uint32_t k = 0; k < q->cnt[i]; k++) if (q->note[i][k] > 127u) return 0;
    }
    return 1;
}

/* ---------------------------------------------------------------------------------------------- SAVE, the presets
 * Blob 0: the eight slots. Blob 1: how it starts: the sound, the SEQ, the notes' settings as they were at the last SAVE. */
#define SCD_MAGIC 0x31444353u                 /* "SCD1": the slots */
#define START_MAGIC 0x32444353u               /* "SCD2": how it starts (0.0.1 had "SCD1": WAVE and TARGET were numbered otherwise) */
static struct { uint32_t magic; patch_t pat; seq_t seq; map_t map; uint8_t preset, dirty, slot, to; } start;
_Static_assert(sizeof slots <= SECTOR_MAX && sizeof start <= SECTOR_MAX, "a blob is one sector");
static uint8_t preset, preset_dirty;
static int patch_ok(const patch_t *q)           /* a sound read from flash, checked value by value */
{
    for (uint32_t i = 0; i < NPARAM; i++) { pdef_t d = pdef(i); if (q->v[i] < d.lo || q->v[i] > d.hi) return 0; }
    return 1;
}
static void preset_load(uint8_t p)
{
    preset = p < FACTORY ? p : 0;
    preset_dirty = 0;
    for (uint32_t k = 0; k < NPARAM; k++) pat.v[k] = factory[preset].v[k];
}
static void store_load(void)
{
    if (blob_load(0, &slots, sizeof slots) < 0 || slots.magic != SCD_MAGIC) {
        slots.magic = SCD_MAGIC;
        for (uint32_t i = 0; i < SLOTS; i++) slots.used[i] = 0;
    }
    for (uint32_t i = 0; i < SLOTS; i++) if (slots.used[i] != 1u || !map_ok(&slots.m[i])) slots.used[i] = 0;
    preset_load(0);
    map_first();
    if (blob_load(1, &start, sizeof start) < 0 || (start.magic != START_MAGIC && start.magic != SCD_MAGIC)) return;
    if (start.magic == SCD_MAGIC) {             /* (saved by 0.0.1) */
        static const uint8_t was[5] = {WV_SAW, WV_SQUARE, WV_TRI, WV_SAW_SUB, WV_SQR_SUB};
        uint8_t *w = &start.pat.v[PR_EDIT + 8];
        *w = *w < 5u ? was[*w] : WV_SAW;
        if (start.pat.v[PR_LFO_TGT] == 3u) start.pat.v[PR_LFO_TGT] = LT_VOLUME;   /* (PAN) */
    }
    if (patch_ok(&start.pat) && start.preset < FACTORY) { pat = start.pat; preset = start.preset; preset_dirty = start.dirty != 0; }
    if (seq_ok(&start.seq)) seq = start.seq;
    if (map_ok(&start.map)) map = start.map;
    if (start.slot < SLOTS && start.to < SLOTS) { slot_now = start.slot; mo_to = start.to; }
}
static int store_save(void)                     /* the notes' settings into SLOT; the rest: how it starts next time */
{
    slots.m[slot_now] = map;
    slots.used[slot_now] = 1;
    start.magic = START_MAGIC;
    start.pat = pat; start.seq = seq; start.map = map;
    start.preset = preset; start.dirty = preset_dirty; start.slot = slot_now; start.to = mo_to;
    morph_rest();
    return blob_save(0, &slots, sizeof slots) < 0 || blob_save(1, &start, sizeof start) < 0 || settings_save(&set, sizeof set) < 0 ? -1 : 0;
}
static void midi_program(uint32_t p) { if (p < FACTORY) preset_load((uint8_t)p); }

static void glo_key(uint8_t note)               /* a key on the GLO page: the new KEY; everything moves with it */
{
    set.key = (uint8_t)(note % 12u);
    scale_apply();
    sel_settle();
}

/* ------------------------------------------------------------------------------------- the derived settings */
static int32_t note_step(int32_t note) { return scale_note_step(note); }   /* a key -> the nearest step of the scale */
static uint32_t bpm_now(void) { uint32_t b = (clock_bpm10() + 5u) / 10u; return b < 30u ? 30u : b > 300u ? 300u : b; }
static uint32_t blocks_of(uint32_t ms) { uint32_t b = ms * 2756u / 1000u; return b ? b : 1u; }
static uint32_t lfo_mul(void)                   /* SPEED: x 1/4 .. 4, Q8 */
{
    uint32_t e = pat.v[PR_LFO_SPEED] * 4u * 768u / 100u;
    return ((64u * (exp2_q30[e % 768u] >> 14)) >> 16) << (e / 768u);
}
static uint32_t key_mhz(uint32_t lfo) { return lfo ? (lfo_mhz[lfo <= 100u ? lfo : 100u] * lfo_mul()) >> 8 : 0; }

static void sound_publish(void)
{
    const uint8_t *v = pat.v;
    for (uint32_t e = 0; e < NENG; e++) {
        for (uint32_t k = 0; k < 4u; k++) ek[e][k] = v[PR_EDIT + 4u * e + k];
        const uint8_t *a = &v[PR_ENV + 4u * e];
        e_atk[e] = (int32_t)((1u << 30) / blocks_of(time_ms[a[0]]));
        e_dec[e] = (int32_t)fall_q24[a[1]];
        e_sus[e] = a[2] * 32767 / 100;
        e_rel[e] = (int32_t)fall_q24[a[3]];
    }
    eng_now = v[PR_ENG];
    for (uint32_t i = 0; i < NKEY; i++) {
        nkey[i].tune = map.k[i].tune; nkey[i].lfo = map.k[i].lfo; nkey[i].pan = map.k[i].pan; nkey[i].tone = map.k[i].tone;
    }
    width_q15 = set.width * 32767 / 100;
    crush_now = v[PR_CRUSH];
    echo_q15 = v[PR_ECHO] * 327;
    tick_frames_q8 = 44100u * 60u / 24u * 256u / bpm_now();
    uint32_t len = (time_div[v[PR_TIME] % TIMES] * (tick_frames_q8 >> 4)) >> 5;   /* (at 22.05 kHz) */
    while (len > ECHO_LEN - 8u) len /= 2u;
    echo_len = len;
    static int16_t hall_was = -1;
    if (v[PR_HALL] != hall_was) {               /* (more HALL: more of it, and longer) */
        hall_was = v[PR_HALL];
        hall_configure(v[PR_HALL] != 0, (uint8_t)(52u + v[PR_HALL] * 48u / 100u), 40, (uint8_t)(v[PR_HALL] * 80u / 100u));
    }
    arp_on = v[PR_ARP_ON];
    arp_pattern = v[PR_PATTERN];
    arp_rate = v[PR_RATE];
    arp_range = v[PR_RANGE];
    arp_gate = v[PR_GATE];
    for (uint32_t i = 0; i < SEQ_MAX; i++) {
        uint32_t c = i < seq.n ? seq.cnt[i] : 0;
        for (uint32_t k = 0; k < c; k++) seq_stepv[i][k] = (int16_t)note_step(seq.note[i][k]);
        seq_cnt[i] = (uint8_t)c;
    }
    seq_rate = seq.rate;
    seq_gate = seq.gate;
    seq_shift = seq.shift;
    seq_n = seq.n;
    lfo_mul_q8 = lfo_mul();
    lfo_on_now = v[PR_LFO_ON] || midi_mod;
    uint32_t d = v[PR_LFO_ON] ? v[PR_LFO_DEPTH] : 0, w = midi_mod * 100u / 127u;   /* (the mod wheel: at least so deep) */
    lfo_depth_q15 = (int32_t)(d > w ? d : w) * 327;
    lfo_target = v[PR_LFO_TGT];
    lfo_shape = v[PR_LFO_SHAPE];
    bend_now = midi_bend / 16;                  /* two semitones */
}

/* ---------------------------------------------------------------------------------------------- playing */
static void note_send(uint8_t on, uint8_t note, uint8_t vel) { ev_send(on ? EV_ON : EV_OFF, note, on ? note_step(note) : 0, vel); }
static void all_off(void) { ev_send(EV_ALL_OFF, 0, 0, 0); }
static void play(uint8_t on, uint8_t note)
{
    midi_send((on ? 0x90u : 0x80u) | midi_out_ch(), note, on ? 100u : 0u);
    note_send(on, note, 100);
}

static const char *message;
static uint32_t message_at;
static void say(const char *text) { message = text; message_at = fm1_ms; }
static void hold_set(uint8_t on)
{
    hold_on = on;
    say(on ? "HOLD: THE NOTES GO ON" : "HOLD OFF: THEY END");
}

/* ---------------------------------------------------------------------------------------------- MIDI in */
static void live_note(uint32_t on, uint32_t note, uint32_t vel) { note_send((uint8_t)on, (uint8_t)(note & 127u), (uint8_t)(vel & 127u)); }
static void live_panic(void) { all_off(); }
static void midi_cc(uint32_t n, uint32_t v)
{
    if (n == 20u) pat.v[PR_CRUSH] = (uint8_t)(v * 100u / 127u);
    if (n == 21u) pat.v[PR_ECHO] = (uint8_t)(v * 100u / 127u);
    if (n == 22u) pat.v[PR_HALL] = (uint8_t)(v * 100u / 127u);
    if (n == 23u && slots.used[slot_now] && slots.used[mo_to]) mo_at = (uint8_t)(v * 100u / 127u);   /* MORPH */
}

/* -------------------------------------------------------------------------------------------- the screen
 * As the family's others: IBM Plex Mono, the title and the battery on top, the SOUND LINE under it, a picture, the four knobs
 * numbered underneath, a hint at the bottom. HOME is its own: the keyboard is the page. */
#include "ui_font.h"
#include "scordatura_boot_logo.h"

#define C_BG RGB(17, 18, 23)
#define C_INK RGB(236, 233, 224)
#define C_INK_DIM RGB(112, 114, 124)
#define C_AMBER RGB(250, 190, 88)               /* what sounds */
#define C_CORAL RGB(255, 104, 78)               /* what the knobs turn */
#define C_OFF RGB(142, 143, 152)
#define C_RULE RGB(50, 53, 64)
#define C_GRAPH RGB(32, 35, 44)
#define C_WHITEKEY RGB(208, 206, 198)
#define C_BLACKKEY RGB(78, 81, 96)
#define UI_LEFT 15u
#define UI_WIDTH 210u
#define UI_FOOTER_Y 218u
#define UI_BATTERY_WIDTH 27u
#define LINE_Y 46u
#define PIC_Y 66u
#define PIC_H 64u
#define ROW_Y 136u
#define ROW_H 19u
#define BOOT_LOGO_MS 1800u

enum { P_HOME, P_FX, P_EDIT, P_ENV, P_LFO, P_ARP, P_SEQ, P_GLO, P_SAVE };
static uint8_t glo_page2, home_page2;

static void ui_text(uint32_t x, uint32_t y, uint32_t width, const felucca_font_t *font, const char *text, uint16_t color, int align)
{
    draw_text_box_bg(x, y, width, font, text, color, align, C_BG);
}
static void ui_divider(uint32_t y, uint16_t color) { lcd_fill(UI_LEFT, y, UI_WIDTH, 1, color); }
static void ui_footer(const char *hint, uint16_t color) { ui_text(UI_LEFT, UI_FOOTER_Y, UI_WIDTH, &UI_SMALL, hint, color, 1); }

static void ui_row(uint32_t knob, const char *label, const char *value, uint16_t value_colour)
{
    char n[3] = {(char)('1' + knob), ' ', 0};
    cv_begin(UI_WIDTH, UI_BODY.h, C_BG);
    if (*label || *value) {
        int32_t x = cv_text(0, 0, &UI_BODY, n, C_OFF, C_BG);
        if (*label) x = cv_text(x, 0, &UI_BODY, label, C_INK, C_BG);
        int32_t w = text_w(&UI_BODY, value);
        if (w <= (int32_t)UI_WIDTH - x) cv_text((int32_t)UI_WIDTH - w, 0, &UI_BODY, value, value_colour, C_BG);
        else cv_text((int32_t)UI_WIDTH - text_w(&UI_SMALL, value), ((int32_t)UI_BODY.h - (int32_t)UI_SMALL.h) / 2, &UI_SMALL, value, value_colour, C_BG);
    }
    cv_blit(UI_LEFT, ROW_Y + knob * ROW_H);
}

#if !BOARD_SMK37
static uint8_t read_battery_level(uint32_t now)
{
    static uint32_t last_read;
    static int32_t average;
    static uint8_t level = UINT8_MAX;
    if (now - last_read >= 250u) {
        last_read = now;
        int32_t raw = fm1_adc_read(FM1_ADC_BATT);
        if (raw > 0) {
            average = average ? average + (raw * 16 - average) / 4 : raw * 16;
            level = average >= 591 * 16 ? 3 : average >= 561 * 16 ? 2 : average >= 531 * 16 ? 1 : 0;
        }
    }
    return level;
}

static void draw_battery(uint8_t level)
{
    uint16_t outline = level == UINT8_MAX ? C_RULE : C_OFF;
    cv_begin(UI_BATTERY_WIDTH, 12, C_BG);
    cv_rect(0, 0, 24, 12, outline);
    cv_rect(1, 1, 22, 10, C_BG);
    cv_rect(24, 4, 3, 4, outline);
    if (level != UINT8_MAX)
        for (uint32_t i = 0; i < level; i++) cv_rect(3 + i * 6, 3, 5, 6, C_AMBER);
    cv_blit(UI_LEFT + UI_WIDTH - UI_BATTERY_WIDTH, 17);
}
#endif

static void draw_boot_logo(void)
{
    lcd_fill(0, 0, 240, 240, C_BG);
    uint32_t run = 0, remaining = 0;
    uint16_t color = 0;
    for (uint32_t y = 0; y < BOOT_LOGO_HEIGHT; y += cv_h) {
        cv_begin(BOOT_LOGO_WIDTH, BOOT_LOGO_HEIGHT - y, C_BG);
        uint16_t *pixel = cv_px;
        uint32_t pixels = cv_w * cv_h;
        while (pixels) {
            if (!remaining) {
                remaining = boot_logo_runs[run++];
                color = swap16(boot_logo_runs[run++]);
            }
            uint32_t count = remaining < pixels ? remaining : pixels;
            remaining -= count;
            pixels -= count;
            while (count--) *pixel++ = color;
        }
        cv_blit(BOOT_LOGO_X, BOOT_LOGO_Y + y);
    }
    ui_text(UI_LEFT, 214, UI_WIDTH, &UI_SMALL, "v" APP_VER, C_OFF, 1);
}

static void fmt(char *b, int32_t v, const char *unit) { put_str(put_num(b, v, 0), unit); }
static void fmt_ms(char *b, uint32_t ms)
{
    if (ms < 1000u) { fmt(b, (int32_t)ms, " MS"); return; }
    char *p = put_num(b, (int32_t)(ms / 1000u), 0);
    if (ms < 10000u && ms % 1000u) { *p++ = '.'; *p++ = (char)('0' + ms % 1000u / 100u); }
    put_str(p, " S");
}
static void fmt_hz(char *b, uint32_t mhz)
{
    char *p;
    if (mhz < 1000u) { p = put_str(b, "0."); *p++ = (char)('0' + mhz / 100u); *p++ = (char)('0' + mhz / 10u % 10u); put_str(p, " HZ"); return; }
    if (mhz >= 1000000u) { p = put_num(b, (int32_t)(mhz / 1000000u), 0); *p++ = '.'; *p++ = (char)('0' + mhz % 1000000u / 100000u); put_str(p, " KHZ"); return; }
    p = put_num(b, (int32_t)(mhz / 1000u), 0);
    if (mhz < 100000u) { *p++ = '.'; *p++ = (char)('0' + mhz % 1000u / 100u); }
    put_str(p, " HZ");
}
static char *put_key(char *b, uint32_t i) { return put_num(put_str(b, pc_names[i % 12u]), (int32_t)(i / 12u) + 1, 0); }   /* "A3" */
static char *put_note(char *b, int32_t note) { char *p = put_str(b, pc_names[(uint32_t)note % 12u]); return put_num(p, note / 12 - 1, 0); }

static void cv_disc(int32_t cx, int32_t cy, int32_t r, uint16_t c)
{
    for (int32_t dy = -r; dy <= r; dy++)
        for (int32_t dx = -r; dx <= r; dx++)
            if (dx * dx + dy * dy <= r * r + r / 2) cv_pset(cx + dx, cy + dy, c);
}
static uint16_t blend(uint16_t a, uint16_t b, int32_t t)   /* RGB565: a .. b, t 0 .. 256 */
{
    t = clampi(t, 0, 256);
    int32_t ra = a >> 11, ga = (a >> 5) & 63, ba = a & 31, rb = b >> 11, gb = (b >> 5) & 63, bb = b & 31;
    return (uint16_t)(((ra + (rb - ra) * t / 256) << 11) | ((ga + (gb - ga) * t / 256) << 5) | (ba + (bb - ba) * t / 256));
}

/* --- values as words */
static void fmt_param(char *b, uint8_t id)
{
    uint8_t v = pat.v[id];
    if (id >= PR_ENV && id < PR_CRUSH) { if ((id - PR_ENV) % 4u == 2u) fmt(b, v, "%"); else fmt_ms(b, time_ms[v]); return; }
    switch (id) {
    case PR_ENG: put_str(b, eng_names[v % NENG]); return;
    case PR_EDIT: put_str(put_num(b, v, 0), v < 34u ? "% SOFT" : v > 66u ? "% HARD" : "%"); return;
    case PR_EDIT + 1: fmt_ms(b, time_ms[40u + v * 58u / 100u]); return;
    case PR_EDIT + 2: put_str(b, object_names[v % OBJECTS]); return;
    case PR_EDIT + 4: put_str(b, ratio_names[v % RATIOS]); return;
    case PR_EDIT + 6: fmt_ms(b, time_ms[20u + v * 78u / 100u]); return;
    case PR_EDIT + 8: put_str(b, v % WSTEP ? wave_between[v / WSTEP % (WAVES - 1)] : wave_names[v / WSTEP % WAVES]); return;
    case PR_EDIT + 3: case PR_EDIT + 7: case PR_EDIT + 11: case PR_CRUSH: case PR_ECHO: case PR_HALL: if (!v) put_str(b, "OFF"); else fmt(b, v, "%"); return;
    case PR_TIME: put_str(b, time_names[v % TIMES]); return;
    case PR_LFO_TGT: put_str(b, lfo_target_names[v % LFO_TARGETS]); return;
    case PR_LFO_SPEED: { uint32_t c = (lfo_mul() * 100u + 128u) >> 8; char *p = put_num(put_str(b, "X "), (int32_t)(c / 100u), 0); *p++ = '.'; *p++ = (char)('0' + c / 10u % 10u); *p++ = (char)('0' + c % 10u); *p = 0; return; }
    case PR_LFO_SHAPE: put_str(b, lfo_shape_names[v % LFO_SHAPES]); return;
    case PR_PATTERN: put_str(b, arp_names[v % ARP_PATTERNS]); return;
    case PR_RATE: put_str(b, rate_names[v % RATES]); return;
    case PR_RANGE: fmt(b, v, v == 1u ? " OCTAVE" : " OCTAVES"); return;
    case PR_GATE: if (v >= 100u) put_str(b, "TIED"); else fmt(b, v, "%"); return;
    default: fmt(b, v, "%"); return;
    }
}
static const char *param_label(uint8_t id)
{
    static const char *const ed[12] = {"HAMMER", "RING", "OBJECT", "PREPARE", "RATIO", "BRIGHT", "FALL", "BELL", "WAVE", "CUTOFF", "RESO", "SWEEP"};
    static const char *const en[4] = {"ATTACK", "DECAY", "SUSTAIN", "RELEASE"};
    static const char *const tail[] = {"CRUSH", "ECHO", "TIME", "HALL", "TARGET", "SPEED", "DEPTH", "SHAPE", "LFO",
                                       "PATTERN", "RATE", "RANGE", "GATE", "ARP"};
    if (id == PR_ENG) return "ENGINE";
    if (id >= PR_CRUSH) return tail[id - PR_CRUSH];
    if (id >= PR_ENV) return en[(id - PR_ENV) % 4u];
    return ed[id - PR_EDIT];
}
static void param_row(uint32_t knob, uint8_t id, uint16_t colour)
{
    char v[32];
    fmt_param(v, id);
    ui_row(knob, param_label(id), v, colour);
}

/* --- the SOUND LINE: the sound, the ARP, the SEQ, HOLD, the voices, the level */
static void draw_sound_line(void)
{
    char b[40], *q = put_str(b, factory[preset].name);
    if (preset_dirty) q = put_str(q, "*");
    char c[24], *r = c;
    *r = 0;
    if (pat.v[PR_ARP_ON]) r = put_str(r, "ARP ");
    if (rec_on) r = put_str(r, "REC "); else if (clk_run && seq.n) r = put_str(r, "SEQ ");
    if (hold_on) r = put_str(r, "HOLD ");
    if (r > c) r[-1] = 0;
    cv_begin(UI_WIDTH, 16, C_BG);
    int32_t dots = (int32_t)UI_WIDTH - 40 - (int32_t)NV * 6;
    for (uint32_t i = 0; i < NV; i++) cv_rect(dots + (int32_t)i * 6, 5, 4, 7, v_on_pub[i] ? C_AMBER : i < nv_now ? C_RULE : C_BG);
    int32_t room = dots - 4, wc = c[0] ? text_w(&UI_SMALL, c) : 0;
    int32_t x = 0;
    if (!wc || text_w(&UI_SMALL, b) + 8 + wc <= room) x = cv_text(0, 1, &UI_SMALL, b, C_INK, C_BG) + 8;
    if (wc) cv_text(x, 1, &UI_SMALL, c, C_AMBER, C_BG);
    int32_t w = 34, x0 = (int32_t)UI_WIDTH - w, lv = clampi(out_lev_pub * w / 20000, 0, w);
    cv_rect(x0, 6, w, 5, C_GRAPH);
    cv_rect(x0, 6, lv, 5, lim_pub < 30000 ? C_CORAL : C_INK_DIM);
    cv_rect(x0 + 14000 * w / 20000, 3, 1, 11, C_OFF);
    cv_blit(UI_LEFT, LINE_Y);
}

/* --- HOME */
static const uint8_t white_pc[7] = {0, 2, 4, 5, 7, 9, 11}, black_pc[5] = {1, 3, 6, 8, 10}, black_at[5] = {1, 2, 4, 5, 6};
static uint8_t playing[NKEY];                   /* the notes that sound now (sounding() collects them) */
static uint32_t sounding(void)                  /* -> a number that changes when they do */
{
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < NKEY; i++) playing[i] = 0;
    for (uint32_t i = 0; i < NV; i++) if (v_on_pub[i] && v_key_pub[i] < NKEY) playing[v_key_pub[i]] = 1;
    for (uint32_t i = 0; i < NKEY; i++) h = (h ^ playing[i]) * 16777619u;
    return h;
}
static uint8_t pulse(uint32_t lfo)              /* a note's LFO, as a light: on and off at its rate (four times a second at most) */
{
    uint32_t m = key_mhz(lfo);
    if (!m) return 1;
    if (m > 4000u) m = 4000u;
    return (uint8_t)((fm1_ms / 20u * m / 25000u) & 1u);
}
static void fmt_key(char b[4][12], const nkey_t *k)
{
    put_str(put_num(b[0], k->tune, 1), "c");
    if (!k->lfo) put_str(b[1], "OFF");
    else {
        uint32_t m = key_mhz(k->lfo);
        char *p = put_num(b[1], (int32_t)(m / 1000u), 0);
        *p++ = '.';
        *p++ = (char)('0' + m / 100u % 10u);
        if (m < 10000u) *p++ = (char)('0' + m / 10u % 10u);
        put_str(p, "Hz");
    }
    if (!k->pan) put_str(b[2], "MID"); else put_num(put_str(b[2], k->pan < 0 ? "L " : "R "), k->pan < 0 ? -k->pan * 2 : k->pan * 2, 0);
    put_num(b[3], k->tone, 1);
}
static const char *const key_labels[4] = {"TUNE", "LFO", "PAN", "TONE"};

/* the four settings of a note, one under the other in the order of the knobs, CX its middle, Y the top */
static void key_glyphs(const nkey_t *k, int32_t cx, int32_t y, uint16_t ink, uint16_t dim)
{
    int32_t c = y + 7;                          /* TUNE: over or under the line */
    cv_rect(cx - 8, c, 16, 1, dim);
    int32_t t = k->tune * 6;
    cv_rect(cx - 6, c - 1 - (t + (t < 0 ? -25 : 25)) / 50, 12, 3, ink);
    c += 16;                                    /* LFO: longer is faster, and it blinks at its rate */
    cv_rect(cx - 8, c - 3, 16, 7, dim);
    cv_rect(cx - 7, c - 2, 14, 5, k->lfo ? blend(dim, ink, 40) : C_BG);
    if (k->lfo) cv_rect(cx - 7, c - 2, 1 + k->lfo * 13 / 100, 5, pulse(k->lfo) ? ink : dim);
    c += 16;                                    /* PAN */
    cv_rect(cx - 8, c, 16, 1, dim);
    cv_rect(cx, c - 2, 1, 5, dim);
    cv_rect(cx - 2 + k->pan * 6 / 50, c - 2, 5, 5, ink);
    c += 16;                                    /* TONE: fuller is brighter */
    cv_rect(cx - 6, c - 5, 12, 11, dim);
    int32_t f = 1 + (k->tone + 50) * 8 / 100;
    cv_rect(cx - 5, c - 4, 10, 9 - f, blend(dim, ink, 40));
    cv_rect(cx - 5, c + 5 - f, 10, f, ink);
}
static void draw_home_values(void)
{
    char v[4][12];
    fmt_key(v, &map.k[sel_key]);
    cv_begin(UI_WIDTH, 25, C_BG);
    for (int32_t i = 0; i < 4; i++) {
        cv_text(i * 54, 0, &UI_SMALL, key_labels[i], C_OFF, C_BG);
        cv_text(i * 54, 12, &UI_SMALL, v[i], C_INK, C_BG);
    }
    cv_blit(UI_LEFT, 44);
}
static void draw_home_keys(void)                /* page 1: one octave */
{
    uint32_t oct = sel_key / 12u, base = oct * 12u;
    cv_begin(UI_WIDTH, 138, C_BG);
    for (uint32_t o = 0; o < 5u; o++) {         /* the five octaves: which one this is, and where something sounds */
        uint8_t p = 0;
        for (uint32_t i = 0; i < 12u; i++) p |= playing[o * 12u + i];
        cv_rect((int32_t)o * 42 + 1, 0, 40, 3, p ? C_AMBER : o == oct ? C_INK : C_RULE);
    }
    for (uint32_t pass = 0; pass < 2u; pass++)
        for (uint32_t i = 0; i < (pass ? 5u : 7u); i++) {
            uint32_t pc = pass ? black_pc[i] : white_pc[i], n = base + pc;
            int32_t x = pass ? black_at[i] * 30 - 11 : (int32_t)i * 30, w = pass ? 21 : 29, h = pass ? 66 : 131, y = 7;
            uint8_t in = (uint8_t)key_in(n), on = playing[n], sel = n == sel_key;
            uint16_t c = sel ? C_CORAL : on ? C_AMBER : pass ? (in ? C_BLACKKEY : C_BG) : in ? C_WHITEKEY : C_GRAPH;
            if (pass) cv_rect(x - 1, y - 1, w + 2, h + 2, C_BG);
            if (pass && !in && !on) cv_rect(x, y, w, h, C_RULE), cv_rect(x + 1, y, w - 2, h - 1, C_BG);
            else cv_rect(x, y, w, h, c);
            if (sel && on) cv_rect(x, y + h - 3, w, 3, C_AMBER);
            if (scale_root_pc() == pc) cv_rect(x + w / 2 - 3, y - 2, 7, 3, C_CORAL);
            if (!in) continue;
            uint8_t light = sel || on || !pass;
            key_glyphs(&map.k[n], x + w / 2 + (pass ? 0 : 0), pass ? y + 1 : y + 66, light ? C_BG : C_INK, light ? blend(c, C_BG, 110) : C_INK_DIM);
        }
    cv_blit(UI_LEFT, 71);
}
static void draw_home_all(void)                 /* page 2: all sixty, a strip for each knob */
{
    char v[4][12];
    fmt_key(v, &map.k[sel_key]);
    cv_begin(UI_WIDTH, 166, C_BG);
    for (int32_t j = 0; j < 4; j++) {
        int32_t y = j * 38, top = y + 13, h = 22, mid = top + h / 2;
        cv_text(3, y, &UI_SMALL, key_labels[j], C_OFF, C_BG);
        cv_text(207 - text_w(&UI_SMALL, v[j]), y, &UI_SMALL, v[j], C_CORAL, C_BG);
        for (uint32_t i = 0; i < NKEY; i++) {
            int32_t x = 3 + (int32_t)(i / 12u) * 42 + (int32_t)(i % 12u) * 3;
            const nkey_t *k = &map.k[i];
            uint8_t on = playing[i], sel = i == sel_key;
            uint16_t c = sel ? C_CORAL : on ? C_AMBER : key_in(i) ? C_WHITEKEY : C_RULE;
            if (on || sel) cv_rect(x, top - 1, 3, h + 2, on ? blend(C_BG, C_AMBER, 90) : C_RULE);   /* (a note that sounds: a column of light) */
            else if (j != 1) cv_rect(x, mid, 3, 1, C_RULE);
            if (j == 1) { int32_t f = k->lfo ? 2 + k->lfo * (h - 2) / 100 : 1; cv_rect(x, top + h - f, 2, f, c); }
            else {
                int32_t z = j == 0 ? k->tune : j == 2 ? k->pan : k->tone, q = mid - z * (h / 2 - 1) / 50;
                if (j == 3) cv_rect(x, q < mid ? q : mid, 2, (q < mid ? mid - q : q - mid) + 1, c); else cv_rect(x, q - 1, 3, 3, c);
            }
        }
    }
    cv_rect(2 + (int32_t)(sel_key / 12u) * 42 + (int32_t)(sel_key % 12u) * 3, 149, 5, 3, C_CORAL);   /* the note the knobs turn */
    for (uint32_t o = 0; o < 5u; o++) {
        char b[4];
        put_num(b, (int32_t)o + 1, 0);
        cv_text(3 + (int32_t)o * 42 + 14, 153, &UI_SMALL, b, o == sel_key / 12u ? C_CORAL : C_OFF, C_BG);
    }
    cv_blit(UI_LEFT, 43);
}

/* --- ARP: the last notes, and where the keyboard sounds */
static void draw_arp_pic(void)
{
    cv_begin(UI_WIDTH, PIC_H, C_BG);
    for (uint32_t i = 0; i < NKEY; i++) {       /* a small keyboard of five octaves, lit where it plays */
        static const uint8_t bk[12] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
        int32_t x = 3 + (int32_t)(i / 12u) * 42 + (int32_t)(i % 12u) * 3, t = map.k[i].tune * 14 / 50, y = 26 - t;
        uint16_t c = playing[i] ? C_AMBER : key_in(i) ? (bk[i % 12u] ? C_OFF : C_WHITEKEY) : C_RULE;
        if (playing[i]) cv_rect(x, 6, 3, 52, blend(C_BG, C_AMBER, 90));
        cv_rect(x, y, 3, 3, c);
        cv_rect(x, 46, 2, bk[i % 12u] ? 7 : 12, c);
    }
    cv_blit(UI_LEFT, PIC_Y);
}

/* --- EDIT: a picture of the engine */
static void draw_edit_pic(void)
{
    cv_begin(UI_WIDTH, PIC_H, C_BG);
    int32_t W = (int32_t)UI_WIDTH, mid = 32, prev = mid;
    const uint8_t *k = &pat.v[PR_EDIT + 4u * ENG];
    uint16_t c = C_INK, dim = C_RULE;
    if (ENG == EN_PIANO) {                      /* two strings, the hammer, and what is on them */
        int32_t a = 3 + k[1] * 13 / 100;
        for (int32_t x = 0; x < W; x++) {
            int32_t y = sinq((uint32_t)x * 20452225u) * a >> 15;
            cv_pset(x, 24 + y, dim); cv_pset(x, 24 - y, dim); cv_pset(x, 36 + y, dim); cv_pset(x, 36 - y, dim);
        }
        cv_rect(0, 24, W, 1, c);
        cv_rect(0, 36, W, 1, c);
        int32_t r = 9 - k[0] * 5 / 100;         /* (a hard hammer is small) */
        cv_rect(27, 46, 2, 18, C_OFF);
        cv_disc(28, 46, r, C_AMBER);
        static const uint8_t mixed[4] = {OB_FELT, OB_SCREW, OB_RUBBER, OB_COIN};
        uint32_t many = k[2] == OB_MIXED ? 4u : 1u;
        for (uint32_t i = 0; i < many && k[2] != OB_NONE && k[3]; i++) {
            uint32_t ob = many > 1u ? mixed[i] : k[2];
            int32_t x = many > 1u ? 68 + (int32_t)i * 36 : 122, s = 3 + k[3] * 5 / 100;
            uint16_t oc = blend(C_BG, C_CORAL, 90 + k[3] * 166 / 100);
            if (ob == OB_FELT) for (int32_t j = -s - 2; j <= s + 2; j++) cv_rect(x + j * 2, 18 + ((j * 7) & 3), 1, 24, oc);
            if (ob == OB_RUBBER) cv_rect(x - s, 20, 2 * s, 21, oc);
            if (ob == OB_SCREW) { cv_rect(x - 1, 10, 3, 42, oc); cv_rect(x - s, 8, 2 * s + 1, 4, oc); for (int32_t j = 0; j < 7; j++) cv_rect(x - 3, 16 + j * 5, 7, 1, oc); }
            if (ob == OB_COIN) { cv_disc(x, 30, s + 5, oc); cv_disc(x, 30, s + 2, C_BG); cv_disc(x, 30, s, oc); }
        }
    } else if (ENG == EN_FM) {                  /* two rounds of the wave */
        int32_t br = k[1] * 5;
        for (int32_t x = 0; x < W; x++) {
            uint32_t ph = (uint32_t)x * 40904450u, pm = (uint32_t)(((uint64_t)ph * ratio_q8[k[0] % RATIOS]) >> 8);
            int32_t y = sinq(ph + (uint32_t)(sinq(pm) * br) * 100u) * 24 >> 15, z = sinq(ph + (uint32_t)(sinq(ph * 14u) * k[3]) * 60u) * 24 >> 15;
            if (k[3]) cv_pset(x, mid - z, C_AMBER);
            y = mid - y;
            if (x) cv_line(x - 1, prev, x, y, c);
            prev = y;
        }
    } else {                                    /* the wave on the left, the filter on the right */
        int32_t m[4];
        wave_at(WPOS(k[0]), m);
        for (int32_t x = 0; x < 88; x++) {
            int32_t p = x * 256 / 44, v = p & 255, u = (p >> 1) & 255, q = (v + 64) & 255;
            int32_t y = ((((q < 128 ? q : 255 - q) * 2 - 128) * m[0] >> 13) / 3 + ((127 - v) * m[1] >> 15) + ((v < 128 ? 240 : -240) * m[2] >> 15) + ((u < 128 ? 240 : -240) * m[3] >> 15));
            y = mid - y * 22 / 128;
            if (x) cv_line(x - 1, prev, x, y, c);
            prev = y;
        }
        int32_t fx = 112 + k[1] * 80 / 100, base = PIC_H - 6;
        cv_rect(106, base, 104, 1, C_RULE);
        cv_rect(fx, 8, k[3] * (208 - fx) / 100, 1, C_AMBER);   /* SWEEP: where it comes from */
        for (int32_t x = 106; x < W; x++) {
            int32_t d = x - fx, y = d <= 0 ? 26 : 26 - d * 5 / 2, pk = k[2] * 24 / 100;
            y += pk * 20 / (20 + d * d);
            y = base - clampi(y, 1, 50);
            if (x > 106) cv_line(x - 1, prev, x, y, C_CORAL);
            prev = y;
        }
    }
    cv_blit(UI_LEFT, PIC_Y);
}

/* --- ENV: the envelope's shape */
static void draw_env_pic(void)
{
    cv_begin(UI_WIDTH, PIC_H, C_BG);
    const uint8_t *k = &pat.v[PR_ENV + 4u * ENG];
    uint16_t c = C_INK;
    int32_t W = (int32_t)UI_WIDTH, base = PIC_H - 4, top = 16, H = base - top;
    int32_t xa = 2 + k[0] * 50 / 100, xd = xa + 4 + k[1] * 50 / 100, xr = W - 6 - k[3] * 60 / 100;
    if (xr < xd + 12) xr = xd + 12;
    int32_t sy = base - k[2] * H / 100;
    cv_rect(0, base, W, 1, C_RULE);
    cv_line(0, base, xa, top, c);
    cv_line(xa, top, xd, sy, c);
    cv_line(xd, sy, xr, sy, c);
    cv_line(xr, sy, W - 1, base, c);
    cv_rect(xr, top, 1, base - top, C_RULE);
    const char *t = "LET GO";
    cv_text(xr - text_w(&UI_SMALL, t) - 3, 0, &UI_SMALL, t, C_OFF, C_BG);
    cv_blit(UI_LEFT, PIC_Y);
}

/* --- FX: the steps of CRUSH, the ECHO's repeats as far apart as TIME, the HALL falling away */
static void draw_fx_pic(void)
{
    cv_begin(UI_WIDTH, PIC_H, C_BG);
    int32_t top = 14, H = PIC_H - top - 2;
    static const char *const nm[3] = {"CRUSH", "ECHO", "HALL"};
    static const uint8_t at[3] = {0, 56, 158}, wd[3] = {49, 95, 52}, id[3] = {PR_CRUSH, PR_ECHO, PR_HALL};
    for (int32_t k = 0; k < 3; k++) {
        cv_text(at[k], 0, &UI_SMALL, nm[k], pat.v[id[k]] ? C_INK : C_INK_DIM, C_BG);
        cv_rect(at[k], top, wd[k], H, C_GRAPH);
    }
    int32_t hold = 1 + pat.v[PR_CRUSH] * 9 / 100, prev = 0, y = 0;
    for (int32_t x = 0; x < 43; x++) {
        if (x % hold == 0) y = top + H / 2 - ((sinq((uint32_t)x * 99882960u) * 17 >> 15) / hold * hold);
        if (x) cv_line(2 + x, prev, 3 + x, y, C_INK);
        prev = y;
    }
    int32_t gap = 6 + time_div[pat.v[PR_TIME] % TIMES] * 14 / 24, h = pat.v[PR_ECHO] ? H - 8 : 0;
    for (int32_t x = 61; x < 147 && h > 1; x += gap) { cv_rect(x, top + H - 3 - h, 3, h, x == 61 ? C_INK : C_AMBER); h = h * (30 + pat.v[PR_ECHO] * 50 / 100) / 100; }
    h = pat.v[PR_HALL] * (H - 6) / 100;
    for (int32_t i = 0; i < 10 && h > 0; i++) { cv_rect(161 + i * 5, top + H - 2 - h, 2, h, i ? C_AMBER : C_INK); h = h * 3 / 4; }
    cv_blit(UI_LEFT, PIC_Y);
}

/* --- LFO: its shape, and a dot for every note that sounds, each at its own speed */
static void draw_lfo_pic(void)
{
    cv_begin(UI_WIDTH, PIC_H, C_BG);
    uint8_t shp = pat.v[PR_LFO_SHAPE];
    int32_t mid = 22, depth = pat.v[PR_LFO_ON] ? pat.v[PR_LFO_DEPTH] : 0, prev = mid, amp = depth ? 4 + depth * 16 / 100 : 10;
    uint16_t c = depth ? C_INK : C_INK_DIM;
    for (uint32_t x = 0; x < UI_WIDTH; x++) {
        uint32_t ph = x * 40904450u;            /* (two rounds) */
        int32_t y = mid - lfo_value(ph, x / 105u, 11u, shp) * amp / 32768;
        if (x) cv_line((int32_t)x - 1, prev, (int32_t)x, y, c);
        prev = y;
    }
    for (uint32_t i = 0; i < NV; i++) {
        int32_t x = 13 + (int32_t)i * 26;
        cv_rect(x - 8, 53, 17, 1, C_RULE);
        if (v_on_pub[i]) cv_disc(x, 53 - v_lfo_pub[i] * (depth ? 7 : 0) / 32768, 3, C_AMBER);
    }
    cv_blit(UI_LEFT, PIC_Y);
}

/* --- GLO: the key, its scale on a keyboard */
static void draw_glo_pic(void)
{
    cv_begin(UI_WIDTH, PIC_H, C_BG);
    int32_t x = cv_text(0, 0, &UI_LARGE, pc_names[set.key % 12u], C_CORAL, C_BG);
    cv_text(x + 8, 4, &UI_SMALL, scales[scale_now.scale].name, C_INK, C_BG);
    const uint8_t *white = white_pc, *black = black_pc;
    int32_t ww = 14, y = 26, kh = 34;
    for (uint32_t o = 0; o < 2u; o++)
        for (uint32_t i = 0; i < 7u; i++) {
            int32_t kx = (int32_t)(o * 7u + i) * (ww + 1);
            uint8_t in = scale_contains(white[i]), root = white[i] == set.key % 12u;
            cv_rect(kx, y, ww, kh, root ? C_CORAL : in ? C_INK : C_INK_DIM);
        }
    for (uint32_t o = 0; o < 2u; o++)
        for (uint32_t i = 0; i < 5u; i++) {
            int32_t kx = (int32_t)(o * 7u + black_at[i]) * (ww + 1) - 5;
            uint8_t in = scale_contains(black[i]), root = black[i] == set.key % 12u;
            cv_rect(kx, y, 9, 20, C_BG);
            cv_rect(kx + 1, y, 7, 19, root ? C_CORAL : in ? C_AMBER : C_GRAPH);
        }
    cv_blit(UI_LEFT, PIC_Y);
}

/* --- SEQ: a box a step: its note, and a dot for every other note in it */
static void draw_seq_pic(void)
{
    cv_begin(UI_WIDTH, PIC_H, C_BG);
    if (!seq.n) {
        cv_text(0, 8, &UI_SMALL, rec_on ? "PLAY THE KEYS, STEP BY STEP" : "EMPTY. REC, THEN PLAY KEYS", rec_on ? C_AMBER : C_OFF, C_BG);
        cv_text(0, 26, &UI_SMALL, "SEL: A REST    HOLD SEQ: CLEAR", C_OFF, C_BG);
    }
    int32_t w = 24, h = 14;
    for (uint32_t i = 0; i < seq.n; i++) {
        int32_t x = (int32_t)(i % 8u) * (w + 2), y = (int32_t)(i / 8u) * (h + 2);
        uint8_t cur = (int32_t)i == seq_step_pub, on = seq.cnt[i];
        uint16_t bg = cur ? C_RULE : C_GRAPH, c = cur && on ? C_AMBER : on ? C_INK : C_INK_DIM;
        cv_rect(x, y, w, h, bg);
        char b[8];
        if (!on) put_str(b, "-"); else put_note(b, scale_step_note(note_step(seq.note[i][0]) + seq.shift));
        cv_text(x + 1, y, &UI_SMALL, b, c, bg);
        for (uint32_t k = 1; k < on; k++) cv_rect(x + w - 1 - (int32_t)k * 4, y + h - 2, 3, 2, c);
    }
    cv_blit(UI_LEFT, PIC_Y);
}
static void draw_seq_rows(void)
{
    char v[16];
    ui_row(0, "STEP", rate_names[seq.rate % RATES], C_INK);
    fmt(v, seq.n, seq.n == 1u ? " STEP" : " STEPS");
    ui_row(1, "STEPS", seq.n ? v : "EMPTY", C_INK);
    if (seq.shift) put_str(put_num(v, seq.shift, 1), " IN SCALE"); else put_str(v, "OFF");
    ui_row(2, "SHIFT", v, seq.shift ? C_AMBER : C_INK);
    if (seq.gate >= 100u) put_str(v, "TIED"); else fmt(v, seq.gate, "%");
    ui_row(3, "GATE", v, C_INK);
}

static void draw_glo_rows(void)
{
    char v[24];
    if (glo_page2) {
        if (set.ch) fmt(v, set.ch, "");
        ui_row(0, "MIDI CH", set.ch ? v : "OMNI", C_INK);
        put_str(put_num(v, set.concert, 1), " CENTS");
        ui_row(1, "CONCERT", set.concert ? v : "A = 440", set.concert ? C_AMBER : C_INK);
        fmt(v, (int32_t)load_pub, "%");
        ui_row(2, "LOAD", v, load_pub > 80u ? C_CORAL : C_INK);
        fmt(v, (int32_t)nv_now, "");
        ui_row(3, "VOICES", v, nv_now == NV ? C_INK : C_AMBER);
        return;
    }
    ui_row(0, "KEY", pc_names[set.key % 12u], C_CORAL);
    const char *sn = scales[scale_now.scale].name;
    uint32_t len = 0;
    while (sn[len]) len++;
    ui_row(1, len > 12u ? "" : "SCALE", sn, C_INK);
    fmt(v, (int32_t)bpm_now(), clk_ext() ? " MIDI" : " BPM");
    ui_row(2, "TEMPO", v, C_INK);
    if (set.width) fmt(v, set.width, "%"); else put_str(v, "MONO");
    ui_row(3, "WIDTH", v, C_INK);
}

/* --- SAVE: the eight slots (a small picture of each one's tuning), and MORPH between two */
static void draw_save_pic(void)
{
    cv_begin(UI_WIDTH, PIC_H, C_BG);
    for (uint32_t i = 0; i < SLOTS; i++) {
        int32_t x = (int32_t)i * 26 + 1;
        char b[3] = {(char)('1' + i), 0, 0};
        uint16_t c = i == slot_now ? C_CORAL : i == mo_to ? C_AMBER : slots.used[i] ? C_INK : C_INK_DIM;
        cv_text(x + 8, 0, &UI_SMALL, b, c, C_BG);
        cv_rect(x, 14, 24, 28, i == slot_now || i == mo_to ? c : C_RULE);
        cv_rect(x + 1, 15, 22, 26, C_BG);
        if (slots.used[i]) for (uint32_t k = 0; k < 20u; k++) cv_rect(x + 2 + (int32_t)k, 27 - slots.m[i].k[k * 3u].tune * 11 / 50, 1, 2, c);
    }
    int32_t w = (int32_t)UI_WIDTH - 12, at = (int32_t)((uint32_t)mo_pos * (uint32_t)w >> 16);
    cv_rect(6, 54, w, 1, C_RULE);
    cv_rect(6, 53, at, 3, C_AMBER);
    cv_rect(6 + mo_at * w / 100, 49, 1, 11, C_OFF);
    cv_disc(6 + at, 54, 4, blend(C_CORAL, C_AMBER, mo_pos >> 8));
    cv_blit(UI_LEFT, PIC_Y);
}
static void draw_save_rows(void)
{
    char v[24];
    put_str(put_num(v, slot_now + 1, 0), slots.used[slot_now] ? "" : " EMPTY");
    ui_row(0, "SLOT", v, C_CORAL);
    put_str(put_num(v, mo_to + 1, 0), slots.used[mo_to] ? "" : " EMPTY");
    ui_row(1, "MORPH TO", v, C_AMBER);
    fmt(v, mo_at, "%");
    ui_row(2, "MORPH", v, C_INK);
    if (mo_time) fmt_ms(v, mo_ms()); else put_str(v, "BY HAND");
    ui_row(3, "TIME", v, C_INK);
}

/* ------------------------------------------------------------------------------------- knobs and keys */
static int32_t step_clamp(int32_t v, int32_t d, int32_t lo, int32_t hi)
{
    v += d;
    return v < lo ? lo : v > hi ? hi : v;
}
static void param_turn(uint8_t id, int32_t d)
{
    if (!d || id >= NPARAM) return;
    pdef_t p = pdef(id);
    uint8_t was = pat.v[id];
    pat.v[id] = (uint8_t)step_clamp(was, d * p.step, p.lo, p.hi);
    if (id == PR_LFO_DEPTH && d > 0) pat.v[PR_LFO_ON] = 1;
    if (pat.v[id] != was) preset_dirty = 1;
}
static int8_t knob_param(uint8_t page, uint32_t k)   /* the setting a knob turns on a page (-1: not a sound's) */
{
    switch (page) {
    case P_FX: return (int8_t)(PR_CRUSH + k);
    case P_EDIT: return (int8_t)(PR_EDIT + 4u * ENG + k);
    case P_ENV: return (int8_t)(PR_ENV + 4u * ENG + k);
    case P_LFO: return (int8_t)(PR_LFO_TGT + k);
    case P_ARP: return (int8_t)(PR_PATTERN + k);
    default: return -1;
    }
}
static uint32_t key_ix[27];                     /* the notes under the keys held (their settings, + 1; 0: not held) */
static void key_turn(nkey_t *q, uint32_t k, int32_t d)
{
    if (k == 0) q->tune = (int8_t)step_clamp(q->tune, d, -50, 50);
    if (k == 1) q->lfo = (uint8_t)step_clamp(q->lfo, d * 2, 0, 100);
    if (k == 2) q->pan = (int8_t)step_clamp(q->pan, d * 2, -50, 50);
    if (k == 3) q->tone = (int8_t)step_clamp(q->tone, d * 2, -50, 50);
}
static void home_turn(uint32_t k, int32_t d)    /* the note chosen; several keys held: all of them, each from where it is */
{
    uint8_t did[NKEY] = {0};
    uint32_t n = 0;
    for (uint32_t i = 0; i < 27u; i++) if (key_ix[i] && !did[key_ix[i] - 1u]) { did[key_ix[i] - 1u] = 1; n++; }
    if (n < 2u) { key_turn(&map.k[sel_key], k, d); return; }
    for (uint32_t i = 0; i < NKEY; i++) if (did[i]) key_turn(&map.k[i], k, d);
}
static void edit_page(uint8_t page, const int32_t s[4])
{
    for (uint32_t k = 0; k < 4u; k++) {
        if (!s[k]) continue;
        int8_t id = knob_param(page, k);
        if (id >= 0) { param_turn((uint8_t)id, s[k]); continue; }
        if (page == P_HOME) { home_turn(k, s[k]); continue; }
        if (page == P_SEQ) {
            if (k == 0) seq.rate = (uint8_t)step_clamp(seq.rate, s[k], 0, RATES - 1);
            if (k == 1) seq.n = (uint8_t)step_clamp(seq.n, s[k], seq.n ? 1 : 0, seq.n);   /* (it only trims) */
            if (k == 2) seq.shift = (int8_t)step_clamp(seq.shift, s[k], -24, 24);
            if (k == 3) seq.gate = (uint8_t)step_clamp(seq.gate, s[k] * 5, 10, 100);
            continue;
        }
        if (page == P_SAVE) {
            if (k == 0) { slot_now = (uint8_t)step_clamp(slot_now, s[k], 0, SLOTS - 1); morph_rest(); }
            if (k == 1) { mo_to = (uint8_t)step_clamp(mo_to, s[k], 0, SLOTS - 1); if (mo_pos) morph_rest(); }
            if (k == 2) {
                if (!slots.used[slot_now] || !slots.used[mo_to]) say("MORPH NEEDS TWO FULL SLOTS");
                else {
                    if (!mo_pos && !mo_at) map_keep();
                    mo_at = (uint8_t)step_clamp(mo_at, s[k] * 2, 0, 100);
                }
            }
            if (k == 3) mo_time = (uint8_t)step_clamp(mo_time, s[k] * 4, 0, 100);
            continue;
        }
        if (glo_page2) {
            if (k == 0) { set.ch = (uint8_t)step_clamp(set.ch, s[k], 0, 16); midi_ch = set.ch; }
            if (k == 1) { set.concert = (int8_t)step_clamp(set.concert, s[k], -50, 50); scale_apply(); }
        } else {
            if (k == 0) set.key = (uint8_t)((set.key + 120 + s[k]) % 12);
            if (k == 1) set.scale = (uint8_t)(((int32_t)set.scale + (int32_t)SCALE_COUNT * 4 + s[k]) % (int32_t)SCALE_COUNT);
            if (k == 2) { set.tempo = (uint8_t)step_clamp(set.tempo, s[k], 40, 240); clk_tempo = set.tempo; }
            if (k == 3) set.width = (uint8_t)step_clamp(set.width, s[k] * 5, 0, 100);
            if (k < 2u) { scale_apply(); sel_settle(); }
        }
    }
}
static uint8_t button_page(uint32_t button)
{
    switch (button) {
    case BTN_HOME: return P_HOME;
    case BTN_FX: return P_FX;
    case BTN_EDIT: return P_EDIT;
    case BTN_ENV: return P_ENV;
    case BTN_LFO: return P_LFO;
    case BTN_ARP: return P_ARP;
    case BTN_SEQ: return P_SEQ;
    case BTN_GLO: return P_GLO;
    case BTN_SAVE: return P_SAVE;
    default: return 0xFF;
    }
}
static const char *page_title(uint8_t page)
{
    static const char *const ed[NENG] = {"EDIT  PIANO", "EDIT  FM", "EDIT  ANALOG"};
    static const char *const en[NENG] = {"ENV  PIANO", "ENV  FM", "ENV  ANALOG"};
    switch (page) {
    case P_FX: return "FX";
    case P_EDIT: return ed[ENG];
    case P_ENV: return en[ENG];
    case P_LFO: return pat.v[PR_LFO_ON] ? "LFO  ON" : "LFO  OFF";
    case P_ARP: return pat.v[PR_ARP_ON] ? "ARP  ON" : "ARP  OFF";
    case P_SEQ: return rec_on ? "SEQ  REC" : clk_run ? "SEQ  PLAY" : "SEQ";
    case P_SAVE: return "SAVE";
    default: return glo_page2 ? "GLO  2" : "GLO";
    }
}
static void draw_footer(uint8_t page)
{
    switch (page) {
    case P_HOME: ui_footer(hold_on ? "SEL: LET GO    HOME: PAGE" : "HOME: PAGE   HELD: CHANCE", hold_on ? C_AMBER : C_OFF); break;
    case P_FX: ui_footer("ON EVERYTHING TOGETHER", C_OFF); break;
    case P_EDIT: ui_footer("SELECT: WHICH  HOLD EDIT: DICE", C_OFF); break;
    case P_ENV: ui_footer("SELECT: WHICH ENGINE", C_OFF); break;
    case P_LFO: {                               /* (a target that this engine does not have) */
        uint8_t t = pat.v[PR_LFO_TGT];
        if (t == LT_RATIO && ENG != EN_FM) ui_footer("RATIO: ONLY WITH FM", C_AMBER);
        else if ((t == LT_CUTOFF || t == LT_WAVE) && ENG != EN_ANALOG) ui_footer(t == LT_WAVE ? "WAVE: ONLY WITH ANALOG" : "CUTOFF: ONLY WITH ANALOG", C_AMBER);
        else ui_footer("EACH NOTE'S RATE: ON HOME", C_OFF);
        break;
    }
    case P_ARP: ui_footer("ARP: ON / OFF", C_OFF); break;
    case P_SEQ: ui_footer(rec_on ? "REC: DONE   SEL: A REST" : seq.n ? "PLAY: PLAY IT   REC: AGAIN" : "REC: RECORD STEPS", rec_on ? C_AMBER : C_OFF); break;
    case P_SAVE: ui_footer("SAVE: KEEP IT   HELD: LOAD", C_OFF); break;
    default: ui_footer(glo_page2 ? "GLO: KEY AND SCALE" : "KEYS: THE KEY  GLO: PAGE 2", C_OFF); break;
    }
}

#define MIX(v) (h = (h ^ (uint32_t)(v)) * 16777619u)
static uint32_t map_state(void)
{
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < NKEY; i++) { MIX(map.k[i].tune); MIX(map.k[i].lfo); MIX(map.k[i].pan); MIX(map.k[i].tone); }
    return h;
}
static uint32_t page_state(uint8_t page)
{
    uint32_t h = 2166136261u;
    MIX(set.key); MIX(set.scale); MIX(set.concert);
    for (uint32_t i = 0; i < NPARAM; i++) MIX(pat.v[i]);
    switch (page) {
    case P_HOME:
        MIX(map_state()); MIX(sounding()); MIX(sel_key); MIX(home_page2);
        if (!home_page2) for (uint32_t i = 0; i < 12u; i++) MIX(pulse(map.k[sel_key / 12u * 12u + i].lfo));
        break;
    case P_ARP: MIX(sounding()); MIX(map_state()); break;
    case P_LFO: MIX(sounding()); for (uint32_t i = 0; i < NV; i++) MIX(v_on_pub[i] ? 1 + (v_lfo_pub[i] >> 12) : 0); break;
    case P_SEQ: MIX(seq.n); MIX(seq.shift); MIX(seq_step_pub); MIX(rec_on); for (uint32_t i = 0; i < seq.n; i++) { MIX(seq.cnt[i]); MIX(seq.note[i][0]); } break;
    case P_SAVE: MIX(slot_now); MIX(mo_to); MIX(mo_at); MIX(mo_pos >> 8); for (uint32_t i = 0; i < SLOTS; i++) MIX(slots.used[i]); MIX(slots.m[slot_now].k[33].tune); break;
    default: break;
    }
    return h;
}
static uint32_t row_state(uint8_t page)
{
    uint32_t h = 2166136261u;
    MIX(glo_page2); MIX(set.key); MIX(set.concert);
    for (uint32_t i = 0; i < NPARAM; i++) MIX(pat.v[i]);
    if (page == P_HOME) { MIX(sel_key); MIX(map.k[sel_key].tune); MIX(map.k[sel_key].lfo); MIX(map.k[sel_key].pan); MIX(map.k[sel_key].tone); }
    if (page == P_GLO) { MIX(set.scale); MIX(set.width); MIX(set.ch); MIX(bpm_now()); MIX(clk_ext()); if (glo_page2) { MIX(load_pub); MIX(nv_now); } }
    if (page == P_SEQ) { MIX(seq.rate); MIX(seq.n); MIX(seq.shift); MIX(seq.gate); }
    if (page == P_SAVE) { MIX(slot_now); MIX(mo_to); MIX(mo_at); MIX(mo_time); MIX(slots.used[slot_now]); MIX(slots.used[mo_to]); }
    return h;
}
#undef MIX

static void draw_page(uint8_t page, uint8_t whole)
{
    int8_t base = knob_param(page, 0);
    switch (page) {
    case P_HOME: if (home_page2) draw_home_all(); else { draw_home_keys(); if (whole) draw_home_values(); } return;
    case P_FX: draw_fx_pic(); break;
    case P_EDIT: draw_edit_pic(); break;
    case P_ENV: draw_env_pic(); break;
    case P_LFO: draw_lfo_pic(); break;
    case P_ARP: draw_arp_pic(); break;
    case P_SEQ: draw_seq_pic(); if (whole) draw_seq_rows(); return;
    case P_SAVE: draw_save_pic(); if (whole) draw_save_rows(); return;
    default: draw_glo_pic(); if (whole) draw_glo_rows(); return;
    }
    if (!whole || base < 0) return;
    for (uint32_t k = 0; k < 4u; k++) param_row(k, (uint8_t)(base + (int8_t)k), C_INK);
}

/* EDIT held: this engine's four knobs, somewhere new */
static void dice(void)
{
    static uint32_t r = 0x6C8E9CF5u;
    r ^= fm1_ms * 2654435761u;
    for (uint32_t k = 0; k < 4u; k++) {
        uint32_t id = PR_EDIT + 4u * ENG + k;
        pdef_t p = pdef(id);
        rnd_next(&r);
        pat.v[id] = (uint8_t)(p.lo + rnd_next(&r) % ((uint32_t)(p.hi - p.lo) / p.step + 1u) * p.step);
    }
    preset_dirty = 1;
}

static uint32_t idle_ok;
static void app_idle(void) { if (idle_ok) midi_poll(1); }

/* ----------------------------------------------------------------------------------------------- the loop */
#define NBTN 18u
static void app_main(void)
{
    uint32_t held_since[NBTN] = {0}, was_on_page = 0, long_done = 0;
    uint8_t page = P_HOME, drawn_page = 0xFF, drawn_home = 0, sure = 0;
    uint32_t prev_keys = 0, drawn_state = 0, drawn_rows = 0, drawn_footer = ~0u, title_state = ~0u, drawn_line = ~0u, sure_at = 0;
    uint8_t key_note[27] = {0};                 /* (the note each key started: OCT may move while it is down) */
    static char msg[48];
#if !BOARD_SMK37
    uint8_t battery_drawn = UINT8_MAX;
#endif

    if (settings_load(&set, sizeof set) || set.ver != SET_VER) {
        set.ver = SET_VER; set.ch = 0; set.key = 0; set.scale = 2; set.octave = 0; set.concert = 0; set.tempo = 100; set.width = 100;
    }
    if (set.tempo < 40u || set.tempo > 240u) set.tempo = 100;
    clk_tempo = set.tempo;
    if (set.ch > 16u) set.ch = 0;
    if (set.key > 11u) set.key = 0;
    if (set.scale >= SCALE_COUNT) set.scale = 2;
    if (set.octave < -2 || set.octave > 2) set.octave = 0;
    if (set.concert < -50 || set.concert > 50) set.concert = 0;
    if (set.width > 100u) set.width = 100;
    midi_ch = set.ch;
    store_load();
    scale_apply();
    sel_key = (uint8_t)((set.octave + 2) * 12 + 9);
    sel_settle();
    sound_publish();

    draw_boot_logo();
    uint32_t boot_started = fm1_ms;
    for (;;) {
        if (mirror_poll()) drawn_page = 0xFF;
        if (backup_poll()) { platform_poll(); continue; }
        platform_poll();
        clock_poll();
        uint32_t now = fm1_ms, rel;
        uint32_t b = fm1_input_edges(&rel);
        uint32_t held_b = fm1_in.buttons;
        morph_poll(now);

        /* ---- buttons: pages on press; holds; taps on release */
        for (uint32_t i = 0; i < NBTN; i++) {
            uint32_t bit = 1u << i;
            if (b & bit) {
                held_since[i] = now;
                long_done &= ~bit;
                uint8_t to = button_page(i);
                if (to != 0xFF) {
                    if (page == to) was_on_page |= bit; else was_on_page &= ~bit;
                    page = to;
                }
                /* HOME held and OCT-: what was there before (again: and back) */
                if (i == BTN_OCT_DOWN && (held_b & 1u << BTN_HOME)) {
                    long_done |= bit | 1u << BTN_HOME;
                    morph_rest();
                    say(map_undo_swap() ? "BACK TO WHAT IT WAS" : "NOTHING TO UNDO");
                }
            }
            uint8_t there = (was_on_page & bit) != 0;
            if ((held_b & bit) && !(long_done & bit) && now - held_since[i] >= (i == BTN_EDIT ? PUSH_MS + 50u : LONG_MS)) {
                uint32_t oct = sel_key / 12u;
                char *p;
                if (i == BTN_HOME && there) {   /* chance: this octave, or all five */
                    long_done |= bit;
                    morph_rest();
                    map_chance(home_page2 ? 0 : oct * 12u, home_page2 ? NKEY : 12u);
                    p = put_str(msg, home_page2 ? "CHANCE: ALL OCTAVES" : "CHANCE: OCTAVE ");
                    if (!home_page2) put_num(p, (int32_t)oct + 1, 0);
                    say(msg);
                }
                if (i == BTN_OCT_UP && page == P_HOME) {   /* COPY */
                    long_done |= bit;
                    morph_rest();
                    map_copy(oct);
                    put_str(put_num(put_str(msg, "OCTAVE "), (int32_t)oct + 1, 0), " COPIED TO ALL");
                    say(msg);
                }
                if (i == BTN_OCT_DOWN && page == P_HOME) {   /* back to normal */
                    long_done |= bit;
                    morph_rest();
                    map_flat(home_page2 ? 0 : oct * 12u, home_page2 ? NKEY : 12u);
                    p = put_str(msg, home_page2 ? "ALL OCTAVES" : "OCTAVE ");
                    if (!home_page2) p = put_num(p, (int32_t)oct + 1, 0);
                    put_str(p, " BACK TO NORMAL");
                    say(msg);
                }
                if (i == BTN_SEQ && there) { long_done |= bit; seq.n = 0; rec_on = 0; say("SEQ CLEARED"); }
                if (i == BTN_EDIT && there) { long_done |= bit; dice(); say("DICE: A NEW SOUND"); }
                if (i == BTN_SAVE && there) {   /* load SLOT */
                    long_done |= bit;
                    if (slots.used[slot_now]) {
                        map_keep();
                        map = slots.m[slot_now];
                        morph_rest();
                        put_str(put_num(put_str(msg, "SLOT "), slot_now + 1, 0), " LOADED");
                        say(msg);
                    } else say("THIS SLOT IS EMPTY");
                }
            }
            if (rel & bit) {
                if (long_done & bit) { long_done &= ~bit; continue; }
                if ((i == BTN_OCT_DOWN || i == BTN_OCT_UP)) {   /* (on release: held, they do something else on HOME) */
                    int32_t d = i == BTN_OCT_UP ? 1 : -1, was = set.octave;
                    set.octave = (int8_t)step_clamp(was, d, -2, 2);
                    int32_t o = (int32_t)(sel_key / 12u);
                    sel_key = (uint8_t)(sel_key + 12 * (step_clamp(o, d, 0, 4) - o));   /* (the screen goes along) */
                    if (set.octave == was) sel_key = (uint8_t)((set.octave + 2) * 12 + sel_key % 12u);
                    sel_settle();
                    put_num(put_str(msg, "OCTAVE "), set.octave + 3, 0);
                    say(msg);
                }
                if (i == BTN_HOME && there) home_page2 = !home_page2;
                if (i == BTN_GLO && there) glo_page2 = !glo_page2;
                if (i == BTN_LFO && there) { pat.v[PR_LFO_ON] = !pat.v[PR_LFO_ON]; preset_dirty = 1; say(pat.v[PR_LFO_ON] ? "LFO ON" : "LFO OFF"); }
                if (i == BTN_ARP && there) { pat.v[PR_ARP_ON] = !pat.v[PR_ARP_ON]; preset_dirty = 1; say(pat.v[PR_ARP_ON] ? "ARP ON: HOLD SOME KEYS" : "ARP OFF"); }
                if (i == BTN_PLAY) {
                    clock_toggle();
                    if (!seq.n) say("NO SEQ: REC IT ON SEQ");
                }
                if (i == BTN_REC) {
                    rec_on = !rec_on;
                    rec_fresh = rec_on;
                    if (rec_on) page = P_SEQ;
                    rec_open = 0;
                    say(rec_on ? "REC: PLAY NOTES OR CHORDS" : "RECORDED");
                }
                if (i == BTN_SEL) {
                    if (rec_on) { seq_rest(); say("A REST"); }
                    else hold_set(!hold_on);
                }
                if (i == BTN_SAVE && there) {   /* keep it. A slot with something in it: once more, to be sure */
                    if (slots.used[slot_now] && !(sure == slot_now + 1u && now - sure_at < 3000u)) {
                        sure = (uint8_t)(slot_now + 1u);
                        sure_at = now;
                        put_str(put_num(put_str(msg, "SLOT "), slot_now + 1, 0), " IS FULL: SAVE AGAIN");
                    } else {
                        sure = 0;
                        if (store_save()) put_str(msg, "COULD NOT SAVE");
                        else put_num(put_str(msg, "SAVED IN SLOT "), slot_now + 1, 0);
                    }
                    say(msg);
                }
            }
        }

        /* ---- encoders: SELECT: the engine; ALGORITHM: the note; PRESETS */
        int32_t e = fm1_enc_take(ENC_SELECT);
        if (e) {
            pat.v[PR_ENG] = (uint8_t)(((int32_t)ENG + 60 + e) % (int32_t)NENG);
            preset_dirty = 1;
            put_str(put_str(msg, "ENGINE: "), eng_names[ENG]);
            say(msg);
        }
        e = fm1_enc_take(ENC_ALGORITHM);
        for (int32_t d = e > 0 ? 1 : -1; e; e -= d) {
            int32_t i = sel_key + d;
            while (i >= 0 && i < (int32_t)NKEY && !key_in((uint32_t)i)) i += d;
            if (i < 0 || i >= (int32_t)NKEY) { e = d; continue; }
            sel_key = (uint8_t)i;
            if (page != P_HOME) { put_key(put_str(msg, "HOME: NOTE "), sel_key); say(msg); }
        }
        e = fm1_enc_take(ENC_PRESETS);
        if (e) {
            preset_load((uint8_t)((preset + 90 + e) % (int32_t)FACTORY));
            say(factory[preset].name);
        }
        int32_t steps[4];
        for (uint32_t k = 0; k < 4; k++) steps[k] = fm1_enc_take(ENC_KNOB1 + k);
        if (steps[0] || steps[1] || steps[2] || steps[3]) edit_page(page, steps);

        /* ---- the keys */
        uint32_t keys = fm1_in.notes, down = keys & ~prev_keys, up = prev_keys & ~keys;
        prev_keys = keys;
        if (!keys) rec_open = 0;
        for (uint32_t k = 0; k < 27u; k++) {
            int32_t note = lowest_note() + (int32_t)k;
            if ((up >> k & 1u) && key_note[k]) { play(0, key_note[k]); key_note[k] = 0; }
            if (up >> k & 1u) key_ix[k] = 0;
            if (down >> k & 1u) {
                if (page == P_GLO) {
                    glo_key((uint8_t)note);
                    put_str(put_str(msg, "KEY "), pc_names[set.key % 12u]);
                    say(msg);
                } else {
                    key_note[k] = (uint8_t)note;
                    sel_key = (uint8_t)step_key(note_step(note));   /* the knobs are its now */
                    key_ix[k] = sel_key + 1u;
                    play(1, (uint8_t)note);
                    if (rec_on) seq_record((uint8_t)note);
                }
            }
        }

        midi_poll(0);
        sound_publish();
        if (message && now - message_at > 1500u) message = 0;

        /* ---- LEDs: the keys held lit, and what the ARP and the SEQ play; the scale's notes glow. SEL glows with HOLD */
        sounding();
        for (uint32_t k = 0; k < 27u; k++) {
            int32_t n = lowest_note() + (int32_t)k;
            fm1_led_key(KEY_LED(k), (keys >> k & 1u) || (n >= KEY0 && n < KEY0 + (int32_t)NKEY && playing[n - KEY0]));
            fm1_led_key_glow(KEY_LED(k), scale_contains((uint8_t)n));
        }
        fm1_led_key(BTN_FX, page == P_FX);
        fm1_led_key(BTN_SEL, hold_on != 0);
        fm1_led_key(BTN_OCT_UP, set.octave > 0);
        fm1_led_key(BTN_OCT_DOWN, set.octave < 0);
        fm1_led_key(BTN_HOME, page == P_HOME);
        fm1_led_key(BTN_EDIT, page == P_EDIT);
        fm1_led_key(BTN_ENV, page == P_ENV);
        fm1_led_key(BTN_LFO, page == P_LFO);
        fm1_led_key_glow(BTN_LFO, pat.v[PR_LFO_ON] && pat.v[PR_LFO_DEPTH]);
        fm1_led_key(BTN_GLO, page == P_GLO);
        fm1_led_key(BTN_SAVE, page == P_SAVE);
        fm1_led_key(BTN_ARP, page == P_ARP);
        fm1_led_key_glow(BTN_ARP, pat.v[PR_ARP_ON]);
        fm1_led_key(BTN_SEQ, page == P_SEQ);
        fm1_led_key_glow(BTN_SEQ, seq.n != 0);
        fm1_led_key(BTN_PLAY, clk_run);
        fm1_led_key(BTN_REC, rec_on && (now / 300u & 1u));

        /* ---- the screen */
        if (drawn_page == 0xFF && now - boot_started < BOOT_LOGO_MS && !b && !keys) continue;
        idle_ok = 1;
        uint8_t whole = page != drawn_page || (page == P_HOME && home_page2 != drawn_home);
        if (whole) {
            lcd_fill(0, 0, 240, 240, C_BG);
            ui_divider(40, C_RULE);
            ui_divider(211, C_RULE);
            drawn_page = page;
            drawn_home = home_page2;
            drawn_footer = drawn_line = title_state = ~0u;
#if !BOARD_SMK37
            battery_drawn = UINT8_MAX - 1u;
#endif
        }
        uint32_t ts = 2166136261u;
        if (page == P_HOME) ts = 1u << 16 | (uint32_t)sel_key << 24 | (uint32_t)set.key << 8 | set.scale;
        else { for (const char *c = page_title(page); *c; c++) ts = (ts ^ (uint8_t)*c) * 16777619u; ts ^= (uint32_t)page << 24; }
        if (ts != title_state) {
            lcd_fill(UI_LEFT, 10, UI_WIDTH - UI_BATTERY_WIDTH - 4u, 26, C_BG);
            if (page == P_HOME) {               /* the note the knobs turn, and the scale */
                char t[8], sc[32];
                put_key(t, sel_key);
                put_str(put_str(put_str(sc, pc_names[set.key % 12u]), " "), scales[scale_now.scale].name);
                cv_begin(UI_WIDTH - UI_BATTERY_WIDTH - 8u, UI_LARGE.h, C_BG);
                cv_text(0, 0, &UI_LARGE, t, C_CORAL, C_BG);
                cv_text((int32_t)cv_w - text_w(&UI_SMALL, sc), 4, &UI_SMALL, sc, C_OFF, C_BG);
                cv_blit(UI_LEFT, 13);
            } else ui_text(UI_LEFT, 13, UI_WIDTH - UI_BATTERY_WIDTH - 8u, &UI_LARGE, page_title(page), C_INK, 0);
            title_state = ts;
        }
        uint32_t vs = 2166136261u;
        for (uint32_t i = 0; i < NV; i++) vs = (vs ^ v_on_pub[i]) * 16777619u;
        uint32_t ls = vs ^ (uint32_t)(out_lev_pub >> 9) ^ (uint32_t)preset << 8 ^ (uint32_t)preset_dirty << 13 ^ (uint32_t)pat.v[PR_ARP_ON] << 16 ^ (uint32_t)rec_on << 27 ^
                      (uint32_t)(clk_run && seq.n) << 28 ^ (uint32_t)hold_on << 17 ^ (uint32_t)(lim_pub < 30000) << 26;
        if (page != P_HOME && ls != drawn_line) { draw_sound_line(); drawn_line = ls; }
        uint32_t ps = page_state(page), rs = row_state(page);
        if (whole || ps != drawn_state || rs != drawn_rows) {
            draw_page(page, whole || rs != drawn_rows);
            drawn_state = ps;
            drawn_rows = rs;
        }
        uint32_t fs = (uint32_t)(uintptr_t)message ^ message_at * 31u ^ (uint32_t)page << 3 ^ (uint32_t)glo_page2 << 13 ^ (uint32_t)hold_on << 14 ^ (uint32_t)rec_on << 15 ^ (uint32_t)(seq.n != 0) << 16 ^ (uint32_t)pat.v[PR_LFO_TGT] << 18 ^ (uint32_t)ENG << 22;
        if (fs != drawn_footer) {
            if (message) ui_footer(message, C_INK); else draw_footer(page);
            drawn_footer = fs;
        }
#if !BOARD_SMK37
        uint8_t battery_level = read_battery_level(now);
        if (battery_drawn != battery_level) { draw_battery(battery_level); battery_drawn = battery_level; }
#endif
        idle_ok = 0;
    }
}
