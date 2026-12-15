// HeatDelayEngine.h - HEAT DELAY (VersioBeatMidiHeatDelay, 2026-12-12), from
// HeatBurstEngine2.h. The output is always 100 % processed, no dry blend and
// no level knob. One long clocked delay + reverb sits after the modes.
//
//   IN --> [K0 mode: saturator / compressor / colour] --> TONE --+--> main
//   main --( SEND K5, or the button = full )--> DELAY 1 / 4 / 8 bars
//                              ^--- feedback K6 ---+   +--> REVERB
//   OUT = main + delay + reverb --> soft ceiling
//
// The delay does not depend on the mode: changing K0 never stops, clears or
// retunes it. L and R are separate (dual mono).
//
// K0 (+ CV 1) MODE (15)   K1 DRIVE   K2 BURST   K3 ATTACK   K4 DECAY
// K5 (+ CV 6) SEND to the delay   K6 delay FEEDBACK
// SW0 delay time 1 / 4 / 8 bars   SW1 TONE DARK / WARM / OPEN
// GATE = ticks: sets the tempo of the delay, and each tick fires a BURST
// Button: held = full send; a tap sends one beat
#pragma once
#include "daisy_seed.h"
#include <string.h>
#include <math.h>
#include "Panel.h"
#include "HeatBurstColours.h"

namespace hd
{
using namespace daisy;

static constexpr float kPi  = 3.14159265f;
static constexpr float kRef = 0.35f; // level-match reference (peak)

enum Mode : int
{
    M_TUBE,
    M_TAPE,
    M_GLUE,
    M_OPTO,
    M_IRON,
    M_PUNCH,
    M_DIODE,
    M_DUB,
    X_SAT, // EnvFx9in1 colours from here
    X_CONTOUR,
    X_COMP,
    X_GRIT,
    X_DUB,
    X_TAPE,
    X_REVERSE,
    M_COUNT,
};

struct Controls
{
    float mode  = 0.f;  // K0 (+ CV 1)
    float drive = 0.5f; // K1
    float burst = 0.5f; // K2
    float att   = 0.2f; // K3
    float dec   = 0.4f; // K4
    float send  = 0.f;  // K5 (+ CV 6)
    float fb    = 0.5f; // K6
    int   row   = 0;    // SW0: delay bars
    int   col   = 1;    // SW1: tone
    bool  gate  = false;
};

static float sr = 48000.f, isr = 1.f / 48000.f;

// ---------------------------------------------------------------- helpers
// smooth tanh (rational), exact 1 at |x| >= 3
inline float Th(float x)
{
    if(x > 3.f)
        return 1.f;
    if(x < -3.f)
        return -1.f;
    const float x2 = x * x;
    return x * (27.f + x2) / (27.f + 9.f * x2);
}

struct Lp1
{
    float        z = 0.f;
    inline float Run(float x, float a)
    {
        z += a * (x - z);
        return z;
    }
};

struct Svf
{
    float       ic1 = 0.f, ic2 = 0.f;
    inline void Run(float x, float a1, float a2, float a3, float& lp, float& bp)
    {
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1            = 2.f * v1 - ic1;
        ic2            = 2.f * v2 - ic2;
        lp             = v2;
        bp             = v1;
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

inline float Coef(float sec) { return 1.f - expf(-1.f / (sec * sr)); }

inline bool IsX(int m) { return m >= X_SAT; }
// fixed TIME of the 9in1 colours (tone / scoop / release / rate / echo /
// echo / chunk): DUB 0.26 s, TAPE 0.31 s, REVERSE 0.35 s
static const float kXT[nx::C_COUNT] = {0.5f, 0.4f, 0.4f, 0.3f, 0.55f, 0.6f, 0.5f};

// ================================================================= ticks
// Tempo from the GATE ticks. The period is the mean of up to a whole delay
// length of steady ticks, so a long delay stays on the grid and swing
// averages out. A single odd gap is ignored; a tempo change is followed
// after two ticks. With no ticks the last tempo stays (120 BPM at power-up).
namespace tk
{
static constexpr uint32_t kR = 1024, kRm = kR - 1;
static uint32_t at[kR];
static uint32_t h = 0, now = 0, run = 0;
static bool     have = false, known = false;
static float    period = 24000.f, prevDev = 0.f, odd = 0.f;
static int      div = 4; // ticks per bar: 4 (beats), 16 (16ths), 96 (24 ppqn)

inline void Tick(int bars)
{
    const uint32_t iv = now - at[h];
    if(have && (float)iv < 0.008f * sr)
        return; // bounce
    h     = (h + 1) & kRm;
    at[h] = now;
    if(!have || (float)iv > 3.f * sr)
    {
        have = true; // first tick, or the first one after a pause
        run  = 0;
        odd  = 0.f;
        return;
    }
    const float f   = (float)iv;
    const float dev = f / period - 1.f;
    const float tol = div == 96 ? 0.12f : 0.03f;
    if(!known)
        run = 1, prevDev = 0.f;
    else if(fabsf(dev) > 0.4f)
    {
        const bool same = odd > 0.f && fabsf(f / odd - 1.f) < 0.1f;
        prevDev         = 0.f;
        if(!same)
        {
            odd = f; // one odd gap: wait for a second one like it
            run = 0;
            return;
        }
        run = 1;
    }
    else
    {
        if(run >= 1 && fabsf(dev) > tol && fabsf(prevDev) > tol && dev * prevDev > 0.f)
            run = 2; // two in a row the same way: a new tempo
        else
            run++;
        prevDev = dev;
    }
    odd               = 0.f;
    known             = true;
    const uint32_t mx = (uint32_t)(div * bars);
    if(run > mx)
        run = mx;
    if(run > kR - 1)
        run = kR - 1;
    period = (float)(at[h] - at[(h - run) & kRm]) / (float)run;

    const float sec = period * isr;
    if(sec > (div == 4 ? 0.18f : 0.2f))
        div = 4;
    else if(sec > (div == 96 ? 0.055f : 0.045f))
        div = 16;
    else
        div = 96;
}
inline float Bar() { return period * (float)div; }
} // namespace tk

// ================================================== long delay + reverb
namespace dl
{
static constexpr uint32_t kLen = 1u << 21, kMask = kLen - 1; // 43 s per side
static float DSY_SDRAM_BSS buf[2][kLen];
static uint32_t            w = 0;
static int32_t             dCur = 96000, dNew = 96000;
static float               xf = 1.f; // tap crossfade on a time change
static Lp1                 damp[2], hp[2];
} // namespace dl

static constexpr float kRevSec = 4.f, kRevDamp = 3500.f;

namespace rv
{
static constexpr uint32_t kDl = 4096, kDm = kDl - 1, kAp = 1024, kAm = kAp - 1;
static float DSY_SDRAM_BSS fdn[2][4][kDl];
static float               apb[2][3][kAp];
static const int kLenL[2][4] = {{1931, 2473, 3011, 3593}, {2011, 2539, 3089, 3671}};
static const int kApL[2][3]  = {{142, 379, 557}, {151, 397, 587}};
static float     fl[2][4], g[4][2], damp = 0.3f;
static uint32_t  t = 0;
} // namespace rv

// ========================================================= mode processors
struct Side
{
    float env1 = 0.f, env2 = 0.f, gPrev = 1.f; // compressor
    Svf   bump;
    Lp1   a, b, lo;
    float dc = 0.f; // DC block + tone of this mode's heat
    Svf   tone;
};
static Side ps[M_COUNT][2];

// coefficients (set in Init)
static float cAtt10, cRel200, cAtt12, cRel150, cAttSlow, cRelSlow, cAtt08, cRel70;
static float aLp180, aLp5k, aLp6k, aLp10k, aDc;
static SvfCoef bumpC;

struct CompSet
{
    float T, R, att, rel;
    bool  opto;
};

// detector per sample, gain per block (interpolated), makeup to kRef
inline void Comp(Side& st, const float* x, float* y, size_t n, const CompSet& c)
{
    const float det = c.opto ? fmaxf(st.env1, 0.8f * st.env2) : st.env1;
    float       gT  = det > c.T ? powf(det / c.T, 1.f / c.R - 1.f) : 1.f;
    const float mk  = kRef > c.T ? fminf(4.f, powf(kRef / c.T, 1.f - 1.f / c.R)) : 1.f;
    gT *= mk;
    const float g0 = st.gPrev, fn = (float)n;
    for(size_t i = 0; i < n; i++)
    {
        const float g = g0 + (gT - g0) * (float)(i + 1) / fn;
        y[i]          = x[i] * g;
        const float a = fabsf(x[i]);
        st.env1 += (a > st.env1 ? c.att : c.rel) * (a - st.env1);
        if(c.opto)
            st.env2 += (a > st.env2 ? cAttSlow : cRelSlow) * (a - st.env2);
    }
    st.gPrev = gT;
}

// d = drive scale (0.5 .. 2.5), rises with the heat
inline void ProcMode(int m, int s, const float* x, float* y, size_t n, float d)
{
    Side&       st = ps[m][s];
    const float sd = sqrtf(d);
    switch(m)
    {
        case M_TUBE: // asymmetric triode: warm even harmonics
        {
            const float g = 3.f * d, b = 0.2f, off = Th(b);
            const float nm = kRef / (Th(g * kRef + b) - off);
            for(size_t i = 0; i < n; i++)
                y[i] = (Th(g * x[i] + b) - off) * nm;
            break;
        }
        case M_TAPE: // soft tape curve + head bump + soft top
        {
            const float g = 2.5f * d, nm = kRef / Th(g * kRef);
            for(size_t i = 0; i < n; i++)
            {
                float v = Th(g * x[i]) * nm, lp, bp;
                st.bump.Run(v, bumpC.a1, bumpC.a2, bumpC.a3, lp, bp);
                v += 0.3f * bp;
                y[i] = st.a.Run(v, aLp10k);
            }
            break;
        }
        case M_GLUE: // VCA bus compressor 4:1 + a touch of clip
        {
            Comp(st, x, y, n, {0.14f / sd, 4.f, cAtt10, cRel200, false});
            const float nm = kRef / Th(1.4f * kRef);
            for(size_t i = 0; i < n; i++)
                y[i] = Th(1.4f * y[i]) * nm;
            break;
        }
        case M_OPTO: // slow program-dependent opto + light tube
        {
            Comp(st, x, y, n, {0.12f / sd, 3.f, cAtt12, cRel150, true});
            const float g = 1.6f, b = 0.1f, off = Th(b);
            const float nm = kRef / (Th(g * kRef + b) - off);
            for(size_t i = 0; i < n; i++)
                y[i] = (Th(g * y[i] + b) - off) * nm;
            break;
        }
        case M_IRON: // transformer: the lows saturate, the highs stay clean
        {
            const float gl = 2.2f * d, gh = 0.7f * d;
            const float nl = kRef / Th(gl * kRef), nh = kRef / Th(gh * kRef);
            for(size_t i = 0; i < n; i++)
            {
                const float l = st.lo.Run(x[i], aLp180), h = x[i] - l;
                y[i]          = Th(gl * l) * nl + Th(gh * h) * nh;
            }
            break;
        }
        case M_PUNCH: // fast smash compressor + clip
        {
            Comp(st, x, y, n, {0.08f / sd, 12.f, cAtt08, cRel70, false});
            const float nm = kRef / Th(1.6f * kRef);
            for(size_t i = 0; i < n; i++)
                y[i] = Th(1.6f * y[i]) * nm;
            break;
        }
        case M_DIODE: // soft diode pair, low-passed before and after (no fizz)
        {
            const float g = 3.f * d, nm = kRef / (1.f - expf(-g * kRef));
            for(size_t i = 0; i < n; i++)
            {
                const float v = st.a.Run(x[i], aLp6k);
                const float c = v >= 0.f ? 1.f - expf(-g * v) : -(1.f - expf(0.8f * g * v)) * 1.1f;
                y[i]          = st.b.Run(c * nm, aLp5k);
            }
            break;
        }
        case M_DUB: // opto into tape, dark
        {
            Comp(st, x, y, n, {0.12f / sd, 3.f, cAtt12, cRel150, true});
            const float g = 2.f * d, nm = kRef / Th(g * kRef);
            for(size_t i = 0; i < n; i++)
                y[i] = st.a.Run(Th(g * y[i]) * nm, aLp6k);
            break;
        }
        default:
            for(size_t i = 0; i < n; i++)
                y[i] = x[i];
            break;
    }
}

// ================================================================= state
static int   cur = 0, prv = 0, zone = 0, pend = 0;
static float xf = 1.f;
static uint32_t settle = 0;

static SvfCoef toneC;
static int     toneCol = -1;

// burst envelope
enum EnvPh : int
{
    E_IDLE,
    E_ATT,
    E_HOLD,
    E_DEC,
};
static int   eph = E_IDLE;
static float env = 0.f, envFrom = 0.f, ramp = 0.f;
static bool  lastGate = false;

// delay send
static float sendSm = 0.f, fbSm = 0.f;
static bool  lastBtn = false;
static float thrMin  = 0.f; // samples a tap keeps the send open (one beat)

static volatile bool  button = false; // full send to the delay
static volatile float showHeat = 0.f, showSend = 0.f, showOut = 0.f, showDel = 0.f,
                      showTick = 0.f, changeShow = 0.f;
static volatile int   showMode = 0;

// ================================================================== setup
inline void Init(float s)
{
    sr  = s;
    isr = 1.f / s;
    cAtt10   = Coef(0.010f);
    cRel200  = Coef(0.200f);
    cAtt12   = Coef(0.012f);
    cRel150  = Coef(0.150f);
    cAttSlow = Coef(0.300f);
    cRelSlow = Coef(1.500f);
    cAtt08   = Coef(0.0008f);
    cRel70   = Coef(0.070f);
    aLp180   = pn::OnePole(180.f, sr);
    aLp5k    = pn::OnePole(5000.f, sr);
    aLp6k    = pn::OnePole(6000.f, sr);
    aLp10k   = pn::OnePole(10000.f, sr);
    aDc      = pn::OnePole(10.f, sr);
    bumpC.Set(90.f, 0.8f);
    nx::Init(sr);
    memset(dl::buf, 0, sizeof(dl::buf));
    memset(rv::fdn, 0, sizeof(rv::fdn));
    memset(rv::apb, 0, sizeof(rv::apb));
    for(int k = 0; k < 2; k++)
        for(int i = 0; i < 4; i++)
            rv::g[i][k] = powf(10.f, -3.f * (float)rv::kLenL[k][i] / (sr * kRevSec));
    rv::damp   = pn::OnePole(kRevDamp, sr);
    tk::period = 0.5f * sr;
    for(int m = 0; m < M_COUNT; m++)
        for(int k = 0; k < 2; k++)
            ps[m][k] = Side();
}

inline void Start(const Controls& c)
{
    zone = (int)pn::Clamp(c.mode * (float)M_COUNT, 0.f, (float)(M_COUNT - 1));
    cur = prv = pend = zone;
    xf            = 1.f;
    if(IsX(cur))
        nx::Reset(cur - X_SAT, kXT[cur - X_SAT]);
}

// =============================================================== process
static float yA[2][64], mainS[2][64], fB[2][64];

// a mode's output, both sides: 100 % processed
inline void Final(int m, AudioHandle::InputBuffer in, float* oL, float* oR, size_t n, float drive,
                  float ax)
{
    float* o[2] = {oL, oR};
    if(IsX(m))
    {
        // REVERSE is fully backwards. DUB and REVERSE have no saturator of
        // their own on the straight path, so they get a tape curve here.
        nx::Run(m - X_SAT, in[0], in[1], yA[0], yA[1], n, kXT[m - X_SAT],
                m == X_REVERSE ? 1.f : ax);
        if(m == X_DUB || m == X_REVERSE)
        {
            const float g = 1.5f * drive, nm = kRef / Th(g * kRef);
            for(int s = 0; s < 2; s++)
                for(size_t i = 0; i < n; i++)
                    yA[s][i] = Th(g * yA[s][i]) * nm;
        }
    }
    else
        for(int s = 0; s < 2; s++)
            ProcMode(m, s, in[s], yA[s], n, drive);
    for(int s = 0; s < 2; s++)
    {
        Side& st = ps[m][s];
        for(size_t i = 0; i < n; i++)
        {
            float y = yA[s][i], lp, bp;
            st.dc += aDc * (y - st.dc);
            st.tone.Run(y - st.dc, toneC.a1, toneC.a2, toneC.a3, lp, bp);
            o[s][i] = lp;
        }
    }
}

inline void Process(const Controls& c, AudioHandle::InputBuffer in, AudioHandle::OutputBuffer out, size_t size)
{
    const size_t n  = size > 64 ? 64 : size;
    const float  fn = (float)n;
    const int    row = c.row < 0 ? 0 : (c.row > 2 ? 2 : c.row);
    const int    col = c.col < 0 ? 0 : (c.col > 2 ? 2 : c.col);

    // ---- K0: mode, settles 30 ms, 30 ms crossfade (the delay is not touched)
    {
        const int z = pn::Zone(c.mode, M_COUNT, zone);
        if(z != pend)
            pend = z, settle = 0;
        else if(settle < 0x10000000u)
            settle += (uint32_t)n;
        if(settle >= (uint32_t)(0.03f * sr) && pend != cur && xf >= 1.f)
        {
            prv = cur;
            cur = pend;
            xf  = 0.f;
            for(int k = 0; k < 2; k++)
                ps[cur][k] = Side();
            if(IsX(cur))
                nx::Reset(cur - X_SAT, kXT[cur - X_SAT]);
            changeShow = 1.f;
        }
    }
    const float xf0 = xf;
    xf              = fminf(1.f, xf + fn / (0.03f * sr));

    static const int kBars[3] = {1, 4, 8};
    const int        bars     = kBars[row];

    // ---- burst envelope: attack always completes, holds while the gate
    // is high, then decays. Retrigger starts from where it is.
    {
        const bool  g   = c.gate;
        const float tA  = 0.003f * powf(333.f, pn::Clamp(c.att, 0.f, 1.f));
        const float tD  = 0.02f * powf(200.f, pn::Clamp(c.dec, 0.f, 1.f));
        if(g && !lastGate)
        {
            eph = E_ATT, envFrom = env, ramp = 0.f;
            tk::Tick(bars);
            showTick = 1.f;
        }
        lastGate = g;
        switch(eph)
        {
            case E_ATT:
                ramp += fn / (tA * sr);
                if(ramp >= 1.f)
                    ramp = 1.f, eph = g ? E_HOLD : E_DEC;
                env = envFrom + (1.f - envFrom) * ramp * ramp * (3.f - 2.f * ramp);
                break;
            case E_HOLD:
                env = 1.f;
                if(!g)
                    eph = E_DEC;
                break;
            case E_DEC:
                env *= expf(-4.6f * fn / (tD * sr));
                if(env < 1e-4f)
                    env = 0.f, eph = E_IDLE;
                break;
            default: env = 0.f; break;
        }
    }
    tk::now += (uint32_t)n;

    // ---- drive (K1) + burst (K2)
    const float bst   = c.burst * c.burst * env;
    const float drive = pn::Clamp(0.5f + 2.5f * c.drive * c.drive + 2.f * bst, 0.5f, 4.f);
    const float ax    = pn::Clamp(0.2f + 0.6f * c.drive + 0.6f * bst, 0.f, 1.f); // 9in1 AMOUNT
    showHeat          = (drive - 0.5f) / 3.5f;
    showMode          = cur;

    // ---- tone of the heat (SW1)
    if(col != toneCol)
    {
        static const float kHz[3] = {3000.f, 7000.f, 18000.f};
        toneC.Set(kHz[col], 0.6f);
        toneCol = col;
    }

    // ---- delay time: whole bars of ticks, the tap crossfades to a new time
    const float bar = tk::Bar();
    {
        float t = bar * (float)bars;
        while(t > (float)(dl::kLen - 64))
            t *= 0.5f; // very slow tempo: stay on the grid
        const int32_t tgt = (int32_t)(t + 0.5f);
        if(dl::xf >= 1.f && (tgt > dl::dCur + 48 || tgt < dl::dCur - 48))
            dl::dNew = tgt, dl::xf = 0.f;
    }

    // ---- send: K5, or the button = full (a tap = one beat)
    const float s0 = sendSm;
    {
        const bool b = button;
        if(b && !lastBtn)
            thrMin = 0.25f * bar;
        lastBtn          = b;
        const bool  open = b || thrMin > 0.f;
        if(thrMin > 0.f)
            thrMin -= fn;
        const float k    = open ? 1.f : c.send * c.send;
        sendSm += (k - sendSm) * (1.f - expf(-fn / (0.012f * sr)));
        showSend = sendSm;
    }
    const float fb0 = fbSm;
    fbSm += (0.98f * pn::Clamp(c.fb, 0.f, 1.f) - fbSm) * (1.f - expf(-fn / (0.05f * sr)));
    static const float aDelDamp = pn::OnePole(6000.f, sr);
    static const float aDelHp   = pn::OnePole(50.f, sr);

    // ---- each mode gives its final signal, crossfaded
    nx::Capture(in[0], in[1], n);
    Final(cur, in, mainS[0], mainS[1], n, drive, ax);
    if(xf0 < 1.f)
    {
        Final(prv, in, fB[0], fB[1], n, drive, ax);
        for(size_t i = 0; i < n; i++)
        {
            const float k = xf0 + (xf - xf0) * (float)(i + 1) / fn;
            for(int s = 0; s < 2; s++)
                mainS[s][i] = fB[s][i] + (mainS[s][i] - fB[s][i]) * k;
        }
    }
    // echo rings of colours that are off get the input (fresh when they start)
    for(int m = X_DUB; m <= X_TAPE; m++)
        if(m != cur && !(xf0 < 1.f && m == prv))
            nx::Feed(m - X_SAT, in[0], in[1], n);
    nx::Advance(n);

    // ---- delay + reverb + output
    float pk = 0.f, dpk = 0.f;
    for(size_t i = 0; i < n; i++)
    {
        const float f    = (float)(i + 1) / fn;
        const float send = s0 + (sendSm - s0) * f;
        const float fbk  = fb0 + (fbSm - fb0) * f;
        // delay taps (crossfade on a time change)
        const float k = dl::xf;
        for(int s = 0; s < 2; s++)
        {
            const float* b   = dl::buf[s];
            float        del = b[(dl::w - (uint32_t)dl::dCur) & dl::kMask];
            if(k < 1.f)
                del += (b[(dl::w - (uint32_t)dl::dNew) & dl::kMask] - del) * k;
            const float x  = mainS[s][i];
            const float sx = x * send;
            // delay: each repeat a little darker, soft limit in the loop
            float fb = dl::damp[s].Run(del * fbk, aDelDamp);
            fb -= dl::hp[s].Run(fb, aDelHp);
            dl::buf[s][dl::w & dl::kMask] = sx + pn::LoopClip(fabsf(fb) < 1e-9f ? 0.f : fb);
            // reverb: input diffusers + 4-line FDN
            float d4[4];
            for(int j = 0; j < 4; j++)
                d4[j] = rv::fdn[s][j][(rv::t - (uint32_t)rv::kLenL[s][j]) & rv::kDm];
            float v = 0.5f * (0.4f * sx + 0.6f * del);
            for(int a = 0; a < 3; a++)
            {
                float*      ab = rv::apb[s][a];
                const float z  = ab[(rv::t - (uint32_t)rv::kApL[s][a]) & rv::kAm];
                const float u  = v + 0.6f * z;
                ab[rv::t & rv::kAm] = u;
                v                   = z - 0.6f * u;
            }
            const float a0 = d4[0] + d4[1], b0 = d4[0] - d4[1], c0 = d4[2] + d4[3], e0_ = d4[2] - d4[3];
            const float h[4] = {0.5f * (a0 + c0), 0.5f * (b0 + e0_), 0.5f * (a0 - c0), 0.5f * (b0 - e0_)};
            static const float kSg[4] = {1.f, -1.f, 1.f, -1.f};
            for(int j = 0; j < 4; j++)
            {
                rv::fl[s][j] += rv::damp * (h[j] - rv::fl[s][j]);
                const float u = v * kSg[j] + rv::g[j][s] * rv::fl[s][j];
                rv::fdn[s][j][rv::t & rv::kDm] = fabsf(u) < 1e-9f ? 0.f : u;
            }
            const float rev = 0.7f * (d4[0] - d4[1] + d4[2] - d4[3]);
            const float o   = x + 0.85f * del + 0.75f * rev;
            pk              = fmaxf(pk, fabsf(o));
            dpk             = fmaxf(dpk, fabsf(del));
            out[s][i]       = fabsf(o) < 2e-6f ? 0.f : pn::Lim(o);
        }
        dl::w++;
        rv::t++;
        if(dl::xf < 1.f)
        {
            dl::xf += 1.f / (0.05f * sr);
            if(dl::xf >= 1.f)
                dl::xf = 1.f, dl::dCur = dl::dNew;
        }
    }
    showOut = fmaxf(pk, showOut * 0.97f);
    showDel = fmaxf(dpk, showDel * 0.97f);
    showTick *= 0.997f;
    changeShow *= 0.995f;
}

// ================================================================== LEDs
static const float kCol[M_COUNT][3] = {
    {1.0f, 0.35f, 0.0f}, // TUBE   amber
    {1.0f, 0.6f, 0.15f}, // TAPE   warm orange
    {0.0f, 1.0f, 0.3f},  // GLUE   green
    {0.6f, 0.0f, 1.0f},  // OPTO   violet
    {0.5f, 0.5f, 0.6f},  // IRON   steel
    {1.0f, 0.0f, 0.0f},  // PUNCH  red
    {1.0f, 1.0f, 0.0f},  // DIODE  yellow
    {0.0f, 0.4f, 1.0f},  // DUB    blue
    // 9in1 colours: their 9in1 LED colours
    {1.0f, 0.2f, 0.05f}, // 9SAT      red-orange
    {1.0f, 0.8f, 0.0f},  // 9CONTOUR  yellow
    {0.0f, 0.8f, 0.7f},  // 9COMP     teal
    {0.5f, 1.0f, 0.0f},  // 9GRIT     lime
    {0.5f, 0.0f, 1.0f},  // 9DUB      violet
    {1.0f, 0.45f, 0.1f}, // 9TAPE     warm orange
    {0.0f, 0.0f, 1.0f},  // 9REVERSE  blue
};

// LED 0 mode, LED 1 drive (+ burst), LED 2 delay (blue = send, cyan = repeats,
// white blink = a tick), LED 3 output level
inline void Leds(LedOut& l)
{
    const float* p  = kCol[showMode];
    const float  b0 = fminf(0.4f + 0.6f * changeShow, 1.f);
    l.Set(0, p[0] * b0, p[1] * b0, p[2] * b0);
    const float h = fminf(0.05f + showHeat, 1.f);
    l.Set(1, h, 0.25f * h * h, 0.f);
    const float t = 0.3f * showTick;
    l.Set(2, t, fminf(t + 0.8f * showDel, 1.f), fminf(0.04f + t + showSend + 0.5f * showDel, 1.f));
    const float a = fminf(showOut * 1.2f, 1.f);
    l.Set(3, a * a, a * a * 0.45f, 0.f);
}

} // namespace hd
