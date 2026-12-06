// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later
//
// sanctuary: texture replacements and dumps, see texture_replace.h. The bytes are the guest's own:
// the hash is taken over the memory the upload reads, and a DDS file carries the same texels the
// GPU image holds (linear rows), so a dump can be edited and dropped into user/textures as is.

#include "video_core/texture_cache/texture_replace.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string_view>
#include <string>

#include <boost/container/small_vector.hpp>
#include <xxhash.h>

#include "common/alignment.h"
#include "common/enum.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_staging_buffer_pool.h"
#include "video_core/texture_cache/image.h"

namespace VideoCore {

namespace {

/// A Vulkan format DDS can carry through DXGI (DX10 header): the name goes in the file names, the
/// byte count is per texel, or per 4x4 block of a compressed format.
struct DdsFormat {
    vk::Format format;
    u32 dxgi;
    const char* name;
    bool block;
    u32 bytes;
};

constexpr DdsFormat DDS_FORMATS[] = {
    {vk::Format::eBc1RgbUnormBlock, 71, "BC1", true, 8},
    {vk::Format::eBc1RgbaUnormBlock, 71, "BC1", true, 8},
    {vk::Format::eBc1RgbSrgbBlock, 72, "BC1_SRGB", true, 8},
    {vk::Format::eBc1RgbaSrgbBlock, 72, "BC1_SRGB", true, 8},
    {vk::Format::eBc2UnormBlock, 74, "BC2", true, 16},
    {vk::Format::eBc2SrgbBlock, 75, "BC2_SRGB", true, 16},
    {vk::Format::eBc3UnormBlock, 77, "BC3", true, 16},
    {vk::Format::eBc3SrgbBlock, 78, "BC3_SRGB", true, 16},
    {vk::Format::eBc4UnormBlock, 80, "BC4", true, 8},
    {vk::Format::eBc4SnormBlock, 81, "BC4_SNORM", true, 8},
    {vk::Format::eBc5UnormBlock, 83, "BC5", true, 16},
    {vk::Format::eBc5SnormBlock, 84, "BC5_SNORM", true, 16},
    {vk::Format::eBc6HUfloatBlock, 95, "BC6H", true, 16},
    {vk::Format::eBc6HSfloatBlock, 96, "BC6H_SFLOAT", true, 16},
    {vk::Format::eBc7UnormBlock, 98, "BC7", true, 16},
    {vk::Format::eBc7SrgbBlock, 99, "BC7_SRGB", true, 16},
    {vk::Format::eR8G8B8A8Unorm, 28, "RGBA8", false, 4},
    {vk::Format::eR8G8B8A8Srgb, 29, "RGBA8_SRGB", false, 4},
    {vk::Format::eB8G8R8A8Unorm, 87, "BGRA8", false, 4},
    {vk::Format::eB8G8R8A8Srgb, 91, "BGRA8_SRGB", false, 4},
    {vk::Format::eR8Unorm, 61, "R8", false, 1},
    {vk::Format::eR8G8Unorm, 49, "RG8", false, 2},
    {vk::Format::eR16Unorm, 56, "R16", false, 2},
    {vk::Format::eR16G16B16A16Unorm, 11, "RGBA16", false, 8},
    {vk::Format::eR16G16B16A16Sfloat, 10, "RGBA16F", false, 8},
    {vk::Format::eR32G32B32A32Sfloat, 2, "RGBA32F", false, 16},
};

/// The first entry of a Vulkan format: BC1's RGB and RGBA variants share DXGI 71.
const DdsFormat* FromVk(vk::Format format) {
    const auto it = std::ranges::find_if(
        DDS_FORMATS, [format](const DdsFormat& entry) { return entry.format == format; });
    return it == std::end(DDS_FORMATS) ? nullptr : &*it;
}

const DdsFormat* FromDxgi(u32 dxgi) {
    const auto it = std::ranges::find_if(DDS_FORMATS,
                                         [dxgi](const DdsFormat& entry) { return entry.dxgi == dxgi; });
    return it == std::end(DDS_FORMATS) ? nullptr : &*it;
}

u64 MipBytes(const DdsFormat& format, u32 width, u32 height) {
    if (format.block) {
        return u64((width + 3) / 4) * ((height + 3) / 4) * format.bytes;
    }
    return u64(width) * height * format.bytes;
}

constexpr u32 MakeFourCc(char a, char b, char c, char d) {
    return u32(u8(a)) | (u32(u8(b)) << 8) | (u32(u8(c)) << 16) | (u32(u8(d)) << 24);
}

constexpr u32 DDSD_CAPS = 0x1;
constexpr u32 DDSD_HEIGHT = 0x2;
constexpr u32 DDSD_WIDTH = 0x4;
constexpr u32 DDSD_PITCH = 0x8;
constexpr u32 DDSD_PIXELFORMAT = 0x1000;
constexpr u32 DDSD_MIPMAPCOUNT = 0x20000;
constexpr u32 DDSD_LINEARSIZE = 0x80000;
constexpr u32 DDPF_FOURCC = 0x4;
constexpr u32 DDSCAPS_COMPLEX = 0x8;
constexpr u32 DDSCAPS_TEXTURE = 0x1000;
constexpr u32 DDSCAPS_MIPMAP = 0x400000;
constexpr u32 D3D10_RESOURCE_DIMENSION_TEXTURE2D = 3;

#pragma pack(push, 1)
struct DdsHeader {
    char magic[4] = {'D', 'D', 'S', ' '};
    u32 size = 124;
    u32 flags = 0;
    u32 height = 0;
    u32 width = 0;
    u32 pitch_or_linear_size = 0;
    u32 depth = 0;
    u32 mip_count = 0;
    u32 reserved[11]{};
    u32 pf_size = 32;
    u32 pf_flags = DDPF_FOURCC;
    u32 pf_four_cc = 0;
    u32 pf_bits = 0;
    u32 pf_masks[4]{};
    u32 caps = 0;
    u32 caps2 = 0;
    u32 caps3 = 0;
    u32 caps4 = 0;
    u32 reserved2 = 0;
};

struct DdsHeaderDx10 {
    u32 dxgi = 0;
    u32 dimension = D3D10_RESOURCE_DIMENSION_TEXTURE2D;
    u32 misc = 0;
    u32 array_size = 1;
    u32 misc2 = 0;
};
#pragma pack(pop)

static_assert(sizeof(DdsHeader) == 128);
static_assert(sizeof(DdsHeaderDx10) == 20);

DdsHeader MakeDdsHeader(const DdsFormat& format, u32 width, u32 height, u32 levels) {
    DdsHeader header;
    header.flags = DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH | DDSD_PIXELFORMAT |
                   (levels > 1 ? DDSD_MIPMAPCOUNT : 0) |
                   (format.block ? DDSD_LINEARSIZE : DDSD_PITCH);
    header.height = height;
    header.width = width;
    header.pitch_or_linear_size = u32(MipBytes(format, width, height));
    header.mip_count = levels;
    header.pf_four_cc = MakeFourCc('D', 'X', '1', '0');
    header.caps = DDSCAPS_TEXTURE | (levels > 1 ? DDSCAPS_COMPLEX | DDSCAPS_MIPMAP : 0);
    return header;
}

std::filesystem::path UserDir() {
    if (const char* dir = std::getenv("SANCTUARY_GPU_USER_DIR"); dir && dir[0]) {
        return dir;
    }
    if (const char* data = std::getenv("SANCTUARY_DATA_DIR"); data && data[0]) {
        return std::filesystem::path{data} / "user";
    }
    return std::filesystem::path{"user"};
}

/// Reads a DDS file of the dumped shape (DX10 header, all mips, tightly packed rows) into texels.
bool LoadDds(const std::filesystem::path& path, std::vector<u8>& texels, u32& dxgi, u32& width,
             u32& height, u32& levels, u32& bytes, std::string& error) {
    std::ifstream file{path, std::ios::binary};
    if (!file) {
        error = "cannot open";
        return false;
    }
    const std::vector<u8> data{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    if (data.size() < sizeof(DdsHeader) + sizeof(DdsHeaderDx10)) {
        error = "not a DDS file";
        return false;
    }
    DdsHeader header;
    DdsHeaderDx10 dx10;
    std::memcpy(&header, data.data(), sizeof(header));
    std::memcpy(&dx10, data.data() + sizeof(header), sizeof(dx10));
    if (std::memcmp(header.magic, "DDS ", 4) != 0 || header.size != 124) {
        error = "not a DDS file";
        return false;
    }
    if (header.pf_flags != DDPF_FOURCC || header.pf_four_cc != MakeFourCc('D', 'X', '1', '0')) {
        error = "no DX10 header (DXT1/3/5 style files are not read)";
        return false;
    }
    if (dx10.dimension != D3D10_RESOURCE_DIMENSION_TEXTURE2D || dx10.array_size != 1) {
        error = "not a single 2D texture";
        return false;
    }
    if (dx10.misc != 0) {
        error = "not a plain 2D texture (cube maps and the like)";
        return false;
    }
    const DdsFormat* format = FromDxgi(dx10.dxgi);
    if (format == nullptr) {
        error = std::format("DXGI format {} is not supported", dx10.dxgi);
        return false;
    }
    const u32 file_levels = header.mip_count == 0 ? 1 : header.mip_count;
    if (header.width == 0 || header.height == 0 || file_levels > 16) {
        error = "unusable size or mip count";
        return false;
    }
    u64 total = 0;
    for (u32 m = 0; m < file_levels; ++m) {
        total += MipBytes(*format, std::max(header.width >> m, 1u), std::max(header.height >> m, 1u));
    }
    if (data.size() < sizeof(DdsHeader) + sizeof(DdsHeaderDx10) + total) {
        error = std::format("only {} of {} texel bytes", data.size() - 148, total);
        return false;
    }
    texels.assign(data.begin() + sizeof(DdsHeader) + sizeof(DdsHeaderDx10),
                  data.begin() + sizeof(DdsHeader) + sizeof(DdsHeaderDx10) + total);
    dxgi = dx10.dxgi;
    width = header.width;
    height = header.height;
    levels = file_levels;
    bytes = format->bytes;
    return true;
}

bool ParseHash(const std::string& name, u64& hash) {
    if (name.size() < 16) {
        return false;
    }
    u64 value = 0;
    for (u32 i = 0; i < 16; ++i) {
        const char c = name[i];
        u32 digit = 0;
        if (c >= '0' && c <= '9') {
            digit = u32(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            digit = u32(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            digit = u32(c - 'A' + 10);
        } else {
            return false;
        }
        value = (value << 4) | digit;
    }
    hash = value;
    return true;
}

} // namespace

TextureReplace& TextureReplace::Get() {
    static TextureReplace instance;
    return instance;
}

TextureReplace::TextureReplace() {
    const char* env = std::getenv("SANCTUARY_DUMP_TEXTURES");
    dump = env && (env[0] == '1' || env[0] == 'y' || env[0] == 'Y' || env[0] == 't');
    Load();
    std::printf("Texture replacements: %zu loaded\n", replacements.size());
    if (dump) {
        std::printf("Texture dump: every new texture goes to %s\n",
                    (UserDir() / "texture_dump").string().c_str());
    }
}

TextureReplace::~TextureReplace() {
    if (writer.joinable()) {
        writer.request_stop();
        queue_wake.notify_all();
    }
}

void TextureReplace::Load() {
    // Packs the launcher picks first (SANCTUARY_TEXTURE_PACKS, folders split by ';' as in PATH on
    // Windows, ':' elsewhere: e.g. launcher/button_icons/xbox), then user/textures, which wins.
    if (const char* packs = std::getenv("SANCTUARY_TEXTURE_PACKS"); packs && packs[0]) {
#ifdef _WIN32
        constexpr char Separator = ';';
#else
        constexpr char Separator = ':';
#endif
        std::string_view list{packs};
        while (!list.empty()) {
            const size_t end = std::min(list.find(Separator), list.size());
            if (end != 0) {
                LoadDir(std::filesystem::path{std::string{list.substr(0, end)}});
            }
            list.remove_prefix(std::min(end + 1, list.size()));
        }
    }
    LoadDir(UserDir() / "textures");
}

void TextureReplace::LoadDir(const std::filesystem::path& dir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) {
        return;
    }
    for (const auto& entry : std::filesystem::directory_iterator{dir, ec}) {
        if (!entry.is_regular_file()) {
            continue;
        }
        const std::string name = entry.path().filename().string();
        u64 hash = 0;
        if (!ParseHash(name, hash)) {
            std::printf("Texture replacement: %s skipped: its name does not start with 16 hex digits\n",
                        name.c_str());
            continue;
        }
        Replacement replacement;
        std::string error;
        if (!LoadDds(entry.path(), replacement.texels, replacement.dxgi, replacement.width,
                     replacement.height, replacement.levels, replacement.bytes, error)) {
            std::printf("Texture replacement: %s skipped: %s\n", name.c_str(), error.c_str());
            continue;
        }
        replacements[hash] = std::move(replacement);
    }
}

bool TextureReplace::Matches(const Replacement& replacement, const Image& image) const {
    const ImageInfo& info = image.info;
    if (info.props.is_volume || info.props.is_depth || info.resources.layers != 1) {
        return false;
    }
    if (True(image.flags & ImageFlagBits::GpuModified)) {
        return false;
    }
    const DdsFormat* format = FromVk(info.pixel_format);
    if (format == nullptr || format->dxgi != replacement.dxgi) {
        return false;
    }
    return info.size.width == replacement.width && info.size.height == replacement.height &&
           info.resources.levels == replacement.levels;
}

bool TextureReplace::Upload(Vulkan::Runtime& runtime, Image& image, u64 guest_hash) {
    const auto it = replacements.find(guest_hash);
    if (it == replacements.end()) {
        return false;
    }
    const Replacement& replacement = it->second;
    if (!Matches(replacement, image)) {
        if (warned.insert(guest_hash).second) {
            const DdsFormat* file = FromDxgi(replacement.dxgi);
            const DdsFormat* loaded = FromVk(image.info.pixel_format);
            std::printf("Texture replacement: %016llx: %ux%u %s %u mips does not fit %ux%u %s "
                        "%u mips, skipped\n",
                        static_cast<unsigned long long>(guest_hash), replacement.width,
                        replacement.height, file ? file->name : "?", replacement.levels,
                        image.info.size.width, image.info.size.height,
                        loaded ? loaded->name : "?", image.info.resources.levels);
        }
        return false;
    }
    const DdsFormat* format = FromVk(image.info.pixel_format);
    u64 total = 0;
    for (u32 m = 0; m < replacement.levels; ++m) {
        total += Common::AlignUp(
            MipBytes(*format, std::max(image.info.size.width >> m, 1u),
                     std::max(image.info.size.height >> m, 1u)),
            16);
    }
    const auto staging = runtime.GetStagingPool().Request(total, MemoryType::HostUncached, 16);
    boost::container::small_vector<vk::BufferImageCopy, 16> copies;
    u64 source = 0;
    u64 target = 0;
    for (u32 m = 0; m < replacement.levels; ++m) {
        const u32 width = std::max(image.info.size.width >> m, 1u);
        const u32 height = std::max(image.info.size.height >> m, 1u);
        const u64 size = MipBytes(*format, width, height);
        std::memcpy(staging.mapped + target, replacement.texels.data() + source, size);
        copies.push_back({
            .bufferOffset = staging.offset + target,
            .bufferRowLength = 0,
            .bufferImageHeight = 0,
            .imageSubresource{
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .mipLevel = m,
                .baseArrayLayer = 0,
                .layerCount = 1,
            },
            .imageOffset = {0, 0, 0},
            .imageExtent = {width, height, 1},
        });
        source += size;
        target += Common::AlignUp(size, 16);
    }
    staging.Flush();
    runtime.UploadImage(&image, staging.buffer, copies);
    if (applied.insert(guest_hash).second) {
        std::printf("Texture replacement: %016llx drawn over %ux%u %s (%u mips)\n",
                    static_cast<unsigned long long>(guest_hash), image.info.size.width,
                    image.info.size.height, format->name, replacement.levels);
    }
    return true;
}

void TextureReplace::Dump(Vulkan::Runtime& runtime, Vulkan::Scheduler& scheduler, Image& image,
                          u64 guest_hash) {
    if (!dump || guest_hash == 0 || dumped.contains(guest_hash)) {
        return;
    }
    const ImageInfo& info = image.info;
    if (info.props.is_volume || info.props.is_depth || info.resources.layers != 1) {
        return;
    }
    if (True(image.flags & ImageFlagBits::GpuModified)) {
        return;
    }
    // Other formats are left out: DDS would hold them as RGBA or not at all.
    const DdsFormat* format = FromVk(info.pixel_format);
    if (format == nullptr) {
        return;
    }
    const u32 levels = info.resources.levels;
    if (levels == 0 || levels > 16) {
        return;
    }
    std::array<u64, 16> sizes{};
    std::array<u64, 16> offsets{};
    u64 total = 0;
    u64 texels = 0;
    for (u32 m = 0; m < levels; ++m) {
        sizes[m] = MipBytes(*format, std::max(info.size.width >> m, 1u),
                            std::max(info.size.height >> m, 1u));
        offsets[m] = total;
        total += Common::AlignUp(sizes[m], 16);
        texels += sizes[m];
    }
    if (texels == 0 || total > 512_MB) {
        return;
    }
    const auto staging = runtime.GetStagingPool().Request(total, MemoryType::HostCached, 16);
    boost::container::small_vector<vk::BufferImageCopy, 16> copies;
    for (u32 m = 0; m < levels; ++m) {
        copies.push_back({
            .bufferOffset = staging.offset + offsets[m],
            .bufferRowLength = 0,
            .bufferImageHeight = 0,
            .imageSubresource{
                .aspectMask = vk::ImageAspectFlagBits::eColor,
                .mipLevel = m,
                .baseArrayLayer = 0,
                .layerCount = 1,
            },
            .imageOffset = {0, 0, 0},
            .imageExtent = {std::max(info.size.width >> m, 1u),
                            std::max(info.size.height >> m, 1u), 1},
        });
    }
    runtime.DownloadImage(&image, staging.buffer, copies);
    scheduler.Finish();
    staging.Invalidate();

    const DdsHeader header = MakeDdsHeader(*format, info.size.width, info.size.height, levels);
    const DdsHeaderDx10 dx10{.dxgi = format->dxgi};
    std::vector<u8> data(sizeof(header) + sizeof(dx10) + texels);
    std::memcpy(data.data(), &header, sizeof(header));
    std::memcpy(data.data() + sizeof(header), &dx10, sizeof(dx10));
    u64 at = sizeof(header) + sizeof(dx10);
    for (u32 m = 0; m < levels; ++m) {
        std::memcpy(data.data() + at, staging.mapped + offsets[m], sizes[m]);
        at += sizes[m];
    }

    const std::filesystem::path dir = UserDir() / "texture_dump";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::string path =
        (dir / std::format("{:016x}_{}x{}_{}.dds", guest_hash, info.size.width, info.size.height,
                           format->name))
            .string();
    dumped.insert(guest_hash);
    std::printf("Texture dump: %s\n", path.c_str());
    QueueWrite(std::move(path), std::move(data));
}

void TextureReplace::QueueWrite(std::string path, std::vector<u8> data) {
    {
        std::scoped_lock lock{queue_mutex};
        queue.emplace_back(std::move(path), std::move(data));
        if (!writer.joinable()) {
            writer = std::jthread([this](std::stop_token stop) { WriteLoop(stop); });
        }
    }
    queue_wake.notify_one();
}

void TextureReplace::WriteLoop(std::stop_token stop) {
    std::unique_lock lock{queue_mutex};
    while (true) {
        const bool woken = queue_wake.wait(lock, stop, [this] { return !queue.empty(); });
        if (!woken && queue.empty()) {
            return;
        }
        auto [path, data] = std::move(queue.front());
        queue.pop_front();
        lock.unlock();
        const size_t written = [&] {
            FILE* file = std::fopen(path.c_str(), "wb");
            if (file == nullptr) {
                return size_t{0};
            }
            const size_t size = std::fwrite(data.data(), 1, data.size(), file);
            std::fclose(file);
            return size;
        }();
        if (written != data.size()) {
            std::printf("Texture dump: cannot write %s\n", path.c_str());
        }
        lock.lock();
    }
}

} // namespace VideoCore
