# VersioBeatMidiFxStack3 (2026-12-04)

FxStack2 with the BENDER slot as a **digital glitch data bender**: digital noises and glitches, hard edges on purpose. DSP: `common/FxStackEngine3.h`, firmware `build/VersioBeatMidiFxStack3.bin`.

**DATA BENDER (K0 0–14 %):** **K1 TIME** = step (clock divisions 1/8–1 beat; free 40–600 ms). **K2 GLITCH**: each step is split into 1–8 sub-steps (more with GLITCH), and each sub-step rolls an event. The chance of LIVE input falls as GLITCH rises:
- STUTTER: a loop of 1/2 to 1/64 of the step (tiny loops buzz)
- SKIP: CD skipping, jumping back every 3–40 ms
- STRIDE: nearest-sample reads at ×2, ×3, ×0.5, ×1.5 or reversed (aliased)
- BUZZ: a 32–600-sample loop held as a digital tone

CORRUPT amount = GLITCH; **SW0 = DECIMATE (raw, down to 3 bits) · DROPOUT (hard gaps + stuck samples) · DESTROY (random bit flips + hard clip)**. K2 CCW = clean. The button burst pushes GLITCH up.

---


The 9in1 effects, retuned, picked by **K0**, and **stacked** on a change. Dual mono and clean (IN L → OUT L, IN R → OUT R; no drive, compressor or sidechain on the output). 

```
IN x --> [held FX] --> [held FX] --> [current FX] --+--> LEVEL --> OUT x
                                                    +--> SPACE (K5) --^
```

## K0 (+ CV 1)
| K0 | Effect | K1 | K2 |
|---|---|---|---|
| 0–14 % | **BENDER**: loops, octave down/up, reverse, tape stop (no bit crush, low-passed) | step (clocked) | how often a step is bent |
| 14–29 % | **TAPE**: slow wow + random drift + a little flutter (≤ ~20 cents, no scratch or pitch jumps); **K4 = FAT** (low shelf, mid scoop, soft top, warm saturation) | wow speed 0.1–1.5 Hz | wobble + flutter depth |
| 29–43 % | **RESO**: 4 resonators on a fifths chord, soft input, smooth limiter | pitch 55–440 Hz (semitones) | ring 0.15–3.7 s |
| 43–57 % | **DELAY** | time (clocked: 1/4 … 2 beats; free 50 ms–1.2 s) | feedback |
| 57–71 % | **REVERB** | decay 1.2–18 s | dark … bright |
| 71–86 % | **CHORUS/PHASER**: 3-voice chorus into a 6-stage phaser | rate 0.03–0.6 Hz | depth of both |
| 86–100 % | **SLICER**: steps rearranged to tempo (reverse, ratchets) | step (clocked) | how many steps deviate |

**Stacking:** when K0 settles on a new effect (40 ms), the one you leave stays in the chain for **50 ms under** the new one (input → old → new), then fades out of it in 50 ms. The new one fades in over 50 ms. Each effect remembers its K1/K2, so a held one keeps its sound. Up to 4 can be stacked. Going back to an effect that is still held: it leaves first (50 ms), then comes back on top.

## Other controls
| | |
|---|---|
| K3 | TONE: low-pass on each effect's wet, 250 Hz–20 kHz |
| K4 | DRY/WET of every stage (TAPE: FAT) |
| K5 + CV 6 | SPACE: a reverb send from the end of the stack |
| K6 | LEVEL: clean gain 0–×2 (×1 at noon) |
| SW0 | DATA BENDER corrupt type: DECIMATE · DROPOUT · DESTROY |
| SW1 | burst release: 0.12 s · 0.35 s · 0.9 s |
| GATE | clock (otherwise the beat is tracked from the input) |
| **Button** | **BURST**: 15 ms up, held while pressed, then the release from SW1. Every stage goes towards full wet, K2 towards max (more bends, wobble, ring, feedback, depth) and the SPACE send opens. |

## LEDs
0 current effect · 1 the effect held under it (fades with it) · 2 burst (white) + beat · 3 output level (red flashes = CPU overload).

## Build
v2 (same day): the first build did not start on the module. Suspected CPU overload: the reverb diffusers and other small, hot buffers were in SDRAM, and every effect ran all the time. They now sit in DTCM, and idle TAPE/CHORUS/RESO only write their buffers. The LEDs glow dim white while the SDRAM is cleared at boot. Old effect held 50 ms (was a bar).
Builds clean (111 kB SRAM, 88 kB DTCM, 9 MB SDRAM). Not tested on PC or hardware.
