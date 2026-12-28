#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""SCORDATURA's sound check: the firmware on the computer (the host build), driven through the FM-1's panel. Needs numpy.

  python3 tests/sound_check.py [--level]      (--level: measure the engines' loudness and write it into scordatura.h)

  PITCH     every engine in tune when every note is at 0
  TUNE      a note tuned by hand is off by exactly that much, only in its own octave, and a scale does not bring it back
  LOUDNESS  the three engines even along the keyboard
  PAN, TONE, LFO   a note's own; RATIO, CUTOFF and WAVE moved by it; WAVE turned without a click
  SEQ       a turn of TUNE is heard while the SEQ plays
  HOLD      every engine goes on for 15 s after the key; SEL again: it ends
  EFFECTS, ARP, PRESETS, WORST (eight voices, everything up: under the ceiling)
The WAVs: build/host/check/."""
import math
import re
import subprocess
import sys
import wave
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "build/host/check"
FS = 44100
OCT_DN, OCT_UP, FX, SEL, ENV, LFO, EDIT, GLO, HOME, SAVE = range(10)
E_SEL, E_ALG, K1, K2, K3, K4, E_PRE = range(7)
ARP_B, SEQ_B, PLAY, REC = 10, 11, 12, 13
A1 = 1 << 4
fails = []


def build(name, *defs):
    OUT.mkdir(parents=True, exist_ok=True)
    subprocess.run(["cc", "-O2", "-Wall", "-Wno-unused-function", "-DDINGHY_HOST", '-DAPP_VER="check"', *defs, "-Ifirmware/hal",
                    "-Ifirmware/src", "-Ifirmware/gen", "-o", str(OUT / name), "firmware/src/dinghy.c"], cwd=ROOT, check=True)


def run(name, lines, end, exe="dinghy"):
    script = OUT / f"{name}.txt"
    script.write_text("\n".join([*lines, f"{end} end"]) + "\n")
    subprocess.run([str(OUT / exe), str(OUT / name), str(script)], cwd=ROOT, check=True, capture_output=True)
    with wave.open(str(OUT / f"{name}.wav")) as w:
        return np.frombuffer(w.readframes(w.getnframes()), "<i2").reshape(-1, 2).astype(float)


def seg(a, t0, t1):
    return a[int(t0 * FS):int(t1 * FS)].mean(1)


def db(x):
    return 20 * math.log10(float(np.sqrt(np.mean(x * x))) / 16384 + 1e-9) if len(x) else -180.0


def loud(x):
    """A-weighted, the loudest 200 ms, in dB."""
    f = np.fft.rfftfreq(len(x), 1 / FS)
    a = 12194**2 * f**4 / ((f**2 + 20.6**2) * np.sqrt((f**2 + 107.7**2) * (f**2 + 737.9**2)) * (f**2 + 12194**2) + 1e-9)
    y = np.fft.irfft(np.fft.rfft(x) * a * 1.259, len(x))
    y = y[:len(y) // 2205 * 2205].reshape(-1, 2205)
    return 10 * math.log10(float(np.sort((y * y).mean(1))[-4:].mean()) / 16384**2 + 1e-12)


def check(ok, what):
    print(("  ok    " if ok else "  FAIL  ") + what)
    if not ok:
        fails.append(what)


NAMES = ["FOLD", "FM", "ANALOG"]
DRY = [f"100 btn {FX}", f"110 enc {K1} -50", f"120 enc {K2} -50", f"130 enc {K4} -50", f"140 btn {LFO}", f"145 enc {K3} -50"]
CHROMATIC = [f"50 btn {GLO}", f"60 enc {K2} -2"]
# HOME's second page, OCT- held: every note back to 0. Then a page that leaves HOME alone (FX)
FLAT = [f"200 btn {HOME}", f"210 btn {HOME}", f"220 btndown {OCT_DN}", f"950 btnup {OCT_DN}", f"960 btn {HOME}"]
START = 1100


def engine(e):
    return [f"150 enc {E_SEL} {e}"] if e else []


def freq(x, f0, lo=0.94, hi=1.06, harmonics=4):
    """The pitch near f0, from its strongest low harmonic."""
    n = 1 << 20
    s = np.abs(np.fft.rfft(x * np.hanning(len(x)), n))
    def rng(h):
        return int(f0 * h * lo * n / FS), int(f0 * h * hi * n / FS) + 1
    best = max(range(1, harmonics + 1), key=lambda h: s[slice(*rng(h))].max())
    a, b = rng(best)
    k = a + int(np.argmax(s[a:b]))
    if 0 < k < len(s) - 1:
        y0, y1, y2 = np.log(s[k - 1:k + 2] + 1e-9)
        k += 0.5 * (y0 - y2) / (y0 - 2 * y1 + y2)
    return k * FS / n / best


def cents(f, note):
    return 1200 * math.log2(f / (440 * 2 ** ((note - 69) / 12)))


def along(e, extra=()):
    """Every fourth key in five octaves: (time, note) and the sound."""
    lines, t, plan = [*CHROMATIC, *DRY, *engine(e), *FLAT, *extra], START + 500, []
    lines += [f"{START} btn {OCT_DN}", f"{START + 50} btn {OCT_DN}"]
    for octave in range(5):
        if octave:
            lines.append(f"{t - 200} btn {OCT_UP}")
        for k in range(12, 24 if octave < 4 else 27, 4):
            lines += [f"{t} keys {1 << k}", f"{t + 1000} keys 0"]
            plan.append((t / 1000, 17 + 12 * octave + k))
            t += 2200
        t += 300
    return run(f"along{e}", lines, t), plan


def pitch_and_loudness(write=False):
    print("PITCH, LOUDNESS")
    level = {}
    for e, name in enumerate(NAMES):
        a, plan = along(e, [f"160 btn {EDIT}", f"164 enc {K3 if e == 0 else K4} -50", f"166 btn {ENV}", f"167 enc {K3} 50"])   # (no snap, no bell, no sweep; SUSTAIN up)
        worst = max((abs(cents(freq(seg(a, t + 0.15, t + 0.95), 440 * 2 ** ((n - 69) / 12)), n)), n) for t, n in plan)
        check(worst[0] < 4, f"{name} in tune, F1 .. G6: the worst {worst[0]:.1f} cents off (MIDI {worst[1]})")
        level[e] = {n: loud(seg(a, t, t + 0.95)) for t, n in plan}
    if write:
        want = {n: -25 - 0.05 * abs(n - 60) for n in level[0]}   # (FM, almost a sine: 1.5 dB less, and no more than a bass can take)
        path = ROOT / "firmware/src/scordatura.h"
        src = path.read_text()
        i, j = src.index("/*LEV*/"), src.index("/*END*/")
        old = [[int(v) for v in re.findall(r"\d+", ln)] for ln in src[i + 7:j].strip().splitlines()]
        rows = []
        for e in range(3):
            ns = sorted(level[e])
            gain = np.interp([29 + 12 * k for k in range(7)], ns, [want[n] - level[e][n] - (1.5 if e == 1 else 0) for n in ns])
            rows.append([max(200, min(9500 if e == 1 else 24000, round(old[e][k] * 10 ** (gain[k] / 20)))) for k in range(7)])
        src = src[:i + 7] + "\n" + "".join("    {" + ", ".join(map(str, r)) + "},\n" for r in rows) + src[j:]
        path.write_text(src)
        print(rows)
        return
    spread = {n: max(level[e][n] for e in range(3)) - min(level[e][n] for e in range(3)) for n in level[0] if n >= 41}
    n = max(spread, key=spread.get)
    check(spread[n] < 6, f"the three engines within {spread[n]:.1f} dB of each other on any note from F2 (the widest: MIDI {n})")


def tune():
    print("TUNE")
    t0 = START
    for e, name in enumerate(NAMES):
        # C3 (key 7) + 37 cents; its octave above (key 19) stays; then D HIJAZ, in which C is a note too
        lines = [*CHROMATIC, *DRY, *engine(e), *FLAT, f"{t0} btn {HOME}", f"{t0 + 100} keys 0x80", f"{t0 + 200} keys 0", f"{t0 + 250} enc {K1} 37",
                 "3000 keys 0x80", "4500 keys 0", "7000 keys 0x80000", "8500 keys 0",
                 f"9000 btn {GLO}", f"9010 enc {K2} 28", f"9020 enc {K1} 2", f"9030 btn {FX}", "11000 keys 0x80", "12500 keys 0"]
        a = run(f"tune{e}", lines, 14000)
        got = [cents(freq(seg(a, t, t + 1.2), f), n) for t, n, f in ((3.2, 48, 130.81), (7.2, 60, 261.63), (11.2, 48, 130.81))]
        check(abs(got[0] - 37) < 3 and abs(got[1]) < 3 and abs(got[2] - 37) < 3,
              f"{name}: C3 tuned +37: {got[0]:+.1f}; C4 left alone: {got[1]:+.1f}; C3 in another scale: {got[2]:+.1f} cents")


def own():
    print("PAN, TONE, LFO")
    base = [*CHROMATIC, *DRY, *FLAT, f"{START} btn {HOME}", f"{START + 100} keys 0x80", f"{START + 200} keys 0"]
    a = run("pan", [*base, f"{START + 250} enc {K3} -25", "3000 keys 0x80", "3800 keys 0", "6000 keys 0x800", "6800 keys 0"], 8000)
    s = a[int(3.1 * FS):int(3.7 * FS)]
    m = a[int(6.1 * FS):int(6.7 * FS)]
    check(np.abs(s[:, 1]).max() < 0.01 * np.abs(s[:, 0]).max() and abs(np.abs(m[:, 0]).max() / np.abs(m[:, 1]).max() - 1) < 0.02, "PAN L 100: only on the left; the next key in the middle")
    for e, name in enumerate(NAMES):
        c = []
        for d in (-25, 0, 25):
            a = run("tone", [*base, *engine(e), *([f"{START + 210} btn {EDIT}", f"{START + 220} enc {K1} 12", f"{START + 230} btn {HOME}"] if e == 0 else []), f"{START + 250} enc {K4} {d}", "3000 keys 0x80", "3800 keys 0"], 4200)
            x = seg(a, 3.05, 3.7)
            p = np.abs(np.fft.rfft(x * np.hanning(len(x)))) ** 2
            f = np.fft.rfftfreq(len(x), 1 / FS)
            c.append(float((p * f).sum() / p.sum()))
        check(c[0] < 0.97 * c[1] and c[2] > 1.05 * c[1], f"TONE on {name}: darker, as it is, brighter: {c[0]:.0f}, {c[1]:.0f}, {c[2]:.0f} Hz")
    # VOLUME as the LFO's target: how fast it goes
    for turns, hz in ((40, lfo_hz(80)), (45, lfo_hz(90))):
        lines = [*base, *engine(2), f"{START + 210} btn {LFO}", f"{START + 220} enc {K1} -3", f"{START + 225} enc {K1} 2", f"{START + 230} enc {K3} 50", f"{START + 240} btn {ENV}",
                 f"{START + 242} enc {K3} 50", f"{START + 244} btn {HOME}", f"{START + 250} enc {K2} {turns}", "3000 keys 0x80", "9000 keys 0"]
        a = seg(run("lfo", lines, 9500), 4, 8.9)
        x = np.abs(a[:len(a) // 441 * 441]).reshape(-1, 441).mean(1)
        x = x - x.mean()
        f = np.fft.rfftfreq(1 << 15, 0.01)
        got = f[np.argmax(np.abs(np.fft.rfft(x * np.hanning(len(x)), 1 << 15)))]
        check(abs(got / hz - 1) < 0.04, f"LFO at {hz:.2f} Hz: {got:.2f} Hz")


def targets():
    print("LFO TARGETS, WAVE")
    base = [*CHROMATIC, *DRY, *FLAT, f"{START} btn {HOME}", f"{START + 100} keys 0x80", f"{START + 200} keys 0"]
    slow = [f"{START + 250} enc {K2} 38"]       # 3.3 Hz
    def moves(e, target, depth):
        a = run("target", [*base, *engine(e), *slow, *([f"{START + 260} btn {EDIT}", f"{START + 270} enc {K2} 20"] if e == 1 else []), f"{START + 300} btn {LFO}", f"{START + 310} enc {K1} -9", f"{START + 320} enc {K1} {target}", f"{START + 330} enc {K3} {depth}",
                           f"{START + 340} btn {ENV}", f"{START + 350} enc {K3} 50", "3000 keys 0x80", "6000 keys 0"], 6500)
        x = seg(a, 3.5, 5.8)
        fr = x[:len(x) // 2048 * 2048].reshape(-1, 2048) * np.hanning(2048)
        p = np.abs(np.fft.rfft(fr)) ** 2 + 1e-9
        p /= p.sum(1, keepdims=True)
        return float(np.abs(p - p.mean(0)).sum(1).mean()), np.abs(np.diff(x)).max() / np.abs(x).max()
    for name, e, target in (("FOLD", 0, 3), ("RATIO", 1, 4), ("CUTOFF", 2, 5), ("WAVE", 2, 6)):
        (off, _), (on, step) = moves(e, target, -50), moves(e, target, 40)
        check(on > 3 * off + 0.1, f"{name} on {NAMES[e]}: the sound moves ({off:.2f} without, {on:.2f} with)")
        other, _ = moves(0 if e == 1 else 1, target, 40)
        still, _ = moves(0 if e == 1 else 1, target, -50)
        check(abs(other - still) < 0.02, "  and another engine does not hear it")
    # a turn of WAVE from one end to the other: no jump bigger than the waves' own (dark: the filter closed a little)
    lines = [*base, *engine(2), f"{START + 300} btn {ENV}", f"{START + 310} enc {K3} 50", f"{START + 320} btn {EDIT}", f"{START + 330} enc {K1} -60", f"{START + 340} enc {K4} -50",
             f"{START + 350} enc {K2} -8", "3000 keys 0x80"]
    lines += [f"{3500 + 60 * i} enc {K1} 1" for i in range(40)] + ["7500 keys 0"]
    x = seg(run("wave", lines, 8000), 3.2, 7)
    lv = [db(x[int(t * FS):int((t + 0.2) * FS)]) for t in np.arange(0, 3.5, 0.2)]
    d2 = np.abs(np.diff(x, 3))
    still = max(d2[:int(0.25 * FS)].max(), d2[-int(0.8 * FS):].max())
    check(max(lv) - min(lv) < 9, f"WAVE from end to end: the level within {max(lv) - min(lv):.1f} dB")
    mid = d2[int(0.3 * FS):-int(0.8 * FS)].max()
    check(mid < 4 * still, f"  and no clicks on the way ({mid / still:.1f} x the waves' own edges)")


def lfo_hz(code):
    return 0.05 * 240 ** ((code - 1) / 99)


def live():
    print("SEQ, live")
    lines = [*CHROMATIC, *DRY, *engine(2), *FLAT, f"{START} btn {ENV}", f"{START + 10} enc {K3} 50", f"{START + 100} btn {REC}", f"{START + 200} keys 0x80", f"{START + 300} keys 0",
             f"{START + 400} btn {REC}", f"{START + 410} enc {K1} -3", f"{START + 420} enc {K4} 10", f"{START + 500} btn {HOME}", f"2000 btn {PLAY}", f"6000 enc {K1} -40", f"10000 btn {PLAY}"]
    a = run("live", lines, 10500)
    c = [cents(freq(seg(a, t, t + 0.9), 130.81), 48) for t in (4.55, 8.15)]
    check(abs(c[0]) < 3 and abs(c[1] + 40) < 3, f"TUNE turned to -40 while the SEQ plays: {c[0]:+.1f}, then {c[1]:+.1f} cents")


def hold():
    print("SILENCE, HOLD")
    a = run("silence", [], 3000)
    check(np.abs(a).max() == 0, "nothing played: silent")
    for e, name in enumerate(NAMES):
        for key in (2, 24):
            a = run(f"hold{e}", [*DRY, *engine(e), f"300 btn {SEL}", f"1000 keys {1 << key}", "1500 keys 0", f"16500 btn {SEL}"], 25000)
            late = [db(seg(a, t, t + 1)) for t in (3, 6, 10, 15)]
            check(min(late) > -42 and max(late) - min(late) < 9, f"{name} goes on after the key: " + ", ".join(f"{v:.0f}" for v in late) + " dB")
            check(db(seg(a, 24, 25)) < -80, "  and ends when HOLD is let go")
    a = run("nohold", ["1000 keys 0x4880", "1500 keys 0"], 14000)
    check(db(seg(a, 13, 14)) < -80, "a chord without HOLD: silent at the end")


def effects():
    print("EFFECTS")
    for k, name, at in ((K2, "ECHO", 1.45), (K4, "HALL", 1.8)):
        lv = []
        for n in (0, 20, 45):
            a = run("fx", [*DRY, f"146 btn {FX}", f"150 enc {k} {n}", f"160 enc {E_SEL} 1", "1000 keys 0x80", "1060 keys 0"], 4000)
            lv.append(db(seg(a, at, at + 0.4)))
        check(lv[0] < lv[1] - 6 and lv[1] < lv[2], f"{name}: after the note " + ", ".join(f"{v:.0f}" for v in lv) + " dB at 0, 40, 90 %")


def onsets(a):
    x = np.abs(a).max(1)
    x = x[:len(x) // 220 * 220].reshape(-1, 220).max(1)
    out, last = [], -99
    for i in range(3, len(x)):
        if x[i] > 900 and x[i] > 2.2 * x[i - 3:i - 1].max() and i - last > 20:
            out.append(i * 220 / FS)
            last = i
    return out


def arp():
    print("ARP")
    a = run("arp", [*DRY, f"160 enc {E_SEL} 1", f"400 btn {ARP_B}", f"450 btn {ARP_B}", f"460 enc {K4} -10", "2000 keys 0x89"], 6000)   # 1/8 at 100 BPM: 300 ms
    d = np.diff(onsets(a))
    check(len(d) >= 11 and abs(d - 0.3).max() < 0.02, f"{len(d) + 1} notes, 1/8 at 100 BPM ({d.mean() * 1000 if len(d) else 0:.0f} ms apart, 300 wanted)")


def presets():
    print("PRESETS")
    for p in range(9):
        lines, t = ([f"100 enc {E_PRE} {p}"] if p else []), 1000
        for keys in (0x4880, 0x1100, 0x12200, 1 << 20 | 1, 0x204080):
            lines += [f"{t} keys {keys}", f"{t + 700} keys 0"]
            t += 900
        a = run(f"preset{p}", lines, t + 16000)
        check(-34 < db(seg(a, 1, t / 1000)) < -10 and db(a[-FS:].mean(1)) < -70, f"factory {p + 1}: {db(seg(a, 1, t / 1000)):.0f} dB, and it ends")


def worst():
    print("WORST")
    top = 0
    for e in range(3):
        lines = [f"100 btn {FX}", f"110 enc {K1} 25", f"120 enc {K2} 50", f"140 enc {K4} 50", *engine(e), f"160 btn {EDIT}", f"170 enc {K3} 50", f"175 enc {K1} 50" if e == 0 else "176 enc 1 0",
                 f"180 enc {K4} 50", f"190 enc {K2} 50", f"300 btn {SEL}"]
        for i in range(8):
            lines += [f"{1000 + 100 * i} keys {1 << (3 * i)}", f"{1050 + 100 * i} keys 0"]
        top = max(top, np.abs(run(f"worst{e}", lines, 12000)).max())
    check(top <= 16001, f"eight held voices, everything up: {top:.0f} of 16000")


build("dinghy")
if "--level" in sys.argv:
    for _ in range(3):
        pitch_and_loudness(True)
        build("dinghy")
pitch_and_loudness()
if "--level" in sys.argv:
    sys.exit(bool(fails))
tune()
own()
targets()
live()
hold()
effects()
arp()
presets()
worst()
print("SOUND CHECK: " + (f"{len(fails)} FAILED" if fails else "all ok"))
sys.exit(bool(fails))
