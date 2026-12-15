// FxSpaceEngine3.h - FX SPACE with a SEND (VersioBeatMidiFxSpace, 2026-12-02).
// Grew out of FxSpaceEngine.h: no kick, no HOLD, no MIDI.
//
//   IN -> TINT (HPF + light chorus / phaser / flanger / pulse, always on)
//      --+--> x SEND (K5 + CV 6) --> ENGINE --> FILTER A --> x pulse --+
//        +------------------------------ dry --------------------------+--> FILTER B --> DRIVE --> VCA --> OUT
//
// K0 (+ CV 1) = 128 COMBINATIONS: 8 engines x 16 tints. Engine = combo / 16
// (DELAY PING DUB CHO-ECHO REVERSE ENSEMBLE HALL SHIMMER), tint = the 4 light
// FX on / off (Gray code: the next step toggles one of them). A K0 move
// switches at once: within a family a 3 ms dip, between families the old
// one keeps running on the input for 20 ms while it fades (a deliberate
// "switch as an effect"). The tint fades in 4 ms.
// K1 FX A  K2 FX B (per engine)  K3 FILTER  K4 MOD DEPTH  K5 SEND  K6 RESO
// SW0 MOD SPEED range  SLOW | MID | FAST     SW1 MOD SHAPE  SWEEP | PUMP | STEPS
// K6 = RESONANCE and SIDECHAIN depth together (the L input = key, e.g. a kick: L out = it through the FX, R out = the R input
// through the FX, ducked by L's envelope; Kickain-like).
// SEND 0 = only the tint. Turning SEND up feeds the engine and speeds every
// modulation up (still slow: at most 1 cycle / s). CV 6 is summed with K5:
// an envelope / LFO there pulses the send of every engine.
// Button held = RANDOM: new random K1 / K2 / filter / reso / depth / send /
// tint values every beat (0.5 s without a clock), gliding; on release
// everything glides back to the knobs.
//
// Three families own the buffers: DELAY (one 2 x 5.4 s line), CHORUS, VERB
// (StarLab + its reverse buffer + the post chorus). A family left behind is
// cleared in the background 4 kB at a time; going back to it before the
// clear is done stops the clear and takes the buffers as they are.
// Delay times and reverse chunks are beat ratios of the clock.
//
// FXS_FREE_TIME 1 (VersioBeatMidiFxSpace): with no clock at all (no gate, no
// MIDI clock, no beat locked from the input) nothing falls back to 120 BPM.
// Everything runs on its own time instead: K1 delay time 40 ms..1.5 s
// (reverse chunk 0.1..2 s) continuous, chorus rate 0.03..4 Hz, and the
// filter modulation runs free at full depth with K4 as its RATE (20 s..0.5 s
// per cycle, SW0 unused). 0 = old behaviour. (In v3 K4 stays the depth.)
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
    E_TAPE,     // short tape echo: time moves = tape-speed bends, slow wow
    E_GRAIN,    // granular cloud (+ octave grains) into the reverb
    E_CLOUD,    // granular cloud, dry grains + their reverb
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
    {K_DELAY, 1.30f, 1.0f, 0.35f, 0.1f},  // TAPE      orange
    {K_VERB, 2.60f, 0.9f, 0.9f, 0.9f},    // GRAIN     white
    {K_VERB, 2.20f, 0.2f, 0.9f, 0.6f},    // CLOUD     sea green
};

// K0: 128 combinations = 8 engines x 16 tints
static constexpr int     kCombos   = 128;
// mostly reverbs and grains; two short tape echoes. Rows of the same
// family sit together (VERB 0..5, DELAY 6..7) so K0 rarely changes family.
static const uint8_t     kEngOf[8] = {E_HALL,  E_SHIMMER, E_HPFVERB, E_REVVERB,
                                      E_GRAIN, E_CLOUD,   E_TAPE,    E_DUB};
inline int               ComboEngine(int i) { return kEngOf[(i >> 4) & 7]; }
inline int               ComboTint(int i)
{
    const int t = i & 15;
    return t ^ (t >> 1); // Gray code: neighbours differ by one FX
}

struct Controls
{
    float engine = 0.f; // K0 (+ CV 1)
    float a      = 0.5f; // K1 FX A
    float b      = 0.5f; // K2 FX B
    float cutoff = 1.f; // K3
    float depth  = 0.f; // K4
    float send   = 0.f; // K5 (+ CV 6)
    float reso   = 0.2f; // K6
    float duck   = 0.f;  // SIDECHAIN depth: the L input ducks the R output
    int   rate   = 1;   // SW0
    int   shape  = 0;   // SW1
};

// UI -> audio
static volatile bool hold     = false; // no HOLD in v3, always false
static volatile bool randHeld = false; // button held = RANDOM
inline void          Randomize(bool on) { randHeld = on; }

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
static constexpr float kTailSecs = 0.02f; // the old family runs on for 20 ms
static constexpr float kTailMin  = 0.02f;
static constexpr float kDipSecs  = 0.003f; // same family: 3 ms dip
static Slot            slot[kKinds];
static volatile int    cur   = E_DELAY; // running engine
static volatile int    combo = 0;       // K0 combination 0..127
static volatile int    tint  = 0;       // its tint bits
static float           sr = 48000.f, isr = 1.f / 48000.f;
static bool            fillTail = false; // fills for a tail: no HOLD

static float wetAcc = 0.f;
static volatile float modShowA = 0.f, modShowB = 0.f, sendShow = 0.f,
                      wetShow = 0.f, changeShow = 0.f, pulseShow = 0.f;
// modulation speed (Hz) shared by every LFO, set once per block from SEND
// and SW0: never faster than 1 cycle per second
static float modHz = 0.02f;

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

// ---- the global TIME, shared by every effect: button taps set it for
// kTapBeats beats, then it goes back to the clock (GATE jack, else the beat
// tracked from the input, else free times)
static constexpr float   kTapBeats = 32.f;
static float             tapPer    = 24000.f; // samples per tapped beat
static float             tapLeft   = 0.f;     // samples of tap time left
static volatile uint32_t tapReq    = 0;
static volatile float    tapReqSec = 0.f;
static uint32_t          tapSeen   = 0;
// a button tap: `secs` = the tapped beat (0 = no tempo yet, phase only)
inline void Tap(float secs)
{
    tapReqSec = secs;
    tapReq    = tapReq + 1;
}
inline bool  Tapped() { return tapLeft > 0.f; }
inline float Period() { return Tapped() ? tapPer : bt::st.period; }
// no clock of any kind: run on free times instead of a default tempo
inline bool Free()
{
    return FXS_FREE_TIME && !Tapped() && bt::st.source == bt::SRC_FREE;
}
// one beat of the global time (0.5 s with no clock at all)
inline float BeatLen() { return Free() ? 0.5f * sr : Period(); }

// a beat ratio as samples, halved until it fits `maxS`
inline float BeatSamples(float beats, float maxS)
{
    float T = Period() * beats;
    while(T > maxS)
        T *= 0.5f;
    return T < 64.f ? 64.f : T;
}

// ================================================== DELAY family ========
namespace dl
{
static constexpr uint32_t kLen = 1u << 16, kM = kLen - 1; // 1.36 s: short only
static float DSY_SDRAM_BSS buf[2][kLen];
static uint32_t            w = 0;
static float               tCur = 24000.f, tNew = 24000.f, xf = 0.f;
static bool                fading = false;
static int                 timeZ = 5;
static float               lpS[2] = {0.f, 0.f}, hpS[2] = {0.f, 0.f};
static float               rp[2] = {0.f, 0.f}; // reverse read phase
static float               lfo = 0.f;           // CHO-ECHO, cycles
static constexpr float     kMaxFwd = 0.7f;      // s
static constexpr float     kMaxRev = 0.6f;      // s (reads go to 2 T)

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
    const float T  = Free() ? (rev ? 0.1f * exp2f(c.a * 2.58f) : 0.04f * exp2f(c.a * 4.13f)) * sr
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
    else if(e == E_TAPE)
        lpHz = 4500.f, hpHz = 90.f;
    else if(rev)
        lpHz = 8000.f, hpHz = 60.f;
    const float lpC = frz ? 1.f : pn::OnePole(lpHz, sr);
    const float hpC = frz ? 0.f : pn::OnePole(hpHz, sr);

    // a new time: crossfade to it (no pitch glide); tempo drift: slew.
    // TAPE never crossfades: the head glides, the pitch bends like tape
    if(!rev && e != E_TAPE && !fading && fabsf(T - tCur) > 0.02f * tCur)
    {
        tNew   = T;
        fading = true;
        xf     = 0.f;
    }
    const float xfStep = 1.f / (0.03f * sr);
    const float slew   = 1.f / (0.2f * sr);

    // CHO-ECHO: +-1.5 ms, one cycle per 2 beats, L / R in quadrature
    float md0[2] = {0.f, 0.f}, md1[2] = {0.f, 0.f};
    if(e == E_CHOECHO || e == E_TAPE)
    {
        const float dep = (e == E_TAPE ? 0.0025f : 0.0015f) * sr; // TAPE: slow wow
        const float l0  = lfo;
        if(!frz)
            lfo += (float)n * fminf(2.f * modHz, 1.f) * isr; // follows SEND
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
    // K1 rate: x0.25 .. x4 of the shared mod speed, at most 1.2 Hz
    const float hz = fminf(modHz * exp2f(c.a * 4.f - 2.f), 1.2f);
    if(!frz)
    {
        ph += hz * (float)n * isr;
        phF += (1.5f + modHz) * (float)n * isr; // gentle ensemble vibrato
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
    static float ph = 0.f; // half the shared mod speed
    ph += 0.5f * modHz * (float)n * isr;
    ph -= floorf(ph);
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

// GRAIN / CLOUD: a granular cloud from the last 1.3 s of the input, up to
// 4 overlapping grains (K2 = grain size 40..300 ms), each from a random
// point, panned at random. GRAIN mixes in octave-up / -down grains; CLOUD
// stays near the pitch (a few cents) with some grains played backwards.
namespace gr
{
static constexpr uint32_t kLen = 1u << 16, kM = kLen - 1; // 1.36 s
static float DSY_SDRAM_BSS buf[2][kLen];
static uint32_t            w = 0;
struct Grain
{
    float d = 1.f, inc = 1.f, t = 0.f, len = 1.f, pl = 1.f, pr = 1.f;
    bool  on = false;
};
static constexpr int kN = 4;
static Grain         g[kN];
static float         next = 0.f;
static pn::Rng       rng;

inline void Reset()
{
    for(int k = 0; k < kN; k++)
        g[k].on = false;
    next = 0.f;
}

inline void Spawn(bool oct, float len)
{
    for(int k = 0; k < kN; k++)
    {
        Grain& q = g[k];
        if(q.on)
            continue;
        float inc;
        const float r = rng.F();
        if(oct)
            inc = r < 0.5f ? 1.f : (r < 0.85f ? 2.f : 0.5f);
        else
            inc = (r < 0.25f ? -1.f : 1.f) * (1.f + 0.006f * rng.B());
        // the read head must stay behind the write head and inside the ring
        const float lo = fmaxf(2.f, (inc - 1.f) * len + 2.f);
        const float hi = (float)kLen - 4.f - fmaxf(0.f, (1.f - inc) * len);
        q.d   = lo + (fminf(0.8f * sr, hi) - lo) * (0.05f + 0.95f * rng.F());
        q.inc = inc;
        q.t   = 0.f;
        q.len = len;
        const float pan = 0.6f * rng.B();
        q.pl  = 1.f - pan;
        q.pr  = 1.f + pan;
        q.on  = true;
        return;
    }
}

inline void Run(bool oct, const Controls& c, const float* const* in, float (*out)[64], size_t n)
{
    const float len = 0.04f * exp2f(c.b * 2.9f) * sr; // K2 GRAIN SIZE
    for(size_t i = 0; i < n; i++)
    {
        buf[0][w & kM] = in[0][i];
        buf[1][w & kM] = in[1][i];
        if((next -= 1.f) <= 0.f)
        {
            Spawn(oct, len);
            next = len * (0.25f + 0.2f * rng.F()); // ~3 grains overlap
        }
        float l = 0.f, r = 0.f;
        for(int k = 0; k < kN; k++)
        {
            Grain& q = g[k];
            if(!q.on)
                continue;
            const float u  = q.t / q.len;
            const float wv = 4.f * u * (1.f - u); // smooth window
            const float w2 = wv * wv;
            l += pn::ReadFrac(buf[0], kM, w + 1, q.d) * w2 * q.pl;
            r += pn::ReadFrac(buf[1], kM, w + 1, q.d) * w2 * q.pr;
            q.d -= q.inc - 1.f;
            if((q.t += 1.f) >= q.len)
                q.on = false;
        }
        out[0][i] = 0.6f * l;
        out[1][i] = 0.6f * r;
        w++;
    }
}
} // namespace gr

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
    gr::Reset();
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
    else if(e == E_GRAIN) // octave grains into a diffuse, bright verb
    {
        prm.texture = 2;
        prm.tone    = 0.55f;
    }
    else if(e == E_CLOUD) // warmer, a little longer pre-delay
    {
        prm.tone  = 0.35f;
        prm.delay = starlab::DelayKnobToSeconds(0.5f);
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
    const bool   grain = e == E_GRAIN || e == E_CLOUD;
    if(grain)
    {
        gr::Run(e == E_GRAIN, c, in, h, n);
        src[0] = h[0];
        src[1] = h[1];
    }
    else if(e == E_HPFVERB)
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
        case E_GRAIN: Chorus(out[0], out[1], n, 0.3f); break;
        case E_CLOUD: // the dry grains + their reverb
            for(int ch = 0; ch < 2; ch++)
                for(size_t i = 0; i < n; i++)
                    out[ch][i] = 0.7f * out[ch][i] + 0.8f * h[ch][i];
            break;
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


// ================================================================ TINT ===
// Always on, on the input: a HPF (30..165 Hz by engine row, breathing a
// little) and up to 4 light FX picked by the tint bits of the combination:
// 1 CHORUS, 2 FLANGER, 4 PHASER, 8 PULSE (tremolo + a little auto-pan).
// All four always run, so a tint change is only a 4 ms mix fade.
namespace tn
{
enum : int
{
    T_CHO = 1,
    T_FLA = 2,
    T_PHA = 4,
    T_PUL = 8,
};
static constexpr uint32_t kLen = 1024, kM = kLen - 1; // 21 ms
static float              cbuf[2][kLen], fbuf[2][kLen];
static uint32_t           w = 0;
static float              phC = 0.f, phF = 0.3f, phP = 0.6f, phT = 0.f;
static float              apS[2][4], pfb[2];
static Lp                 hp[2];
static LpCoef             hpC;
static float              mx[4]    = {0.f, 0.f, 0.f, 0.f};
static float              gPrev[2] = {1.f, 1.f};

inline void Adv(float& p, float hz, size_t n)
{
    p += hz * (float)n * isr;
    p -= floorf(p);
}

inline void Process(int bits, int row, const float* const* in, float (*out)[64], size_t n)
{
    // LFOs at the shared (slow) mod speed
    Adv(phC, modHz, n);
    Adv(phF, 0.7f * modHz, n);
    Adv(phP, 0.5f * modHz, n);
    Adv(phT, fminf(2.f * modHz, 1.f), n);
    hpC.Set(30.f * exp2f(0.35f * (float)row + 0.3f * sinf(kTwoPi * phP)), 0.707f);
    float dc[2], df[2], gl[2];
    for(int ch = 0; ch < 2; ch++)
    {
        const float q = 0.25f * (float)ch;
        dc[ch] = (0.008f + 0.003f * (0.5f + 0.5f * sinf(kTwoPi * (phC + q)))) * sr;
        df[ch] = (0.0012f + 0.0035f * (0.5f - 0.5f * cosf(kTwoPi * (phF + q)))) * sr;
        const float trem = 1.f - 0.3f * (0.5f - 0.5f * cosf(kTwoPi * phT));
        const float pan  = 0.2f * sinf(kTwoPi * phP) * (ch ? -1.f : 1.f);
        gl[ch]           = trem * (1.f - pan);
    }
    const float fc = 300.f * exp2f(2.7f * (0.5f + 0.5f * sinf(kTwoPi * phP)));
    const float tg = tanf(3.14159265f * fc * isr);
    const float ap = (tg - 1.f) / (tg + 1.f);

    const float step = 1.f / (0.004f * sr); // 4 ms tint fade
    const float invN = 1.f / (float)n;
    for(size_t i = 0; i < n; i++)
    {
        for(int k = 0; k < 4; k++)
        {
            const float t = ((bits >> k) & 1) ? 1.f : 0.f;
            mx[k] += pn::Clamp(t - mx[k], -step, step);
        }
        const float u = (float)(i + 1) * invN;
        for(int ch = 0; ch < 2; ch++)
        {
            float x = hp[ch].Hp(in[ch][i], hpC.a1, hpC.a2, hpC.a3, hpC.k);
            // CHORUS
            cbuf[ch][w & kM] = x;
            const float cho  = 0.5f
                              * (pn::ReadFrac(cbuf[ch], kM, w, dc[ch])
                                 + pn::ReadFrac(cbuf[ch], kM, w, dc[ch] * 1.37f));
            x += mx[0] * 0.45f * (cho - x);
            // FLANGER (a little feedback)
            const float fl   = pn::ReadFrac(fbuf[ch], kM, w, df[ch]);
            fbuf[ch][w & kM] = x + 0.45f * fl;
            x += mx[1] * 0.5f * (fl - x);
            // PHASER: 4 first-order all-passes
            float v = x + 0.35f * pfb[ch];
            for(int s = 0; s < 4; s++)
            {
                const float y = ap * v + apS[ch][s];
                apS[ch][s]    = v - ap * y;
                v             = y;
            }
            pfb[ch] = v;
            x += mx[2] * 0.5f * (v - x);
            // PULSE
            const float g = gPrev[ch] + (gl[ch] - gPrev[ch]) * u;
            out[ch][i]    = x * (1.f + mx[3] * (g - 1.f));
        }
        w++;
    }
    gPrev[0] = gl[0];
    gPrev[1] = gl[1];
}
} // namespace tn

// ============================================================ TIME FX ===
// Button held, and for a while after tapping: on every beat of the global
// time, maybe (more often the more it is on) one action on the whole mix
// for that beat. Even engine rows (HALL HPF-VERB GRAIN TAPE) mangle it like
// TAPE: STOP (slows to a halt), WOW (a slow pitch dip), REWIND. Odd rows
// (SHIMMER REV-VERB CLOUD DUB) DATA-BEND it: STUTTER (a 1/16..1/4 beat
// loop), CRUSH (bits + sample rate), REVERSE (the last beat backwards).
// 3 ms fades in and out.
namespace tf
{
static constexpr uint32_t kLen = 1u << 17, kM = kLen - 1; // 2.7 s
static float DSY_SDRAM_BSS buf[2][kLen];
static uint32_t            w = 0;
enum : uint8_t
{
    A_NONE,
    A_STOP,
    A_WOW,
    A_REWIND,
    A_STUTTER,
    A_CRUSH,
    A_REVERSE,
};
static uint8_t act = A_NONE;
static float   t = 0.f, len = 1.f, d = 1.f, L = 1.f, x = 0.f, xStep = 0.01f;
static float   sh[2] = {0.f, 0.f}, q = 16.f;
static int     shDiv = 4, shCnt = 0;
static pn::Rng rng;

inline void Begin(bool tape, float beat, float amt)
{
    if(act != A_NONE) // still on the last one
        return;
    if(rng.F() > 0.3f + 0.6f * amt)
        return;
    const uint32_t r = rng.Next() % 3;
    act              = tape ? (uint8_t)(A_STOP + r) : (uint8_t)(A_STUTTER + r);
    t                = 0.f;
    d                = 1.f;
    len              = fminf(beat, 1.f * sr);
    if(act == A_REWIND)
        len *= 0.5f;
    if(act == A_STUTTER)
    {
        static const float kDiv[3] = {0.0625f, 0.125f, 0.25f};
        L = fmaxf(beat * kDiv[rng.Next() % 3], 0.02f * sr);
    }
    if(act == A_CRUSH)
    {
        shDiv = 2 + (int)(rng.F() * 10.f);
        q     = exp2f(3.f + 3.f * rng.F()); // 3..6 bits
        shCnt = 0;
    }
}

// one sample of the mix, in place; amt 0..1 = how much the time FX is on
inline void Process(float* y, float amt)
{
    buf[0][w & kM] = y[0];
    buf[1][w & kM] = y[1];
    float m[2]     = {y[0], y[1]};
    if(act != A_NONE)
    {
        const float u = t / len;
        switch(act)
        {
            case A_STOP: d += u; break; // speed 1 - u
            case A_WOW: d += 0.12f * sinf(3.14159265f * u); break;
            case A_REWIND: d += 2.5f; break; // speed -1.5
            case A_STUTTER: d = 1.f + t + L - fmodf(t, L); break;
            case A_REVERSE: d = 1.f + 2.f * t; break;
            default: break;
        }
        d = fminf(d, (float)kLen - 4.f);
        if(act == A_CRUSH)
        {
            if(shCnt-- <= 0)
            {
                shCnt = shDiv - 1;
                sh[0] = roundf(y[0] * q) / q;
                sh[1] = roundf(y[1] * q) / q;
            }
            m[0] = sh[0];
            m[1] = sh[1];
        }
        else
        {
            float g = 1.f;
            if(act == A_STUTTER) // tiny fades at the loop seam
            {
                const float p = fmodf(t, L);
                g             = fminf(1.f, fminf(p, L - p) * (1.f / 48.f));
            }
            m[0] = pn::ReadFrac(buf[0], kM, w + 1, d) * g;
            m[1] = pn::ReadFrac(buf[1], kM, w + 1, d) * g;
        }
        const bool tail = t >= len - 0.004f * sr;
        x               = tail ? fmaxf(0.f, x - xStep) : fminf(1.f, x + xStep);
        if((t += 1.f) >= len)
            act = A_NONE;
    }
    else
        x = fmaxf(0.f, x - xStep);
    const float k = x * amt;
    y[0] += k * (m[0] - y[0]);
    y[1] += k * (m[1] - y[1]);
    w++;
}
} // namespace tf

// ---------------------------------------------------- output bus state ---
static constexpr float kDrive = 1.6f, kVcaThr = 0.25f, kVcaMake = 1.25f;
static float           kDriveN = 1.f; // set in Init: unity gain for small signals
static float           dcS[2] = {0.f, 0.f}, dcC = 0.001f;
static float           vcaEnv = 0.f, vcaG = 1.f, vcaAtt = 0.01f, vcaRel = 0.0001f;
static float           wLimEnv = 0.f, wLimG = 1.f, wLimRel = 0.9999f;
static volatile float  vcaShow = 1.f;
// FXS_NORMALIZE: output level = input level. Input and output (before this
// gain) mean squares over ~0.3 s; the gain follows their ratio over ~0.7 s,
// +-12 dB. It holds while the input is quiet (< -60 dB: tails).
#ifndef FXS_NORMALIZE
#define FXS_NORMALIZE 0
#endif
static float nIn = 0.f, nOut = 0.f, nG = 1.f, nMsC = 0.f, nGC = 0.f;

// ------------------------------------------------------------ public ----
inline void Init(float s)
{
    sr        = s;
    isr       = 1.f / s;
    kDriveN   = 1.f / kDrive;
    dcC       = pn::OnePole(8.f, sr);
    vcaAtt    = 1.f - expf(-1.f / (0.008f * sr));
    vcaRel    = 1.f - expf(-1.f / (0.18f * sr));
    wLimRel   = expf(-1.f / (0.08f * sr));
    nMsC      = 1.f - expf(-1.f / (0.3f * sr));
    nGC       = 1.f - expf(-1.f / (0.7f * sr));
    tf::xStep = 1.f / (0.003f * sr);
    tf::rng.s = 0x2545F491u;
    gr::rng.s = 0x9E3779B9u;
    starlab::Init(sr);
    memset(vb::rbuf, 0, sizeof(vb::rbuf));
    memset(dl::buf, 0, sizeof(dl::buf));
    memset(chf::buf, 0, sizeof(chf::buf));
    memset(gr::buf, 0, sizeof(gr::buf));
    memset(tf::buf, 0, sizeof(tf::buf));
    memset(chBuf, 0, sizeof(chBuf));
    for(int k = 0; k < kKinds; k++)
        slot[k].st = S_CLEAN;
}

// ------------------------------------------------ background clearing ---
// 16 kB per main-loop pass in 4 kB pieces (a big memset in one go chokes
// the SDRAM bus and the audio callback overruns). Only what can be read
// again is cleared. If the audio takes the family back meanwhile (K0 moved
// back to it), the clear stops and the buffers are used as they are.
struct Region
{
    uint8_t* p;
    uint32_t bytes;
};
static constexpr uint32_t kClearChunk = 16384, kClearPiece = 4096;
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
    if(back > mask + 1)
        back = mask + 1;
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
        case K_DELAY: ClrAdd(dl::buf, sizeof(dl::buf)); break; // 1.36 s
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
            ClrAdd(gr::buf, sizeof(gr::buf));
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
    if(clrKind >= 0 && slot[clrKind].st != S_DIRTY)
        clrKind = -1; // taken back by the audio: stop clearing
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
        if(slot[clrKind].st != S_DIRTY)
        {
            clrKind = -1;
            return;
        }
        Region&  r = clrReg[clrI];
        uint32_t m = r.bytes - clrOff;
        m          = m < kClearPiece ? m : kClearPiece;
        memset(r.p + clrOff, 0, m);
        clrOff += m;
        budget = m < budget ? budget - m : 0;
        if(clrOff >= r.bytes)
            clrI++, clrOff = 0;
    }
    if(clrI < clrN)
        return;
    __disable_irq();
    if(slot[clrKind].st == S_DIRTY)
    {
        ClearFinish(clrKind);
        __atomic_signal_fence(__ATOMIC_SEQ_CST);
        slot[clrKind].st = S_CLEAN;
    }
    __enable_irq();
    clrKind = -1;
}

// mod state
static float       smA = 0.f, smB = 0.f, smU = 0.f, rndA = 0.f, rndB = 0.f, rndU = 0.5f;
static float       mph = 0.f;
static pn::Rng     mrng;
static float       wet[2][64], tmp[2][64], tin[2][64], snd[2][64];
// global beat, pulse, random, time FX
static float bph = 0.f, penv = 0.f, pAmt = 0.f, sendS = 0.f, sendSlow = 0.f;
static bool  wasHeld = false;
static float rAmt    = 0.f, rT[6] = {}, rV[6] = {};
static int   rTint   = 0;
static int   zone    = 0;
// SIDECHAIN: L input = key (kick), R output ducked; L output untouched
static float duckEnv = 0.f, duckPk = 0.f, duckG = 1.f, duckShow = 0.f;

// K0 over 128 combinations, with more hysteresis than pn::Zone
inline int Zone128(float k)
{
    const float pos = k * (float)kCombos;
    if(fabsf(pos - ((float)zone + 0.5f)) > 0.8f)
    {
        const int z = (int)pos;
        zone        = z >= kCombos ? kCombos - 1 : (z < 0 ? 0 : z);
    }
    return zone;
}

static void SwitchTo(int z, const Controls& c)
{
    const int ko = kPre[cur].kind, kn = kPre[z].kind;
    cur          = z;
    if(ko == kn)
    {
        // same family: a 3 ms dip, then the new engine on the same buffers
        Slot& s   = slot[kn];
        s.next    = s.eng == z ? -1 : z;
        s.restart = false;
        return;
    }
    for(int k = 0; k < kKinds; k++)
        if(slot[k].st == S_TAIL)
            slot[k].tInc = fmaxf(slot[k].tInc, 1.f / (0.005f * sr));
    Slot& o = slot[ko];
    if(o.st == S_RUN)
    {
        // the old family keeps running on the input for 20 ms, fading
        o.st      = S_TAIL;
        o.g0      = o.g;
        o.t       = 0.f;
        o.tInc    = 1.f / (kTailSecs * sr);
        o.c       = c;
        o.next    = -1;
        o.restart = false;
    }
    Slot& nw   = slot[kn];
    nw.eng     = z;
    nw.next    = -1;
    nw.restart = false;
    if(nw.st == S_TAIL)
    {
        nw.st = S_RUN;
        nw.g  = nw.g0 * (1.f - nw.t) * (1.f - nw.t);
    }
}

inline void Process(const Controls&            c0,
                    AudioHandle::InputBuffer  in,
                    AudioHandle::OutputBuffer out,
                    size_t                    size)
{
    const size_t n  = size > 64 ? 64 : size;
    const float  fn = (float)n;

    // ---- taps: the global time for kTapBeats beats, beat 1 on the tap
    bool beat = false;
    if(tapReq != tapSeen)
    {
        tapSeen       = tapReq;
        const float s = tapReqSec;
        if(s > 0.f)
        {
            tapPer  = s * sr;
            tapLeft = kTapBeats * tapPer;
        }
        if(Tapped())
        {
            bph  = 0.f;
            beat = true;
        }
    }
    if(tapLeft > 0.f)
        tapLeft -= fn;
    {
        const bool  clocked = !Tapped() && !Free();
        const float nb      = clocked ? bt::Pos(0, 1) : bph + fn / BeatLen();
        if(nb >= 1.f || nb < bph - 0.5f)
            beat = true;
        bph = nb - floorf(nb);
    }
    const float beatLen = BeatLen();

    // ---- button held: RANDOM values, new ones every beat, gliding
    const bool held = randHeld;
    const bool rNew = held && (!wasHeld || beat);
    wasHeld         = held;
    if(rNew)
    {
        rT[0] = mrng.F();                 // FX A
        rT[1] = mrng.F();                 // FX B
        rT[2] = 0.35f + 0.65f * mrng.F(); // filter (never closed)
        rT[3] = 0.6f * mrng.F();          // reso
        rT[4] = mrng.F();                 // depth
        rT[5] = 0.3f + 0.7f * mrng.F();   // send
        rTint = (int)(mrng.Next() & 15);
    }
    {
        const float cA = 1.f - expf(-fn / ((held ? 0.05f : 0.5f) * sr));
        rAmt += ((held ? 1.f : 0.f) - rAmt) * cA;
        const float cG = 1.f - expf(-fn / (0.08f * sr));
        for(int k = 0; k < 6; k++)
            rV[k] += (rT[k] - rV[k]) * cG;
    }
    Controls c = c0;
    {
        float* f[6] = {&c.a, &c.b, &c.cutoff, &c.reso, &c.depth, &c.send};
        for(int k = 0; k < 6; k++)
            *f[k] += (rV[k] - *f[k]) * rAmt;
    }

    // ---- pulse + time FX: on while held, and through the tap time
    // (fading over its last 8 beats)
    {
        const float tgt = held ? 1.f
                               : (Tapped() ? pn::Clamp(tapLeft / (8.f * tapPer), 0.f, 1.f)
                                           : 0.f);
        pAmt += (tgt - pAmt) * (1.f - expf(-fn / (0.05f * sr)));
    }
    if(beat)
        penv = 1.f;
    else
        penv *= expf(-fn / (0.25f * beatLen));
    pulseShow = penv * pAmt;
    if(beat && pAmt > 0.05f)
        tf::Begin(((combo >> 4) & 1) == 0, beatLen, pAmt);

    // ---- modulation speed: SEND speeds it up, SW0 picks the range
    {
        static const float kLo[3] = {120.f, 30.f, 8.f}, kHi[3] = {8.f, 2.f, 1.f};
        const int          r      = c.rate < 0 ? 0 : (c.rate > 2 ? 2 : c.rate);
        sendSlow += (c.send - sendSlow) * (1.f - expf(-fn / (0.2f * sr)));
        float secs = kLo[r] * powf(kHi[r] / kLo[r], pn::Clamp(sendSlow, 0.f, 1.f));
        if(!Free()) // follows the tempo (reference 120 BPM)
            secs *= Period() / (0.5f * sr);
        modHz = 1.f / fmaxf(secs, 1.f);
    }

    // ---- K0: one of 128 combinations, switched at once
    const int cz = Zone128(c.engine);
    if(cz != combo)
    {
        combo       = cz;
        tint        = ComboTint(cz);
        changeShow  = 1.f;
        const int e = ComboEngine(cz);
        if(e != cur)
            SwitchTo(e, c);
    }
    {
        Slot& s = slot[kPre[cur].kind];
        if(s.st == S_CLEAN || s.st == S_DIRTY) // DIRTY: stop the clear, use it
        {
            s.eng     = cur;
            s.next    = -1;
            s.restart = false;
            s.g       = 0.f;
            s.run     = 0.f;
            Activate(cur, c);
            __atomic_signal_fence(__ATOMIC_SEQ_CST);
            s.st = S_RUN;
        }
    }

    // ---- TINT on the input, then the SEND into the engines
    const int tBits = held ? rTint : tint;
    tn::Process(tBits, (combo >> 4) & 7, in, tin, n);
    const float sTgt = c.send + (1.f - c.send) * 0.8f * pAmt * penv; // beat throws
    const float sC   = 1.f - expf(-1.f / (0.003f * sr));
    float       sAvg = 0.f;
    for(size_t i = 0; i < n; i++)
    {
        sendS += (sTgt - sendS) * sC;
        snd[0][i] = tin[0][i] * sendS;
        snd[1][i] = tin[1][i] * sendS;
        sAvg += sendS;
    }
    sAvg /= fn;
    sendShow = sAvg;

    // ---- the running engine (+ one running on for 20 ms), summed into wet
    memset(wet, 0, sizeof(wet));
    float*             tp[2]  = {tmp[0], tmp[1]};
    const float* const sp[2]  = {snd[0], snd[1]};
    const float        gStep  = 1.f / (0.003f * sr);
    const float        dStep  = 1.f / (kDipSecs * sr);
    for(int k = 0; k < kKinds; k++)
    {
        Slot& s = slot[k];
        if(s.st == S_RUN)
        {
            fillTail = false;
            RunEngine(s.eng, c, sp, tp, n);
            const float tr = kPre[s.eng].trim;
            for(size_t i = 0; i < n; i++)
            {
                s.g = s.next >= 0 ? fmaxf(0.f, s.g - dStep) : fminf(1.f, s.g + gStep);
                wet[0][i] += tmp[0][i] * s.g * tr;
                wet[1][i] += tmp[1][i] * s.g * tr;
            }
            s.run += fn;
            if(s.next >= 0 && s.g <= 0.f)
            {
                s.eng  = s.next;
                s.next = -1;
                Activate(s.eng, c);
            }
        }
        else if(s.st == S_TAIL)
        {
            fillTail = true;
            RunEngine(s.eng, s.c, sp, tp, n); // still on the input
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

    // ---- slow modulation of the filters and the wet level
    mph += modHz * fn * isr;
    if(mph >= 1.f)
    {
        mph -= floorf(mph);
        rndA = mrng.B();
        rndB = mrng.B();
        rndU = mrng.F();
    }
    const float ph = mph;
    float       mA, mB, mU; // mU 0..1: 0 = the wet dips the most
    switch(c.shape)
    {
        case 0: // SWEEP
            mA = 2.5f * sinf(kTwoPi * ph);
            mB = -mA;
            mU = 0.5f - 0.5f * cosf(kTwoPi * ph);
            break;
        case 1: // PUMP: a pulse per cycle
            mA = 4.f * (expf(-4.f * ph) - 0.3f);
            mB = 3.f * (expf(-2.5f * ph) - 0.35f);
            mU = 1.f - expf(-5.f * ph);
            break;
        default: // STEPS, glided
            mA = 2.5f * rndA;
            mB = 2.f * rndB;
            mU = rndU;
            break;
    }
    const float smC = 1.f - expf(-fn / ((c.shape == 2 ? 0.15f : 0.03f) * sr));
    smA += (mA * c.depth - smA) * smC;
    smB += (mB * c.depth - smB) * smC;
    smU += (mU - smU) * smC;
    modShowA = pn::Clamp(0.5f + smA * 0.2f, 0.f, 1.f);
    modShowB = pn::Clamp(0.5f + smB * 0.2f, 0.f, 1.f);

    const float base = 120.f * exp2f(c.cutoff * 7.4f); // 120 Hz .. 20 kHz
    ca.Set(base * exp2f(smA), 0.7f + 6.3f * c.reso);
    cbC.Set(base * 2.5f * exp2f(smB * 0.7f), 0.6f + 2.4f * c.reso);
    const float makeA = 1.f / (1.f + 0.06f * 6.3f * c.reso);

    // wet: 0.707, dipped by the mod (K4) and gated by the beat pulse
    const float wetMix = 0.70710678f * (1.f - 0.6f * c.depth * (1.f - smU))
                         * (1.f - pAmt * 0.85f * (1.f - penv));
    const float dryG = 1.f - 0.29f * sAvg; // 1 .. 0.71 with the send

    // ---- SIDECHAIN (Kickain-like): the L input's envelope ducks only the
    // R output. Fast attack, release ~1/3 beat (180 ms with no clock). The
    // key level is normalised to its own recent peak, so any kick level
    // ducks fully at depth 100 %.
    const float duck  = pn::Clamp(c.duck, 0.f, 1.f);
    const float dRelS = Free() ? 0.18f : pn::Clamp(0.33f * Period() * isr, 0.06f, 0.4f);
    const float dAtt  = 1.f - expf(-1.f / (0.002f * sr));
    const float dRel  = 1.f - expf(-1.f / (dRelS * sr));
    const float dPkR  = expf(-1.f / (2.f * sr));
    float       dMin  = 1.f;

    float pk = 0.f;
    for(size_t i = 0; i < n; i++)
    {
        // wet limiter: a loud engine is held under 0.9 before the saturator
        const float e = fmaxf(fabsf(wet[0][i]), fabsf(wet[1][i]));
        wLimEnv       = e > wLimEnv ? e : wLimEnv * wLimRel;
        const float wT = wLimEnv > 0.9f ? 0.9f / wLimEnv : 1.f;
        wLimG += (wT - wLimG) * (wT < wLimG ? 0.25f : 0.002f);
        {
            const float k = fabsf(in[0][i]);
            duckEnv += (k - duckEnv) * (k > duckEnv ? dAtt : dRel);
            duckPk = fmaxf(fmaxf(duckEnv, duckPk * dPkR), 0.02f);
            const float s = fminf(duckEnv / (0.5f * duckPk), 1.f);
            duckG         = 1.f - duck * 0.97f * s * (2.f - s); // -30 dB at most
            dMin          = fminf(dMin, duckG);
        }
        float y2[2];
        for(int ch = 0; ch < 2; ch++)
        {
            // FILTER A on the wet, driven a little for warmth
            const float wa = fa[ch].Process(Sat(wet[ch][i] * wLimG * 1.25f) * 0.8f,
                                            ca.a1, ca.a2, ca.a3)
                             * makeA;
            pk = fmaxf(pk, fabsf(wa));
            wetAcc += wa * wa;
            const float m = tin[ch][i] * dryG + wa * wetMix;
            y2[ch]        = fbF[ch].Process(m, cbC.a1, cbC.a2, cbC.a3);
        }
        // ---- TIME FX (tape mangler / data bender) on the whole mix
        tf::Process(y2, pAmt);
        // ---- output bus: a little DRIVE, then a gentle VCA compressor
        for(int ch = 0; ch < 2; ch++)
        {
            float x = y2[ch];
            x       = Sat(x * kDrive) * kDriveN;
            x += 0.06f * x * x;
            dcS[ch] += (x - dcS[ch]) * dcC;
            y2[ch] = x - dcS[ch];
        }
        const float lv = fmaxf(fabsf(y2[0]), fabsf(y2[1]));
        vcaEnv += (lv - vcaEnv) * (lv > vcaEnv ? vcaAtt : vcaRel);
        const float gT = vcaEnv > kVcaThr ? sqrtf(kVcaThr / vcaEnv) : 1.f;
        vcaG += (gT - vcaG) * 0.01f;
        vcaShow        = vcaG;
        const float o0 = y2[0] * vcaG * kVcaMake, o1 = y2[1] * vcaG * kVcaMake;
#if FXS_NORMALIZE
        {
            const float xi = 0.5f * (in[0][i] * in[0][i] + in[1][i] * in[1][i]);
            const float xo = 0.5f * (o0 * o0 + o1 * o1);
            nIn += (xi - nIn) * nMsC;
            nOut += (xo - nOut) * nMsC;
            if(nIn > 1e-6f && nOut > 1e-9f)
            {
                const float g = pn::Clamp(sqrtf(nIn / nOut), 0.25f, 4.f);
                nG += (g - nG) * nGC;
            }
            out[0][i] = pn::Lim(o0 * nG);
            out[1][i] = pn::Lim(o1 * nG * duckG); // after the level match
        }
#else
        out[0][i] = pn::Lim(o0);
        out[1][i] = pn::Lim(o1 * duckG);
#endif
    }
    wetShow = fmaxf(pk, wetShow * 0.97f);
    duckShow = fmaxf(1.f - dMin, duckShow * 0.9f);
    changeShow *= 0.9996f;
}

// LED 0 engine colour (white flash per beat while RANDOM is held), LED 1
// filter mod, LED 2 tint (R flanger, G chorus, B phaser, brightness pulses
// with PULSE), LED 3 send (teal) + the beat (white while tapped) + the
// SIDECHAIN ducking (magenta)
inline void Leds(LedOut& l, uint32_t now, float beatFlash)
{
    (void)now;
    const Preset& p  = kPre[cur];
    const float   b0 = fminf(0.35f + 0.65f * changeShow + wetShow, 1.f);
    const float   f  = randHeld ? pulseShow : 0.f;
    l.Set(0, fminf(p.r * b0 + f, 1.f), fminf(p.g * b0 + f, 1.f), fminf(p.b * b0 + f, 1.f));
    const float a = modShowA;
    l.Set(1, a * a, a * a * 0.45f, 0.f);
    const int   tb = randHeld ? rTint : tint;
    const float tl = (tb & tn::T_PUL) ? 0.4f + 0.6f * tn::gPrev[0] * tn::gPrev[0] : 0.7f;
    if(tb & 7)
        l.Set(2, (tb & tn::T_FLA ? 1.f : 0.f) * tl, (tb & tn::T_CHO ? 1.f : 0.f) * tl,
              (tb & tn::T_PHA ? 1.f : 0.f) * tl);
    else
        l.Set(2, 0.08f * tl, 0.08f * tl, 0.08f * tl);
    const float s  = sendShow;
    const float bf = Tapped() ? pulseShow + 0.3f * beatFlash : beatFlash * 0.25f;
    const float d  = 0.9f * duckShow; // SIDECHAIN ducking: magenta
    l.Set(3, fminf(bf + d, 1.f), fminf(0.5f * s + bf, 1.f), fminf(0.45f * s + bf + d, 1.f));
}

inline int Current() { return cur; }

inline void Start(const Controls& c)
{
    zone  = (int)pn::Clamp(c.engine * (float)kCombos, 0.f, (float)(kCombos - 1));
    combo = zone;
    tint  = ComboTint(combo);
    cur   = ComboEngine(combo);
}

} // namespace fxb
