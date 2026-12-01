#include "PitchDetector.h"

namespace omni::at
{
void PitchDetector::prepare (double sampleRate)
{
    sr = sampleRate;
    decim = sampleRate > 64000.0 ? 4 : 2;
    dsr = sampleRate / decim;
    hop = juce::jmax (32, (int) std::round (dsr * 0.0027)); // ~2.7 ms between estimates
    ring.assign (8192, 0.0f);
    ringMask = (int) ring.size() - 1;
    fft = std::make_unique<juce::dsp::FFT> (kFftOrder);
    frame.assign ((size_t) kFftSize, 0.0f);
    a.assign ((size_t) kFftSize * 2, 0.0f);
    bwin.assign ((size_t) kFftSize * 2, 0.0f);
    r.assign ((size_t) kFftSize, 0.0f);
    nsdf.assign ((size_t) kFftSize, 0.0f);
    cmnd.assign ((size_t) kFftSize, 0.0f);
    prefix.assign ((size_t) kFftSize + 1, 0.0f);
    writePos = decimCount = hopCount = 0;
    est = {};
    setInputType (type);
}

void PitchDetector::setInputType (InputType t)
{
    type = t;
    const auto rg = rangeFor (t);
    maxTau = juce::jmin ((int) std::ceil (dsr / rg.minHz), 1200);
    minTau = juce::jmax (2, (int) std::floor (dsr / rg.maxHz));
    window = juce::jlimit (256, 1536, (int) std::round (2.5 * dsr / rg.minHz));
    configureFilters();
}

void PitchDetector::configureFilters()
{
    const auto rg = rangeFor (type);
    hpf.reset(); lpf1.reset(); lpf2.reset();
    hpf.setHighPass (sr, rg.minHz * 0.7, 0.7071);
    const double lp = juce::jmin ((double) rg.maxHz * 4.0, dsr * 0.45); // anti-alias + harmonic shaping
    lpf1.setLowPass (sr, lp, 0.5412);
    lpf2.setLowPass (sr, lp, 1.3066); // 4th-order Butterworth
}

void PitchDetector::analyse() noexcept
{
    // newest window + lag region from the ring: frame[0 .. window+maxTau)
    const int len = window + maxTau;
    int start = writePos - len;
    for (int i = 0; i < len; ++i) frame[(size_t) i] = ring[(size_t) ((start + i) & ringMask)];

    double energy = 0;
    for (int i = 0; i < window; ++i) energy += (double) frame[(size_t) i] * frame[(size_t) i];
    est.rms = (float) std::sqrt (energy / window);
    if (est.rms < 0.0015f) { est.hz = 0; est.clarity = 0; return; } // ~ -56 dBFS: silence

    // cross-correlation r(tau) = sum_{j<window} x[j] * x[j+tau]  via  IFFT( conj(FFT(xw)) * FFT(x) )
    std::fill (a.begin(), a.end(), 0.0f);
    std::fill (bwin.begin(), bwin.end(), 0.0f);
    std::copy (frame.begin(), frame.begin() + len, a.begin());
    std::copy (frame.begin(), frame.begin() + window, bwin.begin());
    fft->performRealOnlyForwardTransform (a.data(), false);
    fft->performRealOnlyForwardTransform (bwin.data(), false);
    for (int k = 0; k < kFftSize; ++k)
    {
        const float ar = a[(size_t) (2 * k)], ai = a[(size_t) (2 * k + 1)];
        const float br = bwin[(size_t) (2 * k)], bi = bwin[(size_t) (2 * k + 1)];
        a[(size_t) (2 * k)] = ar * br + ai * bi;     // A * conj(B)
        a[(size_t) (2 * k + 1)] = ai * br - ar * bi;
    }
    fft->performRealOnlyInverseTransform (a.data());
    // r(0) must equal the window energy: normalise away any FFT-backend scaling convention
    const float scale = std::abs (a[0]) > 1e-20f ? (float) energy / a[0] : 0.0f;
    for (int t = 0; t <= maxTau; ++t) r[(size_t) t] = a[(size_t) t] * scale;

    // m(tau) = sum x[j]^2 + x[j+tau]^2 using prefix sums of squares
    prefix[0] = 0.0f;
    for (int i = 0; i < len; ++i) prefix[(size_t) i + 1] = prefix[(size_t) i] + frame[(size_t) i] * frame[(size_t) i];
    const float e0 = prefix[(size_t) window];

    double running = 0;
    float nmax = 0;
    cmnd[0] = 1.0f;
    for (int t = 1; t <= maxTau; ++t)
    {
        const float m = e0 + (prefix[(size_t) (t + window)] - prefix[(size_t) t]);
        const float rt = r[(size_t) t];
        nsdf[(size_t) t] = m > 1e-12f ? 2.0f * rt / m : 0.0f;
        const float d = juce::jmax (0.0f, m - 2.0f * rt);
        running += d;
        cmnd[(size_t) t] = running > 0 ? (float) (d * t / running) : 1.0f;
        if (t >= minTau) nmax = juce::jmax (nmax, nsdf[(size_t) t]);
    }

    // --- MPM: key maxima of positive lobes after the first negative zero crossing ---
    int mpmTau = -1;
    {
        int t = 1;
        while (t < maxTau && nsdf[(size_t) t] > 0) ++t; // leave the tau=0 lobe
        const float threshold = 0.9f * nmax;
        while (t < maxTau)
        {
            while (t < maxTau && nsdf[(size_t) t] <= 0) ++t;
            int best = -1;
            float bestV = 0;
            while (t < maxTau && nsdf[(size_t) t] > 0)
            {
                if (nsdf[(size_t) t] > bestV) { bestV = nsdf[(size_t) t]; best = t; }
                ++t;
            }
            if (best >= minTau && bestV >= threshold) { mpmTau = best; break; }
        }
    }

    // --- YIN: first dip under the absolute threshold ---
    int yinTau = -1;
    for (int t = minTau; t < maxTau; ++t)
    {
        if (cmnd[(size_t) t] < 0.15f)
        {
            while (t + 1 < maxTau && cmnd[(size_t) t + 1] < cmnd[(size_t) t]) ++t;
            yinTau = t;
            break;
        }
    }

    int tau = mpmTau;
    if (mpmTau < 0) tau = yinTau;
    else if (yinTau > 0 && std::abs (yinTau - mpmTau) > 0.03f * mpmTau)
        tau = cmnd[(size_t) yinTau] < cmnd[(size_t) mpmTau] ? yinTau : mpmTau; // octave disagreement: lower CMNDF wins

    if (tau < minTau || tau >= maxTau) { est.hz = 0; est.clarity = 0; return; }
    est.clarity = nsdf[(size_t) tau];
    if (est.clarity < 0.6f) { est.hz = 0; return; }

    // parabolic interpolation on the NSDF peak
    const float y0 = nsdf[(size_t) tau - 1], y1 = nsdf[(size_t) tau], y2 = nsdf[(size_t) tau + 1];
    const float den = y0 - 2.0f * y1 + y2;
    const float shift = std::abs (den) > 1e-9f ? juce::jlimit (-0.5f, 0.5f, 0.5f * (y0 - y2) / den) : 0.0f;
    const auto rg = rangeFor (type);
    const float hz = (float) (dsr / (tau + shift));
    est.hz = (hz >= rg.minHz * 0.95f && hz <= rg.maxHz * 1.05f) ? hz : 0.0f;
}
} // namespace omni::at
