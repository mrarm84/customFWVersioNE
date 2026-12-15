// FxStackEngine3.h - FX STACK 3 (VersioBeatMidiFxStack3, 2026-12-04):
// v2 with BENDER as a DIGITAL glitch data bender (stutters, CD skips,
// wrong-speed reads, buzz loops, raw corruption; SW0 = corrupt type).
// The effects of the 9in1 builds, retuned, on K0 (Plaits style). Dual mono
// and clean: IN L -> OUT L, IN R -> OUT R, no drive / compressor / sidechain
// on the output.
//
//   K0 (+ CV 1)  BENDER  TAPE  RESO  DELAY  REVERB  CHORUS/PHASER  SLICER
//
// STACKING: when K0 picks a new effect, the one you leave is NOT cut: it
// stays in the chain for 50 ms UNDER the new one (input -> old FX -> new
// FX), then fades out of the chain in 50 ms. The new
// one fades in over 50 ms on top. Up to 4 effects can be stacked.
//
//   IN x --> [held FX] --> [held FX] --> [current FX] --+--> LEVEL --> OUT x
//                                                       +--> SPACE (K5) --^
//
// Each stage: its effect, K3 TONE on the wet, K4 DRY/WET.
//   K1 / K2 per effect (each effect remembers its own K1 / K2 after you
//   leave it, so a held effect keeps sounding like it did):
//     BENDER  DATA BENDER: TIME (clocked steps) / GLITCH (density of
//             stutters, skips, strides, buzz + corruption amount)
//     TAPE    wow speed / wobble + flutter depth;  K4 = FAT (contour + warm
//             tape saturation) instead of dry/wet: no scratch, no pitch jumps
//     RESO    pitch (semitones, 55..440 Hz) / ring length
//     DELAY   time (clocked) / feedback
//     REVERB  decay 1.2..18 s / dark .. bright
//     CHORUS  rate (slow, 0.03..0.6 Hz) / depth of chorus AND phaser
//     SLICER  step (clocked) / how many steps get rearranged
//   K3 TONE  K4 DRY/WET  K5 (+ CV 6) SPACE (reverb send under everything)
//   K6 LEVEL (x1 at noon). GATE = clock. SW1 = burst length.
// Button: a short BURST of more FX: while held (+ a short release) every
// stage goes towards full wet, K2 towards max and the SPACE send opens.
#pragma once
#include "daisy_seed.h"
#include <string.h>
#include <math.h>
#include "Panel.h"
#include "BeatTracker.h"

namespace fs
{
using namespace daisy;

static constexpr float kTwoPi = 6.2831853f;
static constexpr float kPi    = 3.14159265f;

enum Mode : int
{
    M_BENDER,
    M_TAPE,
    M_RESO,
    M_DELAY,
    M_VERB,
    M_CHORUS,
    M_SLICER,
    M_COUNT,
};

struct Controls
{
    float mode  = 0.f;  // K0 (+ CV 1)
    float k1    = 0.5f; // K1
    float k2    = 0.5f; // K2
    float tone  = 1.f;  // K3
    float mix   = 0.5f; // K4
    float space = 0.f;  // K5 (+ CV 6)
    float level = 0.5f; // K6
    int   burst = 1;    // SW1: burst release short / mid / long
    int   corrupt = 2;  // SW0: DATA BENDER corrupt DECIMATE / DROPOUT / DESTROY
    bool  gate  = false;
};

static float sr = 48000.f, isr = 1.f / 48000.f;

// ---------------------------------------------------------------- helpers
inline float FastSin01(float t) // sin(2 pi t), any t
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

struct Svf
{
    float        ic1 = 0.f, ic2 = 0.f;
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

struct Bq
{
    float b0 = 1.f, b1 = 0.f, b2 = 0.f, a1 = 0.f, a2 = 0.f;
};
struct BqS
{
    float x1 = 0.f, x2 = 0.f, y1 = 0.f, y2 = 0.f;
    float Run(const Bq& q, float x)
    {
        const float y = q.b0 * x + q.b1 * x1 + q.b2 * x2 - q.a1 * y1 - q.a2 * y2;
        x2 = x1, x1 = x, y2 = y1, y1 = y;
        return y;
    }
};
// type 0 low shelf, 1 peak, 2 high shelf (RBJ)
inline void Design(Bq& q, int type, float hz, float db, float qq)
{
    const float A  = powf(10.f, db / 40.f);
    const float w  = kTwoPi * hz * isr;
    const float cw = cosf(w), sw = sinf(w);
    float       c0, c1, c2, d0, d1, d2;
    if(type == 1)
    {
        const float al = sw / (2.f * qq);
        c0 = 1.f + al * A, c1 = -2.f * cw, c2 = 1.f - al * A;
        d0 = 1.f + al / A, d1 = -2.f * cw, d2 = 1.f - al / A;
    }
    else
    {
        const float sa = 2.f * sqrtf(A) * sw * 0.70710678f;
        const float s  = type == 0 ? 1.f : -1.f;
        c0 = A * ((A + 1.f) - s * (A - 1.f) * cw + sa);
        c1 = s * 2.f * A * ((A - 1.f) - s * (A + 1.f) * cw);
        c2 = A * ((A + 1.f) - s * (A - 1.f) * cw - sa);
        d0 = (A + 1.f) + s * (A - 1.f) * cw + sa;
        d1 = -s * 2.f * ((A - 1.f) + s * (A + 1.f) * cw);
        d2 = (A + 1.f) + s * (A - 1.f) * cw - sa;
    }
    q.b0 = c0 / d0, q.b1 = c1 / d0, q.b2 = c2 / d0;
    q.a1 = d1 / d0, q.a2 = d2 / d0;
}

static pn::Rng rng;
static uint32_t w = 0; // shared write index of every ring (per sample)

inline bool Synced() { return bt::st.source != bt::SRC_FREE; }
static const float kEchoDiv[8] = {0.25f, 0.3333f, 0.5f, 0.6667f, 0.75f, 1.f, 1.5f, 2.f};
static const float kStepDiv[8] = {0.125f, 0.16667f, 0.25f, 0.3333f, 0.5f, 0.6667f, 0.75f, 1.f};

// ========================================================= BENDER / SLICER
// Each has its own capture ring of its stage input (always written) and its
// own step clock; playback heads read the ring.
static constexpr uint32_t kCap = 1u << 19, kCapM = kCap - 1; // 10.9 s
static float DSY_SDRAM_BSS capBuf[2][2][kCap];               // [bender/slicer][side]

struct Head
{
    bool     live = true;
    bool     loop = false;
    bool     rev  = false;
    uint32_t base = 0;
    float    pos = 0.f, len = 1.f, spd = 1.f, slope = 0.f;
};
inline void HeadRead(Head& h, const float* rL, const float* rR, uint32_t now, float& L, float& R)
{
    if(h.live)
    {
        L = rL[now & kCapM];
        R = rR[now & kCapM];
        return;
    }
    const float p  = h.pos;
    float       rp = h.rev ? h.len - 1.f - p : p;
    if(rp < 0.f)
        rp = 0.f;
    L = pn::ReadAt(rL, kCapM, h.base, rp);
    R = pn::ReadAt(rR, kCapM, h.base, rp);
    if(h.loop) // 1.3 ms edge window where a repeat wraps
    {
        const float g = fminf(1.f, fminf(p, h.len - p) * (1.f / 64.f));
        L *= g;
        R *= g;
    }
    h.pos += h.spd;
    h.spd = fmaxf(0.f, h.spd + h.slope);
    if(h.loop && h.pos >= h.len)
        h.pos -= h.len;
}
struct Deck // a head plus the one it replaced, crossfaded over 2 ms
{
    Head cur, prev;
    int  xfN = 0;
    void Set(const Head& h)
    {
        prev = cur;
        cur  = h;
        xfN  = 96;
    }
    void Read(const float* rL, const float* rR, uint32_t now, float& L, float& R)
    {
        HeadRead(cur, rL, rR, now, L, R);
        if(xfN > 0)
        {
            float       pl, pr;
            const float x = (float)xfN * (1.f / 96.f);
            HeadRead(prev, rL, rR, now, pl, pr);
            L += (pl - L) * x;
            R += (pr - R) * x;
            xfN--;
        }
    }
};

struct StepClk // 8 steps a loop, clocked divisions or free 40..600 ms
{
    uint32_t at[8] = {0, 0, 0, 0, 0, 0, 0, 0}; // ring index where step k started
    int      k = 0, sn = -1, z = 4;
    uint32_t el = 0, loops = 0;
    float    len = 12000.f;
    // returns the sample index of this block's step boundary (or -1)
    int Run(float t, size_t n)
    {
        const bool  sync = Synced();
        const float div  = kStepDiv[pn::Zone(t, 8, z)];
        len = sync ? bt::st.period * div : 0.04f * powf(15.f, t) * sr;
        len = pn::Clamp(len, 512.f, (float)kCap / 10.f);
        int at0 = -1;
        for(size_t i = 0; i < n; i++)
        {
            bool edge = false;
            if(sync)
            {
                float tot = (float)(bt::st.beat % 48) + bt::st.phase + bt::st.inc * (float)i;
                if(tot >= 48.f)
                    tot -= 48.f;
                const int s = (int)(tot / div);
                if(s != sn)
                {
                    edge = true;
                    sn   = s;
                    k    = s & 7;
                }
            }
            else
            {
                sn = -1;
                if((float)el >= len)
                {
                    edge = true;
                    k    = (k + 1) & 7;
                }
            }
            if(edge && at0 < 0)
            {
                at0   = (int)i;
                el    = 0;
                at[k] = w + (uint32_t)i;
            }
            el++;
        }
        return at0;
    }
};

namespace bend
{
// DATA BENDER, digital: glitches and digital noise, hard edges on purpose.
// The step clock (K1 TIME) cuts time into steps; a step is split into
// 1..8 sub-steps (more with K2 GLITCH) and every sub-step rolls an event:
//   LIVE    the input (less and less often with GLITCH)
//   STUTTER a loop of 1/2 .. 1/64 of the step (tiny = a buzzing tone)
//   SKIP    CD skipping: jumps back to random spots every 3 .. 40 ms
//   STRIDE  reads at the wrong speed with no interpolation (x2, x3, x0.5,
//           x1.5, reversed): aliased, digital
//   BUZZ    a 32 .. 600-sample loop held: a pure digital tone
// then CORRUPT, amount = GLITCH, type = SW0:
//   DECIMATE sample rate and bits down, raw (no smoothing)
//   DROPOUT  hard gaps and "stuck sample" holds
//   DESTROY  bit errors (random bit flips) + hard clipping
enum
{
    E_LIVE,
    E_STUTTER,
    E_SKIP,
    E_STRIDE,
    E_BUZZ,
};
static StepClk clk;
static int     corrupt = 2; // 0 DECIMATE, 1 DROPOUT, 2 DESTROY
static int     ev = E_LIVE, nSub = 1, subLeft = 0;
static uint32_t base = 0;
static float    pos = 0.f, len = 1.f, spd = 1.f;
static int      skipLen = 480, skipC = 0;
static float    hold[2] = {0.f, 0.f};
static int      holdC = 0, stuckN = 0;
static int32_t  dropN = 0;
inline void     Reset()
{
    ev      = E_LIVE;
    subLeft = 0;
    dropN = stuckN = 0;
}
// a new event for the next sub-step
inline void Roll(float a, uint32_t now)
{
    const float L = clk.len / (float)nSub;
    subLeft       = (int)L;
    pos           = 0.f;
    spd           = 1.f;
    if(a < 0.02f || rng.F() > 0.15f + 0.85f * a)
    {
        ev = E_LIVE;
        return;
    }
    const float r = rng.F();
    if(r < 0.32f)
    {
        static const float kDiv[7] = {2.f, 4.f, 8.f, 16.f, 32.f, 48.f, 64.f};
        int                di      = (int)(rng.F() * (2.f + 5.f * a));
        di                         = di > 6 ? 6 : di;
        ev                         = E_STUTTER;
        len                        = fmaxf(24.f, clk.len / kDiv[di]);
        base                       = now - (uint32_t)len;
    }
    else if(r < 0.55f)
    {
        ev      = E_SKIP;
        skipLen = (int)((0.003f + 0.037f * rng.F() * (1.f - 0.6f * a)) * sr);
        skipC   = 0;
    }
    else if(r < 0.8f)
    {
        static const float kSpd[6] = {2.f, 3.f, 0.5f, 1.5f, -1.f, -2.f};
        ev                         = E_STRIDE;
        spd                        = kSpd[(int)(rng.F() * 5.99f)];
        len                        = fmaxf(256.f, L);
        base                       = now - (uint32_t)len;
        pos                        = spd < 0.f ? len - 1.f : 0.f;
    }
    else
    {
        ev   = E_BUZZ;
        len  = (float)(32 + (int)(rng.F() * rng.F() * 568.f));
        base = now - (uint32_t)len;
    }
}
inline void OnStep(float a, uint32_t now)
{
    static const int kSub[4] = {1, 2, 4, 8};
    int              si      = (int)(rng.F() * (1.f + 3.f * a));
    nSub                     = kSub[si > 3 ? 3 : si];
    Roll(a, now);
}
// nearest-sample read (no interpolation: digital)
inline void Read(const float* rL, const float* rR, uint32_t now, float a, float& L, float& R)
{
    if(subLeft-- <= 0)
        Roll(a, now);
    uint32_t idx = now;
    switch(ev)
    {
        case E_STUTTER:
        case E_BUZZ:
            idx = base + (uint32_t)pos;
            pos += 1.f;
            if(pos >= len)
                pos -= len;
            break;
        case E_SKIP:
            if(skipC-- <= 0)
            {
                skipC = skipLen;
                base  = now - (uint32_t)(skipLen + (int)(rng.F() * 2.f * clk.len));
                pos   = 0.f;
            }
            idx = base + (uint32_t)pos;
            pos += 1.f;
            break;
        case E_STRIDE:
            idx = base + (uint32_t)pos;
            pos += spd;
            if(pos >= len)
                pos -= len;
            else if(pos < 0.f)
                pos += len;
            break;
        default: break;
    }
    L = rL[idx & kCapM];
    R = rR[idx & kCapM];
}
// corruption, c = 0..1
inline void Corrupt(float* L, float* R, size_t n, float c)
{
    if(c <= 0.02f)
        return;
    switch(corrupt)
    {
        case 0: // DECIMATE
        {
            const int   hn   = 1 + (int)(c * c * 40.f);
            const float step = exp2f(-(15.f - 12.f * c)); // 16 .. 3 bits
            for(size_t i = 0; i < n; i++)
            {
                if(holdC == 0)
                {
                    hold[0] = roundf(L[i] / step) * step;
                    hold[1] = roundf(R[i] / step) * step;
                }
                if(++holdC >= hn)
                    holdC = 0;
                L[i] = hold[0];
                R[i] = hold[1];
            }
            break;
        }
        case 1: // DROPOUT: hard gaps, and stuck samples (a value held)
        {
            for(size_t i = 0; i < n; i++)
            {
                if(dropN > 0)
                {
                    dropN--;
                    L[i] = R[i] = 0.f;
                    continue;
                }
                if(stuckN > 0)
                {
                    stuckN--;
                    L[i] = hold[0];
                    R[i] = hold[1];
                    continue;
                }
                if(rng.F() < c * 25.f * isr)
                    dropN = (int)((0.002f + 0.06f * rng.F()) * sr);
                else if(rng.F() < c * 40.f * isr)
                {
                    stuckN  = (int)((0.001f + 0.03f * rng.F()) * sr);
                    hold[0] = L[i];
                    hold[1] = R[i];
                }
            }
            break;
        }
        default: // DESTROY: bit errors on a 16-bit word + hard clip
        {
            const float p   = c * c * 0.03f;
            const float drv = 1.f + 3.f * c;
            for(size_t i = 0; i < n; i++)
            {
                float* x[2] = {&L[i], &R[i]};
                for(int k = 0; k < 2; k++)
                {
                    int v = (int)(pn::Clamp(*x[k] * drv, -1.f, 1.f) * 32767.f);
                    if(rng.F() < p)
                        v ^= 1 << (4 + (int)(rng.Next() % 11u)); // a flipped bit
                    *x[k] = (float)v * (1.f / 32767.f);
                }
            }
            break;
        }
    }
}
} // namespace bend

namespace slc
{
struct Gene
{
    float dev, slice, rev, rat, ratN;
};
static Gene    gene[8];
static Deck    deck;
static StepClk clk;
inline void    Roll(int k) { gene[k] = {rng.F(), rng.F(), rng.F(), rng.F(), rng.F()}; }
inline void    Reset() { deck = Deck(); }
// per-step genes against the amount: more = more steps deviate, the same
// ones every loop; one step changes every 4 loops
inline void OnStep(int k, float a, uint32_t now)
{
    const Gene& g = gene[k];
    Head        h;
    if(g.dev < a * 0.9f)
    {
        int j = (int)(g.slice * 7.99f);
        if(j == k)
            j = (j + 3) & 7;
        h.live = false;
        h.base = clk.at[j];
        h.len  = clk.len;
        h.rev  = g.rev < a * 0.5f;
    }
    if(g.rat < a * 0.4f)
    {
        static const float kRat[3] = {2.f, 3.f, 4.f};
        if(h.live)
        {
            h.live = false;
            h.base = now;
            h.rev  = false;
        }
        h.len  = clk.len / kRat[(int)(g.ratN * 2.99f)];
        h.loop = true;
    }
    deck.Set(h);
    if(k == 0 && (++clk.loops & 3) == 0)
        Roll((int)(rng.Next() & 7));
}
} // namespace slc

// =================================================================== TAPE
// A short tape loop: slow wow + a random drift + a hint of flutter (the
// wow depth is capped so the pitch never moves more than ~20 cents), then
// a fat contour (low shelf, mid scoop, soft top) and warm saturation.
namespace tape
{
static constexpr uint32_t kM = 1024 - 1;
static float               buf[2][kM + 1];
static float               wowPh = 0.f, fl1 = 0.f, fl2 = 0.f;
static float               drT = 0.f, drA = 0.f, drB = 0.f;
static uint32_t            drN = 0;
static Bq                  qLo, qMid, qHi;
static BqS                 sLo[2], sMid[2], sHi[2];
static float               lp1[2], lp2[2], conU = -1.f;
} // namespace tape

// =================================================================== RESO
// 4 resonators per side on a fifths chord (1, 1.5, 2, 3), soft input,
// smooth limiter: rings, never pops.
namespace reso
{
static constexpr int kN = 4;
static Svf           rs[2][kN];
static SvfCoef       rc[2][kN];
static float         f = 110.f, fFor = -1.f, tFor = -1.f, gain = 1.f;
static float         inLp[2], lim[2], limG[2] = {1.f, 1.f}, limA = 0.05f, limR = 0.0005f;
inline void          Reset()
{
    for(int s = 0; s < 2; s++)
    {
        for(int k = 0; k < kN; k++)
            rs[s][k] = Svf();
        inLp[s] = lim[s] = 0.f;
        limG[s]          = 1.f;
    }
}
} // namespace reso

// ================================================================== DELAY
// One echo per side; a new time crossfades over 30 ms (no pitch glide).
namespace echo
{
static constexpr uint32_t kLen = 1u << 16, kM = kLen - 1; // 1.36 s
static float DSY_SDRAM_BSS buf[2][kLen];
static float               tCur = 12000.f, tNew = 12000.f, xf = 0.f, T = 12000.f;
static bool                fading = false;
static int                 tz     = 5;
static uint32_t            ew     = 0; // own write index
static float lp[2] = {0.f, 0.f}, hp[2] = {0.f, 0.f}, lpC = 0.5f, hpC = 0.01f, fb = 0.f;

inline void Setup(float a, float b)
{
    const int z = pn::Zone(a, 8, tz);
    if(Synced())
    {
        T = bt::st.period * kEchoDiv[z];
        while(T > 1.3f * sr)
            T *= 0.5f;
    }
    else
        T = 0.05f * exp2f(a * 4.6f) * sr;
    if(T < 64.f)
        T = 64.f;
    lpC = pn::OnePole(5000.f, sr);
    hpC = pn::OnePole(100.f, sr);
    fb  = b * 0.95f;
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
        float v = pn::ReadFrac(buf[c], kM, ew, tCur);
        if(fading)
            v += (pn::ReadFrac(buf[c], kM, ew, tNew) - v) * xf;
        lp[c] += (v - lp[c]) * lpC;
        hp[c] += (lp[c] - hp[c]) * hpC;
        y[c] = lp[c] - hp[c];
    }
    ew++;
    for(int c = 0; c < 2; c++)
        buf[c][ew & kM] = pn::LoopClip(x[c] + fb * y[c]);
}
} // namespace echo

// ================================================================= REVERB
// Two mono tanks: pre-delay, 4 diffusers, 4 lines with an allpass each,
// Hadamard, per-line damping, slow 0.37 Hz drift. Gains glide.
namespace vb
{
static constexpr int      kL = 4;
static constexpr uint32_t kLineM = 4096 - 1, kApM = 512 - 1, kPreM = 4096 - 1;
static float DSY_SDRAM_BSS line[2][kL][kLineM + 1];
static float DSY_SDRAM_BSS pre[2][kPreM + 1];
static float               ap[2][kL][kApM + 1];
static float               dif[2][kL][kApM + 1];
static const float    kLen[2][kL]  = {{1931.f, 2311.f, 2753.f, 3217.f}, {2029.f, 2399.f, 2851.f, 3307.f}};
static const uint32_t kApL[2][kL]  = {{241, 307, 383, 449}, {263, 331, 401, 467}};
static const uint32_t kDifL[2][kL] = {{142, 107, 379, 277}, {151, 113, 367, 293}};
static const float    kSgn[kL]     = {1.f, -1.f, 1.f, -1.f};
static uint32_t       t = 0;
static int            cnt = 0;
static float lp[2][kL], hp[2][kL], g[kL] = {0.f, 0.f, 0.f, 0.f};
static float lpC = 0.5f, hpC = 0.005f, preS = 1200.f, ph = 0.f;

inline void SetParams(float a, float b)
{
    const float t60 = 1.2f * powf(15.f, a);        // 1.2 .. 18 s
    const float hi  = 1500.f * powf(6.5f, b);      // 1.5 .. 9.8 kHz
    for(int i = 0; i < kL; i++)
    {
        const float gT = expf(-6.9078f * (kLen[0][i] + (float)kApL[0][i]) / (t60 * sr));
        g[i] += (gT - g[i]) * 0.1f;
    }
    lpC += (pn::OnePole(hi, sr) - lpC) * 0.1f;
}

inline void Tick(const float* x, float* y)
{
    t++;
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
            float*      bb = dif[c][k];
            const float z  = bb[(t - kDifL[c][k]) & kApM];
            const float u  = v + 0.7f * z;
            bb[t & kApM]   = u;
            v              = z - 0.7f * u;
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
            const float u  = f + 0.5f * z;
            ab[t & kApM]   = pn::LoopClip(u);
            line[c][i][t & kLineM] = z - 0.5f * u;
        }
    }
}
} // namespace vb

// ========================================================== CHORUS/PHASER
// 3-voice chorus (slow, detune in cents kept across the rate) into a
// 6-stage phaser driven by a second, slower LFO; one depth knob for both.
namespace cho
{
static constexpr uint32_t kM = 2048 - 1;
static float               buf[2][kM + 1];
static const float         kBase[3] = {0.011f, 0.0145f, 0.018f};
static const float         kRate[3] = {1.f, 0.83f, 1.21f};
static float               ph[3]    = {0.f, 0.33f, 0.67f};
static float               pph = 0.f;
static float               apZ[2][6], fbZ[2];
} // namespace cho

// ================================================================== SPACE
// A plain 4-line FDN per side (fixed 3.5 s, dark) fed by K5 from the end
// of the stack.
namespace sp
{
static constexpr uint32_t kDl = 4096, kDm = kDl - 1, kAp = 512, kAm = kAp - 1;
static float DSY_SDRAM_BSS fdn[2][4][kDl];
static float               apb[2][2][kAp];
static const int kLen[2][4] = {{1559, 1907, 2341, 2851}, {1621, 1979, 2417, 2939}};
static const int kApL[2][2] = {{147, 431}, {163, 467}};
static float     fl[2][4], g[2][4], damp = 0.5f;
static uint32_t  t = 0;
} // namespace sp

// ================================================================ state
static float pa[M_COUNT], pb[M_COUNT]; // each effect's own K1 / K2
static Svf   toneS[M_COUNT][2];
static SvfCoef toneC;

struct Slot
{
    int     m;
    float   g, g0, tg; // gain now, at block start, target
    int32_t hold;      // samples left while held under the top
};
static constexpr int kSlots = 4;
static Slot          chain[kSlots];
static int           nCh = 0, zone = 0, pend = 0;
static uint32_t      settle = 0;

static volatile bool  button = false;
static float          burst  = 0.f;
static volatile float showWet = 0.f, showBurst = 0.f, changeShow = 0.f;
static volatile int   showTop = 0, showBot = -1;
static volatile float showBotG = 0.f;
static float          bph = 0.f;
static volatile float beatFlash = 0.f;

// ============================================================ stage DSP
// in -> out for one effect; idle = not in the stack (rings still written,
// delay / reverb / reso get silence and ring out)
inline void Stage(int m, const float* iL, const float* iR, float* oL, float* oR, size_t n,
                  float k1, float k2, float mix, bool idle)
{
    const float fn = (float)n;
    if(idle && (m == M_TAPE || m == M_CHORUS || m == M_RESO))
    {
        if(m == M_RESO)
            return;
        float* b0 = m == M_TAPE ? tape::buf[0] : cho::buf[0];
        float* b1 = m == M_TAPE ? tape::buf[1] : cho::buf[1];
        const uint32_t mk = m == M_TAPE ? tape::kM : cho::kM;
        for(size_t i = 0; i < n; i++)
        {
            b0[(w + (uint32_t)i) & mk] = iL[i];
            b1[(w + (uint32_t)i) & mk] = iR[i];
        }
        return;
    }
    float       wL[64], wR[64]; // the wet
    bool        replace = true; // wet is a whole new signal (linear mix)
    float       boost   = 1.f;
    switch(m)
    {
        case M_BENDER:
        case M_SLICER:
        {
            const int   s  = m == M_BENDER ? 0 : 1;
            float*      rL = capBuf[s][0];
            float*      rR = capBuf[s][1];
            for(size_t i = 0; i < n; i++)
            {
                rL[(w + (uint32_t)i) & kCapM] = iL[i];
                rR[(w + (uint32_t)i) & kCapM] = iR[i];
            }
            if(s == 0)
            {
                const int at = bend::clk.Run(k1, n);
                if(at >= 0)
                    bend::OnStep(k2, w + (uint32_t)at);
                for(size_t i = 0; i < n; i++)
                    bend::Read(rL, rR, w + (uint32_t)i, k2, wL[i], wR[i]);
                if(!idle)
                    bend::Corrupt(wL, wR, n, k2);
            }
            else
            {
                const int at = slc::clk.Run(k1, n);
                if(at >= 0)
                    slc::OnStep(slc::clk.k, k2, w + (uint32_t)at);
                for(size_t i = 0; i < n; i++)
                    slc::deck.Read(rL, rR, w + (uint32_t)i, wL[i], wR[i]);
            }
            break;
        }
        case M_TAPE:
        {
            using namespace tape;
            const float u     = mix; // FAT
            const float rate  = 0.1f * powf(15.f, k1);
            const float d     = k2 * sqrtf(k2);
            const float wowA  = d * fminf(0.003f, 0.012f / (kTwoPi * rate)) * sr;
            const float driA  = d * 0.0008f * sr;
            const float fluA  = d * 0.00012f * sr;
            // drift: a new random target every ~0.7 s, two slow glides
            if(drN <= (uint32_t)n)
            {
                drT = rng.B();
                drN = (uint32_t)((0.5f + 0.4f * rng.F()) * sr);
            }
            else
                drN -= (uint32_t)n;
            const float dc = pn::OnePole(0.6f, sr / fn);
            drA += (drT - drA) * dc;
            drB += (drA - drB) * dc;
            if(fabsf(u - conU) > 0.003f)
            {
                conU = u;
                Design(qLo, 0, 110.f, 7.f * u, 0.7f);
                Design(qMid, 1, 900.f, -3.f * u, 0.7f);
                Design(qHi, 2, 6000.f, -4.f * u, 0.7f);
            }
            const float lc   = pn::OnePole(18000.f * powf(0.45f, u), sr);
            const float drv  = 1.f + 1.6f * u;
            const float trim = 1.f / (1.f + 0.35f * u);
            const float wInc = rate * isr, f1 = 5.3f * isr, f2 = 8.9f * isr;
            for(size_t i = 0; i < n; i++)
            {
                wowPh += wInc;
                wowPh -= floorf(wowPh);
                fl1 += f1;
                fl1 -= floorf(fl1);
                fl2 += f2;
                fl2 -= floorf(fl2);
                const float fl = 0.6f * FastSin01(fl1) + 0.4f * FastSin01(fl2);
                const float mo = driA * (1.f + drB) + fluA * (1.f + fl);
                const uint32_t wi = w + (uint32_t)i;
                buf[0][wi & kM]   = iL[i];
                buf[1][wi & kM]   = iR[i];
                const float d0 = 2.f + mo + wowA * (1.f + FastSin01(wowPh));
                const float d1 = 2.f + mo + wowA * (1.f + FastSin01(wowPh + 0.04f));
                float       v[2] = {pn::ReadFrac(buf[0], kM, wi, d0), pn::ReadFrac(buf[1], kM, wi, d1)};
                for(int c = 0; c < 2; c++)
                {
                    float y = sHi[c].Run(qHi, sMid[c].Run(qMid, sLo[c].Run(qLo, v[c])));
                    y += (tanhf(drv * y) / drv - y) * u; // warm, rounds the peaks
                    lp1[c] += (y - lp1[c]) * lc;
                    lp2[c] += (lp1[c] - lp2[c]) * lc;
                    v[c] = lp2[c] * trim;
                }
                wL[i] = v[0];
                wR[i] = v[1];
            }
            mix = 1.f; // K4 was FAT: the tape is the whole sound
            break;
        }
        case M_RESO:
        {
            using namespace reso;
            const float st  = roundf(k1 * 36.f);
            const float tgt = 55.f * exp2f(st * (1.f / 12.f));
            f += (tgt - f) * pn::OnePole(10.f, sr / fn); // ~15 ms glide
            const float t60 = 0.15f * powf(25.f, k2);
            if(fabsf(f - fFor) > 0.02f || fabsf(t60 - tFor) > 0.01f * tFor)
            {
                fFor                             = f;
                tFor                             = t60;
                static const float kRatio[2][kN] = {{1.f, 1.5f, 2.f, 3.f}, {1.003f, 1.498f, 2.004f, 2.995f}};
                float              q0            = 1.f;
                for(int s = 0; s < 2; s++)
                    for(int k = 0; k < kN; k++)
                    {
                        const float fk = f * kRatio[s][k];
                        const float q  = fmaxf(2.f, kPi * fk * t60 / 6.9f);
                        rc[s][k].Set(fk, q);
                        if(k == 0)
                            q0 = q;
                    }
                gain = 0.35f * sqrtf(q0);
            }
            const float ic = pn::OnePole(2500.f, sr);
            const float* in[2] = {iL, iR};
            float*       o[2]  = {wL, wR};
            for(int s = 0; s < 2; s++)
                for(size_t i = 0; i < n; i++)
                {
                    inLp[s] += ((idle ? 0.f : in[s][i]) - inLp[s]) * ic;
                    float a = 0.f;
                    for(int k = 0; k < kN; k++)
                        a += rs[s][k].Bp(inLp[s], rc[s][k].a1, rc[s][k].a2, rc[s][k].a3) * rc[s][k].k
                             * (k ? 0.6f : 1.f);
                    a *= gain;
                    const float pk = fabsf(a);
                    lim[s] += (pk - lim[s]) * (pk > lim[s] ? limA : limR);
                    const float tg = lim[s] > 0.8f ? 0.8f / lim[s] : 1.f;
                    limG[s] += (tg - limG[s]) * (tg < limG[s] ? 0.2f : 0.002f);
                    o[s][i] = a * limG[s];
                }
            replace = false;
            break;
        }
        case M_DELAY:
        {
            echo::Setup(k1, k2);
            for(size_t i = 0; i < n; i++)
            {
                const float x[2] = {idle ? 0.f : iL[i], idle ? 0.f : iR[i]};
                float       y[2];
                echo::Tick(x, y);
                wL[i] = y[0];
                wR[i] = y[1];
            }
            replace = false;
            boost   = 1.2f;
            break;
        }
        case M_VERB:
        {
            if((vb::cnt++ & 3) == 0)
                vb::SetParams(k1, k2);
            for(size_t i = 0; i < n; i++)
            {
                const float x[2] = {idle ? 0.f : iL[i], idle ? 0.f : iR[i]};
                float       y[2];
                vb::Tick(x, y);
                wL[i] = y[0];
                wR[i] = y[1];
            }
            replace = false;
            boost   = 1.5f;
            break;
        }
        case M_CHORUS:
        {
            using namespace cho;
            const float rate = 0.03f * powf(20.f, k1);
            const float r    = exp2f((3.f + 22.f * k2) / 1200.f) - 1.f;
            float       dep[3], p0[3], inc[3];
            for(int v = 0; v < 3; v++)
            {
                const float rv = rate * kRate[v];
                dep[v]         = fminf(r / (kTwoPi * rv) * sr, 0.007f * sr);
                p0[v]          = ph[v];
                inc[v]         = rv * isr;
                ph[v] += inc[v] * fn;
                ph[v] -= floorf(ph[v]);
            }
            // phaser: 250 Hz .. up to 6 octaves above, per block per side
            pph += 0.71f * rate * isr * fn;
            pph -= floorf(pph);
            const float span = 1.5f + 2.5f * k2;
            const float pfb  = 0.2f + 0.45f * k2;
            float       pa_[2];
            for(int s = 0; s < 2; s++)
            {
                const float lfo = FastSin01(pph + (s ? 0.5f : 0.f));
                const float fc  = 250.f * exp2f(span * (0.5f + 0.5f * lfo));
                const float tn  = tanf(kPi * fminf(fc, 0.4f * sr) * isr);
                pa_[s]          = (tn - 1.f) / (tn + 1.f);
            }
            for(size_t i = 0; i < n; i++)
            {
                const uint32_t wi = w + (uint32_t)i;
                float          sw[3];
                for(int v = 0; v < 3; v++)
                    sw[v] = FastSin01(p0[v] + inc[v] * (float)(i + 1));
                const float in[2] = {iL[i], iR[i]};
                float       o[2];
                for(int s = 0; s < 2; s++)
                {
                    buf[s][wi & kM] = in[s];
                    float acc       = 0.f;
                    for(int v = 0; v < 3; v++)
                        acc += pn::ReadFrac(buf[s], kM, wi, kBase[v] * sr + dep[v] * (s ? -sw[v] : sw[v]));
                    const float ch = acc * (1.f / 3.f);
                    float       x  = ch + pfb * fbZ[s];
                    for(int k = 0; k < 6; k++)
                    {
                        const float y = pa_[s] * x + apZ[s][k];
                        apZ[s][k]     = x - pa_[s] * y;
                        x             = y;
                    }
                    fbZ[s] = fabsf(x) < 1e-9f ? 0.f : pn::LoopClip(x);
                    o[s]   = 0.5f * (ch + x);
                }
                wL[i] = o[0];
                wR[i] = o[1];
            }
            break;
        }
        default:
            for(size_t i = 0; i < n; i++)
                wL[i] = iL[i], wR[i] = iR[i];
            break;
    }
    if(idle)
        return;

    // wet tone (K3) and dry / wet (K4)
    Svf*        ts = toneS[m];
    const float mx = pn::Clamp(mix, 0.f, 1.f);
    float       dG, wG;
    if(replace)
        dG = 1.f - mx, wG = mx;
    else
        dG = cosf(mx * 1.5707963f), wG = sinf(mx * 1.5707963f) * boost;
    for(size_t i = 0; i < n; i++)
    {
        const float l = ts[0].Lp(wL[i], toneC.a1, toneC.a2, toneC.a3);
        const float r = ts[1].Lp(wR[i], toneC.a1, toneC.a2, toneC.a3);
        oL[i]         = iL[i] * dG + l * wG;
        oR[i]         = iR[i] * dG + r * wG;
    }
}

// a mode joins the top of the stack: start clean where it matters
inline void Join(int m)
{
    switch(m)
    {
        case M_BENDER: bend::Reset(); break;
        case M_SLICER: slc::Reset(); break;
        case M_RESO: reso::Reset(); break;
        default: break;
    }
    for(int s = 0; s < 2; s++)
        toneS[m][s] = Svf();
    chain[nCh++] = {m, 0.f, 0.f, 1.f, 0x7FFFFFFF};
    changeShow   = 1.f;
}

inline int Find(int m)
{
    for(int i = 0; i < nCh; i++)
        if(chain[i].m == m)
            return i;
    return -1;
}

// ============================================================== setup
inline void Init(float s)
{
    sr  = s;
    isr = 1.f / s;
    memset(capBuf, 0, sizeof(capBuf));
    memset(tape::buf, 0, sizeof(tape::buf));
    memset(echo::buf, 0, sizeof(echo::buf));
    memset(vb::line, 0, sizeof(vb::line));
    memset(vb::pre, 0, sizeof(vb::pre));
    memset(vb::ap, 0, sizeof(vb::ap));
    memset(vb::dif, 0, sizeof(vb::dif));
    memset(cho::buf, 0, sizeof(cho::buf));
    memset(sp::fdn, 0, sizeof(sp::fdn));
    memset(sp::apb, 0, sizeof(sp::apb));
    vb::hpC  = pn::OnePole(40.f, sr);
    vb::preS = 0.025f * sr;
    reso::limA = 1.f - expf(-1.f / (0.0005f * sr));
    reso::limR = 1.f - expf(-1.f / (0.15f * sr));
    for(int c = 0; c < 2; c++)
        for(int i = 0; i < 4; i++)
            sp::g[c][i] = powf(10.f, -3.f * (float)sp::kLen[c][i] / (sr * 3.5f));
    sp::damp = pn::OnePole(4500.f, sr);
    rng.s    = 0x5EED1234u;
    for(int k = 0; k < 8; k++)
        slc::Roll(k);
    for(int m = 0; m < M_COUNT; m++)
        pa[m] = pb[m] = 0.5f;
}

inline void Start(const Controls& c)
{
    zone = (int)pn::Clamp(c.mode * (float)M_COUNT, 0.f, (float)(M_COUNT - 1));
    pend = zone;
    nCh  = 0;
    Join(zone);
    chain[0].g = chain[0].g0 = 1.f;
}

// ============================================================== process
static float bL[64], bR[64], yL[64], yR[64];

inline void Process(const Controls& c, AudioHandle::InputBuffer in, AudioHandle::OutputBuffer out, size_t size)
{
    const size_t n  = size > 64 ? 64 : size;
    const float  fn = (float)n;

    // beat (LED)
    {
        const float nb = Synced() ? bt::Pos(0, 1) : bph + fn / (0.5f * sr);
        if(nb >= 1.f || nb < bph - 0.5f)
            beatFlash = Synced() ? 1.f : 0.3f;
        bph = nb - floorf(nb);
    }

    // burst: 15 ms up, held while pressed, then a short release (SW1)
    {
        static const float kRel[3] = {0.12f, 0.35f, 0.9f};
        if(button)
            burst = fminf(1.f, burst + fn / (0.015f * sr));
        else
            burst *= expf(-fn / (kRel[c.burst < 0 ? 0 : (c.burst > 2 ? 2 : c.burst)] * sr));
        showBurst = burst;
    }

    // ---- K0: the stack
    {
        const int z = pn::Zone(c.mode, M_COUNT, zone);
        if(z != pend)
            pend = z, settle = 0;
        else if(settle < 0x10000000u)
            settle += (uint32_t)n;
        const int top = chain[nCh - 1].m;
        if(settle >= (uint32_t)(0.04f * sr) && pend != top)
        {
            const int j = Find(pend);
            if(j >= 0)
                chain[j].tg = 0.f; // still held below: it leaves first, then comes back on top
            else if(nCh < kSlots)
            {
                chain[nCh - 1].hold = (int32_t)(0.05f * sr); // 50 ms under the new one
                Join(pend);
            }
        }
        // gains: 50 ms ramps; held ones count down, then leave
        const float st = fn / (0.05f * sr);
        for(int i = 0; i < nCh; i++)
        {
            Slot& s = chain[i];
            s.g0    = s.g;
            if(i < nCh - 1 && s.tg > 0.f)
            {
                s.hold -= (int32_t)n;
                if(s.hold <= 0)
                    s.tg = 0.f;
            }
            s.g += pn::Clamp(s.tg - s.g, -st, st);
        }
    }

    // the current effect follows the knobs; held ones keep their last K1 / K2
    bend::corrupt = c.corrupt < 0 ? 0 : (c.corrupt > 2 ? 2 : c.corrupt);
    const int top = chain[nCh - 1].m;
    pa[top]       = c.k1;
    pb[top]       = c.k2;
    toneC.Set(250.f * exp2f(c.tone * 6.4f), 0.707f);
    const float mix = c.mix + (1.f - c.mix) * burst;

    // ---- run the stack, bottom to top
    for(size_t i = 0; i < n; i++)
        bL[i] = in[0][i], bR[i] = in[1][i];
    bool ran[M_COUNT] = {false, false, false, false, false, false, false};
    for(int k = 0; k < nCh; k++)
    {
        const Slot& s = chain[k];
        ran[s.m]      = true;
        const float k2 = pb[s.m] + (1.f - pb[s.m]) * 0.8f * burst;
        Stage(s.m, bL, bR, yL, yR, n, pa[s.m], k2, mix, false);
        for(size_t i = 0; i < n; i++)
        {
            const float g = s.g0 + (s.g - s.g0) * (float)(i + 1) / fn;
            bL[i] += (yL[i] - bL[i]) * g;
            bR[i] += (yR[i] - bR[i]) * g;
        }
    }
    // the rest keep their rings fresh and their tails ringing out
    for(int m = 0; m < M_COUNT; m++)
        if(!ran[m])
            Stage(m, in[0], in[1], yL, yR, n, pa[m], pb[m], 0.f, true);
    // drop the ones that have faded out of the stack
    {
        int j = 0;
        for(int k = 0; k < nCh; k++)
            if(!(chain[k].tg <= 0.f && chain[k].g <= 0.f))
                chain[j++] = chain[k];
        nCh = j;
    }

    // ---- SPACE + LEVEL
    const float send  = fminf(1.f, c.space + 0.6f * burst);
    const float level = 2.f * pn::Clamp(c.level, 0.f, 1.f);
    float       pk    = 0.f;
    for(size_t i = 0; i < n; i++)
    {
        const float x[2] = {bL[i], bR[i]};
        for(int s = 0; s < 2; s++)
        {
            float d[4];
            for(int k = 0; k < 4; k++)
                d[k] = sp::fdn[s][k][(sp::t - (uint32_t)sp::kLen[s][k]) & sp::kDm];
            // input: 2 allpasses
            float v = x[s] * send * 0.5f;
            for(int a = 0; a < 2; a++)
            {
                float*      ab = sp::apb[s][a];
                const float z  = ab[(sp::t - (uint32_t)sp::kApL[s][a]) & sp::kAm];
                const float u  = v + 0.6f * z;
                ab[sp::t & sp::kAm] = u;
                v                   = z - 0.6f * u;
            }
            const float a0 = d[0] + d[1], b0 = d[0] - d[1], c0 = d[2] + d[3], e0 = d[2] - d[3];
            const float h[4] = {0.5f * (a0 + c0), 0.5f * (b0 + e0), 0.5f * (a0 - c0), 0.5f * (b0 - e0)};
            static const float kS[4] = {1.f, -1.f, 1.f, -1.f};
            for(int k = 0; k < 4; k++)
            {
                sp::fl[s][k] += sp::damp * (h[k] - sp::fl[s][k]);
                const float u = v * kS[k] + sp::g[s][k] * sp::fl[s][k];
                sp::fdn[s][k][sp::t & sp::kDm] = fabsf(u) < 1e-9f ? 0.f : u;
            }
            const float rv = 0.7f * (d[0] - d[1] + d[2] - d[3]);
            const float o  = (x[s] + rv) * level;
            pk             = fmaxf(pk, fabsf(o));
            out[s][i]      = fabsf(o) < 2e-6f ? 0.f : pn::Lim(o);
        }
        sp::t++;
    }
    w += (uint32_t)n;

    // read-out
    showWet = fmaxf(pk, showWet * 0.97f);
    showTop = chain[nCh - 1].m;
    int   bm = -1;
    float bg = 0.f;
    for(int k = 0; k < nCh - 1; k++)
        if(chain[k].g > bg)
            bg = chain[k].g, bm = chain[k].m;
    showBot  = bm;
    showBotG = bg;
    changeShow *= 0.995f;
}

// ================================================================= LEDs
static const float kCol[M_COUNT][3] = {
    {1.0f, 0.0f, 0.4f}, // BENDER  pink
    {1.0f, 0.5f, 0.1f}, // TAPE    warm orange
    {1.0f, 0.9f, 0.0f}, // RESO    yellow
    {0.0f, 0.6f, 1.0f}, // DELAY   sky
    {0.0f, 0.0f, 1.0f}, // REVERB  blue
    {0.0f, 1.0f, 0.6f}, // CHORUS  teal
    {1.0f, 1.0f, 1.0f}, // SLICER  white
};

// LED 0 current effect, LED 1 the effect held under it (fades with it),
// LED 2 burst (white) + beat, LED 3 output level (amber)
inline void Leds(LedOut& l)
{
    const float* p  = kCol[showTop];
    const float  b0 = fminf(0.4f + 0.6f * changeShow, 1.f);
    l.Set(0, p[0] * b0, p[1] * b0, p[2] * b0);
    if(showBot >= 0)
    {
        const float* q = kCol[showBot];
        const float  b = 0.5f * showBotG;
        l.Set(1, q[0] * b, q[1] * b, q[2] * b);
    }
    else
        l.Set(1, 0.f, 0.f, 0.f);
    const float bu = showBurst, bf = 0.25f * beatFlash;
    l.Set(2, fminf(bu + bf, 1.f), fminf(bu + bf, 1.f), fminf(bu + bf, 1.f));
    beatFlash *= 0.85f;
    const float a = fminf(showWet * 1.2f, 1.f);
    l.Set(3, a * a, a * a * 0.45f, 0.f);
}

} // namespace fs
