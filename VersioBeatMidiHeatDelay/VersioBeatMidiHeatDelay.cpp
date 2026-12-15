// VersioBeatMidiHeatDelay - 100 % wet saturators + a long clocked delay with
// reverb. No dry blend, no level knob. DSP: common/HeatDelayEngine.h.
//
// K0 (+ CV 1) MODE: TUBE TAPE GLUE OPTO IRON PUNCH DIODE DUB, then 9SAT
//             9CONTOUR 9COMP 9GRIT 9DUB 9TAPE 9REVERSE (the delay keeps
//             running when the mode changes)
// K1 DRIVE  K2 BURST  K3 ATTACK  K4 DECAY
// K5 (+ CV 6) SEND to the delay   K6 delay FEEDBACK
// SW0 delay 1 / 4 / 8 bars   SW1 TONE DARK / WARM / OPEN
// GATE ticks = tempo of the delay + burst
// Button: held = full send to the delay, a tap sends one beat
// Hold the button at power-up = bootloader.
// ---------------------------------------------------------------------------

#include "daisy_versio.h"
#include "util/CpuLoadMeter.h"
#include "Panel.h"
#include "HeatDelayEngine.h"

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

static hd::Controls FillControls()
{
    hd::Controls c;
    c.mode  = cv[0].v;
    c.drive = cv[1].v;
    c.burst = cv[2].v;
    c.att   = cv[3].v;
    c.dec   = cv[4].v;
    c.send  = cv[5].v;
    c.fb    = cv[6].v;
    c.row   = Sw(0);
    c.col   = Sw(1);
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
    const hd::Controls c = FillControls();
    hd::Process(c, in, out, n);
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
    hd::Init(sr); // clears the SDRAM lines once, before the audio starts
    hd::Start(FillControls());
    cpu.Init(sr, kBlock);
    hw.StartAudio(AudioCallback);

    bool     armed = false; // ignore a press still held from power-up
    uint32_t cpuAt = 0, cpuWarnUntil = 0;
    while(1)
    {
        const uint32_t now = System::GetNow();
        if(now - cpuAt >= 250)
        {
            cpuAt         = now;
            const float l = cpu.GetMaxCpuLoad();
            cpu.Reset();
            if(l == l && l > 0.95f)
                cpuWarnUntil = now + 1000;
        }

        // button: full send to the delay
        hw.tap.Debounce();
        const bool pressed = hw.tap.Pressed();
        if(!pressed)
            armed = true;
        hd::button = armed && pressed;

        LedOut lo;
        hd::Leds(lo);
        for(int i = 0; i < 4; i++)
            hw.SetLed(i, lo.c[i][0], lo.c[i][1], lo.c[i][2]);
        // CPU overload (audio may crackle): LED 3 flashes red
        if((int32_t)(cpuWarnUntil - now) > 0 && (now / 100) & 1)
            hw.SetLed(3, 1.f, 0.f, 0.f);
        hw.UpdateLeds();

        System::Delay(1);
    }
}
