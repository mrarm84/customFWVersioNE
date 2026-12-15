// VersioBeatMidiFxSpace - FX SPACE with a SEND for the Noise Engineering
// Versio. DSP: common/FxSpaceEngine3.h (v1 sound: FxSpaceEngine.h, still
// used by VersioBeatMidiFxSpaceDub). No kick, no USB MIDI.
//
//   IN -> TINT (HPF + light chorus / flanger / phaser / pulse, always on)
//      -> x SEND -> ENGINE -> FILTER A -> + dry -> FILTER B -> TIME FX
//      -> DRIVE -> VCA -> OUT
//
// K0 (+ CV 1) 128 COMBINATIONS = 8 engines x 16 tints, switched at once:
//    HALL SHIMMER HPF-VERB REV-VERB GRAIN CLOUD TAPE DUB (16 steps each)
// K1 FX A  K2 FX B (per engine)  K3 FILTER  K4 MOD DEPTH
// K5 SEND (+ CV 6 = PULSE input: an envelope / LFO there pulses the send)
// K6 RESONANCE + SIDECHAIN depth (L = key, e.g. a kick, R out ducked by
//    it; L out = L through the FX)   SW0 MOD SPEED range SLOW / MID / FAST   SW1 SWEEP / PUMP / STEPS
// SEND up = more FX and faster (still slow, <= 1 Hz) modulation.
// GATE = clock (else the beat tracked from the audio, else free times).
// Button: taps = tap tempo for 32 beats (FX pulse + tape / data-bend on
// the taps), then back to the GATE clock. Held = RANDOM values + PULSE +
// TIME FX. Hold the button at power-up = bootloader.
// ---------------------------------------------------------------------------

#include "daisy_versio.h"
#include "util/CpuLoadMeter.h"
#include "Panel.h"
#include "BeatTracker.h"
#define FXS_FREE_TIME 1 // no clock: free times, no 120 BPM default
#define FXS_NORMALIZE 1 // output level follows the input level
#include "FxSpaceEngine3.h"

using namespace daisy;

DaisyVersio hw;

CpuLoadMeter cpu;

// ------------------------------------------------------------- controls ---
static constexpr size_t kBlock = 8; // 6 kHz control rate
static constexpr int    kKnobs = DaisyVersio::KNOB_LAST;

struct Cv
{
    float v = 0.f;
    void  Process(float raw) { v += 0.25f * (raw - v); }
};
Cv cv[kKnobs];

inline float RawKnob(int i)
{
    float r = 1.f - hw.knobs[i].GetRawFloat(); // Versio knobs are flipped
    return r < 0.f ? 0.f : (r > 1.f ? 1.f : r);
}

inline int Sw(int i)
{
    switch(hw.sw[i].Read())
    {
        case Switch3::POS_UP: return 0;
        case Switch3::POS_CENTER: return 1;
        default: return 2;
    }
}

static fxb::Controls FillControls()
{
    fxb::Controls c;
    c.engine = cv[0].v;
    c.a      = cv[1].v;
    c.b      = cv[2].v;
    c.cutoff = cv[3].v;
    c.depth  = cv[4].v;
    c.send   = cv[5].v; // K5 + CV 6: the pulse input
    // K6 = RESONANCE + SIDECHAIN depth together (L input ducks the R output)
    c.reso = cv[6].v;
    c.duck = cv[6].v;
    c.rate   = Sw(0);
    c.shape  = Sw(1);
    return c;
}

// --------------------------------------------------------------- audio ---
void AudioCallback(AudioHandle::InputBuffer  in,
                   AudioHandle::OutputBuffer out,
                   size_t                    size)
{
    cpu.OnBlockStart();
    for(int i = 0; i < kKnobs; i++)
        cv[i].Process(RawKnob(i));
    const size_t n = size > 64 ? 64 : size;
    // the clock: gate jack, else tracked from the input
    bt::Process(in[0], in[1], n, hw.gate.State());
    const fxb::Controls c = FillControls();
    fxb::Process(c, in, out, n);
    cpu.OnBlockEnd();
}

// Hold the front button while powering up (keep holding ~1 s, LEDs turn
// blue): the Seed restarts into its bootloader and waits for a new firmware
// in flash.daisy.audio / dfu-util, no BOOT/RESET buttons needed.
static void BootloaderGesture()
{
    uint32_t held = 0;
    for(int i = 0; i < 1500; i++)
    {
        hw.tap.Debounce();
        if(!hw.tap.RawState())
            return; // not held at power-up: normal start
        held++;
        if(held > 1000)
        {
            for(int k = 0; k < 4; k++)
                hw.SetLed(k, 0.f, 0.f, 1.f);
            hw.UpdateLeds();
            System::Delay(300);
            // Daisy bootloader (this build runs through it), wait forever
            System::ResetToBootloader(System::BootloaderMode::DAISY_INFINITE_TIMEOUT);
        }
        System::Delay(1);
    }
}

int main(void)
{
    hw.Init(true); // 480 MHz
    BootloaderGesture();
    hw.SetAudioBlockSize(kBlock);
    const float sr = hw.AudioSampleRate();

    hw.StartAdc();
    System::Delay(20);
    for(int i = 0; i < kKnobs; i++)
        cv[i].v = RawKnob(i);

    bt::Init(sr);
    fxb::Init(sr);
    fxb::Start(FillControls());
    cpu.Init(sr, kBlock);
    hw.StartAudio(AudioCallback);

    bool     wasPressed = false, holding = false;
    uint32_t pressAt = 0, lastTap = 0, tapN = 0;
    float    tapAvg = 0.f;
    uint32_t cpuAt = 0, cpuWarnUntil = 0;
    float    cpuPeak = 0.f, bf = 0.f;
    while(1)
    {
        const uint32_t now = System::GetNow();
        bt::Update();   // tempo / phase search (outside the audio callback)
        fxb::Service(); // clears the next engine's buffers after a K0 move
        if(now - cpuAt >= 250)
        {
            cpuAt         = now;
            const float l = cpu.GetMaxCpuLoad();
            cpuPeak       = (l == l) ? l : 0.f; // NaN right after Reset()
            cpu.Reset();
            if(cpuPeak > 0.95f)
                cpuWarnUntil = now + 1000;
        }

        // button: a short press is a TAP (tap tempo: 2+ taps set the global
        // time for 32 beats, then it goes back to the GATE clock); held
        // > 300 ms = RANDOM + PULSE + TIME FX until released
        hw.tap.Debounce();
        const bool pressed = hw.tap.Pressed();
        if(pressed && !wasPressed)
            pressAt = now;
        if(pressed && !holding && now - pressAt >= 300)
        {
            holding = true;
            fxb::Randomize(true);
        }
        if(!pressed && wasPressed)
        {
            if(holding)
            {
                holding = false;
                fxb::Randomize(false);
            }
            else
            {
                // the tap counts from its press
                const uint32_t dt = pressAt - lastTap;
                if(tapN > 0 && dt >= 150 && dt <= 2000)
                {
                    tapAvg = tapN > 1 ? 0.6f * tapAvg + 0.4f * (float)dt : (float)dt;
                    tapN++;
                    fxb::Tap(tapAvg * 0.001f);
                }
                else
                {
                    tapN = 1; // a first tap: no tempo yet
                    fxb::Tap(0.f);
                }
                lastTap = pressAt;
            }
        }
        wasPressed = pressed;

        // LEDs: 0 engine colour, 1 filter mod, 2 tint, 3 send + beat;
        // LED 1 flashes red on CPU overload
        if(bt::flash > 0.5f)
        {
            bt::flash = 0.f;
            bf        = bt::st.source != bt::SRC_FREE ? 1.f : 0.4f;
        }
        bf *= 0.85f;
        LedOut lo;
        fxb::Leds(lo, now, bf);
        for(int i = 0; i < 4; i++)
            hw.SetLed(i, lo.c[i][0], lo.c[i][1], lo.c[i][2]);
        if((int32_t)(cpuWarnUntil - now) > 0 && (now / 100) & 1)
            hw.SetLed(1, 1.f, 0.f, 0.f);
        hw.UpdateLeds();

        System::Delay(1);
    }
}
