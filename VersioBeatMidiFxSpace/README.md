# VersioBeatMidiFxSpace (v3, 2026-12-02)

FX SPACE with a **SEND** for the Noise Engineering Versio. The input always goes through a light **tint** (HPF + a little chorus / flanger / phaser / pulse). SEND feeds the big FX: mostly reverbs, granular clouds and short tape echoes. No kick and no USB MIDI any more.

```
IN -> TINT (always on) --+--> x SEND (K5 + CV 6) -> ENGINE -> FILTER A -> x pulse --+
                         +----------------------------- dry --------------------------+-> FILTER B -> TIME FX -> DRIVE -> VCA -> OUT
```

Firmware: `build/VersioBeatMidiFxSpace.bin`, a bootloader build flashed the same way as before (`make program-dfu`). DSP: `common/FxSpaceEngine3.h`. The v1 sound is in `common/FxSpaceEngine.h`, which VersioBeatMidiFxSpaceDub still uses.

## K0 (+ CV 1): 128 combinations
K0 has 128 steps: **8 engines × 16 tints**. The engine changes every 16 steps, and each step inside those 16 changes the tint. The tints are in Gray-code order, so the next step switches exactly one light FX on or off.

| K0 range | Engine | K1 | K2 | Time FX (button) |
|---|---|---|---|---|
| 0–12 % | HALL (reverb + chorus) | decay | chorus depth | tape |
| 12–25 % | SHIMMER | decay | shimmer | data bend |
| 25–37 % | HPF-VERB (airy, no lows) | decay | HPF 150 Hz–3 kHz | tape |
| 37–50 % | REV-VERB (tail played backwards) | decay | chunk | data bend |
| 50–62 % | GRAIN (grains with octaves up/down → reverb) | decay | grain size 40–300 ms | tape |
| 62–75 % | CLOUD (grains near pitch, some reversed, + their reverb) | decay | grain size | data bend |
| 75–87 % | TAPE (short echo; time moves bend the pitch like tape, slow wow) | time (≤ 0.7 s) | feedback | tape |
| 87–100 % | DUB (short band-passed echo) | time (≤ 0.7 s) | feedback | data bend |

Tint bits: CHORUS, FLANGER, PHASER, PULSE (tremolo with a little auto-pan). All four always run, so turning one on or off is only a 4 ms fade. The HPF is always on (30–165 Hz, higher on later engines) and drifts slowly.

**Switching is immediate.** Engines in the same family (the 6 reverb/grain engines, or the 2 echoes) swap with a 3 ms dip, and the tail in the buffers carries on. When you change family, the old engine keeps running on the input for 20 ms while it fades. The left-behind buffers are cleared in the background. If you go back before that is done, the clear stops and the engine starts again at once.

## Controls
| | |
|---|---|
| K1 / K2 | FX A / FX B (see the table) |
| K3 | FILTER (cutoff) |
| K4 | MOD DEPTH (filters + how much the wet dips) |
| **K5 + CV 6** | **SEND**. At 0 you hear only the tint. Turning it up feeds the engine and makes every modulation faster, but never faster than 1 cycle per second. **CV 6 is the pulse input:** an envelope or LFO there pulses the send of every engine. |
| K6 | RESONANCE + SIDECHAIN depth (one knob, both rise together) |
| SW0 | MOD SPEED range: SLOW (120 s → 8 s per cycle as SEND goes up) · MID (30 s → 2 s) · FAST (8 s → 1 s). With a clock, these follow the tempo (the figures are at 120 BPM). |
| SW1 | MOD SHAPE: SWEEP · PUMP (a pulse per cycle) · STEPS (random, gliding) |
| GATE | clock; without it, the beat tracked from the input, else free times |

## Button
- **Tap (2 or more taps):** tap tempo. The tapped time becomes the **global time** for 32 beats: delay times, reverse chunks, the pulse, the time FX and the modulation speed all follow it. The FX pulse on the taps and the time FX plays them, fading out over the last 8 beats. Then everything goes back to the GATE clock.
- **Sidechain (always on, depth = K6, shared with resonance):** IN L is the key (a kick or other drum). OUT L = IN L through the whole FX chain, untouched by the ducking. OUT R = IN R through the FX, ducked by IN L's envelope (Kickain-like: 2 ms attack, release about 1/3 beat with a clock, 180 ms without, up to -30 dB, level-independent). LED 3 glows magenta while ducking.
- **Hold (> 0.3 s):** RANDOM + PULSE + TIME FX until you let go. On every beat, new random K1, K2, filter, reso, depth, send and tint values glide in (80 ms). The FX wet is gated per beat and each beat throws the input into the send. On release, everything glides back to the knobs in about 0.5 s.
- **TIME FX**, on the whole mix, one action per beat, more often the further it is on:
  - **Tape** rows: STOP (slows to a halt), WOW (a slow pitch dip), REWIND.
  - **Data bend** rows: STUTTER (a 1/16–1/4 beat loop), CRUSH (3–6 bits, reduced sample rate), REVERSE.
- Hold the button at power-up for the bootloader, as before.

## LEDs
0 engine colour (flashes white on each beat while held) · 1 filter mod · 2 tint (red = flanger, green = chorus, blue = phaser; it pulses when PULSE is on; dim white = HPF only) · 3 send (teal) + beat (white while tapped). LED 1 flashes red on CPU overload.

## Level
`FXS_NORMALIZE`: the output RMS follows the input RMS (±12 dB, about 1 s).

## Build
```
make            # build/VersioBeatMidiFxSpace.bin
```
118 kB in SRAM (129 kB before, with MIDI), 7.1 MB SDRAM. Builds clean. Not tested on the PC or on hardware yet. `index.html` still describes the old version.
