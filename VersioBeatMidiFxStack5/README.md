# VersioBeatMidiFxStack5 (2026-12-04)

The effects of **VersioBeatMidiSendTrigs**, using its original engines unchanged, on the FX STACK panel: **K0 picks** the effect, and the one you leave stays **50 ms under** the new one, then fades out over 50 ms. Up to 3 effects can be stacked. DSP: `common/FxStackEngine5.h`, firmware `build/VersioBeatMidiFxStack5.bin`. Compare it with FxStack4, where only the bender is the original engine.

## K0 (+ CV 1)
| K0 | Effect | K1 | K2 |
|---|---|---|---|
| 0–12 % | **DATA BENDER** (DataBenderEngine) | TIME | REPEATS 1–16 + bend, break; corrupt from 1/3 |
| 12–25 % | **TAPE MANGLER** | TIME | FEEDBACK |
| 25–37 % | **BEAT SLICER** | RATE | SHUFFLE + STUTTER |
| 37–50 % | **RESONATOR** | PITCH (semitones) | DECAY (+ brightness) |
| 50–62 % | **BEAT REPEATER** | LENGTH | REPEAT chance |
| 62–75 % | **BEAT SATURATOR** | DRIVE | PUMP depth |
| 75–87 % | **GRANULAR CLOUD** | POSITION | SIZE (+ density) |
| 87–100 % | **WAVETABLE SYNTH** | PITCH | WAVE morph |

**SW0 × SW1** = the effect's own SUBMODE, as in SendTrigs (row × column), for example:
- BENDER: TRAVERSE / SILENCE / MICRO × corrupt DECIMATE / DROPOUT / DESTROY
- TAPE: SINGLE / PING-PONG / MULTI × ECHO / REVERSE / WARBLE
- CLOUD: FIXED / OCTAVES / FIFTHS × CLOUD / STRETCH / SHIMMER

The other engine parameters are fixed: no tape hiss or saturator noise, low pops, and pitch at 1× where pitch applies.

## Other controls
| | |
|---|---|
| K3 | TONE: low-pass on the wet, 250 Hz–20 kHz |
| K4 | DRY/WET of every stage |
| K5 (+ CV 6) | SPACE: reverb send from the end of the stack |
| K6 | LEVEL (×1 at noon) |
| GATE | clock (otherwise the beat is tracked from the audio) |
| Button | burst: more wet, K2 up, SPACE open; 0.35 s release |
| Button held at power-up | bootloader |

LEDs: 0 = current effect, 1 = the effect held under it, 2 = burst + beat, 3 = level (flashes red on CPU overload).
Only the effects in the stack run. An effect you come back to continues from its old buffer.
