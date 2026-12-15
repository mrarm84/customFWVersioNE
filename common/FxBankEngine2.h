// FxBankEngine2.h - FX BANK: 12 effect "engines" picked with K0 (like the
// models of a macro oscillator), all played with the same controls, plus a
// kick that is always on CV 6.
//
//   IN --+--> ENGINE (K0) --> FILTER A (moves with the clock) --+
//        |                                                      +-> 50 / 50 --> FILTER B (moves) --+--> OUT
//        +--------------------------- dry ----------------------+                                  |
//   KICK (CV 6, MIDI) ---------------------------------------------------------------------------+
//
// The engines are the real Data Bender, Tape Mangler, Resonator and
// StarLab reverb (+ a stereo chorus) from common/, each with a fixed
// submode and K1 / K2 on its two most useful parameters. Everything that
// moves follows the clock: the gate jack, else USB MIDI clock, else the
// beat tracked from the audio, else 120 BPM (BeatTracker.h). The filters
// are synced to it, the bender / tape times lock to it, the resonator is
// plucked by it and the chorus LFO runs at 1 cycle per 2 bars.
//
// K0 ENGINE  K1 FX A  K2 FX B  K3 FILTER (both cutoffs)  K4 MOD DEPTH
// K5 KICK (one knob: short + snappy -> longer, deeper, warmer)
// K6 RESONANCE (both filters)
// SW0 MOD RATE  1 bar | 1 beat | 1/16     SW1 MOD SHAPE  SWEEP | PUMP | STEPS
// button tap = HOLD (bender freeze, tape stop, resonator / reverb infinite)
//
// A K0 move switches once K0 has settled on an engine for 50 ms, so a fast
// sweep across the bank no longer starts (and leaves ringing) every engine
// it passes. The previous engine is fed silence and rings out alongside the
// new one: 0.5 s after a long run, shorter after a quick visit (twice the
// time it played, at least 50 ms). After that the main loop clears its
// buffers (Service(), never in the audio callback), so it starts clean next
// time. Between two engines of the same family (e.g. ECHO -> PING) the
// buffers carry on with the new settings after an 8 ms dip; the resonator
// is the exception (its combs would sweep to the new pitches and ring), it
// fades out and restarts clean.
//
// v2 (VersioBeatMidiFxEngines2): the K0 settle, the run-length tails and
// the clean resonator restart, against ringing on fast engine changes.
// v2b: the buffer clears are spread out (16 kB per main-loop pass instead of
// 4-5 MB of SDRAM at once, which choked the audio callback, worst under the
// heavy reverb) and only what this firmware reads is cleared; the chorus
// LFO runs once per block.
#pragma once
#include "daisy_seed.h"
#include "daisysp.h"
#include <string.h>
#include <math.h>
#include "Panel.h"
#include "BeatTracker.h"
#include "DataBenderEngine.h"
#include "TapeEngine.h"
#include "ResonatorEngine.h"
#include "ReverbMode.h"

namespace fxb
{
using namespace daisy;

static constexpr float kTwoPi = 6.2831853f;

// ------------------------------------------------------------- engines ---
enum Kind : uint8_t
{
    K_BENDER,
    K_TAPE,
    K_RESO,
    K_VERB,
};

enum Engine : uint8_t
{
    E_GLITCH,  // bender: clocked slice repeats
    E_BEND,    // bender micro: pitched micro loops
    E_CRUSH,   // bender: silences + decimate / crush
    E_ECHO,    // tape echo
    E_PING,    // tape ping-pong
    E_REVERSE, // tape, reversed echoes
    E_WARBLE,  // tape warble: chorus / vibrato / flanger
    E_WORN,    // tape, 3 heads, old tape
    E_STRINGS, // resonator: string chord
    E_BELLS,   // resonator: bell partials
    E_HALL,    // reverb + chorus
    E_SHIMMER, // shimmer reverb + chorus
    E_COUNT,
};

struct Preset
{
    uint8_t kind;
    float   trim;    // wet level match (measured with tools/fxbank_render)
    float   r, g, b; // LED 0 colour
};
static Preset kPre[E_COUNT] = {
    {K_BENDER, 0.83f, 1.0f, 0.0f, 0.0f},  // GLITCH   red
    {K_BENDER, 1.90f, 1.0f, 0.0f, 0.5f},  // BEND     pink
    {K_BENDER, 1.00f, 1.0f, 0.25f, 0.0f}, // CRUSH    red-orange
    {K_TAPE, 1.00f, 1.0f, 0.55f, 0.0f},   // ECHO     amber
    {K_TAPE, 1.85f, 0.9f, 0.9f, 0.0f},    // PING     yellow
    {K_TAPE, 1.19f, 1.0f, 0.0f, 1.0f},    // REVERSE  magenta
    {K_TAPE, 1.05f, 0.3f, 1.0f, 0.6f},    // WARBLE   mint
    {K_TAPE, 1.25f, 0.6f, 0.3f, 0.05f},   // WORN     brown
    {K_RESO, 5.00f, 0.4f, 1.0f, 0.0f},    // STRINGS  lime
    {K_RESO, 10.00f, 0.0f, 0.6f, 1.0f},    // BELLS    ice blue
    {K_VERB, 2.40f, 0.0f, 0.1f, 1.0f},    // HALL     blue
    {K_VERB, 3.50f, 0.6f, 0.2f, 1.0f},    // SHIMMER  violet
};

struct Controls
{
    float engine = 0.f; // K0 (+ CV 1)
    float a      = 0.5f; // K1 FX A
    float b      = 0.5f; // K2 FX B
    float cutoff = 1.f; // K3
    float depth  = 0.f; // K4
    float kick   = 0.3f; // K5 (trigger-free)
    float reso   = 0.2f; // K6
    int   rate   = 1;   // SW0
    int   shape  = 0;   // SW1
};

// UI -> audio
static volatile bool     hold    = false;
static volatile uint32_t kickReq = 0;
static volatile float    kickVel = 1.f;
inline void              Kick(float vel)
{
    kickVel = vel;
    kickReq = kickReq + 1;
}

// state: one slot per engine family (they own the buffers). The running
// engine's slot is S_RUN; after a K0 move the previous family rings out as
// S_TAIL (fed silence, 0.5 s fade), then S_DIRTY until the main loop has
// cleared its buffers (S_CLEAN), so every family starts clean next time.
enum SlotState : uint8_t
{
    S_CLEAN,
    S_RUN,
    S_TAIL,
    S_DIRTY,
};
struct Slot
{
    volatile uint8_t st  = S_CLEAN;
    int              eng  = 0;  // the preset it plays
    int              next = -1; // same-family move: dip, then this preset
    float            g   = 0.f; // S_RUN: fade-in gain
    float            g0 = 0.f, t = 0.f, tInc = 0.f; // S_TAIL: fade
    float            run  = 0.f;    // samples it has played (tail length)
    bool             restart = false; // same-family dip ends in a clean start
    Controls         c; // S_TAIL: the knobs it had
};
static constexpr int   kKinds    = 4;
static constexpr float kTailSecs = 0.5f;
static constexpr float kTailMin  = 0.05f;
static constexpr float kSettle   = 0.05f; // K0 must rest on a zone this long
static constexpr float kDipSecs  = 0.008f;
static Slot            slot[kKinds];
static volatile int    cur  = E_ECHO; // the engine under K0
static int             zone = E_ECHO;
static int             pendZ = E_ECHO; // K0 zone waiting to settle
static float           pendT = 0.f;    // samples it has been there
static float           sr = 48000.f, isr = 1.f / 48000.f;
static uint32_t        seed     = 1;
static bool            fillTail = false; // fills for a tail: no clock

// shown on the LEDs
static float wetAcc = 0.f; // sum of wet^2 (level checks in tools/)
static volatile float modShowA = 0.f, modShowB = 0.f, kickShow = 0.f,
                      wetShow = 0.f, changeShow = 0.f;

// --------------------------------------------------------- small DSP -----
inline float Sat(float x) // tanh-like, smooth, |x| < 3
{
    x = pn::Clamp(x, -3.f, 3.f);
    return x * (27.f + x * x) / (27.f + 9.f * x * x);
}

// TPT state-variable low-pass (stable under fast modulation)
struct Lp
{
    float ic1 = 0.f, ic2 = 0.f;
    float Process(float x, float a1, float a2, float a3)
    {
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1            = 2.f * v1 - ic1;
        ic2            = 2.f * v2 - ic2;
        return v2;
    }
};
struct LpCoef
{
    float a1 = 1.f, a2 = 0.f, a3 = 0.f;
    void  Set(float hz, float q)
    {
        hz            = pn::Clamp(hz, 20.f, 0.45f * sr);
        const float g = tanf(3.14159265f * hz * isr);
        const float k = 1.f / q;
        a1            = 1.f / (1.f + g * (g + k));
        a2            = g * a1;
        a3            = g * a2;
    }
};
static Lp     fa[2], fbF[2];
static LpCoef ca, cbC;

// stereo chorus for the reverbs: two modulated taps per side, LFO locked to
// the clock (one cycle per 8 beats)
static constexpr uint32_t kChLen = 4096, kChM = kChLen - 1;
static float              chBuf[2][kChLen];
static uint32_t           chW = 0;
inline void               ChorusClear()
{
    memset(chBuf, 0, sizeof(chBuf));
}
inline void Chorus(float* l, float* r, size_t n, float depth)
{
    const float base = 0.011f * sr, dep = (0.0015f + 0.0045f * depth) * sr;
    // the LFO moves a fraction of a sample per block: once per block is enough
    const float ph = bt::Pos(0, 8) * 0.125f; // 0..1 per 8 beats
    float       d1s[2], d2s[2];
    for(int c = 0; c < 2; c++)
    {
        const float p0 = kTwoPi * (ph + 0.25f * (float)c);
        d1s[c]         = base + dep * (0.5f + 0.5f * sinf(p0));
        d2s[c]         = base * 1.6f + dep * (0.5f + 0.5f * sinf(p0 + 2.1f));
    }
    for(size_t i = 0; i < n; i++)
    {
        float* x[2] = {l, r};
        for(int c = 0; c < 2; c++)
        {
            chBuf[c][chW & kChM] = x[c][i];
            const float d1 = d1s[c], d2 = d2s[c];
            const float y  = 0.5f
                            * (pn::ReadFrac(chBuf[c], kChM, chW, d1)
                               + pn::ReadFrac(chBuf[c], kChM, chW, d2));
            x[c][i] = 0.75f * x[c][i] + 0.75f * y;
        }
        chW++;
    }
}

// ----------------------------------------------------------------- kick ---
// Short, snappy, warm, low-passed. One knob (K5) sets everything: CCW is a
// tight 100 ms knock with a click, CW a deeper, warmer 400 ms kick. Plays
// at 30 % of full scale (x velocity). The knob is read at each hit.
struct KickVoice
{
    float ph = 0.f, amp = 0.f, aDec = 0.f, pEnv = 0.f, pDec = 0.f;
    float fEnd = 50.f, fSpan = 200.f, clk = 0.f, clkDec = 0.f, clkAmt = 0.f;
    float drive = 1.f, driveN = 1.f, lpC = 0.1f, lp1 = 0.f, lp2 = 0.f;
    float vel = 1.f, hpX = 0.f;
    pn::Rng rng;

    void Trigger(float v, float k)
    {
        k                = pn::Clamp(k, 0.f, 1.f);
        const float t60  = 0.10f + 0.30f * k;
        aDec             = expf(-6.9078f / (t60 * sr));
        fEnd             = 58.f - 14.f * k;
        fSpan            = fEnd * (4.5f - 1.5f * k);
        pDec             = expf(-1.f / ((0.006f + 0.016f * k) * sr));
        clkAmt           = 0.40f * (1.f - k) + 0.06f;
        clkDec           = expf(-1.f / (0.0012f * sr));
        drive            = 1.3f + 2.2f * k;
        driveN           = 1.f / Sat(drive);
        lpC              = pn::OnePole(3200.f - 2200.f * k, sr);
        vel              = v;
        amp = pEnv = clk = 1.f;
        ph               = 0.f;
    }
    float Process()
    {
        if(amp < 0.0003f)
        {
            lp1 *= 0.99f;
            lp2 *= 0.99f;
            return lp2 * 0.3f * vel;
        }
        ph += (fEnd + fSpan * pEnv) * isr;
        if(ph >= 1.f)
            ph -= 1.f;
        pEnv *= pDec;
        const float nz = rng.B();
        const float hp = nz - hpX; // a bright click: differentiated noise
        hpX            = nz;
        float s = sinf(kTwoPi * ph) * amp + clkAmt * clk * hp * 0.5f;
        amp *= aDec;
        clk *= clkDec;
        s = Sat(s * drive) * driveN;
        lp1 += (s - lp1) * lpC;
        lp2 += (lp1 - lp2) * lpC;
        return lp2 * 0.3f * vel;
    }
};
static KickVoice kick;
static uint32_t  kickSeen = 0;

// -------------------------------------------------------- engine glue ----
static dbe::Controls ctl;
static Panel         pnl;

inline void FillPanelDefaults(Panel& p, bool pulse)
{
    p.row    = 0;
    p.col    = 0;
    p.gate   = pulse;
    p.a      = fillTail ? false : hold;
    p.action = 0;
}

static void FillBender(int e, const Controls& c)
{
    ctl              = dbe::Controls();
    ctl.mix          = 1.f; // wet only, mixed below
    ctl.gate         = fillTail ? false : bt::st.pulse;
    ctl.freeze       = fillTail ? false : hold;
    ctl.unique       = true;
    ctl.windowMs     = 6.f;
    ctl.width        = 1.f;
    switch(e)
    {
        case E_GLITCH: // K1 slice length (clock ratios), K2 repeats
            ctl.mode          = dbe::MACRO_TRAVERSE;
            ctl.time          = c.a;
            ctl.repeats       = c.b;
            ctl.brk           = 0.25f;
            ctl.reverseChance = 0.2f;
            ctl.shuffle       = 0.3f;
            break;
        case E_BEND: // K1 pitch (noon = 1x), K2 loop length
            ctl.mode    = dbe::MICRO;
            ctl.bend    = c.a;
            ctl.time    = c.b;
            ctl.repeats = 0.45f;
            ctl.brk     = 0.15f;
            break;
        default: // E_CRUSH: K1 length, K2 crush
            ctl.mode         = dbe::MACRO_SILENCE;
            ctl.time         = c.a;
            ctl.repeats      = 0.3f;
            ctl.brk          = 0.45f;
            ctl.corrupt      = c.b;
            ctl.corruptType  = dbe::C_DECIMATE;
            ctl.corruptColor = 0.6f;
            break;
    }
}

static void FillTape(int e, const Controls& c, Panel& p)
{
    FillPanelDefaults(p, !fillTail && bt::st.pulse);
    // K1 TIME (clock ratios when clocked), K2 FEEDBACK unless noted
    p.k[0] = c.a;
    p.k[1] = c.b * 0.9f;
    p.k[2] = 1.f; // wet only
    p.k[3] = 0.25f; // wow
    p.k[4] = 0.2f;  // flutter
    p.k[5] = 0.3f;  // drive
    p.k[6] = 0.55f; // tone
    p.s[0] = 0.1f;  // age
    p.s[1] = 0.05f; // hiss
    p.s[2] = 0.f;   // R head offset
    p.s[3] = 0.5f;  // tap spacing
    p.s[4] = 0.25f; // low cut ~55 Hz
    p.s[5] = 0.5f;  // stop time
    p.s[6] = 0.5f;  // spin back
    switch(e)
    {
        case E_ECHO: break;
        case E_PING: p.row = 1; break;
        case E_REVERSE: p.col = 1, p.s[2] = 0.3f; break;
        case E_WARBLE: // K2 = wow & flutter depth
            p.col  = 2;
            p.k[1] = 0.35f;
            p.k[3] = 0.15f + 0.6f * c.b;
            p.k[4] = 0.1f + 0.5f * c.b;
            p.s[2] = 0.5f;
            break;
        default: // E_WORN: 3 heads, K2 = AGE
            p.row  = 2;
            p.k[1] = 0.45f;
            p.k[3] = 0.4f;
            p.k[5] = 0.5f;
            p.k[6] = 0.4f;
            p.s[0] = c.b;
            p.s[1] = 0.15f + 0.3f * c.b;
            break;
    }
}

static void FillReso(int e, const Controls& c, Panel& p)
{
    FillPanelDefaults(p, !fillTail && bt::st.pulse); // plucked by the clock
    p.k[0] = c.a;  // pitch C1..C6, semitones
    p.k[2] = 1.f;  // wet only
    p.k[3] = c.b;  // decay
    p.k[4] = 0.55f;
    p.k[5] = 0.5f;
    p.k[6] = 0.25f;
    p.s[0] = 0.5f; // fine
    p.s[1] = 1.f;  // quantize
    p.s[2] = 1.f;  // input level x2
    p.s[3] = 0.45f; // pluck level
    p.s[4] = 0.3f;
    p.s[5] = 0.5f;
    p.s[6] = 0.08f; // glide
    if(e == E_STRINGS)
    {
        p.row  = 0; // STRING
        p.col  = 0; // CHORD
        p.k[1] = 7.5f / 8.f; // m7
    }
    else
    {
        p.row  = 2; // BELL
        p.col  = 1; // HARMONIC
        p.k[1] = 6.5f / 8.f; // plate partials
    }
}

static void FillVerb(int e, const Controls& c, Panel& p)
{
    FillPanelDefaults(p, false); // a gate would toggle infinite: not used
    p.k[0] = 0.5f;               // size unity
    p.k[1] = c.a;                // DECAY
    p.k[2] = 1.f;                // wet only
    p.k[3] = 0.42f;              // tone
    p.k[4] = 0.f;                // shimmer
    p.k[5] = 0.35f;              // pre-delay ~13 ms
    p.k[6] = 0.f;
    p.s[0] = 4.5f / 6.f; // shimmer +1 oct
    p.s[1] = 0.45f;      // tail modulation
    p.s[2] = 0.5f;
    p.s[3] = 0.5f;
    p.s[4] = 0.f;
    p.s[5] = 0.6f;
    p.s[6] = 0.15f;
    p.row  = 1; // DENSE
    p.col  = 0; // HALL
    if(e == E_SHIMMER)
    {
        p.k[4] = c.b * 0.85f; // K2 = SHIMMER
        p.row  = 2;           // DIFFUSE
    }
}

static float chorusDepth = 0.5f;

static void Activate(int e, const Controls& c)
{
    switch(kPre[e].kind)
    {
        case K_BENDER:
            FillBender(e, c);
            dbe::SetInitialMix(1.f);
            break;
        case K_TAPE:
            FillTape(e, c, pnl);
            tape::Activate(pnl);
            break;
        case K_RESO:
            FillReso(e, c, pnl);
            rez::Activate(pnl);
            break;
        default:
            FillVerb(e, c, pnl);
            rvb::Activate(pnl);
            break;
    }
}

static void RunEngine(int                e,
                      const Controls&    c,
                      const float* const* in,
                      float**            out,
                      size_t             n)
{
    switch(kPre[e].kind)
    {
        case K_BENDER:
            FillBender(e, c);
            dbe::Process(ctl, in, out, n);
            break;
        case K_TAPE:
            FillTape(e, c, pnl);
            tape::Process(pnl, in, out, n);
            break;
        case K_RESO:
            FillReso(e, c, pnl);
            rez::Process(pnl, in, out, n);
            break;
        default:
            FillVerb(e, c, pnl);
            rvb::Process(pnl, in, out, n);
            // HALL: K2 = chorus depth; SHIMMER: a fixed medium chorus
            chorusDepth = e == E_HALL ? c.b : 0.5f;
            Chorus(out[0], out[1], n, chorusDepth);
            break;
    }
}

// ------------------------------------------------------------ public ----
inline void Init(float s)
{
    sr  = s;
    isr = 1.f / s;
    dbe::Init(sr, 0x1234u);
    tape::Init(sr);
    rez::Init(sr);
    rvb::Init(sr);
    ChorusClear();
    for(int k = 0; k < kKinds; k++)
        slot[k].st = S_CLEAN;
}

// ------------------------------------------------ background clearing ---
// A family's buffers are megabytes of SDRAM (tape 4 MB, bender 4 MB, reverb
// 3 MB). One memset of that from the main loop floods the cache and the
// SDRAM bus for tens of ms and the audio callback overruns (a crushed,
// broken sound, worst under the reverb, the heaviest engine). So the main
// loop clears 16 kB per pass, one family at a time, and only what can be
// read again (the reverb's 2 MB echo line only behind its write head, the
// pre-delay is ~13 ms here; its reverse buffer is not used here).
struct Region
{
    uint8_t* p;
    uint32_t bytes;
};
static constexpr uint32_t kClearChunk = 16384;
static Region             clrReg[12];
static int                clrN = 0, clrI = 0, clrKind = -1;
static uint32_t           clrOff = 0;

inline void ClrAdd(void* p, uint32_t bytes)
{
    clrReg[clrN++] = {(uint8_t*)p, bytes};
}

static void ClearBegin(int k)
{
    clrN = clrI = 0;
    clrOff      = 0;
    clrKind     = k;
    switch(k)
    {
        case K_BENDER:
            ClrAdd(dbe::ringL, sizeof(dbe::ringL));
            ClrAdd(dbe::ringR, sizeof(dbe::ringR));
            break;
        case K_TAPE:
            ClrAdd(tape::ringL, sizeof(tape::ringL));
            ClrAdd(tape::ringR, sizeof(tape::ringR));
            break;
        case K_RESO: ClrAdd(rez::buf, sizeof(rez::buf)); break;
        default:
        {
            ClrAdd(starlab::lineBuf, sizeof(starlab::lineBuf));
            ClrAdd(starlab::apBuf, sizeof(starlab::apBuf));
            ClrAdd(starlab::difBuf, sizeof(starlab::difBuf));
            ClrAdd(starlab::shimBuf, sizeof(starlab::shimBuf));
            ClrAdd(starlab::frzBuf, sizeof(starlab::frzBuf));
            // echo line: 16384 samples (0.34 s) behind the write head
            const uint32_t kBack = 16384, M = starlab::kEchoMask;
            const uint32_t from  = (starlab::echoW - kBack) & M;
            if(from + kBack <= M + 1)
                ClrAdd(&starlab::echoBuf[from], kBack * 4);
            else
            {
                ClrAdd(&starlab::echoBuf[from], (M + 1 - from) * 4);
                ClrAdd(starlab::echoBuf, (from + kBack - (M + 1)) * 4);
            }
            ClrAdd(chBuf, sizeof(chBuf));
            break;
        }
    }
}

// the small state the engines' own Clear() / Init() reset
static void ClearFinish(int k)
{
    switch(k)
    {
        case K_BENDER:
            dbe::corr[0].Init();
            dbe::corr[1].Init();
            dbe::rngState ^= (++seed) * 2654435761u + 1u;
            if(dbe::rngState == 0)
                dbe::rngState = 0x9E3779B9u;
            dbe::StartPeriod();
            break;
        case K_TAPE: tape::lpS[0] = tape::lpS[1] = tape::hpS[0] = tape::hpS[1] = 0.f; break;
        case K_RESO:
            for(int c = 0; c < 2; c++)
                for(int v = 0; v < rez::kV; v++)
                {
                    rez::cb[c][v].lp = rez::cb[c][v].apz = 0.f;
                    rez::dCur[c][v]                      = 0.f;
                }
            break;
        default:
            for(int i = 0; i < starlab::kLines; i++)
                starlab::g[i] = starlab::lpS[i] = starlab::hpS[i] = 0.f;
            for(int i = 0; i < starlab::kDifs; i++)
                starlab::difAmt[i] = 0.f;
            starlab::echoLp = 0.f;
            starlab::yL = starlab::yR = starlab::yPL = starlab::yPR = 0.f;
            starlab::xPrev = starlab::aa = 0.f;
            break;
    }
}

// main loop: clears the buffers of a family whose tail has died away, a
// bit per call. Call it every pass (~1 ms).
inline void Service()
{
    if(clrKind < 0)
    {
        for(int k = 0; k < kKinds; k++)
            if(slot[k].st == S_DIRTY)
            {
                __atomic_signal_fence(__ATOMIC_SEQ_CST);
                ClearBegin(k);
                break;
            }
        if(clrKind < 0)
            return;
    }
    uint32_t budget = kClearChunk;
    while(budget > 0 && clrI < clrN)
    {
        Region&        r = clrReg[clrI];
        const uint32_t m = r.bytes - clrOff < budget ? r.bytes - clrOff : budget;
        memset(r.p + clrOff, 0, m);
        clrOff += m;
        budget -= m;
        if(clrOff >= r.bytes)
            clrI++, clrOff = 0;
    }
    if(clrI < clrN)
        return;
    ClearFinish(clrKind);
    __atomic_signal_fence(__ATOMIC_SEQ_CST);
    slot[clrKind].st = S_CLEAN;
    clrKind          = -1;
}

// mod state
static float       smA = 0.f, smB = 0.f, rndA = 0.f, rndB = 0.f;
static int32_t     lastCyc = -1;
static pn::Rng     mrng;
static float       wet[2][64], tmp[2][64];
static const float kZeros[64] = {};

// K0 moved to engine z: switch at once, the old family rings out
static void SwitchTo(int z, const Controls& c)
{
    const int ko = kPre[cur].kind, kn = kPre[z].kind;
    cur          = z;
    hold         = false; // a new engine starts live
    changeShow   = 1.f;
    if(ko == kn)
    {
        // same family: a 3 ms dip, then the new settings; the buffers (and
        // the tail in them) carry on
        Slot& s   = slot[kn];
        s.next    = s.eng == z ? -1 : z;
        // resonator: the combs would glide to the new pitches with all
        // their energy (a swept ring), so it fades out and restarts clean
        s.restart = s.next >= 0 && kn == K_RESO;
        return;
    }
    // only one long tail at a time: an older one gets out of the way fast
    for(int k = 0; k < kKinds; k++)
        if(slot[k].st == S_TAIL)
            slot[k].tInc = fmaxf(slot[k].tInc, 1.f / (0.01f * sr));
    Slot& o = slot[ko];
    if(o.st == S_RUN)
    {
        o.st   = S_TAIL;
        o.g0   = o.g;
        o.t    = 0.f;
        // a quick visit rings out quickly: twice the time it played
        const float secs = pn::Clamp(2.f * o.run * isr, kTailMin, kTailSecs);
        o.tInc    = 1.f / (secs * sr);
        o.c       = c;
        o.next    = -1;
        o.restart = false;
    }
    Slot& nw = slot[kn];
    nw.eng     = z;
    nw.next    = -1;
    nw.restart = false;
    if(nw.st == S_TAIL) // came back while it was still ringing: carry on
    {
        nw.st = S_RUN;
        nw.g  = nw.g0 * (1.f - nw.t) * (1.f - nw.t);
    }
    // S_CLEAN starts in Process(); S_DIRTY waits for the main loop's clear
}

inline void Process(const Controls&            c,
                    AudioHandle::InputBuffer  in,
                    AudioHandle::OutputBuffer out,
                    size_t                    size)
{
    const size_t n = size > 64 ? 64 : size;

    // ---- K0: engine (hysteresis), switched once it has settled
    const int z = pn::Zone(c.engine, E_COUNT, zone);
    if(z != pendZ)
    {
        pendZ = z;
        pendT = 0.f;
    }
    else if(z != cur && (pendT += (float)n) >= kSettle * sr)
        SwitchTo(z, c);
    {
        Slot& s = slot[kPre[cur].kind];
        if(s.st == S_CLEAN) // fresh buffers: start it
        {
            s.eng     = cur;
            s.next    = -1;
            s.restart = false;
            s.g       = 0.f;
            s.run     = 0.f;
            Activate(cur, c);
            s.st = S_RUN;
        }
    }

    // ---- the running engine (+ one ringing out), summed into wet
    memset(wet, 0, sizeof(wet));
    float*             tp[2]  = {tmp[0], tmp[1]};
    const float* const zin[2] = {kZeros, kZeros};
    const float        gStep  = 1.f / (0.003f * sr); // 3 ms fade-in
    const float        dStep  = 1.f / (kDipSecs * sr);
    for(int k = 0; k < kKinds; k++)
    {
        Slot& s = slot[k];
        if(s.st == S_RUN)
        {
            fillTail = false;
            RunEngine(s.eng, c, in, tp, n);
            const float tr = kPre[s.eng].trim;
            for(size_t i = 0; i < n; i++)
            {
                s.g = s.next >= 0 ? fmaxf(0.f, s.g - dStep) : fminf(1.f, s.g + gStep);
                wet[0][i] += tmp[0][i] * s.g * tr;
                wet[1][i] += tmp[1][i] * s.g * tr;
            }
            s.run += (float)n;
            if(s.next >= 0 && s.g <= 0.f)
            {
                s.eng  = s.next;
                s.next = -1;
                if(s.restart) // silent now: the main loop clears it
                {
                    s.restart = false;
                    __atomic_signal_fence(__ATOMIC_SEQ_CST);
                    s.st = S_DIRTY;
                }
            }
        }
        else if(s.st == S_TAIL)
        {
            fillTail = true;
            RunEngine(s.eng, s.c, zin, tp, n); // fed silence: it rings out
            fillTail       = false;
            const float tr = kPre[s.eng].trim;
            for(size_t i = 0; i < n; i++)
            {
                s.t            = fminf(1.f, s.t + s.tInc);
                const float u  = 1.f - s.t;
                const float gt = s.g0 * u * u; // smooth, reaches 0
                wet[0][i] += tmp[0][i] * gt * tr;
                wet[1][i] += tmp[1][i] * gt * tr;
            }
            if(s.t >= 1.f)
            {
                __atomic_signal_fence(__ATOMIC_SEQ_CST);
                s.st = S_DIRTY; // the main loop clears it
            }
        }
    }

    // ---- clock-synced modulation (control rate: once per block)
    static const float kBeats[3] = {4.f, 1.f, 0.25f};
    const float        bpc       = kBeats[c.rate < 0 ? 0 : (c.rate > 2 ? 2 : c.rate)];
    const float        cyc       = bt::Pos(0, 16) / bpc;
    const int32_t      ci        = (int32_t)cyc;
    const float        ph        = cyc - (float)ci;
    if(ci != lastCyc)
    {
        lastCyc = ci;
        rndA    = mrng.B();
        rndB    = mrng.B();
    }
    float mA, mB; // octaves per unit of depth
    switch(c.shape)
    {
        case 0: // SWEEP: A and B in counter-motion
            mA = 2.5f * sinf(kTwoPi * ph);
            mB = -mA;
            break;
        case 1: // PUMP: both open on the beat and close through the cycle
            mA = 4.f * (expf(-4.f * ph) - 0.3f);
            mB = 3.f * (expf(-2.5f * ph) - 0.35f);
            break;
        default: // STEPS: a new random cutoff every step
            mA = 2.5f * rndA;
            mB = 2.f * rndB;
            break;
    }
    const float smC = 1.f - expf(-(float)n / (0.0025f * sr)); // 2.5 ms
    smA += (mA * c.depth - smA) * smC;
    smB += (mB * c.depth - smB) * smC;
    modShowA = pn::Clamp(0.5f + smA * 0.2f, 0.f, 1.f);
    modShowB = pn::Clamp(0.5f + smB * 0.2f, 0.f, 1.f);

    const float base = 120.f * exp2f(c.cutoff * 7.4f); // 120 Hz .. 20 kHz
    ca.Set(base * exp2f(smA), 0.7f + 6.3f * c.reso);
    cbC.Set(base * 2.5f * exp2f(smB * 0.7f), 0.6f + 2.4f * c.reso);
    // resonance makeup: a high Q low-pass loses body under the peak
    const float makeA = 1.f / (1.f + 0.06f * 6.3f * c.reso);

    // ---- kick
    if(kickReq != kickSeen)
    {
        kickSeen = kickReq;
        kick.Trigger(kickVel, c.kick);
        kickShow = 1.f;
    }

    const float dryG = 0.70710678f, wetMix = 0.70710678f; // 50 % wet
    float       pk   = 0.f;
    for(size_t i = 0; i < n; i++)
    {
        const float k = kick.Process();
        for(int ch = 0; ch < 2; ch++)
        {
            // FILTER A on the wet, driven a little for warmth
            const float wa
                = fa[ch].Process(Sat(wet[ch][i] * 1.25f) * 0.8f, ca.a1, ca.a2, ca.a3)
                  * makeA;
            pk = fmaxf(pk, fabsf(wa));
            wetAcc += wa * wa;
            // 50 / 50 with the dry, then FILTER B over both
            const float m = in[ch][i] * dryG + wa * wetMix;
            const float y = fbF[ch].Process(m, cbC.a1, cbC.a2, cbC.a3);
            out[ch][i]    = pn::Lim(y + k);
        }
    }
    wetShow = fmaxf(pk, wetShow * 0.97f);
    kickShow *= 0.9985f;   // ~0.1 s at 6 kHz blocks
    changeShow *= 0.9996f; // ~0.4 s
}

inline void Leds(LedOut& l, uint32_t now, float beatFlash)
{
    const Preset& p  = kPre[cur];
    const float   b0 = fminf(0.35f + 0.65f * changeShow + wetShow, 1.f);
    if(hold && (now / 250) & 1)
        l.Set(0, 1.f, 1.f, 1.f); // HOLD: white blink
    else
        l.Set(0, p.r * b0, p.g * b0, p.b * b0);
    const float a = modShowA, b = modShowB;
    l.Set(1, a * a, a * a * 0.45f, 0.f);       // filter A: amber
    l.Set(2, 0.f, b * b * 0.6f, b * b);        // filter B: cyan
    const float k = kickShow;
    l.Set(3, fminf(k + beatFlash * 0.25f, 1.f), beatFlash * 0.25f, beatFlash * 0.25f);
}

inline int Current() { return cur; }

// call once at start (after Init), the engine under K0
inline void Start(const Controls& c)
{
    int zc = (int)(c.engine * (float)E_COUNT);
    zc     = zc < 0 ? 0 : (zc >= E_COUNT ? E_COUNT - 1 : zc);
    zone = cur = pendZ = zc; // its slot is S_CLEAN: Process() starts it
    pendT = 0.f;
}

} // namespace fxb
