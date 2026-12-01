#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "GraphRenderBuffer.h"
#include <array>
#include <atomic>

namespace omni::at
{
/** One captured pitch-contour sample on the DAW timeline. */
struct CapturePoint
{
    int32_t frame = 0;   // timeline frame (5 ms)
    float midi = 0.0f;   // fractional MIDI note, 0 = unvoiced
    float amp = 0.0f;    // linear RMS
};

/** Reads the host transport each block and streams Track Pitch captures to the message thread.
    Audio thread: update(), frameAt(), pushCapture().  Message thread: popCaptures(), transport getters. */
class TimelineTracker
{
public:
    void prepare (double sampleRate) { sr = sampleRate; fifo.reset(); }

    /** Audio thread, once per block. Reads AudioPlayHead::PositionInfo (no allocation). */
    void update (juce::AudioPlayHead* playHead, int numSamples) noexcept
    {
        bool playing = false, recording = false;
        double seconds = -1.0, ppq = 0.0, bpm = 120.0;
        if (playHead != nullptr)
            if (const auto pos = playHead->getPosition())
            {
                playing = pos->getIsPlaying();
                recording = pos->getIsRecording();
                if (const auto t = pos->getTimeInSamples()) seconds = (double) *t / sr;
                else if (const auto ts = pos->getTimeInSeconds()) seconds = *ts;
                if (const auto p = pos->getPpqPosition()) ppq = *p;
                if (const auto b = pos->getBpm()) bpm = *b;
            }
        hasTime = seconds >= 0.0;
        blockStartSeconds = hasTime ? seconds : 0.0;
        isPlaying.store (playing && hasTime, std::memory_order_relaxed);
        isRecording.store (recording, std::memory_order_relaxed);
        positionSeconds.store (blockStartSeconds + numSamples / sr, std::memory_order_relaxed);
        ppqPosition.store (ppq, std::memory_order_relaxed);
        tempo.store (bpm, std::memory_order_relaxed);
    }

    /** Timeline frame of the sample `offset` into the current block, `latency` samples in the past. */
    int frameAt (int offset, int latency) const noexcept
    {
        const double t = blockStartSeconds + (offset - latency) / sr;
        return t < 0 ? -1 : (int) (t / kFrameSeconds);
    }
    bool playingNow() const noexcept { return isPlaying.load (std::memory_order_relaxed); }

    /** Audio thread: SPSC push (drops the point if the UI side is not draining). */
    void pushCapture (const CapturePoint& p) noexcept
    {
        int s1, n1, s2, n2;
        fifo.prepareToWrite (1, s1, n1, s2, n2);
        if (n1 > 0) data[(size_t) s1] = p;
        else if (n2 > 0) data[(size_t) s2] = p;
        fifo.finishedWrite (n1 + n2);
    }

    /** Message thread: drains all pending captures into `sink(const CapturePoint&)`. */
    template <typename Sink>
    int popCaptures (Sink&& sink)
    {
        const int ready = fifo.getNumReady();
        int s1, n1, s2, n2;
        fifo.prepareToRead (ready, s1, n1, s2, n2);
        for (int i = 0; i < n1; ++i) sink (data[(size_t) (s1 + i)]);
        for (int i = 0; i < n2; ++i) sink (data[(size_t) (s2 + i)]);
        fifo.finishedRead (n1 + n2);
        return n1 + n2;
    }

    std::atomic<bool> isPlaying { false }, isRecording { false };
    std::atomic<double> positionSeconds { 0.0 }, ppqPosition { 0.0 }, tempo { 120.0 };

private:
    static constexpr int kFifoSize = 8192;
    juce::AbstractFifo fifo { kFifoSize };
    std::array<CapturePoint, kFifoSize> data {};
    double sr = 48000.0, blockStartSeconds = 0.0;
    bool hasTime = false;
};
} // namespace omni::at
