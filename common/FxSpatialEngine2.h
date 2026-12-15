// FxSpatialEngine2.h - FxPulseEngine.h (the FX chain exactly as it was) with
// a LIGHT 3D scene on the audio inputs only.
//
//   IN L (kick, centre) --+
//   IN R -> 3 bands ------+-> SCENE (sp) = stereo IN --+--> SEND (THROW) --> ENGINE (K0) --> PULSE --> FILTER A --+
//                                                      |                                                         +-> mix --> FILTER B --> + HAT --> DRIVE --> VCA --> OUT
//                                                      +------------------------------ dry -----------------------+
//
// FxSpatialEngine.h ran a heavier scene (4 sources x 2 ears x 2 taps, the
// geometry every 8-sample block, a distance-weighted send, a darker, ducked
// room). Next to the StarLab reverbs (K0 > 60 %) that overran the audio
// callback on the Versio and crushed the sound. Here the kick has no delay
// line, the 3 bands read 3 taps each, the geometry runs every 8th block, and
// the send / room / filters / mix are FxPulse's again.
//
// K0 16 engines: DELAY PING DUB CHO-ECHO MULTITAP | REVERSE FLIP |
//    CHORUS ENSEMBLE PHASER | HALL DARK HPF-VERB ECHO-VERB REV-VERB SHIMMER
// K1 FX A  K2 FX B (per engine)  K3 DISTANCE  K4 MOD DEPTH  K5 HAT  K6 PLACE
// SW0 MOD RATE (slow): 1 cycle / 64 bars (~2 min) | / 8 bars (~16 s) | / 2 beats (~1 s)
//   two slow LFOs (golden ratio apart): the filters (open, as FxPulse with
//   K3 at max), the pulse length, the bands' orbit and the distance breathing
// SW1 PULSE: SMOOTH (no pulse) | LPG (low-pass gate on the wet, pinged every
//   beat or by CV 6 hats) | VCA (digital env VCA, linear ramps, same pings)
// button: THROW (attack 0.25 s, decay 0.5 s: more send into the FX, the wet
//   opens and is driven into saturation); hold 3 s = HOLD (main loop)
//
// Three families own the buffers: DELAY (the 7 delays share one 2 x 5.4 s
// line), CHORUS (+ phaser), VERB (StarLab + its reverse/echo buffer + the post
// chorus). K0 settles 120 ms, then the old engine fades out over 120 ms (same
// family) or rings out 0.3..1.5 s (other family) while the new one fades in
// over 250 ms. Buffers are cleared in the background 16 kB per main-loop pass.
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
    E_MULTI,    // multitap: 1/3 T left, 2/3 T right, T both
    E_REVERSE,  // reverse delay
    E_FLIP,     // reverse ping-pong, every bounce flips direction
    E_CHORUS,   // stereo chorus
    E_ENSEMBLE, // 3-voice ensemble chorus
    E_PHASER,   // 6-stage stereo phaser, slow
    E_HALL,     // reverb + chorus
    E_DARK,     // dark, dense reverb (K2 tone)
    E_HPFVERB,  // high-passed, airy reverb
    E_ECHOVERB, // dotted-8th echo into the reverb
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
    {K_DELAY, 0.95f, 1.0f, 0.8f, 0.4f},   // MULTITAP  warm white
    {K_DELAY, 1.23f, 1.0f, 0.0f, 1.0f},   // REVERSE   magenta
    {K_DELAY, 1.70f, 1.0f, 0.0f, 0.4f},   // FLIP      pink
    {K_CHORUS, 1.60f, 0.0f, 1.0f, 0.5f},  // CHORUS    mint
    {K_CHORUS, 1.51f, 0.0f, 1.0f, 1.0f},  // ENSEMBLE  cyan
    {K_CHORUS, 1.50f, 0.2f, 1.0f, 0.1f},  // PHASER    green
    {K_VERB, 2.60f, 0.0f, 0.1f, 1.0f},    // HALL      blue
    {K_VERB, 2.17f, 0.0f, 0.0f, 0.5f},    // DARK      deep blue
    {K_VERB, 4.00f, 0.7f, 0.8f, 1.0f},    // HPF-VERB  pale blue
    {K_VERB, 1.87f, 0.2f, 0.5f, 1.0f},    // ECHO-VERB sky
    {K_VERB, 2.57f, 0.3f, 0.0f, 1.0f},    // REV-VERB  indigo
    {K_VERB, 3.40f, 0.6f, 0.2f, 1.0f},    // SHIMMER   violet
};

struct Controls
{
    float engine = 0.f; // K0 (+ CV 1)
    float a      = 0.5f; // K1 FX A
    float b      = 0.5f; // K2 FX B
    float dist   = 0.15f; // K3 DISTANCE from the kick (0.3 m .. 60 m)
    float depth  = 0.f; // K4
    float hat    = 0.3f; // K5 (trigger-free)
    float place  = 0.4f;  // K6 PLACE: where the IN R bands stand
    int   rate   = 1;   // SW0 slow mod rate
    int   shape  = 0;   // SW1 pulse: 0 SMOOTH, 1 LPG, 2 VCA
};

// UI -> audio
static volatile bool     hold    = false;
static volatile uint32_t hatReq = 0;
static volatile float    hatVel = 1.f;
static volatile uint32_t throwReq = 0;
inline void              Hat(float vel)
{
    hatVel = vel;
    hatReq = hatReq + 1;
}
// button: a THROW into the FX (attack 0.25 s, decay 0.5 s)
inline void Throw() { throwReq = throwReq + 1; }

enum SlotState : uint8_t
{
    S_CLEAN,
    S_RUN,
    S_TAIL,
    S_DIRTY,
};
struct Slot
{
    volatile uint8_t st   = S_CLEAN;
    int              eng  = 0;
    int              prev = -1;  // same family: the engine fading out
    float            xg   = 0.f; // its gain (1 -> 0 in kOldFade)
    float            g    = 0.f; // the engine's gain (0 -> 1 in kNewFade)
    float            g0 = 0.f, t = 0.f, tInc = 0.f; // S_TAIL fade
    Controls         c;
};
static constexpr int   kKinds   = 3;
static constexpr float kOldFade = 0.1f;  // the old FX fades out in 100 ms
static constexpr float kNewFade = 0.03f; // the new one is in at once
static constexpr float kCopy    = 0.8f;  // the fading old FX goes INTO the new
static constexpr float kSettle  = 0.08f; // K0 must rest this long
static Slot            slot[kKinds];
static volatile int    cur  = E_DELAY;
static int             zone = E_DELAY;
static int             pendZ = E_DELAY;
static float           pendT = 0.f;
static float           sr = 48000.f, isr = 1.f / 48000.f;
static bool            fillTail = false; // fills for a tail: no HOLD

static float wetAcc = 0.f;
static volatile float modShowA = 0.f, modShowB = 0.f, hatShow = 0.f,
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
static bool                ro = false; // read-only: the fading old engine

// everything but the buffer: the old engine keeps its own copy while it
// fades out over the line the new engine now writes
struct St
{
    float tCur, tNew, xf, lpS[2], hpS[2], rp[2], lfo;
    bool  fading;
    int   timeZ;
};
inline void Save(St& o)
{
    o.tCur = tCur, o.tNew = tNew, o.xf = xf, o.lfo = lfo, o.fading = fading, o.timeZ = timeZ;
    for(int c = 0; c < 2; c++)
        o.lpS[c] = lpS[c], o.hpS[c] = hpS[c], o.rp[c] = rp[c];
}
inline void Load(const St& o)
{
    tCur = o.tCur, tNew = o.tNew, xf = o.xf, lfo = o.lfo, fading = o.fading, timeZ = o.timeZ;
    for(int c = 0; c < 2; c++)
        lpS[c] = o.lpS[c], hpS[c] = o.hpS[c], rp[c] = o.rp[c];
}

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
    const float T  = rev ? BeatSamples(kRevBeats[zt], kMaxRev * sr)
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
    else if(e == E_MULTI)
        lpHz = 5000.f, hpHz = 120.f;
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

    // CHO-ECHO: +-1.5 ms, one cycle per 8 beats (slow), L / R in quadrature
    float md0[2] = {0.f, 0.f}, md1[2] = {0.f, 0.f};
    if(e == E_CHOECHO)
    {
        const float dep = 0.0015f * sr;
        const float l0  = lfo;
        if(!frz)
            lfo += (float)n / (8.f * bt::st.period);
        if(lfo >= 1.f)
            lfo -= 1.f;
        for(int ch = 0; ch < 2; ch++)
        {
            md0[ch] = dep * (1.f + sinf(kTwoPi * (l0 + 0.25f * ch)));
            md1[ch] = dep * (1.f + sinf(kTwoPi * (lfo + 0.25f * ch)));
        }
    }
    const float    invN = 1.f / (float)n;
    const float    xfb  = sqrtf(fb); // ping-pong: half the loss per bounce
    const uint32_t w0   = w;

    for(size_t i = 0; i < n; i++)
    {
        const float xl = in[0][i] * inG, xr = in[1][i] * inG;
        float       y[2], tap[2] = {0.f, 0.f};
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
            if(e == E_MULTI) // the extra taps: 1/3 T left, 2/3 T right
            {
                const float f0 = 0.3333f, f1 = 0.6667f;
                tap[0] = Rd(0, tCur * f0), tap[1] = Rd(1, tCur * f1);
                if(fading)
                {
                    tap[0] += (Rd(0, tNew * f0) - tap[0]) * xf;
                    tap[1] += (Rd(1, tNew * f1) - tap[1]) * xf;
                }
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
        if(!ro)
        {
            buf[0][w & kM] = pn::LoopClip(wl);
            buf[1][w & kM] = pn::LoopClip(wr);
        }
        w++;
        out[0][i] = y[0] + 0.7f * tap[0];
        out[1][i] = y[1] + 0.7f * tap[1];
    }
    if(ro)
        w = w0;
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
static float               apS[2][6], apFb[2] = {0.f, 0.f};
static bool                ro = false;

struct St
{
    float ph, phF, dPrev[2][3], apS[2][6], apFb[2];
    bool  fresh;
};
inline void Save(St& o)
{
    o.ph = ph, o.phF = phF, o.fresh = fresh;
    memcpy(o.dPrev, dPrev, sizeof(dPrev));
    memcpy(o.apS, apS, sizeof(apS));
    o.apFb[0] = apFb[0], o.apFb[1] = apFb[1];
}
inline void Load(const St& o)
{
    ph = o.ph, phF = o.phF, fresh = o.fresh;
    memcpy(dPrev, o.dPrev, sizeof(dPrev));
    memcpy(apS, o.apS, sizeof(apS));
    apFb[0] = o.apFb[0], apFb[1] = o.apFb[1];
}

inline void Reset()
{
    fresh = true;
    memset(apS, 0, sizeof(apS));
    apFb[0] = apFb[1] = 0.f;
}

// PHASER: 6 first-order all-passes per side, swept 180 Hz .. ~4 kHz by the
// slow LFO (L / R a quarter cycle apart), K2 = depth + feedback
inline void Phaser(const Controls& c, const float* const* in, float** out, size_t n)
{
    for(int ch = 0; ch < 2; ch++)
    {
        const float l01 = 0.5f + 0.5f * sinf(kTwoPi * (ph + 0.25f * (float)ch));
        const float hz  = 180.f * exp2f((1.f + 3.5f * c.b) * l01);
        const float t   = tanf(3.14159265f * pn::Clamp(hz, 20.f, 0.4f * sr) * isr);
        const float a   = (1.f - t) / (1.f + t);
        const float fb  = 0.15f + 0.55f * c.b;
        for(size_t i = 0; i < n; i++)
        {
            float x = in[ch][i] + fb * apFb[ch];
            for(int k = 0; k < 6; k++)
            {
                const float y = apS[ch][k] - a * x;
                apS[ch][k]    = x + a * y;
                x             = y;
            }
            apFb[ch]   = pn::LoopClip(x);
            out[ch][i] = 0.5f * (in[ch][i] + x);
        }
    }
}

inline void Process(int e, const Controls& c, const float* const* in, float** out, size_t n)
{
    const bool frz = !fillTail && hold;
    // K1 rate (slow): 1 cycle per 32 bars .. 1 per beat
    const float cpb = exp2f(c.a * 7.f) * (1.f / 128.f);
    if(!frz)
    {
        ph += cpb * (float)n / bt::st.period;
        phF += 0.5f * (float)n / bt::st.period; // ensemble shimmer: 1 / 2 beats
        ph -= floorf(ph);
        phF -= floorf(phF);
    }
    if(e == E_PHASER)
    {
        Phaser(c, in, out, n);
        return;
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
    const float    invN = 1.f / (float)n;
    const uint32_t w0   = w;
    for(size_t i = 0; i < n; i++)
    {
        if(!ro)
        {
            buf[0][w & kM] = in[0][i];
            buf[1][w & kM] = in[1][i];
        }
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
    if(ro)
        w = w0;
    memcpy(dPrev, dNow, sizeof(dNow));
}
} // namespace chf

// =================================================== VERB family ========
// stereo chorus after HALL / SHIMMER: LFO one cycle per 16 beats
static constexpr uint32_t kChLen = 4096, kChM = kChLen - 1;
static float              chBuf[2][kChLen];
static uint32_t           chW = 0;
// write = false: a second pass over the same input in the same block (the
// buffer already holds it): reads only
inline void Chorus(float* l, float* r, size_t n, float depth, bool write = true)
{
    const uint32_t wb = write ? chW : chW - (uint32_t)n;
    const float base = 0.011f * sr, dep = (0.0015f + 0.0045f * depth) * sr;
    const float ph = bt::Pos(0, 16) * 0.0625f;
    float       d1s[2], d2s[2];
    for(int c = 0; c < 2; c++)
    {
        const float p0 = kTwoPi * (ph + 0.25f * (float)c);
        d1s[c]         = base + dep * (0.5f + 0.5f * sinf(p0));
        d2s[c]         = base * 1.6f + dep * (0.5f + 0.5f * sinf(p0 + 2.1f));
    }
    for(size_t i = 0; i < n; i++)
    {
        float*         x[2] = {l, r};
        const uint32_t wi   = wb + (uint32_t)i;
        for(int c = 0; c < 2; c++)
        {
            if(write)
                chBuf[c][wi & kChM] = x[c][i];
            const float y = 0.5f
                            * (pn::ReadFrac(chBuf[c], kChM, wi, d1s[c])
                               + pn::ReadFrac(chBuf[c], kChM, wi, d2s[c]));
            x[c][i] = 0.75f * x[c][i] + 0.75f * y;
        }
    }
    if(write)
        chW += (uint32_t)n;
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
static float               echoLp[2] = {0.f, 0.f};

inline void Reset()
{
    cnt     = 0;
    echoLp[0] = echoLp[1] = 0.f;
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
    else if(e == E_DARK) // dense and dark, K2 = tone (very dark .. warm)
    {
        prm.tone  = 0.05f + 0.35f * c.b;
        prm.delay = starlab::DelayKnobToSeconds(0.55f);
    }
    else if(e == E_ECHOVERB) // the echo does the space, the verb smears it
        prm.texture = 2;
    else if(e == E_HPFVERB) // bright, diffuse, no low end
    {
        prm.texture = 2;
        prm.tone    = 0.75f;
        prm.delay   = starlab::DelayKnobToSeconds(0.45f);
        hpC.Set(150.f * exp2f(c.b * 4.32f), 0.707f); // K2 HPF 150 Hz..3 kHz
    }
    starlab::SetParams(prm);
}

// ECHO-VERB's echo line (its own, so it can crossfade with REV-VERB)
static constexpr uint32_t kEcho = 1u << 17, kEM = kEcho - 1; // 2.7 s
static float DSY_SDRAM_BSS ebuf[2][kEcho];
static uint32_t            ew = 0;
static float               eo[2][64];

// in front of StarLab: what the engine feeds it (src = in when nothing)
static void Pre(int e, const Controls& c, const float* const* in, float (*h)[64],
                const float** src, size_t n, bool frz)
{
    src[0] = in[0];
    src[1] = in[1];
    if(e == E_HPFVERB)
    {
        for(int ch = 0; ch < 2; ch++)
            for(size_t i = 0; i < n; i++)
                h[ch][i] = hpIn[ch].Hp(in[ch][i], hpC.a1, hpC.a2, hpC.a3, hpC.k);
        src[0] = h[0];
        src[1] = h[1];
    }
    else if(e == E_ECHOVERB)
    {
        // dotted-8th echo (K2 = feedback 0.25 .. 0.85), bouncing L <-> R,
        // each repeat darker; the verb smears it
        const float T  = BeatSamples(0.75f, 1.4f * sr);
        const float fb = frz ? 0.f : 0.25f + 0.6f * c.b;
        for(size_t i = 0; i < n; i++)
        {
            for(int ch = 0; ch < 2; ch++)
            {
                const float d = pn::ReadFrac(ebuf[1 - ch], kEM, ew, T);
                echoLp[ch] += (d - echoLp[ch]) * 0.35f;
                eo[ch][i] = echoLp[ch];
            }
            for(int ch = 0; ch < 2; ch++)
            {
                ebuf[ch][ew & kEM] = pn::LoopClip(in[ch][i] + fb * eo[ch][i]);
                h[ch][i]           = 0.6f * in[ch][i] + eo[ch][i];
            }
            ew++;
        }
        src[0] = h[0];
        src[1] = h[1];
    }
}

inline bool UsesChorus(int e) { return e == E_HALL || e == E_SHIMMER; }

// after StarLab: out holds the reverb, changed in place
static void Post(int e, const Controls& c, float** out, size_t n, bool chWrite)
{
    switch(e)
    {
        case E_HALL: Chorus(out[0], out[1], n, c.b, chWrite); break; // K2 chorus depth
        case E_SHIMMER: Chorus(out[0], out[1], n, 0.5f, chWrite); break;
        case E_HPFVERB:
            for(int ch = 0; ch < 2; ch++)
                for(size_t i = 0; i < n; i++)
                    out[ch][i] = hpOut[ch].Hp(out[ch][i], hpC.a1, hpC.a2, hpC.a3, hpC.k);
            break;
        case E_ECHOVERB:
            for(int ch = 0; ch < 2; ch++)
                for(size_t i = 0; i < n; i++)
                    out[ch][i] = 0.8f * out[ch][i] + 0.35f * eo[ch][i];
            break;
        case E_REVVERB: // the tail played backwards in clocked chunks (K2)
        {
            const float T
                = BeatSamples(kRevBeats[1 + pn::Zone(c.b, 4, revZ)], 1.5f * sr);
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
        default: break; // DARK: the reverb alone
    }
}

// e = the engine, eo2 >= 0 = the one fading out (same family, gain xg):
// one StarLab for both, each its own pre / post. out2 gets the old one.
static void Run(int                e,
                int                eOld,
                float              xg,
                const Controls&    c,
                const float* const* in,
                float**            out,
                float**            out2,
                size_t             n)
{
    if((cnt++ & 3) == 0)
        SetParams(e, c);
    const bool frz = !fillTail && hold;
    if(starlab::Frozen() != frz)
        starlab::ToggleFreeze();

    float        h[2][64], h2[2][64], mix[2][64];
    const float* src[2];
    Pre(e, c, in, h, src, n, frz);
    if(eOld >= 0)
    {
        const float* s2[2];
        Pre(eOld, c, in, h2, s2, n, frz);
        for(int ch = 0; ch < 2; ch++)
            for(size_t i = 0; i < n; i++)
                mix[ch][i] = src[ch][i] + xg * (s2[ch][i] - src[ch][i]);
        src[0] = mix[0];
        src[1] = mix[1];
    }
    starlab::Process(src[0], src[1], out[0], out[1], n);
    if(eOld >= 0)
    {
        memcpy(out2[0], out[0], n * sizeof(float));
        memcpy(out2[1], out[1], n * sizeof(float));
    }
    Post(e, c, out, n, true);
    if(eOld >= 0)
        Post(eOld, c, out2, n, !UsesChorus(e));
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

static dl::St  dlOld;
static chf::St chOld;

// the slot's engine into out. A VERB slot that is fading between two of its
// engines puts the old one's output into out2 (one StarLab for both).
static void RunEngine(const Slot&        s,
                      const Controls&    c,
                      const float* const* in,
                      float**            out,
                      float**            out2,
                      size_t             n)
{
    switch(kPre[s.eng].kind)
    {
        case K_DELAY: dl::Process(s.eng, c, in, out, n); break;
        case K_CHORUS: chf::Process(s.eng, c, in, out, n); break;
        default: vb::Run(s.eng, s.prev, s.xg, c, in, out, out2, n); break;
    }
}

// DELAY / CHORUS: the fading old engine, read-only over the shared buffer,
// with its own copy of the state
static void RunOld(const Slot& s, const Controls& c, const float* const* in, float** out2,
                   size_t n)
{
    fillTail = true; // a fading engine never freezes
    if(kPre[s.prev].kind == K_DELAY)
    {
        dl::St keep;
        dl::Save(keep);
        dl::Load(dlOld);
        dl::ro = true;
        dl::Process(s.prev, c, in, out2, n);
        dl::ro = false;
        dl::Save(dlOld);
        dl::Load(keep);
    }
    else if(kPre[s.prev].kind == K_CHORUS)
    {
        chf::St keep;
        chf::Save(keep);
        chf::Load(chOld);
        chf::ro = true;
        chf::Process(s.prev, c, in, out2, n);
        chf::ro = false;
        chf::Save(chOld);
        chf::Load(keep);
    }
    fillTail = false;
}

// ------------------------------------------------------ closed hi-hat ---
// A very short closed hat that leans to a shaker: high-passed white noise
// through a bright band-pass (9 kHz CCW .. 6.5 kHz CW), a soft attack and
// grainy amplitude (random grains every ~1.3 ms, like beads in a shaker).
// One knob (K5): CCW a tight 25 ms tick, CW a 100 ms shaker with a slower
// 6 ms attack and more grain. Peak about 20 % of full scale.
struct HatVoice
{
    float env = 0.f, attInc = 1.f, dec = 0.f, vel = 1.f, shk = 0.2f;
    bool  rising = false;
    float a1 = 0.f, a2 = 0.f, a3 = 0.f, ic1 = 0.f, ic2 = 0.f, hpX = 0.f;
    float gr = 1.f, grT = 1.f;
    int   grN = 0;
    pn::Rng rng;

    void Trigger(float v, float k)
    {
        k                = pn::Clamp(k, 0.f, 1.f);
        const float attS = 0.0006f + 0.0055f * k;
        attInc           = 1.f / (attS * sr);
        const float t60  = 0.025f + 0.075f * k;
        dec              = expf(-6.9078f / (t60 * sr));
        shk              = 0.15f + 0.55f * k;
        const float fc   = 9000.f - 2500.f * k;
        const float g    = tanf(3.14159265f * fc * isr);
        const float kk   = 1.f / 1.2f; // Q 1.2
        a1               = 1.f / (1.f + g * (g + kk));
        a2               = g * a1;
        a3               = g * a2;
        vel              = v;
        rising           = true;
    }
    float Process()
    {
        if(!rising && env < 0.0002f)
        {
            env = 0.f;
            ic1 *= 0.9f;
            ic2 *= 0.9f;
            return 0.f;
        }
        if(rising)
        {
            env += attInc;
            if(env >= 1.f)
            {
                env    = 1.f;
                rising = false;
            }
        }
        else
            env *= dec;
        // shaker grains: a new random level every 64 samples, smoothed
        if(++grN >= 64)
        {
            grN = 0;
            grT = 0.25f + 0.75f * rng.F();
        }
        gr += (grT - gr) * 0.08f;
        const float nz = rng.B();
        const float hp = nz - hpX; // differentiated: brighter, no lows
        hpX            = nz;
        // TPT state-variable band-pass
        const float v3 = hp - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1            = 2.f * v1 - ic1;
        ic2            = 2.f * v2 - ic2;
        const float x  = v1 * 0.75f + hp * 0.25f;
        const float am = env * (1.f - shk + shk * gr);
        return x * am * 0.16f * vel;
    }
};
static HatVoice hat;
static uint32_t  hatSeen = 0;

// output bus: drive + VCA compressor, and the wet limiter
static constexpr float kDrive = 1.6f, kVcaThr = 0.25f, kVcaMake = 1.25f;
static float           kDriveN = 1.f; // set in Init: unity gain for small signals
static float           dcS[2] = {0.f, 0.f}, dcC = 0.001f;
static float           vcaEnv = 0.f, vcaG = 1.f, vcaAtt = 0.01f, vcaRel = 0.0001f;
static float           wLimEnv = 0.f, wLimG = 1.f, wLimRel = 0.9999f;
static volatile float  vcaShow = 1.f;

namespace sp
{
inline void Init(); // the 3D scene, below
}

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
    starlab::Init(sr);
    sp::Init();
    memset(vb::rbuf, 0, sizeof(vb::rbuf));
    memset(vb::ebuf, 0, sizeof(vb::ebuf));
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
static Region             clrReg[16];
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
            ClrBehind(vb::ebuf[0], vb::kEM, vb::ew, (uint32_t)(1.5f * sr));
            ClrBehind(vb::ebuf[1], vb::kEM, vb::ew, (uint32_t)(1.5f * sr));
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

// ============================================== 3D SCENE (light) =======
// IN L = the kick / bass, in the CENTRE, straight ahead, never delayed.
// IN R = the rest, split into 3 bands (< 250 Hz, mid, > 2.5 kHz); each band
// is a source placed around the kick by PLACE (K6). DISTANCE (K3) walks the
// listener away (0.3 m .. 60 m). From the geometry, per band: level, air
// absorption (+ darker behind you), the floor reflection (a comb that sweeps
// as you move), path delay relative to the kick (moving = gentle Doppler),
// pan + 0.66 ms ITD + head shadow on the far ear. The kick: level, air and
// proximity bass when you stand on it. The kick envelope ducks R's low band.
// IN R unpatched (or = L): the kick = L below 140 Hz, the mids = the rest.
// The send into the FX keeps the input's level at any distance, so far away
// the room (any K0 engine) gets louder against the direct sound by itself.
namespace sp
{
static constexpr int      kB   = 3; // IN R bands: low, mid, high
static constexpr uint32_t kLen = 4096, kM = kLen - 1; // 85 ms
static float DSY_SDRAM_BSS dbuf[kB][kLen]; // cleared in Init
static uint32_t           w  = 0;
static constexpr float    kC = 343.f, kEarH = 1.7f, kSrcH = 1.0f;
static constexpr int      kGeoEvery = 8; // geometry every 8th block (750 Hz)

struct Src
{
    float tau[2] = {0.f, 0.f}, tauT[2] = {0.f, 0.f}; // path + ITD, samples
    float ext = 100.f, extT = 100.f;                  // floor reflection extra
    float g[2] = {0.5f, 0.5f}, gT[2] = {0.5f, 0.5f};  // level x pan per ear
    float rg = 0.f, rgT = 0.f;                        // reflection level
    float cAir = 1.f, cSh[2] = {1.f, 1.f};
    float air = 0.f, sh[2] = {0.f, 0.f};
};
static Src    s[kB];
static float  kG = 0.7071f, kGT = 0.7071f, kProx = 0.f, kCAir = 1.f, kAir = 0.f, kPx = 0.f;
static float  sendG = 1.f, sendGT = 1.f;
static Lp     xo[3]; // R low split, R high split, mono-kick split
static LpCoef cLo, cHi, cKick;
static float  dSm = 1.f, pSm = 0.f;
static float  monoAmt = 0.f, ddS = 0.f, ssS = 0.f;
static float  kEnv = 0.f, kPk = 0.05f, kAtt = 0.f, kRel = 0.f, kPkRel = 0.f;
static float  c150 = 0.f, uDist = 0.f;
static int    geoCnt = 0;
static bool   first = true;
static float  dir[2][64];

inline void Init()
{
    memset(dbuf, 0, sizeof(dbuf));
    cLo.Set(250.f, 0.707f);
    cHi.Set(2500.f, 0.707f);
    cKick.Set(140.f, 0.707f);
    c150   = pn::OnePole(150.f, sr);
    kAtt   = 1.f - expf(-1.f / (0.002f * sr));
    kRel   = 1.f - expf(-1.f / (0.12f * sr));
    kPkRel = expf(-1.f / (2.f * sr));
}

inline float Coef(float hz) { return hz >= 19000.f ? 1.f : pn::OnePole(hz, sr); }

// where everything is, as targets
static void Geometry(float D, float p, float orbit)
{
    // low stays close, high flies furthest and swings round past the
    // listener as PLACE goes up
    static const float kR[kB] = {2.f, 7.f, 12.f};
    const float        ang[kB] = {-1.05f * p + 0.5f * orbit, 1.57f + 1.05f * p + orbit,
                           -1.57f - 1.75f * p - 0.8f * orbit};
    const float        dhK  = fmaxf(D, 0.3f);
    const float        dirK = sqrtf(dhK * dhK + (kEarH - kSrcH) * (kEarH - kSrcH));
    // level make-up on the kick's distance: far is quieter, not silent
    const float gK   = fminf(1.f, 1.25f / (1.f + dirK * 0.25f));
    const float make = powf(1.f / gK, 0.55f);
    const float kLv  = gK * make;
    uDist            = pn::Clamp(logf(dirK / 0.76f) / logf(80.f), 0.f, 1.f);
    kGT              = 0.70710678f * kLv;
    kCAir            = Coef(pn::Clamp(22000.f * expf(-dirK / 18.f), 600.f, 20000.f));
    kProx            = 0.8f * pn::Clamp((1.3f - dirK) / 0.55f, 0.f, 1.f);
    sendGT           = fminf(1.f / kLv, 3.2f); // the send keeps the input's level
    for(int k = 0; k < kB; k++)
    {
        Src&        q  = s[k];
        const float r  = kR[k] * p;
        const float vx = r * sinf(ang[k]), vy = r * cosf(ang[k]) + D; // listener at (0, -D)
        const float dh = fmaxf(sqrtf(vx * vx + vy * vy), 0.3f);
        const float sn = vx / dh, cs = vy / dh; // + = right, cs < 0 behind
        const float dr = sqrtf(dh * dh + (kEarH - kSrcH) * (kEarH - kSrcH));
        const float rf = sqrtf(dh * dh + (kEarH + kSrcH) * (kEarH + kSrcH));
        q.extT         = (rf - dr) / kC * sr;
        q.rgT          = 0.45f * dr / rf;
        const float base = fmaxf(0.f, dr - dirK) / kC * sr; // relative to the kick
        const float itd  = 0.00066f * sn * sr;
        q.tauT[0]        = fminf(base + fmaxf(0.f, itd), 3500.f);
        q.tauT[1]        = fminf(base + fmaxf(0.f, -itd), 3500.f);
        const float rear = fmaxf(0.f, -cs);
        const float gd   = fminf(1.f, 1.25f / (1.f + dr * 0.25f)) * make * (1.f - 0.2f * rear);
        q.gT[0]          = gd * sqrtf(0.5f * (1.f - sn));
        q.gT[1]          = gd * sqrtf(0.5f * (1.f + sn));
        // air (closes with distance), behind = darker
        const float airHz = pn::Clamp(22000.f * expf(-dr / 18.f), 600.f, 20000.f)
                            * (1.f - 0.75f * rear);
        q.cAir           = Coef(fmaxf(airHz, 600.f));
        const float shHz = 20000.f * exp2f(-3.f * fabsf(sn)); // far ear: 2.5 kHz at 90 deg
        q.cSh[0]         = sn > 0.f ? Coef(shHz) : 1.f;
        q.cSh[1]         = sn < 0.f ? Coef(shHz) : 1.f;
    }
    if(first) // start in place, no sweep in from nowhere
    {
        first = false;
        kG = kGT, sendG = sendGT;
        for(int k = 0; k < kB; k++)
        {
            Src& q = s[k];
            q.ext = q.extT, q.rg = q.rgT;
            for(int e = 0; e < 2; e++)
                q.tau[e] = q.tauT[e], q.g[e] = q.gT[e];
        }
    }
}

// one block: dir = the scene as a stereo input. The band split runs first,
// then each source over the whole block, its slews as straight ramps per
// block (same speeds as per-sample slews: gains ~1 ms, delays 3 % Doppler).
static void Render(const float* const* in, size_t n)
{
    float       dd = 0.f, ss = 0.f;
    float       xb[kB][64];
    const float fn  = (float)n, inv = 1.f / fn;
    const float gBl = 1.f - powf(0.98f, fn); // per-block one-pole = 0.02 / sample
    const float kG0 = kG, kG1 = kG + (kGT - kG) * gBl, kGs = (kG1 - kG0) * inv;
    float       kg  = kG0;
    for(size_t i = 0; i < n; i++)
    {
        const float L = in[0][i], R = in[1][i];
        dd += (L - R) * (L - R);
        ss += L * L + R * R;
        const float kl   = xo[2].Process(L, cKick.a1, cKick.a2, cKick.a3);
        const float kick = L + monoAmt * (kl - L);
        const float mids = R + monoAmt * ((L - kl) - R);
        // the kick sidechain: envelope over its own recent peak
        const float a = fabsf(kick);
        kEnv += (a - kEnv) * (a > kEnv ? kAtt : kRel);
        kPk              = fmaxf(fmaxf(kEnv, kPk * kPkRel), 0.02f);
        const float dk   = pn::Clamp(kEnv / kPk, 0.f, 1.f);
        const float lo   = xo[0].Process(mids, cLo.a1, cLo.a2, cLo.a3);
        const float rest = mids - lo;
        const float md   = xo[1].Process(rest, cHi.a1, cHi.a2, cHi.a3);
        xb[0][i]         = lo * (1.f - 0.6f * dk);
        xb[1][i]         = md * (1.f - 0.25f * dk);
        xb[2][i]         = rest - md;
        // the kick: centre, no delay; proximity bass, air
        kPx += (kick - kPx) * c150;
        kAir += (kick + kProx * kPx - kAir) * kCAir;
        kg += kGs;
        dir[0][i] = dir[1][i] = kAir * kg;
    }
    kG               = kG1;
    const float dMax = 0.03f * fn;
    for(int k = 0; k < kB; k++)
    {
        Src& q = s[k];
        // ramps over the block
        const float g0a = q.g[0], g1a = q.g[1], rga = q.rg;
        q.g[0] += (q.gT[0] - q.g[0]) * gBl;
        q.g[1] += (q.gT[1] - q.g[1]) * gBl;
        q.rg += (q.rgT - q.rg) * gBl;
        const float t0a = q.tau[0], t1a = q.tau[1], exa = q.ext;
        q.tau[0] += pn::Clamp(q.tauT[0] - q.tau[0], -dMax, dMax);
        q.tau[1] += pn::Clamp(q.tauT[1] - q.tau[1], -dMax, dMax);
        q.ext += pn::Clamp(q.extT - q.ext, -dMax, dMax);
        const float sg0 = (q.g[0] - g0a) * inv, sg1 = (q.g[1] - g1a) * inv;
        const float srg = (q.rg - rga) * inv;
        const float st0 = (q.tau[0] - t0a) * inv, st1 = (q.tau[1] - t1a) * inv;
        const float sex = (q.ext - exa) * inv;
        float       g0 = g0a, g1 = g1a, rg = rga, t0 = t0a, t1 = t1a, ex = exa;
        float       air = q.air, sh0 = q.sh[0], sh1 = q.sh[1];
        const float cA = q.cAir, c0 = q.cSh[0], c1 = q.cSh[1];
        float*      b  = dbuf[k];
        uint32_t    wi = w;
        for(size_t i = 0; i < n; i++, wi++)
        {
            g0 += sg0, g1 += sg1, rg += srg, t0 += st0, t1 += st1, ex += sex;
            air += (xb[k][i] - air) * cA;
            b[wi & kM] = air;
            // the floor reflection: one tap for both ears
            const float rfl = rg * pn::ReadFrac(b, kM, wi, 0.5f * (t0 + t1) + ex);
            sh0 += (pn::ReadFrac(b, kM, wi, t0) - rfl - sh0) * c0;
            sh1 += (pn::ReadFrac(b, kM, wi, t1) - rfl - sh1) * c1;
            dir[0][i] += sh0 * g0;
            dir[1][i] += sh1 * g1;
        }
        q.air = air, q.sh[0] = sh0, q.sh[1] = sh1;
    }
    w += (uint32_t)n;
    sendG += (sendGT - sendG) * 0.05f;
    // IN R unpatched / normalled to L: run the kick + mids from L alone
    ddS += (dd - ddS) * 0.05f;
    ssS += (ss - ssS) * 0.05f;
    if(ssS > 1e-7f * (float)n)
    {
        const float mt = ddS < 1e-4f * ssS ? 1.f : 0.f;
        monoAmt += (mt - monoAmt) * 0.002f;
    }
}
} // namespace sp

// mod / pulse / throw state
static float          smA = 0.f, smB = 0.f, smP = 0.f, mPh = 0.f, mPh2 = 0.f;
static float          wet[2][64], tmp[2][64], tmp2[2][64], snd[2][64], carry[2][64];
static float          thX  = 0.f; // THROW 0..1
static int            thSt = 0;   // 0 idle, 1 attack, 2 decay
static uint32_t       thSeen = 0;
static float          pe     = 0.f; // pulse envelope
static bool           peRise = false;
static float          mOpen = 1.f, lpgAmt = 0.f, gateSm = 1.f;
static uint32_t       lastBeat = 0;
static float          sinceHat = 1e9f; // samples since the last CV 6 / MIDI hat
static Lp             lpg[2];
static LpCoef         lpgC;
static volatile float pulseShow = 0.f, throwShow = 0.f;

// same family: the old engine keeps a copy of its state and plays read-only
// over the shared buffer while it fades out under the new one
static void FadeOutOld(Slot& s, int z)
{
    dl::Save(dlOld);
    chf::Save(chOld);
    s.prev = s.eng;
    s.xg   = s.g;
    s.eng  = z;
    s.g    = 0.f;
}

// change engines: the old one fades out in 100 ms while the new one is
// already running; what fades out of the old one is also fed into the new
static void SwitchTo(int z, const Controls& c)
{
    const int ko = kPre[cur].kind, kn = kPre[z].kind;
    cur          = z;
    hold         = false; // a new engine starts live
    changeShow   = 1.f;
    Slot& nw     = slot[kn];
    if(ko == kn)
    {
        if(nw.eng != z)
            FadeOutOld(nw, z);
        return;
    }
    Slot& o = slot[ko];
    if(o.st == S_RUN)
    {
        o.st   = S_TAIL;
        o.g0   = o.g;
        o.t    = 0.f;
        o.tInc = 1.f / (kOldFade * sr);
        o.c    = c;
        o.prev = -1;
    }
    if(nw.st == S_TAIL)
    {
        // back to a family that is still fading: it runs again at its
        // current level; if it had another engine, that one fades out
        const float u = 1.f - nw.t;
        nw.st         = S_RUN;
        nw.g          = nw.g0 * u * u;
        nw.prev       = -1;
        if(nw.eng != z)
            FadeOutOld(nw, z);
    }
    else
    {
        nw.eng  = z;
        nw.prev = -1;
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
            s.eng  = cur;
            s.prev = -1;
            s.g    = 0.f;
            Activate(cur, c);
            s.st = S_RUN;
        }
    }

    // ---- slow modulation: two LFOs a golden ratio apart, one cycle per
    // 64 bars (~2 min at 120) | 8 bars (~16 s) | 2 beats (~1 s)
    static const float kBeats[3] = {256.f, 32.f, 2.f};
    const float        bpc = kBeats[c.rate < 0 ? 0 : (c.rate > 2 ? 2 : c.rate)];
    const float        dph = (float)n / (bt::st.period * bpc);
    mPh += dph;
    mPh2 += 0.618034f * dph;
    mPh -= floorf(mPh);
    mPh2 -= floorf(mPh2);
    const float mA = 1.8f * sinf(kTwoPi * mPh) + 0.7f * sinf(kTwoPi * mPh2);
    const float mB
        = -1.5f * sinf(kTwoPi * (mPh + 0.2f)) + 0.6f * sinf(kTwoPi * (mPh2 + 0.5f));
    const float mP
        = 0.8f * sinf(kTwoPi * (mPh + 0.6f)) + 0.5f * sinf(kTwoPi * (mPh2 + 0.3f));
    const float smC = 1.f - expf(-(float)n / (0.03f * sr));
    smA += (mA * c.depth - smA) * smC;
    smB += (mB * c.depth - smB) * smC;
    smP += (mP * c.depth - smP) * smC;

    // ---- the 3D scene on the inputs: DISTANCE (K3) and PLACE (K6), slewed
    // ~0.25 s; the slow mod orbits the IN R bands and breathes the distance
    if(sp::first || ++sp::geoCnt >= sp::kGeoEvery)
    {
        sp::geoCnt     = 0;
        const float m  = (float)(n * sp::kGeoEvery);
        const float sl = sp::first ? 1.f : 1.f - expf(-m / (0.25f * sr));
        const float Dt = 0.3f * powf(200.f, pn::Clamp(c.dist, 0.f, 1.f)) * exp2f(0.35f * smB);
        sp::dSm += (Dt - sp::dSm) * sl;
        sp::pSm += (pn::Clamp(c.place, 0.f, 1.f) - sp::pSm) * sl;
        sp::Geometry(sp::dSm, sp::pSm, 0.5f * smA);
    }
    sp::Render(in, n);
    const float* dIn[2] = {sp::dir[0], sp::dir[1]};
    modShowA = sp::uDist;
    modShowB = pn::Clamp(sp::pSm + 0.1f * smA, 0.f, 1.f);


    // ---- THROW (button): attack 0.25 s, decay 0.5 s
    if(throwReq != thSeen)
    {
        thSeen = throwReq;
        thSt   = 1;
    }
    const float thUp = 1.f / (0.25f * sr), thDn = 1.f / (0.5f * sr);
    float       te[64];
    for(size_t i = 0; i < n; i++)
    {
        if(thSt == 1 && (thX += thUp) >= 1.f)
            thX = 1.f, thSt = 2;
        else if(thSt == 2 && (thX -= thDn) <= 0.f)
            thX = 0.f, thSt = 0;
        te[i] = thX * thX * (3.f - 2.f * thX); // smooth S curve
    }
    throwShow = te[n - 1];
    // the send into the FX = the scene, at the input's level whatever the
    // distance; the throw pushes more in, saturated
    for(int ch = 0; ch < 2; ch++)
        for(size_t i = 0; i < n; i++)
        {
            const float x = sp::dir[ch][i] * sp::sendG;
            snd[ch][i]    = x + te[i] * (Sat(x * 2.5f) * 1.1f - x);
        }

    // ---- the engines, summed into wet. Fading tails (other family) first:
    // they go to the wet AND into the new engine (carry)
    memset(wet, 0, sizeof(wet));
    memset(carry, 0, sizeof(carry));
    float* tp[2]  = {tmp[0], tmp[1]};
    float* tp2[2] = {tmp2[0], tmp2[1]};
    for(int k = 0; k < kKinds; k++)
    {
        Slot& s = slot[k];
        if(s.st != S_TAIL)
            continue;
        fillTail = true;
        Slot t1  = s;
        t1.prev  = -1;
        RunEngine(t1, s.c, dIn, tp, tp2, n); // still fed the input: a crossfade
        fillTail       = false;
        const float tr = kPre[s.eng].trim;
        for(size_t i = 0; i < n; i++)
        {
            s.t           = fminf(1.f, s.t + s.tInc);
            const float u = 1.f - s.t;
            const float g = s.g0 * u * u * tr;
            for(int ch = 0; ch < 2; ch++)
            {
                wet[ch][i] += tmp[ch][i] * g;
                carry[ch][i] += tmp[ch][i] * g * kCopy;
            }
        }
        if(s.t >= 1.f)
        {
            __atomic_signal_fence(__ATOMIC_SEQ_CST);
            s.st = S_DIRTY;
        }
    }
    {
        Slot& s = slot[kPre[cur].kind];
        if(s.st == S_RUN)
        {
            const float xStep = 1.f / (kOldFade * sr), gStep = 1.f / (kNewFade * sr);
            const bool  verb  = kPre[s.eng].kind == K_VERB;
            const bool  fadeO = s.prev >= 0;
            float       xgs[64];
            for(size_t i = 0; i < n; i++)
            {
                if(fadeO)
                    s.xg = fmaxf(0.f, s.xg - xStep);
                xgs[i] = fadeO ? s.xg : 0.f;
            }
            // same family: the old engine first (read-only), fed into the new
            if(fadeO && !verb)
            {
                const float* sIn[2] = {snd[0], snd[1]};
                RunOld(s, c, sIn, tp2, n);
                const float tro = kPre[s.prev].trim;
                for(int ch = 0; ch < 2; ch++)
                    for(size_t i = 0; i < n; i++)
                    {
                        const float v = tmp2[ch][i] * xgs[i] * tro;
                        wet[ch][i] += v;
                        carry[ch][i] += v * kCopy;
                    }
            }
            for(int ch = 0; ch < 2; ch++)
                for(size_t i = 0; i < n; i++)
                    snd[ch][i] += carry[ch][i];
            const float* sIn[2] = {snd[0], snd[1]};
            RunEngine(s, c, sIn, tp, tp2, n);
            if(fadeO && verb) // the old verb's own pre / post, same StarLab
            {
                const float tro = kPre[s.prev].trim;
                for(int ch = 0; ch < 2; ch++)
                    for(size_t i = 0; i < n; i++)
                        wet[ch][i] += tmp2[ch][i] * xgs[i] * tro;
            }
            const float tr = kPre[s.eng].trim;
            for(size_t i = 0; i < n; i++)
            {
                s.g = fminf(1.f, s.g + gStep);
                wet[0][i] += tmp[0][i] * s.g * tr;
                wet[1][i] += tmp[1][i] * s.g * tr;
            }
            if(fadeO && s.xg <= 0.f)
                s.prev = -1;
        }
    }

    // the filters as FxPulse with K3 FILTER at max and K6 RESONANCE at 0.2:
    // open, moved only by the slow mod
    constexpr float kCut = 1.f, kReso = 0.2f;
    const float     base = 120.f * exp2f(kCut * 7.4f); // 20 kHz
    ca.Set(base * exp2f(smA), 0.7f + 6.3f * kReso);
    cbC.Set(base * 2.5f * exp2f(smB * 0.7f), 0.6f + 2.4f * kReso);
    const float makeA = 1.f / (1.f + 0.06f * 6.3f * kReso);

    // ---- hi-hat
    bool hatNow = false;
    if(hatReq != hatSeen)
    {
        hatSeen = hatReq;
        hat.Trigger(hatVel, c.hat);
        hatShow = 1.f;
        hatNow  = true;
    }

    // ---- PULSE (SW1): pinged every beat, or by the CV 6 hats while they
    // come (one in the last 2 s). Its length breathes with the slow LFO.
    const int  pm    = c.shape < 0 ? 0 : (c.shape > 2 ? 2 : c.shape);
    const bool beatE = bt::st.beat != lastBeat;
    lastBeat         = bt::st.beat;
    const bool hats  = sinceHat < 2.f * sr;
    sinceHat         = hatNow ? 0.f : fminf(sinceHat + (float)n, 1e9f);
    if(hatNow || (!hats && beatE))
        peRise = true;
    const float lenS
        = pn::Clamp(0.45f * exp2f(1.5f * smP), 0.12f, 1.6f) * bt::st.period;
    const float bc = expf(-(float)n / (0.0025f * sr)); // ~2.5 ms mode fades
    const float mo = pm == 0 ? 1.f : 0.f, la = pm == 1 ? 1.f : 0.f;
    mOpen          = mo + (mOpen - mo) * bc;
    lpgAmt         = la + (lpgAmt - la) * bc;
    float gate[64];
    {
        const float attLpg = 1.f / (0.0015f * sr), attVca = 1.f / (0.003f * sr);
        const float decLpg = expf(-4.6f / lenS); // -40 dB at the length
        const float decVca = 1.f / lenS;         // a straight ramp down
        for(size_t i = 0; i < n; i++)
        {
            if(peRise)
            {
                pe += pm == 2 ? attVca : attLpg;
                if(pe >= 1.f)
                    pe = 1.f, peRise = false;
            }
            else if(pm == 2)
                pe = fmaxf(0.f, pe - decVca);
            else
                pe *= decLpg;
            // LPG: a vactrol-like curve; VCA: straight lines (digital)
            const float pg = pm == 2 ? pe : pe * (2.f - pe);
            const float g  = fmaxf(fmaxf(pg, mOpen), te[i]); // the throw opens it
            gateSm += (g - gateSm) * 0.15f;                   // de-click
            gate[i] = gateSm;
        }
    }
    pulseShow = pm == 0 ? 0.f : gate[n - 1];
    // the LPG's low-pass follows the gate: ~100 Hz closed .. 19 kHz open
    lpgC.Set(100.f * exp2f(7.6f * gate[0]), 0.7f);

    const float dryG = 0.70710678f, wetMix = 0.70710678f; // 50 % wet
    float       pk   = 0.f;
    for(size_t i = 0; i < n; i++)
    {
        const float k = hat.Process();
        // wet limiter: a loud engine (big trim, long feedback) is held under
        // 0.9 before the warm saturator instead of crushing into it
        const float e = fmaxf(fabsf(wet[0][i]), fabsf(wet[1][i]));
        wLimEnv       = e > wLimEnv ? e : wLimEnv * wLimRel;
        const float wT = wLimEnv > 0.9f ? 0.9f / wLimEnv : 1.f;
        wLimG += (wT - wLimG) * (wT < wLimG ? 0.25f : 0.002f);
        const float t  = te[i];
        const float dr = 1.25f * (1.f + 1.6f * t); // the throw drives harder
        const float lv = 0.8f * (1.f + 0.5f * t);
        float       y2[2];
        for(int ch = 0; ch < 2; ch++)
        {
            // the PULSE: LPG (low-pass + VCA) or digital VCA on the wet
            float w = wet[ch][i] * wLimG;
            w       = w + lpgAmt * (lpg[ch].Process(w, lpgC.a1, lpgC.a2, lpgC.a3) - w);
            w *= gate[i];
            // FILTER A on the wet, driven into the warm saturator
            const float wa = fa[ch].Process(Sat(w * dr) * lv, ca.a1, ca.a2, ca.a3) * makeA;
            pk             = fmaxf(pk, fabsf(wa));
            wetAcc += wa * wa;
            // 50 / 50 with the dry (dipped a little under a throw), FILTER B
            const float m = sp::dir[ch][i] * dryG * (1.f - 0.3f * t) + wa * wetMix;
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
        const float lv2 = fmaxf(fabsf(y2[0]), fabsf(y2[1]));
        vcaEnv += (lv2 - vcaEnv) * (lv2 > vcaEnv ? vcaAtt : vcaRel);
        const float gT = vcaEnv > kVcaThr ? sqrtf(kVcaThr / vcaEnv) : 1.f;
        vcaG += (gT - vcaG) * 0.01f;
        vcaShow = vcaG;
        for(int ch = 0; ch < 2; ch++)
            out[ch][i] = pn::Lim(y2[ch] * vcaG * kVcaMake);
    }
    wetShow = fmaxf(pk, wetShow * 0.97f);
    hatShow *= 0.9985f;
    changeShow *= 0.9996f;
}

inline void Leds(LedOut& l, uint32_t now, float beatFlash)
{
    const Preset& p  = kPre[cur];
    const float   b0 = fminf(0.35f + 0.65f * changeShow + wetShow + throwShow, 1.f);
    if(hold && (now / 250) & 1)
        l.Set(0, 1.f, 1.f, 1.f); // HOLD: white blink
    else
        l.Set(0, p.r * b0, p.g * b0, p.b * b0);
    const float a = modShowA, b = modShowB;
    // LED 1 DISTANCE (dim amber near .. bright far), LED 2 PLACE (+ the orbit)
    l.Set(1, 0.08f + 0.92f * a, (0.08f + 0.92f * a) * 0.45f, 0.f);
    l.Set(2, 0.f, (0.05f + 0.95f * b * b) * 0.6f, 0.05f + 0.95f * b * b);
    const float k = hatShow;
    // LED 3: hat red, beat blip, the pulse in green
    const float pu = pulseShow * 0.7f;
    l.Set(3, fminf(k + beatFlash * 0.25f, 1.f), fminf(beatFlash * 0.25f + pu, 1.f),
          beatFlash * 0.25f);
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
