# VersioBeatMidiDelayVerb (2026-12-03)

**Delays and reverbs**, each with a little of a second effect mixed in. Dual mono and clean: IN L → OUT L, IN R → OUT R, never mixed. No drive, no compressor, no auto level, no sidechain. The wet is boosted (×1.5): it is the main sound. DSP: `common/DelayVerbEngine.h`. Firmware: `build/VersioBeatMidiDelayVerb.bin` (`make program-dfu`).

```
IN x --+---------------------------------------------------------- dry --+
       +--> [ON/OFF] --> ECHO <-> REVERB --> + COLOUR (K5) --> TONE ------+--> DRY/WET --> LEVEL --> OUT x
```

## K0 (+ CV 1): the mode
| K0 | Mode | Colour | K1 | K2 |
|---|---|---|---|---|
| 0–12 % | **ECHO**: clean, a little darker each repeat | chorus | time | feedback |
| 12–25 % | **DUB ECHO**: dark (2 kHz), thin, long | reso (A2 fifth chord) | time | feedback (up to 0.97) |
| 25–37 % | **MULTITAP**: taps at 1/2, 3/4 and 1 × the time | flanger | time | feedback |
| 37–50 % | **ECHO>VERB**: echoes into a reverb | chorus | time | feedback + reverb 1.5–7.5 s |
| 50–62 % | **ROOM** | flanger | decay 0.4–3 s | pre-delay 0–40 ms |
| 62–75 % | **HALL** | chorus | decay 1.5–20 s | pre-delay 20–150 ms |
| 75–87 % | **DARK HALL** (2.8 kHz) | reso | decay 4–45 s | pre-delay 20–150 ms |
| 87–100 % | **VERB>ECHO**: a reverb repeated by echoes | comb | time | feedback + reverb 1–6 s |

Echo times: with a clock (GATE, or the beat tracked from the input), K1 picks 1/4, 1/3, 1/2, 2/3, 3/4, 1, 1.5 or 2 beats (max 1.3 s). Without a clock: 50 ms–1.2 s.

**Switching:** the echo and the reverb always run and are always heard. A mode only opens their inputs (10 ms), so every switch leaves a natural tail.

## Other controls
| | |
|---|---|
| K3 | TONE: a low-pass on the wet, 250 Hz–20 kHz |
| K4 | DRY/WET (the wet is ×1.5 louder than the dry) |
| **K5 + CV 6** | **COLOUR**: how much of the mode's colour effect, 0–20 % (**10 % at noon**) |
| K6 | LEVEL: clean gain, 0 to ×2 (×1 at noon) |
| SW0, SW1 | no function |
| GATE | clock for the echo times |
| **Button** | **FX ON / OFF (toggle).** OFF cuts the input to the FX: the echoes and reverb ring out, and the dry goes back to full. ON: the FX take new input again. |

## LEDs
0 mode colour · 1 wet level (red flashes = CPU overload) · 2 green = FX ON, dim red = OFF · 3 colour amount (magenta) + beat.

## Build
Builds clean (103 kB SRAM, 82 kB DTCM, 0.7 MB SDRAM). Not tested on the PC or on hardware.
