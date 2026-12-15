// VersioBeatMidiFxSpaceDub - VersioBeatMidiFxSpace + a DUB STAB over USB
// MIDI: the kicks (CV 6 or USB MIDI notes) are counted in bars of 4, and
// the first kick of every bar sends a 2-note chord (C3 + Eb3, ch 2, 200 ms)
// to a synth, e.g. through an MPC (USB host) and its DIN MIDI out. The very
// first kick after a start (or a 2 s pause) also sends Program Change 1.
//
// VersioBeatMidiFxSpace - FX SPACE for the Noise Engineering Versio: 12
// "space" effects picked with K0 (delays, reverse delays, choruses,
// reverbs), all played with the same knobs, switches and jacks, then a
// little drive and a gentle VCA compressor on the output.
// DSP: common/FxSpaceEngine.h. Grew out of VersioBeatMidiFxEngines2 (no
// tape, bender or resonator any more).
//
//   IN -> ENGINE (K0) -> FILTER A (moves with the clock) -> 50 % wet with the
//   dry -> FILTER B (moves with the clock) -> + KICK (CV 6) -> DRIVE -> VCA -> OUT
//
// K0 ENGINE (+ CV 1): DELAY PING DUB CHO-ECHO | REVERSE FLIP |
//    CHORUS ENSEMBLE | HALL HPF-VERB REV-VERB SHIMMER
// K1 FX A  K2 FX B (per engine)  K3 FILTER  K4 MOD DEPTH  K5 KICK (one knob)
// K6 RESONANCE   SW0 MOD RATE bar / beat / 16th   SW1 SWEEP / PUMP / STEPS
// GATE = clock (else USB MIDI clock, else the beat tracked from the audio,
// else 120 BPM). CV 6 = KICK trigger, always. USB MIDI note = kick.
// Button press = HOLD on / off. Hold the button at power-up = bootloader.
//
// USB MIDI out (as in VersioBeatMidiLpgReso9in1Scope): CC 20..26 = jacks,
// CC 27 / 28 = input level, CC 29 = CPU, note 60 = gate, and the IN L / R
// scope on CC 30 / 31 (sync CC 102).
// ---------------------------------------------------------------------------

#include "daisy_versio.h"
#include "util/CpuLoadMeter.h"
#include "Panel.h"
#include "BeatTracker.h"
#include "FxSpaceEngine.h"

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

static void Send2(uint8_t a, uint8_t b)
{
    if(txLen + 2 > sizeof(txBuf))
        Flush();
    txBuf[txLen++] = a;
    txBuf[txLen++] = b;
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

// --------------------------------------------- dub stab on the kicks --
// Bar = 4 kicks; on the first kick of every bar: the chord. Note off after
// kLenMs (short stab, the synth's delay / reverb does the rest).
namespace stab
{
static constexpr uint8_t  kCh        = 1;  // MIDI channel 2 (CCs stay on 1)
static constexpr uint8_t  kProgram   = 0;  // Program Change 0 = patch 1
static constexpr uint8_t  kNotes[]   = {48, 51}; // C3 + Eb3: a minor stab
static constexpr uint8_t  kVelocity  = 100;
static constexpr uint32_t kEvery     = 4;    // kick tempo / 4
static constexpr uint32_t kLenMs     = 200;  // stab length
static constexpr uint32_t kRestartMs = 2000; // kicks stop this long: new start

static uint32_t seen = 0, inBar = 0, lastKickAt = 0, onAt = 0;
static bool     on = false, started = false;

static void NotesOff()
{
    for(uint8_t n : kNotes)
        usbmidi::Send3(0x80 | kCh, n, 0);
    on = false;
}

// kicks = total kicks so far (jack + MIDI)
static void Update(uint32_t now, uint32_t kicks)
{
    if(on && now - onAt >= kLenMs)
        NotesOff();
    while(seen != kicks)
    {
        seen++;
        bool pc = false;
        if(!started || now - lastKickAt > kRestartMs)
        {
            started = true;
            inBar   = 0; // this kick = beat 1
            pc      = true;
        }
        lastKickAt = now;
        if(inBar % kEvery == 0)
        {
            if(on)
                NotesOff();
            if(pc)
                usbmidi::Send2(0xC0 | kCh, kProgram);
            for(uint8_t n : kNotes)
                usbmidi::Send3(0x90 | kCh, n, kVelocity);
            on   = true;
            onAt = now;
        }
        inBar++;
    }
}
} // namespace stab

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

static void Process(const float* l, const float* r, size_t n)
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

static void Update()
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

// --------------------------------------------------- CV 6: kick trigger --
// The jack is knob + CV summed. A jump of > 0.15 within ~1 ms is a kick
// (its height = velocity); the slow part is the K5 knob value, so a kick
// never moves the kick knob itself.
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
static float    kickKnob = 0.3f;
volatile bool   midiGate = false; // USB MIDI clock as a beat gate
// kicks counted for the dub stab: jack kicks in the audio callback, MIDI
// kicks in the main loop (two counters, so neither write races the other)
volatile uint32_t jackKicks = 0;
static uint32_t   midiKicks = 0;

static void TrigInit()
{
    const float x = RawKnob(5);
    for(int j = 0; j < 8; j++)
        jt.h[j] = x;
    jt.base  = x;
    kickKnob = x;
}

static void ScanKickJack()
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
            fxb::Kick(pn::Clamp(j.peak / 0.6f, 0.25f, 1.f));
            jackKicks = jackKicks + 1;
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
    kickKnob = j.base;
}

static fxb::Controls FillControls()
{
    fxb::Controls c;
    c.engine = cv[0].v;
    c.a      = cv[1].v;
    c.b      = cv[2].v;
    c.cutoff = cv[3].v;
    c.depth  = cv[4].v;
    c.kick   = kickKnob;
    c.reso   = cv[6].v;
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
    ScanKickJack();
#if USB_MIDI
    InLevel(in[0], size, 0);
    InLevel(in[1], size, 1);
    scope::Process(in[0], in[1], size);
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
            // any note = the kick, except our own stab channel (in case a
            // host echoes it back: that would loop)
            if(nn.velocity > 0 && nn.channel != stab::kCh)
            {
                fxb::Kick(pn::Clamp((float)nn.velocity / 127.f, 0.1f, 1.f));
                midiKicks++;
            }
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

    bool     wasPressed = false;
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

        // button: every press toggles HOLD
        hw.tap.Debounce();
        const bool pressed = hw.tap.Pressed();
        if(pressed && !wasPressed)
            fxb::hold = !fxb::hold;
        wasPressed = pressed;

        // LEDs: 0 engine colour (white blink = HOLD), 1 filter A, 2 filter
        // B, 3 kick (red) + beat blip; LED 1 flashes red on CPU overload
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
            usbmidi::Update(now, vals, hw.gate.State());
            stab::Update(now, jackKicks + midiKicks);
            scope::Update();
            usbmidi::Flush();
        }
#endif
        System::Delay(1);
    }
}
