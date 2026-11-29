// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <bit>
#include <optional>
#include <span>

#include "common/common_types.h"
#include "video_core/engines/fermi_2d.h"
#include "video_core/gpu.h"
#include "video_core/textures/texture.h"

// Hyrule Warriors: Age of Imprisonment ends its frame with AMD FSR 1 on compute: an EASU pass
// scales the anti-aliased scene (1600x900 docked) into a 1920x1080 image, an RCAS pass sharpens
// that into another, and a draw stretches the result over the 3840x2160 window. Images only
// compute passes write are never rescaled, so with resolution scaling the scaled-up scene
// (3200x1800 at 2x) was squeezed into 1080p. While the scene is scaled up, EASU is replaced by a
// bilinear 2D engine blit of its input region and RCAS by a copy: the blit scales its destination
// along with its source (TextureCache::BlitImage), so both images keep the scaled resolution.
namespace VideoCommon::HyruleFsr {

/// Both passes read their constants (FsrEasuCon's 16 words, FsrRcasCon's first 2) from the start
/// of a constant buffer (c3 in 1.0.3) and, 16 words in, a flag: 1 squares the result before the
/// store (gamma 2 to linear), which a blit cannot do.
constexpr u32 SquareFlagWord = 16;

/// The region of the EASU input scaled to the whole output, in input pixels.
struct EasuInput {
    u32 x;
    u32 y;
    u32 width;
    u32 height;

    constexpr bool operator==(const EasuInput&) const = default;
};

namespace Detail {
constexpr f32 Abs(f32 value) {
    return value < 0.0f ? -value : value;
}

constexpr bool Near(f32 a, f32 b) {
    const f32 scale = Abs(a) > Abs(b) ? Abs(a) : Abs(b);
    return Abs(a - b) <= scale * 1e-5f + 1e-12f;
}

/// Rounds a non-negative pixel count or offset that must be whole.
constexpr std::optional<u32> WholePixels(f32 value) {
    if (!(value > -0.05f) || value > 65536.0f) {
        return std::nullopt;
    }
    const f32 rounded = static_cast<f32>(static_cast<u32>(value + 0.5f));
    if (Abs(value - rounded) > 0.05f) {
        return std::nullopt;
    }
    return static_cast<u32>(rounded);
}

constexpr f32 HalfToFloat(u16 half) {
    const u32 exponent = (half >> 10) & 0x1f;
    const u32 mantissa = half & 0x3ff;
    f32 value{};
    if (exponent == 0) {
        value = static_cast<f32>(mantissa) / 16777216.0f;
    } else if (exponent == 31) {
        return -1.0f; // Not a sharpness.
    } else {
        value = 1.0f + static_cast<f32>(mantissa) / 1024.0f;
        for (u32 i = 15; i < exponent; ++i) {
            value *= 2.0f;
        }
        for (u32 i = exponent; i < 15; ++i) {
            value *= 0.5f;
        }
    }
    return (half & 0x8000) != 0 ? -value : value;
}
} // namespace Detail

/// The input region of an EASU pass from its constants (FsrEasuCon, or FsrEasuConOffset with a
/// whole-pixel offset), or nullopt when they are not EASU constants for an input and output of
/// these sizes.
constexpr std::optional<EasuInput> ParseEasu(std::span<const u32, 16> words, u32 input_width,
                                             u32 input_height, u32 output_width,
                                             u32 output_height) {
    using Detail::Near;
    std::array<f32, 16> con{};
    for (size_t i = 0; i < con.size(); ++i) {
        con[i] = std::bit_cast<f32>(words[i]);
    }
    // con1-con3: the reciprocal input size and the tap offsets made from it.
    const f32 rcp_x = con[4];
    const f32 rcp_y = con[5];
    if (!(rcp_x > 0.0f && rcp_y > 0.0f) || !Near(con[6], rcp_x) || !Near(con[7], -rcp_y) ||
        !Near(con[8], -rcp_x) || !Near(con[9], 2.0f * rcp_y) || !Near(con[10], rcp_x) ||
        !Near(con[11], 2.0f * rcp_y) || con[12] != 0.0f || !Near(con[13], 4.0f * rcp_y)) {
        return std::nullopt;
    }
    const auto input_x = Detail::WholePixels(1.0f / rcp_x);
    const auto input_y = Detail::WholePixels(1.0f / rcp_y);
    if (input_x != input_width || input_y != input_height || output_width == 0 ||
        output_height == 0) {
        return std::nullopt;
    }
    // con0: the input region's size over the output size, and the half-pixel offset plus the
    // region's origin.
    if (!(con[0] > 0.0f && con[1] > 0.0f)) {
        return std::nullopt;
    }
    const auto width = Detail::WholePixels(con[0] * static_cast<f32>(output_width));
    const auto height = Detail::WholePixels(con[1] * static_cast<f32>(output_height));
    const auto x = Detail::WholePixels(con[2] - (0.5f * con[0] - 0.5f));
    const auto y = Detail::WholePixels(con[3] - (0.5f * con[1] - 0.5f));
    if (!width || !height || !x || !y || *width == 0 || *height == 0 ||
        *x + *width > input_width || *y + *height > input_height) {
        return std::nullopt;
    }
    return EasuInput{.x = *x, .y = *y, .width = *width, .height = *height};
}

/// Whether these are FsrRcasCon's first words: the sharpness (a scale in (0, 1]) and the same
/// as two halves.
constexpr bool IsRcas(std::span<const u32, 2> words) {
    const f32 sharpness = std::bit_cast<f32>(words[0]);
    const u16 low = static_cast<u16>(words[1]);
    const u16 high = static_cast<u16>(words[1] >> 16);
    if (!(sharpness > 0.0f && sharpness <= 1.0f) || low != high) {
        return false;
    }
    const f32 half = Detail::HalfToFloat(low);
    return Detail::Abs(half - sharpness) <= sharpness * (1.0f / 1024.0f);
}

/// Both passes write 16x16 pixels per group: whether the grid covers exactly this image.
constexpr bool GridCovers(u32 grid_x, u32 grid_y, u32 grid_z, u32 width, u32 height) {
    return grid_z == 1 && grid_x == (width + 15) / 16 && grid_y == (height + 15) / 16;
}

/// The 2D engine format that reads a texture as the pass samples it (`sampled`, sRGB decoded
/// where the descriptor asks) or stores it (surface stores never encode), or nullopt for a
/// descriptor a 2D surface can't stand for.
inline std::optional<Tegra::RenderTargetFormat> BlitFormat(const Tegra::Texture::TICEntry& tic,
                                                          bool sampled) {
    using Tegra::RenderTargetFormat;
    using Tegra::Texture::ComponentType;
    using Tegra::Texture::SwizzleSource;
    using Tegra::Texture::TextureFormat;
    using Tegra::Texture::TextureType;
    if (!tic.IsBlockLinear() || tic.Address() == 0 || tic.Width() == 0 || tic.Height() == 0 ||
        tic.Depth() != 1 || tic.msaa_mode != Tegra::Texture::MsaaMode::Msaa1x1 ||
        (tic.texture_type != TextureType::Texture2D &&
         tic.texture_type != TextureType::Texture2DNoMipmap) ||
        tic.x_source != SwizzleSource::R || tic.y_source != SwizzleSource::G ||
        tic.z_source != SwizzleSource::B) {
        return std::nullopt;
    }
    const auto rgb_are = [&](ComponentType type) {
        return tic.r_type == type && tic.g_type == type && tic.b_type == type;
    };
    const bool decode_srgb = sampled && tic.srgb_conversion != 0;
    switch (tic.format) {
    case TextureFormat::R16G16B16A16:
        if (rgb_are(ComponentType::FLOAT) && !decode_srgb) {
            return RenderTargetFormat::R16G16B16A16_FLOAT;
        }
        break;
    case TextureFormat::B10G11R11:
        if (rgb_are(ComponentType::FLOAT) && !decode_srgb) {
            return RenderTargetFormat::B10G11R11_FLOAT;
        }
        break;
    case TextureFormat::A8B8G8R8:
        if (rgb_are(ComponentType::UNORM)) {
            return decode_srgb ? RenderTargetFormat::A8B8G8R8_SRGB
                               : RenderTargetFormat::A8B8G8R8_UNORM;
        }
        break;
    case TextureFormat::A2B10G10R10:
        if (rgb_are(ComponentType::UNORM) && !decode_srgb) {
            return RenderTargetFormat::A2B10G10R10_UNORM;
        }
        break;
    default:
        break;
    }
    return std::nullopt;
}

/// The whole of a 2D texture as a 2D engine surface, or nullopt as for BlitFormat.
inline std::optional<Tegra::Engines::Fermi2D::Surface> BlitSurface(
    const Tegra::Texture::TICEntry& tic, bool sampled) {
    using Tegra::Engines::Fermi2D;
    const auto format = BlitFormat(tic, sampled);
    if (!format) {
        return std::nullopt;
    }
    Fermi2D::Surface surface{};
    surface.format = *format;
    surface.linear = Fermi2D::MemoryLayout::BlockLinear;
    surface.block_width.Assign(tic.block_width);
    surface.block_height.Assign(tic.block_height);
    surface.block_depth.Assign(tic.block_depth);
    surface.depth = 1;
    surface.width = tic.Width();
    surface.height = tic.Height();
    surface.addr_upper = static_cast<u32>(tic.Address() >> 32);
    surface.addr_lower = static_cast<u32>(tic.Address());
    return surface;
}

} // namespace VideoCommon::HyruleFsr
