// SPDX-License-Identifier: GPL-2.0-or-later
// sanctuary: where the CPU time of the GPU-side threads goes (SANCTUARY_FRAME_STATS=1).
//
// Each thread has a role (stage A: the GPU command thread; stage B: the draw recording thread,
// vk_draw_pipe.h; the texture bind helper; the Vulkan recording thread) and per role a set of
// cycle counters (TSC). Code in a draw is split by laps: Begin() starts one on the calling
// thread, Mark(bucket) charges the time since the previous Begin()/Mark() to `bucket`, so
// consecutive steps cost one TSC read each. Scope charges a nested section on its own (two
// reads, the lap is not touched). Counters are written by one thread at a time (relaxed load
// and store, no locked instruction); driver.cpp reads them once per flip and prints them in
// each "Stall:" block and every 5 s next to "Frame stats:".
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <x86intrin.h>

namespace Vulkan {
class CpuProfile {
public:
    enum Role : uint32_t { StageA, StageB, Helper, Recorder, NumRoles };
    enum Bucket : uint32_t {
        // Stage A only.
        Idle,            ///< waiting for guest submissions
        PipelineLookup,  ///< GetGraphicsPipeline / GetComputePipeline (key, hash, lookup)
        PacketBuild,     ///< PostDraw: register blocks, user data, constant ring copies
        DrainWait,       ///< waiting for stage B to run dry (all sites)
        DrainWaitSubmit, ///< of which at the submission end (OnSubmit)
        SubmitWork,      ///< OnSubmit after the drain: fault buffer, downloads, GC, TickFrame
        Submit,          ///< Rasterizer::Flush (vkQueueSubmit path, recorder sync)
        VoWait,          ///< WaitRegMem on a video out label
        // Draw recording (stage B, or stage A for draws it records itself).
        Unpack,          ///< packet decode into stage B's register copy, ring stamps
        PendingOps,      ///< FrameCapture::Poll + PopPendingOperations
        FrameHooks,      ///< DrawRecord before PrepareRenderState, upscaler/frame hooks after
        RenderState,     ///< PrepareRenderState (render targets, memo)
        Buffers,         ///< BindBuffers (buffer cache, uploads, constant ring), DMA sync
        Textures,        ///< BindTextures on this thread (texture cache, views, transitions)
        HelperWait,      ///< waiting for the texture helper (Join)
        DrawInputs,      ///< vertex and index buffers (resolve and bind)
        BeginRendering,  ///< BeginRendering, MarkPass, scheduler.BeginRendering
        Barriers,        ///< runtime.FlushBarriers
        Motion,          ///< object motion vectors
        Descriptors,     ///< pipeline->BindResources (descriptor writes, push constants)
        DynamicState,    ///< UpdateDynamicState
        Record,          ///< scheduler.Record of the draw, KickRecording
        Split,           ///< MaybeSplitSubmission (split submits)
        Dispatch,        ///< dispatches (direct and indirect) outside the binding buckets
        Indirect,        ///< indirect draws outside the binding buckets
        Special,         ///< FilterDraw packets (clears, resolves, depth copies)
        Tasks,           ///< ordered tasks (WriteData, fences, DMA, ...)
        Other,           ///< the rest of the draw (frame capture, GTAO, ResetBindings)
        // Counts, not cycles.
        Draws,           ///< direct draws recorded
        Lookups,         ///< pipeline lookups (stage A)
        NumBuckets,
    };
    using Snapshot = std::array<std::array<uint64_t, NumBuckets>, NumRoles>;

    static bool Enabled() {
        static const bool enabled = [] {
            Calibration(); // starts the TSC calibration
            return std::getenv("SANCTUARY_FRAME_STATS") != nullptr;
        }();
        return enabled;
    }

    static void SetRole(Role r) {
        role = r;
    }

    /// Starts a lap on this thread.
    static void Begin() {
        if (Enabled()) {
            last = __rdtsc();
        }
    }

    /// Charges the time since the previous Begin()/Mark() on this thread to `bucket`.
    static void Mark(Bucket bucket) {
        if (Enabled()) {
            const uint64_t now = __rdtsc();
            Add(bucket, now - last);
            last = now;
        }
    }

    static void Count(Bucket bucket) {
        if (Enabled()) {
            Add(bucket, 1);
        }
    }

    static void Add(Bucket bucket, uint64_t value) {
        auto& counter = data[role][bucket];
        counter.store(counter.load(std::memory_order_relaxed) + value,
                      std::memory_order_relaxed);
    }

    /// Charges its lifetime to `bucket` (does not touch the lap).
    class Scope {
    public:
        explicit Scope(Bucket bucket_) : bucket{bucket_}, start{Enabled() ? __rdtsc() : 0} {}
        ~Scope() {
            if (start) {
                Add(bucket, __rdtsc() - start);
            }
        }
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;

    private:
        Bucket bucket;
        uint64_t start;
    };

    static Snapshot Take() {
        Snapshot result;
        for (uint32_t r = 0; r < NumRoles; ++r) {
            for (uint32_t b = 0; b < NumBuckets; ++b) {
                result[r][b] = data[r][b].load(std::memory_order_relaxed);
            }
        }
        return result;
    }

    static Snapshot Delta(const Snapshot& now, const Snapshot& before) {
        Snapshot result;
        for (uint32_t r = 0; r < NumRoles; ++r) {
            for (uint32_t b = 0; b < NumBuckets; ++b) {
                result[r][b] = now[r][b] - before[r][b];
            }
        }
        return result;
    }

    /// TSC cycles per millisecond, measured against steady_clock since the first call.
    static double CyclesPerMs() {
        const auto& start = Calibration();
        const double ms = std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - start.time)
                              .count();
        return ms > 100.0 ? double(__rdtsc() - start.tsc) / ms : 3.0e6;
    }

    /// Prints the split of `delta` (`frames` flips, `wall` TSC cycles) with `indent`.
    /// `per_draw`: adds the microseconds per draw of the largest recording buckets.
    static void Print(const char* indent, const Snapshot& delta, double frames, uint64_t wall,
                      bool per_draw) {
        const double cpm = CyclesPerMs();
        const double f = std::max(frames, 1.0);
        const auto ms = [&](uint64_t cycles) { return cycles / cpm / f; };
        const auto& a = delta[StageA];
        const auto& b = delta[StageB];
        uint64_t a_recording = 0, b_busy = 0;
        for (uint32_t i = Unpack; i <= Other; ++i) {
            a_recording += a[i];
            b_busy += b[i];
        }
        const uint64_t a_known = a[Idle] + a[PipelineLookup] + a[PacketBuild] + a[DrainWait] +
                                 a[SubmitWork] + a[Submit] + a[VoWait] + a_recording;
        const uint64_t a_active = wall > a[Idle] ? wall - a[Idle] : 0;
        const uint64_t a_rest = wall > a_known ? wall - a_known : 0;
        const char* unit = frames > 1.0 ? " ms/frame" : " ms";
        std::printf("%sCPU stage A (GPU thread)%s: active %.1f; pipeline lookup %.1f (%.0f), "
                    "draw packets %.1f, waits for stage B %.1f (at submission end %.1f), "
                    "submission end work %.1f, submits %.1f, VO label waits %.1f, recording "
                    "%.1f, PM4 decode + other %.1f\n",
                    indent, unit, ms(a_active), ms(a[PipelineLookup]), a[Lookups] / f,
                    ms(a[PacketBuild]), ms(a[DrainWait]), ms(a[DrainWaitSubmit]),
                    ms(a[SubmitWork]), ms(a[Submit]), ms(a[VoWait]), ms(a_recording),
                    ms(a_rest));
        static constexpr const char* names[] = {
            "unpack",     "pending ops",   "frame hooks", "render state", "buffers",
            "textures",   "helper wait",   "vertex/index", "begin rendering", "barriers",
            "motion",     "descriptors",   "dynamic state", "record",     "split submits",
            "dispatches", "indirect draws", "special",     "tasks",        "other"};
        static_assert(std::size(names) == Other - Unpack + 1);
        std::printf("%sCPU stage B (draw recording)%s: busy %.1f, %.0f draws (%.2f us/draw);",
                    indent, unit, ms(b_busy), b[Draws] / f,
                    b[Draws] ? b_busy / cpm * 1000.0 / b[Draws] : 0.0);
        for (uint32_t i = Unpack; i <= Other; ++i) {
            std::printf(" %s %.2f", names[i - Unpack], ms(b[i]));
        }
        std::printf("; helper textures %.1f, Vulkan recorder %.1f\n", ms(delta[Helper][Textures]),
                    ms(delta[Recorder][Record]));
        if (per_draw && b[Draws]) {
            std::array<uint32_t, Other - Unpack + 1> order;
            for (uint32_t i = 0; i < order.size(); ++i) {
                order[i] = Unpack + i;
            }
            std::sort(order.begin(), order.end(),
                      [&](uint32_t x, uint32_t y) { return b[x] > b[y]; });
            std::printf("%sCPU stage B us/draw:", indent);
            for (uint32_t i = 0; i < 8 && b[order[i]]; ++i) {
                std::printf(" %s %.2f", names[order[i] - Unpack],
                            b[order[i]] / cpm * 1000.0 / b[Draws]);
            }
            std::printf("; stage A pipeline lookup %.2f us/lookup, draw packet %.2f us/draw\n",
                        a[Lookups] ? a[PipelineLookup] / cpm * 1000.0 / a[Lookups] : 0.0,
                        a[Lookups] ? a[PacketBuild] / cpm * 1000.0 / a[Lookups] : 0.0);
        }
    }

private:
    struct Start {
        uint64_t tsc;
        std::chrono::steady_clock::time_point time;
    };
    static const Start& Calibration() {
        static const Start start{__rdtsc(), std::chrono::steady_clock::now()};
        return start;
    }

    static inline thread_local Role role = StageA;
    static inline thread_local uint64_t last = 0;
    static inline std::array<std::array<std::atomic<uint64_t>, NumBuckets>, NumRoles> data{};
};
} // namespace Vulkan
