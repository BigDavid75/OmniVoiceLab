#include "VocalAnalyzer.h"
#include "../dsp/Biquad.h"
#include "../AutoTune/DSP/PitchDetector.h"
#include "../ai_engine/SibilanceSplitter.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace omni::sig
{
namespace
{
float percentile (std::vector<float> v, float p)
{
    if (v.empty()) return 0.0f;
    const size_t k = (size_t) juce::jlimit (0.0f, (float) v.size() - 1.0f, p * (float) (v.size() - 1));
    std::nth_element (v.begin(), v.begin() + (long) k, v.end());
    return v[k];
}
float db (double power) { return (float) (10.0 * std::log10 (power + 1e-20)); }

/** K-weighting biquad pair per BS.1770-4 (coefficients derived for any sample rate). */
struct KWeight
{
    double b0[2], b1[2], b2[2], a1[2], a2[2], z1[2] {}, z2[2] {};
    explicit KWeight (double fs)
    {
        { // stage 1: high-shelf pre-filter
            const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
            const double K = std::tan (juce::MathConstants<double>::pi * f0 / fs), Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
            const double a0 = 1.0 + K / Q + K * K;
            b0[0] = (Vh + Vb * K / Q + K * K) / a0; b1[0] = 2.0 * (K * K - Vh) / a0; b2[0] = (Vh - Vb * K / Q + K * K) / a0;
            a1[0] = 2.0 * (K * K - 1.0) / a0; a2[0] = (1.0 - K / Q + K * K) / a0;
        }
        { // stage 2: RLB high-pass
            const double f0 = 38.13547087602444, Q = 0.5003270373238773;
            const double K = std::tan (juce::MathConstants<double>::pi * f0 / fs);
            const double a0 = 1.0 + K / Q + K * K;
            b0[1] = 1.0; b1[1] = -2.0; b2[1] = 1.0;
            a1[1] = 2.0 * (K * K - 1.0) / a0; a2[1] = (1.0 - K / Q + K * K) / a0;
        }
    }
    double process (double x)
    {
        for (int s = 0; s < 2; ++s)
        {
            const double y = b0[s] * x + z1[s];
            z1[s] = b1[s] * x - a1[s] * y + z2[s];
            z2[s] = b2[s] * x - a2[s] * y;
            x = y;
        }
        return x;
    }
};

// Krumhansl-Kessler key profiles
constexpr double kMajor[12] = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
constexpr double kMinor[12] = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };

double correlate (const double* profile, const double* hist, int rot)
{
    double mp = 0, mh = 0;
    for (int i = 0; i < 12; ++i) { mp += profile[i]; mh += hist[i]; }
    mp /= 12; mh /= 12;
    double num = 0, dp = 0, dh = 0;
    for (int i = 0; i < 12; ++i)
    {
        const double a = profile[i] - mp, b = hist[(i + rot) % 12] - mh;
        num += a * b; dp += a * a; dh += b * b;
    }
    return dp > 0 && dh > 0 ? num / std::sqrt (dp * dh) : 0.0;
}
} // namespace

juce::String VocalAnalysis::bandName (int i)
{
    static const char* n[7] = { "sub", "low", "mud", "mid", "presence", "sibilance", "air" };
    return n[juce::jlimit (0, 6, i)];
}

float VocalAnalyzer::integratedLoudness (const juce::AudioBuffer<float>& audio, double fs, float* p10, float* p95)
{
    const int chans = audio.getNumChannels(), n = audio.getNumSamples();
    std::vector<KWeight> kw;
    for (int c = 0; c < chans; ++c) kw.emplace_back (fs);
    std::vector<double> sq ((size_t) n, 0.0);
    for (int c = 0; c < chans; ++c)
    {
        const float* x = audio.getReadPointer (c);
        for (int i = 0; i < n; ++i) { const double y = kw[(size_t) c].process (x[i]); sq[(size_t) i] += y * y; }
    }
    // 400 ms blocks, 75 % overlap
    const int block = (int) (0.4 * fs), hop = block / 4;
    std::vector<double> blocks;
    for (int s = 0; s + block <= n; s += hop)
    {
        double acc = 0;
        for (int i = s; i < s + block; ++i) acc += sq[(size_t) i];
        blocks.push_back (acc / block);
    }
    if (blocks.empty()) return -70.0f;
    auto lufs = [] (double ms) { return -0.691 + 10.0 * std::log10 (ms + 1e-20); };
    std::vector<double> gated;
    for (double b : blocks) if (lufs (b) > -70.0) gated.push_back (b);
    if (gated.empty()) return -70.0f;
    const double rel = lufs (std::accumulate (gated.begin(), gated.end(), 0.0) / (double) gated.size()) - 10.0;
    double acc = 0;
    int cnt = 0;
    std::vector<float> st;
    for (double b : gated)
        if (lufs (b) > rel) { acc += b; ++cnt; st.push_back ((float) lufs (b)); }
    if (p10) *p10 = percentile (st, 0.10f);
    if (p95) *p95 = percentile (st, 0.95f);
    return cnt > 0 ? (float) lufs (acc / cnt) : -70.0f;
}

VocalAnalysis VocalAnalyzer::analyse (const juce::AudioBuffer<float>& audio, double fs)
{
    VocalAnalysis a;
    a.sampleRate = fs;
    a.channels = audio.getNumChannels();
    const int n = audio.getNumSamples();
    a.durationSec = n / fs;
    if (n < (int) (fs * 0.2) || a.channels == 0) { a.issues.add ("Recording is too short to analyse (< 0.2 s)"); a.qualityScore = 0; return a; }

    // ---- mono mix, peak, clipping, DC ----
    std::vector<float> mono ((size_t) n, 0.0f);
    double dc = 0, sumSq = 0;
    float peak = 0;
    for (int c = 0; c < a.channels; ++c)
    {
        const float* x = audio.getReadPointer (c);
        int run = 0;
        for (int i = 0; i < n; ++i)
        {
            mono[(size_t) i] += x[i] / (float) a.channels;
            peak = juce::jmax (peak, std::abs (x[i]));
            if (std::abs (x[i]) >= 0.999f) { if (++run == 3) ++a.clippedRuns; }
            else run = 0;
        }
    }
    for (float v : mono) { dc += v; sumSq += (double) v * v; }
    a.dcOffset = (float) (dc / n);
    a.samplePeakDb = 20.0f * std::log10 (peak + 1e-9f);
    a.rmsDb = db (sumSq / n);
    a.crestDb = a.samplePeakDb - a.rmsDb;
    float stP10 = 0, stP95 = 0;
    a.integratedLufs = integratedLoudness (audio, fs, &stP10, &stP95);
    a.loudnessRangeLu = stP95 - stP10;

    // ---- 20 ms frame levels: noise floor, active level, dynamic range ----
    const int frame = (int) (fs * 0.02);
    std::vector<float> frameDb;
    for (int s = 0; s + frame <= n; s += frame)
    {
        double acc = 0;
        for (int i = s; i < s + frame; ++i) acc += (double) mono[(size_t) i] * mono[(size_t) i];
        frameDb.push_back (db (acc / frame));
    }
    // noise floor from the quietest 3 % of 20 ms frames (breaths/pauses); a take with no pauses has no
    // measurable noise floor and then reports a conservative (low) SNR rather than an invented one
    a.noiseFloorDb = percentile (frameDb, 0.03f);
    const float activeDb = percentile (frameDb, 0.90f);
    a.snrDb = activeDb - a.noiseFloorDb;
    std::vector<float> active;
    for (float d : frameDb) if (d > a.noiseFloorDb + 6.0f) active.push_back (d);
    a.dynamicRangeDb = active.size() > 4 ? percentile (active, 0.95f) - percentile (active, 0.10f) : 0.0f;
    {
        const float hiLevel = percentile (frameDb, 0.70f);
        std::vector<float> tails;
        for (size_t i = 0; i + 16 < frameDb.size(); ++i)
            if (frameDb[i] > hiLevel && frameDb[i + 1] < frameDb[i] - 6.0f)
            {
                double acc = 0;
                for (size_t k = i + 5; k <= i + 15; ++k) acc += std::pow (10.0, frameDb[k] / 10.0);
                tails.push_back (db (acc / 11.0) - frameDb[i]);
            }
        if (tails.size() >= 2) { a.tailValid = true; a.reverbTailDb = percentile (tails, 0.5f); }
    }

    // ---- pitch: hybrid YIN/MPM at the instrument range ----
    {
        omni::at::PitchDetector det;
        det.prepare (fs);
        det.setInputType (omni::at::InputType::Instrument);
        std::vector<float> midi, clar;
        int estimates = 0;
        for (int i = 0; i < n; ++i)
            if (det.push (mono[(size_t) i]))
            {
                ++estimates;
                const auto& e = det.getEstimate();
                if (e.hz > 0) { midi.push_back (69.0f + 12.0f * std::log2 (e.hz / 440.0f)); clar.push_back (e.clarity); }
            }
        a.voicedFraction = estimates > 0 ? (float) midi.size() / (float) estimates : 0.0f;
        if (midi.size() > 20)
        {
            a.pitchValid = true;
            const float med = percentile (midi, 0.5f), lo = percentile (midi, 0.05f), hi = percentile (midi, 0.95f);
            auto hz = [] (float m) { return 440.0f * std::pow (2.0f, (m - 69.0f) / 12.0f); };
            a.f0MedianHz = hz (med); a.f0LowHz = hz (lo); a.f0HighHz = hz (hi);
            a.pitchSpreadSt = hi - lo;
            double cents = 0;
            double hist[12] {};
            for (float m : midi) { cents += std::abs (m - std::round (m)) * 100.0; hist[((int) std::lround (m) % 12 + 12) % 12] += 1.0; }
            a.meanAbsCents = (float) (cents / (double) midi.size());
            double meanClar = 0;
            for (float c : clar) meanClar += juce::jlimit (0.0, 0.999, (double) c);
            meanClar /= (double) clar.size();
            a.hnrDb = (float) (10.0 * std::log10 (meanClar / (1.0 - meanClar)));
            // register from the median and the comfortable range
            a.reg = med < 50 ? "Bass" : med < 55 ? "Baritone" : med < 60 ? "Tenor" : med < 65 ? "Alto" : med < 71 ? "Mezzo / high tenor" : "Soprano";
            // key estimate (Krumhansl-Kessler on the pitch-class histogram)
            double best = -2;
            for (int r = 0; r < 12; ++r)
                for (int mode = 0; mode < 2; ++mode)
                {
                    const double c = correlate (mode == 0 ? kMajor : kMinor, hist, r);
                    if (c > best) { best = c; a.keyRoot = r; a.keyMinor = mode == 1; }
                }
            a.keyConfidence = (float) juce::jmax (0.0, best);
            if (a.keyConfidence < 0.5f) a.keyRoot = -1;
        }
    }

    // ---- long-term average spectrum (active frames) ----
    constexpr int order = 12, N = 1 << order;
    juce::dsp::FFT fft (order);
    juce::dsp::WindowingFunction<float> win ((size_t) N, juce::dsp::WindowingFunction<float>::hann);
    std::vector<double> ltas ((size_t) N / 2, 0.0);
    std::vector<float> buf ((size_t) N * 2);
    int used = 0;
    const float gateDb = a.noiseFloorDb + 10.0f;
    for (int s = 0; s + N <= n; s += N / 2)
    {
        double acc = 0;
        for (int i = s; i < s + N; ++i) acc += (double) mono[(size_t) i] * mono[(size_t) i];
        if (db (acc / N) < gateDb) continue;
        std::fill (buf.begin(), buf.end(), 0.0f);
        std::copy_n (mono.begin() + s, N, buf.begin());
        win.multiplyWithWindowingTable (buf.data(), (size_t) N);
        fft.performFrequencyOnlyForwardTransform (buf.data());
        for (int k = 0; k < N / 2; ++k) ltas[(size_t) k] += (double) buf[(size_t) k] * buf[(size_t) k];
        ++used;
    }
    const double binHz = fs / N;
    if (used > 0)
    {
        static constexpr float edges[8] = { 20, 80, 200, 500, 2000, 5000, 10000, 16000 };
        double total = 0, bands[7] {}, cen = 0;
        for (int k = 1; k < N / 2; ++k)
        {
            const double f = k * binHz, e = ltas[(size_t) k];
            if (f < 20 || f > 16000) continue;
            total += e;
            cen += f * e;
            for (int bnd = 0; bnd < 7; ++bnd) if (f >= edges[bnd] && f < edges[bnd + 1]) bands[bnd] += e;
        }
        for (int bnd = 0; bnd < 7; ++bnd) a.bandDb[(size_t) bnd] = db (bands[bnd] / juce::jmax (1e-20, total));
        a.centroidHz = (float) (cen / juce::jmax (1e-20, total));

        // spectral tilt: regression of 1/3-octave band level vs octave index, 100 Hz - 10 kHz
        std::vector<double> xs, ys;
        for (double fc = 100; fc <= 10000; fc *= std::pow (2.0, 1.0 / 3.0))
        {
            double e = 0;
            for (int k = (int) (fc / 1.122 / binHz); k <= (int) (fc * 1.122 / binHz) && k < N / 2; ++k) e += ltas[(size_t) k];
            xs.push_back (std::log2 (fc / 1000.0));
            ys.push_back (db (e));
        }
        double mx = 0, my = 0;
        for (size_t i = 0; i < xs.size(); ++i) { mx += xs[i]; my += ys[i]; }
        mx /= (double) xs.size(); my /= (double) ys.size();
        double sxy = 0, sxx = 0;
        for (size_t i = 0; i < xs.size(); ++i) { sxy += (xs[i] - mx) * (ys[i] - my); sxx += (xs[i] - mx) * (xs[i] - mx); }
        a.tiltDbPerOct = (float) (sxx > 0 ? sxy / sxx : 0.0);

        // resonances: 1/24-octave spectrum vs 1/3-octave smoothed envelope
        auto smoothed = [&] (double fc, double frac) {
            double e = 0; int c = 0;
            const double r = std::pow (2.0, frac / 2.0);
            for (int k = juce::jmax (1, (int) (fc / r / binHz)); k <= (int) (fc * r / binHz) && k < N / 2; ++k) { e += ltas[(size_t) k]; ++c; }
            return c > 0 ? e / c : 0.0;
        };
        std::vector<VocalAnalysis::Resonance> cands;
        double prevProm = 0;
        bool rising = false;
        double prevF = 0;
        for (double fc = 150; fc <= 6000; fc *= std::pow (2.0, 1.0 / 24.0))
        {
            const double prom = db (smoothed (fc, 1.0 / 24.0)) - db (smoothed (fc, 1.0 / 3.0));
            if (prom < prevProm && rising && prevProm >= 4.0) cands.push_back ({ (float) prevF, (float) prevProm });
            rising = prom > prevProm;
            prevProm = prom;
            prevF = fc;
        }
        std::sort (cands.begin(), cands.end(), [] (auto& x, auto& y) { return x.prominenceDb > y.prominenceDb; });
        // the harmonics of a steady pitch also show up as narrow peaks: keep only peaks not explained by f0 multiples
        for (const auto& c : cands)
        {
            bool harmonic = false;
            if (a.pitchValid && a.pitchSpreadSt < 2.0f)
                harmonic = std::abs (c.hz / a.f0MedianHz - std::round (c.hz / a.f0MedianHz)) < 0.06f;
            if (! harmonic) a.resonances.push_back (c);
            if (a.resonances.size() >= 3) break;
        }
        // bandwidth: highest frequency within 60 dB of the spectral peak
        double maxE = 0;
        for (double e : ltas) maxE = juce::jmax (maxE, e);
        for (int k = N / 2 - 1; k > 0; --k)
            if (db (ltas[(size_t) k]) > db (maxE) - 60.0) { a.bandwidthHz = (float) (k * binHz); break; }
    }

    // ---- sibilance (same detector the Metamorph engine uses) ----
    {
        const auto bands = omni::ai::SibilanceSplitter::analyse (mono, fs);
        double sibE = 0, allE = 0;
        int sib = 0;
        for (size_t i = 0; i < mono.size(); ++i)
        {
            if (bands.mask[i] > 0.5f) { ++sib; sibE += (double) bands.high[i] * bands.high[i]; }
            allE += (double) mono[i] * mono[i];
        }
        a.sibilanceFraction = (float) sib / (float) n;
        a.sibilanceLevelDb = sib > 0 ? db (sibE / sib) - db (allE / n) : -60.0f;
    }

    // ---- stereo ----
    if (a.channels >= 2)
    {
        const float* l = audio.getReadPointer (0);
        const float* r = audio.getReadPointer (1);
        double lr = 0, ll = 0, rr = 0, mid = 0, side = 0;
        for (int i = 0; i < n; ++i)
        {
            lr += (double) l[i] * r[i]; ll += (double) l[i] * l[i]; rr += (double) r[i] * r[i];
            mid += 0.25 * (double) (l[i] + r[i]) * (l[i] + r[i]);
            side += 0.25 * (double) (l[i] - r[i]) * (l[i] - r[i]);
        }
        a.correlation = (float) (ll > 0 && rr > 0 ? lr / std::sqrt (ll * rr) : 1.0);
        a.sideToMidDb = db (side) - db (mid);
    }

    // ---- full-mix heuristic (reference files): broadband, weakly monophonic, strong sub/low end ----
    a.looksLikeFullMix = (a.voicedFraction < 0.45f || a.hnrDb < 3.0f) && (a.bandDb[0] > -18.0f || a.bandDb[1] > -9.0f);

    // ---- recording quality ----
    int score = 100;
    auto issue = [&] (int cost, const juce::String& text) { score -= cost; a.issues.add (text); };
    if (a.clippedRuns > 0) issue (juce::jmin (30, 5 + a.clippedRuns), juce::String (a.clippedRuns) + " clipped section(s) (samples at full scale)");
    if (a.snrDb < 25.0f) issue (a.snrDb < 15.0f ? 25 : 12, "High background noise (SNR " + juce::String (a.snrDb, 1) + " dB)");
    if (std::abs (a.dcOffset) > 0.01f) issue (5, "DC offset " + juce::String (a.dcOffset, 3));
    if (a.bandwidthHz > 0 && a.bandwidthHz < 8000.0f) issue (15, "Limited bandwidth (content stops near " + juce::String (juce::roundToInt (a.bandwidthHz)) + " Hz)");
    if (a.bandDb[0] > -15.0f && ! a.looksLikeFullMix) issue (8, "Low-frequency rumble / plosives below 80 Hz");
    if (a.integratedLufs < -40.0f) issue (10, "Very low recording level (" + juce::String (a.integratedLufs, 1) + " LUFS)");
    if (a.channels >= 2 && a.correlation < 0.2f && ! a.looksLikeFullMix) issue (10, "Stereo channels poorly correlated (phase / mic issue?)");
    a.qualityScore = juce::jlimit (0, 100, score);
    return a;
}

juce::var VocalAnalysis::toVar() const
{
    auto* o = new juce::DynamicObject();
    auto r1 = [] (float v) { return std::round (v * 10.0f) / 10.0f; };
    o->setProperty ("durationSec", r1 ((float) durationSec));
    o->setProperty ("sampleRate", sampleRate);
    o->setProperty ("channels", channels);
    o->setProperty ("lufs", r1 (integratedLufs));
    o->setProperty ("lra", r1 (loudnessRangeLu));
    o->setProperty ("peakDb", r1 (samplePeakDb));
    o->setProperty ("rmsDb", r1 (rmsDb));
    o->setProperty ("crestDb", r1 (crestDb));
    o->setProperty ("dynamicRangeDb", r1 (dynamicRangeDb));
    o->setProperty ("clippedRuns", clippedRuns);
    o->setProperty ("pitchValid", pitchValid);
    o->setProperty ("voicedPct", juce::roundToInt (voicedFraction * 100.0f));
    o->setProperty ("f0MedianHz", r1 (f0MedianHz));
    o->setProperty ("f0LowHz", r1 (f0LowHz));
    o->setProperty ("f0HighHz", r1 (f0HighHz));
    o->setProperty ("rangeSt", r1 (pitchSpreadSt));
    o->setProperty ("meanAbsCents", r1 (meanAbsCents));
    o->setProperty ("register", reg);
    static const char* names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    o->setProperty ("key", keyRoot >= 0 ? juce::String (names[keyRoot]) + (keyMinor ? " minor" : " major") : juce::String());
    o->setProperty ("keyConfidence", r1 (keyConfidence * 100.0f));
    auto* bands = new juce::DynamicObject();
    for (int i = 0; i < 7; ++i) bands->setProperty (bandName (i), r1 (bandDb[(size_t) i]));
    o->setProperty ("bandsDb", juce::var (bands));
    o->setProperty ("centroidHz", juce::roundToInt (centroidHz));
    o->setProperty ("tiltDbPerOct", r1 (tiltDbPerOct));
    juce::Array<juce::var> res;
    for (const auto& r : resonances) { auto* ro = new juce::DynamicObject(); ro->setProperty ("hz", juce::roundToInt (r.hz)); ro->setProperty ("db", r1 (r.prominenceDb)); res.add (juce::var (ro)); }
    o->setProperty ("resonances", res);
    o->setProperty ("sibilancePct", r1 (sibilanceFraction * 100.0f));
    o->setProperty ("sibilanceDb", r1 (sibilanceLevelDb));
    o->setProperty ("noiseFloorDb", r1 (noiseFloorDb));
    o->setProperty ("snrDb", r1 (snrDb));
    o->setProperty ("hnrDb", r1 (hnrDb));
    o->setProperty ("bandwidthHz", juce::roundToInt (bandwidthHz));
    o->setProperty ("tailDb", tailValid ? juce::var (r1 (reverbTailDb)) : juce::var());
    o->setProperty ("correlation", std::round (correlation * 100.0f) / 100.0f);
    o->setProperty ("sideToMidDb", r1 (sideToMidDb));
    o->setProperty ("qualityScore", qualityScore);
    o->setProperty ("issues", issues);
    o->setProperty ("fullMix", looksLikeFullMix);
    return juce::var (o);
}
} // namespace omni::sig
