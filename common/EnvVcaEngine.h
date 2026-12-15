// EnvVcaEngine.h - ENV VCA: an envelope generator driving a stereo VCA on
// the audio input. IN L -> OUT L, IN R -> OUT R; with nothing patched to
// IN R (it stays silent while IN L plays) IN R is a copy of IN L.
//
// One knob layer, no send bus, no dry/wet (like SAT KICK).
//   K0 ATTACK   0.5 ms .. 4 s
//   K1 DECAY    2 ms .. 8 s
//   K2 SUSTAIN  (ADSR) | HOLD 0 .. 1 s at the peak (AD, LOOP)
//   K3 RELEASE  2 ms .. 8 s (ADSR; in AD / LOOP it is not used)
//   K4 LEVEL (+ CV 5)  the VCA's resting level: CCW silent, CW open. With
//               K6 at noon CV 5 is a plain VCA control input
//   K5 CURVE    CCW log (fast, round) .. noon linear .. CW exp (snappy).
//               AUDIO source: K5 = THRESHOLD instead (-60 .. -12 dBFS)
//   K6 DEPTH    noon none; CW the envelope OPENS the VCA from LEVEL up to
//               full; CCW the envelope DUCKS it from full down to LEVEL
//               (sidechain pump)
// SWITCHES
//   SW0 (row) = envelope: AD (a trigger, gate length ignored) | ADSR (held
//               while the gate is high) | LOOP (cycles attack-hold-decay by
//               itself, a trigger restarts it)
//   SW1 (col) = trigger: GATE (gate jack, button, USB MIDI notes) | BEAT
//               (the beat of every mode: gate clock, else tracked from the
//               audio, or USB MIDI clock; button too) | AUDIO (the input's
//               own level: above THRESHOLD = gate high, each new transient
//               retriggers; ADSR here = a noise gate / expander)
#pragma once
#include "daisy_seed.h"
#include <string.h>
#include <math.h>
#include "Panel.h"
#include "BeatTracker.h"

namespace evc
{
using namespace daisy;

static float sr = 48000.f, isr = 1.f / 48000.f;

static volatile bool     button   = false;
static volatile int      midiHeld = 0; // USB MIDI notes down
static volatile uint32_t midiReq  = 0; // note-on counter (retrigger)
static uint32_t          midiSeen = 0;

enum Stage
{
    S_IDLE,
    S_ATT,
    S_HOLD,
    S_DEC,
    S_SUS,
    S_REL
};
static int      stage = S_IDLE;
static float    v = 0.f; // linear envelope 0..1
static uint32_t holdN = 0;
static bool     gWas  = false;
static float    fl    = 0.f; // LEVEL, interpolated across the block

// AUDIO source: fast / slow followers, gate with hysteresis
static float    eF = 0.f, eS = 0.f;
static bool     aGate = false;
static uint32_t sinceOn = 0;

static pn::RNormal norm;
static float       rBuf[64];

// UI read-out
static volatile float showEnv = 0.f, showGain = 0.f, trigShow = 0.f;
static volatile int   showRow = 0, showCol = 0;

inline void Clear()
{
    stage = S_IDLE;
    v     = 0.f;
    eF = eS = 0.f;
    aGate   = false;
    gWas    = false;
    norm    = pn::RNormal();
}
inline void Init(float s)
{
    sr  = s;
    isr = 1.f / s;
    Clear();
}
inline void Activate(const Panel& p)
{
    midiSeen = midiReq;
    midiHeld = 0;
    fl       = p.k[4];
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

    norm.Process(in[0], in[1], rBuf, n, sr);
    const float* x[2] = {in[0], rBuf};

    // ---- times (exponential segments reach ~2 % in the set time)
    const float aT    = 0.0005f * powf(8000.f, p.k[0]);
    const float aSt   = 1.f / (aT * sr);
    const float cD    = Coef(0.002f * powf(4000.f, p.k[1]) * 0.25f);
    const float cR    = Coef(0.002f * powf(4000.f, p.k[3]) * 0.25f);
    const float sus   = p.k[2];
    const uint32_t hN = (uint32_t)(p.k[2] * p.k[2] * sr);
    const float crv   = powf(3.f, (p.k[5] - 0.5f) * 2.f); // 1/3 .. 3
    float       dpt   = (p.k[6] - 0.5f) * 2.f;              // -1 .. 1
    dpt = fabsf(dpt) < 0.04f ? 0.f : (dpt - (dpt > 0.f ? 0.04f : -0.04f)) / 0.96f;
    const float fl1 = p.k[4];
    const float flS = (fl1 - fl) / (float)n;

    // ---- the gate of the chosen source
    bool gate = button;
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
        // AUDIO: K5 = threshold -60 .. -12 dBFS
        const float thr = powf(10.f, (-60.f + 48.f * p.k[5]) / 20.f);
        const float aF = 1.f - expf(-1.f / (0.0005f * sr)), rF = 1.f - expf(-1.f / (0.015f * sr));
        const float aS = 1.f - expf(-1.f / (0.03f * sr)), rS = 1.f - expf(-1.f / (0.25f * sr));
        for(size_t i = 0; i < n; i++)
        {
            const float a = fmaxf(fabsf(x[0][i]), fabsf(x[1][i]));
            eF += (a - eF) * (a > eF ? aF : rF);
            eS += (a - eS) * (a > eS ? aS : rS);
        }
        if(sinceOn < 0xF0000000u)
            sinceOn += (uint32_t)n;
        if(!aGate && eF > thr)
            aGate = true, sinceOn = 0;
        else if(aGate && eF < 0.5f * thr)
            aGate = false;
        // a new transient while the gate is high retriggers (30 ms apart)
        if(aGate && eF > 2.5f * eS && sinceOn > (uint32_t)(0.03f * sr))
            retrig = true, sinceOn = 0;
        gate = gate || aGate;
    }
    const bool edge = (gate && !gWas) || (retrig && gate);
    gWas            = gate;
    if(edge)
    {
        stage    = S_ATT; // from where it is: no click on a retrigger
        trigShow = 1.f;
    }

    float pk = 0.f;
    for(size_t i = 0; i < n; i++)
    {
        switch(stage)
        {
            case S_ATT:
                v += aSt;
                if(v >= 1.f)
                {
                    v     = 1.f;
                    holdN = 0;
                    stage = row == 1 ? S_DEC : S_HOLD;
                }
                break;
            case S_HOLD:
                if(++holdN >= hN)
                    stage = S_DEC;
                break;
            case S_DEC:
                if(row == 1)
                {
                    v = sus + (v - sus) * cD;
                    if(fabsf(v - sus) < 0.001f)
                        v = sus, stage = S_SUS;
                }
                else
                {
                    v *= cD;
                    if(v < 0.0005f)
                    {
                        v     = 0.f;
                        stage = row == 2 ? S_ATT : S_IDLE; // LOOP cycles
                    }
                }
                break;
            case S_SUS: v = sus; break;
            case S_REL:
                v *= cR;
                if(v < 0.0005f)
                    v = 0.f, stage = S_IDLE;
                break;
            default:
                v = 0.f;
                if(row == 2)
                    stage = S_ATT; // LOOP runs by itself
                break;
        }
        // ADSR: the gate falling releases from wherever it is
        if(row == 1 && !gate && stage != S_IDLE && stage != S_REL)
            stage = S_REL;

        const float e = v > 0.f ? expf(crv * logf(v)) : 0.f;
        fl += flS;
        const float f = pn::Clamp(fl, 0.f, 1.f);
        const float g = dpt >= 0.f ? f + (1.f - f) * dpt * e
                                   : f + (1.f - f) * -dpt * (1.f - e);
        out[0][i] = x[0][i] * g;
        out[1][i] = x[1][i] * g;
        pk        = fmaxf(pk, g);
    }
    fl       = fl1;
    showEnv  = v > 0.f ? expf(crv * logf(v)) : 0.f;
    showGain = pk;
}

inline void Leds(LedOut& l, uint32_t now, float bf)
{
    (void)now;
    (void)bf;
    // LED 0: the envelope (amber), LED 1: the VCA gain (green)
    const float e = showEnv, g = showGain;
    l.Set(0, e, 0.45f * e, 0.f);
    l.Set(1, 0.f, 0.04f + 0.96f * g, 0.15f * g);
    // LED 2: the trigger source (GATE orange, BEAT green, AUDIO blue),
    // bright on every trigger
    static const float kSrc[3][3]
        = {{1.f, 0.4f, 0.f}, {0.f, 1.f, 0.2f}, {0.1f, 0.4f, 1.f}};
    const float* s = kSrc[showCol];
    const float  b = 0.2f + 0.8f * trigShow;
    l.Set(2, s[0] * b, s[1] * b, s[2] * b);
    trigShow = trigShow * 0.8f;
    // LED 3: the envelope type (AD white, ADSR cyan, LOOP violet), dim
    static const float kRow[3][3]
        = {{0.3f, 0.3f, 0.3f}, {0.f, 0.3f, 0.3f}, {0.25f, 0.f, 0.35f}};
    const float* r = kRow[showRow];
    l.Set(3, r[0], r[1], r[2]);
}

} // namespace evc
