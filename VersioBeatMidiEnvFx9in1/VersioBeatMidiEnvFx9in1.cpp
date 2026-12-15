// VersioBeatMidiEnvFx9in1 - the 9in1 idea once more, with the LPG replaced
// by an ENV VCA (envelope + amp) and a reverb on every mode. K0 picks one of
// nine colours after the VCA (no button gesture, no switch grid):
//
//   K0:  SAT  CONTOUR  COMP  GRIT  DUB  TAPE  REVERSE  BENDER  SLICER
//
// Every knob does the same job in every mode (common/EnvFxEngine.h):
//   K0 MODE (+CV 1)  K1 ATTACK  K2 DECAY  K3 TIME  K4 LEVEL (+CV 5)
//   K5 AMOUNT (CCW = clean in every mode)  K6 REVERB
//   SW0 = envelope AD | ASR | LOOP   SW1 = trigger GATE | BEAT | AUDIO
// A mode change fades over 0.5 s (half a beat when clocked), shorter when
// the CPU runs short. Button = manual gate. USB MIDI notes = gate, MIDI
// clock = beat. IN R unpatched (silent) = a copy of IN L.
//
// USB MIDI (USB_MIDI=1, the default) sends, on channel 1: CC 20..26 = jack
// 0..6 (14-bit, LSB on CC 52..58), CC 27 / 28 = audio in L / R level, CC 29
// = CPU load, note 60 = the gate.
// ---------------------------------------------------------------------------

#include "daisy_versio.h"
#include "util/CpuLoadMeter.h"
#include "Panel.h"
#include "BeatTracker.h"
#include "EnvFxEngine.h"

using namespace daisy;

DaisyVersio hw;

#ifndef USB_MIDI
#define USB_MIDI 1
#endif

#if USB_MIDI
MidiUsbHandler midi;

namespace usbmidi
{
static constexpr uint8_t  kChannel  = 0;  // MIDI channel 1
static constexpr uint8_t  kCcBase   = 20; // jack k -> CC 20 + k (MSB)
static constexpr uint8_t  kLsbOff   = 32; // LSB on CC 52 + k
static constexpr uint8_t  kGateNote = 60;
static constexpr uint32_t kPeriodMs = 2;    // scan rate (500 Hz)
static constexpr uint32_t kResendMs = 1000; // full refresh
static constexpr int      kHyst     = 6;    // 14-bit steps of noise to ignore
static constexpr int      kValues   = DaisyVersio::KNOB_LAST + 3; // + in L/R, CPU

int      sent[kValues];
bool     gateSent = false;
uint32_t lastScan = 0, lastFull = 0;

static void Send3(uint8_t a, uint8_t b, uint8_t c)
{
    uint8_t msg[3] = {a, b, c};
    midi.SendMessage(msg, 3);
}

static void SendCc(int k, int v14)
{
    Send3(0xB0 | kChannel, kCcBase + k, (v14 >> 7) & 0x7F);
    Send3(0xB0 | kChannel, kCcBase + kLsbOff + k, v14 & 0x7F);
}

static void Init()
{
    MidiUsbHandler::Config cfg;
    cfg.transport_config.periph = MidiUsbTransport::Config::INTERNAL;
    // no retries: with no host attached a send just fails instead of
    // stalling the UI loop
    cfg.transport_config.tx_retry_count = 0;
    midi.Init(cfg);
    for(int k = 0; k < kValues; k++)
        sent[k] = -1000;
}

// main loop: vals = 7 smoothed jack values + in L/R level + CPU, all 0..1
static void Update(uint32_t now, const float* vals, bool gate)
{
    if(now - lastScan < kPeriodMs)
        return;
    lastScan        = now;
    const bool full = now - lastFull >= kResendMs;
    if(full)
        lastFull = now;

    if(gate != gateSent)
    {
        gateSent = gate;
        Send3((gate ? 0x90 : 0x80) | kChannel, kGateNote, gate ? 127 : 0);
    }

    for(int k = 0; k < kValues; k++)
    {
        int v = (int)(vals[k] * 16383.f + 0.5f);
        v     = v < 0 ? 0 : (v > 16383 ? 16383 : v);
        // ends always reach 0 / 16383 despite the hysteresis
        const bool edge = (v == 0 || v == 16383) && v != sent[k];
        if(full || edge || abs(v - sent[k]) > kHyst)
        {
            sent[k] = v;
            SendCc(k, v);
        }
    }
}
} // namespace usbmidi
#endif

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

volatile bool midiGate = false; // USB MIDI clock as a beat gate

Panel pnl;
static void FillPanel(Panel& p)
{
    for(int k = 0; k < kKnobs; k++)
    {
        p.k[k] = cv[k].v;
        p.s[k] = 0.f;
    }
    p.row    = Sw(0);
    p.col    = Sw(1);
    p.gate   = hw.gate.State(); // the raw gate jack is the trigger
    p.a      = false;
    p.action = 0;
}

// --------------------------------------------------------------- audio ---
#if USB_MIDI
// audio input level for USB MIDI CC 27/28
volatile float inLevel[2] = {0.f, 0.f};
static float   envAtt = 0.f, envRel = 0.f;
static void    InLevel(const float* x, size_t n, int ch)
{
    float e = inLevel[ch];
    for(size_t i = 0; i < n; i++)
    {
        const float a = fabsf(x[i]);
        e += (a > e ? envAtt : envRel) * (a - e);
    }
    inLevel[ch] = e > 1.f ? 1.f : e;
}
#endif

static float ticksPerBlockInv = 0.f;

void AudioCallback(AudioHandle::InputBuffer  in,
                   AudioHandle::OutputBuffer out,
                   size_t                    size)
{
    cpu.OnBlockStart();
    const uint32_t t0 = System::GetTick();
    for(int i = 0; i < kKnobs; i++)
        cv[i].Process(RawKnob(i));

#if USB_MIDI
    InLevel(in[0], size, 0);
    InLevel(in[1], size, 1);
#endif
    const size_t n = size > 64 ? 64 : size;

    // beat (BEAT trigger, clocked TIME, half-beat fades, LED 3 blips): gate
    // clock or MIDI clock, otherwise tracked from the input
    bt::Process(in[0], in[1], n, hw.gate.State() || midiGate);

    FillPanel(pnl);
    efx::Process(pnl, in, out, n);

    // this block's load, for the engine's next block (fade length guard)
    efx::cpuLoad = (float)(System::GetTick() - t0) * ticksPerBlockInv;
    cpu.OnBlockEnd();
}

#if USB_MIDI
// ------------------------------------------------------- USB MIDI input --
static uint32_t midiTicks = 0, midiClockAt = 0;
static void     MidiIn(uint32_t now)
{
    midi.Listen();
    while(midi.HasEvents())
    {
        MidiEvent e = midi.PopEvent();
        // a note off (or a note on at velocity 0) lets go
        if(e.type == NoteOff || (e.type == NoteOn && e.AsNoteOn().velocity == 0))
        {
            if(efx::midiHeld > 0)
                efx::midiHeld = efx::midiHeld - 1;
            continue;
        }
        if(e.type == NoteOn) // any note = gate (+ retrigger)
        {
            efx::midiHeld = efx::midiHeld + 1;
            efx::midiReq  = efx::midiReq + 1;
        }
        else if(e.type == SystemRealTime)
        {
            if(e.srt_type == TimingClock)
            {
                midiTicks++;
                midiClockAt = now;
            }
            else if(e.srt_type == Start)
                midiTicks = 0;
        }
    }
    // high for the first half of every beat while the clock is running
    midiGate = (now - midiClockAt < 500) && (midiTicks % 24) < 12;
}
#endif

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
#if USB_MIDI
            // Daisy bootloader (this build runs through it), wait forever
            System::ResetToBootloader(System::BootloaderMode::DAISY_INFINITE_TIMEOUT);
#else
            // internal-flash build: the chip's own DFU mode
            System::ResetToBootloader(System::BootloaderMode::STM);
#endif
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

    efx::Init(sr); // clears the SDRAM lines once, before the audio starts
    bt::Init(sr);
    FillPanel(pnl);
    efx::Activate(pnl);
    cpu.Init(sr, kBlock);
    ticksPerBlockInv
        = 1.f / ((float)System::GetTickFreq() * (float)kBlock / sr);
    hw.StartAudio(AudioCallback);
#if USB_MIDI
    envAtt = 1.f - expf(-1.f / (0.005f * sr)); // 5 ms
    envRel = 1.f - expf(-1.f / (0.150f * sr)); // 150 ms
    usbmidi::Init();
#endif

    // CPU: peak load of the audio callback over the last 250 ms
    uint32_t cpuAt = 0, cpuWarnUntil = 0;
    float    cpuPeak = 0.f;
    uint32_t beatAt   = 0;
    bool     beatDown = false;
    while(1)
    {
        const uint32_t now = System::GetNow();
        bt::Update(); // tempo / phase search (outside the audio callback)
#if USB_MIDI
        MidiIn(now);
#endif

        if(now - cpuAt >= 250)
        {
            cpuAt         = now;
            const float l = cpu.GetMaxCpuLoad();
            cpuPeak       = (l == l) ? l : 0.f; // NaN right after Reset()
            cpu.Reset();
            if(cpuPeak > 0.95f)
                cpuWarnUntil = now + 1000;
        }

        // the button is a manual gate in every mode
        hw.tap.Debounce();
        efx::button = hw.tap.Pressed();

        // -------------------------------------------------------- LEDs ----
        if(bt::flash > 0.5f)
        {
            bt::flash = 0.f;
            beatAt    = now;
            beatDown  = bt::flashDown;
        }
        LedOut lo;
        efx::Leds(lo);
        for(int i = 0; i < 4; i++)
            hw.SetLed(i, lo.c[i][0], lo.c[i][1], lo.c[i][2]);

        // beat blip on LED 3 (40 ms): green = beat tracked from the audio,
        // orange = gate / MIDI clock, white = beat 1 of the bar
        const uint8_t src = bt::st.source;
        if(src != bt::SRC_FREE && now - beatAt < 40)
        {
            if(beatDown)
                hw.SetLed(3, 1.f, 1.f, 1.f);
            else if(src == bt::SRC_GATE)
                hw.SetLed(3, 1.f, 0.4f, 0.f);
            else
                hw.SetLed(3, 0.f, 1.f, 0.f);
        }

        // CPU overload (audio may crackle): LED 1 flashes red; a fade that
        // had to be shortened flashes LED 2 red
        if((int32_t)(cpuWarnUntil - now) > 0 && (now / 100) & 1)
            hw.SetLed(1, 1.f, 0.f, 0.f);
        if(efx::showFast)
            hw.SetLed(2, 1.f, 0.f, 0.f);

        hw.UpdateLeds();
#if USB_MIDI
        {
            float vals[usbmidi::kValues];
            for(int k = 0; k < kKnobs; k++)
                vals[k] = cv[k].v;
            vals[kKnobs]     = inLevel[0];
            vals[kKnobs + 1] = inLevel[1];
            vals[kKnobs + 2] = cpuPeak > 1.f ? 1.f : cpuPeak;
            usbmidi::Update(now, vals, hw.gate.State());
        }
#endif
        System::Delay(1);
    }
}
