// EnvFxEngine.h - ENV FX (VersioBeatMidiEnvFx9in1): the 9in1 idea with the
// LPG replaced by an ENV VCA (envelope + amp) and a reverb on every mode.
// K0 picks one of nine colours after the VCA, Plaits style; every knob does
// the same job in every mode:
//
//   IN L/R ─► ENV VCA ─► COLOUR (K0) ─► + REVERB (K6) ─► limiter ─► OUT L/R
//   (IN R unpatched = IN L)
//
//   K0 MODE (+ CV 1)  SAT CONTOUR COMP GRIT DUB TAPE REVERSE BENDER SLICER
//   K1 ATTACK         0.5 ms .. 4 s
//   K2 DECAY          2 ms .. 8 s (the release in ASR)
//   K3 TIME           the colour's time: echo time / chunk / step (clocked =
//                     beat divisions), or its frequency in the static modes
//   K4 LEVEL (+ CV 5) the VCA's resting level: CCW = closed (silent until a
//                     trigger), CW = always open
//   K5 AMOUNT         how much colour: CCW = clean in EVERY mode
//   K6 REVERB         CCW dry .. CW a long, dark wash (0.6 .. 6 s)
// SWITCHES  SW0 = envelope AD | ASR | LOOP;  SW1 = trigger GATE | BEAT | AUDIO
//
// Mode change: K0 has to sit in a new zone for 40 ms, then the old colour
// fades out while the new one fades in, over 0.5 s (or half a beat when a
// beat is known, at least 0.12 s). Both run during the fade; if the audio
// callback load goes over 80 % the fade runs 4x faster. No buffer is ever
// cleared at a mode change: every delay line is written all the time (also
// while its mode is off), so a mode starts with fresh audio in it (DUB and
// TAPE even echo what you played just before). Reverb is shared, its tail
// rides over every change.
#pragma once
#include "daisy_seed.h"
#include <string.h>
#include <math.h>
#include "Panel.h"
#include "BeatTracker.h"

namespace efx
{
using namespace daisy;

static float sr = 48000.f, isr = 1.f / 48000.f;

enum Mode : int
{
    M_SAT,
    M_CONTOUR,
    M_COMP,
    M_GRIT,
    M_DUB,
    M_TAPE,
    M_REVERSE,
    M_BENDER,
    M_SLICER,
    M_COUNT,
};

// ------------------------------------------------- from the firmware ----
static volatile bool     button   = false;
static volatile int      midiHeld = 0; // USB MIDI notes down
static volatile uint32_t midiReq  = 0; // note-on counter (retrigger)
static uint32_t          midiSeen = 0;
static volatile float    cpuLoad  = 0.f; // load of the last audio block

// UI read-out
static volatile float showEnv = 0.f, showGain = 0.f, trigShow = 0.f;
static volatile float showXf = 1.f;
static volatile int   showRow = 0, showCol = 0, showCur = 0, showOld = -1;
static volatile bool  showNorm = false, showFast = false;

// ------------------------------------------------------------ helpers ---
inline float FSin(float ph) // sin(2 pi ph), ph 0..1
{
    const float u = 2.f * ph - 1.f;
    float       y = 4.f * u * (1.f - fabsf(u));
    y             = 0.775f * y + 0.225f * y * fabsf(y);
    return -y;
}
inline float Coef(float sec) { return expf(-1.f / (fmaxf(sec, 1e-4f) * sr)); }

static pn::Rng rng;

// ---------------------------------------------------------- envelope ----
enum Stage
{
    S_IDLE,
    S_ATT,
    S_DEC,
    S_SUS,
};
static int      eStage = S_IDLE;
static float    eV = 0.f, eLevel = 0.f;
static bool     eGateWas = false;
static float    aF = 0.f, aS = 0.f; // AUDIO followers
static bool     aGate   = false;
static uint32_t sinceOn = 0;

// ------------------------------------------------------------ buffers ---
// capture ring: the VCA output, always written (REVERSE, BENDER, SLICER)
static constexpr uint32_t kCap = 1u << 19, kCapM = kCap - 1; // 10.9 s
static float DSY_SDRAM_BSS capL[kCap];
static float DSY_SDRAM_BSS capR[kCap];
static uint32_t            capW = 0; // next write index

// echo rings (DUB, TAPE): always written, with feedback while playing
static constexpr uint32_t kEcho = 1u << 17, kEchoM = kEcho - 1; // 2.7 s
static float DSY_SDRAM_BSS dubL[kEcho];
static float DSY_SDRAM_BSS dubR[kEcho];
static float DSY_SDRAM_BSS tapL[kEcho];
static float DSY_SDRAM_BSS tapR[kEcho];
// TAPE warble head (the dry signal through a wobbling short tape)
static constexpr uint32_t kWar = 4096, kWarM = kWar - 1;
static float DSY_SDRAM_BSS warL[kWar];
static float DSY_SDRAM_BSS warR[kWar];
static uint32_t            echoW = 0;

// reverb: 2 allpasses per side into a 4-line Hadamard FDN, damped
static constexpr uint32_t kDl = 4096, kDm = kDl - 1, kAp = 512, kAm = kAp - 1;
static float DSY_SDRAM_BSS fdnBuf[4][kDl];
static float DSY_SDRAM_BSS apBuf[4][kAp];
static const int kFdnLen[4] = {1559, 1907, 2341, 2851}; // @ 48 kHz
static const int kApLen[4]  = {147, 431, 163, 467};
static int       fdnLen[4], apLen[4];
static float     fdnLp[4];
static uint32_t  fdnW = 0, apW = 0;
static float     fdnG[4], dampC = 0.5f, verbFor = -1.f, verbWet = 0.f;

// ---------------------------------------------------------- beat time ---
// clocked divisions in beats; free-running ranges in seconds
static const float kEchoDiv[8] = {0.25f, 0.3333f, 0.5f, 0.6667f, 0.75f, 1.f, 1.5f, 2.f};
static const float kStepDiv[8] = {0.125f, 0.16667f, 0.25f, 0.3333f, 0.5f, 0.6667f, 0.75f, 1.f};
static int         zEcho = 4, zStep = 4, zRev = 4;
inline bool        Synced() { return bt::st.source != bt::SRC_FREE; }
inline float       BeatTime(float t, const float* div, int& z, float lo, float hi)
{
    if(Synced())
        return bt::st.period * div[pn::Zone(t, 8, z)];
    return lo * powf(hi / lo, t) * sr;
}

// ------------------------------------------------------ colour state ----
// SAT
static float satDcX[2], satDcY[2], satLp1[2], satLp2[2];
// CONTOUR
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
// COMP
static float compEnv = 0.f;
// GRIT
static float gritS[2];
static int   gritN = 0;
// DUB
static float dubD = 12000.f, dubHp[2], dubLp[2];
// TAPE
static float tapD = 12000.f, tapLp[2], wowPh = 0.f, flPh = 0.f;
static float dropG = 1.f, dropT = 1.f;
static int   dropN = 0;
// REVERSE: two heads per channel, each with its own chunk length
static float revPh[2], revT[2];

// BENDER / SLICER: playback heads on the capture ring
struct Head
{
    bool     live = true;
    bool     loop = false;
    bool     rev  = false;
    uint32_t base = 0;
    float    pos = 0.f, len = 1.f, spd = 1.f, slope = 0.f;
};
inline void HeadRead(Head& h, uint32_t now, float& L, float& R)
{
    if(h.live)
    {
        L = capL[now & kCapM];
        R = capR[now & kCapM];
        return;
    }
    const float p  = h.pos;
    float       rp = h.rev ? h.len - 1.f - p : p;
    if(rp < 0.f)
        rp = 0.f;
    L = pn::ReadAt(capL, kCapM, h.base, rp);
    R = pn::ReadAt(capR, kCapM, h.base, rp);
    if(h.loop) // 1.3 ms edge window where a repeat wraps
    {
        const float w = fminf(1.f, fminf(p, h.len - p) * (1.f / 64.f));
        L *= w;
        R *= w;
    }
    h.pos += h.spd;
    h.spd = fmaxf(0.f, h.spd + h.slope);
    if(h.loop && h.pos >= h.len)
        h.pos -= h.len;
}
// a head plus the one it replaced, crossfaded over 2 ms
struct Deck
{
    Head cur, prev;
    int  xfN = 0;
    void Set(const Head& h)
    {
        prev = cur;
        cur  = h;
        xfN  = 96;
    }
    void Read(uint32_t now, float& L, float& R)
    {
        HeadRead(cur, now, L, R);
        if(xfN > 0)
        {
            float      pl, pr;
            const float x = (float)xfN * (1.f / 96.f);
            HeadRead(prev, now, pl, pr);
            L += (pl - L) * x;
            R += (pr - R) * x;
            xfN--;
        }
    }
};
static Deck benDeck, slcDeck;
static float benHold[2], benStep = 0.f;
static int   benHoldN = 1, benHoldC = 0;

// the step clock (shared by BENDER and SLICER): 8 steps a loop
static uint32_t stepAt[8];  // capture index where step k last started
static int      stepK    = 0;
static uint32_t stepEl   = 0;    // samples since the step started
static float    stepLen  = 12000.f;
static int      stepSn   = -1;   // clocked step number (change = boundary)
static uint32_t loopCnt  = 0;
struct Gene
{
    float dev, slice, rev, rat, ratN;
};
static Gene gene[8];

static float lastT = 0.5f; // TIME of the last block

// --------------------------------------------------------- mode fade ----
static int      mCur = M_SAT, mOld = -1, mPend = M_SAT, mZone = 0;
static uint32_t mSettle = 0;
static float    xf = 1.f, xfSt = 0.f;

// ----------------------------------------------------------- reverb ----
inline float Ap(int i, float x)
{
    const float g = 0.6f;
    const float d = apBuf[i][(apW - (uint32_t)apLen[i]) & kAm];
    const float v = x + g * d;
    apBuf[i][apW & kAm] = v;
    return d - g * v;
}

inline void Verb(float* L, float* R, size_t n, float r)
{
    if(fabsf(r - verbFor) > 0.002f)
    {
        verbFor          = r;
        const float rt60 = 0.6f * powf(10.f, r);
        for(int i = 0; i < 4; i++)
            fdnG[i] = powf(10.f, -3.f * (float)fdnLen[i] / (sr * rt60));
        dampC = pn::OnePole(9000.f - 5500.f * r, sr);
    }
    // wet glides per block (no zipper on K6)
    const float wT = 0.85f * sqrtf(r);
    const float w0 = verbWet, ws = (wT - w0) / (float)n;
    verbWet        = wT;
    for(size_t i = 0; i < n; i++)
    {
        float d[4];
        for(int k = 0; k < 4; k++)
            d[k] = fdnBuf[k][(fdnW - (uint32_t)fdnLen[k]) & kDm];
        const float a = d[0] + d[1], b = d[0] - d[1];
        const float e = d[2] + d[3], f = d[2] - d[3];
        const float h[4]
            = {0.5f * (a + e), 0.5f * (b + f), 0.5f * (a - e), 0.5f * (b - f)};
        const float iL = Ap(1, Ap(0, L[i])) * 0.5f;
        const float iR = Ap(3, Ap(2, R[i])) * 0.5f;
        apW++;
        const float in4[4] = {iL, iR, iL, -iR};
        for(int k = 0; k < 4; k++)
        {
            fdnLp[k] += dampC * (h[k] - fdnLp[k]);
            float v = in4[k] + fdnG[k] * fdnLp[k];
            fdnBuf[k][fdnW & kDm] = fabsf(v) < 1e-9f ? 0.f : v;
        }
        fdnW++;
        const float w = w0 + ws * (float)(i + 1);
        L[i] += w * (d[0] + d[2]);
        R[i] += w * (d[1] + d[3]);
    }
}

// ---------------------------------------------------- mode start state ---
inline void RollGene(int k)
{
    gene[k] = {rng.F(), rng.F(), rng.F(), rng.F(), rng.F()};
}

inline void Reset(int m)
{
    switch(m)
    {
        case M_SAT:
            for(int c = 0; c < 2; c++)
                satDcX[c] = satDcY[c] = satLp1[c] = satLp2[c] = 0.f;
            break;
        case M_CONTOUR:
            for(int c = 0; c < 2; c++)
                csLo[c] = csMid[c] = csHi[c] = BqS();
            break;
        case M_COMP: compEnv = 0.f; break;
        case M_GRIT:
            gritS[0] = gritS[1] = 0.f;
            gritN               = 0;
            break;
        case M_DUB:
            dubHp[0] = dubHp[1] = dubLp[0] = dubLp[1] = 0.f;
            dubD = pn::Clamp(BeatTime(lastT, kEchoDiv, zEcho, 0.04f, 1.2f), 64.f,
                             (float)kEcho - 4096.f); // no glide at the start
            break;
        case M_TAPE:
            tapLp[0] = tapLp[1] = 0.f;
            tapD = pn::Clamp(BeatTime(lastT, kEchoDiv, zEcho, 0.04f, 1.2f), 64.f,
                             (float)kEcho - 4096.f);
            dropG = dropT = 1.f;
            dropN         = 0;
            break;
        case M_REVERSE:
            revPh[0] = 0.f;
            revPh[1] = 0.5f * revT[0];
            revT[1]  = revT[0];
            break;
        case M_BENDER:
            benDeck  = Deck();
            benHoldN = 1;
            benStep  = 0.f;
            break;
        case M_SLICER: slcDeck = Deck(); break;
        default: break;
    }
}

inline void Clear()
{
    memset(capL, 0, sizeof(capL));
    memset(capR, 0, sizeof(capR));
    memset(dubL, 0, sizeof(dubL));
    memset(dubR, 0, sizeof(dubR));
    memset(tapL, 0, sizeof(tapL));
    memset(tapR, 0, sizeof(tapR));
    memset(warL, 0, sizeof(warL));
    memset(warR, 0, sizeof(warR));
    memset(fdnBuf, 0, sizeof(fdnBuf));
    memset(apBuf, 0, sizeof(apBuf));
    for(int i = 0; i < 4; i++)
        fdnLp[i] = 0.f;
    eStage = S_IDLE;
    eV     = 0.f;
    aF = aS = 0.f;
    aGate   = false;
    for(int k = 0; k < 8; k++)
        stepAt[k] = 0;
    for(int m = 0; m < M_COUNT; m++)
        Reset(m);
}

inline void Init(float s)
{
    sr  = s;
    isr = 1.f / s;
    const float k = sr / 48000.f;
    for(int i = 0; i < 4; i++)
    {
        fdnLen[i] = (int)((float)kFdnLen[i] * k);
        apLen[i]  = (int)((float)kApLen[i] * k);
        if(fdnLen[i] > (int)kDm)
            fdnLen[i] = (int)kDm;
        if(apLen[i] > (int)kAm)
            apLen[i] = (int)kAm;
    }
    verbFor = -1.f;
    revT[0] = revT[1] = 0.25f * sr;
    rng.s   = 0x5EED1234u;
    for(int g = 0; g < 8; g++)
        RollGene(g);
    Clear();
}

// boot: start in the mode K0 points at, no fade
inline void Activate(const Panel& p)
{
    mZone = (int)(p.k[0] * (float)M_COUNT);
    mZone = mZone >= M_COUNT ? M_COUNT - 1 : mZone;
    mCur = mPend = mZone;
    mOld         = -1;
    xf           = 1.f;
    midiSeen     = midiReq;
    midiHeld     = 0;
    eLevel       = p.k[4];
    Reset(mCur);
}

// ------------------------------------------------------- step clock ----
inline void OnStep(int k, float a, uint32_t now)
{
    // ---- SLICER: per-step genes against AMOUNT (more AMOUNT = more steps
    // deviate, the same ones every loop)
    {
        const Gene& g = gene[k];
        Head        h;
        if(g.dev < a * 0.9f)
        {
            int j = (int)(g.slice * 7.99f);
            if(j == k)
                j = (j + 3) & 7;
            h.live = false;
            h.base = stepAt[j];
            h.len  = stepLen;
            h.rev  = g.rev < a * 0.5f;
        }
        if(g.rat < a * 0.4f)
        {
            static const float kRat[3] = {2.f, 3.f, 4.f};
            if(h.live) // ratchet the step being recorded right now
            {
                h.live = false;
                h.base = now;
                h.rev  = false;
            }
            h.len  = stepLen / kRat[(int)(g.ratN * 2.99f)];
            h.loop = true;
        }
        slcDeck.Set(h);
        if(k == 0 && (++loopCnt & 3) == 0)
            RollGene((int)(rng.Next() & 7)); // one step changes every 4 loops
    }
    // ---- BENDER: with chance AMOUNT the step grabs the last bit of audio
    // and loops it, bent: repeat, octave down / up, reverse or tape stop,
    // sometimes decimated
    {
        Head h;
        benHoldN = 1;
        if(rng.F() < a * 0.85f)
        {
            static const float kDiv[4] = {1.f, 2.f, 4.f, 8.f};
            int                di      = (int)(rng.F() * (1.f + 3.f * a));
            di                         = di > 3 ? 3 : di;
            h.live                     = false;
            h.loop                     = true;
            h.len                      = fmaxf(256.f, stepLen / kDiv[di]);
            h.base                     = now - (uint32_t)h.len;
            const float r              = rng.F();
            if(r < 0.35f)
                h.spd = 1.f;
            else if(r < 0.55f)
                h.spd = 0.5f;
            else if(r < 0.7f)
                h.spd = 2.f;
            else if(r < 0.85f)
                h.rev = true;
            else
                h.slope = -1.f / fmaxf(stepLen, 1.f); // stops by the step end
            if(rng.F() < a * 0.6f)
            {
                benHoldN = 2 + (int)(rng.F() * 10.f * a);
                benStep  = exp2f(-(3.f + 6.f * rng.F()));
            }
        }
        benDeck.Set(h);
    }
}

// once per block, before the colours: step boundaries of this block
// (sample index or -1). Only one boundary per block can happen (8 samples).
inline int StepClock(float t, float a, size_t n)
{
    const bool sync = Synced();
    float      div  = kStepDiv[pn::Zone(t, 8, zStep)];
    if(sync)
        stepLen = bt::st.period * div;
    else
        stepLen = 0.04f * powf(15.f, t) * sr;
    stepLen = pn::Clamp(stepLen, 512.f, (float)kCap / 10.f);
    int at  = -1;
    for(size_t i = 0; i < n; i++)
    {
        bool edge = false;
        if(sync)
        {
            float tot = (float)(bt::st.beat % 48) + bt::st.phase
                        + bt::st.inc * (float)i;
            if(tot >= 48.f)
                tot -= 48.f;
            const int sn = (int)(tot / div);
            if(sn != stepSn)
            {
                edge   = true;
                stepSn = sn;
                stepK  = sn & 7;
            }
        }
        else
        {
            stepSn = -1;
            if((float)stepEl >= stepLen)
            {
                edge  = true;
                stepK = (stepK + 1) & 7;
            }
        }
        if(edge && at < 0)
        {
            at            = (int)i;
            stepEl        = 0;
            stepAt[stepK] = capW + (uint32_t)i;
            OnStep(stepK, a, capW + (uint32_t)i);
        }
        stepEl++;
    }
    return at;
}

// ---------------------------------------------------------- colours ----
// in: the VCA output (x), out: y. t = TIME, a = AMOUNT. "on" = the mode is
// playing (cur or fading old); echo modes that are off only get written.
inline void Colour(int m, const float* xL, const float* xR, float* yL, float* yR,
                   size_t n, float t, float a)
{
    switch(m)
    {
        case M_SAT:
        {
            // asymmetric tube: unity small-signal gain; then TIME = tone
            const float drive = 1.f + 11.f * a * a, tb = 0.25f;
            const float th = tanhf(tb);
            const float tN = 1.f / (drive * (1.f - th * th));
            const float fc = powf(20000.f, 1.f - a) * powf(800.f * powf(25.f, t), a);
            const float c  = pn::OnePole(fminf(fc, 0.45f * sr), sr);
            const float trim = 1.f / (1.f + 0.6f * a);
            const float mixA = fminf(1.f, 5.f * a); // CCW = clean
            const float* x[2] = {xL, xR};
            float*       y[2] = {yL, yR};
            for(int ch = 0; ch < 2; ch++)
                for(size_t i = 0; i < n; i++)
                {
                    float v = (tanhf(drive * x[ch][i] + tb) - th) * tN;
                    const float o = v - satDcX[ch] + 0.999f * satDcY[ch];
                    satDcX[ch] = v, satDcY[ch] = o;
                    satLp1[ch] += c * (o - satLp1[ch]);
                    satLp2[ch] += c * (satLp1[ch] - satLp2[ch]);
                    y[ch][i] = x[ch][i] + (satLp2[ch] * trim - x[ch][i]) * mixA;
                }
            break;
        }
        case M_CONTOUR:
        {
            // smile EQ, AMOUNT = depth, TIME = scoop 300 Hz .. 3 kHz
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
                };
                design(cqLo, 0, 110.f, 8.f * a, 0.7f);
                design(cqMid, 1, 300.f * powf(10.f, t), -8.f * a, 0.8f);
                design(cqHi, 2, 5000.f, 6.f * a, 0.7f);
            }
            const float trim = 1.f / (1.f + 0.6f * a);
            for(size_t i = 0; i < n; i++)
            {
                yL[i] = csHi[0].Run(cqHi, csMid[0].Run(cqMid, csLo[0].Run(cqLo, xL[i])))
                        * trim;
                yR[i] = csHi[1].Run(cqHi, csMid[1].Run(cqMid, csLo[1].Run(cqLo, xR[i])))
                        * trim;
            }
            break;
        }
        case M_COMP:
        {
            // AMOUNT = squash (threshold 0 .. -30 dB, 4:1), TIME = release
            const float thr   = -30.f * a;
            const float slope = 0.75f;
            const float make  = powf(10.f, -thr * slope * 0.55f / 20.f);
            const float cA    = 1.f - expf(-1.f / (0.003f * sr));
            const float cR    = 1.f - expf(-1.f / (0.04f * powf(25.f, t) * sr));
            for(size_t i = 0; i < n; i++)
            {
                const float v = fmaxf(fabsf(xL[i]), fabsf(xR[i]));
                compEnv += (v > compEnv ? cA : cR) * (v - compEnv);
                float g = make;
                if(compEnv > 1e-6f)
                {
                    const float over = 6.0206f * log2f(compEnv) - thr;
                    if(over > 0.f)
                        g *= exp2f(-over * slope * 0.16609640f);
                }
                yL[i] = xL[i] * g;
                yR[i] = xR[i] * g;
            }
            break;
        }
        case M_GRIT:
        {
            // AMOUNT = bits 16 -> 4 (and how much TIME decimates),
            // TIME = sample rate 48 kHz -> 2 kHz
            const float step = exp2f(-(15.f - 11.f * a));
            const int   hold = 1 + (int)(t * t * 23.f * a + 0.5f);
            for(size_t i = 0; i < n; i++)
            {
                if(gritN == 0) // mid-tread: silence stays silent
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
        case M_DUB:
        {
            // ping-pong echo, dark and saturated in the loop
            const float dT = pn::Clamp(BeatTime(t, kEchoDiv, zEcho, 0.04f, 1.2f), 64.f,
                                       (float)kEcho - 4096.f);
            const float gl = pn::OnePole(0.6f, sr); // tape-like glide on TIME
            const float fb = 0.3f + 0.6f * a;
            const float hp = pn::OnePole(110.f, sr);
            const float lp = pn::OnePole(2600.f - 1200.f * a, sr);
            const float wet = fminf(1.f, 2.f * a) * 0.75f;
            for(size_t i = 0; i < n; i++)
            {
                dubD += gl * (dT - dubD);
                const uint32_t w  = echoW + (uint32_t)i;
                const float    rL = pn::ReadFrac(dubL, kEchoM, w, dubD);
                const float    rR = pn::ReadFrac(dubR, kEchoM, w, dubD);
                float          f[2] = {rR, rL}; // crossed: ping-pong
                for(int c = 0; c < 2; c++)
                {
                    dubHp[c] += hp * (f[c] - dubHp[c]);
                    dubLp[c] += lp * (f[c] - dubHp[c] - dubLp[c]);
                    f[c] = tanhf(dubLp[c] * fb);
                    if(fabsf(f[c]) < 1e-9f)
                        f[c] = 0.f;
                }
                dubL[w & kEchoM] = 0.5f * (xL[i] + xR[i]) + f[0];
                dubR[w & kEchoM] = f[1];
                yL[i]            = xL[i] + wet * rL;
                yR[i]            = xR[i] + wet * rR;
            }
            break;
        }
        case M_TAPE:
        {
            // tape mangler: the dry signal goes through a short wobbling
            // tape (slow wow, a hint of flutter), plus a saturated echo with
            // dropouts as the tape gets worn (AMOUNT)
            const float dT = pn::Clamp(BeatTime(t, kEchoDiv, zEcho, 0.04f, 1.2f), 64.f,
                                       (float)kEcho - 4096.f);
            const float gl    = pn::OnePole(0.6f, sr);
            const float fb    = 0.15f + 0.6f * a;
            const float lp    = pn::OnePole(7000.f - 4500.f * a, sr);
            const float wet   = fminf(1.f, 2.f * a) * 0.7f;
            const float warM  = fminf(1.f, 2.f * a); // dry -> warbled dry
            const float wowS  = a * a * 0.004f * sr;
            const float flS   = a * a * 0.0003f * sr;
            const float drv   = 1.f + 2.5f * a;
            const float drN   = 1.f / tanhf(drv * 0.5f) * 0.5f;
            const float wInc = 0.31f * isr, fInc = 4.7f * isr;
            // worn tape: dropouts, more often with AMOUNT above 55 %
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
                // warble head: 2 ms + the wobble
                warL[w & kWarM]  = xL[i];
                warR[w & kWarM]  = xR[i];
                const float wd   = 1.f + (0.002f * sr + mod) * warM;
                const float hL   = pn::ReadFrac(warL, kWarM, w, wd);
                const float hR   = pn::ReadFrac(warR, kWarM, w, wd);
                const float dL   = xL[i] + (hL - xL[i]) * warM;
                const float dR   = xR[i] + (hR - xR[i]) * warM;
                // echo head, R a little later (width)
                const float rL = pn::ReadFrac(tapL, kEchoM, w, tapD + mod);
                const float rR = pn::ReadFrac(tapR, kEchoM, w, tapD * 1.015f + mod + 29.f);
                tapLp[0] += lp * (rL - tapLp[0]);
                tapLp[1] += lp * (rR - tapLp[1]);
                const float fL = pn::LoopClip(tapLp[0] * fb);
                const float fR = pn::LoopClip(tapLp[1] * fb);
                tapL[w & kEchoM] = xL[i] + (fabsf(fL) < 1e-9f ? 0.f : fL);
                tapR[w & kEchoM] = xR[i] + (fabsf(fR) < 1e-9f ? 0.f : fR);
                float oL = dL + wet * dropG * tapLp[0];
                float oR = dR + wet * dropG * tapLp[1];
                // tape saturation on the whole thing, level-matched
                oL += (tanhf(drv * oL * 0.5f) * drN - oL) * a;
                oR += (tanhf(drv * oR * 0.5f) * drN - oR) * a;
                yL[i] = oL;
                yR[i] = oR;
            }
            break;
        }
        case M_REVERSE:
        {
            // the last chunk (TIME) played backwards, AMOUNT = dry -> wet
            const float T = pn::Clamp(BeatTime(t, kEchoDiv, zRev, 0.08f, 1.5f), 256.f,
                                      (float)kCap / 2.f - 4096.f);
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
                        // a new chunk: the head is silent here, so the new
                        // length can take over without a click
                        revPh[h] -= revT[h];
                        revT[h] = T;
                        if(revPh[h] >= revT[h])
                            revPh[h] = 0.f;
                    }
                    const float d = 2.f * revPh[h] + 1.f;
                    const float g = pn::Tri(revPh[h] / revT[h]);
                    wL += g * pn::ReadFrac(capL, kCapM, now, d);
                    wR += g * pn::ReadFrac(capR, kCapM, now, d);
                }
                yL[i] = dry * xL[i] + wet * wL;
                yR[i] = dry * xR[i] + wet * wR;
            }
            break;
        }
        case M_BENDER:
        {
            for(size_t i = 0; i < n; i++)
            {
                float L, R;
                benDeck.Read(capW + (uint32_t)i, L, R);
                if(benHoldN > 1)
                {
                    if(benHoldC == 0)
                    {
                        benHold[0] = roundf(L / benStep) * benStep;
                        benHold[1] = roundf(R / benStep) * benStep;
                    }
                    if(++benHoldC >= benHoldN)
                        benHoldC = 0;
                    L = benHold[0];
                    R = benHold[1];
                }
                yL[i] = L;
                yR[i] = R;
            }
            break;
        }
        case M_SLICER:
        {
            for(size_t i = 0; i < n; i++)
                slcDeck.Read(capW + (uint32_t)i, yL[i], yR[i]);
            break;
        }
        default:
            for(size_t i = 0; i < n; i++)
                yL[i] = xL[i], yR[i] = xR[i];
            break;
    }
}

// an echo ring whose mode is off: written with the input only, so it is
// full of fresh audio when the mode starts (no clearing, no stale tails)
inline void Feed(int m, const float* xL, const float* xR, size_t n)
{
    for(size_t i = 0; i < n; i++)
    {
        const uint32_t w = (echoW + (uint32_t)i) & kEchoM;
        if(m == M_DUB)
        {
            dubL[w] = 0.5f * (xL[i] + xR[i]);
            dubR[w] = 0.f;
        }
        else
        {
            tapL[w]          = xL[i];
            tapR[w]          = xR[i];
            const uint32_t v = (echoW + (uint32_t)i) & kWarM;
            warL[v]          = xL[i];
            warR[v]          = xR[i];
        }
    }
}

// ----------------------------------------------------------- process ----
static pn::RNormal norm;
static float       rBuf[64], vL[64], vR[64], cL[64], cR[64], oL[64], oR[64];

inline void Process(const Panel&              p,
                    AudioHandle::InputBuffer  in,
                    AudioHandle::OutputBuffer out,
                    size_t                    size)
{
    const size_t n   = size > 64 ? 64 : size;
    const int    row = p.row, col = p.col;
    showRow          = row;
    showCol          = col;

    norm.Process(in[0], in[1], rBuf, n, sr);
    showNorm          = norm.copy;
    const float* x[2] = {in[0], rBuf};
    lastT             = p.k[3];

    // ================================================== mode (K0) ===
    {
        const int z = pn::Zone(p.k[0], M_COUNT, mZone);
        if(z != mPend)
            mPend = z, mSettle = 0;
        else if(mSettle < 0x10000000u)
            mSettle += (uint32_t)n;
        const bool settled = mSettle >= (uint32_t)(0.04f * sr);
        if(mOld >= 0 && mPend == mOld && settled)
        {
            // back to where the fade came from: turn the fade around
            const int o = mOld;
            mOld        = mCur;
            mCur        = o;
            xf          = 1.f - xf;
        }
        else if(mOld < 0 && mPend != mCur && settled)
        {
            mOld = mCur;
            mCur = mPend;
            Reset(mCur);
            xf = 0.f;
            // 0.5 s, or half a beat when a beat is known
            float sec = 0.5f;
            if(Synced())
                sec = pn::Clamp(0.5f * bt::st.period * isr, 0.12f, 0.5f);
            xfSt = 1.f / (sec * sr);
        }
    }

    // ================================================== ENV VCA ===
    bool gate   = button;
    bool retrig = false;
    if(col == 0)
    {
        gate = gate || p.gate || midiHeld > 0;
        if(midiReq != midiSeen)
        {
            midiSeen = midiReq;
            retrig   = true;
        }
    }
    else if(col == 1)
        gate = gate || bt::st.pulse;
    else
    {
        // AUDIO: the input's own level (above -44 dBFS = gate high), a new
        // transient while it's high retriggers
        const float thr = 0.0063f;
        const float cFa = 1.f - expf(-1.f / (0.0005f * sr));
        const float cFr = 1.f - expf(-1.f / (0.015f * sr));
        const float cSa = 1.f - expf(-1.f / (0.03f * sr));
        const float cSr = 1.f - expf(-1.f / (0.25f * sr));
        for(size_t i = 0; i < n; i++)
        {
            const float v = fmaxf(fabsf(x[0][i]), fabsf(x[1][i]));
            aF += (v - aF) * (v > aF ? cFa : cFr);
            aS += (v - aS) * (v > aS ? cSa : cSr);
        }
        if(sinceOn < 0xF0000000u)
            sinceOn += (uint32_t)n;
        if(!aGate && aF > thr)
            aGate = true, sinceOn = 0;
        else if(aGate && aF < 0.5f * thr)
            aGate = false;
        if(aGate && aF > 2.5f * aS && sinceOn > (uint32_t)(0.03f * sr))
            retrig = true, sinceOn = 0;
        gate = gate || aGate;
    }
    if((gate && !eGateWas) || (retrig && gate))
    {
        eStage   = S_ATT; // from where it is: no click on a retrigger
        trigShow = 1.f;
    }
    eGateWas = gate;

    const float aSt = 1.f / (0.0005f * powf(8000.f, p.k[1]) * sr);
    const float cD  = Coef(0.002f * powf(4000.f, p.k[2]) * 0.25f);
    // LEVEL: the bottom 3 % is closed (true silence until a trigger)
    const float lv1 = pn::Clamp((p.k[4] - 0.03f) * (1.f / 0.97f), 0.f, 1.f);
    const float lvS = (lv1 - eLevel) / (float)n;
    float       pk  = 0.f;
    for(size_t i = 0; i < n; i++)
    {
        switch(eStage)
        {
            case S_ATT:
                eV += aSt;
                if(eV >= 1.f)
                    eV = 1.f, eStage = row == 1 ? S_SUS : S_DEC;
                else if(row == 1 && !gate)
                    eStage = S_DEC; // ASR: let go during the attack
                break;
            case S_SUS:
                eV = 1.f;
                if(!gate)
                    eStage = S_DEC;
                break;
            case S_DEC:
                eV *= cD;
                if(eV < 0.0005f)
                    eV = 0.f, eStage = row == 2 ? S_ATT : S_IDLE; // LOOP cycles
                break;
            default:
                eV = 0.f;
                if(row == 2)
                    eStage = S_ATT; // LOOP runs by itself
                break;
        }
        eLevel += lvS;
        const float f = pn::Clamp(eLevel, 0.f, 1.f);
        const float g = f + (1.f - f) * eV;
        vL[i]         = x[0][i] * g;
        vR[i]         = x[1][i] * g;
        pk            = fmaxf(pk, g);
    }
    eLevel   = lv1;
    showEnv  = eV;
    showGain = pk;

    // ---- the capture ring and the step clock run all the time
    for(size_t i = 0; i < n; i++)
    {
        const uint32_t w = (capW + (uint32_t)i) & kCapM;
        capL[w]          = vL[i];
        capR[w]          = vR[i];
    }
    const float t = p.k[3], a = p.k[5];
    StepClock(t, a, n);

    // ================================================== colours ===
    if(mOld >= 0)
    {
        float st = xfSt;
        showFast = cpuLoad > 0.8f;
        if(showFast)
            st *= 4.f; // short of CPU: finish the fade sooner
        const float x0 = xf, x1 = fminf(1.f, xf + st * (float)n);
        Colour(mCur, vL, vR, cL, cR, n, t, a);
        Colour(mOld, vL, vR, oL, oR, n, t, a);
        // gains between equal-power and linear (correlated colours don't
        // bump up, uncorrelated ones don't dip much)
        for(size_t i = 0; i < n; i++)
        {
            const float u  = x0 + (x1 - x0) * (float)(i + 1) / (float)n;
            const float gn = u * (1.5f - 0.5f * u);
            const float go = (1.f - u) * (1.f + 0.5f * u);
            cL[i]          = cL[i] * gn + oL[i] * go;
            cR[i]          = cR[i] * gn + oR[i] * go;
        }
        xf = x1;
        if(xf >= 1.f)
            mOld = -1, xf = 1.f;
    }
    else
    {
        showFast = false;
        Colour(mCur, vL, vR, cL, cR, n, t, a);
    }
    for(int m = M_DUB; m <= M_TAPE; m++)
        if(m != mCur && m != mOld)
            Feed(m, vL, vR, n);
    capW += (uint32_t)n;
    echoW += (uint32_t)n;
    showCur = mCur;
    showOld = mOld;
    showXf  = xf;

    // ================================================== reverb ===
    Verb(cL, cR, n, p.k[6]);
    for(size_t i = 0; i < n; i++)
    {
        const float l = cL[i], r = cR[i];
        out[0][i]     = fabsf(l) < 2e-6f ? 0.f : pn::Lim(l);
        out[1][i]     = fabsf(r) < 2e-6f ? 0.f : pn::Lim(r);
    }
}

// --------------------------------------------------------------- LEDs ----
static const float kModeCol[M_COUNT][3] = {
    {1.f, 0.2f, 0.f},  // SAT      red-orange
    {1.f, 0.8f, 0.f},  // CONTOUR  yellow
    {0.f, 1.f, 0.8f},  // COMP     teal
    {0.3f, 1.f, 0.f},  // GRIT     lime
    {0.6f, 0.f, 1.f},  // DUB      violet
    {1.f, 0.5f, 0.2f}, // TAPE     warm orange
    {0.f, 0.3f, 1.f},  // REVERSE  blue
    {1.f, 0.f, 0.4f},  // BENDER   pink
    {1.f, 1.f, 1.f},   // SLICER   white
};

inline void Leds(LedOut& l)
{
    // LED 0: the envelope (amber), LED 1: the VCA gain (green)
    const float e = showEnv, g = showGain;
    l.Set(0, e, 0.45f * e, 0.f);
    l.Set(1, 0.f, 0.04f + 0.96f * g, 0.15f * g);
    // LED 2: the trigger source (GATE orange, BEAT green, AUDIO blue), dim
    // + the envelope type as brightness (AD / ASR / LOOP), flash on a trigger
    static const float kSrc[3][3]
        = {{1.f, 0.4f, 0.f}, {0.f, 1.f, 0.2f}, {0.1f, 0.4f, 1.f}};
    const float* s = kSrc[showCol];
    const float  b = 0.1f + 0.1f * (float)showRow + 0.7f * trigShow;
    l.Set(2, s[0] * b, s[1] * b, s[2] * b);
    trigShow = trigShow * 0.8f;
    // LED 3: the mode's colour; during a fade it moves from old to new
    const int    c  = showCur, o = showOld;
    const float  u  = o >= 0 ? showXf : 1.f;
    const float* nc = kModeCol[c];
    const float* oc = kModeCol[o >= 0 ? o : c];
    const float  w  = showNorm ? 0.15f : 0.f; // paler: IN R is a copy of IN L
    for(int k = 0; k < 3; k++)
        l.c[3][k] = fminf(1.f, 0.6f * (oc[k] + (nc[k] - oc[k]) * u) + w);
}

} // namespace efx
