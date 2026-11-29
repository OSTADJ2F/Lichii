// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <bit>
#include <cmath>

#include <catch2/catch_test_macros.hpp>

#include "video_core/hyrule_fsr.h"

using namespace VideoCommon::HyruleFsr;

namespace {

u32 Bits(f32 value) {
    return std::bit_cast<u32>(value);
}

// ffx_fsr1.h FsrEasuConOffset (FsrEasuCon with a zero offset).
std::array<u32, 16> EasuCon(f32 viewport_x, f32 viewport_y, f32 input_x, f32 input_y,
                            f32 output_x, f32 output_y, f32 offset_x = 0.0f,
                            f32 offset_y = 0.0f) {
    return {
        Bits(viewport_x * (1.0f / output_x)),
        Bits(viewport_y * (1.0f / output_y)),
        Bits(0.5f * viewport_x * (1.0f / output_x) - 0.5f + offset_x),
        Bits(0.5f * viewport_y * (1.0f / output_y) - 0.5f + offset_y),
        Bits(1.0f / input_x),
        Bits(1.0f / input_y),
        Bits(1.0f * (1.0f / input_x)),
        Bits(-1.0f * (1.0f / input_y)),
        Bits(-1.0f * (1.0f / input_x)),
        Bits(2.0f * (1.0f / input_y)),
        Bits(1.0f * (1.0f / input_x)),
        Bits(2.0f * (1.0f / input_y)),
        Bits(0.0f * (1.0f / input_x)),
        Bits(4.0f * (1.0f / input_y)),
        0,
        0,
    };
}

// Round to nearest for normal halves, as FsrRcasCon's AU1_AH2_AF2 packs them.
u16 ToHalf(f32 value) {
    int exponent{};
    const f32 fraction = std::frexp(value, &exponent); // value = fraction * 2^exponent, [0.5, 1)
    const u32 mantissa = static_cast<u32>(std::lround((fraction * 2.0f - 1.0f) * 1024.0f));
    return static_cast<u16>(((exponent - 1 + 15) << 10) + mantissa);
}

std::array<u32, 2> RcasCon(f32 stops) {
    const f32 sharpness = std::exp2(-stops);
    const u16 half = ToHalf(sharpness);
    return {Bits(sharpness), u32{half} | (u32{half} << 16)};
}

Tegra::Texture::TICEntry Tic(Tegra::Texture::TextureFormat format,
                             Tegra::Texture::ComponentType type, u32 width, u32 height,
                             bool srgb = false) {
    using namespace Tegra::Texture;
    TICEntry tic{};
    tic.format.Assign(format);
    tic.r_type.Assign(type);
    tic.g_type.Assign(type);
    tic.b_type.Assign(type);
    tic.a_type.Assign(type);
    tic.x_source.Assign(SwizzleSource::R);
    tic.y_source.Assign(SwizzleSource::G);
    tic.z_source.Assign(SwizzleSource::B);
    tic.w_source.Assign(SwizzleSource::A);
    tic.address_low = 0x6a710000U;
    tic.address_high.Assign(0x81);
    tic.header_version.Assign(TICHeaderVersion::BlockLinear);
    tic.block_height.Assign(4);
    tic.width_minus_one.Assign(width - 1);
    tic.height_minus_1.Assign(height - 1);
    tic.srgb_conversion.Assign(srgb ? 1 : 0);
    tic.texture_type.Assign(TextureType::Texture2D);
    return tic;
}

} // Anonymous namespace

TEST_CASE("Hyrule Warriors FSR: EASU constants give the input region",
          "[video_core][hyrule_fsr]") {
    // Docked: the 1600x900 scene into the 1920x1080 EASU output.
    const auto docked = EasuCon(1600, 900, 1600, 900, 1920, 1080);
    CHECK(ParseEasu(docked, 1600, 900, 1920, 1080) ==
          EasuInput{.x = 0, .y = 0, .width = 1600, .height = 900});
    // Handheld or dynamic resolution: part of the input.
    const auto part = EasuCon(1280, 720, 1600, 900, 1920, 1080);
    CHECK(ParseEasu(part, 1600, 900, 1920, 1080) ==
          EasuInput{.x = 0, .y = 0, .width = 1280, .height = 720});
    const auto offset = EasuCon(1280, 720, 1600, 900, 1920, 1080, 16, 8);
    CHECK(ParseEasu(offset, 1600, 900, 1920, 1080) ==
          EasuInput{.x = 16, .y = 8, .width = 1280, .height = 720});
}

TEST_CASE("Hyrule Warriors FSR: other constants are not EASU's", "[video_core][hyrule_fsr]") {
    const auto docked = EasuCon(1600, 900, 1600, 900, 1920, 1080);
    // The constants are for another input or output.
    CHECK_FALSE(ParseEasu(docked, 3200, 1800, 1920, 1080));
    CHECK_FALSE(ParseEasu(docked, 1600, 900, 0, 0));
    // A region past the input.
    CHECK_FALSE(ParseEasu(EasuCon(1600, 900, 1600, 900, 1920, 1080, 4, 0), 1600, 900, 1920,
                          1080));
    // A fractional offset.
    CHECK_FALSE(ParseEasu(EasuCon(1280, 720, 1600, 900, 1920, 1080, 0.5f, 0), 1600, 900, 1920,
                          1080));
    // Any tap offset that doesn't follow from the input size.
    for (size_t word = 4; word < 14; ++word) {
        auto broken = docked;
        broken[word] = Bits(std::bit_cast<f32>(broken[word]) * 1.5f + 0.001f);
        CHECK_FALSE(ParseEasu(broken, 1600, 900, 1920, 1080));
    }
    const std::array<u32, 16> zeros{};
    CHECK_FALSE(ParseEasu(zeros, 1600, 900, 1920, 1080));
}

TEST_CASE("Hyrule Warriors FSR: RCAS constants are the sharpness twice",
          "[video_core][hyrule_fsr]") {
    for (const f32 stops : {0.0f, 0.2f, 0.25f, 1.0f, 2.0f}) {
        CHECK(IsRcas(RcasCon(stops)));
    }
    auto halves_differ = RcasCon(0.25f);
    halves_differ[1] ^= 0x10000;
    CHECK_FALSE(IsRcas(halves_differ));
    auto half_off = RcasCon(0.25f);
    half_off[1] += 0x00400040;
    CHECK_FALSE(IsRcas(half_off));
    CHECK_FALSE(IsRcas(std::array<u32, 2>{0, 0}));
    CHECK_FALSE(IsRcas(std::array<u32, 2>{Bits(1.5f), 0x3e003e00}));
    // EASU's first words aren't RCAS's.
    const auto easu = EasuCon(1600, 900, 1600, 900, 1920, 1080);
    CHECK_FALSE(IsRcas(std::array<u32, 2>{easu[0], easu[1]}));
}

TEST_CASE("Hyrule Warriors FSR: the grid covers the output in 16x16 tiles",
          "[video_core][hyrule_fsr]") {
    CHECK(GridCovers(120, 68, 1, 1920, 1080));
    CHECK_FALSE(GridCovers(120, 67, 1, 1920, 1080));
    CHECK_FALSE(GridCovers(240, 68, 1, 1920, 1080));
    CHECK_FALSE(GridCovers(120, 68, 2, 1920, 1080));
}

TEST_CASE("Hyrule Warriors FSR: blits read and store as the passes do",
          "[video_core][hyrule_fsr]") {
    using Tegra::RenderTargetFormat;
    using namespace Tegra::Texture;
    // The RenoDX Compositor patch: RGBA16F throughout.
    const auto half_float = Tic(TextureFormat::R16G16B16A16, ComponentType::FLOAT, 1600, 900);
    CHECK(BlitFormat(half_float, true) == RenderTargetFormat::R16G16B16A16_FLOAT);
    CHECK(BlitFormat(half_float, false) == RenderTargetFormat::R16G16B16A16_FLOAT);
    // RGBA8 sampled through an sRGB descriptor decodes; surface stores never encode.
    const auto srgb = Tic(TextureFormat::A8B8G8R8, ComponentType::UNORM, 1600, 900, true);
    CHECK(BlitFormat(srgb, true) == RenderTargetFormat::A8B8G8R8_SRGB);
    CHECK(BlitFormat(srgb, false) == RenderTargetFormat::A8B8G8R8_UNORM);
    const auto unorm = Tic(TextureFormat::A8B8G8R8, ComponentType::UNORM, 1920, 1080);
    CHECK(BlitFormat(unorm, true) == RenderTargetFormat::A8B8G8R8_UNORM);

    const auto surface = BlitSurface(half_float, true);
    REQUIRE(surface);
    CHECK(surface->Address() == half_float.Address());
    CHECK(surface->width == 1600);
    CHECK(surface->height == 900);
    CHECK(surface->block_height == 4);
    CHECK(surface->linear == Tegra::Engines::Fermi2D::MemoryLayout::BlockLinear);

    auto pitch = half_float;
    pitch.header_version.Assign(TICHeaderVersion::Pitch);
    CHECK_FALSE(BlitFormat(pitch, true));
    auto swizzled = unorm;
    swizzled.x_source.Assign(SwizzleSource::B);
    swizzled.z_source.Assign(SwizzleSource::R);
    CHECK_FALSE(BlitFormat(swizzled, true));
    auto array = half_float;
    array.texture_type.Assign(TextureType::Texture2DArray);
    CHECK_FALSE(BlitFormat(array, true));
    CHECK_FALSE(BlitFormat(Tic(TextureFormat::R16G16B16A16, ComponentType::UNORM, 64, 64), true));
    CHECK_FALSE(BlitFormat(Tic(TextureFormat::R32G32B32A32, ComponentType::FLOAT, 64, 64), true));
}
