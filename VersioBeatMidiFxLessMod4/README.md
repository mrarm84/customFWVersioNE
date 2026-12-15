# VersioBeatMidiFxLessMod4 (2026-12-03)

**v2 changes against FxLessMod:** FOLD and RESO no longer pop, CHORUS is now an ensemble you can clearly hear, and VERB is lusher. Details are under "What changed in v2" below.

**SIDECHAIN first, plus one plain FX with almost no modulation**, for the Noise Engineering Versio. Only CHORUS moves by itself; FLANGER drifts very slowly when K2 is up. Everything else holds still.

```
IN --+------------------------------------------ dry --+
     +--> FX (K0) --> TONE (K3) --> [FREEZE] --- wet --+--> DRY/WET (K4) --> SIDECHAIN --> drive / VCA --> OUT
```

Firmware: `build/VersioBeatMidiFxLessMod4.bin`, a bootloader build flashed the same way as before (`make program-dfu`). DSP: `common/FxLessModEngine4.h`.

## K0 (+ CV 1): the FX
| K0 | FX | K1 | K2 |
|---|---|---|---|
| 0–12 % | **FOLD**: smooth sine wavefolder, anti-aliased (ADAA) | fold (drive ×1.2–×5, darker as it rises) | symmetry (adds even harmonics) |
| 12–25 % | **COMB**: feedback comb, tuned in semitones | pitch 30 Hz–1.5 kHz | feedback (and darker as it rises) |
| 25–37 % | **RESO**: 4 resonators per side on a fifth chord (1, 1.5, 2, 3) | pitch 40 Hz–1 kHz (semitones) | decay 0.08–4 s + brightness |
| 37–50 % | **FLANGER**: a fixed comb set by hand | delay 0.25–8 ms | feedback + a slow drift (16 s per cycle) |
| 50–62 % | **CHORUS**: ensemble, 3 voices per side, wide | detune 3–22 cents | rate 0.1–0.8 Hz |
| 62–75 % | **ECHO**: plain stereo echo, darker each repeat | time | feedback |
| 75–87 % | **ECHO-VERB**: dark echoes into a diffuse reverb | time | feedback + reverb size |
| 87–100 % | **VERB**: the StarLab reverb, lush (diffuse, big), wet only | decay ~1–45 s | pre-delay 20–150 ms |

ECHO times: with a clock (GATE, tap tempo, or the beat tracked from the input) K1 picks 1/4, 1/3, 1/2, 2/3, 3/4, 1, 1.5 or 2 beats, max 1.3 s. Without a clock, K1 sets 50 ms–1.2 s freely.

**Switching:** every FX runs all the time, so CPU use stays the same and no buffers need clearing. The new FX fades in over 10 ms. ECHO, ECHO-VERB, VERB, COMB and RESO stop getting input but keep ringing out with the settings they had (a spill-over that fades over a few seconds). FOLD, FLANGER and CHORUS fade out in 10 ms.

## Controls
| | |
|---|---|
| K3 | TONE: a low-pass on the wet, 250 Hz–20 kHz |
| **K4** | **DRY/WET** (equal power). At 0 you hear only the dry signal, **still sidechained**. |
| **K5 + CV 6** | **SIDECHAIN depth**, down to -30 dB. The key is normalised to its own peak, so any kick level ducks fully. |
| **K6** | (attack is 8 ms, smoothed) **SIDECHAIN release**, 30 ms–1 s (noon ≈ 170 ms) |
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

## What changed in v2
- **FOLD pops:** the old "2×" folder aliased on kick transients, and the SYMMETRY bias left a DC step at every note onset that the DC blocker turned into a thump. Now: antiderivative anti-aliasing, drive and bias glide per sample, the bias follows the input envelope (silence folds to 0), a 9 kHz 2-pole low-pass, and a 20 Hz DC blocker. The folder also runs all the time, so switching to it has no state jump.
- **RESO pops:** broadband transients went into high-Q filters with up to ×30 gain and then into a clipper. Now the exciter is low-passed (2 poles, cutoff = 8× pitch, 300 Hz–5 kHz), the pitch glides over 15 ms between semitones, and a smooth peak limiter (0.5 ms attack / 150 ms release) replaces the clipping. The maximum gain is ×20.
- **CHORUS:** the old one at slow rates was about 1 cent of detune, so it was almost inaudible. Now K1 sets the detune in cents, kept the same at any rate (slow rates get deeper sweeps). 3 voices per side on their own phases and rates, L and R detune in opposite directions, with a warm 7 kHz low-pass on the voices. Still slow: 0.1–0.8 Hz.
- **VERB:** the Diffuse texture, more input diffusion, a slightly bigger room, a softer top, a minimum pre-delay of 20 ms, and a wider but still slow (0.37 Hz) tank drift, so the tail blooms instead of ringing.

## What changed in v3 (FOLD / RESO still popped in v2)
- **Sidechain attack 2 ms → 8 ms, plus 2 extra smoothing poles on the duck gain.** A 2 ms dip is shorter than one cycle of a low tone, so it chopped the steady buzz of FOLD and the ringing of RESO into a pop on every kick. Reverb, chorus and echo hid this.
- **Transient softener before FOLD and RESO:** a fast and a slow envelope; at an onset the input swells in over about 10 ms instead of slamming into the folder or the resonators.

## What changed in v4 (user: "more to the left K0, more srr")
- **FOLD:** only the body is folded (the input is low-passed at 1.2 kHz first, so hats, hiss and highs never hit the folder). The drive is ×1.2–×5 (it was ×15.5). Quiet parts and the noise floor get almost no extra drive. The output low-pass closes from 6 kHz to 2.5 kHz as K1 rises: warm, not fizzy.
- **COMB:** the input is low-passed at 4 kHz, maximum feedback is 0.92 (it was 0.98), and the ring is darker (5 kHz down to 2 kHz).
- **RESO:** the soft clipper after the limiter is gone, so the output is clean.

## Build
```
make            # build/VersioBeatMidiFxLessMod4.bin
```
109 kB in SRAM, 4.4 MB SDRAM. Builds clean (110 kB SRAM, 4.4 MB SDRAM). Not tested on the PC or on hardware (as asked).
