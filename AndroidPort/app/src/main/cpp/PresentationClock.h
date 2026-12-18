#pragma once
#include <algorithm>
#include <cstdint>

namespace Comfy::Android
{
    // The device can insert silence during underruns. Only the mixer knows how
    // many PCM frames actually belong to the song. Use AAudio's counters as
    // a pair to measure the output queue, never as an absolute PCM index.
    class PresentationClock
    {
        int64_t anchorFrame = -1, anchorNs = 0;
        double lastOutput = 0;
    public:
        double Sample(int rate, int capacity, int bufferSize, int64_t mixed,
                      int64_t submitted, int64_t consumed, int64_t frame,
                      int64_t timestampNs, int64_t nowNs, int64_t eventNs)
        {
            if (frame >= 0 && timestampNs > 0 && timestampNs > anchorNs &&
                (frame > anchorFrame || anchorFrame < 0))
            {
                anchorFrame = frame;
                anchorNs = timestampNs;
            }

            // Ignore frozen timestamps and implausible positions after a route
            // change. The downstream mixer may buffer more than the app stream.
            const double maxQueue = capacity + rate * 0.5;
            const double head = submitted > 0 ? submitted : mixed;
            const double age = (nowNs - anchorNs) * 1e-9;
            double queue = -1;
            if (frame == anchorFrame && timestampNs == anchorNs && anchorFrame >= 0 && age >= -0.5 && age <= 0.5)
            {
                const double pending = head - (anchorFrame + age * rate);
                if (pending >= 0 && pending <= maxQueue) queue = pending;
            }
            if (queue < 0 && consumed >= 0 && consumed <= head && head - consumed <= maxQueue)
                queue = head - consumed;
            if (queue < 0) queue = std::max(0, bufferSize);

            // Output frames are monotonic even when seeking backwards. Apply
            // input age afterwards, so a delayed touch can precede the last draw.
            lastOutput = std::max(lastOutput, mixed - queue);
            const double ageFrames = eventNs > 0 && eventNs < nowNs
                ? (nowNs - eventNs) * 1e-9 * rate : 0.0;
            return std::max(0.0, lastOutput - ageFrames);
        }
    };
}
