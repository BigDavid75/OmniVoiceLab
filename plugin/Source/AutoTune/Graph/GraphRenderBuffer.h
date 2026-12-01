#pragma once
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#include <vector>

namespace omni::at
{
inline constexpr double kFrameSeconds = 0.005;   // timeline resolution: 5 ms
inline constexpr int kMaxFrames = 120000;        // 10 minutes per track

/** Dense, render-ready Graph Mode override for the whole timeline.
    target[f]: output MIDI pitch (NaN = no edit -> uncorrected); retune[f]: >= 0 note retune ms,
    kUseGlobalRetune = use the Graph Retune Speed parameter, kExactCurve = follow the curve exactly. */
struct RenderedOverride
{
    static constexpr float kUseGlobalRetune = -2.0f, kExactCurve = -1.0f;
    std::vector<float> target, retune;
    bool any = false;

    RenderedOverride() : target ((size_t) kMaxFrames, std::numeric_limits<float>::quiet_NaN()), retune ((size_t) kMaxFrames, 0.0f) {}
};

/** Wait-free triple buffer: the message thread renders into the back buffer and publishes it; the
    audio thread picks up the newest published buffer at the start of each block. No locks, no
    allocation after construction. */
class GraphRenderBuffer
{
public:
    /** Writer (message thread): the buffer to fill before publish(). */
    RenderedOverride& backBuffer() noexcept { return buffers[(size_t) back]; }

    void publish() noexcept
    {
        back = middle.exchange (back | kDirty, std::memory_order_acq_rel) & kIndexMask;
    }

    /** Reader (audio thread): newest published buffer. */
    const RenderedOverride& acquire() noexcept
    {
        if (middle.load (std::memory_order_acquire) & kDirty)
            front = middle.exchange (front, std::memory_order_acq_rel) & kIndexMask;
        return buffers[(size_t) front];
    }

private:
    static constexpr int kDirty = 4, kIndexMask = 3;
    std::array<RenderedOverride, 3> buffers;
    std::atomic<int> middle { 1 };
    int back = 2, front = 0;
};
} // namespace omni::at
