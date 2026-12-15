# VersioBeatMidiSpace3D

A 3D game-audio space with a lush reverb. You play it mostly as one big
**distance filter**. The DSP is in `common/Space3DEngine.h`.

```
        A *-----------+-----------* B      IN L = source A, IN R = source B
                      |                    (if IN R is empty, B plays IN L)
                      |  DISTANCE
                      |
                     you  (looking at the middle point)
```

You stand halfway between the two sources. DISTANCE walks you backwards,
perpendicular to the line between them. Close up, A and B are wide, bright
and fully 3D, with ear delays, head shadow and proximity bass. Far away, they
come from straight ahead. The direct sound fades and gets darker, and the
reverb takes over.

| Control | Function |
|---|---|
| K0 (+CV 1) | **DISTANCE**, 0.25 m to 80 m. The distance filter sweeps from 18 kHz to 135 Hz, the 3D direct sound fades (1/r), the reverb share grows and the early reflections fade. |
| K1 | **PLACE** turns the pair around the middle point on a 3D spiral: 2 turns of azimuth, with the elevation swinging up and down and the radius opening from 1.5 m to 5 m. The knob glides for about 0.4 s, so turning it makes the space whirl. |
| K2 | **DECAY**, about 0.3 s to 38 s (scaled by SPACE) |
| K3 | **RESONANCE** of the distance filter (Q 0.55 to 8.8) |
| K4 | **REVERB** amount (0 = only the 3D direct sound) |
| K5 (+CV 6) | **MOTION**. 0 is still. Above that, a slow auto-orbit from 1 turn per 200 s to 1 turn per 10 s. The pair also breathes in and out by up to 1 m. |
| K6 | **LEVEL**, clean gain from 0 to x2 (x1 at noon) |
| SW0 | **SPACE**: ROOM / HALL / CATHEDRAL. This sets the size, pre-delay and damping, and glides over about 1 s. |
| SW1 | **FILTER**: LP 12 / LP 24 / BAND-PASS (BP tops out at 5 kHz) |
| Button | Tap = **FREEZE** on / off (the reverb holds, the input to it closes) |
| GATE | High = FREEZE while it is high |

LEDs: 1 = distance (bright ice near, dim deep blue far), 2 = position (the
colour wheel follows the azimuth, brighter when up), 3 = space colour (its
brightness = reverb amount), 4 = filter mode (its brightness = resonance;
white = frozen; flashes red on a CPU overload).

The signal path is clean: no drive, compressor, sidechain or auto level. A
soft ceiling touches only peaks above 0.9. The reverb is an 8-line FDN with a
Hadamard matrix, 4 input diffusers per side, 12 early reflections and a slow
line drift (0.1 to 0.4 Hz).

Build: `make` → `build/VersioBeatMidiSpace3D.bin` (BOOT_SRAM, `make program-dfu`).
