# SCORDATURA operator manual

## The idea in one minute

<p align="center"><img src="screenshots/boot.png" width="320" alt="The boot screen: twelve upright bars that should stand on one line and do not quite, one of them coral and far off; SCORDATURA"></p>

*Scordatura* is what string players call it when they tune an instrument "wrong" on purpose.

SCORDATURA lets you do that to a keyboard, note by note. **Every note has four settings of its own**, on the four knobs of HOME:

| Knob | | |
| --- | --- | --- |
| 1 | **TUNE** | Up to a quarter tone flat or sharp |
| 2 | **LFO** | How fast it wavers |
| 3 | **PAN** | Where it stands, left to right |
| 4 | **TONE** | Darker or brighter |

There are sixty notes, five octaves. The C of one octave can be a little flat and the C of the next a little sharp: play both, and
they beat slowly against each other.

The **ARP** and the **SEQ** play your notes with these settings, and you can go on turning the knobs while they run. A **scale**
chooses which notes you play. It never tunes them back.

```
 a key ─► SCALE ─► the note ─► its TUNE, LFO, PAN, TONE ─► FOLD, FM or ANALOG ─► CRUSH ─► ECHO ─► HALL ─► out
 (ARP, SEQ)
```

## The first minute

1. Play a few keys. The FM‑1 is a little out of tune already.
2. **Tap SEL** (HOLD) and play a chord of three notes. Let go: it goes on.
3. Press one of its keys again and turn **knob 1**. Listen to it beat against the others.
4. **Hold HOME** for a moment: chance gives this octave new settings.
5. Too much? **Hold HOME and press OCT−**: back to what it was.
6. **Tap HOME** to see all five octaves, and again to come back.
7. Turn **PRESETS** for other sounds. Your tuning stays.

## The buttons

| Button | What it does |
| --- | --- |
| **HOME** | The notes' settings. Tap again: the keyboard, or all five octaves. **Hold** it there: chance. |
| **OCT− / OCT+** | The octave, 1 to 5. **On HOME, hold OCT+**: this octave is copied to all the others. **Hold OCT−**: it goes back to normal. |
| **HOME and OCT−** | Hold HOME, press OCT−: undo. The same again: redo. |
| **EDIT** | The four knobs of the engine. **Hold** it on its page: DICE, a random sound. |
| **ENV** | ATTACK, DECAY, SUSTAIN, RELEASE. |
| **FX** | CRUSH, ECHO, TIME, HALL. |
| **LFO** | TARGET, SPEED, DEPTH, SHAPE. LFO again: on / off. |
| **ARP** | PATTERN, RATE, RANGE, GATE. ARP again: on / off. |
| **SEQ** | STEP, STEPS, SHIFT, GATE. Hold it on its page: cleared. |
| **GLO** | KEY, SCALE, TEMPO, WIDTH. GLO again: MIDI CH, CONCERT, LOAD, VOICES. On GLO, the keys choose the KEY. |
| **SEL** | **HOLD**: the notes go on after you let go, and new ones add to them. Tap again: they end. |
| **PLAY** | Starts and stops the SEQ. |
| **REC** | Records the SEQ: its page opens. REC again: done. |
| **SAVE** | The eight SLOTS and MORPH. |

| Encoder | |
| --- | --- |
| **SELECT** | The engine: FOLD, FM or ANALOG |
| **ALGORITHM** | The note the knobs turn, without playing it |
| **PRESETS** | Nine sounds. They leave the notes' settings alone. |

**Eight notes** can sound at once. A ninth takes the place of one you have let go, or else of the oldest.

## HOME: the keyboard

<p align="center"><img src="screenshots/home.png" width="320" alt="HOME: the note D#3 in coral at the top with TUNE, LFO, PAN and TONE; one octave of a keyboard, each key with four small pictures; the notes that sound are amber"></p>

One octave of the keyboard. It is the one in the middle of the FM‑1's own keys, until you press a key in the octave beside it:
then the screen goes there.

- **Coral**: the note the knobs turn. It is the key you pressed last, or the one you chose with **ALGORITHM**.
- **Amber**: a note that sounds, whoever plays it: you, HOLD, the ARP, the SEQ or MIDI. The five lines above the keyboard are the
  five octaves: an amber one has a note sounding in it.
- **Bright keys** are in the scale. **Dark keys** are not: they play the nearest note that is, with that note's settings. So the
  bright keys are the ones to adjust. The small coral mark is the root.

On every bright key, from top to bottom, in the order of the knobs:

| | |
| --- | --- |
| **TUNE** | A bar over the line (sharp) or under it (flat) |
| **LFO** | Longer is faster, and it blinks at its rate. Empty: off. |
| **PAN** | A dot, left to right |
| **TONE** | Fuller is brighter |

**Several keys at once**: hold two or more keys and turn a knob. They all move, each from where it is.

**Changing the scale loses nothing.** A dark key keeps its settings and has them again when a scale brings it back.

### All five octaves

<p align="center"><img src="screenshots/home2.png" width="320" alt="HOME, page 2: four strips, one for each knob, with all sixty notes; the notes that sound stand in amber columns"></p>

**Tap HOME** again. A strip for each knob, with all sixty notes. The notes that sound stand in an amber column, and a coral mark at
the bottom shows the one the knobs turn. On this page, chance and back to normal are for all five octaves at once.

### Chance, copy, back to normal, undo

| | On the keyboard | On the page with all octaves |
| --- | --- | --- |
| **Hold HOME** | Chance: new settings for this octave | for all of them |
| **Hold OCT+** | This octave, copied to all the others | the same |
| **Hold OCT−** | This octave back to normal: 0, off, middle, 0 | all of them |
| **Hold HOME, press OCT−** | Undo the last of these (or a loaded SLOT, or a MORPH) | the same |

Chance leaves most notes only a little out of tune, and now and then one far off.

A quick way to work: tune one octave, hold OCT+ to copy it, and then change only the notes you want different.

## SAVE: eight slots, and MORPH

<p align="center"><img src="screenshots/save.png" width="320" alt="SAVE: eight small boxes, slot 1 coral and slot 3 amber with their tunings in them, a line with a dot between them; SLOT 1, MORPH TO 3, MORPH 60%, TIME 1.8 S"></p>

A SLOT keeps the settings of all sixty notes.

- **Tap SAVE** to open the page, choose the **SLOT** with knob 1, and **tap SAVE again** to keep your settings in it. If there is
  something in it already, SCORDATURA asks: tap once more within three seconds.
- **Hold SAVE** on its page to load the SLOT.

Saving also keeps the sound, the SEQ and the GLO settings as they are now: SCORDATURA starts with them the next time.

| Knob | | |
| --- | --- | --- |
| 1 | **SLOT** | Which one, 1 to 8 |
| 2 | **MORPH TO** | Another one |
| 3 | **MORPH** | From SLOT (0 %) to MORPH TO (100 %), for all the settings of all the notes |
| 4 | **TIME** | How long it takes to get there: **BY HAND**, or up to a minute |

Set TIME to twenty seconds, turn MORPH to 100 % and let the SEQ play: the whole keyboard slides from one tuning into the other.
Go to HOME to watch it. Both slots need something in them.

## EDIT: three engines

**SELECT** picks the engine. None of the three is out of tune by itself, so what you hear beating is your own tuning. A note that is
sounding keeps the engine it started with.

### FOLD

<p align="center"><img src="screenshots/edit-fold.png" width="320" alt="EDIT FOLD: a wave with folds in it, and in amber the same wave with more folds, as the note starts; FOLD 20%, SHAPE 24%, SNAP 52%, FALL"></p>

A pure sine wave, pushed until it folds back on itself, like paper. No folds: soft and round. Many: bright and rich. The white wave is
the sound as it settles; the amber one is how SNAP starts it.

| Knob | | |
| --- | --- | --- |
| 1 | **FOLD** | How much it is folded |
| 2 | **SHAPE** | **EVEN**, or pushed to one side: fuller |
| 3 | **SNAP** | How many more folds each note starts with |
| 4 | **FALL** | How fast those go |

A pluck: some SNAP, a short FALL, and a low SUSTAIN on ENV. A pad: no SNAP, a slow ATTACK, and the LFO on FOLD.

### FM

<p align="center"><img src="screenshots/edit-fm.png" width="320" alt="EDIT FM: two waves, one white and one amber; RATIO 1.41, BRIGHT 52%, FALL 344 MS, BELL 20%"></p>

| Knob | | |
| --- | --- | --- |
| 1 | **RATIO** | 0.5 to 11. Whole numbers are sweet, 1.41 and 3.5 are metal. |
| 2 | **BRIGHT** | From almost a sine to a snarl |
| 3 | **FALL** | How fast the brightness goes |
| 4 | **BELL** | A small bell at the start of the note |

### ANALOG

<p align="center"><img src="screenshots/edit-analog.png" width="320" alt="EDIT ANALOG: a saw wave, a filter's curve; WAVE SAW, CUTOFF 46%, RESO 20%, SWEEP 30%"></p>

| Knob | | |
| --- | --- | --- |
| 1 | **WAVE** | TRIANGLE, SAW, SQUARE, SQUARE + SUB, SAW + SUB (the SUB is an octave lower), and everything between them: each one melts into the next |
| 2 | **CUTOFF** | The filter |
| 3 | **RESO** | Its peak |
| 4 | **SWEEP** | How far it opens at the start of a note. It closes in the DECAY of the envelope. |

## ENV

<p align="center"><img src="screenshots/env.png" width="320" alt="ENV FOLD: ATTACK 5 MS, DECAY 3.8 S, SUSTAIN 100%, RELEASE 192 MS"></p>

ATTACK, DECAY, SUSTAIN and RELEASE, 5 ms to 20 seconds, one envelope for each engine. With HOLD on, a note never falls below about a
third.

## FX

<p align="center"><img src="screenshots/fx.png" width="320" alt="FX: a wave in steps, the echo's repeats, the hall falling away; CRUSH 30%, ECHO 30%, TIME 1/8 DOT, HALL 30%"></p>

| Knob | | |
| --- | --- | --- |
| 1 | **CRUSH** | An old sampler: fewer samples, fewer bits |
| 2 | **ECHO** | Louder, and more repeats. A note's echo stays on its own side. |
| 3 | **TIME** | 1/16, 1/8 T, 1/8, 1/8 DOT, 1/4, at the TEMPO. Turn it while an echo sounds and the pitch bends, as on a tape. |
| 4 | **HALL** | Louder and longer |

## LFO: what every note's LFO does

<p align="center"><img src="screenshots/lfo.png" width="320" alt="LFO, ON: a sine, and four amber dots, each at its own height; TARGET PITCH, SPEED X 1.00, DEPTH 26%, SHAPE SINE"></p>

How fast each note wavers is on HOME. This page says **what** wavers, for all of them. A dot for every note that sounds shows where its
LFO is.

| Knob | | |
| --- | --- | --- |
| 1 | **TARGET** | **PITCH**, **TONE**, **VOLUME**: for every engine. **FOLD**: the FOLD engine only. **RATIO**: FM only. **CUTOFF**, **WAVE**: ANALOG only. |
| 2 | **SPEED** | All the LFOs together, a quarter of their speed to four times |
| 3 | **DEPTH** | How far |
| 4 | **SHAPE** | SINE, TRIANGLE, SQUARE, RANDOM (steps) or WALK (it drifts) |

**FOLD** opens and closes the folds, each note at its own speed. **RATIO** walks through FM's list of ratios: it rests on each one and slides quickly to the next. The more **BRIGHT** (EDIT), the more
you hear of it. **CUTOFF** opens and closes the filter by up to four octaves. **WAVE** glides through the waves. If the engine you play does
not have the target, the line at the bottom of the page says so.

An LFO starts with its note, so two notes at the same rate still go their own ways. Press LFO again to switch them all on or off.

## ARP

<p align="center"><img src="screenshots/arp.png" width="320" alt="ARP, ON: a small keyboard of five octaves with every note's tuning over it, one note lit; PATTERN UP, RATE 1/8, RANGE 2 OCTAVES, GATE 60%"></p>

It plays the keys you hold. The picture shows where, with the tuning of each note above the keyboard.

| Knob | | |
| --- | --- | --- |
| 1 | **PATTERN** | UP, DOWN, UP AND DOWN, AS PLAYED, RANDOM, CHORD |
| 2 | **RATE** | 1/2 .. 1/32, at the TEMPO |
| 3 | **RANGE** | 1 to 4 octaves: each one with its own tuning |
| 4 | **GATE** | How much of each step sounds: up to **TIED** |

Press ARP again to switch it on or off. With **HOLD** on it goes on when you let go, and the next chord takes the old one's place.

## SEQ: 32 steps

<p align="center"><img src="screenshots/seq.png" width="320" alt="SEQ, PLAY: eight boxes with notes; STEP 1/8, STEPS 8, SHIFT OFF, GATE 80%"></p>

1. Press **REC** (it blinks; the SEQ page opens).
2. Play your notes, one by one. Keys held together are one step, up to four notes. **SEL** adds a rest.
3. Press **REC** again, then **PLAY**.

| Knob | | |
| --- | --- | --- |
| 1 | **STEP** | How long each step is |
| 2 | **STEPS** | How many (turn it down to trim the end) |
| 3 | **SHIFT** | The whole SEQ up or down, in steps of the scale. Other notes, so other settings: the same melody with another character. |
| 4 | **GATE** | How much of each step sounds |

The SEQ keeps only the keys. Their settings are read as they play, so go to HOME while it runs: the amber keys show what is playing.
You can play over it. **Hold SEQ** on its page to clear it.

## GLO: the key and the scale

<p align="center"><img src="screenshots/glo.png" width="320" alt="GLO: C MINOR, a keyboard with the scale's notes lit; KEY C, SCALE MINOR, TEMPO 100 BPM, WIDTH 100%"></p>

| Knob | | |
| --- | --- | --- |
| 1 | **KEY** | The root. Or press a key while GLO is open. |
| 2 | **SCALE** | 55 scales. For every key as it is: CHROMATIC. |
| 3 | **TEMPO** | 40 to 240 BPM, for the ARP, the SEQ and the ECHO. A MIDI clock takes over when one comes in. |
| 4 | **WIDTH** | How far PAN goes, down to **MONO** |

<p align="center"><img src="screenshots/glo2.png" width="320" alt="GLO, page 2: MIDI CH OMNI, CONCERT A = 440, LOAD, VOICES 8"></p>

**GLO again**: **MIDI CH** (OMNI or 1 to 16), **CONCERT** (the whole instrument up or down by up to 50 cents), and two readings:
**LOAD** is how much of its time the chip needs for the sound; **VOICES** is normally 8. If the chip runs short of time it goes down
to 6 or 4 by itself, until you switch the FM‑1 off and on.

## PRESETS

| FOLD | FM | ANALOG |
| --- | --- | --- |
| **PAPER**: a soft pluck | **GLASS KEYS**: a soft electric piano | **SOFT FLOOR**: a slow pad |
| **SLOW ORIGAMI**: a pad; every note folds and unfolds by itself | **TIN BELLS**: metal | **SMALL ROOM BASS**: short and round |
| **CREASES**: short, sharp, for the ARP | **WORN TAPE**: it swells and drifts | **CROOKED LEAD**: a square with vibrato |

A **\*** after the name: you have changed it.

## MIDI

Notes in (on MIDI CH) play with velocity and with their settings; the keys go out as plain notes. Pitch wheel: two semitones. **CC 1**
(mod wheel): LFO depth. **CC 20**: CRUSH. **CC 21**: ECHO. **CC 22**: HALL. **CC 23**: MORPH. **CC 64**: sustain pedal. CC 7: the volume.
Program change 1 to 9: the presets. A MIDI clock sets the TEMPO; its START and STOP run the SEQ.
