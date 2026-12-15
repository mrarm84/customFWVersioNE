# VersioBeatSend — nine beat-locked send effects for Noise Engineering Versio

Stereo in/out. Every knob is summed with its CV jack (0–5 V).

Firmware: `VersioBeatSend/build/VersioBeatSend.bin`. It runs through the **Daisy bootloader** (it is too big for the 128 KB internal flash) and has USB MIDI out. See section 8 for flashing.

---

## 1. The send bus (the same in every mode)

```
in ──┬───────────────────────────────────────────── × (1 − MIX) ──┬──► out
     └─ × SEND ──► LPF ──► effect (100 % wet) ───────── × MIX ─────┘
        L1 K0      L1 K3                          MIX = hold + K0
```

- **100 % wet by default:** no dry signal is heard. MIX starts fully wet at every power-up.
- **DRY/WET** (hold the button + turn **K0**, layer 3): a linear crossfade. Fully CW = wet only, fully CCW = dry only. The dry signal is never filtered or processed.
- **SEND** (layer 1, **K0**): how much input goes **into** the effect. Full CCW means nothing goes in, but the effect's tails, repeats and echoes keep ringing out. Full CW = full send. It's an audio taper, so noon = −12 dB.
- **LPF** (layer 1, **K3**): a low-pass on the send, **before** the effect. Full CW = open (bypassed), CCW down to 30 Hz.
- So what you hear is: send level → filter → effect.

### Where the moved mode parameters went
SEND and LPF took K0 and K3 on layer 1, so each mode's own parameters moved:
- Each mode's **layer 1 K0** parameter (TIME, RATE, PITCH, LENGTH, DRIVE, POSITION, PATTERN …) → **layer 1 K2**.
- Each mode's **layer 1 K3** parameter (BEND, WOW, SHUFFLE, DECAY, POPS, DENSITY, PITCH …) → **layer 2 K2**. It keeps its value when you change modes.
- Layer 2 K0 and K3 are unchanged. The mode tables below use the old knob numbers.

## 2. The beat (the same in every mode)

| Source | When | LED 3 blip on each beat |
|---|---|---|
| **Gate jack** | A clock is patched (1 pulse = 1 beat) | Orange |
| **Audio** | No clock: the beat is tracked from the input | Green |
| — | Nothing locked yet | No blip |

Beat 1 of the bar blips **white**.

- The beat is the clock of **every** mode: Bender slice times, Tape delay times, Slicer steps, Resonator plucks, Repeater grid, Saturator pump and pops, Cloud grains, Wavetable envelope, the Beat Machine's sequencer, and the layer-3 trance gate.
- Audio tracking hears **the input before SEND**, so it keeps working with the send closed.
- It locks in about **2.5–4.5 s** on a clear beat and ignores noise and pads. After a sudden tempo change it follows within about 4 s. In silence it lets go after about 3 s.
- Range 60–200 BPM, leaning towards 120. Very fast music (DnB at 174) locks at **half tempo** (87).
- Beat 1 is the beat with the strongest kick. If the kick is on 1 and 3 alike, beat 1 can land on beat 3, half a bar off.
- When no beat is locked, the effects use their own knob times (free-running).

## 3. Modes (Switch 0 = row, Switch 1 = column)

| SW0 ↓ / SW1 → | left | mid | right |
|---|---|---|---|
| **left** | DATA BENDER | TAPE MANGLER | BEAT SLICER |
| **mid** | RESONATOR | BEAT REPEATER | BEAT SATURATOR |
| **right** | GRANULAR CLOUD | WAVETABLE SYNTH | BEAT MACHINE |

To change mode: set the switches and **press the button**. The mode changes **at once, on the press** (short white flash), through the target mode's transition effect. Flipping switches and pressing fast is meant to be played as an effect. Pressing with the switches on the running mode changes nothing. The mode is saved to flash once it has stayed put for 3 s. Inside a mode, the switches pick one of 9 submodes. One mode runs at a time (no stacking).

## 4. Button

| Gesture | Does |
|---|---|
| Press | **Immediate mode change** to the switch position (SW0 = row, SW1 = column) |
| Hold | **MAIN MODE for as long as you hold** (fades out on release) **+ layer 2 on the knobs** (LED 3 violet after 0.25 s). Layer 2 changes only when you really turn during the hold, so CV on the jacks can't slip in |
| Double-tap (switches unchanged) | The mode's toggle (DBL) |
| Hold at power-up (~1 s, LEDs blue) | Restart into the bootloader for a firmware update |

**Layer 2 (hold):** K0 = **DRY/WET** (starts 100 % wet) · K2 = the mode's old layer 1 K3 parameter · K1, K3–K6 = the mode's layer 2 parameters as in the tables. The mode's own layer 2 K0 parameter stays at its default.

The old layer 3 output strip (DJ filter, width, drive, crush, trance gate, space) and IN GAIN can't be reached any more; they stay neutral. The old **HOLD actions** (re-capture, spin back, strum, new pattern …) are gone too, because hold is now MAIN MODE.

---

## 5. The modes

The tables use the original knob numbers. On the panel: layer 1 K0 = SEND, K3 = LPF, K2 = the table's layer 1 K0; layer 2 K2 = the table's layer 1 K3 (see section 1).

### DATA BENDER — circuit-bent buffer
Submodes as in VersioBendSlice. Rows: MACRO/TRAVERSE · MACRO/SILENCE · MICRO. Columns: SHARED · UNIQUE · UNIQUE + HARD window.

| Knob | Layer 1 | Layer 2 |
|---|---|---|
| K0 | TIME (locked to the beat: ratio) | WINDOW |
| K1 | REPEATS | REVERSE % |
| K3 | BEND | CORRUPT COLOUR |
| K4 | BREAK | REGEN |
| K5 | CORRUPT | SHUFFLE % |
| K6 | CORRUPT TYPE | RANDOM REPEATS % |

DBL **Freeze** · HOLD **Re-capture**. *Changed:* BREAK SHAPE is fixed at noon, because layer 2 K2 is the LPF now.

### TAPE MANGLER
Rows: SINGLE · PING-PONG · MULTI. Columns: ECHO · REVERSE · WARBLE.

| Knob | Layer 1 | Layer 2 |
|---|---|---|
| K0 | TIME (locked to the beat: ¼ … 2 beats) | AGE |
| K1 | FEEDBACK | HISS |
| K3 | WOW | TAP SPACING |
| K4 | FLUTTER | LOW CUT |
| K5 | DRIVE | STOP TIME |
| K6 | TONE | SPIN-BACK SPEED |

DBL **Tape stop/start** · HOLD **Spin back**. *Changed:* R-head SPREAD is off (layer 2 K2 = LPF).

### BEAT SLICER
Rows: LOCKED · DRIFT · CHAOS. Columns: CUT · TAPE · GRAIN.

| Knob | Layer 1 | Layer 2 |
|---|---|---|
| K0 | RATE (division of the beat) | FADE |
| K1 | STEPS | STEREO |
| K3 | SHUFFLE | SWING |
| K4 | STUTTER | TEXTURE |
| K5 | PITCH | RATCHET PITCH |
| K6 | GATE | DROP |

DBL **Freeze** · HOLD **New pattern**. The loop starts on beat 1 once the beat locks. *Changed:* the extra REVERSE chance is gone (layer 2 K2 = LPF). Reversed steps still come from SHUFFLE/STUTTER genes.

### RESONATOR
Rows: STRING · TUBE · BELL. Columns: CHORD · HARMONIC · CLUSTER.

| Knob | Layer 1 | Layer 2 |
|---|---|---|
| K0 | PITCH | FINE |
| K1 | SHAPE | QUANTIZE |
| K3 | DECAY | PLUCK level (plucked on every beat) |
| K4 | BRIGHT | DISPERSION |
| K5 | SPREAD | DECAY TILT |
| K6 | DRIVE | GLIDE |

DBL **Infinite** · HOLD **Strum**. Turn layer 2 K3 to 0 if you don't want a pluck on every beat. *Changed:* input level is fixed at ×1 (SEND does that job now).

### BEAT REPEATER (new)
The send is recorded all the time. At each **WINDOW** boundary on the beat grid, the repeater decides (**REPEAT**) whether to grab a slice of **LENGTH** and loop it until the next window. Loops restart exactly on the grid, so they stay in time. Outside a repeat, the wet path is the plain send.

| SW0 ↓ row | |
|---|---|
| **GRID** | Repeats the grabbed slice |
| **ROLL** | The loop halves every 2 repeats (¼ → ⅛ → 1/16 …): build-ups |
| **SCATTER** | Every repeat plays a random slice of the last bar |

| SW1 → column | |
|---|---|
| **FORWARD** | |
| **REVERSE** | Backwards after the first pass |
| **PING-PONG** | Alternates direction |

| Knob | Layer 1 | Layer 2 |
|---|---|---|
| K0 | LENGTH ⅛, ⅙, ¼, ⅓, ½, 1 beat, 2 beats, **1 bar** | SPEED 0.5–2× (noon 1×) |
| K1 | REPEAT: chance per window; **top 10 % = always** (a CV gate into K1 holds the repeat) | REVERSE chance |
| K3 | DECAY per repeat | FADE 0.5–20 ms |
| K4 | PITCH STEP per repeat ±7 st (noon none) | PING-PONG PAN |
| K5 | GATE (how much of the slice is heard) | DROP chance |
| K6 | WINDOW 1, 2, 4, 8 beats | DRIVE on the repeats |

DBL **Latch** (repeat forever) · HOLD **Repeat at the next window**.
LEDs: 0 row colour + beat · 1 white = repeating · 2 length · 3 beat.

### BEAT SATURATOR (new)
send → tape compressor → tape (wow, flutter, stop) → shaper (drive × beat pump) → tone → beat gain pump → + crackle, pops, hiss, hum. The noise follows the program level, so a closed send stays quiet.

| SW0 ↓ row | SHAPER |
|---|---|
| **TAPE** | tanh |
| **TUBE** | Asymmetric (even harmonics) |
| **FOLD** | Fuzz / wavefolder |

| SW1 → column | PUMP |
|---|---|
| **DUCK** | Sidechain dip on every division |
| **PUNCH** | Drive burst on every division |
| **SWELL** | Quiet on the beat, loud off it |

| Knob | Layer 1 | Layer 2 |
|---|---|---|
| K0 | DRIVE | PUMP DIVISION ¼, ½, 1, 2 beats, 1 bar |
| K1 | PUMP depth | BIAS (noon none) |
| K3 | POPS (crackle + pops) | POP SYNC (CCW random, CW on the 1/16 grid) |
| K4 | WOW / FLUTTER | FLUTTER RATE 2–16 Hz |
| K5 | TONE (CCW dark, CW bright) | TAPE COMPRESSION |
| K6 | NOISE (hiss; hum in the top 40 %) | OUTPUT −6…+6 dB (noon 0) |

DBL **Tape stop / start** · HOLD **Brake** (stops over one beat, then spins back up).
LEDs: 0 shaper colour, dips with the pump · 1 level · 2 pops · 3 beat (red blink = stopped).

### GRANULAR CLOUD — grains from a live 10 s recording of the send
Rows (PITCH SET): FIXED · OCTAVES (random ±1 oct) · FIFTHS. Columns (ENGINE): CLOUD · STRETCH (play head scans: time-stretch) · SHIMMER (grains +1 oct, fed back).

| Knob | Layer 1 | Layer 2 |
|---|---|---|
| K0 | POSITION 0–8 s back | SPREAD (stereo) |
| K1 | SIZE 10 ms–1 s | SCAN (STRETCH: head −2…+2×, noon = frozen point · others: drift) |
| K3 | DENSITY 0.5–100/s (CCW = beat / hold only) | REVERSE % |
| K4 | PITCH (1 V/oct) | PITCH JITTER ±1 st |
| K5 | SPRAY 0–2 s | ENVELOPE (percussive … bell … reverse swell) |
| K6 | TEXTURE | VOICES 4–24 |

DBL **Freeze recording** · HOLD **Burst of 8 grains** · Beat **spawns a grain**. *Changed:* FEEDBACK is off (layer 2 K2 = LPF); SHIMMER still feeds back on its own.

### WAVETABLE SYNTH — 1 V/oct voice with low-pass filter
A synth, so the wet side is the synth. The send only matters in the INPUT PM column, where the filtered send phase-modulates the oscillator.

Rows (BANK): ANALOG · VOCAL · DIGITAL (8 waves each). Columns (VOICE): SINGLE (+ sub) · UNISON (4 detuned, wide) · INPUT PM.

| Knob | Layer 1 | Layer 2 |
|---|---|---|
| K0 | **PITCH C1–C6, 1 V/oct** (CV into the K0 jack) | FINE ±1 st |
| K1 | WAVE (morph through the bank) | SCAN RATE (CCW off, 0.02–10 Hz) |
| K3 | DECAY 5 ms–10 s (fully CCW = drone) | ATTACK 0.5 ms–2 s |
| K4 | WARP | **RESONANCE** |
| K5 | SUB / DETUNE / PM DEPTH | ENV → CUTOFF |
| K6 | **CUTOFF** 30 Hz–18 kHz (low-pass) | GLIDE 0–1 s |

DBL **Drone** (envelope held open) · HOLD **Trigger** · Gate / beat **triggers the envelope**. With a gate patched, each gate is a note; without one, it plays on the tracked beat. *Changed:* SCAN DEPTH is fixed at half (layer 2 K2 = LPF).

### BEAT MACHINE (new) — makes a grainy beat out of the send
It listens to the send and **cuts every hit out of your audio** (350 ms, starting 3 ms before the hit). Each hit is sorted by its sound into a 4-slot kit:
- **KICK:** the hit adds mostly lows
- **HAT:** mostly highs
- **SNARE / PERC:** the rest, taking turns

Sorting is relative to what this input usually sounds like, so a full mix still spreads over all 4 slots. A 16-step pattern locked to the beat plays the kit. Then a sampler-style grit stage makes it grainy.
- **Sounds are exchangeable:** an empty slot fills itself with the next hit that fits. Layer 2 K0 sets how often slots swap to new hits. HOLD grabs a whole new kit. DBL freezes the kit.
- Until a slot has caught a sound from your input, it plays a built-in synthetic sound, so there is a beat from the first second.
- Pad-like or noisy input doesn't count as hits, so the kit keeps what it has.

| SW0 ↓ row | STYLE |
|---|---|
| **BOOM BAP** | |
| **FOUR ON THE FLOOR** | |
| **BROKEN** | |

| SW1 → column | GRIT |
|---|---|
| **SP** | 12 bit, 26 kHz |
| **TAPE** | Saturated, dark, hiss |
| **CRUSHED** | 8 bit, 11 kHz, fold |

| Knob | Layer 1 | Layer 2 |
|---|---|---|
| K0 | PATTERN (4 per style; the 4th re-rolls every bar) | KIT SWAP (CCW only empty slots fill … CW swaps often) |
| K1 | DENSITY (core hits → ghost notes) | HUMANIZE (velocity) |
| K3 | PITCH of the kit (noon 1×, 1 V/oct) | FILL (snare rolls at the end of the bar) |
| K4 | DECAY 30 ms … full slice | REVERSE chance per hit |
| K5 | GRIT amount | RATCHET chance |
| K6 | SWING | VINYL crackle |

DBL **Freeze kit** · HOLD **Grab a fresh kit**.
LEDs: 0 style colour, blinks on the steps · 1 level · 2 kit: green = how many slots hold sounds from your input, white flash = a sound was swapped in · 3 beat.

---

## 6. USB MIDI
Same as VersioBendSlice, section 7b: CC 20–26 jacks, CC 27/28 input level, CC 29 CPU load, note 60 = gate.

## 7. Build
```
cd VersioBeatSend
make            # -> build/VersioBeatSend.bin (bootloader build, SRAM, -O2)
```
Resources: app 170 KB in SRAM (480 KB) · DTCM 95 KB of 128 KB · SDRAM 26 MB of 64 MB. The wavetables are built at power-up (a short moment before audio starts).

Beat tracker model and tests (Python 3 + numpy): `cd tools && python -I beat_tracker_test.py .`

## 8. Flashing (bootloader build)

**Once:** put the Daisy bootloader on the Seed.
1. Hold **BOOT**, press **RESET**, release both. The Seed is now in the chip's own DFU mode.
2. In the Daisy Web Programmer, use **Flash bootloader** (or flash `libDaisy/core/dsy_bootloader_v6_4-intdfu-2000ms.bin`, or run `make program-boot`).

**Every update:**
1. Press **RESET only, not BOOT**. The Seed LED pulses for 2 s: the bootloader is waiting.
2. Within those 2 s, flash `build/VersioBeatSend.bin` (or run `make program-dfu`).
   *Easier:* hold the front button while powering up until the LEDs go blue. The bootloader then waits with no time limit.

> **If it "flashes fine but doesn't start":** the `.bin` was written while the Seed was in **BOOT+RESET** mode. That writes it to internal flash at 0x08000000 and **erases the Daisy bootloader**. A bootloader build can't start without the bootloader. Fix: do the "Once" step again, then flash the app through the 2 s window (no BOOT button). The Noise Engineering firmware page always writes internal flash, so it also erases the bootloader.

## 9. Status
Builds clean. The beat tracker and the Beat Machine's hit sorting were tested on synthetic signals in Python (tracker model in `tools/`). **Not yet tested on hardware:** CPU headroom of the heavier modes, and how fast it locks on real music. Watch for the LED 1 red CPU warning.
