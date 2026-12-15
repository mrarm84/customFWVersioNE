# VersioBeatMidiEnvFx9in1

**The 9in1 idea once more, this time with an ENV VCA (envelope + amp) in place of the LPG, and a reverb on every mode.** **K0 picks the mode.** There's no button gesture and no switch grid. Every knob does the same job in every mode.

```
IN L/R ─► ENV VCA ─► COLOUR (K0) ─► + REVERB (K6) ─► limiter ─► OUT L/R
(IN R unpatched = IN L)
```

Firmware: `build/VersioBeatMidiEnvFx9in1.bin` (bootloader build, flashed like the others).

## K0: the 9 modes (CCW → CW)
| # | Mode | AMOUNT (K5) | TIME (K3) | LED 3 |
|---|---|---|---|---|
| 1 | **SAT** | Tube drive (asymmetric) | Tone: dark → bright (more effect with AMOUNT) | red-orange |
| 2 | **CONTOUR** | Smile-EQ depth (bass +8, scoop −8, presence +6 dB) | Scoop frequency, 300 Hz → 3 kHz | yellow |
| 3 | **COMP** | Squash (threshold 0 → −30 dB, 4:1, auto make-up) | Release, 40 ms → 1 s | teal |
| 4 | **GRIT** | Bits 16 → 4 | Sample rate, 48 kHz → 2 kHz | lime |
| 5 | **DUB** | Feedback + echo level (dark, saturated ping-pong) | Echo time | violet |
| 6 | **TAPE** (tape mangler) | Slow wow and a hint of flutter on the sound, echo feedback, tape saturation, dropouts as the tape wears (above 55 %) | Echo time | warm orange |
| 7 | **REVERSE** | Dry → backwards | Chunk length | blue |
| 8 | **BENDER** (data bender) | Chance that a step grabs the last bit of audio and loops it bent: repeat, octave down or up, reverse, tape stop, sometimes decimated | Step length | pink |
| 9 | **SLICER** | How many steps play another slice of the last 8 steps (some reversed or ratcheted). The pattern stays fixed; one step changes every 4 loops | Step length | white |

**AMOUNT fully CCW = clean in every mode.**
**TIME with a clock** (gate jack, MIDI clock or the beat tracked from the audio) snaps to beat divisions:
- echo and chunk: 1/4, 1/3, 1/2, 2/3, 3/4, 1, 3/2 or 2 beats
- steps: 1/8 … 1 beat

Free-running, TIME is 40 ms–1.2 s for echoes, 80 ms–1.5 s for reverse chunks and 40–600 ms for steps.

## Knobs (all modes)
| Knob | Does |
|---|---|
| **K0 MODE** (+ CV 1) | One of the 9 modes |
| **K1 ATTACK** | 0.5 ms – 4 s |
| **K2 DECAY** | 2 ms – 8 s (the release in ASR) |
| **K3 TIME** | See the table above |
| **K4 LEVEL** (+ CV 5) | The VCA's resting level. CCW = closed (silent until a trigger), CW = always open. With K4 CCW, CV 5 is a plain VCA input |
| **K5 AMOUNT** | How much colour |
| **K6 REVERB** | CCW dry, CW a long dark wash (0.6–6 s). The reverb is shared, so its tail rides over mode changes |

## Switches
| | left | mid | right |
|---|---|---|---|
| **SW0: envelope** | **AD** | **ASR** (held while the gate is high) | **LOOP** (cycles by itself) |
| **SW1: trigger** | **GATE** (gate jack, button, USB MIDI notes) | **BEAT** (clock / tracked beat, button) | **AUDIO** (the input's level above −44 dBFS; new transients retrigger) |

## Mode change
- Turn K0 into a new zone. The zone has to hold for 40 ms, so passing over a mode doesn't trigger it.
- Then the old mode fades out while the new one fades in, over **0.5 s**, or **half a beat** when there's a clock (at least 0.12 s). Turn back mid-fade and the fade simply reverses.
- **No crackle by design:** nothing is cleared at a mode change. Every delay line is written all the time, even while its mode is off. So a mode starts with fresh audio, and DUB / TAPE even echo what you played just before.
- **CPU guard:** if the audio callback goes above 80 % load during a fade, the fade runs 4× faster. LED 2 flashes red while that happens.

## LEDs
| LED | Shows |
|---|---|
| **LED 0** | The envelope (amber) |
| **LED 1** | The VCA gain (green). Flashes red on a CPU overload |
| **LED 2** | The trigger source (GATE orange, BEAT green, AUDIO blue). Brightness = envelope type; it flashes on a trigger |
| **LED 3** | The mode colour, blending during a fade. Paler while IN R is a copy of IN L. Beat blip |

## USB MIDI
- **Notes** = gate (held, each note retriggers).
- **MIDI clock** = beat.
- **Out:** CC 20–26 = the jacks, CC 27/28 = input levels, CC 29 = CPU load, note 60 = gate (same as before).

## Code
- `common/EnvFxEngine.h` (namespace `efx`): envelope, the 9 colours, reverb, fades.
- Buffers: SDRAM (6.3 MB), cleared once at boot.
- Built clean: SRAM 24.5 %, DTCM 57 %.
- **Not tested** (no PC renders, not tried on hardware).
