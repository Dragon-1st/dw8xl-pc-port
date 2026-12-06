// SPDX-License-Identifier: GPL-2.0-or-later
// sanctuary: GCN stream-out run as Vulkan transform feedback.
//
// On the PS4 GPU the geometry shader's copy shader writes stream-out itself (tbuffer stores to a
// buffer it gets a V# for), at a per-buffer write offset the command processor keeps:
// IT_STRMOUT_BUFFER_UPDATE sets it (from the packet or from memory) and can store the amount
// written ("filled size", in dwords) to memory. DW8XL's fire particles work that way: a geometry
// shader simulates them into a buffer, the filled size is stored, a compute shader turns it into
// the arguments of the indirect draw that renders them.
//
// Here the recompiled geometry shader writes the same components as transform feedback outputs
// (shader_recompiler: copy_shader.cpp, EmitContext::DefineXfbOutputs) into the buffer bound at
// the V#'s address plus the write offset; a small counter buffer holds the bytes written since,
// and a one-thread dispatch converts it to the guest's dwords (host_shaders/streamout_filled.comp).
// Barriers go through the runtime's tracking like any other buffer access.
#pragma once

#include <array>
#include <optional>
#include "common/types.h"
#include "video_core/buffer_cache/buffer.h"
#include "video_core/renderer_vulkan/vk_common.h"

namespace AmdGpu {
union Regs;
struct PM4CmdStrmoutBufferUpdate;
} // namespace AmdGpu

namespace Shader {
struct Info;
}

namespace VideoCore {
class BufferCache;
}

namespace Vulkan {

class Instance;
class Scheduler;
class Runtime;

class StreamOut {
public:
    explicit StreamOut(const Instance& instance, Scheduler& scheduler, Runtime& runtime,
                       VideoCore::BufferCache& buffer_cache);
    ~StreamOut();

    /// What a stream-out draw binds: the guest buffer from the write offset, and the counter.
    struct Binding {
        vk::Buffer buffer;
        vk::DeviceSize offset;
        vk::DeviceSize size;
        vk::Buffer counter;
        vk::DeviceSize counter_offset;
        bool resume; ///< begin from the counter (else from the start of the binding)
    };

    /// Before a draw whose geometry shader streams out (outside rendering: may flush barriers).
    /// Empty when the draw has nothing to stream out to.
    std::optional<Binding> Prepare(const AmdGpu::Regs& regs, const Shader::Info& gs);

    /// IT_STRMOUT_BUFFER_UPDATE, in order with the draws.
    void Update(const AmdGpu::PM4CmdStrmoutBufferUpdate& packet);

    /// The draw's geometry shader streams out as transform feedback.
    static bool Streams(const Instance& instance, const AmdGpu::Regs& regs, const Shader::Info* gs);

private:
    void Init();
    void AccessCounter(u32 index, vk::PipelineStageFlags2 stage, vk::AccessFlags2 access,
                       bool writes);
    void Convert(u32 index, const VideoCore::Buffer& guest, vk::DeviceSize offset, u32 mode,
                 u32 bias);

    const Instance& instance;
    Scheduler& scheduler;
    Runtime& runtime;
    VideoCore::BufferCache& buffer_cache;
    /// One u32 per buffer: bytes transform feedback wrote, from where the buffer was bound.
    std::optional<VideoCore::Buffer> counters;
    struct BufferState {
        u32 bias = 0;               ///< bytes: the write offset set last (bound from there)
        bool counter_valid = false; ///< the counter holds the bytes written since (else none)
        u64 upper = 0;              ///< bytes: the most the write offset can be (binding size)
    };
    std::array<BufferState, 4> buffers{};
    vk::UniqueDescriptorSetLayout set_layout;
    vk::UniquePipelineLayout layout;
    vk::UniquePipeline pipeline;
};

} // namespace Vulkan
