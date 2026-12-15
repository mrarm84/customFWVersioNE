# VersioBeatMidiFxLessMod5 (2026-12-03)

**Dual mono, clean.** IN L → FX → OUT L and IN R → FX → OUT R are two separate channels that never mix. There is **no sidechain, no saturating drive, no VCA compressor and no auto level**. DSP: `common/FxLessModEngine5.h`. Firmware: `build/VersioBeatMidiFxLessMod5.bin` (`make program-dfu`).

```
IN x --+--------------------------------------- dry --+
       +--> FX (K0) --> wet limit --> TONE --> wet ---+--> DRY/WET (K4) --> LEVEL (K6) --> OUT x
                 +--> SPACE (K5) --> reverb x --^
```

## K0 (+ CV 1): the FX (as in v4)
| K0 | FX | K1 | K2 |
|---|---|---|---|
| 0–12 % | FOLD: warm wavefolder (only the body is folded) | fold ×1.2–×5 | symmetry |
| 12–25 % | COMB | pitch 30 Hz–1.5 kHz | feedback |
| 25–37 % | RESO: 4 resonators, fifth chord | pitch 40 Hz–1 kHz | decay + brightness |
| 37–50 % | FLANGER | delay 0.25–8 ms | feedback + slow drift |
| 50–62 % | CHORUS: ensemble, 3 voices | detune 3–22 cents | rate 0.1–0.8 Hz |
| 62–75 % | ECHO | time | feedback |
| 75–87 % | ECHO-VERB | time | feedback + size |
| 87–100 % | VERB | decay ~1–45 s | pre-delay 20–150 ms |

## Other controls
| | |
|---|---|
| K3 | TONE: a low-pass on the wet |
| K4 | DRY/WET (equal power) |
| **K5 + CV 6** | **SPACE**: sends any FX into the reverb (one reverb tank per side) |
| **K6** | **LEVEL**: clean gain, 0 to ×2 (×1 at noon) |
| SW0, SW1 | no function |
| GATE | clock (echo times, freeze length) |
| Button | taps = tap tempo for 32 beats; hold = FREEZE |

## The reverb
The StarLab reverb summed L+R, so it is replaced by **two separate mono tanks**. Each has a pre-delay, 4 input diffusers, 4 delay lines with an allpass each, a Hadamard matrix, damping, and a slow 0.37 Hz drift. The L and R tanks have different lengths.

## What is still non-linear
Only the FOLD FX itself, the feedback guards inside the loops (transparent below full scale), the wet limiter (a gain, not a clipper), and a last overload guard above 0.9 at the output.

## Changes from v4
The sidechain, the output drive and saturation, the VCA compressor and the auto level are all removed. L and R are separate (the RESO limiter, the wet limiter and the reverb are now per side). The StarLab reverb is replaced by its own dual-mono reverb.

Builds clean (106 kB SRAM, 95 kB DTCM, 1.8 MB SDRAM). Not tested on the PC or on hardware.
