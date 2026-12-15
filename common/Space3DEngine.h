// Space3DEngine.h - SPACE 3D (VersioBeatMidiSpace3D, 2026-12-05).
//
// A 3D game-audio scene in front of a lush reverb, all through one big
// DISTANCE FILTER.
//
//   IN L = sound source A, IN R = sound source B (IN R empty -> B = IN L).
//   The two sources stand 2 * radius apart; you (the listener) stand on the
//   line through the middle point, perpendicular to them, and look at that
//   middle point. DISTANCE walks you backwards along that line.
//
//          A *-----------+-----------* B        (PLACE turns this pair
//                        |                        around the middle point
//                        |  distance              on a 3D spiral)
//                        |
//                       you
//
//   per source:  proximity bass (closer than 1.2 m) -> pinna notch (height)
//                -> ITD (ear delays up to 0.66 ms) -> head shadow / rear
//                darkening per ear -> 1/r level
//   reverb:      pre-delay + 12 early reflections -> 4 diffusers per side
//                -> 8-line FDN (Hadamard, slow 0.1..0.4 Hz line drift,
//                damping) - its share grows with DISTANCE
//   then:        (direct + reverb) -> DISTANCE FILTER (resonant LP 12 /
//                LP 24 / BP; 18 kHz near .. 135 Hz far) -> LEVEL -> out
//
// Clean: no drive, no compressor, no sidechain, no auto level. A soft
// ceiling only touches peaks above 0.9.
//
// Controls (see Controls):
//   K0 (+CV 1) DISTANCE      K1 PLACE (3D spiral, glides ~0.4 s)
//   K2 DECAY                 K3 RESONANCE of the distance filter
//   K4 REVERB amount         K5 (+CV 6) MOTION: slow auto-orbit, 0 = still,
//                            1 turn / 200 s .. 1 turn / 10 s, plus breathing
//   K6 LEVEL (x1 at noon)    SW0 SPACE: ROOM / HALL / CATHEDRAL
//   SW1 FILTER: LP 12 / LP 24 / BAND-PASS
//   Button tap / GATE high = FREEZE the reverb.
#pragma once
#include "daisy_seed.h"
#include <string.h>
#include <math.h>
#include "Panel.h"

namespace s3
{
using namespace daisy;

static constexpr float kTwoPi = 6.2831853f;
static constexpr float kPi    = 3.14159265f;

struct Controls
{
    float dist   = 0.3f; // K0 (+ CV 1)
    float place  = 0.f;  // K1
    float decay  = 0.5f; // K2
    float reso   = 0.f;  // K3
    float verb   = 0.5f; // K4
    float motion = 0.f;  // K5 (+ CV 6)
    float level  = 0.5f; // K6
    int   space  = 1;    // SW0: 0 ROOM, 1 HALL, 2 CATHEDRAL
    int   filt   = 0;    // SW1: 0 LP12, 1 LP24, 2 BP
    bool  freeze = false;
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

// TPT state-variable filter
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
struct Svf
{
    float        ic1 = 0.f, ic2 = 0.f;
    inline void  Tick(float x, const SvfCoef& c, float& lp, float& bp)
    {
        const float v3 = x - ic2;
        const float v1 = c.a1 * ic1 + c.a2 * v3;
        const float v2 = ic2 + c.a2 * ic1 + c.a3 * v3;
        ic1            = 2.f * v1 - ic1;
        ic2            = 2.f * v2 - ic2;
        bp             = v1;
        lp             = v2;
    }
};

// slewed scene state (shared with the LEDs)
static float kd = 0.3f;     // smoothed DISTANCE knob
static float placeS = 0.f;  // gliding PLACE knob
static float orb = 0.f;     // auto-orbit phase (turns)
static float theta = 0.f, psi = 0.f;
static float verbS = 0.5f, resoS = 0.f, motionS = 0.f;
static bool  frozen = false;
static int   spaceNow = 1, filtNow = 0;

// ============================================================= SOURCES ===
namespace src
{
static constexpr uint32_t kItdM = 64 - 1;
struct Src
{
    // block-rate targets
    float tGl = 0.f, tGr = 0.f, tDl = 1.f, tDr = 1.f, tCl = 1.f, tCr = 1.f;
    float tNd = 0.f, tProx = 0.f, tSl = 0.7f, tSr = 0.7f;
    // sample-rate smoothed
    float gl = 0.f, gr = 0.f, dl = 1.f, dr = 1.f, cl = 1.f, cr = 1.f;
    float nd = 0.f, prox = 0.f, sl = 0.7f, sr_ = 0.7f;
    float    buf[kItdM + 1];
    uint32_t w   = 0;
    float    lpL = 0.f, lpR = 0.f, prLp = 0.f;
    Svf      notch;
    SvfCoef  nc;
};
static Src   s[2];
static float smA = 0.001f, prC = 0.026f;

inline void Init()
{
    for(int i = 0; i < 2; i++)
    {
        memset(s[i].buf, 0, sizeof(s[i].buf));
        s[i].nc.Set(8000.f, 1.f);
    }
    smA = 1.f - expf(-1.f / (0.03f * sr)); // 30 ms parameter glide
    prC = pn::OnePole(200.f, sr);
}

// place the pair, work out what each ear hears. Block rate.
inline void Geometry(float dist)
{
    // spiral: azimuth 2 turns over PLACE, elevation swings up / down,
    // radius opens from 1.5 m to 5 m; the orbit adds to all three
    const float P = placeS;
    theta         = kTwoPi * (2.f * P + orb);
    psi           = 0.7f * FastSin01(1.25f * P + 0.5f * orb);
    // MOTION also lets the pair breathe in and out (up to +-1 m)
    const float r0 = 1.5f + 3.5f * P + motionS * FastSin01(0.375f * orb);
    const float cp = cosf(psi);
    const float ux = cp * cosf(theta), uy = cp * sinf(theta), uz = sinf(psi);

    for(int i = 0; i < 2; i++)
    {
        Src&        q   = s[i];
        const float sgn = i ? 1.f : -1.f; // A on the left, B on the right
        // listener at (0, -dist, 0) looking along +y
        const float px = sgn * r0 * ux, py = sgn * r0 * uy + dist, pz = sgn * r0 * uz;
        const float hz = sqrtf(px * px + py * py) + 1e-4f;
        const float r  = sqrtf(hz * hz + pz * pz) + 1e-4f;
        const float sinAz = px / hz, cosAz = py / hz;
        const float sinEl = pz / r, cosEl = hz / r;
        const float lat   = pn::Clamp(sinAz * cosEl, -1.f, 1.f); // + = right
        const float front = cosAz * cosEl;                        // + = ahead

        // ITD (Woodworth), the far ear is late
        const float itd = (0.0875f / 343.f) * (asinf(lat) + lat) * sr;
        q.tDl           = 1.f + (itd > 0.f ? itd : 0.f);
        q.tDr           = 1.f + (itd < 0.f ? -itd : 0.f);

        // level: 1/r (from 0.5 m), ILD
        const float g  = 1.f / (1.f + (r > 0.5f ? r - 0.5f : 0.f) * (1.f / 7.f));
        const float al = fabsf(lat);
        const float gn = 1.f + 0.15f * al, gf = 1.f - 0.45f * al;
        q.tGl          = g * (lat > 0.f ? gf : gn);
        q.tGr          = g * (lat > 0.f ? gn : gf);

        // tone per ear: rear darker, up brighter, far ear shadowed,
        // a source farther away a little darker (the global filter does
        // the main job)
        float fc = 18000.f * (0.45f + 0.55f * (0.5f + 0.5f * front));
        fc *= 1.f + 0.3f * (sinEl > 0.f ? sinEl : 0.f);
        fc /= 1.f + 0.06f * r;
        const float fFar = fc * (1.f - 0.8f * al) + 300.f;
        q.tCl            = pn::OnePole(lat > 0.f ? fFar : fc, sr);
        q.tCr            = pn::OnePole(lat > 0.f ? fc : fFar, sr);

        // pinna notch moves with height
        q.nc.Set(8000.f + 3500.f * sinEl, 1.2f);
        q.tNd = 0.25f + 0.45f * fabsf(sinEl);

        // proximity bass
        const float pr = 1.f - r * (1.f / 1.2f);
        q.tProx        = pr > 0.f ? 1.2f * pr : 0.f;

        // reverb send: panned by the side, nearly constant with distance
        q.tSl = sqrtf(0.5f * (1.f - lat));
        q.tSr = sqrtf(0.5f * (1.f + lat));
    }
}

// one sample of source i: adds to the direct and the reverb send
inline void Tick(int i, float x, float& dL, float& dR, float& sL, float& sR)
{
    Src& q = s[i];
    q.gl += (q.tGl - q.gl) * smA;
    q.gr += (q.tGr - q.gr) * smA;
    q.dl += (q.tDl - q.dl) * smA;
    q.dr += (q.tDr - q.dr) * smA;
    q.cl += (q.tCl - q.cl) * smA;
    q.cr += (q.tCr - q.cr) * smA;
    q.nd += (q.tNd - q.nd) * smA;
    q.prox += (q.tProx - q.prox) * smA;
    q.sl += (q.tSl - q.sl) * smA;
    q.sr_ += (q.tSr - q.sr_) * smA;

    q.prLp += (x - q.prLp) * prC;
    x += q.prox * q.prLp;
    float lp, bp;
    q.notch.Tick(x, q.nc, lp, bp);
    x -= q.nd * q.nc.k * bp;

    q.buf[q.w & kItdM] = x;
    const float el     = pn::ReadFrac(q.buf, kItdM, q.w, q.dl);
    const float er     = pn::ReadFrac(q.buf, kItdM, q.w, q.dr);
    q.w++;
    q.lpL += (el - q.lpL) * q.cl;
    q.lpR += (er - q.lpR) * q.cr;
    dL += q.gl * q.lpL;
    dR += q.gr * q.lpR;
    sL += q.sl * x;
    sR += q.sr_ * x;
}
} // namespace src

// ============================================================== REVERB ===
// Stereo: pre-delay, 12 early reflections (crossed sides), 4 diffusers per
// side, 8-line FDN with a Hadamard matrix, per-line damping and a slow
// line drift. SPACE scales all the lengths (glides ~1 s), DECAY sets T60.
namespace rv
{
static constexpr int      kN = 8;
static constexpr uint32_t kLineM = 8192 - 1, kPreM = 8192 - 1, kDifM = 1024 - 1;
static float DSY_SDRAM_BSS line[kN][kLineM + 1];
static float DSY_SDRAM_BSS pre[2][kPreM + 1];
static float               dif[2][4][kDifM + 1];
static const float    kLen[kN]     = {1009.f, 1201.f, 1427.f, 1663.f, 1949.f, 2213.f, 2557.f, 2879.f};
static const float    kRate[kN]    = {0.11f, 0.13f, 0.17f, 0.19f, 0.23f, 0.29f, 0.31f, 0.37f};
static const uint32_t kDifL[2][4]  = {{142, 107, 379, 277}, {151, 113, 367, 293}};
static const float    kOutL[kN]    = {1.f, -1.f, 1.f, -1.f, 1.f, -1.f, 1.f, -1.f};
static const float    kOutR[kN]    = {1.f, 1.f, -1.f, -1.f, 1.f, 1.f, -1.f, -1.f};
static const float    kInS[kN]     = {1.f, 1.f, -1.f, 1.f, 1.f, -1.f, 1.f, -1.f};
// early reflections: time (ms at size 1), gain, side read (0 L, 1 R)
static const float kErMs[12] = {4.3f, 7.9f, 11.2f, 14.7f, 19.1f, 23.8f, 29.3f, 34.6f, 41.2f, 48.9f, 57.3f, 66.1f};
static const float kErG[12]  = {0.7f, 0.62f, 0.55f, 0.5f, 0.45f, 0.4f, 0.36f, 0.32f, 0.28f, 0.25f, 0.22f, 0.19f};
static const float kSize[3]  = {0.45f, 1.f, 1.6f};
static const float kPreMs[3] = {6.f, 20.f, 38.f};
static const float kDamp[3]  = {7500.f, 6000.f, 4500.f};
static const float kT60x[3]  = {0.45f, 1.f, 1.6f};

static uint32_t w = 0;
static float    sizeS = 1.f, preS = 960.f, len[kN], g[kN], lp[kN], ph[kN];
static float    dampC = 0.5f, inG = 1.f, erG = 0.6f;
static float    hpL = 0.f, hpR = 0.f, hpC = 0.01f;

inline void Init()
{
    memset(line, 0, sizeof(line));
    memset(pre, 0, sizeof(pre));
    memset(dif, 0, sizeof(dif));
    for(int i = 0; i < kN; i++)
    {
        len[i] = kLen[i];
        g[i]   = 0.f;
        lp[i]  = 0.f;
        ph[i]  = 0.13f * (float)i;
    }
    hpC = pn::OnePole(90.f, sr);
}

// block rate
inline void Params(int space, float decay, bool freeze, int n)
{
    const float bt = (float)n * isr;
    sizeS += (kSize[space] - sizeS) * (1.f - expf(-bt / 0.8f));
    const float preT = pn::Clamp(kPreMs[space] * 0.001f * sr, 2.f, (float)kPreM - 4.f);
    preS += (preT - preS) * (1.f - expf(-bt / 0.5f));
    const float t60  = 0.6f * powf(40.f, decay) * kT60x[space]; // ~0.3 .. 38 s
    const float a    = 1.f - expf(-bt / 0.15f);
    for(int i = 0; i < kN; i++)
    {
        ph[i] += kRate[i] * bt;
        if(ph[i] >= 1.f)
            ph[i] -= 1.f;
        len[i] = kLen[i] * sizeS + 4.f + 7.f * sizeS * FastSin01(ph[i]);
        const float gT = freeze ? 1.f : expf(-6.9078f * len[i] / (t60 * sr));
        g[i] += (gT - g[i]) * a;
    }
    const float dT = freeze ? 1.f : pn::OnePole(kDamp[space], sr);
    dampC += (dT - dampC) * a;
    inG += ((freeze ? 0.f : 1.f) - inG) * (1.f - expf(-bt / 0.05f));
    erG += ((0.75f - 0.45f * kd) - erG) * a; // reflections fade as you walk off
}

inline void Tick(float xL, float xR, float& yL, float& yR)
{
    w++;
    // keep lows out of the tank
    hpL += (xL - hpL) * hpC;
    hpR += (xR - hpR) * hpC;
    pre[0][w & kPreM] = (xL - hpL) * inG;
    pre[1][w & kPreM] = (xR - hpR) * inG;

    float vL = pn::ReadFrac(pre[0], kPreM, w, preS);
    float vR = pn::ReadFrac(pre[1], kPreM, w, preS);

    // early reflections, alternating crossed sides
    float       eL = 0.f, eR = 0.f;
    const float ms = 0.001f * sr * sizeS;
    for(int j = 0; j < 12; j += 2)
    {
        eL += kErG[j] * pn::ReadFrac(pre[(j >> 1) & 1], kPreM, w, kErMs[j] * ms);
        eR += kErG[j + 1] * pn::ReadFrac(pre[((j >> 1) + 1) & 1], kPreM, w, kErMs[j + 1] * ms);
    }
    vL += 0.4f * eL;
    vR += 0.4f * eR;

    // input diffusion
    for(int k = 0; k < 4; k++)
    {
        float*      bL = dif[0][k];
        const float zL = bL[(w - kDifL[0][k]) & kDifM];
        const float uL = vL + 0.62f * zL;
        bL[w & kDifM]  = uL;
        vL             = zL - 0.62f * uL;
        float*      bR = dif[1][k];
        const float zR = bR[(w - kDifL[1][k]) & kDifM];
        const float uR = vR + 0.62f * zR;
        bR[w & kDifM]  = uR;
        vR             = zR - 0.62f * uR;
    }

    // FDN
    float r[kN];
    float oL = 0.f, oR = 0.f;
    for(int i = 0; i < kN; i++)
    {
        const float q = pn::ReadFrac(line[i], kLineM, w, len[i]);
        lp[i] += (q - lp[i]) * dampC;
        r[i] = lp[i];
        oL += kOutL[i] * r[i];
        oR += kOutR[i] * r[i];
    }
    // fast Walsh-Hadamard, orthonormal
    for(int h = 1; h < kN; h <<= 1)
        for(int i = 0; i < kN; i += h << 1)
            for(int j = i; j < i + h; j++)
            {
                const float a = r[j], b = r[j + h];
                r[j]          = a + b;
                r[j + h]      = a - b;
            }
    const float nrm = 0.35355339f;
    for(int i = 0; i < kN; i++)
    {
        const float in        = (i & 1) ? vR : vL;
        line[i][w & kLineM]   = pn::LoopClip(r[i] * nrm * g[i] + 0.5f * kInS[i] * in);
    }
    yL = 0.4f * oL + erG * eL * 0.5f;
    yR = 0.4f * oR + erG * eR * 0.5f;
}
} // namespace rv

// ================================================== DISTANCE FILTER ===
namespace df
{
static SvfCoef cA, cB;
static Svf     fA[2], fB[2];
static float   makeup = 1.f;

inline void Params(int mode, float dist01, float reso)
{
    float fc = 18000.f * powf(0.0075f, dist01); // 18 kHz .. 135 Hz
    if(mode == 2 && fc > 5000.f)
        fc = 5000.f;
    const float q = 0.55f * powf(16.f, reso); // 0.55 .. 8.8
    if(mode == 1)
    {
        cA.Set(fc, 0.54f);
        cB.Set(fc, q);
    }
    else
        cA.Set(fc, mode == 2 ? 0.7f + q : q);
    makeup = 1.f / (1.f + 0.12f * (q - 0.55f));
}

inline float Tick(int ch, int mode, float x)
{
    float lp, bp;
    x *= makeup;
    fA[ch].Tick(x, cA, lp, bp);
    if(mode == 0)
        return lp;
    if(mode == 2)
        return bp * cA.k * 1.4f; // unity-peak band-pass, a little lifted
    float lp2, bp2;
    fB[ch].Tick(lp, cB, lp2, bp2);
    return lp2;
}
} // namespace df

// ================================================================ MAIN ===
static float rEnv = 0.f, monoR = 0.f; // IN R empty -> source B = IN L
static float lvl = 1.f;

inline void Init(float samplerate)
{
    sr  = samplerate;
    isr = 1.f / sr;
    src::Init();
    rv::Init();
}

inline void Start(const Controls& c)
{
    kd     = c.dist;
    placeS = c.place;
    verbS  = c.verb;
    resoS  = c.reso;
    rv::sizeS = rv::kSize[c.space];
    rv::preS  = rv::kPreMs[c.space] * 0.001f * sr;
    lvl       = 2.f * c.level;
    src::Geometry(0.25f * powf(320.f, kd));
    for(int i = 0; i < 2; i++)
    {
        src::Src& q = src::s[i];
        q.gl = q.tGl, q.gr = q.tGr, q.dl = q.tDl, q.dr = q.tDr;
        q.cl = q.tCl, q.cr = q.tCr, q.nd = q.tNd, q.prox = q.tProx;
        q.sl = q.tSl, q.sr_ = q.tSr;
    }
}

inline void Process(const Controls&             c,
                    AudioHandle::InputBuffer   in,
                    AudioHandle::OutputBuffer  out,
                    size_t                     n)
{
    const float bt = (float)n * isr;
    spaceNow       = c.space;
    filtNow        = c.filt;
    frozen         = c.freeze;

    // knobs: DISTANCE ~8 ms, PLACE glides ~0.4 s (knob turns = whirls)
    kd += (c.dist - kd) * (1.f - expf(-bt / 0.008f));
    placeS += (c.place - placeS) * (1.f - expf(-bt / 0.4f));
    verbS += (c.verb - verbS) * (1.f - expf(-bt / 0.02f));
    resoS += (c.reso - resoS) * (1.f - expf(-bt / 0.02f));
    lvl += (2.f * c.level - lvl) * (1.f - expf(-bt / 0.02f));
    motionS += (c.motion - motionS) * (1.f - expf(-bt / 0.5f));

    // slow orbit: off below 3 %, then 1 turn / 200 s .. 1 turn / 10 s
    if(c.motion > 0.03f)
    {
        orb += bt * (1.f / 200.f) * powf(20.f, (c.motion - 0.03f) / 0.97f);
        if(orb >= 8.f)
            orb -= 8.f; // 8 = full period of the slowest orbit term
    }

    const float dist = 0.25f * powf(320.f, kd); // 0.25 .. 80 m
    src::Geometry(dist);
    rv::Params(c.space, c.decay, c.freeze, (int)n);
    df::Params(c.filt, kd, resoS);

    // the reverb share grows as you walk away
    const float wet = 1.3f * verbS * (0.45f + 0.75f * kd);

    for(size_t i = 0; i < n; i++)
    {
        const float a = in[0][i];
        float       b = in[1][i];
        // IN R unpatched: source B plays IN L as well
        rEnv += (fabsf(b) - rEnv) * 0.0005f;
        monoR += ((rEnv < 0.0005f ? 1.f : 0.f) - monoR) * 0.0002f;
        b += (a - b) * monoR;

        float dL = 0.f, dR = 0.f, sL = 0.f, sR = 0.f;
        src::Tick(0, a, dL, dR, sL, sR);
        src::Tick(1, b, dL, dR, sL, sR);
        float yL, yR;
        rv::Tick(sL, sR, yL, yR);

        const float mL = 0.8f * dL + wet * yL;
        const float mR = 0.8f * dR + wet * yR;
        out[0][i]      = pn::Lim(lvl * df::Tick(0, c.filt, mL));
        out[1][i]      = pn::Lim(lvl * df::Tick(1, c.filt, mR));
    }
}

inline void Leds(LedOut& l)
{
    // 0: DISTANCE - near bright ice, far dim deep blue
    {
        const float b = 1.f - 0.65f * kd;
        l.Set(0, (0.6f - 0.5f * kd) * b, (0.9f - 0.9f * kd) * b, (1.f - 0.4f * kd) * b);
    }
    // 1: PLACE - colour wheel follows the azimuth, brighter when up
    {
        const float t = theta * (1.f / kTwoPi);
        const float b = 0.3f + 0.7f * (0.5f + 0.5f * sinf(psi) / 0.65f);
        l.Set(1,
              b * (0.5f + 0.5f * FastSin01(t + 0.25f)),
              b * (0.5f + 0.5f * FastSin01(t - 0.0833f)),
              b * (0.5f + 0.5f * FastSin01(t + 0.5833f)));
    }
    // 2: SPACE colour, brightness = REVERB amount
    {
        static const float kC[3][3] = {{1.f, 0.6f, 0.f}, {0.f, 0.3f, 1.f}, {0.6f, 0.f, 1.f}};
        const float        b        = 0.12f + 0.88f * verbS;
        l.Set(2, kC[spaceNow][0] * b, kC[spaceNow][1] * b, kC[spaceNow][2] * b);
    }
    // 3: FREEZE white, else FILTER mode, brightness = RESONANCE
    if(frozen)
        l.Set(3, 1.f, 1.f, 1.f);
    else
    {
        static const float kF[3][3] = {{0.f, 1.f, 0.2f}, {0.f, 1.f, 0.8f}, {1.f, 0.f, 0.7f}};
        const float        b        = 0.15f + 0.85f * resoS;
        l.Set(3, kF[filtNow][0] * b, kF[filtNow][1] * b, kF[filtNow][2] * b);
    }
}
} // namespace s3
