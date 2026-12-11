#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <algorithm>

namespace Comfy::Android
{
    // One UI-thread producer, one real-time consumer. No allocation or locks.
    template<class T, size_t N>
    class AudioQueue
    {
        std::array<T, N> data {};
        std::atomic<uint32_t> read {0}, write {0};
    public:
        bool Push(const T& value)
        {
            const auto w = write.load(std::memory_order_relaxed);
            if (w - read.load(std::memory_order_acquire) >= N) return false;
            data[w % N] = value;
            write.store(w + 1, std::memory_order_release);
            return true;
        }
        bool Pop(T& value)
        {
            const auto r = read.load(std::memory_order_relaxed);
            if (r == write.load(std::memory_order_acquire)) return false;
            value = data[r % N];
            read.store(r + 1, std::memory_order_release);
            return true;
        }
    };

    struct AudioSegment
    {
        int64_t output = 0, song = 0;
        bool playing = false;
        bool seek = false;
    };

    // Keep pause/resume boundaries: an event queued before pause must still
    // map to its original audible song time. Atomic fields avoid seqlock UB.
    class AudioTimeline
    {
        struct Entry
        {
            std::atomic<uint64_t> version {0};
            std::atomic<int64_t> output {0}, song {0};
            std::atomic<bool> playing {false}, seek {false};
        };
        std::array<Entry, 128> entries;
        std::atomic<uint64_t> count {0};
    public:
        void Add(AudioSegment value)
        {
            const auto n = count.load(std::memory_order_relaxed);
            auto& e = entries[n % entries.size()];
            e.version.fetch_add(1);
            e.output.store(value.output);
            e.song.store(value.song);
            e.playing.store(value.playing);
            e.seek.store(value.seek);
            e.version.fetch_add(1);
            count.store(n + 1, std::memory_order_release);
        }
        double SongFrame(double outputFrame) const
        {
            const auto n = count.load(std::memory_order_acquire);
            for (uint64_t i = 0; i < std::min<uint64_t>(n, entries.size()); ++i)
            {
                const auto& e = entries[(n - 1 - i) % entries.size()];
                AudioSegment s;
                bool valid = false;
                for (int attempt = 0; attempt < 4; ++attempt)
                {
                    const auto v = e.version.load();
                    if (v & 1) continue;
                    s = {e.output.load(), e.song.load(), e.playing.load(), e.seek.load()};
                    if (v == e.version.load()) { valid = true; break; }
                }
                if (!valid) continue;
                if (outputFrame >= s.output)
                    return s.song + (s.playing ? outputFrame - s.output : 0.0);
                // A seek starts a new chart epoch, not the previous song.
                if (s.seek) return static_cast<double>(s.song);
            }
            return 0.0;
        }
    };
}
