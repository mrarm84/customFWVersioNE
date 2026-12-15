// LpgEngine5.h - LPG v5 (VersioBeatMidiLpgReso9in1): LpgEngine4 with SMASH
// replaced by RESO, the resonating LPG. In RESO every ping also STRIKES the
// gate's filter (a kick into its state at the peak of the light), and the
// filter runs at a much higher Q (K3 = how long it rings, Q 4 .. 200, up to ~2 s at
// 200 Hz). So each ping rings like a struck drum / bongo at the cutoff, and
// the pitch falls as the vactrol closes - with nothing patched to the inputs
// it is a voice on its own (Buchla 292 style). Tape saturation after the
// gates keeps the peaks round. Everything else is LpgEngine4, unchanged:
//   F_RESO     struck, ringing filter + tape saturation
// ---------------------------------------------------------------------------
// LpgEngine4.h - LPG v4 (VersioBeatMidiLpg9in1): the LpgEngine2 gates
// (hard-closing, closed = true silence), unchanged, plus a fixed COLOUR
// chain after the gates, picked by the mode (lpg::flavor). Knobs, switches,
// pings and LEDs 0-2 work exactly as in LpgEngine2; only the sound changes.
//   F_PLAIN    the original LPG
//   F_VERB     + a stereo reverb (2.4 s): the pings bloom into it
//   F_SAT      + tube saturation after the gate: fat, rounded pings
//   F_CONTOUR  + a "smile" EQ: bass shelf, scooped mids, presence lift
//   F_GRIT     + 6-bit / 12 kHz crush: stepped, gritty tails
//   F_COMP     + a punchy compressor: squashed attack, long loud tails
//   F_DUB      + contour + tape saturation + a long dark reverb
// Order: contour -> saturation -> grit -> compressor -> reverb -> trim.
// A closed gate stays silent through every stage (only a reverb tail rings).
// ---------------------------------------------------------------------------
// LpgEngine2.h - LPG v2 (VersioBeatMidiLpgVca2): like LpgEngine.h, but a
// closed gate is TRUE SILENCE in all three SW1 columns, so you hear nothing
// until you ping:
//   - OPEN L / R have a dead zone at the bottom (knob + CV below 4 % = 0),
//     so knob jitter or a small CV offset can't crack the gate open
//   - the light snaps to 0 once its tail falls under -80 dB
//   - LOW-PASS mutes too: the level follows the light over its last 1/8
//     (25..60 Hz of cutoff), above that it is cutoff-only as before
// Original description:
// LpgEngine.h - LPG: a stereo pair of vactrol-style low-pass gates on the
// audio input. IN L -> LPG L -> OUT L, IN R -> LPG R -> OUT R. With nothing
// patched to IN R (it stays silent while IN L plays), IN R is a copy of
// IN L, so one mono source feeds two independent gates (pn::RNormal).
//
// One knob layer, no send bus, no dry/wet (like SAT KICK).
//   K0 OPEN L   (+ CV 1)  how far gate L is open without a ping: patch an
//                         envelope / LFO here for the classic LPG CV input
//   K1 OPEN R   (+ CV 2)  the same for gate R
//   K2 DECAY              ping decay, 25 ms .. 4 s (vactrol tail: slows
//                         down as the gate closes)
//   K3 RESONANCE          the gates' filter resonance
//   K4 DRIVE              warm saturation into the gates (level-matched)
//   K5 STRIKE             how far a ping opens the gates (x the velocity)
//   K6 TONE               the cutoff of a fully open gate, 1 .. 20 kHz
// SWITCHES
//   SW0 (row) = response of the "light":
//     FAST     0.6 ms rise, short tail: plucky, percussive
//     VACTROL  2 ms rise, long slow tail: the classic bongo LPG
//     GATE     held open while the gate (button, CV 6/7, MIDI note) is high,
//              then closes with DECAY
//   SW1 (col) = what the light controls: LOW-PASS (cutoff only) | COMBO
//              (cutoff + level) | VCA (level only, the filter stays at TONE)
// TRIGGERS  gate jack = ping both gates, CV 6 (K5's jack) = ping L,
//           CV 7 (K6's jack) = ping R (fast jumps; a slow CV still moves the
//           knob), button = ping both (held in the GATE row), USB MIDI note
//           36 = L, 38 = R, any other = both (velocity used).
#pragma once
#include "daisy_seed.h"
#include <string.h>
#include <math.h>
#include "Panel.h"

namespace lpg
{
using namespace daisy;

static float sr = 48000.f, isr = 1.f / 48000.f;

// pings per channel (bit 0 = L, bit 1 = R), from the UI / jack scan / MIDI
static volatile uint32_t trigReq[2] = {0, 0};
static volatile float    trigVel[2] = {1.f, 1.f};
static uint32_t          trigSeen[2] = {0, 0};
inline void              Fire(int mask, float vel)
{
    for(int c = 0; c < 2; c++)
        if(mask & (1 << c))
        {
            trigVel[c] = vel;
            trigReq[c] = trigReq[c] + 1;
        }
}
// GATE row: what holds a gate open besides the gate jack and the button
static volatile bool jackHeld[2] = {false, false}; // CV 6 / CV 7 high
static volatile int  midiHeld[2] = {0, 0};         // MIDI notes down
static volatile bool button      = false;

// TPT state-variable filter, g interpolated across a block
struct Svf
{
    float ic1 = 0.f, ic2 = 0.f;
    float Lo(float x, float g, float k)
    {
        const float a1 = 1.f / (1.f + g * (g + k));
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + g * a1 * v3;
        const float v2 = ic2 + g * v1;
        ic1            = 2.f * v1 - ic1;
        ic2            = 2.f * v2 - ic2;
        return v2;
    }
};

struct Gate
{
    float e = 0.f, tgt = 1.f, g = 0.05f;
    bool  rise = false, held = false;
    int   kickAt = -1; // RESO: sample of this block where the light peaked
    Svf   f;
};
static Gate       gt[2];
static pn::RNormal norm;
static bool       gateWas = false;
static float      rBuf[64];

// rise time (s), tail (slower decay when nearly closed), decay scale
static const float kRise[3] = {0.0006f, 0.002f, 0.004f};
static const float kTail[3] = {1.5f, 3.f, 3.f};
static const float kDec[3]  = {0.5f, 1.f, 1.f};

// UI read-out
static volatile float showOpen[2] = {0.f, 0.f}, pingShow = 0.f;
static volatile int   showRow = 1, showCol = 1;
static volatile bool  showNorm = false;

// ------------------------------------------------------------ COLOUR ---
enum Flavor
{
    F_PLAIN,
    F_VERB,
    F_SAT,
    F_CONTOUR,
    F_GRIT,
    F_COMP,
    F_DUB,
    F_RESO,
    F_COUNT,
};
static volatile int flavor = F_PLAIN; // set by the firmware per mode

#ifndef RESO_TRIM
#define RESO_TRIM 1.f
#endif
#ifndef RESO_KICK
#define RESO_KICK 1.f
#endif
struct Recipe
{
    bool  contour;    // smile EQ
    int   satType;    // 0 none, 1 tube (asymmetric), 2 tape (tanh)
    float satDrive;   // pre-gain into the saturator
    float gritStep;   // quantiser step (0 = off)
    int   gritHold;   // sample-and-hold factor (1 = off)
    float compThrDb;  // compressor threshold (0 = off)
    float compRatio;  //
    float compAttMs;  //
    float compRelMs;  //
    float compMakeDb; // make-up gain
    float verbWet;    // reverb level (0 = off)
    float verbRt60;   // s
    float verbDampHz; // tail brightness
    float trim;       // output level match
};
static const Recipe kRecipe[F_COUNT] = {
    // EQ   sat drive  grit         hold thr    ratio att   rel     make   wet    rt60  damp     trim
    {false, 0, 1.f, 0.f, 1, 0.f, 1.f, 1.f, 1.f, 0.f, 0.f, 1.f, 1.f, 1.f},              // PLAIN
    {false, 0, 1.f, 0.f, 1, 0.f, 1.f, 1.f, 1.f, 0.f, 0.55f, 2.4f, 7000.f, 0.95f},      // VERB
    {false, 1, 4.f, 0.f, 1, 0.f, 1.f, 1.f, 1.f, 0.f, 0.f, 1.f, 1.f, 1.15f},            // SAT
    {true, 0, 1.f, 0.f, 1, 0.f, 1.f, 1.f, 1.f, 0.f, 0.f, 1.f, 1.f, 1.f},              // CONTOUR
    {false, 0, 1.f, 1.f / 32.f, 4, 0.f, 1.f, 1.f, 1.f, 0.f, 0.f, 1.f, 1.f, 1.f},       // GRIT
    {false, 0, 1.f, 0.f, 1, -22.f, 4.f, 3.f, 160.f, 7.f, 0.f, 1.f, 1.f, 1.f},         // COMP
    {true, 2, 2.5f, 0.f, 1, 0.f, 1.f, 1.f, 1.f, 0.f, 0.75f, 4.f, 2500.f, 0.62f},       // DUB
    {false, 2, 1.6f, 0.f, 1, 0.f, 1.f, 1.f, 1.f, 0.f, 0.f, 1.f, 1.f, 0.76f},          // RESO
};

// RBJ biquad (direct form 1)
struct Biquad
{
    float b0 = 1.f, b1 = 0.f, b2 = 0.f, a1 = 0.f, a2 = 0.f;
    float x1 = 0.f, x2 = 0.f, y1 = 0.f, y2 = 0.f;
    float Process(float x)
    {
        const float y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1, x1 = x, y2 = y1, y1 = y;
        return y;
    }
    void Reset() { x1 = x2 = y1 = y2 = 0.f; }
    void Set(float c0, float c1, float c2, float d0, float d1, float d2)
    {
        b0 = c0 / d0, b1 = c1 / d0, b2 = c2 / d0, a1 = d1 / d0, a2 = d2 / d0;
    }
    // type 0 low shelf, 1 peak, 2 high shelf (shelf slope S = 1)
    void Design(int type, float hz, float db, float q)
    {
        const float A  = powf(10.f, db / 40.f);
        const float w  = 6.2831853f * hz * isr;
        const float cw = cosf(w), sw = sinf(w);
        if(type == 1)
        {
            const float al = sw / (2.f * q);
            Set(1.f + al * A, -2.f * cw, 1.f - al * A, 1.f + al / A, -2.f * cw,
                1.f - al / A);
            return;
        }
        const float al = sw * 0.70710678f; // S = 1
        const float sa = 2.f * sqrtf(A) * al;
        if(type == 0)
            Set(A * ((A + 1.f) - (A - 1.f) * cw + sa),
                2.f * A * ((A - 1.f) - (A + 1.f) * cw),
                A * ((A + 1.f) - (A - 1.f) * cw - sa),
                (A + 1.f) + (A - 1.f) * cw + sa,
                -2.f * ((A - 1.f) + (A + 1.f) * cw),
                (A + 1.f) + (A - 1.f) * cw - sa);
        else
            Set(A * ((A + 1.f) + (A - 1.f) * cw + sa),
                -2.f * A * ((A - 1.f) + (A + 1.f) * cw),
                A * ((A + 1.f) + (A - 1.f) * cw - sa),
                (A + 1.f) - (A - 1.f) * cw + sa,
                2.f * ((A - 1.f) - (A + 1.f) * cw),
                (A + 1.f) - (A - 1.f) * cw - sa);
    }
};
static Biquad eqLo[2], eqMid[2], eqHi[2];

// saturator DC blocker, grit sample-and-hold, compressor detector
static float dcX[2] = {0.f, 0.f}, dcY[2] = {0.f, 0.f};
static float gritS[2] = {0.f, 0.f};
static int   gritN    = 0;
static float compEnv  = 0.f; // stereo-linked peak

// reverb: 2 allpasses per side into a 4-line Hadamard FDN, damped
static constexpr uint32_t kDl = 4096, kDm = kDl - 1, kAp = 512, kAm = kAp - 1;
static float DSY_SDRAM_BSS fdnBuf[4][kDl];
static float DSY_SDRAM_BSS apBuf[4][kAp];
static const int kFdnLen[4] = {1559, 1907, 2341, 2851}; // @ 48 kHz
static const int kApLen[4]  = {147, 431, 163, 467};
static int       fdnLen[4], apLen[4];
static float     fdnLp[4];
static uint32_t  fdnW = 0, apW = 0;
static int       verbFor = -1; // flavor the decay gains were made for
static float     fdnG[4], dampC = 0.5f;

inline void ColourClear()
{
    memset(fdnBuf, 0, sizeof(fdnBuf));
    memset(apBuf, 0, sizeof(apBuf));
    for(int i = 0; i < 4; i++)
        fdnLp[i] = 0.f;
    for(int c = 0; c < 2; c++)
    {
        eqLo[c].Reset(), eqMid[c].Reset(), eqHi[c].Reset();
        dcX[c] = dcY[c] = gritS[c] = 0.f;
    }
    gritN   = 0;
    compEnv = 0.f;
}
inline void ColourInit()
{
    for(int c = 0; c < 2; c++)
    {
        eqLo[c].Design(0, 110.f, 6.f, 0.7f);
        eqMid[c].Design(1, 750.f, -5.f, 0.8f);
        eqHi[c].Design(2, 5000.f, 5.f, 0.7f);
    }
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
    verbFor = -1;
    ColourClear();
}

inline float Ap(int i, float x)
{
    const float g = 0.6f;
    const float d = apBuf[i][(apW - (uint32_t)apLen[i]) & kAm];
    const float v = x + g * d;
    apBuf[i][apW & kAm] = v;
    return d - g * v;
}

// the colour chain on one block of the gates' output (in place)
inline void Colour(float* L, float* R, size_t n, int fl)
{
    if(fl < 0 || fl >= F_COUNT)
        fl = F_PLAIN;
    const Recipe& r = kRecipe[fl];
    if(r.verbWet > 0.f && verbFor != fl)
    {
        verbFor = fl;
        for(int i = 0; i < 4; i++)
            fdnG[i] = powf(10.f, -3.f * (float)fdnLen[i] / (sr * r.verbRt60));
        dampC = pn::OnePole(r.verbDampHz, sr);
    }
    const float tb    = 0.25f; // tube bias
    const float tN    = 1.f / (r.satDrive * (1.f - tanhf(tb) * tanhf(tb)));
    const float tapeN = 0.5f / tanhf(0.5f * r.satDrive);
    const float cAtt  = 1.f - expf(-1.f / (r.compAttMs * 0.001f * sr));
    const float cRel  = 1.f - expf(-1.f / (r.compRelMs * 0.001f * sr));
    const float slope = 1.f - 1.f / r.compRatio;
    const float make  = powf(10.f, r.compMakeDb / 20.f);
    float*      x[2]  = {L, R};
    for(size_t i = 0; i < n; i++)
    {
        float s[2] = {x[0][i], x[1][i]};
        for(int c = 0; c < 2; c++)
        {
            float v = s[c];
            if(r.contour)
                v = eqHi[c].Process(eqMid[c].Process(eqLo[c].Process(v)));
            if(r.satType == 1)
            {
                // asymmetric tube: unity small-signal gain, even harmonics
                v = (tanhf(r.satDrive * v + tb) - tanhf(tb)) * tN;
                const float y = v - dcX[c] + 0.999f * dcY[c]; // DC blocker
                dcX[c] = v, dcY[c] = y;
                v      = y;
            }
            else if(r.satType == 2)
                v = tanhf(r.satDrive * v) * tapeN;
            if(r.gritStep > 0.f)
            {
                if(gritN == 0) // mid-tread: 0 stays 0, quiet tails step down
                    gritS[c] = roundf(v / r.gritStep) * r.gritStep;
                v = gritS[c];
            }
            s[c] = v;
        }
        if(r.gritStep > 0.f)
            gritN = (gritN + 1) % r.gritHold;
        if(r.compThrDb < 0.f)
        {
            const float a = fmaxf(fabsf(s[0]), fabsf(s[1]));
            compEnv += (a > compEnv ? cAtt : cRel) * (a - compEnv);
            float g = make;
            if(compEnv > 1e-6f)
            {
                const float over = 6.0206f * log2f(compEnv) - r.compThrDb;
                if(over > 0.f)
                    g *= exp2f(-over * slope * 0.16609640f); // dB -> log2
            }
            s[0] *= g, s[1] *= g;
        }
        if(r.verbWet > 0.f)
        {
            float d[4];
            for(int k = 0; k < 4; k++)
                d[k] = fdnBuf[k][(fdnW - (uint32_t)fdnLen[k]) & kDm];
            const float a = d[0] + d[1], b = d[0] - d[1];
            const float e = d[2] + d[3], f = d[2] - d[3];
            const float h[4] = {0.5f * (a + e), 0.5f * (b + f), 0.5f * (a - e),
                                0.5f * (b - f)};
            const float iL = Ap(1, Ap(0, s[0])) * 0.5f;
            const float iR = Ap(3, Ap(2, s[1])) * 0.5f;
            apW++;
            const float in4[4] = {iL, iR, iL, -iR};
            for(int k = 0; k < 4; k++)
            {
                fdnLp[k] += dampC * (h[k] - fdnLp[k]);
                fdnBuf[k][fdnW & kDm] = in4[k] + fdnG[k] * fdnLp[k];
            }
            fdnW++;
            s[0] += r.verbWet * (d[0] + d[2]);
            s[1] += r.verbWet * (d[1] + d[3]);
        }
        // below -114 dB = true zero: a closed gate is silent (and the
        // filter / EQ / reverb states can't idle in denormals)
        for(int c = 0; c < 2; c++)
        {
            const float v = s[c] * r.trim;
            x[c][i]       = fabsf(v) < 2e-6f ? 0.f : pn::Lim(v);
        }
    }
}

inline void Clear()
{
    for(int c = 0; c < 2; c++)
        gt[c] = Gate();
    norm    = pn::RNormal();
    gateWas = false;
    ColourClear();
}
inline void Init(float s)
{
    sr  = s;
    isr = 1.f / s;
    ColourInit();
    Clear();
}
// called in the audio callback when an LPG mode starts (the mode change has
// the output muted at that moment): fresh gates and colour state
inline void Activate(const Panel& p)
{
    (void)p;
    Clear();
    for(int c = 0; c < 2; c++)
        trigSeen[c] = trigReq[c]; // no stale pings from before
    midiHeld[0] = midiHeld[1] = 0;
}

inline float Coef(float sec) { return expf(-1.f / (fmaxf(sec, 1e-4f) * sr)); }

inline void Process(const Panel&              p,
                    AudioHandle::InputBuffer  in,
                    AudioHandle::OutputBuffer out,
                    size_t                    size)
{
    const size_t n   = size > 64 ? 64 : size;
    const int    row = p.row, col = p.col;
    showRow          = row;
    showCol          = col;

    // ---- IN R normalled to IN L
    norm.Process(in[0], in[1], rBuf, n, sr);
    showNorm           = norm.copy;
    const float* x[2] = {in[0], rBuf};

    // ---- pings and holds
    const float strike = 0.15f + 0.85f * p.k[5];
    const bool  gEdge  = p.gate && !gateWas;
    gateWas            = p.gate;
    for(int c = 0; c < 2; c++)
    {
        Gate& G   = gt[c];
        bool  hit = gEdge;
        float vel = 1.f;
        if(trigReq[c] != trigSeen[c])
        {
            trigSeen[c] = trigReq[c];
            hit         = true;
            vel         = gEdge ? 1.f : trigVel[c];
        }
        const bool held = row == 2
                          && (p.gate || button || jackHeld[c] || midiHeld[c] > 0);
        if(held && !G.held)
            hit = true; // the button / a held note pings too
        G.held = held;
        if(hit)
        {
            G.tgt = pn::Clamp(vel * strike, 0.05f, 1.f);
            if(G.e < G.tgt)
                G.rise = true;
        }
    }
    // the button pings both in FAST / VACTROL (edge only)
    {
        static bool bWas = false;
        if(row != 2 && button && !bWas)
            for(int c = 0; c < 2; c++)
            {
                gt[c].tgt = strike;
                if(gt[c].e < strike)
                    gt[c].rise = true;
            }
        bWas = button;
    }

    // ---- per block: decay, resonance, drive, tone
    const float tau  = 0.025f * powf(160.f, p.k[2]) * kDec[row];
    const float cA   = Coef(tau);
    const float cB   = Coef(tau * kTail[row]);
    const float rSt  = 1.f / (kRise[row] * sr);
    const bool  reso = flavor == F_RESO;
    // RESO: much higher Q (rings), TONE 200 Hz .. 8 kHz (a playable pitch)
    const float q    = reso ? 4.f * powf(50.f, p.k[3]) : 0.6f * powf(14.f, p.k[3]);
    const float kq   = 1.f / q;
    const float rGain = 1.f / (1.f + 0.08f * (q - 0.6f)); // tame the peak
    const float u    = p.k[4];
    const float pre  = 1.f + 7.f * u * u;
    const float wet  = pn::Clamp(u * 12.f, 0.f, 1.f);
    const float comp = 0.5f / tanhf(0.5f * pre);
    const float hiHz = fminf(reso ? 200.f * powf(40.f, p.k[6])
                                  : 1000.f * powf(20.f, p.k[6]),
                             0.45f * sr);
    const float loHz = 25.f;
    const float oct  = log2f(hiHz / loHz);

    for(int c = 0; c < 2; c++)
    {
        Gate&       G   = gt[c];
        // dead zone: the bottom 4 % of knob + CV is fully closed
        const float off = pn::Clamp((p.k[c] - 0.04f) * (1.f / 0.96f), 0.f, 1.f);
        // the light, sample by sample (into the output buffer as a scratch)
        float* op = out[c];
        G.kickAt  = -1;
        for(size_t i = 0; i < n; i++)
        {
            if(G.rise)
            {
                G.e += rSt;
                if(G.e >= G.tgt)
                {
                    G.e = G.tgt, G.rise = false;
                    if(reso)
                        G.kickAt = (int)i; // strike at the peak
                }
            }
            else if(!G.held)
            {
                G.e *= cA + (cB - cA) * (1.f - G.e);
                if(G.e < 1e-4f) // -80 dB: the vactrol is dark
                    G.e = 0.f;
            }
            op[i] = fminf(1.f, off + G.e);
        }
        showOpen[c] = op[n - 1];
        // cutoff at the end of the block; g glides there across the block
        const float fc = col == 2 ? hiHz : loHz * exp2f(oct * op[n - 1]);
        const float g1 = tanf(3.1415927f * fc * isr);
        const float g0 = G.g;
        const float gs = (g1 - g0) / (float)n;
        G.g            = g1;
        // RESO strike: a kick into the band-pass state rings the filter at
        // its cutoff with an amplitude of about STRIKE x velocity x 0.5
        const float kick = reso ? G.tgt / rGain : 0.f;
        for(size_t i = 0; i < n; i++)
        {
            const float o = op[i];
            float       s = x[c][i];
            if((int)i == G.kickAt)
                G.f.ic1 += kick;
            if(wet > 0.f)
                s += (tanhf(s * pre) * comp - s) * wet;
            s = G.f.Lo(s, g0 + gs * (float)(i + 1), kq) * rGain;
            // level: LOW-PASS only near closed (so closed = silent), COMBO
            // the light, VCA the light squared (a VCA-only gate needs the
            // steeper curve to sound closed). o = 0 gives exactly 0.
            const float a = col == 0 ? fminf(1.f, o * 8.f) : (col == 1 ? o : o * o);
            op[i]         = s * a;
        }
    }
    // ---- the mode's colour (PLAIN = just the output limiter, as before)
    Colour(out[0], out[1], n, flavor);
    if(pingShow < 0.5f && (gt[0].rise || gt[1].rise))
        pingShow = 1.f;
}

inline void Leds(LedOut& l, uint32_t now, float bf)
{
    (void)now;
    (void)bf;
    // LED 0 / 1: gate L / R, brightness = how open, colour = response
    static const float kCol[3][3] = {
        {1.f, 0.45f, 0.f}, // LOW-PASS amber
        {1.f, 1.f, 1.f},   // COMBO white
        {0.f, 1.f, 0.2f},  // VCA green
    };
    const float* cc = kCol[showCol];
    for(int c = 0; c < 2; c++)
    {
        const float b = 0.04f + 0.96f * showOpen[c];
        l.Set(c, cc[0] * b, cc[1] * b, cc[2] * b);
    }
    // LED 2: the light's response (FAST cyan, VACTROL orange, GATE magenta),
    // white flash on a ping
    static const float kRow[3][3]
        = {{0.f, 0.8f, 1.f}, {1.f, 0.35f, 0.f}, {0.9f, 0.f, 0.8f}};
    const float* rc = kRow[showRow];
    const float  pk = pingShow;
    l.Set(2, fminf(1.f, 0.35f * rc[0] + pk), fminf(1.f, 0.35f * rc[1] + pk),
          fminf(1.f, 0.35f * rc[2] + pk));
    pingShow = pk * 0.8f;
    // LED 3: the mode's colour (dim; off in the plain LPG), + dim white
    // while IN R is a copy of IN L
    static const float kFl[F_COUNT][3] = {
        {0.f, 0.f, 0.f},  // PLAIN   off
        {0.f, 0.3f, 1.f}, // VERB    blue
        {1.f, 0.2f, 0.f}, // SAT     red-orange
        {1.f, 0.8f, 0.f}, // CONTOUR yellow
        {0.3f, 1.f, 0.f}, // GRIT    lime
        {0.f, 1.f, 0.8f}, // COMP    teal
        {0.6f, 0.f, 1.f}, // DUB     violet
        {1.f, 0.f, 0.4f}, // RESO    pink
    };
    const int    fl = flavor;
    const float* fc = kFl[(fl < 0 || fl >= F_COUNT) ? 0 : fl];
    const float  w  = showNorm ? 0.2f : 0.f;
    l.Set(3, fminf(1.f, 0.35f * fc[0] + w), fminf(1.f, 0.35f * fc[1] + w),
          fminf(1.f, 0.35f * fc[2] + w));
}

} // namespace lpg
