// SPDX-License-Identifier: GPL-2.0-or-later
// sanctuary: why the GPU spends its frame where it does. Counts render pass breaks (an active
// dynamic rendering scope ended) and pipeline barriers, each by the source line that caused it.
// Always counted (a few thousand events per second, one uncontended lock each); printed with
// SANCTUARY_FRAME_STATS=1 every 5 s next to "Frame stats:" (driver.cpp).
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <source_location>
#include <string_view>

namespace Vulkan {
class PassStats {
public:
    /// Begun render passes (dynamic rendering scopes).
    static inline std::atomic<uint64_t> passes_begun{0};

    /// An active render pass ended because of `file:line` (line 0: `file` is a description).
    static void PassEnded(std::string_view file, unsigned line) {
        auto& stats = Get();
        std::scoped_lock lock{stats.mutex};
        ++stats.Find(stats.ends, file, line).count;
    }
    static void PassEnded(const std::source_location& caller) {
        PassEnded(caller.file_name(), caller.line());
    }

    /// One pipeline barrier command with these barrier counts, recorded because of `caller`.
    static void Barrier(const std::source_location& caller, unsigned images, unsigned buffers,
                        unsigned memory) {
        auto& stats = Get();
        std::scoped_lock lock{stats.mutex};
        auto& entry = stats.Find(stats.barriers, caller.file_name(), caller.line());
        ++entry.count;
        entry.images += images;
        entry.buffers += buffers;
        entry.memory += memory;
    }

    /// Prints the window's counts per frame (`frames` guest flips) and starts a new window.
    static void Report(unsigned frames) {
        if (!frames) {
            return;
        }
        auto& stats = Get();
        std::array<Entry, Size> ends, barriers;
        {
            std::scoped_lock lock{stats.mutex};
            ends = stats.ends;
            barriers = stats.barriers;
            stats.ends = {};
            stats.barriers = {};
        }
        const double f = frames;
        const auto by_count = [](const Entry& a, const Entry& b) { return a.count > b.count; };
        std::ranges::sort(ends, by_count);
        std::ranges::sort(barriers, by_count);
        uint64_t total = 0;
        for (const auto& e : ends) {
            total += e.count;
        }
        std::printf("Render pass ends/frame: %.1f (%.1f begun);",
                    total / f, passes_begun.exchange(0) / f);
        for (size_t i = 0; i < 8 && ends[i].count; ++i) {
            PrintSite(ends[i]);
            std::printf("=%.1f", ends[i].count / f);
        }
        std::printf("\n");
        Entry sum{};
        for (const auto& e : barriers) {
            sum.count += e.count;
            sum.images += e.images;
            sum.buffers += e.buffers;
            sum.memory += e.memory;
        }
        std::printf("Barriers/frame: %.1f commands, %.1f image + %.1f buffer + %.1f memory "
                    "barriers;",
                    sum.count / f, sum.images / f, sum.buffers / f, sum.memory / f);
        for (size_t i = 0; i < 8 && barriers[i].count; ++i) {
            PrintSite(barriers[i]);
            std::printf("=%.1f (img %.1f buf %.1f mem %.1f)", barriers[i].count / f,
                        barriers[i].images / f, barriers[i].buffers / f, barriers[i].memory / f);
        }
        std::printf("\n");
    }

private:
    static constexpr size_t Size = 64;
    struct Entry {
        std::string_view file{};
        unsigned line{};
        uint64_t count{}, images{}, buffers{}, memory{};
    };

    static PassStats& Get() {
        static PassStats stats;
        return stats;
    }

    /// The entry of `file:line`; the last one collects sites beyond the table.
    static Entry& Find(std::array<Entry, Size>& entries, std::string_view file, unsigned line) {
        for (size_t i = 0; i + 1 < Size; ++i) {
            auto& e = entries[i];
            if (!e.count) {
                e.file = file;
                e.line = line;
                return e;
            }
            if (e.line == line && e.file == file) {
                return e;
            }
        }
        entries.back().file = "other sites";
        entries.back().line = 0;
        return entries.back();
    }

    static void PrintSite(const Entry& e) {
        const auto name = e.file.substr(e.file.find_last_of("/\\") + 1);
        if (e.line) {
            std::printf(" %.*s:%u", int(name.size()), name.data(), e.line);
        } else {
            std::printf(" %.*s", int(name.size()), name.data());
        }
    }

    std::mutex mutex;
    std::array<Entry, Size> ends{};
    std::array<Entry, Size> barriers{};
};
} // namespace Vulkan
