// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later
//
// sanctuary: textures identified by the guest bytes they are uploaded from, replaced by DDS files
// and dumped to DDS.
//
//  - user/textures/<hash>.dds replaces a texture: <hash> is the first 16 hexadecimal characters of
//    the file name, the XXH3-64 of the guest bytes the upload reads (the whole image, every mip, as
//    laid out in memory). The rest of the name is free (the dumps below name the size and format).
//  - SANCTUARY_DUMP_TEXTURES=1 writes every texture seen for the first time to
//    user/texture_dump/<hash>_<width>x<height>_<format>.dds, all mips, on a background thread.
//
// A replacement must have the format, size and mip count of the image; anything else is skipped
// with one warning. Without replacement files and without the dump switch nothing is hashed.

#pragma once

#include <condition_variable>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "common/types.h"
#include "video_core/renderer_vulkan/vk_common.h"

namespace Vulkan {
class Runtime;
class Scheduler;
} // namespace Vulkan

namespace VideoCore {

class Image;

class TextureReplace {
public:
    /// Loads user/textures on first use (and prints how many files it took).
    static TextureReplace& Get();

    TextureReplace(const TextureReplace&) = delete;
    TextureReplace& operator=(const TextureReplace&) = delete;
    TextureReplace(TextureReplace&&) = delete;
    TextureReplace& operator=(TextureReplace&&) = delete;

    /// Whether the guest bytes have to be hashed: a replacement was loaded or dumping is on.
    bool Active() const noexcept {
        return !replacements.empty() || dump;
    }
    bool Dumping() const noexcept {
        return dump;
    }

    /// Uploads the replacement of these guest bytes over the image; false when there is none (or it
    /// does not fit this image, warned about once).
    bool Upload(Vulkan::Runtime& runtime, Image& image, u64 guest_hash);

    /// Writes the image to user/texture_dump as DDS, once per guest hash. The GPU is waited for
    /// (the image is downloaded); the file itself is written on a background thread.
    void Dump(Vulkan::Runtime& runtime, Vulkan::Scheduler& scheduler, Image& image, u64 guest_hash);

private:
    TextureReplace();
    ~TextureReplace();

    struct Replacement {
        std::vector<u8> texels; ///< all mips, tightly packed rows, mip after mip
        u32 dxgi = 0;
        u32 width = 0;
        u32 height = 0;
        u32 levels = 0;
        u32 bytes = 0; ///< bytes per texel, or per 4x4 block of a compressed format
    };

    void Load();
    void LoadDir(const std::filesystem::path& dir);
    bool Matches(const Replacement& replacement, const Image& image) const;
    void QueueWrite(std::string path, std::vector<u8> data);
    void WriteLoop(std::stop_token stop);

    bool dump = false;
    std::unordered_map<u64, Replacement> replacements;
    std::unordered_set<u64> dumped;  ///< hashes already written
    std::unordered_set<u64> applied; ///< hashes whose replacement was uploaded (printed once)
    std::unordered_set<u64> warned;  ///< hashes whose replacement was refused (warned once)

    std::mutex queue_mutex;
    std::condition_variable_any queue_wake;
    std::deque<std::pair<std::string, std::vector<u8>>> queue;
    /// Last: destroyed first, so the thread is joined while the queue above still exists.
    std::jthread writer;
};

} // namespace VideoCore
