# SCORDATURA

<p align="center">
  <img src="docs/screenshots/boot.png" width="320" alt="SCORDATURA boot screen: twelve upright bars, one of them coral and far off the line">
  <img src="docs/screenshots/home.png" width="320" alt="HOME: one octave of a keyboard, every key with its tuning, LFO, panning and tone; the notes that sound are amber">
</p>
<p align="center">
  <img src="docs/screenshots/home2.png" width="320" alt="HOME, page 2: all sixty notes in four strips">
  <img src="docs/screenshots/save.png" width="320" alt="SAVE: eight slots and MORPH between two of them">
</p>

> [!WARNING]
> Tested on a real FM-1, but use at your own risk.

SCORDATURA is a synth for the **M‑VAVE FM‑1** that is **out of tune on purpose**. Every note of the keyboard has a tuning, an LFO rate,
a place in the stereo field and a tone of its own. (*Scordatura* is what string players call it when they tune an instrument "wrong"
on purpose.)

- **HOME**: TUNE (up to a quarter tone), LFO, PAN and TONE for each of **60 notes**, on a keyboard that shows them all, your scale, and
  the notes that are sounding.
- The **ARP** and the **SEQ** play the notes with their settings, and follow the knobs while they run.
- **Hold HOME**: chance. **Hold OCT+**: copy this octave to the others. **HOME and OCT−**: undo.
- **8 SLOTS** for your tunings, and **MORPH** to slide from one to another, by hand or in up to a minute.
- Three engines that do not detune themselves: **PIANO** (a prepared piano: felt, rubber, screws, coins), **FM**, **ANALOG** (its waves
  melt into each other). The notes' LFOs move PITCH, TONE, VOLUME, FM's RATIO, or ANALOG's CUTOFF and WAVE.
- **SEL**: HOLD. **CRUSH**, a stereo **ECHO**, **HALL**, 55 scales, MIDI.

**[The operator manual](docs/OPERATOR-MANUAL.md)** has every page, with pictures.

## Install

1. Download `scordatura-VERSION.fwsc` from the [releases](https://github.com/jaak-stjaaques/Scordatura/releases).
2. Install it with M‑VAVE's M‑UPGRADE, or from a browser with [The Firmware Hub](https://thefirmwarehub.com/).

To go back, install any other firmware the same way. If the FM‑1 does not start, hold **OCT−** while you switch it on: the
updater still works there. (The `-smk37` files are for the M‑Vave SMK‑37 keyboards; SCORDATURA has not been tried on one.)

## Build

GitHub builds every pull request and every push to `main` (`.github/workflows/release.yml`), runs the tests, and leaves the
package on the branch `build` (for a pull request: `build-` and its name). A release is a pull request that raises the
version and adds to the changelog: merging it tags it and publishes the release.

On your own computer: `sh tests/run_host.sh` runs the firmware without an FM‑1 (screens and sound in `build/host/`);
`python3 tests/sound_check.py` checks the sound.

## Credits

SCORDATURA is written on [Dinghy](https://github.com/zvenson/dinghy) by zvenson (its platform, MIDI, mirror and backup kit),
which carries the [Felucca](https://github.com/hugelton/Felucca) and [SLOOP](https://github.com/isod89/sloop-fm1) platform
work, as [HOCKET](https://github.com/jaak-stjaaques/Hocket) has it. The voices' frame, the string, HOLD, the ARP, the SEQ, the scales,
the hall, the limiter and the look of the pages come from HOCKET and the firmwares before it. The screen font is
[IBM Plex Mono](https://github.com/IBM/plex).

The firmware is distributed under [GPL-3.0-only](LICENSE). The [full credits](LICENSING.md) keep the upstream notices and
list the separately licensed assets.
