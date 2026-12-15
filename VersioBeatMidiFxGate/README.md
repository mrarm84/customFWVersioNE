# VersioBeatMidiFxGate (2026-12-07)

A **low pass gate with FX** instead of a VCA. Effects and K0 as in **VersioBeatMidiFxStack5** (the original SendTrigs engines, stacking on a change). DSP: `common/FxGateEngine.h`, firmware `build/VersioBeatMidiFxGate.bin`.

- **No gate:** OUT L = IN L, OUT R = IN R. The signal is 100 % dry and the two sides stay separate.
- **Gate high** (GATE jack or the button): the dry fades out and the FX fades in to **100 % wet**. The wet low-pass opens with the envelope, like a vactrol.
- **Gate low:** the FX fade out and you hear the dry again. The SPACE reverb keeps ringing.

The FX run all the time on the input, so their buffers are already full when the gate opens.

## Controls
| | |
|---|---|
| K0 (+ CV 1) | effect: BENDER TAPE SLICER RESO REPEAT SAT CLOUD WAVE |
| K1 / K2 | the effect's two main parameters (as FxStack5) |
| K3 | TONE: how far the LPG opens, 250 Hz–20 kHz |
| K4 | **FADE**: attack 4 ms–1 s and release 40 ms–3 s, together |
| K5 (+ CV 6) | SPACE: reverb, fed only by the wet |
| K6 | LEVEL (×1 at noon) |
| SW0 × SW1 | the effect's submode (row × column) |
| GATE | **FX gate** |
| Button | manual gate (held = open) |
| Button held at power-up | bootloader |

The beat for BENDER, SLICER and REPEAT is tracked from the audio, because the gate jack is no longer a clock.
LEDs: 0 = current effect, 1 = the effect held under it, 2 = gate envelope (white) + beat, 3 = level (flashes red on CPU overload).
