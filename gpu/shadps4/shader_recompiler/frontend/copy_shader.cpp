// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "shader_recompiler/frontend/copy_shader.h"
#include "shader_recompiler/frontend/decode.h"
#include "shader_recompiler/ir/attribute.h"

namespace Shader {

CopyShaderData ParseCopyShader(std::span<const u32> code) {
    Gcn::GcnCodeSlice code_slice{code.data(), code.data() + code.size()};
    Gcn::GcnDecodeContext decoder;

    constexpr u32 token_mov_vcchi = 0xBEEB03FF;
    ASSERT_MSG(code[0] == token_mov_vcchi, "First instruction is not s_mov_b32 vcc_hi, #imm");

    std::array<s32, 64> offsets{};
    offsets.fill(-1);

    std::array<s32, 256> sources{};
    sources.fill(-1);

    std::array<std::pair<s32, u32>, 104> sharp_loads{};
    sharp_loads.fill({-1, 0});

    CopyShaderData data{};
    auto last_attr{IR::Attribute::Position0};
    while (!code_slice.atEnd()) {
        auto inst = decoder.decodeInstruction(code_slice);
        switch (inst.opcode) {
        case Gcn::Opcode::S_LSHL_B32: {
            // sanctuary: stream-out copy shaders also shift SGPR inputs (the buffer offset).
            if (inst.src[0].field != Gcn::OperandField::SignedConstIntPos ||
                inst.src[1].field != Gcn::OperandField::SignedConstIntPos) {
                sources[inst.dst[0].code] = -1;
                break;
            }
            sources[inst.dst[0].code] =
                (inst.src[0].code - Gcn::OperandFieldRange::SignedConstIntPosMin + 1)
                << (inst.src[1].code - Gcn::OperandFieldRange::SignedConstIntPosMin + 1);
            break;
        }
        case Gcn::Opcode::S_MOVK_I32: {
            sources[inst.dst[0].code] = inst.control.sopk.simm;
            break;
        }
        case Gcn::Opcode::S_MOV_B32: {
            sources[inst.dst[0].code] = inst.src[0].code;
            break;
        }
        case Gcn::Opcode::S_ADDK_I32: {
            sources[inst.dst[0].code] += inst.control.sopk.simm;
            break;
        }
        case Gcn::Opcode::S_BFM_B32: {
            if (inst.src[0].field != Gcn::OperandField::SignedConstIntPos ||
                inst.src[1].field != Gcn::OperandField::SignedConstIntPos) {
                sources[inst.dst[0].code] = -1;
                break;
            }
            const auto src0 = inst.src[0].code - Gcn::OperandFieldRange::SignedConstIntPosMin + 1;
            const auto src1 = inst.src[1].code - Gcn::OperandFieldRange::SignedConstIntPosMin + 1;
            sources[inst.dst[0].code] = ((1 << src0) - 1) << src1;
            break;
        }
        case Gcn::Opcode::EXP: {
            const auto& exp = inst.control.exp;
            const IR::Attribute semantic = static_cast<IR::Attribute>(exp.target);
            for (int i = 0; i < inst.src_count; ++i) {
                if ((exp.en & (1 << i)) == 0) {
                    continue;
                }
                const auto ofs = offsets[inst.src[i].code];
                if (ofs != -1) {
                    data.attr_map[ofs] = {semantic, i};
                    if (semantic > last_attr) {
                        last_attr = semantic;
                    }
                }
            }
            break;
        }
        case Gcn::Opcode::BUFFER_LOAD_DWORD: {
            ASSERT_MSG(inst.src[1].code < offsets.size(),
                       "offsets array for geometry shaders is too short");
            offsets[inst.src[1].code] = inst.control.mubuf.offset;
            if (inst.src[3].field != Gcn::OperandField::ConstZero) {
                const u32 index = inst.src[3].code;
                ASSERT(sources[index] != -1);
                offsets[inst.src[1].code] += sources[index];
            }
            data.num_comps++;
            break;
        }
        case Gcn::Opcode::S_LOAD_DWORDX4: {
            // sanctuary: a V# loaded from memory: remember where from (for stream-out).
            if (inst.control.smrd.imm && inst.dst[0].code + 3 < sharp_loads.size()) {
                sharp_loads[inst.dst[0].code] = {s32(inst.src[0].code * 2),
                                                 u32(inst.control.smrd.offset)};
            }
            break;
        }
        case Gcn::Opcode::TBUFFER_STORE_FORMAT_X:
        case Gcn::Opcode::TBUFFER_STORE_FORMAT_XY:
        case Gcn::Opcode::TBUFFER_STORE_FORMAT_XYZ:
        case Gcn::Opcode::TBUFFER_STORE_FORMAT_XYZW: {
            // sanctuary: a stream-out write. Only 32-bit formats (they store the raw exported
            // values); the stored VGPRs must be ones loaded from the GSVS ring and exported.
            const u32 count = u32(inst.opcode) - u32(Gcn::Opcode::TBUFFER_STORE_FORMAT_X) + 1;
            const auto& mtbuf = inst.control.mtbuf;
            const u32 dfmt = mtbuf.dfmt;
            const bool is_32bit = dfmt == 4 || dfmt == 11 || dfmt == 13 || dfmt == 14;
            const u32 sharp_reg = inst.src[2].code * 4;
            if (!is_32bit || sharp_reg >= sharp_loads.size() || sharp_loads[sharp_reg].first < 0) {
                data.xfb_supported = false;
                break;
            }
            if (data.xfb_sharp_sgpr < 0) {
                data.xfb_sharp_sgpr = sharp_loads[sharp_reg].first;
                data.xfb_sharp_offset = sharp_loads[sharp_reg].second;
            } else if (data.xfb_sharp_sgpr != sharp_loads[sharp_reg].first ||
                       data.xfb_sharp_offset != sharp_loads[sharp_reg].second) {
                data.xfb_supported = false; // more than one stream-out buffer
            }
            for (u32 i = 0; i < count; ++i) {
                const u32 vgpr = inst.src[1].code + i;
                const s32 ring_ofs = vgpr < offsets.size() ? offsets[vgpr] : -1;
                const auto it = ring_ofs < 0 ? data.attr_map.end() : data.attr_map.find(ring_ofs);
                if (it == data.attr_map.end()) {
                    data.xfb_supported = false;
                    continue;
                }
                data.xfb_stores.push_back({it->second.first, it->second.second,
                                           u32(mtbuf.offset) + i * 4});
            }
            break;
        }
        default:
            break;
        }
    }

    if (!IsPosition(last_attr)) {
        data.num_attrs = static_cast<u32>(last_attr) - static_cast<u32>(IR::Attribute::Param0) + 1;
    }
    if (data.attr_map.size() > 1) {
        const auto it = data.attr_map.begin();
        const u32 comp_stride = std::next(it)->first - it->first;
        data.output_vertices = comp_stride / 64;
    }

    return data;
}

} // namespace Shader
