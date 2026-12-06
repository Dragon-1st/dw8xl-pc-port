// SPDX-License-Identifier: GPL-2.0-or-later
// sanctuary: GCN stream-out run as Vulkan transform feedback (see vk_stream_out.h).

#include <algorithm>
#include <array>
#include <span>
#include "video_core/amdgpu/pm4_cmds.h"
#include "video_core/amdgpu/regs.h"
#include "video_core/amdgpu/resource.h"
#include "video_core/buffer_cache/buffer_cache.h"
#include "video_core/host_shaders/streamout_filled_comp.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_platform.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/renderer_vulkan/vk_stream_out.h"
#include "shader_recompiler/info.h"

namespace Vulkan {

namespace {
constexpr u32 RegStrmoutVtxStride0 = 0xA2B5; ///< VGT_STRMOUT_VTX_STRIDE_0, dwords
constexpr u32 RegGsMaxVertOut = 0xA2CE;      ///< VGT_GS_MAX_VERT_OUT
constexpr u32 CopyShaderStage = 1;           ///< hardware VS: runs the copy shader with a GS
constexpr u64 CountersSize = 256;

enum ConvertMode : u32 {
    StoreCounter = 0, ///< guest = (counter + bias) / 4
    LoadCounter = 1,  ///< counter = guest * 4
    StoreBias = 2,    ///< guest = bias / 4
};
} // namespace

StreamOut::StreamOut(const Instance& instance_, Scheduler& scheduler_, Runtime& runtime_,
                     VideoCore::BufferCache& buffer_cache_)
    : instance{instance_}, scheduler{scheduler_}, runtime{runtime_}, buffer_cache{buffer_cache_} {}

StreamOut::~StreamOut() = default;

bool StreamOut::Streams(const Instance& instance, const AmdGpu::Regs& regs,
                        const Shader::Info* gs) {
    // The same choice as the pipeline cache's (StreamOutAsXfb): stream 0 into buffer 0.
    return gs && instance.IsTransformFeedbackSupported() && regs.vgt_strmout_config.raw == 1 &&
           gs->gs_copy_data.xfb_supported && !gs->gs_copy_data.xfb_stores.empty() &&
           regs.reg_array[RegStrmoutVtxStride0] != 0;
}

void StreamOut::Init() {
    if (counters) {
        return;
    }
    counters.emplace(instance, 0, CountersSize, VideoCore::MemoryType::DeviceLocal,
                     "StreamOutCounters");
    scheduler.EndRendering();
    scheduler.Record([handle = counters->Handle()](vk::CommandBuffer cmdbuf) {
        cmdbuf.fillBuffer(handle, 0, CountersSize, 0);
    });
    runtime.AccessBuffer(&*counters, 0, CountersSize, vk::PipelineStageFlagBits2::eTransfer,
                         vk::AccessFlagBits2::eTransferWrite);
}

void StreamOut::AccessCounter(u32 index, vk::PipelineStageFlags2 stage, vk::AccessFlags2 access,
                              bool writes) {
    const u64 offset = index * sizeof(u32);
    if (runtime.IsBufferAccessed(&*counters, offset, sizeof(u32), writes)) {
        runtime.FlushBarriers();
    }
    runtime.AccessBuffer(&*counters, offset, sizeof(u32), stage, access);
}

std::optional<StreamOut::Binding> StreamOut::Prepare(const AmdGpu::Regs& regs,
                                                     const Shader::Info& gs) {
    Init();
    const auto& copy = gs.gs_copy_data;
    const auto* pgm = regs.ProgramForStage(CopyShaderStage);
    if (!pgm || copy.xfb_sharp_sgpr < 0 || u32(copy.xfb_sharp_sgpr) + 1 >= pgm->user_data.size()) {
        return std::nullopt;
    }
    // The copy shader loads the buffer's V# from memory: the address is in its user data.
    const u64 sharp_addr = (pgm->user_data[copy.xfb_sharp_sgpr] |
                            u64(pgm->user_data[copy.xfb_sharp_sgpr + 1]) << 32) +
                           copy.xfb_sharp_offset * 4;
    if (!sharp_addr) {
        return std::nullopt;
    }
    const auto& sharp = *reinterpret_cast<const AmdGpu::Buffer*>(sharp_addr);
    const VAddr base = sharp.base_address;
    if (!base) {
        return std::nullopt;
    }
    auto& state = buffers[0];
    // At most every input vertex starts a primitive that emits GS_MAX_VERT_OUT vertices.
    const u64 stride = regs.reg_array[RegStrmoutVtxStride0] * 4u;
    const u64 max_vertices = std::max<u32>(regs.reg_array[RegGsMaxVertOut], 1);
    const u64 instances = std::max<u32>(regs.num_instances.NumInstances(), 1);
    const u64 bytes = u64(regs.num_indices) * instances * max_vertices * stride;
    const u64 end = std::min<u64>(state.upper + bytes, 64_MB);
    if (end <= state.bias) {
        return std::nullopt;
    }
    // Bound from the write offset set last (bias): transform feedback starts there, or resumes
    // from the counter when a draw wrote since.
    const u64 size = end - state.bias;
    const auto [buffer, offset] = buffer_cache.ObtainBuffer(base + state.bias, u32(size), true);
    if (runtime.IsBufferAccessed(buffer, offset, size, true)) {
        runtime.FlushBarriers();
    }
    runtime.AccessBuffer(buffer, offset, size, vk::PipelineStageFlagBits2::eTransformFeedbackEXT,
                         vk::AccessFlagBits2::eTransformFeedbackWriteEXT);
    AccessCounter(0, vk::PipelineStageFlagBits2::eTransformFeedbackEXT,
                  vk::AccessFlagBits2::eTransformFeedbackCounterReadEXT |
                      vk::AccessFlagBits2::eTransformFeedbackCounterWriteEXT,
                  true);
    const bool resume = state.counter_valid;
    state.counter_valid = true;
    state.upper = end;
    return Binding{buffer->Handle(), offset, size, counters->Handle(), 0, resume};
}

void StreamOut::Update(const AmdGpu::PM4CmdStrmoutBufferUpdate& packet) {
    Init();
    const u32 index = packet.buffer_select.Value();
    auto& state = buffers[index];
    // The fields hold address bits 2-31; the high dwords bits 32-47.
    const VAddr dst = VAddr(packet.dst_address_lo.Value()) << 2 |
                      VAddr(packet.dst_address_hi & 0xFFFF) << 32;
    const VAddr src = VAddr(packet.src_address_lo.Value()) << 2 |
                      VAddr(packet.src_address_hi & 0xFFFF) << 32;

    if (packet.update_memory.Value() && dst) {
        // Store the filled size (dwords).
        const auto [buffer, offset] = buffer_cache.ObtainBuffer(dst, sizeof(u32), true);
        Convert(index, *buffer, offset, state.counter_valid ? StoreCounter : StoreBias, state.bias);
    }

    switch (packet.source_select.Value()) {
    case AmdGpu::SourceSelect::BufferOffset:
        // Nothing to do on the GPU: the next draw binds from this offset.
        state.bias = packet.buffer_offset * 4; // the packet gives dwords
        state.upper = state.bias;
        state.counter_valid = false;
        break;
    case AmdGpu::SourceSelect::SrcAddress: {
        if (!src) {
            break;
        }
        // A filled size stored before (dwords).
        const auto [buffer, offset] = buffer_cache.ObtainBuffer(src, sizeof(u32), true);
        Convert(index, *buffer, offset, LoadCounter, 0);
        state.bias = 0;
        state.counter_valid = true;
        // Only an estimate for the next binding's size (the GPU may have written it since).
        state.upper = std::max<u64>(state.upper, u64(*reinterpret_cast<const u32*>(src)) * 4);
        break;
    }
    case AmdGpu::SourceSelect::VgtStrmoutBufferFilledSize:
    case AmdGpu::SourceSelect::None:
        break;
    }
}

void StreamOut::Convert(u32 index, const VideoCore::Buffer& guest, vk::DeviceSize offset,
                        u32 mode, u32 bias) {
    // Transform feedback counts bytes, the guest's filled size dwords: a one-thread dispatch
    // converts (host_shaders/streamout_filled.comp).
    if (!pipeline) {
        const auto device = instance.GetDevice();
        std::array<vk::DescriptorSetLayoutBinding, 2> bindings{};
        for (u32 i = 0; i < 2; ++i) {
            bindings[i] = {.binding = i,
                           .descriptorType = vk::DescriptorType::eStorageBuffer,
                           .descriptorCount = 1,
                           .stageFlags = vk::ShaderStageFlagBits::eCompute};
        }
        set_layout = Check(device.createDescriptorSetLayoutUnique({
            .flags = vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR,
            .bindingCount = u32(bindings.size()),
            .pBindings = bindings.data(),
        }));
        const vk::PushConstantRange range{.stageFlags = vk::ShaderStageFlagBits::eCompute,
                                          .offset = 0,
                                          .size = 4 * sizeof(u32)};
        layout = Check(device.createPipelineLayoutUnique({
            .setLayoutCount = 1,
            .pSetLayouts = &*set_layout,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &range,
        }));
        const auto module = CompileSPV(STREAMOUT_FILLED_COMP, device);
        pipeline = Check(device.createComputePipelineUnique(
            {}, vk::ComputePipelineCreateInfo{
                    .stage = {.stage = vk::ShaderStageFlagBits::eCompute,
                              .module = module,
                              .pName = "main"},
                    .layout = *layout,
                }));
        device.destroyShaderModule(module);
    }
    scheduler.EndRendering();
    const bool loads = mode == LoadCounter;
    if (mode != StoreBias) {
        AccessCounter(index, vk::PipelineStageFlagBits2::eComputeShader,
                      loads ? vk::AccessFlagBits2::eShaderWrite : vk::AccessFlagBits2::eShaderRead,
                      loads);
    }
    if (runtime.IsBufferAccessed(&guest, offset, sizeof(u32), !loads)) {
        runtime.FlushBarriers();
    }
    runtime.AccessBuffer(&guest, offset, sizeof(u32), vk::PipelineStageFlagBits2::eComputeShader,
                         loads ? vk::AccessFlagBits2::eShaderRead
                               : vk::AccessFlagBits2::eShaderWrite);

    const u64 align = instance.StorageMinAlignment();
    const vk::DeviceSize start = offset / align * align;
    const vk::DeviceSize range = offset + sizeof(u32) - start;
    const std::array<u32, 4> push{index, u32((offset - start) / sizeof(u32)), mode, bias};
    scheduler.Record([counter = counters->Handle(), handle = guest.Handle(), start, range, push,
                      pipe = *pipeline, lay = *layout](vk::CommandBuffer cmdbuf) {
        const std::array<vk::DescriptorBufferInfo, 2> infos{{
            {counter, 0, CountersSize},
            {handle, start, range},
        }};
        std::array<vk::WriteDescriptorSet, 2> writes{};
        for (u32 i = 0; i < 2; ++i) {
            writes[i] = {.dstBinding = i,
                         .descriptorCount = 1,
                         .descriptorType = vk::DescriptorType::eStorageBuffer,
                         .pBufferInfo = &infos[i]};
        }
        cmdbuf.bindPipeline(vk::PipelineBindPoint::eCompute, pipe);
        cmdbuf.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute, lay, 0, writes);
        cmdbuf.pushConstants(lay, vk::ShaderStageFlagBits::eCompute, 0, sizeof(push), push.data());
        cmdbuf.dispatch(1, 1, 1);
    });
}

} // namespace Vulkan
