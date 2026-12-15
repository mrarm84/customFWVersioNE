# VersioBeatMidiFxLessMod (2026-12-02)

**SIDECHAIN first, plus one plain FX with almost no modulation**, for the Noise Engineering Versio. Only CHORUS moves by itself; FLANGER drifts very slowly when K2 is up. Everything else holds still.

```
IN --+------------------------------------------ dry --+
     +--> FX (K0) --> TONE (K3) --> [FREEZE] --- wet --+--> DRY/WET (K4) --> SIDECHAIN --> drive / VCA --> OUT
```

Firmware: `build/VersioBeatMidiFxLessMod.bin`, a bootloader build flashed the same way as before (`make program-dfu`). DSP: `common/FxLessModEngine.h`.

## K0 (+ CV 1): the FX
| K0 | FX | K1 | K2 |
|---|---|---|---|
| 0–12 % | **FOLD**: smooth sine wavefolder, 2× oversampled | fold (drive) | symmetry (adds even harmonics) |
| 12–25 % | **COMB**: feedback comb, tuned in semitones | pitch 30 Hz–1.5 kHz | feedback (and darker as it rises) |
| 25–37 % | **RESO**: 4 resonators per side on a fifth chord (1, 1.5, 2, 3) | pitch 40 Hz–1 kHz (semitones) | decay 0.08–4 s + brightness |
| 37–50 % | **FLANGER**: a fixed comb set by hand | delay 0.25–8 ms | feedback + a slow drift (16 s per cycle) |
| 50–62 % | **CHORUS**: 2 voices per side | depth | rate 0.03–1 Hz |
| 62–75 % | **ECHO**: plain stereo echo, darker each repeat | time | feedback |
| 75–87 % | **ECHO-VERB**: dark echoes into a diffuse reverb | time | feedback + reverb size |
| 87–100 % | **VERB**: the StarLab reverb, wet only | decay | pre-delay 0–150 ms |

ECHO times: with a clock (GATE, tap tempo, or the beat tracked from the input) K1 picks 1/4, 1/3, 1/2, 2/3, 3/4, 1, 1.5 or 2 beats, max 1.3 s. Without a clock, K1 sets 50 ms–1.2 s freely.

**Switching:** every FX runs all the time, so CPU use stays the same and no buffers need clearing. The new FX fades in over 10 ms. ECHO, ECHO-VERB, VERB, COMB and RESO stop getting input but keep ringing out with the settings they had (a spill-over that fades over a few seconds). FOLD, FLANGER and CHORUS fade out in 10 ms.

## Controls
| | |
|---|---|
| K3 | TONE: a low-pass on the wet, 250 Hz–20 kHz |
| **K4** | **DRY/WET** (equal power). At 0 you hear only the dry signal, **still sidechained**. |
| **K5 + CV 6** | **SIDECHAIN depth**, down to -30 dB. The key is normalised to its own peak, so any kick level ducks fully. |
| **K6** | **SIDECHAIN release**, 30 ms–1 s (noon ≈ 170 ms) |
| SW0 KEY | **THRU** (as before): IN L is the key and also goes through the FX to OUT L, which is never ducked; only OUT R is ducked. **KEY**: IN L is only the key; IN R goes through the FX to both outs, and both are ducked. **GATE**: the GATE jack pings the duck (2 ms attack, K6 release); IN L and IN R are a stereo input, and both outs are ducked. |
| SW1 DUCKS | **ALL**: dry and wet. **FX**: only the wet, so the FX pump and the dry stays steady. **DRY**: only the dry, so the FX fill the gaps between the kicks. |
| GATE | clock (and the key in GATE mode). Without it, the beat is tracked from the input; otherwise free times. |

## Button
- **Taps (2 or more):** tap tempo for 32 beats (echo times and the freeze length), then back to the clock.
- **Hold (> 0.3 s): FREEZE.** The wet loops its last beat (0.1–1.3 s, 0.5 s with no clock), with a 10 ms crossfade at the seam. The dry and the sidechain keep going. On release it fades back over 30 ms.
- Hold the button at power-up for the bootloader, as before.

## LEDs
0 FX colour (FOLD orange, COMB yellow, RESO lime, FLANGER pink, CHORUS mint, ECHO sky, ECHO-VERB violet, VERB blue) · 1 wet level (amber; red flashes = CPU overload) · 2 DRY/WET (green; white while frozen) · 3 sidechain ducking (magenta) + beat.

## Level
The output level follows the input level (±12 dB, about 1 s). After that come a gentle drive and a VCA compressor. Both take their gain from the unducked mix, so they never undo the ducking.

## Build
```
make            # build/VersioBeatMidiFxLessMod.bin
```
109 kB in SRAM, 4.4 MB SDRAM. Builds clean. Not tested on the PC or on hardware (as asked).
