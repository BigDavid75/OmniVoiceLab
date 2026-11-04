#pragma once
#include "ModelConfig.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

namespace omni::ai
{
/** Offline YIN F0 tracker producing one value per decoder frame (100 fps on 16 kHz audio).
    Frame j is centred on sample 160*j + 80, matching the content-unit alignment used by the engine. */
class F0Extractor
{
public:
    static std::vector<float> extract (const std::vector<float>& x16k, int numFrames,
                                       const std::function<bool()>& shouldCancel = {})
    {
        constexpr int W = 1024;
        const int tauMin = (int) (ModelConfig::encoderSampleRate / ModelConfig::f0Max);
        const int tauMax = (int) (ModelConfig::encoderSampleRate / ModelConfig::f0Min);
        std::vector<float> f0 ((size_t) numFrames, 0.0f), frame ((size_t) (W + tauMax + 1)), d ((size_t) tauMax + 2);
        const int n = (int) x16k.size();

        for (int j = 0; j < numFrames; ++j)
        {
            if ((j & 63) == 0 && shouldCancel && shouldCancel()) return {};
            const int start = ModelConfig::f0Hop * j + ModelConfig::f0Hop / 2 - W / 2;
            double energy = 0;
            for (int i = 0; i < (int) frame.size(); ++i)
            {
                const int k = start + i;
                frame[(size_t) i] = (k >= 0 && k < n) ? x16k[(size_t) k] : 0.0f;
                if (i < W) energy += frame[(size_t) i] * frame[(size_t) i];
            }
            if (std::sqrt (energy / W) < 0.003) continue; // ~ -50 dBFS: silence

            double running = 0;
            d[0] = 1.0f;
            for (int tau = 1; tau <= tauMax; ++tau)
            {
                double s = 0;
                for (int i = 0; i < W; ++i) { const float t = frame[(size_t) i] - frame[(size_t) (i + tau)]; s += t * t; }
                running += s;
                d[(size_t) tau] = running > 0 ? (float) (s * tau / running) : 1.0f;
            }
            int best = -1;
            for (int tau = std::max (2, tauMin); tau < tauMax; ++tau)
            {
                if (d[(size_t) tau] < 0.15f)
                {
                    while (tau + 1 < tauMax && d[(size_t) tau + 1] < d[(size_t) tau]) ++tau;
                    best = tau;
                    break;
                }
            }
            if (best < 0) continue;
            const float a = d[(size_t) best - 1], b = d[(size_t) best], c = d[(size_t) best + 1];
            const float den = a - 2 * b + c;
            const float shift = std::abs (den) > 1e-9f ? 0.5f * (a - c) / den : 0.0f;
            const float hz = (float) (ModelConfig::encoderSampleRate / (best + shift));
            if (hz >= ModelConfig::f0Min && hz <= ModelConfig::f0Max) f0[(size_t) j] = hz;
        }

        // 3-frame median (removes octave blips) and isolated-voiced-frame removal
        std::vector<float> out (f0);
        for (int j = 1; j + 1 < numFrames; ++j)
        {
            float v[3] = { f0[(size_t) j - 1], f0[(size_t) j], f0[(size_t) j + 1] };
            if (v[0] > 0 && v[1] > 0 && v[2] > 0)
            {
                std::sort (v, v + 3);
                out[(size_t) j] = v[1];
            }
            else if (v[1] > 0 && v[0] <= 0 && v[2] <= 0)
                out[(size_t) j] = 0.0f;
        }
        return out;
    }

    /** Median MIDI note of voiced frames (used by Range Matching). */
    static float medianMidi (const std::vector<float>& f0)
    {
        std::vector<float> m;
        for (auto v : f0)
            if (v > 0) m.push_back (69.0f + 12.0f * std::log2 (v / 440.0f));
        if (m.empty()) return 64.0f;
        std::nth_element (m.begin(), m.begin() + (long) m.size() / 2, m.end());
        return m[m.size() / 2];
    }
};
} // namespace omni::ai
