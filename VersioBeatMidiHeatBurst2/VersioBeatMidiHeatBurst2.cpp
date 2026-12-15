// VersioBeatMidiHeatBurst2 - a saturating unit with little heat bursts.
// Always: OUT = IN + a little HEAT of the current drive / saturator /
// compressor mode (level matched). GATE jack or the button: a BURST of
// extra heat with its own attack and decay. L and R are separate.
// DSP: common/HeatBurstEngine2.h.
//
// K0 (+ CV 1) TUBE TAPE GLUE OPTO IRON PUNCH DIODE DUB, then the EnvFx9in1
//             colours 9SAT 9CONTOUR 9COMP 9GRIT 9DUB 9TAPE 9REVERSE
// K1 HEAT  K2 BURST  K3 ATTACK  K4 DECAY
// K5 (+ CV 6) SEND (delay / reverb of the mode; off after a mode change
//             until K5 moves)   K6 LEVEL (x1 at noon)
// SW0 burst -> HEAT / HEAT + THROW / THROW   SW1 TONE DARK / WARM / OPEN
// Hold the button at power-up = bootloader.
// ---------------------------------------------------------------------------

#include "daisy_versio.h"
#include "util/CpuLoadMeter.h"
#include "Panel.h"
#include "HeatBurstEngine2.h"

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

static hb2::Controls FillControls()
{
    hb2::Controls c;
    c.mode  = cv[0].v;
    c.heat  = cv[1].v;
    c.burst = cv[2].v;
    c.att   = cv[3].v;
    c.dec   = cv[4].v;
    c.send  = cv[5].v;
    c.level = cv[6].v;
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
    const hb2::Controls c = FillControls();
    hb2::Process(c, in, out, n);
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
    hb2::Init(sr); // clears the SDRAM lines once, before the audio starts
    hb2::Start(FillControls());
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

        // button: held = manual gate (burst)
        hw.tap.Debounce();
        const bool pressed = hw.tap.Pressed();
        if(!pressed)
            armed = true;
        hb2::button = armed && pressed;

        LedOut lo;
        hb2::Leds(lo);
        for(int i = 0; i < 4; i++)
            hw.SetLed(i, lo.c[i][0], lo.c[i][1], lo.c[i][2]);
        // CPU overload (audio may crackle): LED 3 flashes red
        if((int32_t)(cpuWarnUntil - now) > 0 && (now / 100) & 1)
            hw.SetLed(3, 1.f, 0.f, 0.f);
        hw.UpdateLeds();

        System::Delay(1);
    }
}
