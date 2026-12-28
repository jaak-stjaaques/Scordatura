/* SPDX-License-Identifier: GPL-3.0-only */
/* SCORDATURA's sound: every note of the keyboard has a tuning, an LFO, a place and a tone of its own. Everything here runs in
 * the audio interrupt (or is set up for it by the main loop).
 *
 *   THE NOTES  sixty of them, C1 .. B5: nkey[]. TUNE (cents), LFO (its rate), PAN, TONE. A voice reads its note's settings
 *              again and again while it sounds, so a knob, MORPH or a new scale is heard at once, in the ARP and the SEQ too
 *              (they know the keys, never the values). A note outside the sixty uses the nearest octave's.
 *   PIANO      a prepared piano: two strings (Karplus-Strong) and a hammer, with something on them: OBJECT, PREPARE
 *   FM         two operators and a bell
 *   ANALOG     an oscillator (with a sub), a resonant low-pass, its own sweep
 *   (None of them detunes itself: what beats is your tuning.)
 *   THE ROOM   CRUSH, ECHO (stereo: a note's echo stays on its side), HALL
 *
 * Eight voices. Every number is an integer (no FPU): the sound is Q14 (16384 = 1.0); pitches are 1/256 semitone (Q8). The
 * control rate is a block of 16 frames. */
#include "scordatura_tables.h"

#define SUB 16u
#define Q15 32767
#define NV 8u                                   /* voices */
#define NLV 7u                                  /* rows of the saw, an octave apart */
#define LIM_T 14000                             /* the limiter turns down what goes over this */
#define LIM_CEIL 16000                          /* and nothing goes over this */

#ifdef DINGHY_HOST
#define POOL
#else
#define POOL __attribute__((section(".pool")))
#endif

#define INL static inline __attribute__((always_inline))
static inline int32_t sinq(uint32_t ph)         /* 2^32 a cycle -> -32767..32767 */
{
    uint32_t i = ph >> 22, f = (ph >> 6) & 0xFFFFu;
    int32_t a = sine1k[i], b = sine1k[i + 1u];
    return a + (((b - a) * (int32_t)f) >> 16);
}
INL int32_t clampi(int32_t v, int32_t lo, int32_t hi) { return v < lo ? lo : v > hi ? hi : v; }
INL int32_t mul15(int32_t a, int32_t b) { return (int32_t)(((int64_t)a * b) >> 15); }
static uint32_t rnd_next(uint32_t *s) { *s = *s * 1664525u + 1013904223u; return *s >> 16; }   /* 0..65535 */

static uint32_t exp2_at(uint32_t r)             /* r 0 .. 3071 -> 2^(r / 3072), Q30 */
{
    uint32_t i = r >> 2, f = r & 3u, a = exp2_q30[i];
    return a + (((exp2_q30[i + 1u] - a) * f) >> 2);
}
static uint32_t pitch_inc(int32_t p)            /* a pitch (Q8 semitones) -> the phase step a 44.1 kHz frame */
{
    p = clampi(p, 0, 135 * 256);
    uint32_t oct = (uint32_t)p / 3072u, r = (uint32_t)p - oct * 3072u;
    return (uint32_t)(((uint64_t)INC_NOTE0 * exp2_at(r)) >> 30) << oct;
}
static uint32_t pitch_period(int32_t p)         /* a pitch -> its period in frames, Q16 */
{
    uint32_t x = (uint32_t)(33792 - clampi(p, 0, 33792)), oct = x / 3072u, r = x - oct * 3072u;
    return (uint32_t)(((uint64_t)172608u * exp2_at(r)) >> 30) << oct;   /* (5394 frames at note 0, / 2^11) */
}
static int32_t svf_k(int32_t p) { return clampi((int32_t)(pitch_inc(p) / 20861u), 60, 31000); }   /* 2 pi f / fs, Q15 */
static int32_t lpk_at(int32_t p)                /* a cutoff (Q8 pitch) -> a one-pole low-pass's coefficient (Q15) */
{
    p = clampi(p, 0, 136 * 256 - 1);
    uint32_t i = (uint32_t)p >> 6, f = (uint32_t)p & 63u;
    int32_t a = (int32_t)lp_k[i], b = (int32_t)lp_k[i + 1u];
    return (a + (((b - a) * (int32_t)f) >> 6)) >> 1;
}
INL int32_t wt(const int16_t *t, uint32_t ph)
{
    const int16_t *p = t + (ph >> 22);
    int32_t a = p[0];
    return a + (((p[1] - a) * (int32_t)((ph >> 7) & 32767u)) >> 15);
}
/* ============================================================================ the main loop's settings (published) */
#define NKEY 60u                                /* the notes with settings of their own */
#define KEY0 24                                 /* the first: C1 */
typedef struct { int8_t tune; uint8_t lfo; int8_t pan, tone; } nkey_t;   /* cents; 0 off, 1..100; -50..50; -50..50 */
static volatile nkey_t nkey[NKEY];
static uint32_t key_index(int32_t note)         /* a MIDI note -> its settings (outside: the nearest octave's) */
{
    int32_t i = note - KEY0;
    while (i < 0) i += 12;
    while (i >= (int32_t)NKEY) i -= 12;
    return (uint32_t)i;
}

enum { EN_PIANO, EN_FM, EN_ANALOG, NENG };
static const char *const eng_names[NENG] = {"PIANO", "FM", "ANALOG"};
enum { LT_PITCH, LT_TONE, LT_VOLUME, LT_RATIO, LT_CUTOFF, LT_WAVE, LFO_TARGETS };   /* (RATIO: FM only; CUTOFF, WAVE: ANALOG only) */
static const char *const lfo_target_names[LFO_TARGETS] = {"PITCH", "TONE", "VOLUME", "RATIO", "CUTOFF", "WAVE"};
enum { LS_SINE, LS_TRIANGLE, LS_SQUARE, LS_RANDOM, LS_WALK, LFO_SHAPES };
static const char *const lfo_shape_names[LFO_SHAPES] = {"SINE", "TRIANGLE", "SQUARE", "RANDOM", "WALK"};
enum { OB_NONE, OB_FELT, OB_RUBBER, OB_SCREW, OB_COIN, OB_MIXED, OBJECTS };
static const char *const object_names[OBJECTS] = {"NOTHING", "FELT", "RUBBER", "SCREW", "COIN", "MIXED"};
enum { RATIOS = 10 };
static const uint16_t ratio_q8[RATIOS] = {128, 256, 362, 512, 768, 896, 1024, 1280, 1792, 2816};
static const char *const ratio_names[RATIOS] = {"0.5", "1", "1.41", "2", "3", "3.5", "4", "5", "7", "11"};
/* WAVE is one smooth road through five waves, WSTEP turns of the knob from each to the next */
#define WSTEP 10
enum { WAVES = 5, WV_TRI = 0, WV_SAW = WSTEP, WV_SQUARE = 2 * WSTEP, WV_SQR_SUB = 3 * WSTEP, WV_SAW_SUB = 4 * WSTEP, WV_TOP = WV_SAW_SUB };
static const char *const wave_names[WAVES] = {"TRIANGLE", "SAW", "SQUARE", "SQUARE + SUB", "SAW + SUB"};
static const char *const wave_between[WAVES - 1] = {"TRI > SAW", "SAW > SQUARE", "SQUARE > SUB", "SQR > SAW+SUB"};
/* each is a mix of a triangle, a saw, a square and a square an octave lower, Q15; between two waves the mixes blend */
static const int16_t wave_mix[WAVES][4] = {{24576, 0, 0, 0}, {0, 32767, 0, 0}, {0, 0, 16384, 0}, {0, 0, 12288, 12288}, {0, 20480, 0, 12288}};
#define WPOS(knob) ((int32_t)(knob) * 4096 / WSTEP)   /* 4096 a wave */
static void wave_at(int32_t pos, int32_t m[4])
{
    pos = clampi(pos, 0, (WAVES - 1) * 4096);
    int32_t i = pos >> 12, f = pos & 4095;
    if (i >= WAVES - 1) { i = WAVES - 2; f = 4096; }
    for (int32_t k = 0; k < 4; k++) m[k] = wave_mix[i][k] + (((wave_mix[i + 1][k] - wave_mix[i][k]) * f) >> 12);
}
static volatile uint8_t eng_now, ek[NENG][4];   /* the engine new notes get; each engine's four EDIT knobs */
static volatile int32_t e_atk[NENG], e_dec[NENG], e_sus[NENG], e_rel[NENG];   /* Q30, Q24, Q15, Q24 */
static volatile int32_t width_q15 = Q15, crush_now, echo_q15;
static volatile uint32_t echo_len = 8000;       /* 22.05 kHz frames */
static volatile uint32_t lfo_mul_q8 = 256, lfo_on_now;   /* SPEED: all the notes' LFOs together, x 1/4 .. 4 */
static volatile int32_t lfo_depth_q15, lfo_target, lfo_shape;
static volatile int32_t bend_now;               /* the pitch wheel, Q8 semitones */
static volatile uint32_t hold_on;
static volatile uint32_t tune_seq;              /* (the key, the scale or CONCERT changed) */

/* the ARP */
enum { AP_UP, AP_DOWN, AP_UPDOWN, AP_PLAYED, AP_RANDOM, AP_CHORD, ARP_PATTERNS };
static const char *const arp_names[ARP_PATTERNS] = {"UP", "DOWN", "UP AND DOWN", "AS PLAYED", "RANDOM", "CHORD"};
static const uint8_t rate_div[] = {48, 24, 16, 12, 8, 6, 4, 3};   /* ticks of 24 a quarter */
static const char *const rate_names[] = {"1/2", "1/4", "1/4 T", "1/8", "1/8 T", "1/16", "1/16 T", "1/32"};
#define RATES (sizeof rate_div)
static volatile uint32_t arp_on, arp_pattern, arp_rate = 3, arp_range = 1, arp_gate = 60;
static volatile uint32_t tick_frames_q8 = 235200;   /* frames a tick (24 a quarter), Q8 */

/* the SEQ: up to 32 steps of up to four notes, as scale steps */
#define SEQ_MAX 32u
#define SEQ_POLY 4u
static volatile int16_t seq_stepv[SEQ_MAX][SEQ_POLY];
static volatile uint8_t seq_cnt[SEQ_MAX];       /* notes in the step (0: a rest) */
static volatile uint32_t seq_n, seq_rate = 3, seq_gate = 80;
static volatile int32_t seq_shift;              /* SHIFT: scale steps up or down: other notes, other settings */
static volatile int32_t seq_step_pub = -1;

/* for the screen */
static volatile int32_t out_lev_pub, lim_pub = Q15;
static volatile uint8_t v_on_pub[NV], v_key_pub[NV];   /* the notes that sound (as indices of nkey) */
static volatile int16_t v_lfo_pub[NV];

/* ======================================================================================= the notes (queue) */
enum { EV_OFF, EV_ON, EV_ALL_OFF };
enum { SRC_KEY, SRC_ARP, SRC_SEQ };
typedef struct { uint8_t type, note, vel; int16_t step; } nev_t;
#define NQ 256u                                 /* (MIDI's all notes off is 128 of them) */
static nev_t nq[NQ];
static volatile uint32_t nq_w, nq_r;
static void ev_send(uint8_t type, uint8_t note, int32_t step, uint8_t vel)   /* (the main loop) */
{
    if (nq_w - nq_r >= NQ) return;
    nev_t e = {type, note, vel, (int16_t)step};
    nq[nq_w % NQ] = e;
    nq_w++;
}

/* ============================================================================================== the voices */
#define KS_LEN 1280u                            /* the longest string: 34 Hz */
static int16_t ks_buf[NV][2][KS_LEN] POOL;
typedef struct {
    uint8_t on, eng, note, src, gate, held, stage, row, key, obj;
    uint32_t age;
    int32_t left;                               /* frames until the ARP or the SEQ lets it go (0: a key's) */
    int16_t step;
    uint32_t seq;
    int32_t base, pitch, vel;                   /* its note's pitch; as it is now, both Q8; Q15 */
    int32_t envq, amp, lastl, lastr;            /* the envelope Q30; its level; the last sample (for a clean steal) */
    int32_t gl, gr;                             /* where it stands, Q15 */
    uint32_t ph[4], inc[2], t;                  /* t: blocks since it started */
    uint32_t lph, lcy, lseed;                   /* its LFO: the phase, the cycles, its own chance */
    int32_t f[4], sw;                           /* filters; the sweep of ANALOG and the fall of FM, Q15 */
    uint32_t w, exc, exl;                       /* PIANO: where it writes; the hammer: frames left, of how many */
    int32_t lp[2], ap[2][2], dc[2], lev, rat;
    int32_t modal[3];                           /* SCREW: the levels of its three partials */
    uint32_t rnd;
    int32_t quiet;                              /* blocks of silence */
} voice_t;
static voice_t vo[NV];
static uint32_t age_ctr, nv_now = NV;
static int32_t pop_l, pop_r;                    /* what a stolen voice left behind, fading */

static int32_t step_pitch(int32_t step);        /* (dinghy.c) a scale step -> a pitch, KEY, SCALE and CONCERT in it */
static uint32_t step_key(int32_t step);         /* ... -> whose settings */
static int32_t scale_near(int32_t step, int32_t want);

static void voice_drop(voice_t *v)              /* (its last sample fades, so taking it away does not click) */
{
    pop_l += v->lastl;
    pop_r += v->lastr;
    v->lastl = v->lastr = 0;
    v->on = 0;
}
static void pan_gains(int32_t p, int32_t *l, int32_t *r)
{
    p = clampi(p, -Q15, Q15);
    *l = p > 0 ? Q15 - p : Q15;
    *r = p < 0 ? Q15 + p : Q15;
}
static void note_start(uint8_t note, int32_t step, uint32_t vel, uint8_t src, int32_t left)
{
    if (src == SRC_KEY)                         /* (the same key again: played anew) */
        for (uint32_t i = 0; i < NV; i++) if (vo[i].on && vo[i].src == SRC_KEY && vo[i].note == note) vo[i].gate = vo[i].held = 0;
    uint32_t pick = NV, best = 0;
    for (uint32_t i = 0; i < nv_now; i++) {     /* a free voice; else one let go; else one held; else the oldest */
        const voice_t *v = &vo[i];
        uint32_t score = !v->on ? 4u : !v->gate && !v->held ? 3u : v->held ? 2u : 1u;
        if (pick == NV || score > best || (score == best && v->age < vo[pick].age)) { best = score; pick = i; }
    }
    voice_t *v = &vo[pick];
    if (v->on) voice_drop(v);
    uint32_t r = v->rnd ^ (age_ctr * 2654435761u) ^ (pick << 20);
    *v = (voice_t){0};
    v->rnd = r | 1u;
    v->lseed = (r ^ (r >> 13)) * 1664525u;
    v->on = 1; v->eng = eng_now; v->note = note; v->src = src; v->gate = 1;
    v->age = ++age_ctr;
    v->left = left;
    v->step = (int16_t)step;
    v->seq = ~tune_seq;
    v->vel = 14000 + (int32_t)vel * 147;
    v->sw = Q15;
    if (v->eng == EN_PIANO) {
        for (uint32_t s = 0; s < 2u; s++) for (uint32_t i = 0; i < KS_LEN; i++) ks_buf[pick][s][i] = 0;
        uint32_t ob = ek[EN_PIANO][2];
        if (ob == OB_MIXED) {                   /* every key has its own thing, always the same one */
            uint32_t h = (step_key(step) + 7u) * 2654435761u;
            ob = (h >> 27) % 5u;
        }
        v->obj = (uint8_t)ob;
        v->modal[0] = 9000; v->modal[1] = 7000; v->modal[2] = 5200;
    }
}

/* ---- the keys held, for the ARP too */
#define NHELD 12u
static struct { uint8_t note, down; int16_t step; uint8_t vel; } kh[NHELD];
static uint32_t kh_n;
static uint8_t arp_was;
static void kh_remove(uint32_t i) { for (; i + 1u < kh_n; i++) kh[i] = kh[i + 1u]; kh_n--; }
static uint32_t kh_down(void) { uint32_t n = 0; for (uint32_t i = 0; i < kh_n; i++) n += kh[i].down; return n; }

static void key_on(uint8_t note, int32_t step, uint8_t vel)
{
    if (arp_on && hold_on && !kh_down()) kh_n = 0;   /* (HOLD with the ARP: a new chord takes the old one's place) */
    for (uint32_t i = 0; i < kh_n; i++) if (kh[i].note == note) { kh_remove(i); break; }
    if (kh_n == NHELD) kh_remove(0);
    kh[kh_n].note = note; kh[kh_n].down = 1; kh[kh_n].step = (int16_t)step; kh[kh_n].vel = vel;
    kh_n++;
    if (!arp_on) note_start(note, step, vel, SRC_KEY, 0);
}
static void key_off(uint8_t note)
{
    for (uint32_t i = 0; i < kh_n; i++)
        if (kh[i].note == note) { if (hold_on && arp_on) kh[i].down = 0; else kh_remove(i); break; }
    for (uint32_t i = 0; i < NV; i++) {
        voice_t *v = &vo[i];
        if (v->on && v->src == SRC_KEY && v->gate && v->note == note) { if (hold_on) v->held = 1; v->gate = 0; }
    }
}
static void src_release(uint8_t src) { for (uint32_t i = 0; i < NV; i++) if (vo[i].src == src) vo[i].gate = vo[i].held = 0; }
static void keys_all_off(void) { kh_n = 0; for (uint32_t i = 0; i < NV; i++) vo[i].gate = vo[i].held = 0; }

/* =============================================================================================== a note's LFO */
static int32_t lfo_hash(uint32_t seed, uint32_t k) { uint32_t h = (seed + k * 0x9E3779B9u) * 2654435761u; h ^= h >> 15; h *= 0x85EBCA6Bu; return (int32_t)(h >> 16) - 32768; }
static int32_t lfo_value(uint32_t ph, uint32_t cy, uint32_t seed, int32_t shape)   /* -32767 .. 32767 */
{
    switch (shape) {
    case LS_TRIANGLE: { int32_t t = (int32_t)((ph + 0x40000000u) >> 16); return t < 32768 ? t * 2 - 32767 : (65535 - t) * 2 - 32767; }
    case LS_SQUARE: return ph < 0x80000000u ? 32767 : -32767;
    case LS_RANDOM: return clampi(lfo_hash(seed, cy * 2u + (ph >> 31)), -Q15, Q15);
    case LS_WALK: {                             /* from one chance value to the next, rounded at the corners */
        int32_t a = lfo_hash(seed, cy), b = lfo_hash(seed, cy + 1u), t = (int32_t)(ph >> 17), u = mul15(mul15(t, t), 3 * 32768 - 2 * t);
        return clampi(a + mul15(b - a, u), -Q15, Q15);
    }
    default: return sinq(ph);
    }
}

/* ================================================================================ the ARP and the SEQ, on one grid */
/* A steady grid of ticks (24 a quarter): the transport's when it runs, else its own. The ARP's first note, after silence,
 * comes at once and the grid starts with it. */
static uint32_t grid_tick, grid_acc, arp_pos, arp_rnd = 0x2545F491u;
static uint32_t arp_grid_last = ~0u;
static int32_t seq_cur = -1;
static int32_t frames_of(uint32_t ticks, uint32_t pct)
{
    if (pct >= 100u) return (int32_t)((ticks * tick_frames_q8) >> 8) + 2 * (int32_t)SUB;   /* (tied: a hair into the next) */
    return clampi((int32_t)(((ticks * tick_frames_q8) >> 8) * pct / 100u), 2 * SUB, 1 << 28);
}
static void arp_play(void)
{
    uint32_t n = kh_n, range = arp_range, total = n * range, len;
    if (!n) return;
    uint8_t ord[NHELD];                         /* the keys, low to high (AS PLAYED: as they came) */
    for (uint32_t i = 0; i < n; i++) ord[i] = (uint8_t)i;
    if (arp_pattern != AP_PLAYED)
        for (uint32_t i = 1; i < n; i++)
            for (uint32_t j = i; j && kh[ord[j]].step < kh[ord[j - 1u]].step; j--) { uint8_t t = ord[j]; ord[j] = ord[j - 1u]; ord[j - 1u] = t; }
    int32_t left = frames_of(rate_div[arp_rate % RATES], arp_gate), octave = scale_near(0, 24);
    if (arp_pattern == AP_CHORD) {
        uint32_t o = arp_pos++ % range;
        for (uint32_t i = 0; i < n && i < 4u; i++) note_start(kh[ord[i]].note, kh[ord[i]].step + octave * (int32_t)o, kh[ord[i]].vel, SRC_ARP, left);
        return;
    }
    uint32_t at;
    switch (arp_pattern) {
    case AP_DOWN: at = total - 1u - arp_pos % total; break;
    case AP_UPDOWN: len = total > 1u ? 2u * total - 2u : 1u; at = arp_pos % len; if (at >= total) at = len - at; break;
    case AP_RANDOM: at = rnd_next(&arp_rnd) % total; break;
    default: at = arp_pos % total; break;
    }
    arp_pos++;
    uint32_t k = ord[at % n];
    note_start(kh[k].note, kh[k].step + octave * (int32_t)(at / n), kh[k].vel, SRC_ARP, left);
}
static void grid_block(uint32_t n)
{
    uint8_t run = arp_on && kh_n;
    if (arp_on != arp_was) {                    /* on: the keys' voices make room. off: nothing stays latched */
        arp_was = (uint8_t)arp_on;
        if (arp_on) src_release(SRC_KEY); else { src_release(SRC_ARP); for (uint32_t i = kh_n; i--;) if (!kh[i].down) kh_remove(i); }
    }
    if (clk_run) { grid_tick = clk_tick; grid_acc = 0; }
    else {
        grid_acc += n << 8;
        while (grid_acc >= tick_frames_q8) { grid_acc -= tick_frames_q8; grid_tick++; }
    }
    if (!run) { arp_grid_last = ~0u; arp_pos = 0; }
    else {
        uint32_t d = rate_div[arp_rate % RATES];
        if (arp_grid_last == ~0u && !clk_run) { grid_tick = 0; grid_acc = 0; }
        uint32_t t = grid_tick / d;
        if (t != arp_grid_last) { arp_grid_last = t; arp_play(); }
    }
    uint32_t sn = seq_n;
    if (!clk_run || !sn) { if (seq_cur >= 0) { seq_cur = -1; src_release(SRC_SEQ); } seq_step_pub = -1; return; }
    uint32_t d = rate_div[seq_rate % RATES], t = clk_tick / d;
    if ((int32_t)t != seq_cur) {
        seq_cur = (int32_t)t;
        uint32_t st = t % sn, c = seq_cnt[st];
        for (uint32_t i = 0; i < c && i < SEQ_POLY; i++) note_start((uint8_t)(200u + i), seq_stepv[st][i] + seq_shift, 100, SRC_SEQ, frames_of(d, seq_gate));
        seq_step_pub = (int32_t)st;
    }
}

/* ============================================================================================== the engines
 * Each fills a block of `out` (Q14, about 5000 at its loudest); the envelope comes after. */
/* How loud each engine is, Q12, an octave apart from F1 up: measured (tests/sound_check.py) */
static const int16_t level[NENG][7] = {
/*LEV*/
    {11851, 7486, 6873, 7927, 5803, 6379, 6379},
    {9500, 7800, 4300, 2400, 1510, 1140, 1140},
    {7970, 5250, 3530, 2396, 1676, 1400, 1400},
/*END*/
};
static int32_t level_at(uint32_t e, int32_t pitch)
{
    int32_t x = clampi(pitch - 29 * 256, 0, 72 * 256 - 1), i = x / 3072;
    return level[e][i] + (level[e][i + 1] - level[e][i]) * (x - i * 3072) / 3072;
}

static void piano_block(voice_t *v, uint32_t vi, int32_t *out, uint32_t n, int32_t tone)
{
    uint32_t ob = v->obj;
    int32_t prep = ek[EN_PIANO][3] * 327;
    int32_t bright = clampi(6000 + ek[EN_PIANO][0] * 220 + tone, 0, Q15);
    if (ob == OB_FELT) bright -= mul15(bright, (prep * 13) >> 4);
    if (ob == OB_RUBBER) bright -= mul15(bright, prep >> 1);
    int32_t b = 15800 - ((bright * 15300) >> 15);   /* the loop's low-pass: .48 (dark) .. .015 */
    int32_t p0 = v->pitch;
    while (p0 < 29 * 256) p0 += 3072;           /* (lower than its longest string: an octave up) */
    uint32_t per0 = pitch_period(p0);
    if (!v->t) {                                /* the hammer: a soft one stays on the string for longer */
        uint32_t len = 150u - (uint32_t)((clampi(bright, 0, Q15) * 128) >> 15), most = (per0 >> 16) * 7u / 10u;
        v->exl = len < most ? len : most > 5u ? most : 5u;
        v->exc = v->exl;
    }
    /* what is left after one time round: 60 dB down in RING, shorter for the high strings */
    uint32_t ms = time_ms[40u + ek[EN_PIANO][1] * 58u / 100u];
    int32_t high = clampi(p0 - 48 * 256, 0, 48 * 256);
    ms -= (uint32_t)(((uint64_t)ms * (uint32_t)high) >> 14);
    if (ob == OB_FELT) ms -= (uint32_t)(((uint64_t)ms * (uint32_t)((prep * 15) >> 4)) >> 15);
    if (ob == OB_RUBBER) ms -= (uint32_t)(((uint64_t)ms * (uint32_t)((prep * 31) >> 5)) >> 15);
    if (ms < 40u) ms = 40u;
    int32_t x = clampi((int32_t)((per0 >> 8) * 20u / ms), 0, 90000);   /* 6.908 x period / (ms x 44.1), Q15 */
    int32_t den = 32768 + x + (int32_t)(((int64_t)x * x) >> 16), g = den > 0 ? (int32_t)(0x40000000u / (uint32_t)den) : 0;
    uint8_t keep = hold_on && v->src == SRC_KEY && v->t > 60u;
    if (keep) {                                 /* HOLD: just enough to keep it going (as an e-bow does) */
        b = b / 2 + 1500;
        g = 32768 + clampi((30000000 / level_at(EN_PIANO, v->base) - v->lev) / 5, -200, 1100);
    }
    uint32_t sh = 5;                            /* (what keeps the loop from drifting off its middle) */
    while (sh < 15u && (1u << (sh - 5u)) < (per0 >> 16)) sh++;
    uint32_t at = ob == OB_RUBBER ? 13u + (uint32_t)((prep * 34) >> 15) : 13u;
    uint32_t pick = ((per0 >> 16) * at) / 100u;   /* the hammer strikes at an eighth of the string */
    int32_t peak = 0, rat = v->rat, sum[SUB] = {0};
    uint32_t w0 = v->w, ex0 = v->exc;
    for (uint32_t s = 0; s < 2u; s++) {
        uint32_t per = s && !keep ? pitch_period(p0 + 1) : per0;   /* (0.4 cents: two strings, not a chorus; kept by HOLD, none: they would cancel out for seconds) */
        int16_t *q = ks_buf[vi][s];
        int32_t d = (int32_t)per - (b << 1);    /* (the low-pass delays by b) */
        uint32_t whole = (uint32_t)d >> 16;
        int32_t fr = d & 65535;
        if (fr < 32768) { fr += 65536; whole--; }   /* the all-pass: .5 .. 1.5 of a frame */
        int32_t fq = fr >> 2, a = (16384 - fq) * 16384 / (16384 + fq);   /* Q14 */
        uint32_t w = w0, ex = ex0;
        int32_t lp = v->lp[s], x1 = v->ap[s][0], y1 = v->ap[s][1], dc = v->dc[s];
        uint32_t hs = 0x80000000u / (v->exl ? v->exl : 1u);
        for (uint32_t i = 0; i < n; i++) {
            uint32_t r = w + KS_LEN - whole;
            if (r >= KS_LEN) r -= KS_LEN;
            int32_t in = q[r];
            int32_t y = x1 + ((a * (in - y1)) >> 14);
            x1 = in; y1 = y;
            int32_t z = y + (((lp - y) * b) >> 15);
            lp = y;
            dc += z - (dc >> sh);
            z = (int32_t)(((int64_t)(z - (dc >> sh)) * g + 16384) >> 15);
            if (ex) {                           /* (half a sine, and the felt's noise in it) */
                int32_t h = sinq((v->exl - ex) * hs);
                ex--;
                z += (h * (s ? 11 : 13)) >> 5;
                z += (h * (((int32_t)rnd_next(&v->rnd) - 32768) >> 4)) >> 15;
            }
            z = clampi(z, -32000, 32000);
            q[w] = (int16_t)z;
            uint32_t k = w + KS_LEN - pick;
            if (k >= KS_LEN) k -= KS_LEN;
            sum[i] += (z - ((q[k] * 28000) >> 15)) >> 2;
            int32_t m = z < 0 ? -z : z;
            if (m > peak) peak = m;
            if (++w == KS_LEN) w = 0;
        }
        v->lp[s] = lp; v->ap[s][0] = x1; v->ap[s][1] = y1; v->dc[s] = dc;
        if (s) { v->w = w; v->exc = ex; }
    }
    if (peak > v->lev) v->lev = peak; else v->lev += (peak - v->lev) >> 6;
    if (ob == OB_SCREW && prep) {               /* a screw between the strings: a small gong of its own */
        static const int16_t up[3] = {4498, 7473, 9701};   /* x 2.76, 5.40, 8.93 (Q8 semitones) */
        static const uint8_t fall[3] = {52, 44, 36};
        for (uint32_t k = 0; k < 3u; k++) {
            uint32_t in = pitch_inc(v->pitch + up[k]);
            int32_t lv = mul15(v->modal[k], prep);
            v->modal[k] = (int32_t)(((int64_t)v->modal[k] * fall_q24[fall[k] + 22u]) >> 24);
            if (hold_on && v->src == SRC_KEY && v->modal[k] < 900) v->modal[k] = 900;
            if (in > 1600000000u || lv < 4) continue;
            uint32_t p = v->ph[k];
            for (uint32_t i = 0; i < n; i++) { p += in; sum[i] += (sinq(p) * lv) >> 16; }
            v->ph[k] = p;
        }
    }
    if (ob == OB_COIN && prep) {                /* a coin on the strings: it rattles while they swing wide enough */
        int32_t th = 500 + ((Q15 - prep) >> 4);
        for (uint32_t i = 0; i < n; i++) {
            int32_t m = sum[i] < 0 ? -sum[i] : sum[i], e = m > th ? m - th : 0;
            rat += (e - rat) >> (e > rat ? 1 : 5);
            int32_t nz = ((int32_t)rnd_next(&v->rnd) - 32768), hp = nz - v->f[0];
            v->f[0] = nz;
            sum[i] += (int32_t)(((int64_t)mul15(hp, rat) * prep) >> 15) - (sum[i] > th ? ((sum[i] - th) * (prep >> 3)) >> 13 : 0);
        }
        v->rat = rat;
    }
    for (uint32_t i = 0; i < n; i++) out[i] += sum[i];
}

/* RATIO moved by the LFO, `mv` in 1/4096 of a place in the list: it rests on each ratio and slides quickly to the next */
static uint32_t ratio_at(int32_t knob, int32_t mv)
{
    int32_t pos = clampi(knob * 4096 + mv, 0, (RATIOS - 1) * 4096), i = pos >> 12, f = clampi(((pos & 4095) - 2048) * 5 / 2 + 2048, 0, 4096);
    if (i >= RATIOS - 1) return ratio_q8[RATIOS - 1];
    f = (((f * f) >> 12) * (3 * 4096 - 2 * f)) >> 12;
    return (uint32_t)(ratio_q8[i] + (((ratio_q8[i + 1] - ratio_q8[i]) * f) >> 12));
}
static void fm_block(voice_t *v, int32_t *out, uint32_t n, int32_t tone, int32_t mv)
{
    uint32_t ic = v->inc[0], r = ratio_at(ek[EN_FM][0] % RATIOS, mv), im = (uint32_t)(((uint64_t)ic * r) >> 8);
    int32_t bell = ek[EN_FM][3];
    /* FALL: how fast the brightness goes, down to a quarter of it */
    v->sw = (int32_t)(((int64_t)v->sw * fall_q24[20u + ek[EN_FM][2] * 78u / 100u]) >> 24);
    if (hold_on && v->src == SRC_KEY && v->sw < 6000) v->sw = 6000;
    int32_t br = clampi(ek[EN_FM][1] * 327 + tone, 0, Q15), sw = 8192 + ((v->sw * 3) >> 2);
    int32_t bq = mul15(mul15(br, br) + (br >> 3), sw) >> 1;   /* the index: Q11, up to ~9 */
    uint32_t room = ((1650000000u - (ic < 1600000000u ? ic : 1600000000u)) >> 6) / ((im >> 11) + 1u) * 1u;   /* (no higher than 17 kHz) */
    int32_t most = (int32_t)(room << 6 < 18000u ? room << 6 : 18000u);
    if (im > 1600000000u) most = 0;
    if (bq > most) bq = most;
    uint32_t dev = (uint32_t)bq * 10u;          /* radians Q11 -> 2^32 a turn, over 32768: x 10.19 */
    uint32_t dv = v->t ? (uint32_t)v->f[1] : dev;
    int32_t ds = (int32_t)(dev - dv) / (int32_t)SUB;
    uint32_t it = ic * 14u;                     /* the bell: 14 times up, or 7, or 3 */
    if (ic > 113000000u) it = ic * 7u;
    if (ic > 220000000u) it = ic * 3u;
    int32_t bl = v->t ? v->f[2] : 26000;
    v->f[2] = (int32_t)(((int64_t)bl * fall_q24[62]) >> 24);
    int32_t bm = (bl * bell) / 100;
    uint32_t pc = v->ph[0], pm = v->ph[1], pt = v->ph[2], pb = v->ph[3];
    for (uint32_t i = 0; i < n; i++) {
        pc += ic; pm += im; pt += it; pb += ic;
        dv = (uint32_t)((int32_t)dv + ds);
        int32_t m = sinq(pm);
        int32_t o = sinq(pc + (uint32_t)m * dv);
        if (bm > 20) o += (sinq(pb + (uint32_t)sinq(pt) * 9000u) * (bm >> 2)) >> 14;
        out[i] += o >> 2;
    }
    v->f[1] = (int32_t)dev;
    v->ph[0] = pc; v->ph[1] = pm; v->ph[2] = pt; v->ph[3] = pb;
}

static void analog_block(voice_t *v, int32_t *out, uint32_t n, int32_t tone, int32_t cmv, int32_t wmv)   /* cmv, wmv: the LFO on CUTOFF (Q8 semitones), on WAVE */
{
    int32_t reso = ek[EN_ANALOG][2];
    v->sw = (int32_t)(((int64_t)v->sw * e_dec[EN_ANALOG]) >> 24);   /* SWEEP falls with the envelope's DECAY */
    int32_t cut = 46 * 256 + ek[EN_ANALOG][1] * 200 + (v->pitch - 60 * 256) / 2 + tone / 5 + cmv + mul15(v->sw, ek[EN_ANALOG][3] * 143);
    if (cut < 24 * 256) cut = 24 * 256;
    if (cut > 127 * 256) cut = 127 * 256;
    int32_t f1 = svf_k(cut), f = v->t ? v->f[2] : f1, q = 45000 - reso * 400;
    v->f[2] = f + (f1 - f) / 4;                 /* (a jump in the cutoff is rounded off) */
    f = v->f[2];
    if (q > 58000 - f) q = 58000 - f;
    const int16_t *t = &saw_lv[v->row * 1025u];
    const int16_t *tb = &saw_lv[(v->row ? v->row - 1u : 0u) * 1025u];
    uint32_t pa = v->ph[0], pb = v->ph[1], ia = v->inc[0];
    int32_t lo = v->f[0], ba = v->f[1], mk = 32767 - reso * 90;
    /* the wave: its place glides to where the knob and the LFO want it, and the mix ramps over the block: no steps */
    int32_t want = clampi(WPOS(ek[EN_ANALOG][0]) + wmv, 0, (WAVES - 1) * 4096), w0 = v->t ? v->f[3] : want, w1 = w0 + (want - w0) / 8;
    if (w1 == w0) w1 = want;
    int32_t m0[4], m1[4], dm[4];
    wave_at(w0, m0);
    wave_at(w1, m1);
    v->f[3] = w1;
    for (uint32_t k = 0; k < 4u; k++) dm[k] = (m1[k] - m0[k]) / (int32_t)SUB;
    for (uint32_t i = 0; i < n; i++) {
        pa += ia; pb += ia >> 1;
        int32_t sw = wt(t, pa), u = (int32_t)((pa + 0x40000000u) >> 16), in = 0;   /* (the triangle starts at its middle, as the others do) */
        for (uint32_t k = 0; k < 4u; k++) m0[k] += dm[k];
        if (m0[0] > 0) in += (((u < 32768 ? u : 65535 - u) - 16384) * m0[0]) >> 15;
        if (m0[1] > 0) in += (sw * m0[1]) >> 15;
        if (m0[2] > 0) in += ((sw - wt(t, pa + 0x80000000u)) * m0[2]) >> 15;
        if (m0[3] > 0) in += ((wt(tb, pb) - wt(tb, pb + 0x80000000u)) * m0[3]) >> 15;
        in = (in * mk) >> 15;
        lo += (f * ba) >> 15;
        int32_t hi = in - lo - ((q * ba) >> 15);
        ba = clampi(ba + ((f * hi) >> 15), -60000, 60000);
        out[i] += (lo * 5) >> 3;
    }
    v->ph[0] = pa; v->ph[1] = pb; v->f[0] = lo; v->f[1] = ba;
}

/* ================================================================================================ the block */
static void load_step(uint32_t voices)          /* (the interrupt itself: short of time, fewer voices) */
{
    for (uint32_t i = voices; i < nv_now; i++) if (vo[i].on) voice_drop(&vo[i]);
    nv_now = voices;
}
#include "hall.h"
static int32_t out_dc[2], lim_env;
static uint32_t prev_hold;
/* the ECHO runs at half the rate */
#define ECHO_LEN 26000u
static int16_t echo_buf[2][ECHO_LEN] POOL;
static int32_t half_in[2], echo_o[2][2], echo_lp[2], echo_hp[2], echo_mix, echo_at;
static uint32_t half, echo_w, cr_ph;
static int32_t cr_a[2], cr_mix;

static void scordatura_block(int32_t *out, uint32_t frames)
{
    while (nq_r != nq_w) {                      /* ---- the events from the main loop */
        nev_t e = nq[nq_r % NQ];
        nq_r++;
        if (e.type == EV_ON) key_on(e.note, e.step, e.vel); else if (e.type == EV_OFF) key_off(e.note); else keys_all_off();
    }
    if (prev_hold && !hold_on) {                /* HOLD let go: the kept notes end */
        for (uint32_t i = 0; i < NV; i++) vo[i].held = 0;
        for (uint32_t i = kh_n; i--;) if (!kh[i].down) kh_remove(i);
    }
    prev_hold = hold_on;
    const uint8_t hall_on = hall_begin_block();

    for (uint32_t b = 0; b < frames; b += SUB) {
        uint32_t n = frames - b < SUB ? frames - b : SUB;
        grid_block(n);
        uint32_t tgt = (uint32_t)lfo_target, mul = lfo_mul_q8;
        int32_t depth = lfo_on_now ? lfo_depth_q15 : 0;

        /* ---- the voices */
        int32_t mixl[SUB] = {0}, mixr[SUB] = {0};
        for (uint32_t i = 0; i < NV; i++) {
            voice_t *v = &vo[i];
            v_on_pub[i] = v->on && (v->envq > 1 << 21 || !v->t);
            if (!v->on) continue;
            uint32_t e = v->eng;
            if (v->left > 0 && (v->left -= (int32_t)n) <= 0) { v->left = 0; v->gate = 0; }

            /* whose note it is */
            if (v->seq != tune_seq) { v->seq = tune_seq; v->base = step_pitch(v->step); v->key = (uint8_t)step_key(v->step); }
            v_key_pub[i] = v->key;
            int32_t k_tune = nkey[v->key].tune, k_lfo = nkey[v->key].lfo, k_pan = nkey[v->key].pan, k_tone = nkey[v->key].tone;

            /* its LFO, from the start of a cycle when the note starts */
            int32_t lv = 0;
            if (k_lfo) {
                uint32_t was = v->lph;
                v->lph += (uint32_t)(((uint64_t)lfo_step[k_lfo <= 100 ? k_lfo : 100] * mul) >> 8) * n;
                if (v->lph < was) v->lcy++;
                lv = lfo_value(v->lph, v->lcy, v->lseed, lfo_shape);
            }
            v_lfo_pub[i] = (int16_t)lv;
            int32_t lfo = mul15(lv, depth);
            int32_t bend = tgt == LT_PITCH ? mul15(lfo, depth) / 64 : 0;   /* up to two semitones, fine at the low end */
            int32_t tone = k_tone * 420 + (tgt == LT_TONE ? lfo * 2 / 3 : 0);
            int32_t vol = tgt == LT_VOLUME && k_lfo ? Q15 - (mul15(Q15 - lv, depth) >> 1) : Q15;
            int32_t pan = mul15(k_pan * 655, width_q15);

            /* the envelope. With HOLD on, one that would die away stays at a third */
            if (v->gate || v->held) {
                int32_t su = e_sus[e];
                if (hold_on && v->src == SRC_KEY && su < 11000) su = 11000;
                if (!v->stage) { v->envq = v->envq > (1 << 30) - e_atk[e] ? 1 << 30 : v->envq + e_atk[e]; if (v->envq == 1 << 30) v->stage = 1; }
                else { int32_t sq = su << 15; v->envq = sq + (int32_t)(((int64_t)(v->envq - sq) * e_dec[e]) >> 24); }
            } else { v->envq = (int32_t)(((int64_t)v->envq * e_rel[e]) >> 24); if (v->envq < 1 << 19) v->envq = 0; }

            /* its pitch: the scale's note, and what you did to it */
            v->pitch = v->base + k_tune * 256 / 100 + bend + bend_now;
            v->inc[0] = pitch_inc(v->pitch);
            uint32_t l = 0;
            while (l < NLV - 1u && v->inc[0] > (7600000u << l)) l++;   /* (256 harmonics up to 78 Hz) */
            v->row = (uint8_t)l;

            int32_t o[SUB] = {0};
            switch (e) {
            case EN_PIANO: piano_block(v, i, o, n, tone); break;
            case EN_FM: fm_block(v, o, n, tone, tgt == LT_RATIO ? lfo * 5 / 8 : 0);   /* (five places each way) */ break;
            default: analog_block(v, o, n, tone, tgt == LT_CUTOFF ? mul15(lfo, 48 * 256) : 0, tgt == LT_WAVE ? lfo / 4 : 0);   /* (four octaves, two waves each way) */ break;
            }
            int32_t gl1, gr1;
            pan_gains(pan, &gl1, &gr1);
            if (!v->t) { v->gl = gl1; v->gr = gr1; }
            v->t++;
            int32_t lvl = level_at(e, v->base);
            int32_t a1 = mul15(mul15(v->envq >> 15, v->vel), vol), a0 = v->t == 1u && e_atk[e] > 1 << 27 ? a1 : v->amp, ad = (a1 - a0) / (int32_t)SUB;
            v->amp = a1;
            int32_t gl = v->gl, gr = v->gr, dl = (gl1 - gl) / 64, dr = (gr1 - gr) / 64, peak = 0, sl = 0, sr = 0;   /* (a turn of PAN glides) */
            for (uint32_t k = 0; k < n; k++) {
                a0 += ad; gl += dl; gr += dr;
                int32_t s = (((o[k] * lvl) >> 12) * (a0 >> 1)) >> 14;
                sl = (s * (gl >> 1)) >> 14;
                sr = (s * (gr >> 1)) >> 14;
                mixl[k] += sl;
                mixr[k] += sr;
                int32_t m = s < 0 ? -s : s;
                if (m > peak) peak = m;
            }
            v->gl = dl ? gl : gl1; v->gr = dr ? gr : gr1;
            v->lastl = sl; v->lastr = sr;
            if (!v->envq) { voice_drop(v); continue; }
            v->quiet = v->stage && peak < 6 ? v->quiet + 1 : 0;   /* (a string that has rung out gives its voice back) */
            if (v->quiet > 500) v->on = 0;
        }

        /* ---- everything together */
        int32_t et = echo_q15, efb = (et * 25000) >> 15, el = (int32_t)echo_len;
        /* CRUSH: an old sampler: fewer samples (44.1 kHz down to 4) and fewer bits (down to 6) */
        int32_t cr = crush_now;
        uint32_t cr_step = cr ? 65536u - (uint32_t)cr * 1180u + (uint32_t)(cr * cr) * 6u : 65536u;
        int32_t cr_bits = cr / 13, cr_half = cr_bits ? 1 << (cr_bits - 1) : 0;
        for (uint32_t s = 0; s < n; s++) {
            pop_l -= pop_l / 64 + (pop_l > 0) - (pop_l < 0);
            pop_r -= pop_r / 64 + (pop_r > 0) - (pop_r < 0);
            int32_t x[2] = {((mixl[s] + pop_l) * 5) >> 3, ((mixr[s] + pop_r) * 5) >> 3};   /* (room for chords) */
            cr_mix += ((cr ? Q15 : 0) - cr_mix) / 256 + (cr && cr_mix < Q15) - (!cr && cr_mix > 0);
            cr_ph += cr_step;
            uint32_t take = cr_ph >= 65536u;
            if (take) cr_ph -= 65536u;
            for (uint32_t k = 0; k < 2u; k++) {
                if (take) cr_a[k] = (x[k] + cr_half) & ~((1 << cr_bits) - 1);
                x[k] += mul15(cr_a[k] - x[k], cr_mix);
            }

            /* ---- ECHO: every second frame, smoothed between */
            echo_mix += (et - echo_mix) >> 8;
            half ^= 1u;
            if (half) { half_in[0] = x[0]; half_in[1] = x[1]; }
            else {
                /* (a new TIME or TEMPO glides the echo to its new length, as a tape would) */
                if (!echo_at) echo_at = el << 6;
                echo_at += clampi((el << 6) - echo_at, -24, 24);
                uint32_t eq = (uint32_t)echo_at, ew = eq >> 6;
                uint32_t r0 = (echo_w + ECHO_LEN - ew) % ECHO_LEN, r1 = r0 ? r0 - 1u : ECHO_LEN - 1u;
                for (uint32_t k = 0; k < 2u; k++) {
                    int32_t in = (half_in[k] + x[k]) >> 1, ea = echo_buf[k][r0], y = ea + (((echo_buf[k][r1] - ea) * (int32_t)(eq & 63u)) >> 6);
                    echo_o[k][0] = echo_o[k][1];
                    echo_lp[k] += ((y - echo_lp[k]) * 17000) >> 15;
                    echo_hp[k] += echo_lp[k] - (echo_hp[k] >> 7);
                    int32_t yy = echo_lp[k] - (echo_hp[k] >> 7);
                    echo_buf[k][echo_w] = (int16_t)clampi(in * (et ? 1 : 0) + ((yy * efb) >> 15), -32000, 32000);
                    echo_o[k][1] = yy;
                }
                if (++echo_w == ECHO_LEN) echo_w = 0;
            }
            int32_t wet[2];
            for (uint32_t k = 0; k < 2u; k++) {
                int32_t es = half ? (echo_o[k][0] + echo_o[k][1]) >> 1 : echo_o[k][1];
                wet[k] = (int32_t)(((int64_t)es * echo_mix * 3) >> 17);
            }

            int32_t hl = 0, hr = 0;
            if (hall_on) {
                hall_render(clampi((x[0] + x[1] + wet[0] + wet[1]) >> 1, -32000, 32000), &hl, &hr);
                hl = (int32_t)(((int64_t)hl * hall.mix) >> 15);
                hr = (int32_t)(((int64_t)hr * hall.mix) >> 15);
            }
            int32_t v2[2] = {x[0] + wet[0] + hl, x[1] + wet[1] + hr}, pk = 0;

            /* ---- the DC blocker and the limiter: under LIM_T it touches nothing */
            for (uint32_t k = 0; k < 2u; k++) {
                int32_t v = clampi(v2[k], -200000, 200000);
                out_dc[k] += v - (out_dc[k] >> 10);
                v -= out_dc[k] >> 10;
                v2[k] = v;
                if (v < 0) v = -v;
                if (v > pk) pk = v;
            }
            if (pk > lim_env) lim_env += (pk - lim_env) >> 3; else lim_env -= lim_env >> 13;
            int32_t lg = lim_env > LIM_T ? (int32_t)((uint32_t)LIM_T * 32768u / (uint32_t)lim_env) : Q15;
            for (uint32_t k = 0; k < 2u; k++) out[2u * (b + s) + k] += clampi(mul15(v2[k], lg), -LIM_CEIL, LIM_CEIL);
        }
        static uint32_t win;
        win += n;
        if (win >= 2048u) {
            win = 0;
            out_lev_pub = lim_env;
            lim_pub = lim_env > LIM_T ? (int32_t)((uint32_t)LIM_T * 32768u / (uint32_t)lim_env) : Q15;
        }
    }
}
