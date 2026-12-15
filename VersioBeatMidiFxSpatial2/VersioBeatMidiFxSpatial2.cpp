// VersioBeatMidiFxSpatial2 - VersioBeatMidiFxPulse with a 3D game-audio
// scene in front of the FX. DSP: common/FxSpatialEngine2.h.
//
//   IN L = kick / bass, in the CENTRE.  IN R = the rest, split in 3 bands,
//   each one a source placed around the kick. You (the listener) walk away
//   from the kick: level, air absorption, floor reflection, ear cues, and
//   more room (the K0 FX) the further you go.
//
// K0 ENGINE = the room (+ CV 1): DELAY PING DUB CHO-ECHO MULTITAP | REVERSE
//    FLIP | CHORUS ENSEMBLE PHASER | HALL DARK HPF-VERB ECHO-VERB REV-VERB
//    SHIMMER (100 ms crossfade, the old FX fed into the new, as before)
// K1 FX A  K2 FX B (per engine)  K3 DISTANCE  K4 MOD DEPTH  K5 HAT  K6 PLACE
// SW0 MOD RATE (slow): 1 cycle / 64 bars | / 8 bars | / 2 beats
// SW1 PULSE: SMOOTH | LPG | VCA (pinged every beat, or by the CV 6 hats)
// Button tap = THROW (0.25 s up, 0.5 s down: more send, wet opened and
// saturated). Hold the button 3 s = HOLD on / off. Hold it at power-up =
// bootloader. GATE = clock. CV 6 = hi-hat. USB MIDI: clock out + hat note.
// ---------------------------------------------------------------------------

#include "daisy_versio.h"
#include "util/CpuLoadMeter.h"
#include "Panel.h"
#include "BeatTracker.h"
#include "FxSpatialEngine2.h"

#ifndef MIDI_CC_OUT
#define MIDI_CC_OUT 0 // 1 = the old jack CC / gate note / scope stream
#endif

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

// everything one main-loop pass sends goes out as ONE USB transfer (Flush):
// with no retries a second transfer right after the first finds the
// endpoint busy and is lost
static uint8_t txBuf[192];
static size_t  txLen = 0;

static void Flush()
{
    if(txLen)
        midi.SendMessage(txBuf, txLen);
    txLen = 0;
}

static void Send3(uint8_t a, uint8_t b, uint8_t c)
{
    if(txLen + 3 > sizeof(txBuf))
        Flush();
    txBuf[txLen++] = a;
    txBuf[txLen++] = b;
    txBuf[txLen++] = c;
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
[[maybe_unused]] static void Update(uint32_t now, const float* vals, bool gate)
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

static void Send1(uint8_t a)
{
    if(usbmidi::txLen + 1 > sizeof(usbmidi::txBuf))
        usbmidi::Flush();
    usbmidi::txBuf[usbmidi::txLen++] = a;
}

// -------------------------------------------------- MIDI clock out --
// 24 clocks per beat, counted from the beat tracker's beat + phase, so the
// clock follows whatever the Versio runs on. At most 2 clocks per 1 ms pass
// (catches up smoothly); a jump of more than a beat resyncs.
namespace clockout
{
static uint32_t sent    = 0;
static bool     init    = false;
static bool     started = false;

static uint32_t Target()
{
    uint32_t b, b2;
    float    ph;
    do // the audio callback may move the beat on between the reads
    {
        b  = bt::st.beat;
        ph = bt::st.phase;
        b2 = bt::st.beat;
    } while(b != b2);
    int t = (int)(ph * 24.f);
    t     = t < 0 ? 0 : (t > 23 ? 23 : t);
    return b * 24u + (uint32_t)t;
}

// master = false while a USB MIDI clock comes in (the host leads)
static void Update(bool master)
{
    if(!master)
    {
        init = started = false;
        return;
    }
    const uint32_t t = Target();
    const int32_t  d = (int32_t)(t - sent);
    if(!init || d < -24 || d > 24)
    {
        // start-up, or the beat counter jumped (a gate clock appeared and
        // restarted at beat 1): resync, Start again on the next bar line
        sent    = t;
        init    = true;
        started = false;
        return;
    }
    for(int i = 0; i < 2 && (int32_t)(t - sent) > 0; i++)
    {
        sent++;
        if(!started && sent % 96 == 0) // bar line (4 beats)
        {
            Send1(0xFA); // Start
            started = true;
        }
        Send1(0xF8); // Timing Clock
    }
}
} // namespace clockout

// -------------------------------------------- hat hit -> MIDI note --
namespace hatnote
{
static constexpr uint8_t  kCh    = 0;  // MIDI channel 1
static constexpr uint8_t  kNote  = 42; // GM closed hi-hat
static constexpr uint32_t kLenMs = 30;
static uint32_t           seen = 0, onAt = 0;
static bool               on = false;

static void Update(uint32_t now, uint32_t hits, float vel)
{
    if(on && now - onAt >= kLenMs)
    {
        usbmidi::Send3(0x80 | kCh, kNote, 0);
        on = false;
    }
    if(hits != seen)
    {
        seen = hits;
        if(on)
            usbmidi::Send3(0x80 | kCh, kNote, 0);
        int v = (int)(vel * 127.f + 0.5f);
        v     = v < 1 ? 1 : (v > 127 ? 127 : v);
        usbmidi::Send3(0x90 | kCh, kNote, (uint8_t)v);
        on   = true;
        onAt = now;
    }
}
} // namespace hatnote

// ------------------------------------------- audio-input oscilloscope --
namespace scope
{
static constexpr int   kLen   = 256;  // points per frame
static constexpr int   kDecim = 2;    // 48 kHz / 2 = 24 kHz, 10.7 ms
static constexpr int   kAuto  = 2400; // 50 ms at 48 kHz without a crossing
static constexpr float kArm   = -0.02f; // below this arms the trigger,
static constexpr float kFire  = 0.f;    // then crossing 0 going up fires it
static constexpr uint8_t kCcL = 30, kCcR = 31, kCcSync = 102;

enum : uint8_t
{
    ARMED,   // audio callback waits for the trigger
    CAPTURE, // audio callback fills buf
    READY,   // main loop sends buf, then re-arms
};
volatile uint8_t state = ARMED;
int16_t          buf[2][kLen];

// audio-callback side
static int   pos = 0, dec = 0, wait = 0;
static bool  armed  = false;
static float acc[2] = {0.f, 0.f};

static inline int16_t Q(float x)
{
    x = x < -1.f ? -1.f : (x > 1.f ? 1.f : x);
    return (int16_t)(x * 32767.f);
}

[[maybe_unused]] static void Process(const float* l, const float* r, size_t n)
{
    if(state == READY)
        return;
    for(size_t i = 0; i < n; i++)
    {
        if(state == ARMED)
        {
            if(l[i] < kArm)
                armed = true;
            const bool fire = (armed && l[i] >= kFire) || ++wait >= kAuto;
            if(!fire)
                continue;
            state = CAPTURE;
            pos = dec = wait = 0;
            armed           = false;
            acc[0] = acc[1] = 0.f;
        }
        acc[0] += l[i];
        acc[1] += r[i];
        if(++dec < kDecim)
            continue;
        buf[0][pos] = Q(acc[0] / kDecim);
        buf[1][pos] = Q(acc[1] / kDecim);
        acc[0] = acc[1] = 0.f;
        dec             = 0;
        if(++pos >= kLen)
        {
            __atomic_signal_fence(__ATOMIC_SEQ_CST); // buf before the flag
            state = READY;
            return;
        }
    }
}

// main-loop side: one point per call (call once per ms)
static int sendPos = -1; // -1 = not sending

static void SendPoint(uint8_t cc, int v14)
{
    usbmidi::Send3(0xB0 | usbmidi::kChannel, cc, (v14 >> 7) & 0x7F);
    usbmidi::Send3(0xB0 | usbmidi::kChannel, cc + 32, v14 & 0x7F);
}

[[maybe_unused]] static void Update()
{
    if(state != READY)
        return;
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
    if(sendPos < 0)
    {
        sendPos = 0;
        usbmidi::Send3(0xB0 | usbmidi::kChannel, kCcSync, 127);
    }
    SendPoint(kCcL, (buf[0][sendPos] + 32768) >> 2);
    SendPoint(kCcR, (buf[1][sendPos] + 32768) >> 2);
    if(++sendPos >= kLen)
    {
        // frame done: back to the middle (0 V), sync low, re-arm
        SendPoint(kCcL, 8192);
        SendPoint(kCcR, 8192);
        usbmidi::Send3(0xB0 | usbmidi::kChannel, kCcSync, 0);
        sendPos = -1;
        __atomic_signal_fence(__ATOMIC_SEQ_CST);
        state = ARMED;
    }
}
} // namespace scope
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

// ------------------------------------------------- CV 6: hi-hat trigger --
// The jack is knob + CV summed. A jump of > 0.15 within ~1 ms is a hat
// (its height = velocity); the slow part is the K5 knob value, so a hat
// never moves the hat knob itself.
struct JackTrig
{
    float h[8];
    int   hi   = 0;
    bool  high = false;
    float base = 0.f, peak = 0.f;
    int   pend  = 0;
    int   highT = 0;
};
static JackTrig jt;
static float    hatKnob = 0.3f;
volatile bool   midiGate = false; // USB MIDI clock as a beat gate
// hats from the jack (audio callback) -> a MIDI note in the main loop
volatile uint32_t jackHats   = 0;
volatile float    jackHatVel = 1.f;

static void TrigInit()
{
    const float x = RawKnob(5);
    for(int j = 0; j < 8; j++)
        jt.h[j] = x;
    jt.base  = x;
    hatKnob = x;
}

static void ScanHatJack()
{
    JackTrig&   j   = jt;
    const float x   = RawKnob(5);
    const float old = j.h[j.hi & 7]; // 8 blocks = 1.3 ms ago
    j.h[j.hi & 7]   = x;
    j.hi++;
    if(!j.high)
    {
        if(x - old > 0.15f && x - j.base > 0.15f)
        {
            j.high = true;
            j.pend = 2; // velocity: the peak over the next 2 blocks
            j.peak = x - j.base;
        }
        else
            j.base += (x - j.base) * 0.02f; // ~8 ms
    }
    else
    {
        j.peak = fmaxf(j.peak, x - j.base);
        if(j.pend > 0 && --j.pend == 0)
        {
            const float v = pn::Clamp(j.peak / 0.6f, 0.25f, 1.f);
            fxb::Hat(v);
            jackHatVel = v;
            jackHats   = jackHats + 1;
        }
        j.highT++;
        if(x - j.base < 0.07f || old - x > 0.1f)
            j.high = false;
        else if(j.highT > 12000) // held 2 s: a new knob value
        {
            j.high = false;
            j.base = x;
        }
        if(!j.high)
            j.highT = 0;
    }
    hatKnob = j.base;
}

static fxb::Controls FillControls()
{
    fxb::Controls c;
    c.engine = cv[0].v;
    c.a      = cv[1].v;
    c.b      = cv[2].v;
    c.dist   = cv[3].v;
    c.depth  = cv[4].v;
    c.hat   = hatKnob;
    c.place  = cv[6].v;
    c.rate   = Sw(0);
    c.shape  = Sw(1);
    return c;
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

void AudioCallback(AudioHandle::InputBuffer  in,
                   AudioHandle::OutputBuffer out,
                   size_t                    size)
{
    cpu.OnBlockStart();
    for(int i = 0; i < kKnobs; i++)
        cv[i].Process(RawKnob(i));
    ScanHatJack();
#if USB_MIDI
    InLevel(in[0], size, 0);
    InLevel(in[1], size, 1);
#if MIDI_CC_OUT
    scope::Process(in[0], in[1], size);
#endif
#endif
    const size_t n = size > 64 ? 64 : size;
    // the clock: gate jack or MIDI clock, else tracked from the input
    bt::Process(in[0], in[1], n, hw.gate.State() || midiGate);
    const fxb::Controls c = FillControls();
    fxb::Process(c, in, out, n);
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
        if(e.type == NoteOn)
        {
            const NoteOnEvent nn = e.AsNoteOn();
            // any note = the hat, except our own hat note (in case a host
            // echoes it back: that would play every hat twice)
            const bool own = nn.channel == hatnote::kCh && nn.note == hatnote::kNote;
            if(nn.velocity > 0 && !own)
                fxb::Hat(pn::Clamp((float)nn.velocity / 127.f, 0.1f, 1.f));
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
    TrigInit();

    bt::Init(sr);
    fxb::Init(sr);
    fxb::Start(FillControls());
    cpu.Init(sr, kBlock);
    hw.StartAudio(AudioCallback);
#if USB_MIDI
    envAtt = 1.f - expf(-1.f / (0.005f * sr)); // 5 ms
    envRel = 1.f - expf(-1.f / (0.150f * sr)); // 150 ms
    usbmidi::Init();
#endif

    bool     wasPressed = false, holdDone = false;
    uint32_t pressAt    = 0;
    uint32_t cpuAt = 0, cpuWarnUntil = 0;
    float    cpuPeak = 0.f, bf = 0.f;
    while(1)
    {
        const uint32_t now = System::GetNow();
        bt::Update();   // tempo / phase search (outside the audio callback)
        fxb::Service(); // clears the next engine's buffers after a K0 move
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

        // button: a press = THROW into the FX; held 3 s = HOLD on / off
        hw.tap.Debounce();
        const bool pressed = hw.tap.Pressed();
        if(pressed && !wasPressed)
        {
            fxb::Throw();
            pressAt  = now;
            holdDone = false;
        }
        if(pressed && !holdDone && now - pressAt >= 3000)
        {
            fxb::hold = !fxb::hold;
            holdDone  = true;
        }
        wasPressed = pressed;

        // LEDs: 0 engine colour (white blink = HOLD), 1 filter A, 2 filter
        // B, 3 hat (red) + beat blip; LED 1 flashes red on CPU overload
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

#if USB_MIDI
        {
            float vals[usbmidi::kValues];
            for(int k = 0; k < kKnobs; k++)
                vals[k] = cv[k].v;
            vals[kKnobs]     = inLevel[0];
            vals[kKnobs + 1] = inLevel[1];
            vals[kKnobs + 2] = cpuPeak > 1.f ? 1.f : cpuPeak;
#if MIDI_CC_OUT
            usbmidi::Update(now, vals, hw.gate.State());
            scope::Update();
#else
            (void)vals;
#endif
            clockout::Update(now - midiClockAt >= 500); // no clock coming in
            hatnote::Update(now, jackHats, jackHatVel);
            usbmidi::Flush();
        }
#endif
        System::Delay(1);
    }
}
