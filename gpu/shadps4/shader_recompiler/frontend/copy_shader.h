// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <map>
#include <span>
#include <vector>

#include "common/types.h"
#include "shader_recompiler/ir/attribute.h"

namespace Shader {

/// sanctuary: one component the copy shader writes to stream-out buffer 0: which exported
/// attribute component, at which byte offset of the stream-out vertex.
struct XfbStore {
    Shader::IR::Attribute attr;
    u32 comp;
    u32 offset;
};

struct CopyShaderData {
    std::map<u32, std::pair<Shader::IR::Attribute, u32>> attr_map;
    u32 num_attrs{0};
    u32 output_vertices{0};
    u32 num_comps{0};
    /// sanctuary: stream-out. On GCN the copy shader writes it itself, with tbuffer stores to
    /// a buffer whose V# it loads from memory: xfb_stores lists those stores, and the V# is
    /// xfb_sharp_offset dwords after the address held in user SGPRs xfb_sharp_sgpr/+1.
    /// xfb_supported is false when a store could not be mapped to an export (or is not 32-bit).
    std::vector<XfbStore> xfb_stores;
    s32 xfb_sharp_sgpr{-1};
    u32 xfb_sharp_offset{0};
    bool xfb_supported{true};
};

CopyShaderData ParseCopyShader(std::span<const u32> code);

} // namespace Shader
