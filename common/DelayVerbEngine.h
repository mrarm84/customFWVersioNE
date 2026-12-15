// DelayVerbEngine.h - DELAY / VERB (VersioBeatMidiDelayVerb, 2026-12-03).
// Dual mono: IN L -> OUT L, IN R -> OUT R, never mixed. Clean: no drive,
// no compressor, no auto level, no sidechain.
//
//   IN x --+---------------------------------------------------- dry --+
//          +--> [ON/OFF] --> ECHO <--> REVERB --> + 10 % COLOUR --> TONE --+--> DRY/WET --> LEVEL --> OUT x
//
// K0: 8 delays and reverbs, each with its own colour FX mixed in a little:
//   ECHO (+chorus)  DUB ECHO (+reso)  MULTITAP (+flanger)  ECHO>VERB (+chorus)
//   ROOM (+flanger) HALL (+chorus)    DARK HALL (+reso)    VERB>ECHO (+comb)
// K1 / K2: echoes = TIME / FEEDBACK, reverbs = DECAY / PRE-DELAY,
//          ECHO>VERB and VERB>ECHO = TIME / FEEDBACK + reverb size.
// K3 TONE (wet low-pass), K4 DRY/WET (the wet is boosted: it is the main
// sound), K5 (+ CV 6) COLOUR amount 0 .. 20 % (10 % at noon), K6 LEVEL
// (clean gain 0 .. x2, x1 at noon). SW0 / SW1: no function. GATE = clock.
// Button: toggles the FX ON / OFF. OFF cuts the FX input only: the echoes
// and the reverb ring out, the dry goes back to full.
//
// The echo and the reverb always run and are always heard: a mode only
// opens their inputs, so a switch (or OFF) leaves natural tails.
#pragma once
#include "daisy_seed.h"
#include "daisysp.h"
#include <string.h>
#include <math.h>
#include "Panel.h"
#include "BeatTracker.h"

namespace dv
{
using namespace daisy;

static constexpr float kTwoPi = 6.2831853f;
static constexpr float kPi    = 3.14159265f;

enum Mode : uint8_t
{
    M_ECHO,
    M_DUB,
    M_MULTI,
    M_ECHOVERB,
    M_ROOM,
    M_HALL,
    M_DARK,
    M_VERBECHO,
    M_COUNT,
};
enum Colour : uint8_t
{
    C_CHORUS,
    C_FLANGER,
    C_RESO,
    C_COMB,
    C_COUNT,
};
static const bool  kUsesEcho[M_COUNT] = {true, true, true, true, false, false, false, true};
static const bool  kUsesVerb[M_COUNT] = {false, false, false, true, true, true, true, true};
static const int   kColour[M_COUNT]   = {C_CHORUS, C_RESO, C_FLANGER, C_CHORUS, C_FLANGER, C_CHORUS, C_RESO, C_COMB};
static const float kCol[M_COUNT][3]   = {
    {0.0f, 0.6f, 1.0f}, // ECHO       sky
    {0.0f, 1.0f, 0.3f}, // DUB        green
    {0.0f, 1.0f, 1.0f}, // MULTITAP   cyan
    {0.4f, 0.2f, 1.0f}, // ECHO>VERB  violet
    {1.0f, 0.6f, 0.0f}, // ROOM       amber
    {0.0f, 0.0f, 1.0f}, // HALL       blue
    {0.6f, 0.0f, 1.0f}, // DARK HALL  purple
    {1.0f, 0.0f, 0.6f}, // VERB>ECHO  pink
};

struct Controls
{
    float mode   = 0.f;  // K0 (+ CV 1)
    float a      = 0.5f; // K1
    float b      = 0.3f; // K2
    float tone   = 1.f;  // K3
    float mix    = 0.5f; // K4
    float colour = 0.5f; // K5 (+ CV 6)
    float level  = 0.5f; // K6
    bool  gate   = false;
};

static float sr = 48000.f, isr = 1.f / 48000.f;

// sin(2 pi t), any t; error < 2e-4
inline float FastSin01(float t)
{
    t -= floorf(t + 0.5f);
    if(t > 0.25f)
        t = 0.5f - t;
    else if(t < -0.25f)
        t = -0.5f - t;
    const float s  = kTwoPi * t;
    const float s2 = s * s;
    return s * (1.f + s2 * (-1.f / 6.f + s2 * (1.f / 120.f - s2 * (1.f / 5040.f))));
}

// TPT state-variable filter (band-pass out, peak gain Q)
struct Svf
{
    float ic1 = 0.f, ic2 = 0.f;
    inline float Bp(float x, float a1, float a2, float a3)
    {
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1            = 2.f * v1 - ic1;
        ic2            = 2.f * v2 - ic2;
        return v1;
    }
    inline float Lp(float x, float a1, float a2, float a3)
    {
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1            = 2.f * v1 - ic1;
        ic2            = 2.f * v2 - ic2;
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

// per-mode knob values: live while the mode is current, kept after
static float pa[M_COUNT], pb[M_COUNT];
static int   cur = M_ECHO, zone = 0, lastEcho = M_ECHO, lastVerb = M_HALL;

// ================================================================ ECHO ===
// One echo per side (same time on both). A new time crossfades over 30 ms
// (no pitch glide). With a clock (GATE or the tracked beat) K1 picks 1/4,
// 1/3, 1/2, 2/3, 3/4, 1, 1.5, 2 beats; without one 50 ms .. 1.2 s.
// MULTITAP adds taps at 1/2 and 3/4 of the time.
inline bool  Free() { return bt::st.source == bt::SRC_FREE; }
static constexpr uint32_t kEchoLen = 1u << 16, kEchoM = kEchoLen - 1; // 1.36 s
static float DSY_SDRAM_BSS echoBuf[2][kEchoLen];
static const float kDlyBeats[8] = {0.25f, 0.3333f, 0.5f, 0.6667f, 0.75f, 1.f, 1.5f, 2.f};
namespace echo
{
static uint32_t w = 0;
static float    tCur = 12000.f, tNew = 12000.f, xf = 0.f, T = 12000.f;
static bool     fading = false, multi = false;
static int      tz = 5;
static float    lp[2] = {0.f, 0.f}, hp[2] = {0.f, 0.f}, lpC = 0.5f, hpC = 0.01f, fb = 0.f;

inline void Setup(int m)
{
    const float a = pa[m], b = pb[m];
    const int   z = pn::Zone(a, 8, tz);
    if(Free())
        T = 0.05f * exp2f(a * 4.6f) * sr;
    else
    {
        T = bt::st.period * kDlyBeats[z];
        while(T > 1.3f * sr)
            T *= 0.5f;
    }
    if(T < 64.f)
        T = 64.f;
    float lpHz = 6000.f, hpHz = 80.f, fbMax = 0.92f;
    switch(m)
    {
        case M_DUB: lpHz = 2000.f, hpHz = 180.f, fbMax = 0.97f; break;
        case M_MULTI: lpHz = 5000.f, fbMax = 0.8f; break;
        case M_ECHOVERB: lpHz = 4000.f, hpHz = 120.f, fbMax = 0.85f; break;
        case M_VERBECHO: lpHz = 4500.f, hpHz = 120.f, fbMax = 0.8f; break;
        default: break;
    }
    lpC   = pn::OnePole(lpHz, sr);
    hpC   = pn::OnePole(hpHz, sr);
    fb    = b * fbMax;
    multi = m == M_MULTI;
    if(!fading && fabsf(T - tCur) > 0.02f * tCur)
    {
        tNew   = T;
        fading = true;
        xf     = 0.f;
    }
}
inline void Tick(const float* x, float* y)
{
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
        float v = pn::ReadFrac(echoBuf[c], kEchoM, w, tCur);
        if(fading)
            v += (pn::ReadFrac(echoBuf[c], kEchoM, w, tNew) - v) * xf;
        lp[c] += (v - lp[c]) * lpC;
        hp[c] += (lp[c] - hp[c]) * hpC;
        y[c] = lp[c] - hp[c];
    }
    float tap[2] = {0.f, 0.f};
    if(multi)
        for(int c = 0; c < 2; c++)
            tap[c] = 0.6f * pn::ReadFrac(echoBuf[c], kEchoM, w, 0.5f * tCur)
                     + 0.45f * pn::ReadFrac(echoBuf[c], kEchoM, w, 0.75f * tCur);
    w++;
    for(int c = 0; c < 2; c++)
    {
        echoBuf[c][w & kEchoM] = pn::LoopClip(x[c] + fb * y[c]);
        y[c] += tap[c];
    }
}
} // namespace echo

// ================================================================ VERB ===
// Two separate mono tanks. Each: pre-delay, 4 input diffusers, 4 lines
// with an allpass each, Hadamard matrix, per-line damping, a slow 0.37 Hz
// line drift. The feedback gains glide, so a new decay never steps.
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
static float          lpC = 0.5f, lpCT = 0.5f, hpC = 0.005f, preS = 960.f, preT = 960.f, ph = 0.f;

inline void SetParams(int m)
{
    float t60, hi;
    switch(m)
    {
        case M_ROOM:
            t60  = 0.4f * powf(7.5f, pa[m]); // 0.4 .. 3 s
            preT = 0.04f * pb[m] * sr;       // 0 .. 40 ms
            hi   = 8000.f;
            break;
        case M_DARK:
            t60  = 4.f * powf(11.f, pa[m]); // 4 .. 45 s
            preT = (0.02f + 0.13f * pb[m]) * sr;
            hi   = 2800.f;
            break;
        case M_ECHOVERB:
            t60  = 1.5f * powf(5.f, pb[m]); // 1.5 .. 7.5 s
            preT = 2.f;
            hi   = 4500.f;
            break;
        case M_VERBECHO:
            t60  = 1.f * powf(6.f, pb[m]); // 1 .. 6 s
            preT = 2.f;
            hi   = 5500.f;
            break;
        default: // HALL
            t60  = 1.5f * powf(13.f, pa[m]); // 1.5 .. 20 s
            preT = (0.02f + 0.13f * pb[m]) * sr;
            hi   = 6500.f;
            break;
    }
    if(preT < 2.f)
        preT = 2.f;
    for(int i = 0; i < kL; i++)
    {
        const float gT = expf(-6.9078f * (kLen[0][i] + (float)kApL[0][i]) / (t60 * sr));
        g[i] += (gT - g[i]) * 0.1f;
    }
    lpCT = pn::OnePole(hi, sr);
    lpC += (lpCT - lpC) * 0.1f;
}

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
        for(int k = 0; k < kL; k++)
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
            const float q = pn::ReadFrac(line[c][i], kLineM, t, d);
            lp[c][i] += (q - lp[c][i]) * lpC;
            hp[c][i] += (lp[c][i] - hp[c][i]) * hpC;
            r[i] = lp[c][i] - hp[c][i];
        }
        y[c] = 0.6f * (r[0] - r[1] + r[2] - r[3]);
        const float a0 = r[0] + r[1], b0 = r[0] - r[1], c0 = r[2] + r[3], d0 = r[2] - r[3];
        const float h[kL] = {0.5f * (a0 + c0), 0.5f * (b0 + d0), 0.5f * (a0 - c0), 0.5f * (b0 - d0)};
        for(int i = 0; i < kL; i++)
        {
            const float f  = h[i] * g[i] + 0.35f * v * kSgn[i];
            float*      ab = ap[c][i];
            const float z  = ab[(t - kApL[c][i]) & kApM];
            const float w  = f + 0.5f * z;
            ab[t & kApM]   = pn::LoopClip(w);
            line[c][i][t & kLineM] = z - 0.5f * w;
        }
    }
}
} // namespace vb

// ============================================================= COLOURS ===
// Fixed, gentle settings; they colour the echo / reverb output.
namespace col
{
// CHORUS: 3 voices, 12 cents, 0.3 Hz
static constexpr uint32_t kChM = 2048 - 1;
static float              chBuf[2][kChM + 1];
static const float        kChBase[3] = {0.011f, 0.0145f, 0.018f};
static const float        kChRate[3] = {1.f, 0.83f, 1.21f};
static float              chPh[3]    = {0.f, 0.33f, 0.67f};
static float              chDep      = 180.f;
// FLANGER: 1.5 ms +- 0.5 ms, one cycle per 16 s, feedback 0.5
static constexpr uint32_t kFlM = 512 - 1;
static float              flBuf[2][kFlM + 1];
static float              flPh = 0.f;
// RESO: 4 resonators on A1 (55 Hz) 1, 1.5, 2, 3, 1.2 s
static constexpr int kN = 4;
static Svf           rs[2][kN];
static SvfCoef       rc[2][kN];
static float         rGain = 1.f, rLim[2] = {0.f, 0.f}, rLimG[2] = {1.f, 1.f}, rLimA = 0.05f, rLimR = 0.0005f;
// COMB: 6 ms, feedback 0.7, darkened
static constexpr uint32_t kCbM = 1024 - 1;
static float              cbBuf[2][kCbM + 1], cbLp[2] = {0.f, 0.f}, cbLpC = 0.4f;
static uint32_t           w = 0;

inline void Init()
{
    static const float kRatio[2][kN] = {{1.f, 1.5f, 2.f, 3.f}, {1.003f, 1.498f, 2.004f, 2.995f}};
    float              q0            = 1.f;
    for(int s = 0; s < 2; s++)
        for(int k = 0; k < kN; k++)
        {
            const float f = 110.f * kRatio[s][k];
            const float q = fmaxf(2.f, kPi * f * 1.2f / 6.9f);
            rc[s][k].Set(f, q);
            if(k == 0)
                q0 = q;
        }
    rGain = 0.4f * sqrtf(q0);
    rLimA = 1.f - expf(-1.f / (0.0005f * sr));
    rLimR = 1.f - expf(-1.f / (0.15f * sr));
    cbLpC = pn::OnePole(4000.f, sr);
    const float r = exp2f(12.f / 1200.f) - 1.f;
    chDep         = r / (kTwoPi * 0.3f) * sr;
}

// all colours, every sample; o[colour][side]
inline void Tick(const float* y, float o[C_COUNT][2], float chP0[3], float chInc[3], int i, float flD)
{
    w++;
    float sw[3];
    for(int v = 0; v < 3; v++)
        sw[v] = FastSin01(chP0[v] + chInc[v] * (float)(i + 1));
    for(int s = 0; s < 2; s++)
    {
        // chorus (R sweeps the other way)
        chBuf[s][w & kChM] = y[s];
        float acc          = 0.f;
        for(int v = 0; v < 3; v++)
            acc += pn::ReadFrac(chBuf[s], kChM, w, kChBase[v] * sr + chDep * (s ? -sw[v] : sw[v]));
        o[C_CHORUS][s] = acc * (1.f / 3.f);
        // flanger
        const float fr       = pn::ReadFrac(flBuf[s], kFlM, w, flD * (s ? 1.07f : 1.f));
        flBuf[s][(w + 1) & kFlM] = pn::LoopClip(y[s] + 0.5f * fr);
        o[C_FLANGER][s]      = 0.7f * (y[s] + fr);
        // reso
        float a = 0.f;
        for(int k = 0; k < kN; k++)
            a += rs[s][k].Bp(y[s], rc[s][k].a1, rc[s][k].a2, rc[s][k].a3) * rc[s][k].k * (k ? 0.6f : 1.f);
        a *= rGain;
        const float pk = fabsf(a);
        rLim[s] += (pk - rLim[s]) * (pk > rLim[s] ? rLimA : rLimR);
        const float tg = rLim[s] > 0.8f ? 0.8f / rLim[s] : 1.f;
        rLimG[s] += (tg - rLimG[s]) * (tg < rLimG[s] ? 0.2f : 0.002f);
        o[C_RESO][s] = a * rLimG[s];
        // comb
        const float cr = pn::ReadFrac(cbBuf[s], kCbM, w, 0.006f * sr * (s ? 1.0035f : 1.f));
        cbLp[s] += (cr - cbLp[s]) * cbLpC;
        const float cy           = y[s] + 0.7f * cbLp[s];
        cbBuf[s][(w + 1) & kCbM] = pn::LoopClip(cy);
        o[C_COMB][s]             = 0.6f * cy;
    }
}
} // namespace col

// ---------------------------------------------------------------- bus ----
static constexpr float kWetBoost = 1.5f; // the wet is the main sound
static float           echoIn[M_COUNT], verbIn[M_COUNT], colG[C_COUNT];
static float           onG = 1.f;   // FX input on/off (10 ms)
static float           dryOn = 1.f; // dry follows DRY/WET while ON, full while OFF
static volatile bool   fxOn  = true;
static float           wLimEnv[2] = {0.f, 0.f}, wLimG[2] = {1.f, 1.f}, wLimRel = 0.9999f;
static Svf             tone[2];
static SvfCoef         toneC;
static float           vFb[2] = {0.f, 0.f}; // last reverb out (VERB>ECHO)
static volatile float  wetShow = 0.f, changeShow = 0.f, colShow = 0.f;
static float           bph = 0.f;
static volatile float  beatFlash = 0.f;

inline void Toggle() { fxOn = !fxOn; }
inline bool IsOn() { return fxOn; }

inline void Init(float s)
{
    sr      = s;
    isr     = 1.f / s;
    wLimRel = expf(-1.f / (0.08f * sr));
    memset(echoBuf, 0, sizeof(echoBuf));
    memset(vb::line, 0, sizeof(vb::line));
    memset(vb::pre, 0, sizeof(vb::pre));
    vb::hpC = pn::OnePole(40.f, sr);
    col::Init();
    for(int m = 0; m < M_COUNT; m++)
    {
        pa[m]     = 0.5f;
        pb[m]     = 0.4f;
        echoIn[m] = 0.f;
        verbIn[m] = 0.f;
    }
    for(int c = 0; c < C_COUNT; c++)
        colG[c] = 0.f;
}

inline void Start(const Controls& c)
{
    zone = (int)pn::Clamp(c.mode * (float)M_COUNT, 0.f, (float)(M_COUNT - 1));
    cur  = zone;
    if(kUsesEcho[cur])
        lastEcho = cur;
    if(kUsesVerb[cur])
        lastVerb = cur;
}

inline void Process(const Controls& c, AudioHandle::InputBuffer in, AudioHandle::OutputBuffer out, size_t size)
{
    const size_t n  = size > 64 ? 64 : size;
    const float  fn = (float)n;

    // beat (LED)
    {
        const float nb = Free() ? bph + fn / (0.5f * sr) : bt::Pos(0, 1);
        if(nb >= 1.f || nb < bph - 0.5f)
            beatFlash = Free() ? 0.4f : 1.f;
        bph = nb - floorf(nb);
    }

    // K0: the mode
    const int z = pn::Zone(c.mode, M_COUNT, zone);
    if(z != cur)
    {
        cur        = z;
        changeShow = 1.f;
    }
    if(kUsesEcho[cur])
        lastEcho = cur;
    if(kUsesVerb[cur])
        lastVerb = cur;
    pa[cur] = c.a;
    pb[cur] = c.b;

    // gains (10 ms ramps); ON/OFF only gates the inputs: tails ring out
    const float st = fn / (0.01f * sr);
    const bool  on = fxOn;
    onG            = on ? fminf(1.f, onG + st) : fmaxf(0.f, onG - st);
    dryOn          = on ? fmaxf(0.f, dryOn - st) : fminf(1.f, dryOn + st);
    for(int m = 0; m < M_COUNT; m++)
    {
        const bool  a  = m == cur;
        const float te = a && kUsesEcho[m] ? 1.f : 0.f;
        const float tv = a && kUsesVerb[m] ? 1.f : 0.f;
        echoIn[m] += pn::Clamp(te - echoIn[m], -st, st);
        verbIn[m] += pn::Clamp(tv - verbIn[m], -st, st);
    }
    for(int k = 0; k < C_COUNT; k++)
        colG[k] += pn::Clamp((kColour[cur] == k ? 1.f : 0.f) - colG[k], -st, st);
    // routing amounts for this block
    const float eDirect = echoIn[M_ECHO] + echoIn[M_DUB] + echoIn[M_MULTI] + echoIn[M_ECHOVERB];
    const float vDirect = verbIn[M_ROOM] + verbIn[M_HALL] + verbIn[M_DARK];
    const float eToV    = echoIn[M_ECHOVERB];     // echoes into the reverb
    const float vToE    = verbIn[M_VERBECHO];     // the reverb into the echoes
    const float vFromIn = verbIn[M_VERBECHO];     // VERB>ECHO: input -> reverb

    echo::Setup(lastEcho);
    if((vb::cnt++ & 3) == 0)
        vb::SetParams(lastVerb);

    // colours: chorus phases, flanger drift
    float chP0[3], chInc[3];
    for(int v = 0; v < 3; v++)
    {
        chP0[v]  = col::chPh[v];
        chInc[v] = 0.3f * col::kChRate[v] * isr;
        col::chPh[v] += chInc[v] * fn;
        col::chPh[v] -= floorf(col::chPh[v]);
    }
    col::flPh += fn * isr / 16.f;
    col::flPh -= floorf(col::flPh);
    const float flD = (0.0015f + 0.0005f * FastSin01(col::flPh)) * sr;
    const float cAm = 0.2f * pn::Clamp(c.colour, 0.f, 1.f); // 0 .. 20 %
    colShow         = cAm * 5.f;

    toneC.Set(250.f * exp2f(c.tone * 6.4f), 0.707f);
    const float mix   = pn::Clamp(c.mix, 0.f, 1.f);
    const float dG    = cosf(mix * 1.5707963f);
    const float wG    = sinf(mix * 1.5707963f) * kWetBoost;
    const float level = 2.f * pn::Clamp(c.level, 0.f, 1.f);
    const float dGe   = dG + (1.f - dG) * dryOn; // OFF: full dry

    float pk = 0.f;
    for(size_t i = 0; i < n; i++)
    {
        const float x[2] = {in[0][i] * onG, in[1][i] * onG};
        // echo: the input (echo modes) + the reverb (VERB>ECHO)
        float ei[2], ey[2];
        for(int s = 0; s < 2; s++)
            ei[s] = x[s] * eDirect + vFb[s] * vToE;
        echo::Tick(ei, ey);
        // reverb: the input (reverb modes) + the echoes (ECHO>VERB)
        float vi[2], vy[2];
        for(int s = 0; s < 2; s++)
            vi[s] = x[s] * (vDirect + vFromIn) + 0.8f * ey[s] * eToV;
        vb::Tick(vi, vy);
        vFb[0] = vy[0];
        vFb[1] = vy[1];
        // both always heard: tails survive any switch
        float y[2] = {ey[0] + 1.5f * vy[0], ey[1] + 1.5f * vy[1]};
        // + the colour, mixed in by K5
        float o[C_COUNT][2];
        col::Tick(y, o, chP0, chInc, (int)i, flD);
        for(int s = 0; s < 2; s++)
        {
            float cy = 0.f;
            for(int k = 0; k < C_COUNT; k++)
                cy += colG[k] * o[k][s];
            y[s] += (cy - y[s]) * cAm;
            // wet limiter (a gain, no clipping), tone, mix, level
            const float e = fabsf(y[s]);
            wLimEnv[s]    = e > wLimEnv[s] ? e : wLimEnv[s] * wLimRel;
            const float wT = wLimEnv[s] > 0.9f ? 0.9f / wLimEnv[s] : 1.f;
            wLimG[s] += (wT - wLimG[s]) * (wT < wLimG[s] ? 0.25f : 0.002f);
            y[s] *= wLimG[s];
            y[s] = tone[s].Lp(y[s], toneC.a1, toneC.a2, toneC.a3);
            pk   = fmaxf(pk, fabsf(y[s]));
            out[s][i] = pn::Lim((in[s][i] * dGe + y[s] * wG) * level);
        }
    }
    wetShow = fmaxf(pk, wetShow * 0.97f);
    changeShow *= 0.995f;
}

// LED 0 mode colour, LED 1 wet level, LED 2 FX ON (green) / OFF (dim red),
// LED 3 colour amount (magenta) + the beat (white)
inline void Leds(LedOut& l)
{
    const float* p  = kCol[cur];
    const float  b0 = fminf(0.35f + 0.65f * changeShow + 0.5f * wetShow, 1.f);
    l.Set(0, p[0] * b0, p[1] * b0, p[2] * b0);
    const float a = fminf(wetShow * 1.5f, 1.f);
    l.Set(1, a * a, a * a * 0.45f, 0.f);
    if(fxOn)
        l.Set(2, 0.f, 0.8f, 0.f);
    else
        l.Set(2, 0.3f, 0.f, 0.f);
    const float bf = beatFlash * 0.3f;
    const float d  = 0.5f * colShow;
    l.Set(3, fminf(d + bf, 1.f), bf, fminf(d + bf, 1.f));
    beatFlash *= 0.85f;
}

} // namespace dv
