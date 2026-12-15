# VersioBeatMidiHeatBurst (2026-12-08)

A **saturating unit with little heat bursts**. DSP: `common/HeatBurstEngine.h`, firmware `build/VersioBeatMidiHeatBurst.bin`.

- **Always:** OUT = IN plus a little **HEAT**, by default 5–10 %, from the current drive / saturator / compressor mode.
- **Gate** (GATE jack or the button): a **BURST** adds 5–10 % more heat. It fades in over ATTACK, holds while the gate is high and fades out over DECAY. The drive inside the mode also rises with the burst, so the burst adds grain rather than volume.
- **L and R are separate:** IN L → OUT L and IN R → OUT R, each with its own state.
- **Level matched:** every mode gives back the input level at about −9 dBFS peaks, so switching modes changes the colour but not the loudness.

## Modes (K0 + CV 1, settles 30 ms, 30 ms crossfade)
| | mode | send |
|---|---|---|
| 1 | TUBE: asymmetric triode, warm | – |
| 2 | TAPE: tape curve, head bump, soft top | tape echo 375 ms |
| 3 | GLUE: VCA bus compressor 4:1 + touch of clip | – |
| 4 | OPTO: slow opto compressor + light tube | plate 2.4 s |
| 5 | IRON: transformer, the lows saturate | – |
| 6 | PUNCH: fast smash compressor + clip | room 0.9 s |
| 7 | DIODE: soft diode pair, low-passed (no fizz) | slap delay 250 ms |
| 8 | DUB: opto into tape, dark | echo 430 ms → hall 4.5 s |

**SEND takeover:** after every mode change the send is **off**. It comes on once K5 moves by about 4 %, and from then on it follows the knob. Tails from the previous mode's FX keep ringing.

## Controls
| | |
|---|---|
| K0 (+ CV 1) | MODE |
| K1 | HEAT 0–40 % (10 % at noon) |
| K2 | BURST +0–40 % (10 % at noon); also the THROW amount |
| K3 | ATTACK 1 ms–1 s |
| K4 | DECAY 20 ms–4 s |
| K5 (+ CV 6) | SEND to the mode's delay / reverb (takeover) |
| K6 | LEVEL (×1 at noon, clean) |
| SW0 | burst goes to: HEAT / HEAT + THROW (into the send) / THROW only |
| SW1 | TONE of the heat: DARK 3 kHz / WARM 7 kHz / OPEN |
| GATE, button | burst trigger |
| Button held at power-up | bootloader |

LEDs: 0 = mode colour, 1 = heat (glows brighter on a burst), 2 = send (off = the mode has no send, dim = waiting for K5 to take over, blue = send level), 3 = output level (flashes red on CPU overload).
