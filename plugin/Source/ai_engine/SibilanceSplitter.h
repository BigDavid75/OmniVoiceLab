#pragma once
#include "../dsp/Biquad.h"
#include <vector>

namespace omni::ai
{
/** Dual-pass sibilance preservation.

    Pass 1 (before inference): split the dry vocal at 5 kHz with a zero-phase (forward-backward) 2nd-order
    Butterworth low-pass; the high band is its exact complement, so the bands sum back to the original. A threshold detector on the high band marks
    unvoiced sibilance/noise (high-band energy ratio above a threshold and above an absolute floor).
    Only the tonal low band is sent to the AI engine.

    Pass 2 (after inference): split the AI output the same way, and inside sibilant regions replace the
    AI's high band with the clean original high band (smoothed mask), preventing robotic consonants. */
class SibilanceSplitter
{
public:
    struct Bands
    {
        std::vector<float> low, high, mask; // mask: 0..1 per sample, 1 = sibilant
    };

    static constexpr double crossoverHz = 5000.0;

    /** Zero-phase 2nd-order Butterworth split. The low band is filtfilt(LP) = |H_lp|^2 (zero phase); the high
        band is the exact complement x - low, which for a Butterworth pair equals |H_hp|^2 - so the split is
        both zero-phase and perfectly reconstructing, including at the edges of the take. */
    static void split (const std::vector<float>& x, double sr, std::vector<float>& low, std::vector<float>& high)
    {
        low = x;
        Biquad lp;
        lp.setLowPass (sr, crossoverHz);
        filtfilt (lp, low);
        high.resize (x.size());
        for (size_t i = 0; i < x.size(); ++i) high[i] = x[i] - low[i];
    }

    /** Pass 1. `thresholdDb`: how far the high band may sit below the full band before it counts as
        sibilance (-6 dB ~ "high band holds a quarter of the energy"). */
    static Bands analyse (const std::vector<float>& x, double sr, float thresholdDb = -6.0f, float floorDb = -55.0f)
    {
        Bands b;
        split (x, sr, b.low, b.high);
        const int n = (int) x.size();
        const int hop = std::max (16, (int) (sr * 0.005)); // 5 ms detector frames
        const float ratioThresh = std::pow (10.0f, thresholdDb / 10.0f);
        const float floorPow = std::pow (10.0f, floorDb / 10.0f);
        std::vector<float> raw ((size_t) n, 0.0f);
        for (int s = 0; s < n; s += hop)
        {
            const int e = std::min (n, s + 2 * hop); // 10 ms window, 5 ms hop
            double full = 0, hi = 0;
            for (int i = s; i < e; ++i) { full += (double) x[(size_t) i] * x[(size_t) i]; hi += (double) b.high[(size_t) i] * b.high[(size_t) i]; }
            const double len = std::max (1, e - s);
            const bool sib = hi / len > floorPow && hi > ratioThresh * full;
            std::fill (raw.begin() + s, raw.begin() + std::min (n, s + hop), sib ? 1.0f : 0.0f);
        }
        // symmetric smoothing: forward + backward one-pole release (~4 ms), keep the max -> soft, non-lagging edges
        const float c = std::exp (-1.0f / (float) (sr * 0.004));
        std::vector<float> fwd ((size_t) n), bwd ((size_t) n);
        float st = 0;
        for (int i = 0; i < n; ++i) { st = std::max (raw[(size_t) i], st * c); fwd[(size_t) i] = st; }
        st = 0;
        for (int i = n - 1; i >= 0; --i) { st = std::max (raw[(size_t) i], st * c); bwd[(size_t) i] = st; }
        b.mask.resize ((size_t) n);
        for (int i = 0; i < n; ++i) b.mask[(size_t) i] = std::max (fwd[(size_t) i], bwd[(size_t) i]);
        return b;
    }

    /** Pass 2: ai and original bands must be time-aligned and the same length. */
    static void remix (std::vector<float>& ai, double sr, const Bands& orig, float amount)
    {
        std::vector<float> aiLow, aiHigh;
        split (ai, sr, aiLow, aiHigh);
        const size_t n = std::min (ai.size(), orig.high.size());
        for (size_t i = 0; i < n; ++i)
        {
            const float m = orig.mask[i] * amount;
            ai[i] = aiLow[i] + aiHigh[i] * (1.0f - m) + orig.high[i] * m;
        }
    }

private:
    static void filtfilt (Biquad f, std::vector<float>& x)
    {
        if (x.empty()) return;
        // prime with the edge value to avoid start-up transients
        const int pad = (int) std::min<size_t> (x.size() - 1, 256);
        Biquad fw = f;
        fw.reset();
        for (int i = pad; i > 0; --i) fw.process (2.0f * x.front() - x[(size_t) i]);
        for (auto& v : x) v = fw.process (v);
        Biquad bw = f;
        bw.reset();
        for (int i = 0; i < pad; ++i) bw.process (2.0f * x.back() - x[x.size() - 2 - (size_t) i]);
        for (size_t i = x.size(); i-- > 0;) x[i] = bw.process (x[i]);
    }
};
} // namespace omni::ai
