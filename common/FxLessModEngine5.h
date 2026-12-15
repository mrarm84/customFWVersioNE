// FxLessModEngine5.h - DUAL MONO (VersioBeatMidiFxLessMod5, 2026-12-03).
// v5: NO saturating drive, NO VCA compressor, NO auto level, NO sidechain.
// IN L -> FX -> OUT L and IN R -> FX -> OUT R, two separate channels that
// never mix (the reverb is now two separate tanks, one per side).
//
//   IN x --+---------------------------------------- dry --+
//          +--> FX (K0) --+--> wet limit --> TONE --> wet --+--> DRY/WET (K4) --> LEVEL (K6) --> OUT x
//                         +--> SPACE send (K5) --> reverb x --^
//
// K0 FX:  FOLD  COMB  RESO  FLANGER  CHORUS  ECHO  ECHO-VERB  VERB
// K1 FX A, K2 FX B, K3 TONE (wet low-pass), K4 DRY/WET, K5 (+ CV 6) SPACE
// (reverb behind any FX), K6 LEVEL (clean gain 0 .. x2, x1 at noon).
// SW0, SW1: no function. Button: taps = tap tempo, held = FREEZE.
// The only non-linear stages left: the FX FOLD itself, the feedback-loop
// guards (transparent below full scale) and a last overload guard at 0.9.
#pragma once
#include "daisy_seed.h"
#include "daisysp.h"
#include <string.h>
#include <math.h>
#include "Panel.h"
#include "BeatTracker.h"

namespace lm
{
using namespace daisy;

static constexpr float kTwoPi = 6.2831853f;
static constexpr float kPi    = 3.14159265f;

enum Mode : uint8_t
{
    M_FOLD,
    M_COMB,
    M_RESO,
    M_FLANGER,
    M_CHORUS,
    M_ECHO,
    M_ECHOVERB,
    M_VERB,
    M_COUNT,
};

// spill-over FX ring out after a switch; the others fade at once
static const bool  kSpill[M_COUNT] = {false, true, true, false, false, true, true, true};
static const float kCol[M_COUNT][3] = {
    {1.0f, 0.5f, 0.0f}, // FOLD       orange
    {1.0f, 1.0f, 0.0f}, // COMB       yellow
    {0.5f, 1.0f, 0.0f}, // RESO       lime
    {1.0f, 0.0f, 0.4f}, // FLANGER    pink
    {0.0f, 1.0f, 0.6f}, // CHORUS     mint
    {0.0f, 0.6f, 1.0f}, // ECHO       sky
    {0.4f, 0.2f, 1.0f}, // ECHO-VERB  violet
    {0.0f, 0.0f, 1.0f}, // VERB       blue
};

enum Key : uint8_t
{
    KEY_THRU,
    KEY_ONLY,
    KEY_GATE,
};
enum Duck : uint8_t
{
    DUCK_ALL,
    DUCK_FX,
    DUCK_DRY,
};

struct Controls
{
    float fx      = 0.f;  // K0 (+ CV 1)
    float a       = 0.5f; // K1
    float b       = 0.3f; // K2
    float tone    = 1.f;  // K3
    float mix     = 0.5f; // K4 DRY/WET
    float duck    = 0.f;  // K5 (+ CV 6) SPACE (reverb send)
    float release = 0.5f; // K6 LEVEL
    int   key     = 0;    // SW0
    int   target  = 0;    // SW1
    bool  gate    = false;
};

static float sr = 48000.f, isr = 1.f / 48000.f;

// --------------------------------------------------------- small DSP -----
inline float Sat(float x) // tanh-like, smooth, |x| < 3
{
    x = pn::Clamp(x, -3.f, 3.f);
    return x * (27.f + x * x) / (27.f + 9.f * x * x);
}

// sin(2 pi t), any t; error < 2e-4
inline float FastSin01(float t)
{
    t -= floorf(t + 0.5f); // -0.5 .. 0.5
    if(t > 0.25f)
        t = 0.5f - t;
    else if(t < -0.25f)
        t = -0.5f - t;
    const float s  = kTwoPi * t;
    const float s2 = s * s;
    return s * (1.f + s2 * (-1.f / 6.f + s2 * (1.f / 120.f - s2 * (1.f / 5040.f))));
}

// TPT state-variable filter
struct Svf
{
    float ic1 = 0.f, ic2 = 0.f;
    // returns the low-pass, bp = band-pass (peak gain Q)
    inline float Tick(float x, float a1, float a2, float a3, float& bp)
    {
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1            = 2.f * v1 - ic1;
        ic2            = 2.f * v2 - ic2;
        bp             = v1;
        return v2;
    }
};
struct SvfCoef
{
    float a1 = 1.f, a2 = 0.f, a3 = 0.f, k = 1.f;
    void  Set(float hz, float q)
    {
        hz            = pn::Clamp(hz, 20.f, 0.45f * sr);
        const float g = tanf(kPi * hz * isr);
        k             = 1.f / q;
        a1            = 1.f / (1.f + g * (g + k));
        a2            = g * a1;
        a3            = g * a2;
    }
};

// semitone quantizer with hysteresis (for COMB / RESO pitch)
struct Semi
{
    int   n = 0;
    float Hz(float knob, float lo, float octs)
    {
        const float s = knob * octs * 12.f;
        if(fabsf(s - (float)n) > 0.7f)
            n = (int)(s + 0.5f);
        return lo * exp2f((float)n * (1.f / 12.f));
    }
};

// ---- the global TIME: tap tempo for 32 beats, else the clock (GATE jack,
// else the beat tracked from the input), else free knob times
static constexpr float   kTapBeats = 32.f;
static float             tapPer    = 24000.f;
static float             tapLeft   = 0.f;
static volatile uint32_t tapReq    = 0;
static volatile float    tapReqSec = 0.f;
static uint32_t          tapSeen   = 0;
inline void              Tap(float secs)
{
    tapReqSec = secs;
    tapReq    = tapReq + 1;
}
inline bool  Tapped() { return tapLeft > 0.f; }
inline float Period() { return Tapped() ? tapPer : bt::st.period; }
inline bool  Free() { return !Tapped() && bt::st.source == bt::SRC_FREE; }
inline float BeatLen() { return Free() ? 0.5f * sr : Period(); }
inline float BeatSamples(float beats, float maxS)
{
    float T = Period() * beats;
    while(T > maxS)
        T *= 0.5f;
    return T < 64.f ? 64.f : T;
}

static volatile bool freezeReq = false;
inline void          Freeze(bool on) { freezeReq = on; }

// per-FX settings: live while the FX is current, kept when it is left
static float pa[M_COUNT], pb[M_COUNT];
static float inG[M_COUNT], outG[M_COUNT];
static int   cur = M_FOLD, zone = 0, lastVerb = M_VERB;

// ================================================================ FOLD ===
// Smooth sine wavefolder, anti-aliased (ADAA). K1 FOLD (drive 1.5 .. 15.5),
// K2 SYMMETRY (bias: even harmonics, 0 = symmetric).
// v2 anti-pop: drive and bias glide per sample; the bias follows the input
// envelope, so silence folds to 0 (no DC step = no thump when a note
// starts); a 2-pole low-pass and a 20 Hz DC blocker after the folder.
namespace fold
{
static float uPrev[2] = {0.f, 0.f}, dc[2] = {0.f, 0.f}, dcC = 0.001f;
static float env[2] = {0.f, 0.f}, envA = 0.01f, envR = 0.001f;
static float lp1[2] = {0.f, 0.f}, lp2[2] = {0.f, 0.f}, lpC = 0.5f;
static float g = 1.2f, b = 0.f; // gliding drive / bias
static float pre1[2] = {0.f, 0.f}, pre2[2] = {0.f, 0.f}, preC = 0.1f;
inline float Tick(int ch, float x, float bias, float norm)
{
    // v4: fold only the body: 2-pole low-pass at 1.2 kHz before the folder
    pre1[ch] += (x - pre1[ch]) * preC;
    pre2[ch] += (pre1[ch] - pre2[ch]) * preC;
    x             = pre2[ch];
    const float a = fabsf(x);
    env[ch] += (a - env[ch]) * (a > env[ch] ? envA : envR);
    // quiet parts and the noise floor get (almost) no extra drive
    const float lv = fminf(env[ch] * 8.f, 1.f);
    const float u  = (1.f + (g - 1.f) * lv) * x + bias * fminf(env[ch] * 5.f, 1.f);
    const float up = uPrev[ch];
    uPrev[ch]      = u;
    const float du = u - up;
    float       y;
    if(fabsf(du) > 1e-3f) // (C(up) - C(u)) / du, C = antiderivative of sin(pi/2 u)
        y = (FastSin01(0.25f * up + 0.25f) - FastSin01(0.25f * u + 0.25f)) * (2.f / kPi) / du;
    else
        y = FastSin01(0.125f * (u + up));
    lp1[ch] += (y - lp1[ch]) * lpC;
    lp2[ch] += (lp1[ch] - lp2[ch]) * lpC;
    dc[ch] += (lp2[ch] - dc[ch]) * dcC;
    return (lp2[ch] - dc[ch]) * norm;
}
} // namespace fold

// ================================================================ COMB ===
// Feedback comb tuned in semitones. K1 PITCH 30 Hz .. 1.5 kHz, K2 FEEDBACK
// (and the ring gets a little darker as it rises).
namespace comb
{
static constexpr uint32_t kLen = 2048, kM = kLen - 1;
static float              buf[2][kLen];
static uint32_t           w = 0;
static float              lp[2] = {0.f, 0.f}, dS = 480.f;
static float              pre[2] = {0.f, 0.f}, preC = 0.4f;
static Semi               semi;
} // namespace comb

// ================================================================ RESO ===
// 4 resonators per side on a fifth chord (1, 1.5, 2, 3) tuned in
// semitones, R a hair detuned. K1 PITCH 40 Hz .. 1 kHz, K2 DECAY
// 0.08 .. 4 s and BRIGHTNESS (the upper modes) together.
namespace reso
{
static constexpr int kN           = 4;
static const float   kRatio[2][kN] = {{1.f, 1.5f, 2.f, 3.f}, {1.003f, 1.498f, 2.004f, 2.995f}};
static Svf           f[2][kN];
static SvfCoef       cf[2][kN];
static float         wgt[kN], gain = 1.f;
static Semi          semi;
// v2 anti-pop: the exciter is low-passed (2 poles, tracks the pitch), the
// pitch glides 15 ms, and a smooth peak limiter replaces the clipper
static float         ex1[2] = {0.f, 0.f}, ex2[2] = {0.f, 0.f}, exC = 0.1f;
static float         hzS = 110.f, lim[2] = {0.f, 0.f}, limG[2] = {1.f, 1.f}, limA = 0.05f, limR = 0.0005f;
} // namespace reso

// ============================================================= FLANGER ===
// K1 DELAY 0.25 .. 8 ms (a fixed comb, set by hand), K2 FEEDBACK and a
// very slow drift (one cycle per 16 s, depth rises with K2).
namespace fl
{
static constexpr uint32_t kLen = 1024, kM = kLen - 1;
static float              buf[2][kLen];
static uint32_t           w = 0;
static float              ph = 0.f, dS[2] = {48.f, 48.f};
} // namespace fl

// ============================================================== CHORUS ===
// v2: an ensemble, 3 voices per side (6 in all, every one on its own
// phase), wide stereo, warm (BBD-like low-pass on the voices).
// K1 DETUNE 3 .. 22 cents, held at that amount whatever the rate (slow
// rates get deeper sweeps, so the chorus stays clearly audible),
// K2 RATE 0.1 .. 0.8 Hz.
namespace ch
{
static constexpr uint32_t kLen = 2048, kM = kLen - 1;
static constexpr int      kV   = 3;
static const float        kBase[kV] = {0.011f, 0.0145f, 0.018f}; // s
static const float        kRate[kV] = {1.f, 0.83f, 1.21f};
static float              buf[2][kLen];
static uint32_t           w = 0;
static float              ph[kV] = {0.f, 0.33f, 0.67f};
static float              lp[2] = {0.f, 0.f}, lpC = 0.5f, dep = 0.f;
} // namespace ch

// ================================================================ ECHO ===
// Plain stereo echo, darker and thinner every repeat. A new time
// crossfades (no pitch glide). ECHO: K1 TIME, K2 FEEDBACK. ECHO-VERB: its
// own line, into the reverb; K2 = FEEDBACK + reverb size together.
static constexpr uint32_t kEchoLen = 1u << 16, kEchoM = kEchoLen - 1; // 1.36 s
static float DSY_SDRAM_BSS echoBuf[2][2][kEchoLen];
static const float kDlyBeats[8] = {0.25f, 0.3333f, 0.5f, 0.6667f, 0.75f, 1.f, 1.5f, 2.f};
struct Echo
{
    float (*buf)[kEchoLen] = nullptr;
    uint32_t w   = 0;
    float    tCur = 12000.f, tNew = 12000.f, xf = 0.f, T = 12000.f;
    bool     fading = false;
    int      tz     = 5;
    float    lp[2] = {0.f, 0.f}, hp[2] = {0.f, 0.f};
    float    lpC = 0.5f, hpC = 0.01f, fb = 0.f;

    void Setup(float a, float b, float fbMax)
    {
        const int z = pn::Zone(a, 8, tz);
        T  = Free() ? 0.05f * exp2f(a * 4.6f) * sr : BeatSamples(kDlyBeats[z], 1.3f * sr);
        fb = b * fbMax;
        if(!fading && fabsf(T - tCur) > 0.02f * tCur)
        {
            tNew   = T;
            fading = true;
            xf     = 0.f;
        }
    }
    inline void Tick(float xl, float xr, float& yl, float& yr)
    {
        float y[2];
        if(fading)
        {
            xf += 1.f / (0.03f * sr);
            if(xf >= 1.f)
            {
                tCur   = tNew;
                fading = false;
                xf     = 0.f;
            }
        }
        else
            tCur += (T - tCur) * 0.0001f; // tempo drift: slew
        for(int c = 0; c < 2; c++)
        {
            float v = pn::ReadFrac(buf[c], kEchoM, w, tCur);
            if(fading)
                v += (pn::ReadFrac(buf[c], kEchoM, w, tNew) - v) * xf;
            lp[c] += (v - lp[c]) * lpC;
            hp[c] += (lp[c] - hp[c]) * hpC;
            y[c] = lp[c] - hp[c];
        }
        w++;
        buf[0][w & kEchoM] = pn::LoopClip(xl + fb * y[0]);
        buf[1][w & kEchoM] = pn::LoopClip(xr + fb * y[1]);
        yl                 = y[0];
        yr                 = y[1];
    }
};
static Echo echo, echoV;

// ================================================================ VERB ===
// Two separate mono reverbs (L tank, R tank: they never mix). Each: a
// pre-delay, 4 input diffusers, 4 delay lines with an allpass each, a
// Hadamard matrix, per-line damping, a slow (0.37 Hz) line drift.
// VERB: K1 DECAY ~1 .. 45 s, K2 PRE-DELAY 20 .. 150 ms. ECHO-VERB: K2 =
// feedback + size. K5 SPACE sends any FX into it.
namespace vb
{
static constexpr int      kL = 4;
static constexpr uint32_t kLineM = 4096 - 1, kApM = 512 - 1, kPreM = 8192 - 1;
static float DSY_SDRAM_BSS line[2][kL][kLineM + 1];
static float DSY_SDRAM_BSS pre[2][kPreM + 1];
static float               ap[2][kL][kApM + 1], dif[2][kL][kApM + 1];
static const float    kLen[2][kL]  = {{1931.f, 2311.f, 2753.f, 3217.f}, {2029.f, 2399.f, 2851.f, 3307.f}};
static const uint32_t kApL[2][kL]  = {{241, 307, 383, 449}, {263, 331, 401, 467}};
static const uint32_t kDifL[2][kL] = {{142, 107, 379, 277}, {151, 113, 367, 293}};
static const float    kSgn[kL]     = {1.f, -1.f, 1.f, -1.f};
static uint32_t       t = 0;
static int            cnt = 0;
static float          lp[2][kL], hp[2][kL], g[kL] = {0.f, 0.f, 0.f, 0.f};
static float          lpC = 0.5f, hpC = 0.005f, preS = 960.f, preT = 960.f, ph = 0.f;

static void SetParams(int m)
{
    float t60, hi;
    if(m == M_VERB)
    {
        t60  = 0.2f * powf(300.f, 0.3f + 0.65f * pa[M_VERB]);
        preT = (0.02f + 0.13f * pb[M_VERB]) * sr;
        hi   = 7000.f;
    }
    else
    {
        t60  = 0.2f * powf(300.f, 0.3f + 0.45f * pb[M_ECHOVERB]);
        preT = 2.f;
        hi   = 4500.f;
    }
    for(int i = 0; i < kL; i++)
        g[i] = expf(-6.9078f * (kLen[0][i] + (float)kApL[0][i]) / (t60 * sr));
    lpC = pn::OnePole(hi, sr);
}

// one sample, both tanks (separate: x[0] -> y[0], x[1] -> y[1])
inline void Tick(const float* x, float* y)
{
    t++;
    preS += (preT - preS) * 0.0005f;
    ph += 0.37f * isr;
    if(ph >= 1.f)
        ph -= 1.f;
    const float m0 = 6.f * FastSin01(ph), m1 = 6.f * FastSin01(ph + 0.25f);
    for(int c = 0; c < 2; c++)
    {
        pre[c][t & kPreM] = x[c];
        float v           = pn::ReadFrac(pre[c], kPreM, t, preS);
        for(int k = 0; k < kL; k++) // input diffusion
        {
            float*      b = dif[c][k];
            const float z = b[(t - kDifL[c][k]) & kApM];
            const float u = v + 0.7f * z;
            b[t & kApM]   = u;
            v             = z - 0.7f * u;
        }
        float r[kL];
        for(int i = 0; i < kL; i++)
        {
            const float d = kLen[c][i] + 8.f + ((i & 1) ? m1 : m0) * kSgn[i];
            float       q = pn::ReadFrac(line[c][i], kLineM, t, d);
            lp[c][i] += (q - lp[c][i]) * lpC;
            hp[c][i] += (lp[c][i] - hp[c][i]) * hpC;
            r[i] = lp[c][i] - hp[c][i];
        }
        y[c] = 0.6f * (r[0] - r[1] + r[2] - r[3]);
        // Hadamard 4
        const float a0 = r[0] + r[1], b0 = r[0] - r[1], c0 = r[2] + r[3], d0 = r[2] - r[3];
        const float h[kL] = {0.5f * (a0 + c0), 0.5f * (b0 + d0), 0.5f * (a0 - c0), 0.5f * (b0 - d0)};
        for(int i = 0; i < kL; i++)
        {
            float       f  = h[i] * g[i] + 0.35f * v * kSgn[i];
            float*      ab = ap[c][i];
            const float z  = ab[(t - kApL[c][i]) & kApM];
            const float w  = f + 0.5f * z;
            ab[t & kApM]   = pn::LoopClip(w);
            line[c][i][t & kLineM] = z - 0.5f * w;
        }
    }
}
} // namespace vb

// ============================================================== FREEZE ===
// Button held: the wet loops its last beat (0.1 .. 1.3 s); the loop seam
// is a 10 ms crossfade. The buffer stops being written while frozen.
namespace fz
{
static constexpr uint32_t kLen = 1u << 16, kM = kLen - 1;
static float DSY_SDRAM_BSS buf[2][kLen];
static uint32_t            w = 0, base = 0;
static bool                on = false;
static float               L = 24000.f, X = 480.f, p = 0.f, g = 0.f;
inline void                Tick(float* y, bool want)
{
    if(want && !on)
    {
        on   = true;
        L    = pn::Clamp(BeatLen(), 0.1f * sr, 1.3f * sr);
        X    = 0.01f * sr;
        base = w - (uint32_t)(L + X) - 2u;
        p    = 0.f;
    }
    if(!want && on && g <= 0.f)
        on = false;
    if(!on)
    {
        buf[0][w & kM] = y[0];
        buf[1][w & kM] = y[1];
        w++;
        return;
    }
    g = want ? fminf(1.f, g + 1.f / (0.01f * sr)) : fmaxf(0.f, g - 1.f / (0.03f * sr));
    float m[2];
    for(int c = 0; c < 2; c++)
    {
        m[c] = pn::ReadAt(buf[c], kM, base, X + p);
        if(p > L - X)
        {
            const float u = (L - p) / X; // 1 -> 0
            m[c] = m[c] * u + pn::ReadAt(buf[c], kM, base, p - (L - X)) * (1.f - u);
        }
    }
    if((p += 1.f) >= L)
        p -= L;
    y[0] += (m[0] - y[0]) * g;
    y[1] += (m[1] - y[1]) * g;
}
} // namespace fz

// ---------------------------------------------------------- output bus ---
static float           dcS[2] = {0.f, 0.f}, dcC = 0.001f;
static float           wLimEnv[2] = {0.f, 0.f}, wLimG[2] = {1.f, 1.f}, wLimRel = 0.9999f;
static Svf             tone[2];
static SvfCoef         toneC;
// sidechain
static float duckEnv = 0.f, duckPk = 0.f, gEnv = 0.f, duckShow = 0.f;
static float dgS1 = 1.f, dgS2 = 1.f, dgC = 0.01f;
// transient softener for FOLD / RESO: gain = slow env / fast env
static float tsF[2] = {0.f, 0.f}, tsS[2] = {0.f, 0.f}, tsFA = 0.5f, tsSA = 0.01f, tsRel = 0.001f;
static bool  gAtt = false, gPrev = false;
// show
static volatile float wetShow = 0.f, changeShow = 0.f, frzShow = 0.f, mixShow = 0.f;
static float          bph = 0.f;
static volatile float beatFlash = 0.f;

// ------------------------------------------------------------- public ----
inline void Init(float s)
{
    sr      = s;
    isr     = 1.f / s;
    dcC     = pn::OnePole(8.f, sr);
    wLimRel = expf(-1.f / (0.08f * sr));
    fold::dcC  = pn::OnePole(20.f, sr);
    fold::envA = 1.f - expf(-1.f / (0.01f * sr));
    fold::envR = 1.f - expf(-1.f / (0.15f * sr));
    fold::lpC  = pn::OnePole(6000.f, sr);
    fold::preC = pn::OnePole(1200.f, sr);
    reso::limA = 1.f - expf(-1.f / (0.0005f * sr));
    reso::limR = 1.f - expf(-1.f / (0.15f * sr));
    ch::lpC    = pn::OnePole(7000.f, sr);
    dgC        = 1.f - expf(-1.f / (0.002f * sr));
    comb::preC = pn::OnePole(4000.f, sr);
    tsFA       = 1.f - expf(-1.f / (0.0003f * sr));
    tsSA       = 1.f - expf(-1.f / (0.01f * sr));
    tsRel      = 1.f - expf(-1.f / (0.08f * sr));
    vb::hpC = pn::OnePole(40.f, sr);
    memset(vb::line, 0, sizeof(vb::line));
    memset(vb::pre, 0, sizeof(vb::pre));
    memset(echoBuf, 0, sizeof(echoBuf));
    memset(fz::buf, 0, sizeof(fz::buf));
    echo.buf  = echoBuf[0];
    echoV.buf = echoBuf[1];
    echo.lpC  = pn::OnePole(5000.f, sr);
    echo.hpC  = pn::OnePole(90.f, sr);
    echoV.lpC = pn::OnePole(3500.f, sr);
    echoV.hpC = pn::OnePole(150.f, sr);
    for(int m = 0; m < M_COUNT; m++)
    {
        pa[m]   = 0.5f;
        pb[m]   = 0.3f;
        inG[m]  = 0.f;
        outG[m] = 0.f;
    }
}

inline void Start(const Controls& c)
{
    zone = (int)pn::Clamp(c.fx * (float)M_COUNT, 0.f, (float)(M_COUNT - 1));
    cur  = zone;
    if(cur == M_VERB || cur == M_ECHOVERB)
        lastVerb = cur;
}

inline void Process(const Controls& c, AudioHandle::InputBuffer in, AudioHandle::OutputBuffer out, size_t size)
{
    const size_t n  = size > 64 ? 64 : size;
    const float  fn = (float)n;

    // ---- taps
    if(tapReq != tapSeen)
    {
        tapSeen = tapReq;
        if(tapReqSec > 0.f)
        {
            tapPer  = tapReqSec * sr;
            tapLeft = kTapBeats * tapPer;
        }
        bph = 0.f;
    }
    if(tapLeft > 0.f)
        tapLeft -= fn;
    {
        const bool  clocked = !Tapped() && !Free();
        const float nb      = clocked ? bt::Pos(0, 1) : bph + fn / BeatLen();
        if(nb >= 1.f || nb < bph - 0.5f)
            beatFlash = Free() ? 0.4f : 1.f;
        bph = nb - floorf(nb);
    }

    // ---- K0: the FX
    const int z = pn::Zone(c.fx, M_COUNT, zone);
    if(z != cur)
    {
        cur        = z;
        changeShow = 1.f;
        if(cur == M_VERB || cur == M_ECHOVERB)
            lastVerb = cur;
    }
    pa[cur] = c.a;
    pb[cur] = c.b;

    // ---- two separate channels: IN L -> OUT L, IN R -> OUT R
    const float* xl = in[0];
    const float* xr = in[1];

    // ---- per-block settings
    const float fStep = fn / (0.01f * sr);              // 10 ms
    const float spill = expf(-fn / (2.5f * sr));        // spill-over fade
    for(int m = 0; m < M_COUNT; m++)
    {
        const bool on = m == cur;
        inG[m]        = on ? fminf(1.f, inG[m] + fStep) : fmaxf(0.f, inG[m] - fStep);
        if(on)
            outG[m] = fminf(1.f, outG[m] + fStep);
        else if(kSpill[m])
            outG[m] *= spill;
        else
            outG[m] = fmaxf(0.f, outG[m] - fStep);
    }

    // FOLD
    const float fGain = 1.2f + 3.8f * pa[M_FOLD]; // x1.2 .. x5 (v4: was x15.5)
    const float fBias = 0.5f * pb[M_FOLD];
    const float fNorm = 0.8f;
    fold::lpC         = pn::OnePole(6000.f - 3500.f * pa[M_FOLD], sr); // closes as it folds
    const float fgStep = (fGain - fold::g) / fn, fbStep = (fBias - fold::b) / fn;
    // COMB
    const float cHz  = comb::semi.Hz(pa[M_COMB], 30.f, 5.6f);
    const float cD   = sr / cHz;
    const float cFb  = 0.92f * pb[M_COMB];
    const float cLpC = pn::OnePole(5000.f - 3000.f * pb[M_COMB], sr);
    const float cOut = sqrtf(1.f - cFb * cFb);
    // RESO
    {
        reso::hzS += (reso::semi.Hz(pa[M_RESO], 40.f, 4.6f) - reso::hzS) * (1.f - expf(-fn / (0.015f * sr)));
        const float hz  = reso::hzS;
        reso::exC       = pn::OnePole(pn::Clamp(hz * 8.f, 300.f, 5000.f), sr);
        const float t60 = 0.08f * exp2f(pb[M_RESO] * 5.6f);
        const float br  = 0.35f + 0.65f * pb[M_RESO];
        float       q0  = 1.f;
        for(int k = 0; k < reso::kN; k++)
        {
            reso::wgt[k] = k == 0 ? 1.f : powf(br, (float)k) * 0.8f;
            for(int s = 0; s < 2; s++)
            {
                const float f = hz * reso::kRatio[s][k];
                const float q = fmaxf(2.f, kPi * f * t60 / 6.9f);
                reso::cf[s][k].Set(f, q);
                if(k == 0 && s == 0)
                    q0 = q;
            }
        }
        reso::gain = fminf(0.4f * sqrtf(q0), 20.f);
    }
    // FLANGER
    const float flRate = 1.f / 16.f;
    fl::ph += flRate * fn * isr;
    fl::ph -= floorf(fl::ph);
    const float flBase = 0.00025f * exp2f(pa[M_FLANGER] * 5.f) * sr;
    const float flDep  = 0.3f * pb[M_FLANGER];
    const float flFb   = 0.85f * pb[M_FLANGER];
    float       flT[2];
    for(int s = 0; s < 2; s++)
        flT[s] = flBase * (1.f + flDep * FastSin01(fl::ph + 0.25f * (float)s));
    // CHORUS
    const float chHz = 0.1f * exp2f(pb[M_CHORUS] * 3.f);
    float       chPh0[ch::kV], chInc[ch::kV];
    for(int v = 0; v < ch::kV; v++)
    {
        chPh0[v] = ch::ph[v];
        chInc[v] = chHz * ch::kRate[v] * isr;
        ch::ph[v] += chInc[v] * fn;
        ch::ph[v] -= floorf(ch::ph[v]);
    }
    {
        // sweep amplitude A (s) for a pitch swing of c cents: A = r / (2 pi f)
        const float cents = 3.f + 19.f * pa[M_CHORUS];
        const float r     = exp2f(cents * (1.f / 1200.f)) - 1.f;
        const float A     = fminf(r / (kTwoPi * chHz), 0.0105f) * sr;
        ch::dep += (A - ch::dep) * 0.05f; // glide, no jumps when K1/K2 move
    }
    const float chDep = ch::dep;
    // ECHO / ECHO-VERB
    echo.Setup(pa[M_ECHO], pb[M_ECHO], 0.95f);
    echoV.Setup(pa[M_ECHOVERB], pb[M_ECHOVERB], 0.85f);
    // VERB
    if((vb::cnt++ & 3) == 0)
        vb::SetParams(lastVerb);
    // TONE
    toneC.Set(250.f * exp2f(c.tone * 6.4f), 0.707f);
    // mix
    const float mix = pn::Clamp(c.mix, 0.f, 1.f);
    const float dG  = cosf(mix * 1.5707963f);
    const float wG  = sinf(mix * 1.5707963f);
    mixShow         = mix;
    // SPACE send (K5 + CV 6) and the clean output LEVEL (K6)
    const float space = pn::Clamp(c.duck, 0.f, 1.f);
    const float level = 2.f * pn::Clamp(c.release, 0.f, 1.f);

    // ---- the FX, sample by sample
    float wet[2][64];
    float pk = 0.f;
    for(size_t i = 0; i < n; i++)
    {
        const float x[2] = {xl[i], xr[i]};
        float       w[2] = {0.f, 0.f};
        float       xs[2]; // softened onsets, for FOLD and RESO
        for(int s = 0; s < 2; s++)
        {
            const float a = fabsf(x[s]);
            tsF[s] += (a - tsF[s]) * (a > tsF[s] ? tsFA : tsRel);
            tsS[s] += (a - tsS[s]) * (a > tsS[s] ? tsSA : tsRel);
            xs[s] = x[s] * fminf(1.f, (tsS[s] + 1e-4f) / (tsF[s] + 1e-4f));
        }
        // FOLD
        fold::g += fgStep;
        fold::b += fbStep;
        for(int s = 0; s < 2; s++) // always runs: no state jump on a switch
        {
            const float y = fold::Tick(s, xs[s], fold::b, fNorm);
            w[s] += outG[M_FOLD] * y;
        }
        // COMB
        comb::dS += (cD - comb::dS) * 0.002f;
        for(int s = 0; s < 2; s++)
        {
            const float d = comb::dS * (s ? 1.0035f : 1.f);
            const float r = pn::ReadFrac(comb::buf[s], comb::kM, comb::w, d);
            comb::lp[s] += (r - comb::lp[s]) * cLpC;
            comb::pre[s] += (x[s] - comb::pre[s]) * comb::preC; // 4 kHz: no fizz into the comb
            const float y = 0.5f * comb::pre[s] * inG[M_COMB] + cFb * comb::lp[s];
            comb::buf[s][(comb::w + 1) & comb::kM] = pn::LoopClip(y);
            w[s] += outG[M_COMB] * y * cOut * 2.f;
        }
        comb::w++;
        // RESO
        {
            float y[2];
            for(int s = 0; s < 2; s++)
            {
                reso::ex1[s] += (xs[s] * inG[M_RESO] - reso::ex1[s]) * reso::exC;
                reso::ex2[s] += (reso::ex1[s] - reso::ex2[s]) * reso::exC;
                const float e = reso::ex2[s];
                float       a = 0.f;
                for(int k = 0; k < reso::kN; k++)
                {
                    float          bp;
                    const SvfCoef& q = reso::cf[s][k];
                    reso::f[s][k].Tick(e, q.a1, q.a2, q.a3, bp);
                    a += bp * q.k * reso::wgt[k];
                }
                y[s] = a * reso::gain;
            }
            // smooth limiter: 0.5 ms attack, 150 ms release, held under 0.8
            for(int s = 0; s < 2; s++) // per side
            {
                const float pkR = fabsf(y[s]);
                reso::lim[s] += (pkR - reso::lim[s]) * (pkR > reso::lim[s] ? reso::limA : reso::limR);
                const float tg = reso::lim[s] > 0.8f ? 0.8f / reso::lim[s] : 1.f;
                reso::limG[s] += (tg - reso::limG[s]) * (tg < reso::limG[s] ? 0.2f : 0.002f);
                w[s] += outG[M_RESO] * y[s] * reso::limG[s];
            }
        }
        // FLANGER
        for(int s = 0; s < 2; s++)
        {
            fl::dS[s] += (flT[s] - fl::dS[s]) * 0.002f;
            const float r              = pn::ReadFrac(fl::buf[s], fl::kM, fl::w, fl::dS[s]);
            fl::buf[s][(fl::w + 1) & fl::kM] = pn::LoopClip(x[s] + flFb * r);
            w[s] += outG[M_FLANGER] * 0.6f * (x[s] + r);
        }
        fl::w++;
        // CHORUS
        {
            ch::w++;
            float sw[ch::kV];
            for(int v = 0; v < ch::kV; v++)
                sw[v] = FastSin01(chPh0[v] + chInc[v] * (float)(i + 1));
            for(int s = 0; s < 2; s++)
            {
                ch::buf[s][ch::w & ch::kM] = x[s];
                float acc = 0.f;
                for(int v = 0; v < ch::kV; v++)
                {
                    // R uses the inverted sweep: L and R always detune apart
                    const float m = s ? -sw[v] : sw[v];
                    const float d = ch::kBase[v] * sr + chDep * m;
                    acc += pn::ReadFrac(ch::buf[s], ch::kM, ch::w, d);
                }
                ch::lp[s] += (acc * (1.f / 3.f) - ch::lp[s]) * ch::lpC;
                w[s] += outG[M_CHORUS] * (0.6f * x[s] + 1.0f * ch::lp[s]);
            }
        }
        // ECHO
        {
            float yl, yr;
            echo.Tick(x[0] * inG[M_ECHO], x[1] * inG[M_ECHO], yl, yr);
            w[0] += outG[M_ECHO] * yl;
            w[1] += outG[M_ECHO] * yr;
        }
        // ECHO-VERB: echoes on their own + into the reverb
        {
            float yl, yr;
            echoV.Tick(x[0] * inG[M_ECHOVERB], x[1] * inG[M_ECHOVERB], yl, yr);
            w[0] += outG[M_ECHOVERB] * 0.7f * yl;
            w[1] += outG[M_ECHOVERB] * 0.7f * yr;
            // the echoes feed the verb, also while they spill out
            const float vi[2] = {x[0] * inG[M_VERB] + 0.8f * yl * outG[M_ECHOVERB] + space * w[0],
                                 x[1] * inG[M_VERB] + 0.8f * yr * outG[M_ECHOVERB] + space * w[1]};
            float       vo[2];
            vb::Tick(vi, vo);
            w[0] += vo[0];
            w[1] += vo[1];
        }
        wet[0][i] = w[0];
        wet[1][i] = w[1];
    }

    for(size_t i = 0; i < n; i++)
    {
        float y[2] = {wet[0][i], wet[1][i]};
        // wet limiter per side: held under 0.9 (gain only, no clipping)
        for(int s = 0; s < 2; s++)
        {
            const float e = fabsf(y[s]);
            wLimEnv[s]    = e > wLimEnv[s] ? e : wLimEnv[s] * wLimRel;
            const float wT = wLimEnv[s] > 0.9f ? 0.9f / wLimEnv[s] : 1.f;
            wLimG[s] += (wT - wLimG[s]) * (wT < wLimG[s] ? 0.25f : 0.002f);
            y[s] *= wLimG[s];
        }
        fz::Tick(y, freezeReq);
        const float dry[2] = {xl[i], xr[i]};
        for(int s = 0; s < 2; s++)
        {
            float bp;
            y[s] = tone[s].Tick(y[s], toneC.a1, toneC.a2, toneC.a3, bp);
            pk   = fmaxf(pk, fabsf(y[s]));
            // clean: dry/wet, level, then only an overload guard
            out[s][i] = pn::Lim((dry[s] * dG + y[s] * wG) * level);
        }
    }
    wetShow    = fmaxf(pk, wetShow * 0.97f);
    duckShow   = space;
    frzShow    = fz::g;
    changeShow *= 0.995f;
}

// LED 0 FX colour, LED 1 wet level (amber), LED 2 DRY/WET (green; white
// while frozen), LED 3 SPACE send (magenta) + the beat
inline void Leds(LedOut& l)
{
    const float* p  = kCol[cur];
    const float  b0 = fminf(0.35f + 0.65f * changeShow + 0.5f * wetShow, 1.f);
    l.Set(0, p[0] * b0, p[1] * b0, p[2] * b0);
    const float a = fminf(wetShow * 1.5f, 1.f);
    l.Set(1, a * a, a * a * 0.45f, 0.f);
    const float f = frzShow;
    l.Set(2, f, fminf(0.6f * mixShow + f, 1.f), f);
    const float bf = beatFlash * 0.3f;
    const float d  = 0.6f * duckShow;
    l.Set(3, fminf(d + bf, 1.f), bf, fminf(d + bf, 1.f));
    beatFlash *= 0.85f;
}

} // namespace lm
