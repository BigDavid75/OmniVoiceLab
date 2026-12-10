#pragma once
// Artist Signature Engine - real-time DSP building blocks for the generated vocal chain.
// Every control exposed to the UI or the AI chain generator drives one of these processors.
// All processing is allocation-free after prepare().
#include <juce_dsp/juce_dsp.h>
#include "../dsp/Biquad.h"
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace omni::sig
{
/** Value mappings (APVTS floats are normalised 0..1); shared with the analysis/generator code. */
struct Map
{
    static float hpfHz (float v) noexcept { return omni::expMap (v, 20.0f, 300.0f); }
    static float bipolarDb (float v, float range = 12.0f) noexcept { return (v - 0.5f) * 2.0f * range; }
    static float mudHz (float v) noexcept { return omni::expMap (v, 150.0f, 800.0f); }
    static float resHz (float v) noexcept { return omni::expMap (v, 150.0f, 6000.0f); }
    static float resCutDb (float v) noexcept { return -15.0f * v; }
    static float resQ (float v) noexcept { return omni::expMap (v, 1.0f, 12.0f); }
    static float presHz (float v) noexcept { return omni::expMap (v, 1500.0f, 6000.0f); }
    static float threshDb (float v) noexcept { return -48.0f + 48.0f * v; }
    static float ratio (float v) noexcept { return std::pow (20.0f, v); }               // 1:1 .. 20:1
    static float attackMs (float v) noexcept { return omni::expMap (v, 0.1f, 100.0f); }
    static float releaseMs (float v) noexcept { return omni::expMap (v, 10.0f, 1000.0f); }
    static float makeupDb (float v) noexcept { return 24.0f * v; }
    static float driveDb (float v) noexcept { return 36.0f * v; }
    static float feedback (float v) noexcept { return 0.95f * v; }
    static float dlyToneHz (float v) noexcept { return omni::expMap (v, 1000.0f, 16000.0f); }
    static float predelayMs (float v) noexcept { return 200.0f * v; }
    static float verbToneHz (float v) noexcept { return omni::expMap (v, 2000.0f, 18000.0f); }
    static float width (float v) noexcept { return 2.0f * v; }                           // 0 = mono, 1 = as panned, 2 = extra wide
    static float outDb (float v) noexcept { return (v - 0.5f) * 24.0f; }
    static float layerDb (float v) noexcept { return (v - 0.75f) * 48.0f; }               // 0.75 = 0 dB, 1 = +12, 0 = off
    static float layerGain (float v) noexcept { return v < 0.01f ? 0.0f : omni::dbToGain (layerDb (v)); }
    static float pan (float v) noexcept { return v * 2.0f - 1.0f; }
    static float layerToneHz (float v) noexcept { return omni::expMap (v, 500.0f, 20000.0f); }

    // inverse helpers for the chain generator
    static float inv (float x, float lo, float hi) noexcept { return juce::jlimit (0.0f, 1.0f, std::log (x / lo) / std::log (hi / lo)); }
    static float invBipolarDb (float db, float range = 12.0f) noexcept { return juce::jlimit (0.0f, 1.0f, db / (2.0f * range) + 0.5f); }
    static float invLayerDb (float db) noexcept { return juce::jlimit (0.0f, 1.0f, db / 48.0f + 0.75f); }
};

//==============================================================================
/** Five-band vocal EQ: 24 dB/oct high-pass, low shelf, mud bell, resonance notch, presence bell, air shelf. */
class SigEQ
{
public:
    struct Params { float hpf, low, mudHz, mud, resHz, res, resQ, presHz, pres, air; };
    void prepare (double s) { sr = s; for (auto* f : all()) f->reset(); last.hpf = -1.0f; }
    void process (float* x, int n, const Params& p) noexcept
    {
        if (changed (p)) update (p);
        for (int i = 0; i < n; ++i)
        {
            float y = hp1.process (hp2.process (x[i]));
            y = low.process (y);
            y = mud.process (y);
            y = res.process (y);
            y = pres.process (y);
            x[i] = air.process (y);
        }
    }

private:
    bool changed (const Params& p) const noexcept
    {
        return std::memcmp (&p, &last, sizeof (Params)) != 0;
    }
    void update (const Params& p) noexcept
    {
        hp1.setHighPass (sr, p.hpf, 0.5412);
        hp2.setHighPass (sr, p.hpf, 1.3066);
        low.setLowShelf (sr, 150.0, p.low, 0.7);
        mud.setPeak (sr, p.mudHz, 1.1, p.mud);
        res.setPeak (sr, p.resHz, p.resQ, p.res);
        pres.setPeak (sr, p.presHz, 0.9, p.pres);
        air.setHighShelf (sr, 10000.0, p.air, 0.7);
        last = p;
    }
    std::array<omni::Biquad*, 7> all() noexcept { return { &hp1, &hp2, &low, &mud, &res, &pres, &air }; }
    double sr = 48000.0;
    omni::Biquad hp1, hp2, low, mud, res, pres, air;
    Params last {};
};

//==============================================================================
/** Feed-forward compressor: RMS-ish envelope (attack/release), 6 dB soft knee, makeup. */
class SigCompressor
{
public:
    struct Params { float threshDb, ratio, attackMs, releaseMs, makeupDb; };
    void prepare (double s) { sr = s; env = 0.0f; gr = 0.0f; }
    void process (float* x, int n, const Params& p) noexcept
    {
        const float att = std::exp (-1.0f / (float) (sr * p.attackMs * 0.001));
        const float rel = std::exp (-1.0f / (float) (sr * p.releaseMs * 0.001));
        const float makeup = omni::dbToGain (p.makeupDb);
        constexpr float knee = 6.0f;
        float maxGr = 0.0f;
        for (int i = 0; i < n; ++i)
        {
            const float level = std::abs (x[i]);
            env = level > env ? att * env + (1.0f - att) * level : rel * env + (1.0f - rel) * level;
            const float db = omni::gainToDb (env);
            const float over = db - p.threshDb;
            float reduction = 0.0f;
            if (over > knee / 2) reduction = over * (1.0f - 1.0f / p.ratio);
            else if (over > -knee / 2)
            {
                const float t = over + knee / 2;
                reduction = (1.0f - 1.0f / p.ratio) * t * t / (2.0f * knee);
            }
            maxGr = juce::jmax (maxGr, reduction);
            x[i] *= omni::dbToGain (-reduction) * makeup;
        }
        gr = maxGr;
    }
    float gainReductionDb() const noexcept { return gr; }

private:
    double sr = 48000.0;
    float env = 0.0f, gr = 0.0f;
};

//==============================================================================
/** Harmonic saturation: Tape (symmetric soft clip, odd harmonics) or Tube (asymmetric, even harmonics),
    tone tilt after the shaper, level-compensated, with dry/wet mix. */
class SigSaturation
{
public:
    struct Params { int mode; float driveDb, tone, mix; };
    void prepare (double s) { sr = s; tilt.reset(); dc.reset(); dc.setHighPass (sr, 12.0, 0.7071); lastTone = -2.0f; }
    void process (float* x, int n, const Params& p) noexcept
    {
        if (std::abs (p.tone - lastTone) > 1e-4f)
        {
            tilt.setHighShelf (sr, 3000.0, (p.tone - 0.5f) * 12.0f, 0.6);
            lastTone = p.tone;
        }
        const float drive = omni::dbToGain (p.driveDb);
        const float comp = 1.0f / drive; // unity small-signal gain: drive only shapes the louder parts
        for (int i = 0; i < n; ++i)
        {
            const float in = x[i];
            float y = in * drive;
            y = p.mode == 1 ? std::tanh (y + 0.2f * y * y)  // tube: asymmetric transfer -> even harmonics (DC removed below)
                            : y / (1.0f + std::abs (y));     // tape: smooth symmetric soft clip -> odd harmonics
            y = dc.process (y) * comp;
            y = tilt.process (y);
            x[i] = in + p.mix * (y - in);
        }
    }

private:
    double sr = 48000.0;
    omni::Biquad tilt, dc;
    float lastTone = -2.0f;
};

//==============================================================================
/** Stereo tempo-synced delay return (ping-pong optional) with a tone filter in the feedback loop. */
class SigDelay
{
public:
    void prepare (double s)
    {
        sr = s;
        bufL.assign ((size_t) (s * 2.5) + 8, 0.0f);
        bufR.assign (bufL.size(), 0.0f);
        w = 0;
        lpL.reset(); lpR.reset(); hpL.reset(); hpR.reset();
        hpL.setHighPass (sr, 180.0, 0.7071); hpR.setHighPass (sr, 180.0, 0.7071);
        timeSmooth.prepare (sr, 80.0, (float) (sr * 0.5));
        lastTone = -1.0f;
    }
    void clear() { std::fill (bufL.begin(), bufL.end(), 0.0f); std::fill (bufR.begin(), bufR.end(), 0.0f); }

    /** in: mono send; adds the delay return into outL/outR. */
    void process (const float* in, float* outL, float* outR, int n, float delaySeconds, float feedback, float toneHz,
                  bool pingPong, float returnGain) noexcept
    {
        if (std::abs (toneHz - lastTone) > 1.0f) { lpL.setLowPass (sr, toneHz, 0.7071); lpR.setLowPass (sr, toneHz, 0.7071); lastTone = toneHz; }
        timeSmooth.target = juce::jlimit (1.0f, (float) bufL.size() - 4.0f, (float) (delaySeconds * sr));
        const int size = (int) bufL.size();
        for (int i = 0; i < n; ++i)
        {
            const float d = timeSmooth.next();
            float rp = (float) w - d;
            while (rp < 0) rp += (float) size;
            const int i0 = (int) rp;
            const float fr = rp - (float) i0;
            const int i1 = (i0 + 1) % size;
            const float yl = bufL[(size_t) i0] + fr * (bufL[(size_t) i1] - bufL[(size_t) i0]);
            const float yr = bufR[(size_t) i0] + fr * (bufR[(size_t) i1] - bufR[(size_t) i0]);
            const float fl = lpL.process (hpL.process (yl)) * feedback;
            const float fr2 = lpR.process (hpR.process (yr)) * feedback;
            if (pingPong) { bufL[(size_t) w] = in[i] + fr2; bufR[(size_t) w] = fl; }
            else { bufL[(size_t) w] = in[i] + fl; bufR[(size_t) w] = in[i] + fr2; }
            outL[i] += yl * returnGain;
            outR[i] += yr * returnGain;
            w = (w + 1) % size;
        }
    }

    static float divisionBeats (int idx) noexcept
    {
        static constexpr float beats[8] = { 0.25f, 1.0f / 3.0f, 0.5f, 0.75f, 2.0f / 3.0f, 1.0f, 1.5f, 2.0f };
        return beats[juce::jlimit (0, 7, idx)];
    }

private:
    double sr = 48000.0;
    std::vector<float> bufL, bufR;
    int w = 0;
    omni::Biquad lpL, lpR, hpL, hpR;
    omni::Smooth timeSmooth;
    float lastTone = -1.0f;
};

//==============================================================================
/** Stereo reverb return: pre-delay + tone filter + juce::Reverb (Freeverb topology), 100% wet. */
class SigReverb
{
public:
    void prepare (double s, int maxBlock)
    {
        sr = s;
        pre.assign ((size_t) (s * 0.25) + 8, 0.0f);
        w = 0;
        reverb.setSampleRate (s);
        reverb.reset();
        tone.reset();
        tmpL.assign ((size_t) maxBlock, 0.0f);
        tmpR.assign ((size_t) maxBlock, 0.0f);
        lastTone = -1.0f;
    }
    void clear() { reverb.reset(); std::fill (pre.begin(), pre.end(), 0.0f); }

    void process (const float* in, float* outL, float* outR, int n, float size, float damp, float width,
                  float predelayMs, float toneHz, float returnGain) noexcept
    {
        n = juce::jmin (n, (int) tmpL.size());
        if (std::abs (toneHz - lastTone) > 1.0f) { tone.setLowPass (sr, toneHz, 0.7071); lastTone = toneHz; }
        juce::Reverb::Parameters rp;
        rp.roomSize = juce::jlimit (0.0f, 1.0f, size);
        rp.damping = juce::jlimit (0.0f, 1.0f, damp);
        rp.width = juce::jlimit (0.0f, 1.0f, width);
        rp.wetLevel = 1.0f;
        rp.dryLevel = 0.0f;
        reverb.setParameters (rp);
        const int d = juce::jlimit (0, (int) pre.size() - 2, (int) (predelayMs * 0.001 * sr));
        const int size2 = (int) pre.size();
        for (int i = 0; i < n; ++i)
        {
            pre[(size_t) w] = tone.process (in[i]);
            const float v = pre[(size_t) ((w - d + size2) % size2)];
            tmpL[(size_t) i] = v;
            tmpR[(size_t) i] = v;
            w = (w + 1) % size2;
        }
        reverb.processStereo (tmpL.data(), tmpR.data(), n);
        for (int i = 0; i < n; ++i)
        {
            outL[i] += tmpL[(size_t) i] * returnGain * 0.5f;
            outR[i] += tmpR[(size_t) i] * returnGain * 0.5f;
        }
    }

private:
    double sr = 48000.0;
    juce::Reverb reverb;
    std::vector<float> pre, tmpL, tmpR;
    int w = 0;
    omni::Biquad tone;
    float lastTone = -1.0f;
};
} // namespace omni::sig
