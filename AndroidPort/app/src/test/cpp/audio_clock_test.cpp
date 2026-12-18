// Host test: c++ -std=c++17 audio_clock_test.cpp -o audio_clock_test
#include "../../main/cpp/PresentationClock.h"
#include "../../main/cpp/AudioTimeline.h"
#include <cassert>
#include <cmath>
#include <cstdio>

using namespace Comfy::Android;

static void LongSong(int rate, int refresh)
{
    PresentationClock clock;
    AudioTimeline timeline;
    const int64_t intro = 11 * rate;
    timeline.Add({0, 0, false, true});
    timeline.Add({intro, 0, true, true});
    const int delay = rate / 20;
    const int64_t base = 48000000000LL;
    double worst = 0;
    for (int i = 0; i <= 600 * refresh; ++i) {
        const int64_t now = base + int64_t(i) * 1000000000 / refresh;
        const int64_t pcm = intro + int64_t(i) * rate / refresh;
        // Device inserts silence repeatedly without consuming song samples.
        const int64_t padding = (i / (3 * refresh)) * 192;
        const int64_t played = pcm + padding;
        const int64_t submitted = played + delay;
        const bool dropout = i % (29 * refresh) >= 26 * refresh;
        const auto position = clock.Sample(rate, 8192, delay, pcm + delay,
            submitted, played, dropout ? -1 : played, dropout ? 0 : now, now, 0);
        const double error = std::abs(timeline.SongFrame(position) - (pcm - intro));
        worst = std::max(worst, error);
        if (error > 1.0) {
            std::fprintf(stderr, "drift rate=%d refresh=%d tick=%d error=%g dropout=%d / padding=%lld\n", rate, refresh, i, error, dropout, (long long)padding);
            assert(false);
        }
        if (i >= refresh && i % refresh == 0) {
            const auto input = clock.Sample(rate, 8192, delay, pcm + delay,
                submitted, played, played, now, now, now - 150000000);
            assert(std::abs(timeline.SongFrame(input) - (pcm - intro - rate * .15)) < 1.0);
        }
    }
    std::printf("%d Hz, %d fps, 600s: max error %.3f frames\n", rate, refresh, worst);
}

int main()
{
    for (int rate : {44100, 48000})
        for (int fps : {30, 60, 90, 120, 144}) LongSong(rate, fps);

    // Presentation reports can be older than the current UI frame. Input
    // must still use its own event timestamp rather than the frame time.
    PresentationClock clock;
    assert(clock.Sample(48000, 4096, 960, 48960, 48960, 48000, 47520,
                        1990000000, 2000000000, 0) == 48000);
    assert(clock.Sample(48000, 4096, 960, 48960, 48960, 48000, 47520,
                        1990000000, 2000000000, 1800000000) == 38400);
    clock = {}; // Stream reopened after a route change.
    AudioTimeline t;
    t.Add({0, 0, true, true});
    t.Add({48000, 48000, false, false});
    t.Add({96000, 48000, true, false});
    assert(t.SongFrame(72000) == 48000);
    assert(t.SongFrame(120000) == 72000);
    t.Add({144000, 2400, true, true});
    assert(t.SongFrame(143000) == 2400);
    assert(t.SongFrame(145000) == 3400);

    // No valid timestamp at startup, a valid one, then stale or frozen HAL.
    assert(clock.Sample(48000, 4096, 960, 960, 960, 0, -1, 0, 1000000000, 0) == 0);
    assert(clock.Sample(48000, 4096, 960, 48960, 48960, 48000, 48000, 2000000000, 2000000000, 0) == 48000);
    assert(clock.Sample(48000, 4096, 960, 96960, 96960, 96000, 48000, 2000000000, 3000000000, 0) == 96000);
    assert(clock.Sample(48000, 4096, 960, 144960, 144960, 48000, -1, 0, 4000000000, 0) == 144000);
    assert(clock.Sample(48000, 4096, 960, 144960, 144960, 143000, -1, 0, 4000000000, 0) == 144000);
}
