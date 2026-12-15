// SatKickEngine.h - SAT KICK: an audio saturator + filter with a kick drum
// and a hi-hat that run through the same saturator and filter, and two
// input low-pass gates.
//
// Every parameter is on a front knob (layer 1). There is NO second layer
// and NO hold + turn. Holding the button = PUSH: about 10 % more drive,
// faded in (0.35 s) and out (0.6 s).
//
//   audio in -- LPGs -- x duck --+--> SATURATOR (K0) --> FILTER (K1) --+-> out
//   kick ------------- x K6 -----+                                    |
//   hi-hat ----------------------/                                    |
//   kick x (1 - K6), clean -------------------------------------------/
//
// KITS     SW0 x SW1 = 9 combinations of a KICK, a HI-HAT and a SATURATOR
//          (see kKit below). A switch change fades out and in over 2 ms.
// LPGs     in L = BASS LPG (dark, a bit longer), in R = MID / TREBLE LPG
//          (bright, snappy), summed to mono. The gate pings both, CV 6
//          pings the bass one. Decay follows K4. With no ping for 2 s the
//          gates open by themselves and the input passes straight (stereo),
//          so the mode works as a plain saturator too.
// KNOBS    K0 DRIVE   0 = clean. First half warm, second half hard.
//                     Level-matched: dirtier, not louder.
//          K1 FILTER  noon = open. CCW low-pass down to ~70 Hz, CW high-
//                     pass up to ~8 kHz. Resonance rises away from noon,
//                     peaks halfway and eases off at the ends.
//          K2 KICK LEVEL -> DUCK   CCW..noon: kick level 0..full, and
//                     the audio already ducks a little under it (-3 dB at
//                     noon). noon..CW: kick stays full and the duck gets
//                     deeper, up to -20 dB (sidechain pump).
//          K3 KICK PITCH  (knob + CV), range set by the kit.
//          K4 KICK DECAY -> BOOM; also the hat decay and the LPG decay.
//          K5 KICK PUNCH   CCW soft round thump, no click; CW hard click +
//                     a big fast pitch drop.
//          K6 KICK -> FX   CCW..noon: the kick moves from clean (bypassing
//                     drive and filter) into the saturator + filter.
//                     noon..CW: extra kick-only distortion on top.
// TRIGGERS gate jack = KICK + pings both LPGs
//          CV 6 jack = BASS/KICK: the kick + pings the bass LPG (in L)
//          CV 7 jack = HI-HAT
//          USB MIDI: note 35 bass/kick, 42 / 44 / 46 hat, any other = kick.
//          K2 fully CCW = no kick (the LPGs and the hat still play).
#pragma once
#include "daisy_seed.h"
#include <string.h>
#include <math.h>
#include "Panel.h"
#include "BeatTracker.h"

namespace skk
{
using namespace daisy;

static constexpr float kTwoPi = 6.2831853f;

static float sr = 48000.f, isr = 1.f / 48000.f;

// three trigger voices: the gate, CV 6 and CV 7 jacks, USB MIDI notes
enum Voice
{
    V_KICK,     // kick + pings both LPGs
    V_BASSKICK, // kick + pings the bass LPG (in L)
    V_HAT,      // hi-hat
    V_COUNT
};
static volatile uint32_t trigReq[V_COUNT] = {0, 0, 0};
static volatile float    trigVel[V_COUNT] = {1.f, 1.f, 1.f};
static uint32_t          trigSeen[V_COUNT] = {0, 0, 0};
inline void Fire(int v, float vel)
{
    trigVel[v] = vel;
    trigReq[v] = trigReq[v] + 1;
}

// button held = PUSH: about 10 % more drive, eased in / out
static volatile bool push = false;
static float         pushA = 0.f;

// ----------------------------------------------------------------- kits ---
// kick wave: 0 sine, 1 triangle (blip), 2 FM (sine modulated by its
// octave), 3 sine + a noise body (distorted)
// hat model: 0 808 squares, 1 noise band, 2 ring metal, 3 digital S&H
// noise, 4 tick (a high ringing ping)
// saturator: 0 TAPE (tanh), 1 TUBE (asymmetric, even harmonics), 2 FOLD
struct Kit
{
    const char* name;
    uint8_t     wave;
    float       tune, bend, pt, click, dec, drv; // kick (multipliers)
    uint8_t     hat;
    float       hatHz, hatDec, hatG;              // hat
    uint8_t     sat;
    float       lvl;                              // output trim
};
static constexpr int kKits = 9;
static const Kit kKit[kKits] = {
    // name                       wave tune  bend pt   click dec  drv  hat hatHz  hDec hG    sat lvl
    {"808 BOOM / SOFT HAT / TAPE",  0, 1.f,  1.f, 1.4f, 0.3f, 1.2f, 1.2f, 0, 6500.f, 1.2f, 1.f, 0, 0.93f},
    {"909 / BRIGHT HAT / TUBE",     0, 1.1f, 1.3f,0.6f, 1.4f, 0.8f, 2.f,  1, 8000.f, 0.9f, 0.8f, 1, 1.12f},
    {"RUMBLE / METAL HAT / FOLD",   3, 0.85f,1.1f,1.2f, 0.6f, 1.4f, 3.f,  2, 6000.f, 1.f,  0.9f, 2, 0.80f},
    {"TIGHT / TICK / TAPE",         0, 1.4f, 0.8f,0.5f, 1.6f, 0.5f, 1.5f, 4, 9000.f, 0.6f, 1.1f, 0, 1.19f},
    {"DEEP SUB / DARK HAT / TUBE",  0, 0.75f,0.6f,2.f,  0.f,  1.6f, 1.f,  0, 5000.f, 1.4f, 1.2f, 1, 1.06f},
    {"DISTORTED / DIGITAL / FOLD",  3, 1.f,  1.6f,0.8f, 1.f,  1.f,  5.f,  3, 7000.f, 1.f,  0.7f, 2, 0.79f},
    {"BLIP / BRIGHT HAT / TAPE",    1, 1.5f, 0.3f,1.f,  0.f,  0.6f, 1.f,  0, 9000.f, 0.7f, 1.2f, 0, 1.32f},
    {"HARD 909 / NOISE HAT / FOLD", 0, 1.05f,1.5f,0.6f, 1.8f, 0.9f, 3.f,  1, 9000.f, 1.1f, 0.8f, 2, 0.86f},
    {"FM THUMP / RING HAT / TUBE",  2, 1.f,  1.f, 1.f,  0.4f, 1.f,  1.5f, 2, 7000.f, 0.8f, 0.9f, 1, 1.09f},
};

// TPT state-variable filter (low / high / band)
struct Svf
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

static Svf   flt[2];
static float dcX[2] = {0, 0}, dcY[2] = {0, 0};

struct Kick
{
    float ph = 0.f, mph = 0.f, pe = 0.f, amp = 0.f, cl = 0.f, dk = 0.f, dkS = 0.f, nlp = 0.f;
} kk;

// vactrol-style low-pass gates, 0 = in L (bass), 1 = in R (mid / treble).
// e = the "light": 1.5 ms rise, then a decay that slows down as it closes;
// both the level and the cutoff follow it
struct Lpg
{
    float e = 0.f;
    bool  rise = false;
    Svf   f;
};
static Lpg         lpg[2];
static const float kLpgLo[2]  = {30.f, 150.f}; // cutoff when closed
static const float kLpgOct[2] = {6.5f, 7.f};   // octaves when fully open
static const float kLpgDec[2] = {1.2f, 0.6f};  // decay x K4
static volatile float lpgShow[2] = {0.f, 0.f};
// auto-open: no ping for 2 s -> the input passes straight (stereo)
static uint32_t sincePing = 0xFFFFFFFFu;
static float    openA     = 1.f;

static pn::Rng rng;

struct Hat
{
    float amp = 0.f, h1 = 0.f, h2 = 0.f, sh = 0.f, shPh = 0.f;
    float ph[6] = {0.f, 0.13f, 0.37f, 0.61f, 0.29f, 0.83f};
    bool  ping = false;
    Svf   bp;
} hh;
static const float    kHatF[6] = {205.3f, 304.4f, 369.6f, 522.7f, 540.f, 800.f};
static volatile float hatShow  = 0.f;

static bool gateWas = false;
// kit change: fade out 1 ms, swap, fade in 1 ms. Every switch change also
// RANDOMISES the kit a little: kick tune, drop, drop time, click, decay and
// body drive, hat tone and decay (the kick, hat and saturator types stay)
static int   curKit = 0;
static Kit   kitW; // the working (randomised) copy
inline float Rv(float amt) { return 1.f + amt * rng.B(); }
inline void  Randomise(Kit& k)
{
    k.tune *= exp2f(0.08f * rng.B());
    k.bend *= Rv(0.3f);
    k.pt *= Rv(0.3f);
    k.click = fmaxf(0.f, k.click * Rv(0.4f));
    k.dec *= Rv(0.25f);
    k.drv = fmaxf(1.f, k.drv * Rv(0.3f));
    k.hatHz *= exp2f(0.25f * rng.B());
    k.hatDec *= Rv(0.3f);
}
static float fadeG  = 1.f;

// UI read-out
static volatile float level = 0.f, kickShow = 0.f, driveShow = 0.f,
                      filtShow = 0.f;
static volatile int   showKit = 0;

inline void Clear()
{
    for(int c = 0; c < 2; c++)
    {
        flt[c].Reset();
        dcX[c] = dcY[c] = 0.f;
        lpg[c] = Lpg();
    }
    kk        = Kick();
    hh        = Hat();
    pushA     = 0.f;
    sincePing = 0xFFFFFFFFu;
    openA     = 1.f;
}
inline void Init(float s)
{
    sr  = s;
    isr = 1.f / s;
    Clear();
}
inline void Activate(const Panel& p)
{
    for(int v = 0; v < V_COUNT; v++)
        trigSeen[v] = trigReq[v]; // no stale hits from before
    curKit = p.row * 3 + p.col;
    kitW   = kKit[curKit]; // entering the mode: the kit as designed
    fadeG  = 1.f;
}

inline float Coef(float sec) { return expf(-1.f / (fmaxf(sec, 1e-4f) * sr)); }

// the three saturators, z already scaled by the drive
inline float Shape(float z, int ch, float fold)
{
    switch(ch)
    {
        case 0: return tanhf(z);
        case 1:
            return z >= 0.f ? 1.f - expf(-z) : (expf(1.6f * z) - 1.f) / 1.6f;
        default:
        {
            const float s = tanhf(z);
            return s + (sinf(s * (1.6f + 2.6f * fold)) - s) * fold;
        }
    }
}

inline void HatTrigger(float vel)
{
    hh.amp  = vel;
    hh.ping = true;
    hatShow = 1.f;
}

// kick; lpgMask: which input LPGs it pings (bit 0 = bass, bit 1 = treble)
inline void Trigger(float vel, int lpgMask)
{
    if(kk.amp < 0.1f)
        kk.ph = kk.mph = 0.f; // a fresh hit starts on the zero crossing
    kk.pe    = 1.f;
    kk.amp   = vel;
    kk.cl    = vel;
    kk.dk    = 1.f;
    kickShow = 1.f;
    for(int c = 0; c < 2; c++)
        if(lpgMask & (1 << c))
            lpg[c].rise = true;
    if(lpgMask)
        sincePing = 0;
}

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
    showKit             = curKit;
    const Kit&  K       = kitW;
    const int   ch      = K.sat;
    const bool  fadeOut = pos != curKit;
    const float fadeSt  = 1.f / (0.001f * sr);

    // ---- triggers: gate edge = kick + both LPGs; jacks / MIDI
    if(p.gate && !gateWas)
        Trigger(1.f, 3);
    gateWas = p.gate;
    for(int v = 0; v < V_COUNT; v++)
        if(trigReq[v] != trigSeen[v])
        {
            trigSeen[v] = trigReq[v];
            if(v == V_HAT)
                HatTrigger(trigVel[v]);
            else
                Trigger(trigVel[v], v == V_KICK ? 3 : 1);
        }

    // ---- PUSH (button): about 10 % more drive, eased (smoothstep)
    {
        const float st = (float)size / ((push ? 0.35f : 0.6f) * sr);
        pushA          = pn::Clamp(pushA + (push ? st : -st), 0.f, 1.f);
    }
    const float ps = pushA * pushA * (3.f - 2.f * pushA);

    // ---- LPGs: cutoffs once per block (from the light), decays; open by
    // themselves after 2 s without a ping
    float       lpA[2], lpB[2];
    const float lpRise = 1.f / (0.0015f * sr);
    for(int c = 0; c < 2; c++)
    {
        const float e = lpg[c].e;
        lpg[c].f.Set(kLpgLo[c] * exp2f(kLpgOct[c] * e), 0.6f);
        const float tau = 0.06f * powf(25.f, p.k[4]) * kLpgDec[c];
        lpA[c]     = Coef(tau);       // open: fast
        lpB[c]     = Coef(tau * 3.f); // nearly closed: slow vactrol tail
        lpgShow[c] = e;
    }
    const bool  gated  = sincePing < (uint32_t)(2.f * sr);
    const float openSt = gated ? -1.f / (0.002f * sr) : 1.f / (0.3f * sr);
    if(sincePing < 0xF0000000u)
        sincePing += (uint32_t)size;

    // ---- K0 DRIVE (+ PUSH: 10 % more)
    const float u     = fminf(1.f, p.k[0] + 0.1f * ps);
    const float pre   = 1.f + 18.f * u * u;
    const float fold  = pn::Clamp((u - 0.5f) * 2.f, 0.f, 1.f);
    const float wet   = pn::Clamp(u * 12.f, 0.f, 1.f); // 0 = clean bypass
    // level match at a typical peak (0.5); FOLD is matched on its tanh
    // stage (the fold itself can land near 0), plus a make-up as it folds
    const float comp  = ch == 2 ? 0.5f / tanhf(0.5f * pre) * (1.f + 0.6f * fold)
                                : 0.5f / fabsf(Shape(0.5f * pre, ch, 0.f));
    driveShow         = u;

    // ---- K1 FILTER
    const float fd  = p.k[1] - 0.5f;
    const float t   = fminf(fabsf(fd) * 2.f, 1.f);
    const bool  fOn = t > 0.03f;
    const bool  fHp = fd > 0.f;
    float       fG  = 1.f;
    if(fOn)
    {
        // gentler at the ends than the drum filter: a closed low-pass sits
        // right on the kick's fundamental
        const float q  = 0.7f + 6.f * t * (1.f - t) + 0.4f * t;
        const float hz = fHp ? 30.f * exp2f(t * 8.f)       // up to ~7.7 kHz
                             : 18000.f * exp2f(-t * 8.f);  // down to ~70 Hz
        for(int c = 0; c < 2; c++)
            flt[c].Set(hz, q);
        fG = 1.f / (1.f + 0.25f * (q - 0.7f));
    }
    filtShow = fHp ? t : -t;

    // ---- K2 KICK LEVEL -> DUCK
    const float lv   = pn::Clamp(p.k[2] * 2.f, 0.f, 1.f);
    const float kLvl = 0.8f * lv * lv;
    const float duck = 0.3f * lv
                       + 0.6f * pn::Clamp((p.k[2] - 0.5f) * 2.f, 0.f, 1.f);

    // ---- K3 PITCH, K4 DECAY -> BOOM, K5 PUNCH (scaled by the kit)
    const float f0   = 30.f * exp2f(2.f * pn::Clamp(p.k[3], 0.f, 1.f)) * K.tune;
    const float dec  = 0.04f * powf(40.f, p.k[4]) * K.dec; // 40 ms .. 1.6 s
    const float ac   = Coef(dec);
    const float pc   = Coef((0.006f + 0.05f * p.k[4] * p.k[4] + 0.01f * (1.f - p.k[5])) * K.pt);
    const float bend = (0.6f + 7.f * p.k[5] * p.k[5]) * K.bend;
    const float clk  = pn::Clamp((p.k[5] - 0.2f) * 1.25f, 0.f, 1.f) * K.click;
    const float kDrv = K.drv, kDrvN = 1.f / tanhf(K.drv);
    const float fmI  = 1.f + 3.f * p.k[5]; // FM kick index
    const float dkC  = Coef(0.06f + 0.35f * p.k[4]); // duck release
    const float dkA  = 1.f - Coef(0.002f);           // duck attack 2 ms
    // hi-hat: decay follows K4 (25..200 ms x kit)
    const float hatC  = Coef(0.025f * powf(8.f, p.k[4]) * K.hatDec);
    const float hatHp = pn::OnePole(K.hatHz, sr);
    if(K.hat == 1)
        hh.bp.Set(fminf(K.hatHz * 1.1f, 16000.f), 1.1f);
    else if(K.hat == 4)
        hh.bp.Set(fminf(K.hatHz * 1.2f, 17000.f), 9.f);

    // ---- K6 KICK -> FX
    const float kFxW  = pn::Clamp(p.k[6] * 2.f, 0.f, 1.f);
    const float kDirt = pn::Clamp((p.k[6] - 0.5f) * 2.f, 0.f, 1.f);
    const float kPre  = 1.f + 8.f * kDirt;
    const float kComp = 1.f / tanhf(kPre * 0.7f) * 0.7f;

    float pk = 0.f;
    for(size_t i = 0; i < size; i++)
    {
        const float nz = rng.B();
        // ---- kick voice
        float kick = 0.f;
        if(kk.amp > 1e-4f || kk.cl > 1e-4f)
        {
            const float f = f0 * (1.f + bend * kk.pe);
            kk.pe *= pc;
            kk.ph += f * isr;
            if(kk.ph >= 1.f)
                kk.ph -= 1.f;
            float y;
            switch(K.wave)
            {
                case 1: y = 4.f * fabsf(kk.ph - 0.5f) - 1.f; break; // blip
                case 2:                                             // FM
                    kk.mph += 2.f * f * isr;
                    if(kk.mph >= 1.f)
                        kk.mph -= 1.f;
                    y = sinf(kTwoPi * kk.ph + fmI * kk.pe * sinf(kTwoPi * kk.mph));
                    break;
                case 3: // sine + a low noise body
                    kk.nlp += (nz - kk.nlp) * 0.08f;
                    y = sinf(kTwoPi * kk.ph) + 0.5f * kk.nlp * kk.pe;
                    break;
                default: y = sinf(kTwoPi * kk.ph); break;
            }
            y = y * kk.amp + nz * kk.cl * clk * 0.6f;
            kk.amp *= ac;
            kk.cl *= 0.96f; // ~0.5 ms click
            kick = tanhf(y * kDrv) * kDrvN * kLvl;
        }
        kk.dk *= dkC;
        kk.dkS += (kk.dk - kk.dkS) * dkA;
        const float dG = 1.f - duck * kk.dkS;

        // kick-only dirt (top half of K6), then split clean / into the FX
        float kf = kick * kFxW;
        if(kDirt > 0.f)
        {
            const float s = tanhf(kf * kPre);
            kf = (s + (sinf(s * 2.6f) - s) * kDirt * 0.6f) * kComp;
        }
        const float kc = kick * (1.f - kFxW);

        // ---- hi-hat (always through the saturator + filter)
        float hat = 0.f;
        if(hh.amp > 1e-4f)
        {
            float x;
            switch(K.hat)
            {
                case 1: // noise band
                {
                    float lo, hi;
                    x = hh.bp.Run(nz, lo, hi) * 1.4f;
                    break;
                }
                case 2: // ring metal
                    hh.ph[0] += 540.f * isr;
                    hh.ph[1] += 1176.f * isr;
                    for(int o = 0; o < 2; o++)
                        if(hh.ph[o] >= 1.f)
                            hh.ph[o] -= 1.f;
                    x = (hh.ph[0] < 0.5f ? 1.f : -1.f) * (hh.ph[1] < 0.5f ? 1.f : -1.f) * 0.7f
                        + 0.3f * nz;
                    break;
                case 3: // digital: sample & hold noise
                    hh.shPh += 12000.f * isr;
                    if(hh.shPh >= 1.f)
                        hh.shPh -= 1.f, hh.sh = nz;
                    x = hh.sh;
                    break;
                case 4: // tick: a high ringing ping
                {
                    float       lo, hi;
                    const float ex = hh.ping ? 1.f : 0.f;
                    x = hh.bp.Run(ex * 5.f + nz * 0.15f, lo, hi) * 1.5f;
                    break;
                }
                default: // 808 squares + noise
                {
                    float m = 0.f;
                    for(int o = 0; o < 6; o++)
                    {
                        hh.ph[o] += kHatF[o] * isr;
                        if(hh.ph[o] >= 1.f)
                            hh.ph[o] -= 1.f;
                        m += hh.ph[o] < 0.5f ? 1.f : -1.f;
                    }
                    x = m * (1.f / 6.f) * 0.6f + 0.4f * nz;
                    break;
                }
            }
            hh.ping = false;
            hh.h1 += (x - hh.h1) * hatHp;
            const float y1 = x - hh.h1;
            hh.h2 += (y1 - hh.h2) * hatHp;
            hat = (y1 - hh.h2) * hh.amp * 0.55f * K.hatG;
            hh.amp *= hatC;
        }

        // ---- input: through the LPGs, or straight when they're open
        openA = pn::Clamp(openA + openSt, 0.f, 1.f);
        float g = 0.f;
        for(int c = 0; c < 2; c++)
        {
            Lpg& L = lpg[c];
            if(L.rise)
            {
                L.e += lpRise;
                if(L.e >= 1.f)
                    L.e = 1.f, L.rise = false;
            }
            else
                L.e *= lpA[c] + (lpB[c] - lpA[c]) * (1.f - L.e);
            float lo, hi;
            L.f.Run(in[c][i], lo, hi);
            g += lo * L.e;
        }
        g *= 0.75f;
        float a[2];
        for(int c = 0; c < 2; c++)
            a[c] = (g + (in[c][i] - g) * openA) * dG;

        // ---- saturator, filter, kit fade
        fadeG = pn::Clamp(fadeG + (fadeOut ? -fadeSt : fadeSt), 0.f, 1.f);
        for(int c = 0; c < 2; c++)
        {
            const float x = a[c] + kf + hat;
            float       s = x;
            if(wet > 0.f)
            {
                const float y = Shape(x * pre, ch, fold) * comp;
                s             = x + (y - x) * wet;
            }
            // DC blocker (~4 Hz: keeps the kick's sub)
            dcY[c] = s - dcX[c] + 0.9995f * dcY[c];
            dcX[c] = s;
            s      = dcY[c];
            if(fOn)
            {
                float lo, hi;
                flt[c].Run(s, lo, hi);
                s = (fHp ? hi : lo) * fG;
            }
            const float o = pn::Lim((s + kc) * K.lvl * fadeG);
            out[c][i]     = o;
            pk            = fmaxf(pk, fabsf(o));
        }
    }
    level = fmaxf(pk, level * 0.95f);
}

inline void Leds(LedOut& l, uint32_t now, float bf)
{
    (void)now;
    (void)bf;
    static const float kC[3][3] = {
        {1.f, 0.5f, 0.f}, // TAPE amber
        {1.f, 0.1f, 0.f}, // TUBE red-orange
        {0.9f, 0.f, 1.f}, // FOLD purple
    };
    const int   c  = kKit[showKit].sat;
    const float b0 = 0.15f + 0.85f * driveShow; // brighter = more drive
    l.Set(0, kC[c][0] * b0, kC[c][1] * b0, kC[c][2] * b0);
    // LED 1: filter, blue = low-pass, orange = high-pass, off = open
    const float f = filtShow;
    if(f < 0.f)
        l.Set(1, 0.f, 0.2f * -f, -f);
    else
        l.Set(1, f, 0.45f * f, 0.f);
    // LED 2: red = kick, pale blue = hi-hat
    const float k = kickShow, h = hatShow;
    l.Set(2, fminf(1.f, k + 0.5f * h), fminf(1.f, 0.1f * k + 0.6f * h),
          fminf(1.f, 0.1f * k + 0.9f * h));
    kickShow = k * 0.88f;
    hatShow  = h * 0.8f;
    // LED 3: the LPGs: green = bass gate, blue = mid / treble gate; dim
    // white while they're open (no pings)
    const float o = openA;
    l.Set(3, 0.3f * o, fminf(1.f, 0.3f * o + 0.9f * lpgShow[0] * (1.f - o)),
          fminf(1.f, 0.3f * o + 0.9f * lpgShow[1] * (1.f - o)));
}

} // namespace skk
