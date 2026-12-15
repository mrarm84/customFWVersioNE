// HeatBurstColours.h - the first 7 colours of VersioBeatMidiEnvFx9in1
// (common/EnvFxEngine.h): SAT CONTOUR COMP GRIT DUB TAPE REVERSE, ported for
// HeatBurst2 (namespace nx). Changes against the 9in1:
//  - dual mono: DUB is no longer ping-pong (no L+R sum), COMP has its own
//    detector per side, so IN L only reaches OUT L and IN R only OUT R
//  - no beat tracker: TIME is free running and fixed per mode by the caller
//  - smaller rings (the times are fixed and short)
// a = AMOUNT (0 = clean in every colour), t = TIME, as in the 9in1.
#pragma once
#include "daisy_seed.h"
#include <string.h>
#include <math.h>
#include "Panel.h"

namespace nx
{
using namespace daisy;

enum Colour : int
{
    C_SAT,
    C_CONTOUR,
    C_COMP,
    C_GRIT,
    C_DUB,
    C_TAPE,
    C_REVERSE,
    C_COUNT,
};

static float sr = 48000.f, isr = 1.f / 48000.f;

inline float FSin(float ph) // sin(2 pi ph), ph 0..1
{
    const float u = 2.f * ph - 1.f;
    float       y = 4.f * u * (1.f - fabsf(u));
    y             = 0.775f * y + 0.225f * y * fabsf(y);
    return -y;
}

static pn::Rng rng;

// capture ring (REVERSE), written every block with the input
static constexpr uint32_t kCap = 1u << 17, kCapM = kCap - 1; // 2.7 s
static float DSY_SDRAM_BSS cap[2][kCap];
static uint32_t            capW = 0;

// echo rings (DUB, TAPE)
static constexpr uint32_t kEcho = 1u << 16, kEchoM = kEcho - 1; // 1.36 s
static float DSY_SDRAM_BSS dub[2][kEcho];
static float DSY_SDRAM_BSS tap[2][kEcho];
static constexpr uint32_t  kWar = 4096, kWarM = kWar - 1;
static float DSY_SDRAM_BSS war[2][kWar];
static uint32_t            echoW = 0;

inline float FreeTime(float t, float lo, float hi) { return lo * powf(hi / lo, t) * sr; }

// ------------------------------------------------------------ state ---
static float satDcX[2], satDcY[2], satLp1[2], satLp2[2];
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
static Bq    cqLo, cqMid, cqHi;
static BqS   csLo[2], csMid[2], csHi[2];
static float conA = -1.f, conT = -1.f;
static float compEnv[2];
static float gritS[2];
static int   gritN = 0;
static float dubD = 12000.f, dubHp[2], dubLp[2];
static float tapD = 12000.f, tapLp[2], wowPh = 0.f, flPh = 0.f;
static float dropG = 1.f, dropT = 1.f;
static int   dropN = 0;
static float revPh[2], revT[2];

inline void Reset(int c, float t)
{
    switch(c)
    {
        case C_SAT:
            for(int s = 0; s < 2; s++)
                satDcX[s] = satDcY[s] = satLp1[s] = satLp2[s] = 0.f;
            break;
        case C_CONTOUR:
            for(int s = 0; s < 2; s++)
                csLo[s] = csMid[s] = csHi[s] = BqS();
            break;
        case C_COMP: compEnv[0] = compEnv[1] = 0.f; break;
        case C_GRIT:
            gritS[0] = gritS[1] = 0.f;
            gritN               = 0;
            break;
        case C_DUB:
            dubHp[0] = dubHp[1] = dubLp[0] = dubLp[1] = 0.f;
            dubD = pn::Clamp(FreeTime(t, 0.04f, 1.2f), 64.f, (float)kEcho - 4096.f);
            break;
        case C_TAPE:
            tapLp[0] = tapLp[1] = 0.f;
            tapD = pn::Clamp(FreeTime(t, 0.04f, 1.2f), 64.f, (float)kEcho - 4096.f);
            dropG = dropT = 1.f;
            dropN         = 0;
            break;
        case C_REVERSE:
            revT[0]  = revT[1] = pn::Clamp(FreeTime(t, 0.08f, 1.5f), 256.f, (float)kCap / 2.f - 4096.f);
            revPh[0] = 0.f;
            revPh[1] = 0.5f * revT[0];
            break;
        default: break;
    }
}

inline void Init(float s)
{
    sr  = s;
    isr = 1.f / s;
    memset(cap, 0, sizeof(cap));
    memset(dub, 0, sizeof(dub));
    memset(tap, 0, sizeof(tap));
    memset(war, 0, sizeof(war));
    rng.s = 0x5EED1234u;
    for(int c = 0; c < C_COUNT; c++)
        Reset(c, 0.5f);
}

// once per block, before the colours
inline void Capture(const float* xL, const float* xR, size_t n)
{
    for(size_t i = 0; i < n; i++)
    {
        const uint32_t w = (capW + (uint32_t)i) & kCapM;
        cap[0][w]        = xL[i];
        cap[1][w]        = xR[i];
    }
}

// an echo ring whose colour is off: written with the input only, so it is
// full of fresh audio when the colour starts
inline void Feed(int c, const float* xL, const float* xR, size_t n)
{
    for(size_t i = 0; i < n; i++)
    {
        const uint32_t w = (echoW + (uint32_t)i) & kEchoM;
        if(c == C_DUB)
            dub[0][w] = xL[i], dub[1][w] = xR[i];
        else
        {
            tap[0][w]        = xL[i];
            tap[1][w]        = xR[i];
            const uint32_t v = (echoW + (uint32_t)i) & kWarM;
            war[0][v]        = xL[i];
            war[1][v]        = xR[i];
        }
    }
}

// once per block, after the colours
inline void Advance(size_t n)
{
    capW += (uint32_t)n;
    echoW += (uint32_t)n;
}

inline void Run(int c, const float* xL, const float* xR, float* yL, float* yR, size_t n, float t,
                float a)
{
    const float* x[2] = {xL, xR};
    float*       y[2] = {yL, yR};
    switch(c)
    {
        case C_SAT:
        {
            const float drive = 1.f + 11.f * a * a, tb = 0.25f;
            const float th = tanhf(tb);
            const float tN = 1.f / (drive * (1.f - th * th));
            const float fc = powf(20000.f, 1.f - a) * powf(800.f * powf(25.f, t), a);
            const float cc = pn::OnePole(fminf(fc, 0.45f * sr), sr);
            const float trim = 1.f / (1.f + 0.6f * a);
            const float mixA = fminf(1.f, 5.f * a);
            for(int s = 0; s < 2; s++)
                for(size_t i = 0; i < n; i++)
                {
                    const float v = (tanhf(drive * x[s][i] + tb) - th) * tN;
                    const float o = v - satDcX[s] + 0.999f * satDcY[s];
                    satDcX[s] = v, satDcY[s] = o;
                    satLp1[s] += cc * (o - satLp1[s]);
                    satLp2[s] += cc * (satLp1[s] - satLp2[s]);
                    y[s][i] = x[s][i] + (satLp2[s] * trim - x[s][i]) * mixA;
                }
            break;
        }
        case C_CONTOUR:
        {
            if(fabsf(a - conA) > 0.003f || fabsf(t - conT) > 0.003f)
            {
                conA = a, conT = t;
                auto design = [](Bq& q, int type, float hz, float db, float qq) {
                    const float A  = powf(10.f, db / 40.f);
                    const float w  = 6.2831853f * hz * isr;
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
                        const float sg = type == 0 ? 1.f : -1.f;
                        c0 = A * ((A + 1.f) - sg * (A - 1.f) * cw + sa);
                        c1 = sg * 2.f * A * ((A - 1.f) - sg * (A + 1.f) * cw);
                        c2 = A * ((A + 1.f) - sg * (A - 1.f) * cw - sa);
                        d0 = (A + 1.f) + sg * (A - 1.f) * cw + sa;
                        d1 = -sg * 2.f * ((A - 1.f) + sg * (A + 1.f) * cw);
                        d2 = (A + 1.f) + sg * (A - 1.f) * cw - sa;
                    }
                    q.b0 = c0 / d0, q.b1 = c1 / d0, q.b2 = c2 / d0;
                    q.a1 = d1 / d0, q.a2 = d2 / d0;
                };
                design(cqLo, 0, 110.f, 8.f * a, 0.7f);
                design(cqMid, 1, 300.f * powf(10.f, t), -8.f * a, 0.8f);
                design(cqHi, 2, 5000.f, 6.f * a, 0.7f);
            }
            const float trim = 1.f / (1.f + 0.6f * a);
            for(int s = 0; s < 2; s++)
                for(size_t i = 0; i < n; i++)
                    y[s][i] = csHi[s].Run(cqHi, csMid[s].Run(cqMid, csLo[s].Run(cqLo, x[s][i])))
                              * trim;
            break;
        }
        case C_COMP:
        {
            const float thr   = -30.f * a;
            const float slope = 0.75f;
            const float make  = powf(10.f, -thr * slope * 0.55f / 20.f);
            const float cA    = 1.f - expf(-1.f / (0.003f * sr));
            const float cR    = 1.f - expf(-1.f / (0.04f * powf(25.f, t) * sr));
            for(int s = 0; s < 2; s++) // own detector per side
                for(size_t i = 0; i < n; i++)
                {
                    const float v = fabsf(x[s][i]);
                    compEnv[s] += (v > compEnv[s] ? cA : cR) * (v - compEnv[s]);
                    float g = make;
                    if(compEnv[s] > 1e-6f)
                    {
                        const float over = 6.0206f * log2f(compEnv[s]) - thr;
                        if(over > 0.f)
                            g *= exp2f(-over * slope * 0.16609640f);
                    }
                    y[s][i] = x[s][i] * g;
                }
            break;
        }
        case C_GRIT:
        {
            const float step = exp2f(-(15.f - 11.f * a));
            const int   hold = 1 + (int)(t * t * 23.f * a + 0.5f);
            for(size_t i = 0; i < n; i++)
            {
                if(gritN == 0)
                {
                    gritS[0] = roundf(xL[i] / step) * step;
                    gritS[1] = roundf(xR[i] / step) * step;
                }
                if(++gritN >= hold)
                    gritN = 0;
                yL[i] = gritS[0];
                yR[i] = gritS[1];
            }
            break;
        }
        case C_DUB:
        {
            // echo per side (not ping-pong: L stays L), dark, saturated loop
            const float dT  = pn::Clamp(FreeTime(t, 0.04f, 1.2f), 64.f, (float)kEcho - 4096.f);
            const float gl  = pn::OnePole(0.6f, sr);
            const float fb  = 0.3f + 0.6f * a;
            const float hp  = pn::OnePole(110.f, sr);
            const float lp  = pn::OnePole(2600.f - 1200.f * a, sr);
            const float wet = fminf(1.f, 2.f * a) * 0.75f;
            const float trim = 1.f / (1.f + 0.4f * wet);
            for(size_t i = 0; i < n; i++)
            {
                dubD += gl * (dT - dubD);
                const uint32_t w = echoW + (uint32_t)i;
                for(int s = 0; s < 2; s++)
                {
                    const float r = pn::ReadFrac(dub[s], kEchoM, w, dubD);
                    dubHp[s] += hp * (r - dubHp[s]);
                    dubLp[s] += lp * (r - dubHp[s] - dubLp[s]);
                    float f = tanhf(dubLp[s] * fb);
                    if(fabsf(f) < 1e-9f)
                        f = 0.f;
                    dub[s][w & kEchoM] = x[s][i] + f;
                    y[s][i]            = (x[s][i] + wet * r) * trim;
                }
            }
            break;
        }
        case C_TAPE:
        {
            const float dT   = pn::Clamp(FreeTime(t, 0.04f, 1.2f), 64.f, (float)kEcho - 4096.f);
            const float gl   = pn::OnePole(0.6f, sr);
            const float fb   = 0.15f + 0.6f * a;
            const float lp   = pn::OnePole(7000.f - 4500.f * a, sr);
            const float wet  = fminf(1.f, 2.f * a) * 0.7f;
            const float warM = fminf(1.f, 2.f * a);
            const float wowS = a * a * 0.004f * sr;
            const float flS  = a * a * 0.0003f * sr;
            const float drv  = 1.f + 2.5f * a;
            const float drN  = 1.f / tanhf(drv * 0.5f) * 0.5f;
            const float trim = 1.f / (1.f + 0.4f * wet);
            const float wInc = 0.31f * isr, fInc = 4.7f * isr;
            if(dropN > 0)
                dropN -= (int)n;
            else
            {
                dropT = 1.f;
                if(a > 0.55f && rng.F() < (a - 0.55f) * 2.5f * (float)n * isr)
                {
                    dropT = 0.15f + 0.4f * rng.F();
                    dropN = (int)((0.03f + 0.12f * rng.F()) * sr);
                }
            }
            const float dc = pn::OnePole(30.f, sr);
            for(size_t i = 0; i < n; i++)
            {
                tapD += gl * (dT - tapD);
                wowPh += wInc;
                if(wowPh >= 1.f)
                    wowPh -= 1.f;
                flPh += fInc;
                if(flPh >= 1.f)
                    flPh -= 1.f;
                const float mod = wowS * (1.f + FSin(wowPh)) + flS * (1.f + FSin(flPh));
                dropG += dc * (dropT - dropG);
                const uint32_t w = echoW + (uint32_t)i;
                for(int s = 0; s < 2; s++)
                {
                    war[s][w & kWarM] = x[s][i];
                    const float wd    = 1.f + (0.002f * sr + mod) * warM;
                    const float h     = pn::ReadFrac(war[s], kWarM, w, wd);
                    const float d     = x[s][i] + (h - x[s][i]) * warM;
                    const float r = pn::ReadFrac(tap[s], kEchoM, w,
                                                 s == 0 ? tapD + mod : tapD * 1.015f + mod + 29.f);
                    tapLp[s] += lp * (r - tapLp[s]);
                    const float f = pn::LoopClip(tapLp[s] * fb);
                    tap[s][w & kEchoM] = x[s][i] + (fabsf(f) < 1e-9f ? 0.f : f);
                    float o = d + wet * dropG * tapLp[s];
                    o += (tanhf(drv * o * 0.5f) * drN - o) * a;
                    y[s][i] = o * trim;
                }
            }
            break;
        }
        case C_REVERSE:
        {
            const float T = pn::Clamp(FreeTime(t, 0.08f, 1.5f), 256.f, (float)kCap / 2.f - 4096.f);
            const float dry = pn::EqPowDry(a), wet = pn::EqPowWet(a);
            for(size_t i = 0; i < n; i++)
            {
                const uint32_t now = capW + (uint32_t)i;
                float          wL = 0.f, wR = 0.f;
                for(int h = 0; h < 2; h++)
                {
                    revPh[h] += 1.f;
                    if(revPh[h] >= revT[h])
                    {
                        revPh[h] -= revT[h];
                        revT[h] = T;
                        if(revPh[h] >= revT[h])
                            revPh[h] = 0.f;
                    }
                    const float d = 2.f * revPh[h] + 1.f;
                    const float g = pn::Tri(revPh[h] / revT[h]);
                    wL += g * pn::ReadFrac(cap[0], kCapM, now, d);
                    wR += g * pn::ReadFrac(cap[1], kCapM, now, d);
                }
                yL[i] = dry * xL[i] + wet * wL;
                yR[i] = dry * xR[i] + wet * wR;
            }
            break;
        }
        default:
            for(size_t i = 0; i < n; i++)
                yL[i] = xL[i], yR[i] = xR[i];
            break;
    }
}

} // namespace nx
