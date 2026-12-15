// VersioBeatMidiFxStack4 - the 9in1 effects, retuned, picked by K0, and
// STACKED on a change: the effect you leave stays a bar under the new one.
// DSP: common/FxStackEngine4.h.
//
// K0 (+ CV 1) BENDER TAPE RESO DELAY REVERB CHORUS/PHASER SLICER
// K1 / K2 per effect  K3 TONE  K4 DRY/WET (TAPE: FAT)
// K5 (+ CV 6) SPACE   K6 LEVEL (x1 at noon)
// The old effect stays 50 ms under the new one, then fades out (50 ms).
// BENDER = the real DataBenderEngine (K1 TIME, K2 REPEATS + bend/break/corrupt).
// SW0: DATA BENDER corrupt type: DECIMATE | DROPOUT | DESTROY.
// SW1 = burst release: short, mid, long.   GATE = clock.
// Button: a short burst of more FX.
// Hold the button at power-up = bootloader.
// ---------------------------------------------------------------------------

#include "daisy_versio.h"
#include "util/CpuLoadMeter.h"
#include "Panel.h"
#include "BeatTracker.h"
#include "FxStackEngine4.h"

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

inline int Sw(int i)
{
    switch(hw.sw[i].Read())
    {
        case Switch3::POS_UP: return 0;
        case Switch3::POS_CENTER: return 1;
        default: return 2;
    }
}

static fs::Controls FillControls()
{
    fs::Controls c;
    c.mode  = cv[0].v;
    c.k1    = cv[1].v;
    c.k2    = cv[2].v;
    c.tone  = cv[3].v;
    c.mix   = cv[4].v;
    c.space = cv[5].v;
    c.level = cv[6].v;
    c.burst = Sw(1);
    c.corrupt = Sw(0);
    c.gate  = hw.gate.State();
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
    const fs::Controls c = FillControls();
    bt::Process(in[0], in[1], n, c.gate);
    fs::Process(c, in, out, n);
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

    // dim white while the SDRAM is cleared (shows the firmware is alive)
    for(int k = 0; k < 4; k++)
        hw.SetLed(k, 0.1f, 0.1f, 0.1f);
    hw.UpdateLeds();
    bt::Init(sr);
    fs::Init(sr); // clears the SDRAM lines once, before the audio starts
    fs::Start(FillControls());
    cpu.Init(sr, kBlock);
    hw.StartAudio(AudioCallback);

    bool     armed = false; // ignore a press still held from power-up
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

        // button: held = burst of more FX
        hw.tap.Debounce();
        const bool pressed = hw.tap.Pressed();
        if(!pressed)
            armed = true;
        fs::button = armed && pressed;

        LedOut lo;
        fs::Leds(lo);
        for(int i = 0; i < 4; i++)
            hw.SetLed(i, lo.c[i][0], lo.c[i][1], lo.c[i][2]);
        // CPU overload (audio may crackle): LED 3 flashes red
        if((int32_t)(cpuWarnUntil - now) > 0 && (now / 100) & 1)
            hw.SetLed(3, 1.f, 0.f, 0.f);
        hw.UpdateLeds();

        System::Delay(1);
    }
}
