// VersioBeatMidiDelayVerb - delays and reverbs, dual mono and clean, for
// the Noise Engineering Versio. DSP: common/DelayVerbEngine.h.
//
// K0 (+ CV 1) MODE: ECHO DUB MULTITAP ECHO>VERB ROOM HALL DARK-HALL VERB>ECHO
// K1 TIME / DECAY  K2 FEEDBACK / PRE-DELAY  K3 TONE  K4 DRY/WET
// K5 (+ CV 6) COLOUR 0..20 %  K6 LEVEL (x1 at noon)
// SW0, SW1: no function. GATE = clock.
// Button: FX ON / OFF (toggle; OFF lets the tails ring out).
// Hold the button at power-up = bootloader.
// ---------------------------------------------------------------------------

#include "daisy_versio.h"
#include "util/CpuLoadMeter.h"
#include "Panel.h"
#include "BeatTracker.h"
#include "DelayVerbEngine.h"

using namespace daisy;

DaisyVersio hw;

CpuLoadMeter cpu;

static constexpr size_t kBlock = 8;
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

static dv::Controls FillControls()
{
    dv::Controls c;
    c.mode   = cv[0].v;
    c.a      = cv[1].v;
    c.b      = cv[2].v;
    c.tone   = cv[3].v;
    c.mix    = cv[4].v;
    c.colour = cv[5].v;
    c.level  = cv[6].v;
    c.gate   = hw.gate.State();
    return c;
}

void AudioCallback(AudioHandle::InputBuffer  in,
                   AudioHandle::OutputBuffer out,
                   size_t                    size)
{
    cpu.OnBlockStart();
    for(int i = 0; i < kKnobs; i++)
        cv[i].Process(RawKnob(i));
    const size_t       n = size > 64 ? 64 : size;
    const dv::Controls c = FillControls();
    bt::Process(in[0], in[1], n, c.gate);
    dv::Process(c, in, out, n);
    cpu.OnBlockEnd();
}

static void BootloaderGesture()
{
    uint32_t held = 0;
    for(int i = 0; i < 1500; i++)
    {
        hw.tap.Debounce();
        if(!hw.tap.RawState())
            return;
        held++;
        if(held > 1000)
        {
            for(int k = 0; k < 4; k++)
                hw.SetLed(k, 0.f, 0.f, 1.f);
            hw.UpdateLeds();
            System::Delay(300);
            System::ResetToBootloader(System::BootloaderMode::DAISY_INFINITE_TIMEOUT);
        }
        System::Delay(1);
    }
}

int main(void)
{
    hw.Init(true);
    BootloaderGesture();
    hw.SetAudioBlockSize(kBlock);
    const float sr = hw.AudioSampleRate();

    hw.StartAdc();
    System::Delay(20);
    for(int i = 0; i < kKnobs; i++)
        cv[i].v = RawKnob(i);

    bt::Init(sr);
    dv::Init(sr);
    dv::Start(FillControls());
    cpu.Init(sr, kBlock);
    hw.StartAudio(AudioCallback);

    // ignore the release of the power-up press
    bool     wasPressed = true;
    uint32_t cpuAt = 0, cpuWarnUntil = 0;
    while(1)
    {
        const uint32_t now = System::GetNow();
        bt::Update();
        if(now - cpuAt >= 250)
        {
            cpuAt         = now;
            const float l = cpu.GetMaxCpuLoad();
            cpu.Reset();
            if(l == l && l > 0.95f)
                cpuWarnUntil = now + 1000;
        }

        // button: each press toggles the FX on / off
        hw.tap.Debounce();
        const bool pressed = hw.tap.Pressed();
        if(pressed && !wasPressed)
            dv::Toggle();
        wasPressed = pressed;

        LedOut lo;
        dv::Leds(lo);
        for(int i = 0; i < 4; i++)
            hw.SetLed(i, lo.c[i][0], lo.c[i][1], lo.c[i][2]);
        if((int32_t)(cpuWarnUntil - now) > 0 && (now / 100) & 1)
            hw.SetLed(1, 1.f, 0.f, 0.f);
        hw.UpdateLeds();

        System::Delay(1);
    }
}
