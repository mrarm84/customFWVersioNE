# VersioBeatMidiHeatDelay (2026-12-12)

**100 % wet saturators into a long clocked delay with reverb.** Made from HeatBurst2: the same 15 modes, but no dry blend and no level knob. DSP: `common/HeatDelayEngine.h` + `common/HeatBurstColours.h`, firmware `build/VersioBeatMidiHeatDelay.bin`.

- **Output:** always the processed signal of the current mode, plus the delay and reverb.
- **Delay:** 1, 4 or 8 bars, locked to the ticks on GATE, running into a 4 s reverb. K5 or the button sends to it.
- **Changing K0 does not touch the delay.** Repeats and reverb keep ringing, and the new mode plays over them.
- **L and R are separate**, including the delay and the reverb.

## Controls
| | |
|---|---|
| K0 (+ CV 1) | MODE: TUBE TAPE GLUE OPTO IRON PUNCH DIODE DUB 9SAT 9CONTOUR 9COMP 9GRIT 9DUB 9TAPE 9REVERSE |
| K1 | DRIVE (amount, in the 9in1 colours) |
| K2 | BURST: extra drive on every tick (0 = none) |
| K3 | burst ATTACK 3 ms–1 s |
| K4 | burst DECAY 20 ms–4 s |
| K5 (+ CV 6) | SEND to the delay |
| K6 | delay FEEDBACK: 0 = one repeat, full = very long |
| SW0 | delay time: 1 / 4 / 8 bars |
| SW1 | TONE of the mode: DARK 3 kHz / WARM 7 kHz / OPEN |
| GATE | ticks: tempo of the delay + burst |
| Button | held = full send to the delay; a tap sends one beat |
| Button held at power-up | bootloader |

## Ticks
The tick rate is recognised by its speed:

| gap between ticks | read as | ticks per bar |
|---|---|---|
| over about 0.2 s | beats | 4 |
| 0.05–0.2 s | 16ths | 16 |
| under 0.05 s | 24 ppqn | 96 |

- 8th notes are not recognised: they read as beats, so a "bar" is then half as long.
- The clock must be steady. A single odd gap is ignored; a new tempo is followed after two ticks.
- When the ticks stop, the last tempo stays. At power-up it is 120 BPM.
- The longest delay is 43 s. Slower than about 44 BPM, 8 bars becomes 4.

The first repeat comes only after the full delay time. The send also goes a little into the reverb directly, so the button is heard at once.

LEDs: 0 = mode, 1 = drive (brighter on a burst), 2 = delay (white blink = tick, blue = send, cyan = repeats), 3 = output level (flashes red on CPU overload).
