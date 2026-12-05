// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <optional>

#include "video_core/texture_cache/types.h"

namespace VideoCore {

struct ImageInfo;

[[nodiscard]] std::optional<Extent3D> GetAliasCopyExtent(const ImageInfo& src,
                                                         const ImageInfo& dst);
/// The aliases are of different host image types (1D and 2D): copied through a buffer.
[[nodiscard]] bool AliasNeedsBufferCopy(const ImageInfo& src, const ImageInfo& dst);

} // namespace VideoCore
