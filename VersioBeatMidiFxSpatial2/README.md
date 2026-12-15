# VersioBeatMidiFxSpatial2

**VersioBeatMidiFxPulse's FX, as they were, with a light 3D scene on the audio inputs.** IN L is the kick (or the bass) and stands in the **centre**. IN R is split into 3 frequency bands (below 250 Hz, mid, above 2.5 kHz), and each band is a sound source placed around the kick. **DISTANCE** (K3) walks you away from the kick. **PLACE** (K6) moves the bands around it. The scene then goes into the FxPulse chain exactly as a stereo input would.

```
IN L (kick, centre) ─┐
IN R ─► 3 bands ─────┴─► SCENE ─┬─► SEND (THROW) ─► ENGINE K0 ─► PULSE ─► FILTER A ─┐
                                │                                                    ├─► mix ─► FILTER B ─► + HAT ─► DRIVE ─► VCA ─► OUT
                                └────────────────────── dry ─────────────────────────┘
```

Firmware: `build/VersioBeatMidiFxSpatial2.bin` (bootloader build, flashed like the previous ones). DSP: `common/FxSpatialEngine2.h`.

## Why this version
- **VersioBeatMidiFxSpatial crushed the sound with K0 above 60 %**, where the reverbs are. Its scene was heavy: 4 sources × 2 ears × 2 taps, and the geometry recomputed every 8-sample block. On top of StarLab that most likely overran the audio callback. A PC benchmark of the engine (µs per 8-sample block) shows the difference:

| | light engines | reverbs |
|---|---|---|
| FxPulse | ~1.6 | ~3.0 |
| FxSpatial (v1) | ~3.1 (+95 %) | ~4.4 (+45 %) |
| **FxSpatial2** | ~2.0 (+25 %) | ~3.4 (+13 %) |

- **The reverbs sounded better in FxPulse.** The send, the 50 / 50 dry / wet mix, the wet limiter, drive and VCA are back as they were. The FX return is no longer darkened or ducked by distance, and the send no longer depends on distance.

## Controls
| Control | FxPulse | FxSpatial2 |
|---|---|---|
| **K3** | FILTER | **DISTANCE**: 0.3 m (on the kick) to 60 m away |
| **K6** | RESONANCE | **PLACE**: where the IN R bands stand around the kick |
| Filters A / B | K3 / K6 | fixed open (FxPulse with K3 at max, K6 at 0.2), moved only by the slow mod |
| **K4** | mod depth | mod depth: filters + pulse length as before, plus the bands slowly orbit and the distance breathes |
| LED 1 / 2 | mod A / B | DISTANCE (amber, brighter = further) / PLACE (cyan) |

K0 (16 engines, 100 ms crossfade, the old FX fed into the new one), K1, K2, K5 (hat), SW0 (slow rate), SW1 (pulse), the button (throw / hold), the clock and USB MIDI are unchanged.

## The scene
- **Kick:** centre, never delayed, so it stays on the grid with the hat and the clock. Level falls with distance, but only partly, so far away is quieter, not silent. Air absorption, and proximity bass when you stand on it (DISTANCE 0).
- **Each band:** level, air absorption (darker far away and behind you), a floor reflection whose comb sweeps as you move, path delay relative to the kick (gentle Doppler when moving, at most 3 %), pan with up to 0.66 ms difference between the ears, and a head shadow on the far ear.
- **Sidechain:** the kick ducks R's low band (-8 dB) and mid band (-2.5 dB).
- **Send:** kept at the input's level at any distance. Far away the direct sound gets quieter while the FX don't, so the room comes forward by itself.
- **Only IN L patched** (or R the same as L): the kick is taken from L below 140 Hz and the mids from the rest of L. This switches automatically.

## Listening on a computer
```
cd tools
g++ -O2 -std=gnu++17 -I host -I ../../common -I ../../DaisySP/Source -I ../../DaisySP/Source/Utility fxspatial2_render.cpp ../../DaisySP/Source/Filters/svf.cpp -o fxspatial2_render.exe
fxspatial2_render.exe ../renders
```
It runs the same tests as FxSpatial, and all pass: no NaNs and no clipping in any engine, sweep, throw, loud-input or mono run.

## Status
It builds clean (DTCM 84 %, SRAM 28 %). Not yet tried on hardware. If LED 1 still flashes red with the reverbs, the processor is still overloaded: please report it.
