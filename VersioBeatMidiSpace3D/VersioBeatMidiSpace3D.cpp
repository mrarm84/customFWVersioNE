// VersioBeatMidiSpace3D - a 3D game-audio space with a lush reverb, played
// mostly as one big DISTANCE FILTER. DSP: common/Space3DEngine.h.
//
// IN L = source A, IN R = source B (IN R empty -> B plays IN L).
// You stand halfway between them and walk away perpendicular (DISTANCE).
//
// K0 (+ CV 1) DISTANCE   0.25 m .. 80 m: filter 18 kHz .. 135 Hz, the 3D
//                        direct sound fades, the reverb takes over
// K1 PLACE               turns the pair on a 3D spiral (glides ~0.4 s)
// K2 DECAY               K3 RESONANCE (distance filter)
// K4 REVERB              K5 (+ CV 6) MOTION: slow auto-orbit + breathing
// K6 LEVEL (x1 at noon)
// SW0 SPACE: ROOM / HALL / CATHEDRAL     SW1 FILTER: LP 12 / LP 24 / BP
// Button tap = FREEZE on / off. GATE high = FREEZE while high.
// Hold the button at power-up = bootloader.
// ---------------------------------------------------------------------------

#include "daisy_versio.h"
#include "util/CpuLoadMeter.h"
#include "Panel.h"
#include "Space3DEngine.h"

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

static volatile bool freezeBtn = false;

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

static s3::Controls FillControls()
{
    s3::Controls c;
    c.dist   = cv[0].v;
    c.place  = cv[1].v;
    c.decay  = cv[2].v;
    c.reso   = cv[3].v;
    c.verb   = cv[4].v;
    c.motion = cv[5].v;
    c.level  = cv[6].v;
    c.space  = Sw(0);
    c.filt   = Sw(1);
    c.freeze = freezeBtn || hw.gate.State();
    return c;
}

void AudioCallback(AudioHandle::InputBuffer  in,
                   AudioHandle::OutputBuffer out,
                   size_t                    size)
{
    cpu.OnBlockStart();
    for(int i = 0; i < kKnobs; i++)
        cv[i].Process(RawKnob(i));
    const size_t n = size > 64 ? 64 : size;
    s3::Process(FillControls(), in, out, n);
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
    s3::Init(sr); // clears the reverb lines once, before the audio starts
    s3::Start(FillControls());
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

        // button: tap = FREEZE on / off
        hw.tap.Debounce();
        if(!hw.tap.Pressed())
            armed = true;
        else if(armed && hw.tap.RisingEdge())
            freezeBtn = !freezeBtn;

        LedOut lo;
        s3::Leds(lo);
        for(int i = 0; i < 4; i++)
            hw.SetLed(i, lo.c[i][0], lo.c[i][1], lo.c[i][2]);
        // CPU overload (audio may crackle): LED 3 flashes red
        if((int32_t)(cpuWarnUntil - now) > 0 && (now / 100) & 1)
            hw.SetLed(3, 1.f, 0.f, 0.f);
        hw.UpdateLeds();

        System::Delay(1);
    }
}
