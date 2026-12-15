// FxGateEngine.h - FX GATE (VersioBeatMidiFxGate, 2026-12-07): the FxStack5
// effects (original SendTrigs engines, K0 picks, stacking on a change) used
// like a LOW PASS GATE with FX instead of a VCA:
//
//   no gate : OUT L = IN L, OUT R = IN R, 100 % dry (separate sides)
//   gate on : the dry fades out and the FX fades in to 100 % wet; gate off:
//             back to dry. The FX run all the time (fed by the input), so
//             they are already "full" when the gate opens.
//   The wet low-pass opens with the envelope (vactrol-like), K3 = where it
//   opens to. K4 = FADE: attack 4 ms..1 s and release 40 ms..3 s together.
//
//   IN --> [held FX] --> [current FX] --> wet LP (env) --+
//   IN ------------------------------------- dry --------+--> LEVEL --> OUT
//   wet --> SPACE (K5 + CV 6) --> reverb ---------------^  (tail rings on)
//
// K0 (+ CV 1)  BENDER  TAPE  SLICER  RESO  REPEAT  SAT  CLOUD  WAVE
// K1 / K2 per effect, SW0 x SW1 = the effect's submode (as FxStack5)
// GATE jack = the FX gate. Button = a manual gate (same as the jack).
// The beat (bender / slicer / repeater timing) is tracked from the audio.
#pragma once
#include "daisy_seed.h"
#include <string.h>
#include <math.h>
#include "Panel.h"
#include "BeatTracker.h"
#include "DataBenderEngine.h"
#include "SlicerEngine.h"
#include "ResonatorEngine.h"
#include "TapeEngine.h"
#include "RepeaterEngine.h"
#include "SaturatorEngine.h"
#include "CloudEngine.h"
#include "WaveEngine.h"

namespace fs
{
using namespace daisy;

static constexpr float kPi = 3.14159265f;

enum Mode : int
{
    M_BENDER,
    M_TAPE,
    M_SLICER,
    M_RESO,
    M_REPEAT,
    M_SAT,
    M_CLOUD,
    M_WAVE,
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
    int   row   = 0;    // SW0: submode row
    int   col   = 0;    // SW1: submode column
    bool  gate  = false;
};

static float sr = 48000.f, isr = 1.f / 48000.f;

struct Svf
{
    float        ic1 = 0.f, ic2 = 0.f;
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
    float a1 = 1.f, a2 = 0.f, a3 = 0.f;
    void  Set(float hz, float q)
    {
        hz            = pn::Clamp(hz, 20.f, 0.45f * sr);
        const float g = tanf(kPi * hz * isr);
        const float k = 1.f / q;
        a1            = 1.f / (1.f + g * (g + k));
        a2            = g * a1;
        a3            = g * a2;
    }
};

// ============================================================== engines
// Fixed values of each engine's other parameters (layer 1 k[], layer 2
// s[] of SendTrigs). k[2] = engine mix: 100 % wet (the stage mixes).
static const float kK[M_COUNT][7] = {
    {0.5f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f},      // BENDER (filled separately)
    {0.5f, 0.3f, 1.f, 0.2f, 0.15f, 0.2f, 0.6f}, // TAPE: wow, flutter, drive, tone
    {0.5f, 0.5f, 1.f, 0.f, 0.f, 0.5f, 1.f},    // SLICER (filled separately)
    {0.5f, 0.3f, 1.f, 0.5f, 0.5f, 0.3f, 0.f},  // RESO: shape, decay, bright, spread
    {0.5f, 0.5f, 1.f, 0.3f, 0.5f, 1.f, 0.3f},  // REPEAT: decay, no pitch step, gate, window
    {0.5f, 0.5f, 1.f, 0.1f, 0.2f, 0.5f, 0.f},  // SAT: pops low, wow, tone, no noise
    {0.3f, 0.5f, 1.f, 0.5f, 0.5f, 0.2f, 0.5f}, // CLOUD: density, pitch 1x, spray, texture
    {0.5f, 0.5f, 1.f, 0.5f, 0.f, 0.3f, 0.7f},  // WAVE: decay, warp, sub, cutoff
};
static const float kS[M_COUNT][7] = {
    {0.684f, 0.f, 0.f, 0.5f, 0.f, 0.f, 0.f},   // BENDER
    {0.f, 0.f, 0.f, 0.5f, 0.f, 0.5f, 0.4f},    // TAPE (no hiss)
    {0.564f, 0.f, 0.f, 0.f, 0.f, 0.5f, 0.f},   // SLICER
    {0.5f, 0.75f, 0.5f, 0.3f, 0.f, 0.5f, 0.f}, // RESO (quantized to semitones)
    {0.5f, 0.f, 0.f, 0.4f, 0.f, 0.f, 0.f},     // REPEAT
    {0.5f, 0.5f, 0.f, 0.3f, 0.3f, 0.f, 0.5f},  // SAT
    {0.f, 0.5f, 0.f, 0.f, 0.f, 0.5f, 1.f},     // CLOUD
    {0.5f, 0.f, 0.5f, 0.f, 0.15f, 0.f, 0.f},   // WAVE
};
// wet trim per effect: echo / ring / grain engines give the effect alone,
// a little quieter than the input, so they get a small lift at 100 % wet
static const float kWetTrim[M_COUNT] = {1.f, 1.2f, 1.f, 1.2f, 1.f, 1.f, 1.2f, 1.f};

static dbe::Controls dctl;
static slc::Controls sctl;
static Panel         pnl[M_COUNT];

inline void FillPanel(int m, float k1, float k2, int row, int col)
{
    Panel& p = pnl[m];
    for(int i = 0; i < 7; i++)
        p.k[i] = kK[m][i], p.s[i] = kS[m][i];
    p.k[0] = k1;
    p.k[1] = k2;
    switch(m)
    {
        case M_RESO:
            p.k[3] = 0.2f + 0.8f * k2; // DECAY
            p.k[1] = 0.3f;             // SHAPE fixed
            p.k[4] = 0.35f + 0.4f * k2;
            break;
        case M_CLOUD: p.k[3] = 0.3f + 0.4f * k2; break;
        default: break;
    }
    p.row    = row;
    p.col    = col;
    p.gate   = bt::st.pulse;
    p.a      = false;
    p.action = 0;
}

inline void FillBender(float k1, float k2, int row, int col)
{
    switch(row)
    {
        case 0: dctl.mode = dbe::MACRO_TRAVERSE; break;
        case 1: dctl.mode = dbe::MACRO_SILENCE; break;
        default: dctl.mode = dbe::MICRO; break;
    }
    const float* b     = kS[M_BENDER];
    dctl.time          = k1;
    dctl.repeats       = k2;
    dctl.mix           = 1.f;
    // Micro: BEND = speed, noon = 1x; Macro: chance of a bend
    dctl.bend          = dctl.mode == dbe::MICRO ? 0.5f : 0.7f * k2 * k2;
    dctl.brk           = 0.5f * k2 * k2;
    dctl.corrupt       = k2 > 0.33f ? 0.75f * (k2 - 0.33f) / 0.67f : 0.f;
    dctl.corruptType   = col; // DECIMATE / DROPOUT / DESTROY
    dctl.windowMs      = 0.5f * powf(80.f, b[0]);
    dctl.reverseChance = b[1];
    dctl.breakShape    = 0.5f;
    dctl.corruptColor  = b[3];
    dctl.regen         = 0.f;
    dctl.shuffle       = 0.f;
    dctl.randomRepeats = 0.f;
    dctl.width         = 1.f;
    dctl.gate          = bt::st.pulse;
    dctl.freeze        = false;
    dctl.reverse       = false;
    dctl.unique        = col != 0;
    dctl.hardWindow    = col == 2;
}

inline void FillSlicer(float k1, float k2, int row, int col)
{
    const float* b  = kS[M_SLICER];
    sctl.character = row;
    sctl.play      = col;
    sctl.rate      = k1;
    sctl.steps     = 0.5f;
    sctl.mix       = 1.f;
    sctl.shuffle   = k2;
    sctl.stutter   = 0.6f * k2;
    sctl.pitch     = 0.5f;
    sctl.gate      = 1.f;
    sctl.fade      = b[0];
    sctl.stereo    = b[1];
    sctl.revChance = 0.f;
    sctl.swing     = b[3];
    sctl.texture   = b[4];
    sctl.ratPitch  = b[5];
    sctl.drop      = b[6];
    sctl.clockIn   = bt::st.pulse;
    sctl.freeze    = false;
    sctl.reverse   = false;
}

inline void RunEngine(int m, const float* const* in, float** out, size_t n)
{
    switch(m)
    {
        case M_BENDER: dbe::Process(dctl, in, out, n); break;
        case M_SLICER: slc::Process(sctl, in, out, n); break;
        case M_TAPE: tape::Process(pnl[m], in, out, n); break;
        case M_RESO: rez::Process(pnl[m], in, out, n); break;
        case M_REPEAT: rpt::Process(pnl[m], in, out, n); break;
        case M_SAT: sat::Process(pnl[m], in, out, n); break;
        case M_CLOUD: cld::Process(pnl[m], in, out, n); break;
        case M_WAVE: wav::Process(pnl[m], in, out, n); break;
        default:
            for(size_t i = 0; i < n; i++)
                out[0][i] = in[0][i], out[1][i] = in[1][i];
            break;
    }
}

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
static Svf     toneS[2]; // wet LPG filter, after the stack
static SvfCoef toneC;
static float   env = 0.f, envS = 0.f; // gate envelope (two smoothed stages)

struct Slot
{
    int     m;
    float   g, g0, tg; // gain now, at block start, target
    int32_t hold;      // samples left while held under the top
};
static constexpr int kSlots = 3;
static Slot          chain[kSlots];
static int           nCh = 0, zone = 0, pend = 0;
static uint32_t      settle = 0;

static volatile bool  button = false; // manual gate
static volatile float showWet = 0.f, showEnv = 0.f, changeShow = 0.f;
static volatile int   showTop = 0, showBot = -1;
static volatile float showBotG = 0.f;
static float          bph = 0.f;
static volatile float beatFlash = 0.f;

inline bool Synced() { return bt::st.source != bt::SRC_FREE; }

// ============================================================ stage DSP
inline void Stage(int m, const float* iL, const float* iR, float* oL, float* oR, size_t n,
                  float k1, float k2, int row, int col)
{
    if(m == M_BENDER)
        FillBender(k1, k2, row, col);
    else if(m == M_SLICER)
        FillSlicer(k1, k2, row, col);
    else
        FillPanel(m, k1, k2, row, col);
    const float* in[2]  = {iL, iR};
    float*       out[2] = {oL, oR};
    RunEngine(m, in, out, n); // 100 % wet (engine mix = 1)
    const float t = kWetTrim[m];
    for(size_t i = 0; i < n; i++)
        oL[i] *= t, oR[i] *= t;
}

// a mode joins the top of the stack: its engine starts as on a SendTrigs
// mode change
inline void Join(int m, int row, int col)
{
    FillPanel(m, pa[m], pb[m], row, col);
    switch(m)
    {
        case M_SLICER: slc::Activate(); break;
        case M_TAPE: tape::Activate(pnl[m]); break;
        case M_RESO: rez::Activate(pnl[m]); break;
        case M_REPEAT: rpt::Activate(pnl[m]); break;
        case M_SAT: sat::Activate(pnl[m]); break;
        case M_CLOUD: cld::Activate(pnl[m]); break;
        case M_WAVE: wav::Activate(pnl[m]); break;
        default: break;
    }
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
    dbe::Init(sr, 0x5EED1234u);
    dbe::SetInitialMix(1.f);
    slc::Init(sr, 0x5EED1234u + 12345u);
    rez::Init(sr);
    tape::Init(sr);
    rpt::Init(sr);
    sat::Init(sr);
    cld::Init(sr);
    wav::Init(sr); // builds the wavetables (~2 MB, a moment at power-up)
    memset(sp::fdn, 0, sizeof(sp::fdn));
    memset(sp::apb, 0, sizeof(sp::apb));
    for(int c = 0; c < 2; c++)
        for(int i = 0; i < 4; i++)
            sp::g[c][i] = powf(10.f, -3.f * (float)sp::kLen[c][i] / (sr * 3.5f));
    sp::damp = pn::OnePole(4500.f, sr);
    for(int m = 0; m < M_COUNT; m++)
        pa[m] = pb[m] = 0.5f;
}

inline void Start(const Controls& c)
{
    zone = (int)pn::Clamp(c.mode * (float)M_COUNT, 0.f, (float)(M_COUNT - 1));
    pend = zone;
    nCh  = 0;
    pa[zone] = c.k1;
    pb[zone] = c.k2;
    Join(zone, c.row, c.col);
    chain[0].g = chain[0].g0 = 1.f;
}

// ============================================================== process
static float bL[64], bR[64], yL[64], yR[64];

inline void Process(const Controls& c, AudioHandle::InputBuffer in, AudioHandle::OutputBuffer out, size_t size)
{
    const size_t n  = size > 64 ? 64 : size;
    const float  fn = (float)n;
    const int    row = c.row < 0 ? 0 : (c.row > 2 ? 2 : c.row);
    const int    col = c.col < 0 ? 0 : (c.col > 2 ? 2 : c.col);

    // beat (LED)
    {
        const float nb = Synced() ? bt::Pos(0, 1) : bph + fn / (0.5f * sr);
        if(nb >= 1.f || nb < bph - 0.5f)
            beatFlash = Synced() ? 1.f : 0.3f;
        bph = nb - floorf(nb);
    }

    // gate envelope: K4 FADE sets attack 4 ms..1 s and release 40 ms..3 s
    // together. A one-pole towards the gate, smoothed by a second one-pole
    // (soft S-shaped start and end, no click).
    const float e0 = envS;
    {
        const float fade = pn::Clamp(c.mix, 0.f, 1.f);
        const bool  open = c.gate || button;
        const float tA = 0.004f * powf(250.f, fade);
        const float tR = 0.04f * powf(75.f, fade);
        const float tgt = open ? 1.f : 0.f;
        const float tc  = open ? tA : tR;
        env += (tgt - env) * (1.f - expf(-fn / (0.5f * tc * sr)));
        envS += (env - envS) * (1.f - expf(-fn / (0.25f * tc * sr + 1.f)));
        if(envS < 1e-5f)
            envS = 0.f;
        showEnv = envS;
    }
    const float e1 = envS;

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
                pa[pend] = c.k1;
                pb[pend] = c.k2;
                Join(pend, row, col);
            }
        }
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
    const int top = chain[nCh - 1].m;
    pa[top]       = c.k1;
    pb[top]       = c.k2;
    // LPG: the wet low-pass opens with the envelope up to K3 TONE
    {
        const float hz = 250.f * exp2f(c.tone * 6.4f);
        toneC.Set(fmaxf(80.f, hz * exp2f(-5.f * (1.f - e1))), 0.707f);
    }

    // ---- run the stack, bottom to top
    for(size_t i = 0; i < n; i++)
        bL[i] = in[0][i], bR[i] = in[1][i];
    // a held (bottom) stage crossfades from the dry input to its own wet,
    // the next one runs on that, and so on: bL / bR end up 100 % wet
    for(int k = 0; k < nCh; k++)
    {
        const Slot& s  = chain[k];
        Stage(s.m, bL, bR, yL, yR, n, pa[s.m], pb[s.m], row, col);
        for(size_t i = 0; i < n; i++)
        {
            const float g = s.g0 + (s.g - s.g0) * (float)(i + 1) / fn;
            bL[i] += (yL[i] - bL[i]) * g;
            bR[i] += (yR[i] - bR[i]) * g;
        }
    }
    // drop the ones that have faded out of the stack
    {
        int j = 0;
        for(int k = 0; k < nCh; k++)
            if(!(chain[k].tg <= 0.f && chain[k].g <= 0.f))
                chain[j++] = chain[k];
        nCh = j;
    }

    // ---- SPACE + LEVEL
    const float send  = pn::Clamp(c.space, 0.f, 1.f);
    const float level = 2.f * pn::Clamp(c.level, 0.f, 1.f);
    float       pk    = 0.f;
    for(size_t i = 0; i < n; i++)
    {
        // dry <-> wet by the gate envelope (equal power), per side
        const float e  = e0 + (e1 - e0) * (float)(i + 1) / fn;
        const float dG = cosf(e * 1.5707963f), wG = sinf(e * 1.5707963f);
        const float wl = toneS[0].Lp(bL[i], toneC.a1, toneC.a2, toneC.a3) * wG;
        const float wr = toneS[1].Lp(bR[i], toneC.a1, toneC.a2, toneC.a3) * wG;
        const float x[2] = {in[0][i] * dG + wl, in[1][i] * dG + wr};
        const float w[2] = {wl, wr};
        for(int s = 0; s < 2; s++)
        {
            float d[4];
            for(int k = 0; k < 4; k++)
                d[k] = sp::fdn[s][k][(sp::t - (uint32_t)sp::kLen[s][k]) & sp::kDm];
            float v = w[s] * send * 0.5f; // only the wet goes to the reverb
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
            static const float kSg[4] = {1.f, -1.f, 1.f, -1.f};
            for(int k = 0; k < 4; k++)
            {
                sp::fl[s][k] += sp::damp * (h[k] - sp::fl[s][k]);
                const float u = v * kSg[k] + sp::g[s][k] * sp::fl[s][k];
                sp::fdn[s][k][sp::t & sp::kDm] = fabsf(u) < 1e-9f ? 0.f : u;
            }
            const float rv = 0.7f * (d[0] - d[1] + d[2] - d[3]);
            const float o  = (x[s] + rv) * level;
            pk             = fmaxf(pk, fabsf(o));
            out[s][i]      = fabsf(o) < 2e-6f ? 0.f : pn::Lim(o);
        }
        sp::t++;
    }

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
    {1.0f, 1.0f, 1.0f}, // SLICER  white
    {1.0f, 0.9f, 0.0f}, // RESO    yellow
    {0.0f, 0.6f, 1.0f}, // REPEAT  sky
    {1.0f, 0.0f, 0.0f}, // SAT     red
    {0.0f, 0.0f, 1.0f}, // CLOUD   blue
    {0.0f, 1.0f, 0.6f}, // WAVE    teal
};

// LED 0 current effect, LED 1 the effect held under it (fades with it),
// LED 2 gate envelope (white) + beat, LED 3 output level (amber)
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
    const float bu = showEnv, bf = 0.25f * beatFlash;
    l.Set(2, fminf(bu + bf, 1.f), fminf(bu + bf, 1.f), fminf(bu + bf, 1.f));
    beatFlash *= 0.85f;
    const float a = fminf(showWet * 1.2f, 1.f);
    l.Set(3, a * a, a * a * 0.45f, 0.f);
}

} // namespace fs
