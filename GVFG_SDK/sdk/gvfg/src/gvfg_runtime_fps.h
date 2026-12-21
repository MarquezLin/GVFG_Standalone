#pragma once

#include <cstdint>
#include <mutex>

namespace gvfg::internal
{
    // Delivery rate behind gvfg_runtime_info_t::capture_fps. Times are steady-clock
    // nanoseconds taken when gvfg_read_channel_frame() returns a frame. A window
    // starts at a frame and closes at the first frame at least one window later;
    // the rate is the frames after the start divided by the time between the two.
    // When no frame has arrived for longer than one window, there were no frames
    // in the last window and the rate is 0; the next frame starts a new window
    // instead of closing one that spans the gap.
    class RuntimeFpsMeter
    {
    public:
        static constexpr uint64_t kWindowNs = 1000000000ULL;

        void reset()
        {
            std::lock_guard<std::mutex> lock(mutex_);
            windowStartNs_ = 0;
            windowFrames_ = 0;
            lastFrameNs_ = 0;
            fps_ = 0.0;
        }

        void onFrame(uint64_t nowNs)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const bool afterGap = lastFrameNs_ != 0 && nowNs > lastFrameNs_ && nowNs - lastFrameNs_ > kWindowNs;
            lastFrameNs_ = nowNs;
            if (afterGap)
            {
                // fps() has reported 0 since the gap passed one window. Keep 0 and
                // start a new window here rather than average over the gap.
                fps_ = 0.0;
                windowStartNs_ = nowNs;
                windowFrames_ = 0;
                return;
            }
            if (windowStartNs_ == 0 || nowNs <= windowStartNs_)
            {
                windowStartNs_ = nowNs;
                windowFrames_ = 0;
                return;
            }

            ++windowFrames_;
            const uint64_t elapsedNs = nowNs - windowStartNs_;
            if (elapsedNs < kWindowNs)
                return;

            fps_ = static_cast<double>(windowFrames_) * 1e9 / static_cast<double>(elapsedNs);
            windowStartNs_ = nowNs;
            windowFrames_ = 0;
        }

        double fps(uint64_t nowNs) const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (lastFrameNs_ == 0 || nowNs <= lastFrameNs_ || nowNs - lastFrameNs_ <= kWindowNs)
                return fps_;
            return 0.0;
        }

    private:
        mutable std::mutex mutex_;
        uint64_t windowStartNs_ = 0;
        uint64_t windowFrames_ = 0;
        uint64_t lastFrameNs_ = 0;
        double fps_ = 0.0;
    };
}
