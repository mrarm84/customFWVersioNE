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

inline void Clear()
{
    for(int c = 0; c < 2; c++)
        gt[c] = Gate();
    norm    = pn::RNormal();
    gateWas = false;
}
inline void Init(float s)
{
    sr  = s;
    isr = 1.f / s;
    Clear();
}
inline void Activate(const Panel& p)
{
    (void)p;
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
    const float q    = 0.6f * powf(14.f, p.k[3]);
    const float kq   = 1.f / q;
    const float rGain = 1.f / (1.f + 0.08f * (q - 0.6f)); // tame the peak
    const float u    = p.k[4];
    const float pre  = 1.f + 7.f * u * u;
    const float wet  = pn::Clamp(u * 12.f, 0.f, 1.f);
    const float comp = 0.5f / tanhf(0.5f * pre);
    const float hiHz = fminf(1000.f * powf(20.f, p.k[6]), 0.45f * sr);
    const float loHz = 25.f;
    const float oct  = log2f(hiHz / loHz);

    for(int c = 0; c < 2; c++)
    {
        Gate&       G   = gt[c];
        // dead zone: the bottom 4 % of knob + CV is fully closed
        const float off = pn::Clamp((p.k[c] - 0.04f) * (1.f / 0.96f), 0.f, 1.f);
        // the light, sample by sample (into the output buffer as a scratch)
        float* op = out[c];
        for(size_t i = 0; i < n; i++)
        {
            if(G.rise)
            {
                G.e += rSt;
                if(G.e >= G.tgt)
                    G.e = G.tgt, G.rise = false;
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
        for(size_t i = 0; i < n; i++)
        {
            const float o = op[i];
            float       s = x[c][i];
            if(wet > 0.f)
                s += (tanhf(s * pre) * comp - s) * wet;
            s = G.f.Lo(s, g0 + gs * (float)(i + 1), kq) * rGain;
            // level: LOW-PASS only near closed (so closed = silent), COMBO
            // the light, VCA the light squared (a VCA-only gate needs the
            // steeper curve to sound closed). o = 0 gives exactly 0.
            const float a = col == 0 ? fminf(1.f, o * 8.f) : (col == 1 ? o : o * o);
            op[i]         = pn::Lim(s * a);
        }
    }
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
    // LED 3: dim white while IN R is a copy of IN L
    const float w = showNorm ? 0.25f : 0.f;
    l.Set(3, w, w, w);
}

} // namespace lpg
