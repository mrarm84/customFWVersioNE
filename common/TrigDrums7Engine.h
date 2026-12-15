// TrigDrums7Engine.h - 7-voice trigger drum machine, 9 kits, two output
// tracks. Used by VersioBeatMidiSatKick (TRIG DRUMS mode).
//
// VOICES (trigger input -> voice)
//   CV 1 (K0) KICK     CV 4 (K3) HAT 2 (closed)   CV 6 (K5) CHORD
//   CV 2 (K1) SNARE    CV 5 (K4) BASS             gate      RESO (resonator)
//   CV 3 (K2) HAT 1 (closed)                      CV 7 (K6) DECAY CV
// A fast jump on CV 1..6 or a gate edge plays the voice (its height =
// velocity); the slow part of a jack (knob + slow CV) is the knob's value.
//
// KITS: SW0 x SW1 = 9 completely different drum machines. Each kit picks a
// synthesis model per voice (e.g. the kick is a sine drop, a clicky 909, an
// FM thump, a distorted noise kick or a soft blip), plus bus drive and grit.
// A kit change fades the output out and in again over 2 ms.
//
// KNOBS (the firmware steps the edited voice with a tap)
//   turn:        K0 TUNE   K1 DECAY   K2 CHARACTER (per voice: punch,
//                snappy, metal -> noise, timbre, chord)   K3 FILTER (noon
//                open; CCW low-pass, CW high-pass, resonance peaks halfway)
//                K4 DRIVE (warm -> folding)   K5 REVERB send
//                hats: K0 = PITCH + DECAY together (CCW low and long, CW
//                high and tight), K1 = TONE (brightness)
//   hold + turn: a second parameter per knob (prmB): K0..K3 per voice (see
//                kPrmBDef), K4 LEVEL, K5 ECHO send
//   K6 (+ CV 7) ALL DECAY, every voice at once: noon = every decay as set,
//                CCW down to about 1/12, CW up to 3x
// PITCH: kick, bass, chord and reso snap to semitones (in tune with A440),
// with a little hysteresis so a note never flickers.
// OUTPUTS: out L = kick + bass (+ their own short room)
//          out R = snare, both hats, chord, reso + their reverb + the echo
//                  + the audio input (50 %)
// BUTTON held = PUSH: about 10 % more saturation on both outputs, faded in
// (0.35 s) and out (0.6 s).
#pragma once
#include "daisy_seed.h"
#include <string.h>
#include <math.h>
#include "Panel.h"
#include "BeatTracker.h"

namespace td7
{
using namespace daisy;

enum Voice
{
    KICK,
    SNARE,
    HAT1,
    HAT2,
    BASS,
    CHORD,
    RESO,
    kV
};
enum Param
{
    P_TUNE,
    P_DECAY,
    P_CHAR,
    P_FILT,
    P_DRIVE,
    P_SEND,
    kP
};

// trigger requests (velocity 0..1): jacks / gate (audio thread), MIDI
static volatile float req[kV];
static volatile float midiNote[3] = {-1.f, -1.f, -1.f}; // BASS, CHORD, RESO
static float          prm[kV][kP];
// hats: P_TUNE = PITCH + DECAY, P_DECAY = TONE
static const float    kPrmDef[kV][kP] = {
    {0.45f, 0.45f, 0.5f, 0.5f, 0.1f, 0.12f}, // KICK
    {0.5f, 0.4f, 0.5f, 0.5f, 0.1f, 0.22f},   // SNARE
    {0.55f, 0.5f, 0.4f, 0.5f, 0.f, 0.1f},    // HAT 1: tight
    {0.35f, 0.4f, 0.6f, 0.5f, 0.f, 0.1f},    // HAT 2: lower, longer
    {0.3f, 0.4f, 0.4f, 0.5f, 0.15f, 0.f},    // BASS (A1-ish)
    {0.35f, 0.4f, 0.35f, 0.5f, 0.1f, 0.5f},  // CHORD: A3 m9
    {0.15f, 0.5f, 0.2f, 0.5f, 0.f, 0.5f},    // RESO: A2 m7
};
// second parameters (hold the button + turn). B0..B3 per voice:
//   KICK   DROP depth · DROP time · CLICK · BODY (drive)
//   SNARE  NOISE TONE · NOISE TAIL · PITCH DROP · 2nd TONE ratio
//   HATS   OPEN (decay x1..x8) · RING (resonant peak) · SPREAD (metal
//          ratios) · CHOKE (CW of noon: this hat cuts the other one)
//   BASS   GLIDE 0..0.3 s · FILTER ENV time · RESONANCE · SUB octave
//   CHORD  DETUNE · FILTER ENV amount · ATTACK 0..1 s · VOICING (inversion)
//   RESO   BRIGHTNESS · EXCITE length · INHARMONIC · BURST level
// B4 LEVEL (2/3 = unity, CCW silent, CW +7 dB), B5 ECHO send
enum ParamB
{
    B0,
    B1,
    B2,
    B3,
    B_LEVEL,
    B_ECHO,
    kPB
};
static float       prmB[kV][kPB];
static const float kPrmBDef[kV][kPB] = {
    {0.5f, 0.5f, 0.5f, 0.5f, 0.667f, 0.f},  // KICK
    {0.5f, 0.5f, 0.5f, 0.5f, 0.667f, 0.f},  // SNARE
    {0.f, 0.2f, 0.5f, 0.f, 0.667f, 0.f},    // HAT 1
    {0.f, 0.2f, 0.5f, 0.f, 0.667f, 0.f},    // HAT 2
    {0.f, 0.5f, 0.3f, 0.f, 0.667f, 0.f},    // BASS
    {0.3f, 0.5f, 0.f, 0.f, 0.667f, 0.5f},   // CHORD: in the echo
    {0.5f, 0.5f, 0.f, 0.f, 0.667f, 0.45f},  // RESO: in the echo
};
static volatile float allDecay = 0.5f;  // K6 + CV 7, 0..1 (0.5 = as set)
static volatile bool  layerB   = false; // knobs on the 2nd parameters (LEDs)
// snapped notes (MIDI numbers), kept between blocks: kick bass chord reso
static float snapNote[4] = {-99.f, -99.f, -99.f, -99.f};
static volatile bool  push    = false;
static volatile int   page    = 0;   // voice the knobs edit (LEDs)

static constexpr float kTwoPi = 6.2831853f;
static float           sr = 48000.f, isr = 1.f / 48000.f;
static pn::Rng         rng;

inline float Coef(float sec) { return expf(-1.f / (fmaxf(sec, 1e-4f) * sr)); }
inline float Wrap(float p) { return p >= 1.f ? p - 1.f : p; }
inline float Sq(float ph) { return ph < 0.5f ? 1.f : -1.f; }
inline float Tri(float ph) { return 4.f * fabsf(ph - 0.5f) - 1.f; }

struct Svf2
{
    float ic1 = 0.f, ic2 = 0.f, g = 0.1f, k = 1.f;
    void  Set(float hz, float q)
    {
        g = tanf(3.1415927f * fminf(hz, sr * 0.45f) * isr);
        k = 1.f / q;
    }
    float Run(float x, float& lo, float& hi) // returns band
    {
        const float a1 = 1.f / (1.f + g * (g + k));
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + g * a1 * v3;
        const float v2 = ic2 + g * v1;
        ic1            = 2.f * v1 - ic1;
        ic2            = 2.f * v2 - ic2;
        lo             = v2;
        hi             = x - k * v1 - v2;
        return v1;
    }
    void Reset() { ic1 = ic2 = 0.f; }
};

// band-limited saw step correction (polyBLEP)
inline float Blep(float t, float dt)
{
    if(t < dt)
    {
        t /= dt;
        return t + t - t * t - 1.f;
    }
    if(t > 1.f - dt)
    {
        t = (t - 1.f) / dt;
        return t * t + t + t + 1.f;
    }
    return 0.f;
}
inline float Saw(float ph, float dt) { return 2.f * ph - 1.f - Blep(ph, dt); }

// chords (semitones above the root), mostly minor; -99 = unused
static constexpr int kChordMax = 5;
static const int8_t  kChord[8][kChordMax] = {
    {0, 3, 7, 12, -99},  // m
    {0, 3, 7, 10, -99},  // m7
    {0, 3, 7, 10, 14},   // m9
    {0, 3, 7, 10, 17},   // m11
    {0, 5, 7, 10, -99},  // m7sus4
    {0, 7, 14, 15, -99}, // m(add9), open voicing
    {0, 4, 7, 11, -99},  // maj7
    {0, 7, 12, 19, -99}, // open fifths
};
inline int ChordOf(float a)
{
    const int z = (int)(a * 7.999f);
    return z < 0 ? 0 : (z > 7 ? 7 : z);
}

// ----------------------------------------------------------------- kits ---
// model numbers per voice:
//   kick  0 SINE DROP (808)  1 CLICK (909)  2 FM  3 DISTORTED  4 BLIP
//   snare 0 TWO-TONE (808)   1 NOISY (909)  2 CLAP  3 RIM  4 FM
//   hats  0 SQUARES (808)    1 NOISE BAND   2 RING METAL  3 DIGITAL S&H
//         4 TICK
//   bass  0 SUB  1 ACID  2 PULSE  3 FM  4 REESE
//   chord 0 SAWS (dub stab)  1 ORGAN  2 FM BELL / EP  3 PLUCK  4 SOFT PAD
//   reso  excitation 0 noise burst  1 click  2 long bowed noise
struct Kit
{
    const char* name;
    uint8_t     kick, snare, hat1, hat2, bass, chord, reso;
    float       kTune, kDec;   // kick tune / decay multipliers
    float       sTune, sDec;   // snare
    float       h1Scale, h2Scale, hDec;
    float       bDec;          // bass decay multiplier
    float       fmRatio;       // chord FM ratio (model 2)
    float       rBright;       // reso brightness 0..1
    float       busDrive;      // bus saturation (1 = clean)
    float       q, holdHz;     // grit: quantiser steps (0 = off), S&H rate
    float       lvl;           // output level (kits play about as loud)
};
static constexpr int kKits = 9;
static const Kit kKit[kKits] = {
    // name        kick snr h1 h2 bass chd res  kTune kDec sTune sDec h1Sc h2Sc hDec bDec fmR  rBr  bus  q      hold     lvl
    {"ANALOG",     0,   0,  0, 0,  0,   0,  0,  1.f,  1.f, 1.f,  1.f, 1.f, 1.3f, 1.f, 1.f, 1.f, 0.4f, 1.f, 0.f,   0.f,     1.f},
    {"PUNCH",      1,   1,  1, 0,  1,   3,  1,  1.05f,0.8f,1.1f, 1.f, 1.f, 1.15f,0.8f,0.8f,1.f, 0.7f, 1.5f,0.f,   0.f,     1.f},
    {"MINIMAL",    4,   3,  4, 1,  2,   1,  1,  1.3f, 0.6f,1.2f, 0.7f,1.3f,1.f,  0.6f,0.6f,1.f, 0.8f, 1.1f,0.f,   0.f,     1.f},
    {"RHYTHM BOX", 4,   0,  2, 4,  0,   1,  0,  1.4f, 0.5f,1.3f, 0.6f,0.9f,1.4f, 0.7f,0.7f,1.f, 0.5f, 1.f, 0.f,   0.f,     1.f},
    {"DIGITAL",    2,   4,  3, 2,  3,   2,  1,  1.f,  0.9f,1.f,  1.f, 1.f, 1.2f, 1.f, 1.f, 1.f, 0.9f, 1.3f,2048.f,28000.f, 0.9f},
    {"CRUNCH",     3,   2,  3, 1,  4,   0,  0,  0.9f, 1.1f,0.9f, 1.2f,0.85f,1.1f,1.f, 1.2f,1.f, 0.4f, 2.2f,512.f, 22050.f, 1.f},
    {"DEEP",       0,   0,  1, 0,  0,   4,  2,  0.8f, 1.6f,0.8f, 1.4f,0.8f,0.95f,1.3f,1.6f,1.f, 0.25f,1.15f,0.f,  0.f,     0.95f},
    {"INDUSTRIAL", 3,   2,  2, 3,  4,   3,  1,  1.f,  1.f, 0.95f,1.f, 1.5f,0.8f, 1.f, 1.f, 1.f, 0.9f, 3.f, 256.f, 16000.f, 1.4f},
    {"CRYSTAL FM", 2,   4,  2, 4,  3,   2,  1,  1.1f, 0.8f,1.1f, 0.8f,1.2f,1.6f, 0.9f,0.9f,3.5f,1.f,  1.f, 0.f,   0.f,     1.f},
};

// per kit and voice output gains, so every voice in every kit peaks at
// about: kick 0.55, snare 0.45, hats 0.3, bass 0.45, chord / reso 0.3
// (measured with tools/td7_calib.cpp at the default knob settings)
static float kGain[kKits][kV] = {
#include "TrigDrums7Gains.inc"
};

// ---------------------------------------------------------------- voices ---
struct Kick
{
    float ph = 0.f, mph = 0.f, pe = 0.f, amp = 0.f, cl = 0.f, nlp = 0.f;
} kk;
struct Snare
{
    float    p1 = 0.f, p2 = 0.f, pe = 0.f, body = 0.f, nz = 0.f, lp = 0.f;
    float    cb = 0.f, ctail = 0.f, cvel = 1.f;
    uint32_t ct = 99999;
    bool     ping = false;
    Svf2     bp;
} sn;
struct Hat
{
    float ph[6] = {0.f, 0.13f, 0.37f, 0.61f, 0.29f, 0.83f};
    float amp = 0.f, h1 = 0.f, h2 = 0.f, sh = 0.f, shPh = 0.f;
    bool  ping = false, choke = false;
    Svf2  bp, pk;
} hat[2];
struct Bass
{
    float ph = 0.f, ph2 = 0.f, mph = 0.f, sph = 0.f, amp = 0.f, att = 0.f, fenv = 0.f;
    float f = 55.f, fc = 55.f; // target / gliding frequency
    Svf2  lp;
} bs;
struct Chord
{
    float ph[kChordMax][2], mph[kChordMax], inc[kChordMax][2];
    int   n = 4;
    float amp = 0.f, att = 0.f, fenv = 0.f, vel = 1.f;
    Svf2  lp;
} cd;
static constexpr uint32_t kRc = 2048, kRcM = kRc - 1;
static float DSY_SDRAM_BSS rcBuf[kChordMax][kRc];
struct Reso
{
    uint32_t w = 0;
    float    len[kChordMax], lp[kChordMax];
    int      n = 4, exc = 0;
    float    amp = 0.f, nlp = 0.f;
    uint32_t act = 0;
} rs;

// per-voice FILTER and DRIVE (as in the 8-voice engine)
static Svf2 vf[kV];
inline float Drive(float x, float pre, float m, float comp)
{
    const float sat = tanhf(x * pre);
    if(m <= 0.f)
        return sat * comp;
    const float fold = sinf(sat * (1.6f + 2.4f * m));
    return (sat + (fold - sat) * m) * comp;
}

// reverb: 4 damped combs + 2 allpasses per side; in this engine the two
// sides are two mono reverbs: L = the kick + bass room, R = the rest
static constexpr int kCombs = 4, kAps = 2;
static const int     kCombLen[kCombs] = {1694, 1759, 1622, 1547};
static const int     kApLen[kAps]     = {605, 480};
static float DSY_SDRAM_BSS rvComb[2][kCombs][1800];
static float DSY_SDRAM_BSS rvAp[2][kAps][640];
static int                 rvCi[2][kCombs], rvAi[2][kAps];
static float               rvLp[2][kCombs], rvInLp[2] = {0.f, 0.f};
inline void Reverb(float xl, float xr, float fbl, float fbr, float& l, float& r)
{
    const float x[2] = {xl, xr}, fbs[2] = {fbl, fbr};
    float       o[2];
    for(int c = 0; c < 2; c++)
    {
        rvInLp[c] += (x[c] - rvInLp[c]) * 0.45f;
        const int sp = c ? 23 : 0;
        float     s  = 0.f;
        for(int k = 0; k < kCombs; k++)
        {
            float*      b = rvComb[c][k];
            const int   L = kCombLen[k] + sp;
            int&        i = rvCi[c][k];
            const float y = b[i];
            rvLp[c][k] += (y - rvLp[c][k]) * 0.6f;
            b[i] = rvInLp[c] * 0.1f + rvLp[c][k] * fbs[c];
            if(++i >= L)
                i = 0;
            s += y;
        }
        for(int k = 0; k < kAps; k++)
        {
            float*      b  = rvAp[c][k];
            const int   L  = kApLen[k] + sp;
            int&        i  = rvAi[c][k];
            const float bo = b[i];
            b[i]           = s + bo * 0.5f;
            s              = bo - s;
            if(++i >= L)
                i = 0;
        }
        o[c] = s;
    }
    l = o[0];
    r = o[1];
}
// echo: tempo-synced ping-pong (dotted 8th), comes out on out R
static constexpr uint32_t kEch = 1u << 16, kEchM = kEch - 1;
static float DSY_SDRAM_BSS ech[2][kEch];
static uint32_t            ew = 0;
static float               eLp[2] = {0, 0}, eHp[2] = {0, 0}, eDs = 18000.f;
static float               roomHp = 0.f;

// kit change: fade out 1 ms, swap, fade in 1 ms. Every switch change also
// RANDOMISES the timbre a little: the kit's hidden settings (kick tune /
// decay, snare tone, hat metal, bass / reso colour, FM ratio, bus drive)
// and a small offset on CHARACTER for kick, snare, hats and bass. Pitches
// stay snapped, chord choices stay as set.
static int   curKit = 1;
static Kit   kitW;               // the working (randomised) copy
static float charOff[kV];        // CHARACTER offsets of this variant
inline float Rv(float amt) { return 1.f + amt * rng.B(); }
inline void  Randomise(Kit& k)
{
    k.kTune *= exp2f(0.08f * rng.B());
    k.kDec *= Rv(0.3f);
    k.sTune *= exp2f(0.15f * rng.B());
    k.sDec *= Rv(0.3f);
    k.h1Scale *= exp2f(0.2f * rng.B());
    k.h2Scale *= exp2f(0.2f * rng.B());
    k.hDec *= Rv(0.3f);
    k.bDec *= Rv(0.3f);
    static const float kRatio[5] = {1.f, 2.f, 3.f, 3.5f, 4.5f};
    k.fmRatio  = kRatio[(int)(rng.F() * 4.999f)];
    k.rBright  = pn::Clamp(k.rBright + 0.25f * rng.B(), 0.f, 1.f);
    k.busDrive = fmaxf(1.f, k.busDrive * Rv(0.25f));
    for(int v = 0; v < kV; v++)
        charOff[v] = (v == CHORD || v == RESO) ? 0.f : 0.15f * rng.B();
}
inline float Ch(int v) { return pn::Clamp(prm[v][P_CHAR] + charOff[v], 0.f, 1.f); }
static float fadeG  = 1.f;
// push (button): smoothed 0..1
static float pushA = 0.f;
// grit
static float holdPh = 0.f, held[2] = {0, 0}, gLp[2] = {0, 0};

static volatile float hitShow[kV];
static volatile int   showKit = 1;

inline void Clear()
{
    memset(rcBuf, 0, sizeof(rcBuf));
    memset(ech, 0, sizeof(ech));
    memset(rvComb, 0, sizeof(rvComb));
    memset(rvAp, 0, sizeof(rvAp));
    memset(rvCi, 0, sizeof(rvCi));
    memset(rvAi, 0, sizeof(rvAi));
    memset(rvLp, 0, sizeof(rvLp));
    rvInLp[0] = rvInLp[1] = 0.f;
    kk.amp = kk.cl = sn.body = sn.nz = sn.cb = sn.ctail = 0.f;
    sn.ct = 99999;
    hat[0].amp = hat[1].amp = bs.amp = cd.amp = rs.amp = 0.f;
    rs.act = 0;
    for(int v = 0; v < kV; v++)
    {
        req[v] = 0.f;
        vf[v].Reset();
    }
    pushA = 0.f;
}
inline void Init(float s)
{
    sr  = s;
    isr = 1.f / s;
    memcpy(prm, kPrmDef, sizeof(prm));
    memcpy(prmB, kPrmBDef, sizeof(prmB));
    for(int i = 0; i < 4; i++)
        snapNote[i] = -99.f;
    Clear();
}
inline void Activate(const Panel& p)
{
    curKit = p.row * 3 + p.col;
    kitW   = kKit[curKit]; // entering the mode: the kit as designed
    for(int v = 0; v < kV; v++)
        charOff[v] = 0.f;
    fadeG = 1.f;
}

// ---------------------------------------------------------------- pitch ---
// semitone snap with hysteresis: a note only changes once the knob is 0.6
// semitone away from it, so it never flickers between two notes
inline float SnapHz(int i, float hz)
{
    const float m = 12.f * log2f(fmaxf(hz, 1.f) / 440.f) + 69.f;
    if(fabsf(m - snapNote[i]) > 0.6f)
        snapNote[i] = roundf(m);
    return 440.f * exp2f((snapNote[i] - 69.f) / 12.f);
}
static float bassHz = 55.f, chordHz = 220.f, resoHz = 110.f;

// ------------------------------------------------------------------ hits ---
inline float NoteHz(int which, float knobHz)
{
    const float mn = midiNote[which];
    midiNote[which] = -1.f;
    return mn >= 0.f ? 440.f * exp2f((mn - 69.f) / 12.f) : knobHz;
}

inline void Hit(int v, float vel, const Kit& K)
{
    hitShow[v] = fmaxf(hitShow[v], vel);
    switch(v)
    {
        case KICK:
            if(kk.amp < 0.1f)
                kk.ph = kk.mph = 0.f;
            kk.pe = 1.f, kk.amp = vel, kk.cl = vel;
            break;
        case SNARE:
            sn.p1 = sn.p2 = 0.f, sn.pe = 2.f * prmB[SNARE][B2], sn.body = vel, sn.nz = vel;
            sn.ct = 0, sn.cb = vel, sn.ctail = 0.f, sn.cvel = vel, sn.ping = true;
            break;
        case HAT1:
        case HAT2:
        {
            Hat& h  = hat[v - HAT1];
            h.amp   = vel;
            h.ping  = true;
            h.choke = false;
            if(prmB[v][B3] > 0.5f) // CHOKE: this hat cuts the other one
                hat[HAT2 - v].choke = true;
            break;
        }
        case BASS:
        {
            const float f = NoteHz(0, bassHz);
            bs.f          = f;
            if(bs.amp < 0.05f || prmB[BASS][B0] < 0.02f)
                bs.fc = f; // GLIDE only from a sounding note
            if(bs.amp < 0.05f)
                bs.ph = bs.ph2 = bs.mph = bs.sph = 0.f;
            bs.amp = vel, bs.att = 0.f, bs.fenv = 1.f;
            break;
        }
        case CHORD:
        {
            const float   root = NoteHz(1, chordHz);
            const int8_t* c    = kChord[ChordOf(prm[CHORD][P_CHAR])];
            const int     inv  = (int)(prmB[CHORD][B3] * 3.999f); // VOICING
            const float   dtn  = (0.02f + 0.23f * prmB[CHORD][B0]) / 12.f; // DETUNE
            int           n    = 0;
            for(int j = 0; j < kChordMax && c[j] > -99; j++, n++)
            {
                const float f = root * exp2f((float)(c[j] + (j < inv ? 12 : 0)) / 12.f);
                cd.inc[j][0]  = f * exp2f(-dtn) * isr;
                cd.inc[j][1]  = f * exp2f(dtn) * isr;
                if(cd.amp < 1e-3f)
                    cd.ph[j][0] = rng.F(), cd.ph[j][1] = rng.F(), cd.mph[j] = 0.f;
            }
            cd.n = n, cd.amp = vel, cd.att = 0.f, cd.fenv = 1.f, cd.vel = vel;
            break;
        }
        case RESO:
        {
            const float   root = NoteHz(2, resoHz);
            const int8_t* c    = kChord[ChordOf(prm[RESO][P_CHAR])];
            const float   inh  = 0.03f * prmB[RESO][B2]; // INHARMONIC
            int           n    = 0;
            for(int j = 0; j < kChordMax && c[j] > -99; j++, n++)
                rs.len[j] = pn::Clamp(sr / (root * exp2f((float)c[j] / 12.f))
                                          * (1.f + ((j & 1) ? inh : -inh)),
                                      16.f, (float)(kRc - 8));
            rs.n   = n;
            rs.amp = vel;
            rs.exc = (int)((K.reso == 2 ? 0.03f : (K.reso == 1 ? 0.0006f : 0.004f)) * sr
                           * exp2f(4.f * (prmB[RESO][B1] - 0.5f))); // EXCITE
            rs.act = (uint32_t)(8.f * sr);
            break;
        }
    }
}

// ---------------------------------------------------------------- process --
inline void Process(const Panel&              p,
                    AudioHandle::InputBuffer  in,
                    AudioHandle::OutputBuffer out,
                    size_t                    size)
{
    // ---- kit: switch change = 1 ms fade out, swap, 1 ms fade in
    const int pos = p.row * 3 + p.col;
    if(pos != curKit && fadeG <= 0.f)
    {
        curKit = pos;
        kitW   = kKit[curKit];
        Randomise(kitW);
    }
    showKit        = curKit;
    const Kit& K   = kitW;
    const float* G = kGain[curKit];
    const float fadeStep = 1.f / (0.001f * sr);
    const bool  fadeOut  = pos != curKit;

    // ---- K6 + CV 7: ALL DECAY. noon = as set, CCW down to ~1/12, CW up to
    // 3x (a small dead zone around noon)
    float dl;
    {
        const float a = pn::Clamp(allDecay, 0.f, 1.f) - 0.5f;
        const float z = fabsf(a) < 0.03f ? 0.f : (a > 0.f ? a - 0.03f : a + 0.03f) / 0.47f;
        dl            = z < 0.f ? exp2f(3.6f * z) : exp2f(1.585f * z);
    }

    // ---- PUSH: about 10 % more saturation, eased in / out
    {
        const float st = (float)size / ((push ? 0.35f : 0.6f) * sr);
        pushA          = pn::Clamp(pushA + (push ? st : -st), 0.f, 1.f);
    }
    const float ps    = pushA * pushA * (3.f - 2.f * pushA);
    const float pushG = 1.f + 0.8f * ps;

    // ---- per voice: FILTER, DRIVE, SEND
    float snd[kV], esnd[kV], lvG[kV], fG[kV], dPre[kV], dM[kV], dComp[kV];
    bool  fOn[kV], fHp[kV];
    for(int v = 0; v < kV; v++)
    {
        snd[v]  = prm[v][P_SEND];        // reverb
        esnd[v] = prmB[v][B_ECHO] * 0.8f; // echo
        lvG[v]  = 2.25f * prmB[v][B_LEVEL] * prmB[v][B_LEVEL]; // 2/3 = unity
        const float fd = prm[v][P_FILT] - 0.5f;
        const float t  = fminf(fabsf(fd) * 2.f, 1.f);
        fOn[v]         = t > 0.03f;
        fHp[v]         = fd > 0.f;
        fG[v]          = 1.f;
        if(fOn[v])
        {
            const float q  = 0.7f + 7.f * t * (1.f - t) + 1.5f * t;
            const float hz = fHp[v] ? 30.f * exp2f(t * 8.5f) : 18000.f * exp2f(-t * 8.f);
            vf[v].Set(hz, q);
            fG[v] = 1.f / (1.f + 0.15f * (q - 0.7f));
        }
        const float u = prm[v][P_DRIVE];
        dPre[v]       = 1.f + 9.f * u * u;
        dM[v]         = pn::Clamp((u - 0.5f) * 2.f, 0.f, 1.f);
        dComp[v]      = u > 0.02f ? 0.5f / tanhf(dPre[v] * 0.5f) : 0.f;
    }

    // ---- voice parameters
    // kick: TUNE 30..100 Hz, DECAY 60 ms..1.3 s, CHARACTER = punch (click
    // + pitch drop)
    const float* Pk   = prm[KICK];
    const float* Bk   = prmB[KICK];
    const float  kF   = SnapHz(0, 30.f * powf(3.3f, Pk[P_TUNE]) * K.kTune);
    bassHz            = SnapHz(1, 32.7f * exp2f(3.f * prm[BASS][P_TUNE]));
    chordHz           = SnapHz(2, 65.41f * exp2f(prm[CHORD][P_TUNE] * 5.f));
    resoHz            = SnapHz(3, 65.41f * exp2f(prm[RESO][P_TUNE] * 5.f));
    const float  kAc  = Coef(0.06f * powf(22.f, Pk[P_DECAY]) * K.kDec * dl);
    const float  kCh  = Ch(KICK);
    float        kBend, kPt, kClick, kDrv;
    switch(K.kick)
    {
        case 0: kBend = 2.2f, kPt = 0.025f, kClick = 0.15f, kDrv = 1.2f; break;
        case 1: kBend = 3.2f, kPt = 0.008f, kClick = 1.f, kDrv = 2.5f; break;
        case 2: kBend = 1.5f, kPt = 0.012f, kClick = 0.2f, kDrv = 1.5f; break;
        case 3: kBend = 4.5f, kPt = 0.01f, kClick = 0.8f, kDrv = 6.f; break;
        default: kBend = 0.4f, kPt = 0.01f, kClick = 0.f, kDrv = 1.f; break;
    }
    kBend *= (0.4f + 1.2f * kCh) * 2.f * Bk[B0];           // + DROP depth
    kClick *= 2.f * kCh * 2.f * Bk[B2];                    // + CLICK
    kDrv = fmaxf(1.f, kDrv * exp2f(2.f * (Bk[B3] - 0.5f))); // + BODY
    const float kPc   = Coef(kPt * exp2f(2.f * (Bk[B1] - 0.5f))); // DROP time
    const float kDrvN = 1.f / tanhf(kDrv);
    const float kFmI  = 3.f * kCh; // FM kick: index
    // snare: TUNE 140..350 Hz, CHARACTER = snappy (noise vs body)
    const float* Ps   = prm[SNARE];
    const float  sF   = 140.f * powf(2.5f, Ps[P_TUNE]) * K.sTune;
    const float  sDec = (0.05f + 0.25f * Ps[P_DECAY]) * K.sDec * dl;
    const float  sBc  = Coef(sDec);
    const float* Bs   = prmB[SNARE];
    const float  sNc  = Coef(sDec * (K.snare == 1 ? 1.6f : 1.1f) * exp2f(2.f * (Bs[B1] - 0.5f)));
    const float  snap = Ch(SNARE);
    const float  sHpC = pn::OnePole((K.snare == 1 ? 1800.f : 900.f) * exp2f(2.f * (Bs[B0] - 0.5f)), sr);
    const float  sRat = 1.4f + 0.5f * Bs[B3]; // 2nd tone ratio
    const uint32_t cGap = (uint32_t)(0.01f * sr);
    const float  cBc  = Coef(0.0035f), cTc = Coef(sDec * 1.2f);
    if(K.snare == 2)
        sn.bp.Set(1100.f * sF / 200.f, 1.6f);
    else if(K.snare == 3)
        sn.bp.Set(sF * 6.f, 12.f);
    // hats: K0 = PITCH + DECAY (CCW low + long, CW high + tight), K1 =
    // TONE (high-pass 3..10 kHz), CHARACTER = metal -> noise
    float hScale[2], hAc[2], hHpC[2], hNz[2], hRing[2], hSpread[2];
    const float   chokeC  = Coef(0.003f);
    const uint8_t hMod[2] = {K.hat1, K.hat2};
    for(int h = 0; h < 2; h++)
    {
        const float* P  = prm[HAT1 + h];
        const float* PB = prmB[HAT1 + h];
        hScale[h]       = (0.7f + 0.9f * P[P_TUNE]) * (h ? K.h2Scale : K.h1Scale);
        hAc[h] = Coef(0.012f * powf(18.f, 1.f - P[P_TUNE]) * K.hDec * dl
                      * powf(8.f, PB[B0])); // OPEN
        const float tone = 3000.f * powf(3.3f, P[P_DECAY]);
        hHpC[h]          = pn::OnePole(tone, sr);
        hNz[h]           = Ch(HAT1 + h);
        hRing[h]         = 1.5f * PB[B1];
        hSpread[h]       = 0.5f + PB[B2];
        hat[h].pk.Set(fminf(tone * 1.3f, 16000.f), 8.f);
        if(hMod[h] == 1)
            hat[h].bp.Set(fminf(6000.f * hScale[h], 16000.f), 1.1f);
        else if(hMod[h] == 4)
            hat[h].bp.Set(fminf(9000.f * hScale[h], 17000.f), 9.f);
    }
    // bass: TUNE C1..C4 (MIDI ch 4 sets the note), DECAY 80 ms..2 s,
    // CHARACTER = timbre (sub harmonics / acid env / pulse width / FM index
    // / reese detune)
    const float* Pb   = prm[BASS];
    const float* Bb   = prmB[BASS];
    const float  bAc  = Coef(0.08f * powf(25.f, Pb[P_DECAY]) * K.bDec * dl);
    const float  bCh  = Ch(BASS);
    const float  bFc  = Coef((0.05f + 0.25f * Pb[P_DECAY] * dl) * exp2f(3.f * (Bb[B1] - 0.5f)));
    const float  bAtt = 1.f / (0.002f * sr);
    const float  bGl  = 1.f - Coef(0.001f + 0.3f * Bb[B0] * Bb[B0]); // GLIDE
    const float  bRes = Bb[B2];
    const float  bSub = Bb[B3];
    if(K.bass == 1)
        bs.lp.Set(fminf(bs.fc * (2.f + 30.f * bCh * bs.fenv), 12000.f), 0.8f + 9.f * bRes);
    else if(K.bass == 2 || K.bass == 4)
        bs.lp.Set(fminf(bs.fc * (3.f + 14.f * bCh) * (1.f + 3.f * bs.fenv * Bb[B1]), 9000.f),
                  0.8f + 4.f * bRes);
    // chord: TUNE root C2..C7, DECAY 80 ms..2 s, CHARACTER = chord
    const float* Pc   = prm[CHORD];
    const float* Bc   = prmB[CHORD];
    const float  cDec = 0.08f * powf(25.f, Pc[P_DECAY]) * dl;
    const float  cAc  = Coef(cDec);
    const float  cFc  = Coef(cDec * (K.chord == 3 ? 0.12f : 0.45f));
    const float  cAtt = 1.f / ((K.chord == 4 ? 0.03f : 0.002f) * sr + Bc[B2] * Bc[B2] * sr); // ATTACK
    const float  cEnv = 2.f * Bc[B1]; // FILTER ENV amount
    {
        float cut = 1600.f, q = 0.8f;
        switch(K.chord)
        {
            case 0: cut = 300.f * exp2f(4.f * cEnv * cd.fenv * cd.vel), q = 2.5f; break;
            case 3: cut = 400.f * exp2f(5.f * cEnv * cd.fenv * cd.vel), q = 4.f; break;
            case 1: cut = 3500.f; break;
            default: cut = 6000.f; break;
        }
        cd.lp.Set(fminf(cut, 16000.f), q);
    }
    const float cNorm = 1.f / (2.f * (float)cd.n);
    // reso: TUNE root, DECAY = ring 0.2..6 s, CHARACTER = chord
    const float* Pr    = prm[RESO];
    const float  rRing = 0.2f * powf(30.f, Pr[P_DECAY]) * dl;
    const float  rDmp  = pn::Clamp(0.15f + 0.8f * (K.rBright + prmB[RESO][B0] - 0.5f), 0.05f, 0.98f);
    const float  rBurst = prmB[RESO][B3]; // the burst itself, heard
    float        rFb[kChordMax];
    for(int j = 0; j < kChordMax; j++)
        rFb[j] = powf(0.001f, rs.len[j] / (rRing * sr));
    const float rNorm = 1.f / (float)rs.n;
    // echo
    const float eD  = pn::Clamp(bt::st.period * 0.75f, 480.f, (float)(kEch - 64));
    const float eLc = pn::OnePole(3200.f, sr), eHc = pn::OnePole(120.f, sr);

    // ---- triggers
    for(int v = 0; v < kV; v++)
    {
        const float r = req[v];
        if(r > 0.f)
        {
            req[v] = 0.f;
            Hit(v, r, K);
        }
    }

    // ---- grit
    const bool  grit = K.q > 0.f;
    const float q    = grit ? K.q : 2048.f;
    const float hInc = (grit ? K.holdHz : 24000.f) / sr;
    const float gC   = pn::OnePole(grit ? fminf(K.holdHz * 0.38f, 12000.f) : 9000.f, sr);
    const float dN   = (grit ? 1.75f : 1.35f) / K.busDrive;

    for(size_t i = 0; i < size; i++)
    {
        const float xin = 0.5f * (in[0][i] + in[1][i]);
        const float nz  = rng.B();
        float       oL = 0.f, oR = 0.f, rvL = 0.f, rvR = 0.f, ev = 0.f;
        auto        mix = [&](int v, float x) {
            x *= G[v] * lvG[v];
            if(dComp[v] > 0.f)
                x = Drive(x, dPre[v], dM[v], dComp[v]);
            if(fOn[v])
            {
                float lo, hi;
                vf[v].Run(x, lo, hi);
                x = (fHp[v] ? hi : lo) * fG[v];
            }
            if(v == KICK || v == BASS)
                oL += x, rvL += x * snd[v];
            else
                oR += x, rvR += x * snd[v];
            ev += x * esnd[v];
        };

        // KICK
        if(kk.amp > 1e-4f || kk.cl > 1e-4f)
        {
            const float f = kF * (1.f + kBend * kk.pe);
            kk.pe *= kPc;
            kk.ph = Wrap(kk.ph + f * isr);
            float y;
            switch(K.kick)
            {
                case 2: // FM: a sine phase-modulated by its octave, index decays
                    kk.mph = Wrap(kk.mph + 2.f * f * isr);
                    y = sinf(kTwoPi * kk.ph + kFmI * kk.pe * sinf(kTwoPi * kk.mph));
                    break;
                case 3: // distorted: sine + low noise body
                    kk.nlp += (nz - kk.nlp) * 0.08f;
                    y = sinf(kTwoPi * kk.ph) + 0.5f * kk.nlp * kk.pe;
                    break;
                case 4: y = Tri(kk.ph); break; // blip
                default: y = sinf(kTwoPi * kk.ph); break;
            }
            y = y * kk.amp + nz * kk.cl * kClick * 0.5f;
            kk.amp *= kAc;
            kk.cl *= 0.96f;
            mix(KICK, tanhf(y * kDrv) * kDrvN);
        }
        // SNARE
        if(sn.body > 1e-4f || sn.nz > 1e-4f || sn.ct < 99999)
        {
            float y = 0.f;
            if(K.snare == 2) // clap: three bursts then a tail, band-passed
            {
                if(sn.ct == cGap || sn.ct == 2 * cGap)
                    sn.cb = fmaxf(sn.cb, 0.85f * sn.cvel);
                if(sn.ct == 3 * cGap)
                    sn.ctail = 0.75f * sn.cvel;
                const float env = fmaxf(sn.cb, sn.ctail);
                sn.cb *= cBc;
                sn.ctail *= cTc;
                float lo, hi;
                y = sn.bp.Run(nz, lo, hi) * env * 2.f;
                // a little body under the clap (CHARACTER low = more body)
                sn.p1 = Wrap(sn.p1 + sF * isr);
                y += sinf(kTwoPi * sn.p1) * sn.body * (1.f - snap) * 0.6f;
                sn.body *= sBc;
                if(env < 1e-4f && sn.ct > 3 * cGap)
                    sn.ct = 99999, sn.nz = 0.f;
                else
                    sn.ct++;
            }
            else if(K.snare == 3) // rim: a ringing band-pass ping + click
            {
                float       lo, hi;
                const float ex = sn.ping ? 1.f : 0.f;
                sn.ping        = false;
                y = sn.bp.Run(ex * 6.f + nz * sn.nz * 0.25f * snap, lo, hi) * sn.body;
                sn.body *= sBc;
                sn.nz *= 0.97f;
                sn.ct = 99999;
            }
            else if(K.snare == 4) // FM: noise phase-modulates a sine
            {
                sn.p1 = Wrap(sn.p1 + sF * (1.f + 0.6f * sn.pe) * isr);
                sn.pe *= 0.993f;
                y = sinf(kTwoPi * sn.p1 + 2.5f * snap * nz * sn.nz) * sn.body;
                sn.body *= sBc;
                sn.nz *= sNc;
                sn.ct = 99999;
            }
            else // two-tone body + high-passed noise (808 / 909)
            {
                const float f = sF * (1.f + 0.5f * sn.pe);
                sn.pe *= 0.995f;
                sn.p1 = Wrap(sn.p1 + f * isr);
                sn.p2 = Wrap(sn.p2 + f * sRat * isr);
                const float body = (0.6f * sinf(kTwoPi * sn.p1) + 0.35f * sinf(kTwoPi * sn.p2))
                                   * sn.body;
                sn.body *= sBc;
                sn.lp += (nz - sn.lp) * sHpC;
                const float n = (nz - sn.lp) * sn.nz;
                sn.nz *= sNc;
                y     = body * (1.f - 0.45f * snap) + n * snap * 1.1f;
                sn.ct = 99999;
            }
            mix(SNARE, y);
        }
        // HATS
        static const float kMetal[6] = {205.3f, 304.4f, 369.6f, 522.7f, 540.f, 800.f};
        for(int h = 0; h < 2; h++)
        {
            Hat& H = hat[h];
            if(H.amp < 1e-4f)
                continue;
            float x;
            switch(hMod[h])
            {
                case 1: // noise band
                {
                    float lo, hi;
                    x = H.bp.Run(nz, lo, hi) * 1.4f;
                    break;
                }
                case 2: // ring metal: two squares multiplied, + noise
                {
                    H.ph[0] = Wrap(H.ph[0] + 540.f * hScale[h] * isr);
                    H.ph[1] = Wrap(H.ph[1] + 800.f * 1.47f * hScale[h] * isr);
                    x = Sq(H.ph[0]) * Sq(H.ph[1]) * (1.f - hNz[h]) + nz * hNz[h];
                    break;
                }
                case 3: // digital: sample & hold noise (crunchy)
                {
                    H.shPh += (6000.f + 14000.f * hNz[h]) * hScale[h] * isr;
                    if(H.shPh >= 1.f)
                        H.shPh -= 1.f, H.sh = nz;
                    x = H.sh;
                    break;
                }
                case 4: // tick: a high, ringing ping
                {
                    float       lo, hi;
                    const float ex = H.ping ? 1.f : 0.f;
                    x = H.bp.Run(ex * 5.f + nz * 0.3f * (0.3f + hNz[h]), lo, hi) * 1.5f;
                    break;
                }
                default: // 808 squares + noise
                {
                    float sum = 0.f;
                    for(int j = 0; j < 6; j++)
                    {
                        H.ph[j] = Wrap(H.ph[j] + 205.3f * powf(kMetal[j] / 205.3f, hSpread[h]) * hScale[h] * isr);
                        sum += Sq(H.ph[j]);
                    }
                    x = sum * (1.f / 6.f) * (1.f - hNz[h]) + nz * hNz[h];
                    break;
                }
            }
            H.ping = false;
            H.h1 += (x - H.h1) * hHpC[h];
            const float y1 = x - H.h1;
            H.h2 += (y1 - H.h2) * hHpC[h];
            const float y2 = y1 - H.h2;
            float       lo, hi;
            const float y  = (y2 + H.pk.Run(y2, lo, hi) * hRing[h]) * H.amp; // RING
            H.amp *= H.choke ? chokeC : hAc[h];
            mix(HAT1 + h, y);
        }
        // BASS
        if(bs.amp > 1e-4f)
        {
            bs.att = fminf(1.f, bs.att + bAtt);
            bs.fc += (bs.f - bs.fc) * bGl;
            const float dt = bs.fc * isr;
            bs.ph          = Wrap(bs.ph + dt);
            bs.sph         = Wrap(bs.sph + 0.5f * dt);
            float y;
            switch(K.bass)
            {
                case 1: // acid: saw into a resonant low-pass with an envelope
                {
                    float lo, hi;
                    bs.lp.Run(Saw(bs.ph, dt), lo, hi);
                    y = tanhf(lo * 1.5f);
                    break;
                }
                case 2: // pulse: width from CHARACTER, low-passed
                {
                    const float pw = 0.5f - 0.4f * bCh;
                    float       ph2 = bs.ph + pw;
                    if(ph2 >= 1.f)
                        ph2 -= 1.f;
                    float lo, hi;
                    bs.lp.Run(0.5f * (Saw(bs.ph, dt) - Saw(ph2, dt)), lo, hi);
                    y = lo * 1.4f;
                    break;
                }
                case 3: // FM: 2-op, ratio 1, index from CHARACTER, decaying
                    bs.mph = Wrap(bs.mph + dt);
                    y = sinf(kTwoPi * bs.ph + 4.f * bCh * bs.fenv * sinf(kTwoPi * bs.mph));
                    break;
                case 4: // reese: two detuned saws, low-passed
                {
                    const float dt2 = dt * exp2f((0.05f + 0.25f * bCh) / 12.f);
                    bs.ph2          = Wrap(bs.ph2 + dt2);
                    float lo, hi;
                    bs.lp.Run(0.5f * (Saw(bs.ph, dt) + Saw(bs.ph2, dt2)), lo, hi);
                    y = tanhf(lo * 1.6f);
                    break;
                }
                default: // sub: sine, CHARACTER adds harmonics
                    y = tanhf(sinf(kTwoPi * bs.ph) * (1.f + 3.f * bCh)) / tanhf(1.f + 3.f * bCh);
                    break;
            }
            y += bSub * sinf(kTwoPi * bs.sph); // SUB octave
            bs.fenv *= bFc;
            mix(BASS, y * bs.amp * bs.att / (1.f + 0.5f * bSub));
            bs.amp *= bAc;
        }
        // CHORD
        if(cd.amp > 1e-4f)
        {
            cd.att = fminf(1.f, cd.att + cAtt);
            float sum = 0.f;
            for(int j = 0; j < cd.n; j++)
            {
                const float dt = cd.inc[j][0];
                switch(K.chord)
                {
                    case 1: // organ: sine + 3rd harmonic
                        cd.ph[j][0] = Wrap(cd.ph[j][0] + dt);
                        sum += 1.6f * (sinf(kTwoPi * cd.ph[j][0])
                                       + 0.3f * sinf(3.f * kTwoPi * cd.ph[j][0]));
                        break;
                    case 2: // FM bell / EP
                        cd.ph[j][0] = Wrap(cd.ph[j][0] + dt);
                        cd.mph[j]   = Wrap(cd.mph[j] + dt * K.fmRatio);
                        sum += 2.f * sinf(kTwoPi * cd.ph[j][0]
                                          + 2.5f * cEnv * cd.fenv * sinf(kTwoPi * cd.mph[j]));
                        break;
                    case 4: // soft pad: two detuned sines
                        for(int u = 0; u < 2; u++)
                        {
                            cd.ph[j][u] = Wrap(cd.ph[j][u] + cd.inc[j][u]);
                            sum += sinf(kTwoPi * cd.ph[j][u]);
                        }
                        break;
                    default: // saws (stab, pluck): two detuned saws
                        for(int u = 0; u < 2; u++)
                        {
                            float&      ph = cd.ph[j][u];
                            const float d  = cd.inc[j][u];
                            ph             = Wrap(ph + d);
                            sum += Saw(ph, d);
                        }
                        break;
                }
            }
            float lo, hi;
            cd.lp.Run(sum * cNorm, lo, hi);
            mix(CHORD, tanhf(lo * 1.4f) * cd.amp * cd.att);
            cd.amp *= cAc;
            cd.fenv *= cFc;
        }
        // RESO
        if(rs.act > 0)
        {
            float x = 0.f;
            if(rs.exc > 0)
            {
                if(K.reso == 1)
                    x = rs.amp * (rs.exc > (int)(0.0003f * sr) ? 1.f : -1.f);
                else
                {
                    rs.nlp += (nz - rs.nlp) * rDmp;
                    x = rs.nlp * rs.amp * (K.reso == 2 ? 0.35f : 1.f);
                }
                rs.exc--;
            }
            float sum = 0.f;
            for(int j = 0; j < rs.n; j++)
            {
                const float y = pn::ReadFrac(rcBuf[j], kRcM, rs.w, rs.len[j]);
                rs.lp[j] += (y - rs.lp[j]) * rDmp;
                rcBuf[j][rs.w & kRcM] = pn::LoopClip(x + rs.lp[j] * rFb[j]);
                sum += y;
            }
            rs.w++;
            rs.act--;
            mix(RESO, sum * rNorm + x * rBurst * 0.5f);
        }

        // ---- bus: drive, grit
        float yo[2] = {oL, oR};
        if(K.busDrive > 1.01f)
            for(int c = 0; c < 2; c++)
                yo[c] = tanhf(yo[c] * K.busDrive) * dN;
        yo[0] *= K.lvl;
        yo[1] *= K.lvl;
        if(grit)
        {
            holdPh += hInc;
            if(holdPh >= 1.f)
            {
                holdPh -= 1.f;
                held[0] = roundf(yo[0] * q) / q;
                held[1] = roundf(yo[1] * q) / q;
            }
            for(int c = 0; c < 2; c++)
            {
                gLp[c] += (held[c] - gLp[c]) * gC;
                yo[c] = gLp[c];
            }
        }
        // ---- echo (ping-pong) and the two reverbs
        eDs += (eD - eDs) * 0.0005f;
        const float eL = pn::ReadFrac(ech[0], kEchM, ew, eDs);
        const float eR = pn::ReadFrac(ech[1], kEchM, ew, eDs);
        float       fbk[2] = {eR * 0.42f, eL * 0.42f};
        for(int c = 0; c < 2; c++)
        {
            eLp[c] += (fbk[c] - eLp[c]) * eLc;
            eHp[c] += (eLp[c] - eHp[c]) * eHc;
            fbk[c] = eLp[c] - eHp[c];
        }
        ech[0][ew & kEchM] = pn::LoopClip(ev + fbk[0]);
        ech[1][ew & kEchM] = pn::LoopClip(fbk[1]);
        ew++;
        // the kick + bass room hears them above ~200 Hz only (no boom)
        roomHp += (rvL - roomHp) * 0.026f;
        float rl, rr;
        Reverb(rvL - roomHp, rvR + 0.5f * (eL + eR), 0.76f, 0.8f, rl, rr);
        rr += 0.2f * (eL + eR);
        float o0 = yo[0] + rl * 1.4f;
        float o1 = yo[1] + rr * 0.6f + xin * 0.5f;
        // ---- PUSH: gentle extra saturation (unity for quiet signals)
        if(ps > 0.001f)
        {
            o0 = tanhf(o0 * pushG) / pushG * (1.f + 0.1f * ps);
            o1 = tanhf(o1 * pushG) / pushG * (1.f + 0.1f * ps);
        }
        // ---- kit change fade (2 ms)
        fadeG = pn::Clamp(fadeG + (fadeOut ? -fadeStep : fadeStep), 0.f, 1.f);
        out[0][i] = pn::Lim(o0 * fadeG);
        out[1][i] = pn::Lim(o1 * fadeG);
    }
}

// LEDs: 0 kick (red) / bass (orange) · 1 snare (white) / hats (yellow) ·
// 2 chord (violet) / reso (blue) · 3 = the voice the knobs edit; flashes
// when it plays
static const float kPageCol[kV][3] = {
    {1.f, 0.f, 0.f},    // KICK red
    {1.f, 1.f, 1.f},    // SNARE white
    {1.f, 0.85f, 0.f},  // HAT 1 yellow
    {0.6f, 1.f, 0.f},   // HAT 2 lime
    {1.f, 0.35f, 0.f},  // BASS orange
    {0.7f, 0.f, 1.f},   // CHORD violet
    {0.f, 0.3f, 1.f},   // RESO blue
};
inline void Leds(LedOut& l, uint32_t now, float bf)
{
    (void)now;
    (void)bf;
    auto d = [](int v) {
        const float x = hitShow[v];
        hitShow[v]    = x * 0.8f;
        return x;
    };
    const float k = d(KICK), s = d(SNARE), h = fmaxf(d(HAT1), d(HAT2));
    const float b = d(BASS), c = d(CHORD), r = d(RESO);
    const float hv[kV] = {k, s, h, h, b, c, r};
    l.Set(0, fminf(1.f, k + b), fminf(1.f, 0.35f * b), 0.f);
    l.Set(1, fminf(1.f, s + h), fminf(1.f, s + 0.85f * h), s);
    l.Set(2, 0.7f * c, 0.f, fminf(1.f, c + r));
    const int   pg = page;
    const float b3 = 0.35f + 0.65f * fminf(hv[pg] * 2.f, 1.f);
    // hold + turn (2nd parameters): the page colour mixed with white
    const float w = layerB ? 0.5f : 0.f;
    l.Set(3, fminf(1.f, kPageCol[pg][0] * b3 + w), fminf(1.f, kPageCol[pg][1] * b3 + w),
          fminf(1.f, kPageCol[pg][2] * b3 + w));
}

} // namespace td7
