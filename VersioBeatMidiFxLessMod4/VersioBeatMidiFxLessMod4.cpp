// VersioBeatMidiFxLessMod4 - SIDECHAIN + one plain FX, almost no modulation,
// for the Noise Engineering Versio. DSP: common/FxLessModEngine4.h.
//
// K0 (+ CV 1) FX: FOLD COMB RESO FLANGER CHORUS ECHO ECHO-VERB VERB
// K1 FX A  K2 FX B  K3 TONE  K4 DRY/WET (0 = dry + sidechain only)
// K5 (+ CV 6) SIDECHAIN depth  K6 SIDECHAIN release (30 ms .. 1 s)
// SW0 KEY   THRU (IN L key + through, OUT R ducked) | KEY (IN L key only) | GATE
// SW1 DUCKS ALL | FX (only the wet) | DRY (only the dry)
// GATE = clock (and the key in GATE mode). Button: taps = tap tempo, held =
// FREEZE. Hold the button at power-up = bootloader.
// ---------------------------------------------------------------------------

#include "daisy_versio.h"
#include "util/CpuLoadMeter.h"
#include "Panel.h"
#include "BeatTracker.h"
#include "FxLessModEngine4.h"

using namespace daisy;

DaisyVersio hw;

CpuLoadMeter cpu;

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

static lm::Controls FillControls()
{
    lm::Controls c;
    c.fx      = cv[0].v;
    c.a       = cv[1].v;
    c.b       = cv[2].v;
    c.tone    = cv[3].v;
    c.mix     = cv[4].v;
    c.duck    = cv[5].v;
    c.release = cv[6].v;
    c.key     = Sw(0);
    c.target  = Sw(1);
    c.gate    = hw.gate.State();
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
    const lm::Controls c = FillControls();
    bt::Process(in[0], in[1], n, c.gate); // the clock: gate, else tracked
    lm::Process(c, in, out, n);
    cpu.OnBlockEnd();
}

// Hold the front button while powering up (~1 s, LEDs turn blue): the Seed
// restarts into its bootloader and waits for a new firmware.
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
    hw.Init(true); // 480 MHz
    BootloaderGesture();
    hw.SetAudioBlockSize(kBlock);
    const float sr = hw.AudioSampleRate();

    hw.StartAdc();
    System::Delay(20);
    for(int i = 0; i < kKnobs; i++)
        cv[i].v = RawKnob(i);

    bt::Init(sr);
    lm::Init(sr);
    lm::Start(FillControls());
    cpu.Init(sr, kBlock);
    hw.StartAudio(AudioCallback);

    bool     wasPressed = false, holding = false;
    uint32_t pressAt = 0, lastTap = 0, tapN = 0;
    float    tapAvg = 0.f;
    uint32_t cpuAt = 0, cpuWarnUntil = 0;
    while(1)
    {
        const uint32_t now = System::GetNow();
        bt::Update(); // tempo / phase search (outside the audio callback)
        if(now - cpuAt >= 250)
        {
            cpuAt         = now;
            const float l = cpu.GetMaxCpuLoad();
            cpu.Reset();
            if(l == l && l > 0.95f)
                cpuWarnUntil = now + 1000;
        }

        // button: a short press = TAP (2+ taps set the time for 32 beats),
        // held > 300 ms = FREEZE until released
        hw.tap.Debounce();
        const bool pressed = hw.tap.Pressed();
        if(pressed && !wasPressed)
            pressAt = now;
        if(pressed && !holding && now - pressAt >= 300)
        {
            holding = true;
            lm::Freeze(true);
        }
        if(!pressed && wasPressed)
        {
            if(holding)
            {
                holding = false;
                lm::Freeze(false);
            }
            else
            {
                const uint32_t dt = pressAt - lastTap;
                if(tapN > 0 && dt >= 150 && dt <= 2000)
                {
                    tapAvg = tapN > 1 ? 0.6f * tapAvg + 0.4f * (float)dt : (float)dt;
                    tapN++;
                    lm::Tap(tapAvg * 0.001f);
                }
                else
                {
                    tapN = 1;
                    lm::Tap(0.f);
                }
                lastTap = pressAt;
            }
        }
        wasPressed = pressed;

        // LEDs; LED 1 flashes red on CPU overload
        LedOut lo;
        lm::Leds(lo);
        for(int i = 0; i < 4; i++)
            hw.SetLed(i, lo.c[i][0], lo.c[i][1], lo.c[i][2]);
        if((int32_t)(cpuWarnUntil - now) > 0 && (now / 100) & 1)
            hw.SetLed(1, 1.f, 0.f, 0.f);
        hw.UpdateLeds();

        System::Delay(1);
    }
}
