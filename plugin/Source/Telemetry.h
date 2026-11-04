#pragma once
#include <array>
#include <atomic>
#include <cmath>

namespace omni
{
/** Wait-free "oscilloscope" buffer: the audio thread writes, the UI timer reads the latest N samples.
    Torn reads are acceptable here because the data is only used for visualisation. */
struct ScopeBuffer
{
    static constexpr int N = 4096;
    std::array<float, N> data {};
    std::atomic<int> pos { 0 };

    void push (const float* x, int n) noexcept
    {
        int p = pos.load (std::memory_order_relaxed);
        for (int i = 0; i < n; ++i) { data[(size_t) p] = x[i]; p = (p + 1) & (N - 1); }
        pos.store (p, std::memory_order_release);
    }
    void readLast (float* out, int n) const noexcept
    {
        int p = pos.load (std::memory_order_acquire) - n;
        for (int i = 0; i < n; ++i) out[i] = data[(size_t) ((p + i) & (N - 1))];
    }
};

struct Telemetry
{
    ScopeBuffer input, prepIn, prepOut, morph, outL, outR;
    std::atomic<float> gateOpen { 1.0f }, deEssReduction { 0.0f }, carrierHz { 200.0f }, positionSec { 0.0f };
};
} // namespace omni
