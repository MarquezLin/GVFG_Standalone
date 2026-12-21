// Unit test for RuntimeFpsMeter, the rate behind gvfg_runtime_info_t::capture_fps.
// Needs no capture hardware: times are passed in.

#include "gvfg_runtime_fps.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <thread>

using gvfg::internal::RuntimeFpsMeter;

static int g_fail = 0;

#define CHECK(cond, ...)                                              \
    do                                                                \
    {                                                                 \
        if (!(cond))                                                  \
        {                                                             \
            ++g_fail;                                                 \
            std::printf("FAIL %s:%d: ", __FILE__, __LINE__);          \
            std::printf(__VA_ARGS__);                                 \
            std::printf("\n");                                        \
        }                                                             \
    } while (0)

static constexpr uint64_t kSec = 1000000000ULL;
static constexpr uint64_t kBase = 5 * kSec; // A steady-clock time well past 0.

// Feeds frames at a fixed period over [from, to) and returns the last frame time.
static uint64_t feed(RuntimeFpsMeter &m, uint64_t from, uint64_t to, uint64_t periodNs)
{
    uint64_t t = from;
    uint64_t last = from;
    for (; t < to; t += periodNs)
    {
        m.onFrame(t);
        last = t;
    }
    return last;
}

static bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

static void steady_rate()
{
    RuntimeFpsMeter m;
    CHECK(m.fps(kBase) == 0.0, "fresh meter reports %.3f", m.fps(kBase));
    const uint64_t period = kSec / 60;
    const uint64_t last = feed(m, kBase, kBase + 3 * kSec, period);
    CHECK(near(m.fps(last), 60.0, 0.1), "60 Hz frames report %.3f", m.fps(last));
}

static void zero_before_first_window()
{
    RuntimeFpsMeter m;
    const uint64_t last = feed(m, kBase, kBase + kSec / 2, kSec / 60);
    CHECK(m.fps(last) == 0.0, "rate before the first window closes is %.3f", m.fps(last));
}

static void decays_to_zero_when_frames_stop()
{
    RuntimeFpsMeter m;
    const uint64_t last = feed(m, kBase, kBase + 3 * kSec, kSec / 60);
    const double running = m.fps(last);
    CHECK(running > 59.0, "running rate %.3f", running);
    // Within one window of the last frame the last rate stands.
    CHECK(m.fps(last + kSec / 2) == running, "0.5 s after the last frame: %.3f", m.fps(last + kSec / 2));
    CHECK(m.fps(last + kSec) == running, "1 s after the last frame: %.3f", m.fps(last + kSec));
    // Past one window there were no frames in the last second.
    CHECK(m.fps(last + kSec + 1) == 0.0, "just past 1 s: %.3f", m.fps(last + kSec + 1));
    CHECK(m.fps(last + 60 * kSec) == 0.0, "60 s after the last frame: %.3f", m.fps(last + 60 * kSec));
}

static void stale_partial_window_reports_zero()
{
    // Frames stop half way through a window: the partial window must not keep the old rate.
    RuntimeFpsMeter m;
    uint64_t last = feed(m, kBase, kBase + 2 * kSec, kSec / 30);
    last = feed(m, last + kSec / 30, last + kSec / 2, kSec / 30);
    CHECK(near(m.fps(last), 30.0, 0.1), "30 Hz rate %.3f", m.fps(last));
    CHECK(m.fps(last + 2 * kSec) == 0.0, "stale partial window: %.3f", m.fps(last + 2 * kSec));
}

static void recovers_after_gap()
{
    RuntimeFpsMeter m;
    uint64_t last = feed(m, kBase, kBase + 2 * kSec, kSec / 60);
    const uint64_t resume = last + 5 * kSec;
    CHECK(m.fps(resume) == 0.0, "during the gap: %.3f", m.fps(resume));
    // The first frame after the gap starts a new window; the old rate does not come back.
    m.onFrame(resume);
    CHECK(m.fps(resume) == 0.0, "first frame after a 5 s gap: %.3f", m.fps(resume));
    last = feed(m, resume + kSec / 25, resume + kSec / 2, kSec / 25);
    CHECK(m.fps(last) == 0.0, "0.5 s after the gap: %.3f", m.fps(last));
    last = feed(m, last + kSec / 25, resume + 3 * kSec, kSec / 25);
    CHECK(near(m.fps(last), 25.0, 0.1), "25 Hz after the gap: %.3f", m.fps(last));
}

static void reset_clears()
{
    RuntimeFpsMeter m;
    const uint64_t last = feed(m, kBase, kBase + 2 * kSec, kSec / 60);
    CHECK(m.fps(last) > 0.0, "rate before reset %.3f", m.fps(last));
    m.reset();
    CHECK(m.fps(last) == 0.0, "rate after reset %.3f", m.fps(last));
}

static void query_before_last_frame_time()
{
    // A reader thread may take now_ns() before a frame stamped later lands; that is not stale.
    RuntimeFpsMeter m;
    const uint64_t last = feed(m, kBase, kBase + 2 * kSec, kSec / 60);
    CHECK(m.fps(last - 1000) == m.fps(last), "query just before the last frame: %.3f", m.fps(last - 1000));
}

static void concurrent_reads_are_sane()
{
    // The read path and gvfg_get_channel_runtime_info() run on different threads.
    RuntimeFpsMeter m;
    std::atomic<uint64_t> clock{kBase};
    std::atomic<bool> done{false};
    std::atomic<int> bad{0};
    std::thread reader([&] {
        while (!done.load())
        {
            const double v = m.fps(clock.load());
            if (!(v == 0.0 || (v > 50.0 && v < 70.0)))
                bad.fetch_add(1);
        }
    });
    for (uint64_t t = kBase; t < kBase + 20 * kSec; t += kSec / 60)
    {
        clock.store(t);
        m.onFrame(t);
    }
    done.store(true);
    reader.join();
    CHECK(bad.load() == 0, "%d concurrent reads outside {0, 50..70}", bad.load());
}

int main()
{
    steady_rate();
    zero_before_first_window();
    decays_to_zero_when_frames_stop();
    stale_partial_window_reports_zero();
    recovers_after_gap();
    reset_clears();
    query_before_last_frame_time();
    concurrent_reads_are_sane();
    if (g_fail)
    {
        std::printf("runtime_fps_test: %d failure(s)\n", g_fail);
        return 1;
    }
    std::printf("runtime_fps_test: all checks passed\n");
    return 0;
}
