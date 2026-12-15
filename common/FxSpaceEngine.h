// FxSpaceEngine.h - FX SPACE: 12 "space" effects picked with K0 (like the
// models of a macro oscillator): clean delays, reverse delays, choruses and
// reverbs. No tape, no bender, no resonator. All played with the same
// controls, plus a kick that is always on CV 6.
//
//   IN --+--> ENGINE (K0) --> FILTER A (moves with the clock) --+
//        |                                                      +-> 50 / 50 --> FILTER B (moves) --+--> OUT
//        +--------------------------- dry ----------------------+                                  |
//   KICK (CV 6, MIDI) ---------------------------------------------------------------------------+
//
// K0  DELAY PING DUB CHO-ECHO | REVERSE FLIP | CHORUS ENSEMBLE |
//     HALL HPF-VERB REV-VERB SHIMMER
// K1 FX A  K2 FX B (per engine)  K3 FILTER  K4 MOD DEPTH  K5 KICK  K6 RESONANCE
// SW0 MOD RATE  1 bar | 1 beat | 1/16     SW1 MOD SHAPE  SWEEP | PUMP | STEPS
// button tap = HOLD (delays loop forever, chorus LFO stops, reverb infinite)
//
// Three families own the buffers: DELAY (the 6 delays share one 2 x 5.4 s
// line), CHORUS, VERB (StarLab + its reverse buffer + the post chorus). The
// switching (K0 settle 50 ms, the old family rings out, cleared in the
// background 16 kB per main-loop pass) is the one from FxBankEngine2.h.
// Everything that moves follows the clock (BeatTracker.h): delay times and
// reverse chunks are beat ratios, the chorus LFOs run in cycles per beat.
//
// FXS_FREE_TIME 1 (VersioBeatMidiFxSpace): with no clock at all (no gate, no
// MIDI clock, no beat locked from the input) nothing falls back to 120 BPM.
// Everything runs on its own time instead: K1 delay time 40 ms..1.5 s
// (reverse chunk 0.1..2 s) continuous, chorus rate 0.03..4 Hz, and the
// filter modulation runs free at full depth with K4 as its RATE (20 s..0.5 s
// per cycle, SW0 unused). 0 = old behaviour.
#pragma once
#include "daisy_seed.h"
#include "daisysp.h"
#include <string.h>
#include <math.h>
#include "Panel.h"
#include "BeatTracker.h"
#include "../StarLabCommon/StarLabEngine.h"

namespace fxb
{
using namespace daisy;

static constexpr float kTwoPi = 6.2831853f;

// ------------------------------------------------------------- engines ---
enum Kind : uint8_t
{
    K_DELAY,
    K_CHORUS,
    K_VERB,
};

enum Engine : uint8_t
{
    E_DELAY,    // clean stereo delay
    E_PING,     // ping-pong
    E_DUB,      // band-passed repeats (thinner and darker each time)
    E_CHOECHO,  // delay with chorused repeats
    E_REVERSE,  // reverse delay
    E_FLIP,     // reverse ping-pong, every bounce flips direction
    E_CHORUS,   // stereo chorus
    E_ENSEMBLE, // 3-voice ensemble chorus
    E_HALL,     // reverb + chorus
    E_HPFVERB,  // high-passed, airy reverb
    E_REVVERB,  // reverse-swell reverb
    E_SHIMMER,  // shimmer reverb + chorus
    E_COUNT,
};

struct Preset
{
    uint8_t kind;
    float   trim;    // wet level match (measured with tools/fxspace_render)
    float   r, g, b; // LED 0 colour
};
static Preset kPre[E_COUNT] = {
    {K_DELAY, 1.00f, 1.0f, 0.55f, 0.0f},  // DELAY     amber
    {K_DELAY, 1.38f, 0.9f, 0.9f, 0.0f},   // PING      yellow
    {K_DELAY, 1.95f, 1.0f, 0.15f, 0.0f},  // DUB       red-orange
    {K_DELAY, 1.08f, 0.5f, 1.0f, 0.0f},   // CHO-ECHO  lime
    {K_DELAY, 1.23f, 1.0f, 0.0f, 1.0f},   // REVERSE   magenta
    {K_DELAY, 1.70f, 1.0f, 0.0f, 0.4f},   // FLIP      pink
    {K_CHORUS, 1.60f, 0.0f, 1.0f, 0.5f},  // CHORUS    mint
    {K_CHORUS, 1.51f, 0.0f, 1.0f, 1.0f},  // ENSEMBLE  cyan
    {K_VERB, 2.60f, 0.0f, 0.1f, 1.0f},    // HALL      blue
    {K_VERB, 4.00f, 0.7f, 0.8f, 1.0f},    // HPF-VERB  pale blue
    {K_VERB, 2.57f, 0.3f, 0.0f, 1.0f},    // REV-VERB  indigo
    {K_VERB, 3.40f, 0.6f, 0.2f, 1.0f},    // SHIMMER   violet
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
    int              eng  = 0;
    int              next = -1;
    float            g   = 0.f;
    float            g0 = 0.f, t = 0.f, tInc = 0.f;
    float            run  = 0.f;
    bool             restart = false;
    Controls         c;
};
static constexpr int   kKinds    = 3;
static constexpr float kTailSecs = 0.5f;
static constexpr float kTailMin  = 0.05f;
static constexpr float kSettle   = 0.05f;
static constexpr float kDipSecs  = 0.008f;
static Slot            slot[kKinds];
static volatile int    cur  = E_DELAY;
static int             zone = E_DELAY;
static int             pendZ = E_DELAY;
static float           pendT = 0.f;
static float           sr = 48000.f, isr = 1.f / 48000.f;
static bool            fillTail = false; // fills for a tail: no HOLD

static float wetAcc = 0.f;
static volatile float modShowA = 0.f, modShowB = 0.f, kickShow = 0.f,
                      wetShow = 0.f, changeShow = 0.f;

// --------------------------------------------------------- small DSP -----
inline float Sat(float x) // tanh-like, smooth, |x| < 3
{
    x = pn::Clamp(x, -3.f, 3.f);
    return x * (27.f + x * x) / (27.f + 9.f * x * x);
}

// TPT state-variable filter (stable under fast modulation)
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
    // high-pass output of the same structure (k = 1 / Q)
    float Hp(float x, float a1, float a2, float a3, float k)
    {
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1            = 2.f * v1 - ic1;
        ic2            = 2.f * v2 - ic2;
        return x - k * v1 - v2;
    }
};
struct LpCoef
{
    float a1 = 1.f, a2 = 0.f, a3 = 0.f, k = 1.f;
    void  Set(float hz, float q)
    {
        hz            = pn::Clamp(hz, 20.f, 0.45f * sr);
        const float g = tanf(3.14159265f * hz * isr);
        k             = 1.f / q;
        a1            = 1.f / (1.f + g * (g + k));
        a2            = g * a1;
        a3            = g * a2;
    }
};
static Lp     fa[2], fbF[2];
static LpCoef ca, cbC;

// beat ratios for the delay times (K1) and reverse chunks
static const float kDlyBeats[8] = {0.25f, 0.3333f, 0.5f, 0.6667f, 0.75f, 1.f, 1.5f, 2.f};
static const float kRevBeats[8] = {0.25f, 0.5f, 0.75f, 1.f, 1.5f, 2.f, 3.f, 4.f};

#ifndef FXS_FREE_TIME
#define FXS_FREE_TIME 0
#endif
// no clock of any kind: run on free times instead of a default tempo
inline bool Free() { return FXS_FREE_TIME && bt::st.source == bt::SRC_FREE; }

// a beat ratio as samples, halved until it fits `maxS`
inline float BeatSamples(float beats, float maxS)
{
    float T = bt::st.period * beats;
    while(T > maxS)
        T *= 0.5f;
    return T < 64.f ? 64.f : T;
}

// ================================================== DELAY family ========
namespace dl
{
static constexpr uint32_t kLen = 1u << 18, kM = kLen - 1; // 5.46 s
static float DSY_SDRAM_BSS buf[2][kLen];
static uint32_t            w = 0;
static float               tCur = 24000.f, tNew = 24000.f, xf = 0.f;
static bool                fading = false;
static int                 timeZ = 5;
static float               lpS[2] = {0.f, 0.f}, hpS[2] = {0.f, 0.f};
static float               rp[2] = {0.f, 0.f}; // reverse read phase
static float               lfo = 0.f;           // CHO-ECHO, cycles
static constexpr float     kMaxFwd = 2.f;       // s
static constexpr float     kMaxRev = 2.f;       // s (reads go to 2 T)

inline void Reset()
{
    lpS[0] = lpS[1] = hpS[0] = hpS[1] = 0.f;
    rp[0] = rp[1] = 0.f;
    fading = false;
    xf     = 0.f;
}

inline float Rd(int c, float d)
{
    return pn::ReadFrac(buf[c], kM, w, d < 1.f ? 1.f : d);
}

// reverse playback in chunks of T: two heads half a chunk apart
inline float Rev(int c, float T)
{
    float& p = rp[c];
    p += 1.f;
    if(p >= T)
        p = p - T >= T ? 0.f : p - T;
    float p2 = p + 0.5f * T;
    if(p2 >= T)
        p2 -= T;
    return Rd(c, 2.f * p + 1.f) * pn::Tri(p / T) + Rd(c, 2.f * p2 + 1.f) * pn::Tri(p2 / T);
}

inline void Process(int e, const Controls& c, const float* const* in, float** out, size_t n)
{
    const bool rev = e == E_REVERSE || e == E_FLIP;
    const int  zt  = pn::Zone(c.a, 8, timeZ);
    const float T  = Free() ? (rev ? 0.1f * exp2f(c.a * 4.32f) : 0.04f * exp2f(c.a * 5.23f)) * sr
                     : rev  ? BeatSamples(kRevBeats[zt], kMaxRev * sr)
                            : BeatSamples(kDlyBeats[zt], kMaxFwd * sr);
    const bool  frz = !fillTail && hold;
    const float fb  = frz ? 1.f : c.b * 0.97f;
    const float inG = frz ? 0.f : 1.f;

    // feedback colour: low-pass / high-pass per engine
    float lpHz = 9000.f, hpHz = 40.f;
    if(e == E_DUB)
        lpHz = 1800.f, hpHz = 400.f;
    else if(e == E_CHOECHO)
        lpHz = 6000.f, hpHz = 80.f;
    else if(rev)
        lpHz = 8000.f, hpHz = 60.f;
    const float lpC = frz ? 1.f : pn::OnePole(lpHz, sr);
    const float hpC = frz ? 0.f : pn::OnePole(hpHz, sr);

    // a new time: crossfade to it (no pitch glide); tempo drift: slew
    if(!rev && !fading && fabsf(T - tCur) > 0.02f * tCur)
    {
        tNew   = T;
        fading = true;
        xf     = 0.f;
    }
    const float xfStep = 1.f / (0.03f * sr);
    const float slew   = 1.f / (0.2f * sr);

    // CHO-ECHO: +-1.5 ms, one cycle per 2 beats, L / R in quadrature
    float md0[2] = {0.f, 0.f}, md1[2] = {0.f, 0.f};
    if(e == E_CHOECHO)
    {
        const float dep = 0.0015f * sr;
        const float l0  = lfo;
        if(!frz)
            lfo += (float)n * (Free() ? 0.4f / sr : 1.f / (2.f * bt::st.period));
        if(lfo >= 1.f)
            lfo -= 1.f;
        for(int ch = 0; ch < 2; ch++)
        {
            md0[ch] = dep * (1.f + sinf(kTwoPi * (l0 + 0.25f * ch)));
            md1[ch] = dep * (1.f + sinf(kTwoPi * (lfo + 0.25f * ch)));
        }
    }
    const float invN = 1.f / (float)n;
    const float xfb  = sqrtf(fb); // ping-pong: half the loss per bounce

    for(size_t i = 0; i < n; i++)
    {
        const float xl = in[0][i] * inG, xr = in[1][i] * inG;
        float       y[2];
        if(rev)
        {
            y[0] = Rev(0, T);
            y[1] = Rev(1, T);
        }
        else
        {
            if(fading)
            {
                xf += xfStep;
                if(xf >= 1.f)
                {
                    tCur   = tNew;
                    fading = false;
                    xf     = 0.f;
                }
            }
            else
                tCur += (T - tCur) * slew;
            const float u = (float)i * invN;
            for(int ch = 0; ch < 2; ch++)
            {
                const float m = md0[ch] + (md1[ch] - md0[ch]) * u;
                float       v = Rd(ch, tCur + m);
                if(fading)
                    v = v * (1.f - xf) + Rd(ch, tNew + m) * xf;
                y[ch] = v;
            }
        }
        // the repeat colour
        for(int ch = 0; ch < 2; ch++)
        {
            lpS[ch] += (y[ch] - lpS[ch]) * lpC;
            hpS[ch] += (lpS[ch] - hpS[ch]) * hpC;
            y[ch] = lpS[ch] - hpS[ch];
        }
        float wl, wr;
        if(e == E_PING || e == E_FLIP)
        {
            // mono in on the left, the repeats bounce L -> R -> L
            wl = 0.5f * (xl + xr) + xfb * y[1];
            wr = xfb * y[0];
        }
        else
        {
            wl = xl + fb * y[0];
            wr = xr + fb * y[1];
        }
        buf[0][w & kM] = pn::LoopClip(wl);
        buf[1][w & kM] = pn::LoopClip(wr);
        w++;
        out[0][i] = y[0];
        out[1][i] = y[1];
    }
}
} // namespace dl

// ================================================= CHORUS family ========
namespace chf
{
static constexpr uint32_t kLen = 4096, kM = kLen - 1; // 85 ms
static float DSY_SDRAM_BSS buf[2][kLen];
static uint32_t            w = 0;
static float               ph = 0.f, phF = 0.f;
static float               dPrev[2][3];
static bool                fresh = true;

inline void Reset() { fresh = true; }

inline void Process(int e, const Controls& c, const float* const* in, float** out, size_t n)
{
    const bool frz = !fillTail && hold;
    // K1 rate: 1/32 .. 4 cycles per beat
    const float cpb = exp2f(c.a * 7.f) * (1.f / 32.f);
    if(!frz)
    {
        // no clock: K1 is in Hz (0.03..4), the vibrato runs at 5 Hz
        const bool fr = Free();
        ph += cpb * (float)n / (fr ? sr : bt::st.period);
        phF += (fr ? 5.f / sr : 3.f / bt::st.period) * (float)n; // vibrato: 3 / beat
        ph -= floorf(ph);
        phF -= floorf(phF);
    }
    const bool ens = e == E_ENSEMBLE;
    const int  nv  = ens ? 3 : 2;
    float      dNow[2][3];
    for(int ch = 0; ch < 2; ch++)
        for(int v = 0; v < nv; v++)
        {
            float d;
            if(ens)
            {
                const float fp = ph + (float)v / 3.f + 0.17f * ch;
                d = 0.009f + (0.0005f + 0.004f * c.b) * (0.5f + 0.5f * sinf(kTwoPi * fp))
                    + (0.00015f + 0.00025f * c.b)
                          * sinf(kTwoPi * (phF + (float)v / 3.f));
            }
            else
            {
                const float fp = ph + 0.25f * ch + 0.5f * v;
                d = 0.007f + (0.0005f + 0.0055f * c.b) * (0.5f + 0.5f * sinf(kTwoPi * fp));
            }
            dNow[ch][v] = d * sr;
        }
    if(fresh)
    {
        memcpy(dPrev, dNow, sizeof(dNow));
        fresh = false;
    }
    const float invN = 1.f / (float)n;
    for(size_t i = 0; i < n; i++)
    {
        buf[0][w & kM] = in[0][i];
        buf[1][w & kM] = in[1][i];
        const float u  = (float)(i + 1) * invN;
        float       v[2][3];
        for(int ch = 0; ch < 2; ch++)
            for(int k = 0; k < nv; k++)
                v[ch][k] = pn::ReadFrac(
                    buf[ch], kM, w, dPrev[ch][k] + (dNow[ch][k] - dPrev[ch][k]) * u);
        if(ens)
        {
            out[0][i] = 0.6f * (v[0][0] + 0.7f * v[0][1]);
            out[1][i] = 0.6f * (v[1][2] + 0.7f * v[1][1]);
        }
        else
        {
            out[0][i] = 0.5f * (v[0][0] + v[0][1]);
            out[1][i] = 0.5f * (v[1][0] + v[1][1]);
        }
        w++;
    }
    memcpy(dPrev, dNow, sizeof(dNow));
}
} // namespace chf

// =================================================== VERB family ========
// stereo chorus after HALL / SHIMMER: LFO one cycle per 8 beats
static constexpr uint32_t kChLen = 4096, kChM = kChLen - 1;
static float              chBuf[2][kChLen];
static uint32_t           chW = 0;
inline void               Chorus(float* l, float* r, size_t n, float depth)
{
    const float base = 0.011f * sr, dep = (0.0015f + 0.0045f * depth) * sr;
    static float freePh = 0.f; // no clock: one cycle per 6 s
    float        ph;
    if(Free())
    {
        freePh += (float)n / (6.f * sr);
        freePh -= floorf(freePh);
        ph = freePh;
    }
    else
        ph = bt::Pos(0, 8) * 0.125f;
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
            const float y        = 0.5f
                            * (pn::ReadFrac(chBuf[c], kChM, chW, d1s[c])
                               + pn::ReadFrac(chBuf[c], kChM, chW, d2s[c]));
            x[c][i] = 0.75f * x[c][i] + 0.75f * y;
        }
        chW++;
    }
}

// The reverb runs StarLab directly (no ReverbMode.h wrapper): its
// parameters are recomputed every 4th block (32 samples) instead of every
// block, the heaviest per-block cost in the old bank.
namespace vb
{
static constexpr uint32_t kRev = 1u << 18, kRM = kRev - 1; // > 2 x 1.5 s
static float DSY_SDRAM_BSS rbuf[2][kRev];
static uint32_t            rw = 0;
static pn::RevReader       rr[2];
static starlab::Params     prm;
static int                 cnt = 0, revZ = 2;
static Lp                  hpIn[2], hpOut[2];
static LpCoef              hpC;

inline void Reset()
{
    cnt = 0;
    for(int c = 0; c < 2; c++)
    {
        rr[c].p  = 0.f;
        hpIn[c]  = Lp();
        hpOut[c] = Lp();
    }
}

static void SetParams(int e, const Controls& c)
{
    prm          = starlab::Params();
    prm.size     = 0.5f; // unity rate: one core tick per sample, always
    prm.decay    = c.a;  // K1 DECAY
    prm.mix      = 1.f;  // wet only
    prm.tone     = 0.42f;
    prm.shimmer  = 0.f;
    prm.delay    = starlab::DelayKnobToSeconds(0.35f); // ~13 ms
    prm.feedback = 0.f;
    prm.texture  = 1; // DENSE
    prm.ratio    = 2.f;
    prm.modDepth = 18.f;
    prm.difScale = 1.f;
    prm.echoHz   = 5300.f;
    if(e == E_SHIMMER)
    {
        prm.shimmer = c.b * 0.85f; // K2 SHIMMER
        prm.texture = 2;           // DIFFUSE
    }
    else if(e == E_HPFVERB) // bright, diffuse, no low end
    {
        prm.texture = 2;
        prm.tone    = 0.75f;
        prm.delay   = starlab::DelayKnobToSeconds(0.45f);
        hpC.Set(150.f * exp2f(c.b * 4.32f), 0.707f); // K2 HPF 150 Hz..3 kHz
    }
    starlab::SetParams(prm);
}

static void Run(int e, const Controls& c, const float* const* in, float** out, size_t n)
{
    if((cnt++ & 3) == 0)
        SetParams(e, c);
    const bool frz = !fillTail && hold;
    if(starlab::Frozen() != frz)
        starlab::ToggleFreeze();

    const float* src[2] = {in[0], in[1]};
    float        h[2][64];
    if(e == E_HPFVERB)
    {
        for(int ch = 0; ch < 2; ch++)
            for(size_t i = 0; i < n; i++)
                h[ch][i] = hpIn[ch].Hp(in[ch][i], hpC.a1, hpC.a2, hpC.a3, hpC.k);
        src[0] = h[0];
        src[1] = h[1];
    }
    starlab::Process(src[0], src[1], out[0], out[1], n);

    switch(e)
    {
        case E_HALL: Chorus(out[0], out[1], n, c.b); break; // K2 chorus depth
        case E_SHIMMER: Chorus(out[0], out[1], n, 0.5f); break;
        case E_HPFVERB:
            for(int ch = 0; ch < 2; ch++)
                for(size_t i = 0; i < n; i++)
                    out[ch][i] = hpOut[ch].Hp(out[ch][i], hpC.a1, hpC.a2, hpC.a3, hpC.k);
            break;
        default: // E_REVVERB: the tail played backwards in clocked chunks (K2)
        {
            static const float kFreeChunk[4] = {0.3f, 0.5f, 0.75f, 1.f}; // s
            const int          zc = pn::Zone(c.b, 4, revZ);
            const float        T  = Free() ? kFreeChunk[zc] * sr
                                           : BeatSamples(kRevBeats[1 + zc], 1.5f * sr);
            for(size_t i = 0; i < n; i++)
            {
                rbuf[0][rw & kRM] = out[0][i];
                rbuf[1][rw & kRM] = out[1][i];
                for(int ch = 0; ch < 2; ch++)
                {
                    float d1, g1, d2, g2;
                    rr[ch].Step(T, d1, g1, d2, g2);
                    out[ch][i] = pn::ReadFrac(rbuf[ch], kRM, rw + 1, d1) * g1
                                 + pn::ReadFrac(rbuf[ch], kRM, rw + 1, d2) * g2;
                }
                rw++;
            }
            break;
        }
    }
}
} // namespace vb

// -------------------------------------------------------- engine glue ----
static void Activate(int e, const Controls& c)
{
    switch(kPre[e].kind)
    {
        case K_DELAY: dl::Reset(); break;
        case K_CHORUS: chf::Reset(); break;
        default: vb::Reset(); break;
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
        case K_DELAY: dl::Process(e, c, in, out, n); break;
        case K_CHORUS: chf::Process(e, c, in, out, n); break;
        default: vb::Run(e, c, in, out, n); break;
    }
}

// ----------------------------------------------------------------- kick ---
// Short, snappy, warm, low-passed. One knob (K5): CCW a tight 100 ms knock
// with a click, CW a deeper, warmer 400 ms kick. 30 % of full scale.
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
        const float hp = nz - hpX;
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

// output bus: drive + VCA compressor, and the wet limiter
static constexpr float kDrive = 1.6f, kVcaThr = 0.25f, kVcaMake = 1.25f;
static float           kDriveN = 1.f; // set in Init: unity gain for small signals
static float           dcS[2] = {0.f, 0.f}, dcC = 0.001f;
static float           vcaEnv = 0.f, vcaG = 1.f, vcaAtt = 0.01f, vcaRel = 0.0001f;
static float           wLimEnv = 0.f, wLimG = 1.f, wLimRel = 0.9999f;
static volatile float  vcaShow = 1.f;
// FXS_NORMALIZE: output level = input level. Input and output (before this
// gain) mean squares over ~0.3 s; the gain follows their ratio over ~0.7 s,
// +-12 dB. It holds while the input is quiet (< -60 dB: tails, HOLD) and
// while the kick sounds (+ 0.6 s), so neither pulls the effect level around.
#ifndef FXS_NORMALIZE
#define FXS_NORMALIZE 0
#endif
static float nIn = 0.f, nOut = 0.f, nG = 1.f, nMsC = 0.f, nGC = 0.f;
static float nKick = 0.f, nKickRel = 0.f;
static int   nHold = 0;

// ------------------------------------------------------------ public ----
inline void Init(float s)
{
    sr  = s;
    isr = 1.f / s;
    kDriveN = 1.f / kDrive;
    dcC     = pn::OnePole(8.f, sr);
    vcaAtt  = 1.f - expf(-1.f / (0.008f * sr));
    vcaRel  = 1.f - expf(-1.f / (0.18f * sr));
    wLimRel = expf(-1.f / (0.08f * sr));
    nMsC     = 1.f - expf(-1.f / (0.3f * sr));
    nGC      = 1.f - expf(-1.f / (0.7f * sr));
    nKickRel = expf(-1.f / (0.05f * sr));
    starlab::Init(sr);
    memset(vb::rbuf, 0, sizeof(vb::rbuf));
    memset(dl::buf, 0, sizeof(dl::buf));
    memset(chf::buf, 0, sizeof(chf::buf));
    memset(chBuf, 0, sizeof(chBuf));
    for(int k = 0; k < kKinds; k++)
        slot[k].st = S_CLEAN;
}

// ------------------------------------------------ background clearing ---
// 16 kB per main-loop pass (a big memset in one go chokes the SDRAM bus and
// the audio callback overruns). Only what can be read again is cleared.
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

// the part of a ring of 4-byte samples behind its write head
inline void ClrBehind(float* b, uint32_t mask, uint32_t wHead, uint32_t back)
{
    const uint32_t from = (wHead - back) & mask;
    if(from + back <= mask + 1)
        ClrAdd(&b[from], back * 4);
    else
    {
        ClrAdd(&b[from], (mask + 1 - from) * 4);
        ClrAdd(b, (from + back - (mask + 1)) * 4);
    }
}

static void ClearBegin(int k)
{
    clrN = clrI = 0;
    clrOff      = 0;
    clrKind     = k;
    switch(k)
    {
        case K_DELAY:
        {
            // reads reach 2 x 2 s (+ the chorus wobble) behind the head
            const uint32_t back = (uint32_t)(4.1f * sr);
            ClrBehind(dl::buf[0], dl::kM, dl::w, back);
            ClrBehind(dl::buf[1], dl::kM, dl::w, back);
            break;
        }
        case K_CHORUS: ClrAdd(chf::buf, sizeof(chf::buf)); break;
        default:
            ClrAdd(starlab::lineBuf, sizeof(starlab::lineBuf));
            ClrAdd(starlab::apBuf, sizeof(starlab::apBuf));
            ClrAdd(starlab::difBuf, sizeof(starlab::difBuf));
            ClrAdd(starlab::shimBuf, sizeof(starlab::shimBuf));
            ClrAdd(starlab::frzBuf, sizeof(starlab::frzBuf));
            ClrBehind(starlab::echoBuf, starlab::kEchoMask, starlab::echoW, 16384);
            // REV-VERB chunks up to 1.5 s: reads up to 3 s behind
            ClrBehind(vb::rbuf[0], vb::kRM, vb::rw, (uint32_t)(3.1f * sr));
            ClrBehind(vb::rbuf[1], vb::kRM, vb::rw, (uint32_t)(3.1f * sr));
            ClrAdd(chBuf, sizeof(chBuf));
            break;
    }
}

static void ClearFinish(int k)
{
    switch(k)
    {
        case K_DELAY: dl::Reset(); break;
        case K_CHORUS: chf::Reset(); break;
        default:
            for(int i = 0; i < starlab::kLines; i++)
                starlab::g[i] = starlab::lpS[i] = starlab::hpS[i] = 0.f;
            for(int i = 0; i < starlab::kDifs; i++)
                starlab::difAmt[i] = 0.f;
            starlab::echoLp = 0.f;
            starlab::yL = starlab::yR = starlab::yPL = starlab::yPR = 0.f;
            starlab::xPrev = starlab::aa = 0.f;
            vb::Reset();
            break;
    }
}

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

static void SwitchTo(int z, const Controls& c)
{
    const int ko = kPre[cur].kind, kn = kPre[z].kind;
    cur          = z;
    hold         = false; // a new engine starts live
    changeShow   = 1.f;
    if(ko == kn)
    {
        // same family: a short dip, then the new settings; the buffers (and
        // the tail in them) carry on
        Slot& s   = slot[kn];
        s.next    = s.eng == z ? -1 : z;
        s.restart = false;
        return;
    }
    for(int k = 0; k < kKinds; k++)
        if(slot[k].st == S_TAIL)
            slot[k].tInc = fmaxf(slot[k].tInc, 1.f / (0.01f * sr));
    Slot& o = slot[ko];
    if(o.st == S_RUN)
    {
        o.st   = S_TAIL;
        o.g0   = o.g;
        o.t    = 0.f;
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
    if(nw.st == S_TAIL)
    {
        nw.st = S_RUN;
        nw.g  = nw.g0 * (1.f - nw.t) * (1.f - nw.t);
    }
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
        if(s.st == S_CLEAN)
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
    const float        gStep  = 1.f / (0.003f * sr);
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
                if(s.restart)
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
                const float gt = s.g0 * u * u;
                wet[0][i] += tmp[0][i] * gt * tr;
                wet[1][i] += tmp[1][i] * gt * tr;
            }
            if(s.t >= 1.f)
            {
                __atomic_signal_fence(__ATOMIC_SEQ_CST);
                s.st = S_DIRTY;
            }
        }
    }

    // ---- clock-synced modulation (control rate: once per block)
    static const float kBeats[3] = {4.f, 1.f, 0.25f};
    const float        bpc       = kBeats[c.rate < 0 ? 0 : (c.rate > 2 ? 2 : c.rate)];
    // no clock: K4 is the RATE (20 s .. 0.5 s per cycle), depth is 100 %
    static float freeCyc = 0.f;
    const bool   free    = Free();
    const float  depth   = free ? 1.f : c.depth;
    float        cyc;
    if(free)
    {
        freeCyc += (float)n / (20.f * exp2f(-5.32f * c.depth) * sr);
        if(freeCyc >= 16.f)
            freeCyc -= 16.f;
        cyc = freeCyc;
    }
    else
        cyc = bt::Pos(0, 16) / bpc;
    const int32_t      ci        = (int32_t)cyc;
    const float        ph        = cyc - (float)ci;
    if(ci != lastCyc)
    {
        lastCyc = ci;
        rndA    = mrng.B();
        rndB    = mrng.B();
    }
    float mA, mB;
    switch(c.shape)
    {
        case 0:
            mA = 2.5f * sinf(kTwoPi * ph);
            mB = -mA;
            break;
        case 1:
            mA = 4.f * (expf(-4.f * ph) - 0.3f);
            mB = 3.f * (expf(-2.5f * ph) - 0.35f);
            break;
        default:
            mA = 2.5f * rndA;
            mB = 2.f * rndB;
            break;
    }
    const float smC = 1.f - expf(-(float)n / (0.0025f * sr));
    smA += (mA * depth - smA) * smC;
    smB += (mB * depth - smB) * smC;
    modShowA = pn::Clamp(0.5f + smA * 0.2f, 0.f, 1.f);
    modShowB = pn::Clamp(0.5f + smB * 0.2f, 0.f, 1.f);

    const float base = 120.f * exp2f(c.cutoff * 7.4f); // 120 Hz .. 20 kHz
    ca.Set(base * exp2f(smA), 0.7f + 6.3f * c.reso);
    cbC.Set(base * 2.5f * exp2f(smB * 0.7f), 0.6f + 2.4f * c.reso);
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
        // wet limiter: a loud engine (big trim, long feedback) is held under
        // 0.9 before the warm saturator instead of crushing into it
        const float e = fmaxf(fabsf(wet[0][i]), fabsf(wet[1][i]));
        wLimEnv       = e > wLimEnv ? e : wLimEnv * wLimRel;
        const float wT = wLimEnv > 0.9f ? 0.9f / wLimEnv : 1.f;
        wLimG += (wT - wLimG) * (wT < wLimG ? 0.25f : 0.002f);
        float y2[2];
        for(int ch = 0; ch < 2; ch++)
        {
            // FILTER A on the wet, driven a little for warmth
            const float wa = fa[ch].Process(Sat(wet[ch][i] * wLimG * 1.25f) * 0.8f,
                                            ca.a1, ca.a2, ca.a3)
                             * makeA;
            pk = fmaxf(pk, fabsf(wa));
            wetAcc += wa * wa;
            // 50 / 50 with the dry, then FILTER B over both
            const float m = in[ch][i] * dryG + wa * wetMix;
            y2[ch]        = fbF[ch].Process(m, cbC.a1, cbC.a2, cbC.a3) + k;
        }
        // ---- output bus: a little DRIVE, then a gentle VCA compressor
        for(int ch = 0; ch < 2; ch++)
        {
            // soft, slightly asymmetric (2nd harmonic), DC blocked
            float x = y2[ch];
            x       = Sat(x * kDrive) * kDriveN;
            x += 0.06f * x * x;
            dcS[ch] += (x - dcS[ch]) * dcC;
            y2[ch] = x - dcS[ch];
        }
        // VCA: stereo linked, -12 dB threshold, 2:1, 8 ms / 180 ms
        const float lv = fmaxf(fabsf(y2[0]), fabsf(y2[1]));
        vcaEnv += (lv - vcaEnv) * (lv > vcaEnv ? vcaAtt : vcaRel);
        const float gT = vcaEnv > kVcaThr ? sqrtf(kVcaThr / vcaEnv) : 1.f;
        vcaG += (gT - vcaG) * 0.01f;
        vcaShow = vcaG;
#if FXS_NORMALIZE
        {
            const float o0 = y2[0] * vcaG * kVcaMake, o1 = y2[1] * vcaG * kVcaMake;
            const float ak = fabsf(k);
            nKick          = ak > nKick ? ak : nKick * nKickRel;
            if(nKick > 0.001f)
                nHold = (int)(0.6f * sr);
            else if(nHold > 0)
                nHold--;
            const float xi = 0.5f * (in[0][i] * in[0][i] + in[1][i] * in[1][i]);
            const float xo = 0.5f * (o0 * o0 + o1 * o1);
            if(nHold == 0)
            {
                nIn += (xi - nIn) * nMsC;
                nOut += (xo - nOut) * nMsC;
                if(nIn > 1e-6f && nOut > 1e-9f)
                {
                    const float gT = pn::Clamp(sqrtf(nIn / nOut), 0.25f, 4.f);
                    nG += (gT - nG) * nGC;
                }
            }
            out[0][i] = pn::Lim(o0 * nG);
            out[1][i] = pn::Lim(o1 * nG);
        }
#else
        for(int ch = 0; ch < 2; ch++)
            out[ch][i] = pn::Lim(y2[ch] * vcaG * kVcaMake);
#endif
    }
    wetShow = fmaxf(pk, wetShow * 0.97f);
    kickShow *= 0.9985f;
    changeShow *= 0.9996f;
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
    l.Set(1, a * a, a * a * 0.45f, 0.f);
    l.Set(2, 0.f, b * b * 0.6f, b * b);
    const float k = kickShow;
    l.Set(3, fminf(k + beatFlash * 0.25f, 1.f), beatFlash * 0.25f, beatFlash * 0.25f);
}

inline int Current() { return cur; }

inline void Start(const Controls& c)
{
    int zc = (int)(c.engine * (float)E_COUNT);
    zc     = zc < 0 ? 0 : (zc >= E_COUNT ? E_COUNT - 1 : zc);
    zone = cur = pendZ = zc;
    pendT = 0.f;
}

} // namespace fxb
