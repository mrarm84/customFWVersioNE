// fxspatial2_render.cpp - renders WAVs from the REAL FX SPACE engine
// (common/FxSpatialEngine2.h: delays, reverse delays, choruses, StarLab
// reverbs, output drive + VCA), compiled for the PC. Driven like the firmware: 8-sample
// blocks, a 120 BPM clock on the gate, a hat on CV 6 every beat.
//
//   build:  g++ -O2 -std=gnu++17 -I host -I ../../common -I ../../DaisySP/Source
//               fxspatial2_render.cpp ../../DaisySP/Source/Filters/svf.cpp -o fxspatial2_render.exe
//   run:    fxspatial2_render.exe ../renders
#include "FxSpatialEngine2.h"
#include <cstdio>
#include <string>
#include <vector>

static const float SR = 48000.f;
static const int   B  = 8;

static const char* kName[fxb::E_COUNT] = {
    "delay",  "ping", "dub",  "choecho", "multitap", "reverse",  "flip",    "chorus",
    "ensemble", "phaser", "hall", "dark", "hpfverb", "echoverb", "revverb", "shimmer"};
static float gInGain = 1.f; // loud-input test

// test input: a minor chord of saws (L / R voiced apart) + a hat-like tick
static bool gMute = false; // jump test: input off
static bool gMono = false; // IN R unpatched: R = L = kick + chord
static float Chord(int i)
{
    static const float f[2][3] = {{110.f, 130.81f, 164.81f}, {220.f, 261.63f, 329.63f}};
    float s = 0.f;
    for(int c = 0; c < 2; c++)
        for(int k = 0; k < 3; k++)
        {
            const float ph = fmodf((float)i * f[c][k] / SR, 1.f);
            s += (2.f * ph - 1.f) * 0.07f;
        }
    // chord stabs on the off-beat, 3/8 of a beat long (120 BPM)
    const int   o   = (i + 12000) % 24000;
    const float env = o < 9000 ? 1.f : 0.f;
    static uint32_t r = 22222;
    r ^= r << 13, r ^= r >> 17, r ^= r << 5;
    const float tik = ((r >> 8) * (1.f / 8388608.f) - 1.f) * 0.12f
                      * expf(-(float)((i + 6000) % 12000) / 250.f);
    return s * env + tik;
}
static float Kick(int i)
{
    const int   t  = i % 24000; // on the beat
    const float ts = (float)t / SR;
    const float ph = 45.f * ts + (110.f / 30.f) * (1.f - expf(-30.f * ts));
    return 0.7f * sinf(6.2831853f * ph) * expf(-ts * 7.f);
}
static float In(int i, int c)
{
    if(gMute)
        return 0.f;
    if(gMono)
        return (Kick(i) + Chord(i)) * gInGain;
    return (c == 0 ? Kick(i) : Chord(i)) * gInGain;
}

static void WriteWav(const std::string& path, const std::vector<float>& lr)
{
    FILE* f = fopen(path.c_str(), "wb");
    if(!f)
        return;
    const uint32_t n = (uint32_t)lr.size(), bytes = n * 2;
    auto u32 = [&](uint32_t v) { fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { fwrite(&v, 2, 1, f); };
    fwrite("RIFF", 1, 4, f);
    u32(36 + bytes);
    fwrite("WAVEfmt ", 1, 8, f);
    u32(16), u16(1), u16(2), u32((uint32_t)SR), u32((uint32_t)SR * 4), u16(4), u16(16);
    fwrite("data", 1, 4, f);
    u32(bytes);
    for(float v : lr)
    {
        const float c = v > 1.f ? 1.f : (v < -1.f ? -1.f : v);
        const short s = (short)(c * 32767.f);
        fwrite(&s, 2, 1, f);
    }
    fclose(f);
}

struct Stats
{
    float peak = 0.f, sum = 0.f, wetSum = 0.f;
    long  n = 0, nan = 0;
};

// run `secs` seconds; ctl(t) may change the controls; hat on every beat
template <typename F>
static Stats Run(fxb::Controls& c, float secs, std::vector<float>& wav, bool kicks,
                 F ctl, long& pos)
{
    Stats st;
    const int blocks = (int)(secs * SR / B);
    for(int b = 0; b < blocks; b++)
    {
        float il[B], ir[B], ol[B], orr[B];
        for(int i = 0; i < B; i++)
            il[i] = In((int)pos + i, 0), ir[i] = In((int)pos + i, 1);
        const bool gate = (pos % 24000) < 2400;
        if(kicks && (pos % 24000) < B)
            fxb::Hat(1.f);
        ctl((float)b * B / SR, c);
        const float* in[2]  = {il, ir};
        float*       out[2] = {ol, orr};
        bt::Process(il, ir, B, gate);
        if((b & 31) == 0)
            bt::Update();
        fxb::wetAcc = 0.f;
        fxb::Process(c, in, out, B);
        st.wetSum += fxb::wetAcc;
        if(b % 6 == 0)
            fxb::Service(); // the main loop, ~1 ms per pass
        for(int i = 0; i < B; i++)
        {
            for(float v : {ol[i], orr[i]})
            {
                if(v != v)
                    st.nan++;
                st.peak = fmaxf(st.peak, fabsf(v));
                st.sum += v * v;
            }
            wav.push_back(ol[i]);
            wav.push_back(orr[i]);
            st.n++;
        }
        pos += B;
    }
    return st;
}

static float Db(float x) { return 20.f * log10f(fmaxf(x, 1e-9f)); }

int main(int argc, char** argv)
{
    const std::string dir = argc > 1 ? argv[1] : ".";
    fxb::Init(SR);
    bt::Init(SR);
    long  pos = 0;
    int   bad = 0;
    auto  none = [](float, fxb::Controls&) {};

    // ---- every engine: 8 s, mod SWEEP 1 bar, depth 0.5, kicks on
    printf("engine     peak dB  rms dB  wet dB  nan\n");
    for(int e = 0; e < fxb::E_COUNT; e++)
    {
        fxb::Controls c;
        c.engine = (e + 0.5f) / fxb::E_COUNT;
        c.a = 0.5f, c.b = 0.5f, c.dist = 0.3f, c.depth = 0.5f, c.place = 0.5f;
        c.rate = 0, c.shape = 0, c.hat = 0.3f;
        std::vector<float> wav, scratch;
        Run(c, 0.7f, scratch, false, none, pos); // the old engine's tail dies
        Stats s = Run(c, 8.f, wav, true, none, pos);
        const float rms = sqrtf(s.sum / (2.f * s.n));
        const float wet = sqrtf(s.wetSum / (2.f * s.n));
        printf("%-9s  %6.1f  %6.1f  %6.1f  %ld   (cur=%d)\n", kName[e], Db(s.peak), Db(rms),
               Db(wet), s.nan, fxb::Current());
        if(s.nan || s.peak >= 1.f || fxb::Current() != e)
            bad++;
        WriteWav(dir + "/fx_" + std::to_string(e) + "_" + kName[e] + ".wav", wav);
    }

    // ---- K0 jumps: the new engine at once, the old one rings out 0.5 s.
    // Input stops 0.2 s before the jump so the tail is easy to hear; the wet
    // level is printed in 100 ms windows after the jump.
    {
        struct Jump
        {
            int         from, to;
            const char* name;
        };
        const Jump jumps[] = {{fxb::E_HALL, fxb::E_DELAY, "hall_to_delay"},
                              {fxb::E_DELAY, fxb::E_CHORUS, "delay_to_chorus"},
                              {fxb::E_DELAY, fxb::E_REVERSE, "delay_to_reverse"},
                              {fxb::E_HALL, fxb::E_REVVERB, "hall_to_revverb"},
                              {fxb::E_ECHOVERB, fxb::E_SHIMMER, "echoverb_to_shimmer"},
                              {fxb::E_CHORUS, fxb::E_PHASER, "chorus_to_phaser"}};
        for(const Jump& j : jumps)
        {
            fxb::Controls c;
            c.engine = (j.from + 0.5f) / fxb::E_COUNT;
            c.a = 0.5f, c.b = 0.7f, c.dist = 0.3f, c.depth = 0.3f, c.place = 0.5f;
            std::vector<float> wav;
            gMute = false;
            Run(c, 2.8f, wav, false, none, pos);
            gMute = true;
            Run(c, 0.2f, wav, false, none, pos);
            c.engine = (j.to + 0.5f) / fxb::E_COUNT;
            const size_t jumpAt = wav.size();
            printf("jump %-16s wet dB per 100 ms:", j.name);
            float maxStep = 0.f;
            for(int w = 0; w < 10; w++)
            {
                const size_t at = wav.size();
                Stats        s  = Run(c, 0.1f, wav, false, none, pos);
                printf(" %5.1f", Db(sqrtf(s.wetSum / (2.f * s.n))));
                if(w == 0) // the jump itself: largest sample step
                    for(size_t i = at > 2 ? at - 2 : 0; i + 2 < at + 960; i++)
                        maxStep = fmaxf(maxStep, fabsf(wav[i + 2] - wav[i]));
            }
            float baseStep = 0.f; // the same 10 ms window, 0.1 s before
            for(size_t i = jumpAt - 9600; i < jumpAt - 9600 + 960; i++)
                baseStep = fmaxf(baseStep, fabsf(wav[i + 2] - wav[i]));
            const int k = fxb::kPre[j.from].kind;
            printf("  | step %.3f (before %.3f), old slot %s\n", maxStep, baseStep,
                   fxb::kPre[j.to].kind == k ? "same family"
                   : fxb::slot[k].st == fxb::S_CLEAN ? "cleared" : "NOT CLEARED");
            if(fxb::kPre[j.to].kind != k && fxb::slot[k].st != fxb::S_CLEAN)
                bad++;
            WriteWav(dir + "/jump_" + j.name + ".wav", wav);
            gMute = false;
        }
    }

    // ---- pulse modes x slow mod rates on DELAY (12 s each)
    const char* kShape[3] = {"smooth", "lpg", "vca"};
    const char* kRate[3]  = {"64bars", "8bars", "2beats"};
    for(int sh = 0; sh < 3; sh++)
        for(int r = 0; r < 3; r++)
        {
            fxb::Controls c;
            c.engine = (fxb::E_DELAY + 0.5f) / fxb::E_COUNT;
            c.dist = 0.3f, c.depth = 0.8f, c.place = 0.5f, c.rate = r, c.shape = sh;
            std::vector<float> wav, scratch;
            Run(c, 0.1f, scratch, false, none, pos);
            Stats s = Run(c, 12.f, wav, false, none, pos);
            printf("pulse %-6s rate %-6s peak %6.1f dB  nan %ld\n", kShape[sh], kRate[r],
                   Db(s.peak), s.nan);
            if(s.nan || s.peak >= 1.f)
                bad++;
            WriteWav(dir + "/pulse_" + kShape[sh] + "_" + kRate[r] + ".wav", wav);
        }

    // ---- THROW: the button every 2 s on a few engines, wet level per 50 ms
    for(int e : {fxb::E_DELAY, fxb::E_DUB, fxb::E_HALL, fxb::E_ECHOVERB, fxb::E_CHORUS})
    {
        fxb::Controls c;
        c.engine = (e + 0.5f) / fxb::E_COUNT;
        c.a = 0.5f, c.b = 0.6f, c.dist = 0.3f, c.depth = 0.4f, c.place = 0.5f;
        c.rate = 1, c.shape = e == fxb::E_HALL ? 1 : 0;
        std::vector<float> wav, scratch;
        Run(c, 0.7f, scratch, false, none, pos);
        float pk = 0.f;
        printf("throw %-9s wet dB per 50 ms:", kName[e]);
        for(int th = 0; th < 4; th++)
        {
            fxb::Throw();
            for(int w = 0; w < 40; w++)
            {
                Stats s = Run(c, 0.05f, wav, false, none, pos);
                if(th == 0 && (w % 3) == 0 && w < 24)
                    printf(" %5.1f", Db(sqrtf(s.wetSum / (2.f * s.n))));
                pk = fmaxf(pk, s.peak);
                if(s.nan)
                    bad++;
            }
        }
        printf("  | out peak %.1f dB\n", Db(pk));
        if(pk >= 1.f)
            bad++;
        WriteWav(dir + std::string("/throw_") + kName[e] + ".wav", wav);
    }

    // ---- hat: the K5 knob from CCW to CW, no input effect (dry only)
    {
        fxb::Controls c;
        c.engine = (fxb::E_DELAY + 0.5f) / fxb::E_COUNT;
        c.dist = 0.3f, c.depth = 0.f;
        std::vector<float> wav;
        float              pk = 0.f;
        fxb::HatVoice     kv; // the voice alone, for its peak level
        for(int k = 0; k < 5; k++)
            for(int h = 0; h < 16; h++) // 16ths at 120 BPM, accent on 8ths
            {
                kv.Trigger((h & 1) ? 0.6f : 1.f, k / 4.f);
                float kp = 0.f;
                int   t  = 0; // last sample above -40 dB re full hit
                for(int i = 0; i < 6000; i++)
                {
                    const float v = kv.Process();
                    kp            = fmaxf(kp, fabsf(v));
                    if(fabsf(v) > 0.0016f)
                        t = i;
                    wav.push_back(v), wav.push_back(v);
                }
                pk = fmaxf(pk, kp);
                if(h == 0)
                    printf("hat K5 %.2f: peak %.2f, audible ~%.0f ms\n", k / 4.f, kp, t / 48.f);
            }
        printf("hat alone (K5 0 .. 1): peak %.2f (%.1f dB)\n", pk, Db(pk));
        WriteWav(dir + "/hat_knob_sweep.wav", wav);
    }

    // ---- K0 swept across all 16 engines in 32 s (switching + clearing)
    {
        fxb::Controls c;
        c.dist = 0.3f, c.depth = 0.5f, c.place = 0.5f, c.shape = 1, c.rate = 1;
        std::vector<float> wav;
        Stats s = Run(c, 32.f, wav, true,
                      [](float t, fxb::Controls& cc) { cc.engine = t / 32.f; }, pos);
        printf("K0 sweep: peak %.1f dB, nan %ld, last engine %d\n", Db(s.peak), s.nan,
               fxb::Current());
        if(s.nan || s.peak >= 1.f)
            bad++;
        WriteWav(dir + "/k0_sweep_all_engines.wav", wav);
    }

    // ---- fast K0 flicks (the ringing case): K0 swung end to end in 0.4 s,
    // 4 times, then it stops on DELAY and the input stops. Prints how many
    // engines started and the wet level left ringing per 100 ms.
    {
        fxb::Controls c;
        c.a = 0.5f, c.b = 0.7f, c.dist = 0.3f, c.depth = 0.3f, c.place = 0.5f;
        c.engine = (fxb::E_DELAY + 0.5f) / fxb::E_COUNT;
        std::vector<float> wav;
        gMute = false;
        Run(c, 1.5f, wav, false, none, pos);
        int  starts = 0, last = fxb::Current();
        auto flick  = [&](float t, fxb::Controls& cc) {
            const float u = fmodf(t / 0.4f, 2.f); // 0..2 per swing pair
            cc.engine     = u < 1.f ? u : 2.f - u;
            if(fxb::Current() != last)
                last = fxb::Current(), starts++;
        };
        Run(c, 1.6f, wav, false, flick, pos);
        c.engine = (fxb::E_DELAY + 0.5f) / fxb::E_COUNT;
        Run(c, 0.1f, wav, false, none, pos);
        gMute = true;
        printf("K0 flicks: %d engine switches, wet dB per 100 ms after:", starts);
        float late = 0.f;
        for(int w = 0; w < 8; w++)
        {
            Stats s = Run(c, 0.1f, wav, false, none, pos);
            const float d = Db(sqrtf(s.wetSum / (2.f * s.n)));
            printf(" %5.1f", d);
            if(w >= 3)
                late = fmaxf(late, d);
        }
        printf("\n");
        WriteWav(dir + "/k0_fast_flicks.wav", wav);
        gMute = false;
    }

    // ---- loud input (x4, +12 dB) through every engine: the wet limiter and
    // the VCA keep it from crushing; prints the output peak
    gInGain = 4.f;
    printf("loud input +12 dB, peak dB:");
    for(int e = 0; e < fxb::E_COUNT; e++)
    {
        fxb::Controls c;
        c.engine = (e + 0.5f) / fxb::E_COUNT;
        c.a = 0.7f, c.b = 0.8f, c.dist = 0.3f, c.depth = 0.3f, c.place = 0.5f;
        std::vector<float> wav, scratch;
        Run(c, 0.7f, scratch, false, none, pos);
        Stats s = Run(c, 4.f, wav, true, none, pos);
        printf(" %s %.1f", kName[e], Db(s.peak));
        if(s.nan)
            bad++;
        if(e == fxb::E_HALL || e == fxb::E_DELAY)
            WriteWav(dir + "/loud_" + kName[e] + ".wav", wav);
    }
    printf("\n");
    gInGain = 1.f;

    // ---- the 3D scene: DISTANCE swept near -> far -> near (24 s), PLACE
    // swept (24 s), and each at fixed steps (level / kick-band report)
    {
        const char* fam[3] = {"delay", "hall", "chorus"};
        const int   eng[3] = {fxb::E_DELAY, fxb::E_HALL, fxb::E_CHORUS};
        for(int f = 0; f < 3; f++)
        {
            fxb::Controls c;
            c.engine = (eng[f] + 0.5f) / fxb::E_COUNT;
            c.a = 0.5f, c.b = 0.5f, c.depth = 0.f, c.place = 0.5f, c.rate = 1;
            std::vector<float> wav, scratch;
            c.dist = 0.f;
            Run(c, 1.f, scratch, false, none, pos);
            Stats s = Run(c, 24.f, wav, false,
                          [](float t, fxb::Controls& cc) {
                              cc.dist = t < 12.f ? t / 12.f : 2.f - t / 12.f;
                          },
                          pos);
            printf("distance sweep %-6s peak %5.1f dB nan %ld\n", fam[f], Db(s.peak), s.nan);
            if(s.nan || s.peak >= 1.f)
                bad++;
            WriteWav(dir + "/distance_sweep_" + fam[f] + ".wav", wav);
            wav.clear();
            c.dist = 0.15f;
            Run(c, 1.f, scratch, false, none, pos);
            s = Run(c, 24.f, wav, false,
                    [](float t, fxb::Controls& cc) {
                        cc.place = t < 12.f ? t / 12.f : 2.f - t / 12.f;
                    },
                    pos);
            printf("place sweep    %-6s peak %5.1f dB nan %ld\n", fam[f], Db(s.peak), s.nan);
            if(s.nan || s.peak >= 1.f)
                bad++;
            WriteWav(dir + "/place_sweep_" + fam[f] + ".wav", wav);
        }
        // fixed distances on HALL: out rms, direct vs wet
        printf("HALL distance:  ");
        for(float d : {0.f, 0.25f, 0.5f, 0.75f, 1.f})
        {
            fxb::Controls c;
            c.engine = (fxb::E_HALL + 0.5f) / fxb::E_COUNT;
            c.dist = d, c.place = 0.5f, c.depth = 0.f;
            std::vector<float> wav, scratch;
            Run(c, 2.f, scratch, false, none, pos);
            Stats s = Run(c, 4.f, wav, false, none, pos);
            printf(" d=%.2f out %5.1f wet %5.1f |", d, Db(sqrtf(s.sum / (2.f * s.n))),
                   Db(sqrtf(s.wetSum / (2.f * s.n))));
            char nm[64];
            snprintf(nm, sizeof nm, "/hall_dist_%03d.wav", (int)(d * 100));
            WriteWav(dir + nm, wav);
        }
        printf("\n");
        // IN R unpatched (R = L): kick split from L by itself
        gMono = true;
        fxb::Controls c;
        c.engine = (fxb::E_DELAY + 0.5f) / fxb::E_COUNT;
        c.dist = 0.4f, c.place = 0.7f, c.depth = 0.5f;
        std::vector<float> wav;
        Stats s = Run(c, 8.f, wav, false, none, pos);
        printf("mono input (R = L): monoAmt %.2f peak %.1f dB nan %ld\n", fxb::sp::monoAmt,
               Db(s.peak), s.nan);
        if(s.nan || s.peak >= 1.f || fxb::sp::monoAmt < 0.9f)
            bad++;
        WriteWav(dir + "/mono_input.wav", wav);
        gMono = false;
        Run(c, 2.f, wav, false, none, pos);
        printf("back to stereo: monoAmt %.2f\n", fxb::sp::monoAmt);
    }

    // ---- stress: every engine with every knob at max, resonance max
    for(int e = 0; e < fxb::E_COUNT; e++)
    {
        fxb::Controls c;
        c.engine = (e + 0.5f) / fxb::E_COUNT;
        c.a = c.b = c.dist = c.depth = c.place = c.hat = 1.f;
        c.rate = 2, c.shape = 2;
        std::vector<float> scratch;
        Run(c, 0.1f, scratch, false, none, pos);
        scratch.clear();
        Stats s = Run(c, 5.f, scratch, true, none, pos);
        if(s.nan || s.peak >= 1.f)
        {
            printf("STRESS %s: peak %.2f nan %ld\n", kName[e], s.peak, s.nan);
            bad++;
        }
    }
    printf(bad ? "FAILED: %d\n" : "all OK\n", bad);
    return bad ? 1 : 0;
}
