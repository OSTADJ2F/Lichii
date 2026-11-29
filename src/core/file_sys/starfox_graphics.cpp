// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/file_sys/starfox_graphics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <system_error>

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include "common/fs/path_util.h"
#include "core/file_sys/vfs/vfs_vector.h"

namespace FileSys::StarFoxGraphics {
namespace {

// Values and texts come from the game's cvar registrations (main build
// A7730D0F74D168D90422354C8317F76FF78AD938) and its shipped project file. A game value is left
// unknown where the game picks it per platform at run time.
constexpr std::array ShadowSizes{
    Option{512, "512"}, Option{1024, "1024"}, Option{2048, "2048"}, Option{4096, "4096"},
    Option{8192, "8192"},
};
constexpr std::array TerrainTextureSizes{
    Option{4096, "4096"}, Option{8192, "8192"}, Option{16384, "16384"},
};
constexpr std::array Anisotropy{
    Option{0, "Off"}, Option{2, "2x"}, Option{4, "4x"}, Option{8, "8x"}, Option{16, "16x"},
};
constexpr std::array Tonemappers{
    Option{0, "Default"}, Option{1, "Uncharted 2"}, Option{2, "ACES"}, Option{3, "Neutral"},
};
constexpr std::array HdrTonemappers{
    Option{4, "ACES HDR"}, Option{5, "ACES HDR, desaturated"}, Option{6, "Mode 6"},
    Option{7, "Mode 7"},
};

constexpr std::string_view Resolution = "Resolution";
constexpr std::string_view Upscaling = "Upscaling and anti-aliasing";
constexpr std::string_view Shadows = "Shadows";
constexpr std::string_view Lighting = "Lighting";
constexpr std::string_view Occlusion = "Ambient occlusion and reflections";
constexpr std::string_view Atmosphere = "Fog and atmosphere";
constexpr std::string_view Post = "Post-processing";
constexpr std::string_view Hdr = "HDR";
constexpr std::string_view Detail = "Detail and textures";
constexpr std::string_view Effects = "Effects";
constexpr std::string_view Hud = "HUD";

constexpr Setting Toggle(std::string_view key, std::string_view section, std::string_view name,
                         std::string_view description, std::optional<double> game,
                         bool inverted = false) {
    return Setting{.key = key, .section = section, .name = name, .description = description,
                   .kind = Kind::Toggle, .game_value = game, .inverted = inverted};
}
constexpr Setting Integer(std::string_view key, std::string_view section, std::string_view name,
                          std::string_view description, std::optional<double> game, double min,
                          double max, double step = 1, std::string_view unit = {}) {
    return Setting{.key = key, .section = section, .name = name, .description = description,
                   .kind = Kind::Integer, .game_value = game, .min = min, .max = max,
                   .step = step, .unit = unit};
}
constexpr Setting Decimal(std::string_view key, std::string_view section, std::string_view name,
                          std::string_view description, std::optional<double> game, double min,
                          double max, double step, int decimals, std::string_view unit = {}) {
    return Setting{.key = key, .section = section, .name = name, .description = description,
                   .kind = Kind::Decimal, .game_value = game, .min = min, .max = max,
                   .step = step, .decimals = decimals, .unit = unit};
}
constexpr Setting Choice(std::string_view key, std::string_view section, std::string_view name,
                         std::string_view description, std::optional<double> game,
                         std::span<const Option> options) {
    return Setting{.key = key, .section = section, .name = name, .description = description,
                   .kind = Kind::Choice, .game_value = game, .options = options};
}

constexpr std::optional<double> Unknown{};

const std::array Settings{
    // Resolution
    Decimal("render.resolution_scale_console", Resolution, "Render scale (docked)",
            "Resolution of the 3D scene relative to the output, docked. Switch 2 renders at half "
            "resolution and upscales with DLSS; 1.0 renders at full resolution.",
            0.5, 0.25, 2.0, 0.05, 2),
    Decimal("render.resolution_scale_handheld", Resolution, "Render scale (handheld)",
            "Resolution of the 3D scene relative to the output, handheld.", 0.8333, 0.25, 2.0,
            0.05, 2),
    Decimal("render.resolution_scale", Resolution, "Render scale multiplier",
            "Applied on top of the docked or handheld render scale.", Unknown, 0.25, 2.0, 0.05, 2),
    Toggle("render.dynres_enabled", Resolution, "Dynamic resolution",
           "Lowers the render scale when the game measures high GPU times. Under emulation "
           "those times do not match the Switch 2.",
           1),
    Decimal("render.dynres_min_scale_x", Resolution, "Dynamic resolution minimum width",
            "Lowest horizontal scale dynamic resolution may use.", 0.8, 0.25, 1.0, 0.05, 2),
    Decimal("render.dynres_min_scale_y", Resolution, "Dynamic resolution minimum height",
            "Lowest vertical scale dynamic resolution may use.", 0.8, 0.25, 1.0, 0.05, 2),
    Decimal("render.dynres_max_scale_x", Resolution, "Dynamic resolution maximum width",
            "Highest horizontal scale dynamic resolution may use.", 1.0, 0.25, 2.0, 0.05, 2),
    Decimal("render.dynres_max_scale_y", Resolution, "Dynamic resolution maximum height",
            "Highest vertical scale dynamic resolution may use.", 1.0, 0.25, 2.0, 0.05, 2),
    Decimal("render.dynres_min_scale_x_handheld", Resolution,
            "Dynamic resolution minimum width (handheld)",
            "Handheld override of the minimum horizontal scale.", 0.75, 0.25, 1.0, 0.05, 2),
    Decimal("render.dynres_min_scale_y_handheld", Resolution,
            "Dynamic resolution minimum height (handheld)",
            "Handheld override of the minimum vertical scale.", 0.75, 0.25, 1.0, 0.05, 2),
    Toggle("render.width_only_dynres", Resolution, "Dynamic resolution on width only",
           "Scale only the horizontal axis.", 0),
    Decimal("render.vui3d_resolution_scale_console", Resolution, "3D menu render scale (docked)",
            "Resolution of 3D scenes inside menus, docked.", 1.25, 0.25, 2.0, 0.05, 2),
    Decimal("render.vui3d_resolution_scale_handheld", Resolution,
            "3D menu render scale (handheld)", "Resolution of 3D scenes inside menus, handheld.",
            0.8333, 0.25, 2.0, 0.05, 2),

    // Upscaling and anti-aliasing
    Toggle("render.dlss_allowed", Upscaling, "DLSS",
           "The game's DLSS upscaler. Lichii replaces it with FSR 3.1 or NVIDIA DLSS (Graphics "
           "settings).",
           1),
    Integer("render.dlss_preset", Upscaling, "DLSS preset", "The game's preset of 1x-2x DLSS.",
            0, 0, 3),
    Decimal("render.temporal_sharpness", Upscaling, "Temporal sharpness",
            "Sharpness of TAA and DLSS. Higher values favour less blur and ghosting over "
            "anti-aliasing.",
            0.0, 0.0, 1.0, 0.05, 2),
    Decimal("render.temporal_jitter_scale", Upscaling, "Temporal jitter scale",
            "Sub-pixel camera jitter used by TAA and DLSS.", 1.0, 0.0, 2.0, 0.05, 2),
    Decimal("render.upscale_mip_bias_override_scale", Upscaling, "Texture bias when upscaling",
            "Multiplier on the texture detail bias applied while rendering below output "
            "resolution.",
            0.5, 0.0, 2.0, 0.05, 2),
    Toggle("render.aa_allowed", Upscaling, "Anti-aliasing", "Allow anti-aliasing.", 1),
    Toggle("render.taa_allowed", Upscaling, "Temporal anti-aliasing (TAA)",
           "Allow temporal anti-aliasing.", Unknown),
    Toggle("render.fxaa_allowed", Upscaling, "FXAA", "Allow fast approximate anti-aliasing.", 1),
    Toggle("render.smaa_allowed", Upscaling, "SMAA", "Allow SMAA 1x.", 1),

    // Shadows
    Toggle("render.shadows_allowed", Shadows, "Shadows", "Allow shadows.", 1),
    Choice("render.shadow_target_size", Shadows, "Shadow map resolution",
           "Size of one shadow map page. Higher is sharper and uses more video memory.", 2048,
           ShadowSizes),
    Choice("render.shadow_reserve_page_size", Shadows, "Reserved shadow page resolution",
           "Size of the large reserved shadow page.", 4096, ShadowSizes),
    Integer("render.shadow_cascade_max_count", Shadows, "Shadow cascades",
            "Maximum number of sun shadow cascades.", 4, 1, 4),
    Toggle("render.shadow_volume_allowed", Shadows, "High-resolution last cascade",
           "Use shadow fit volumes for a higher-resolution last cascade.", 1),
    Toggle("render.shadow_reserve_fit_volume", Shadows, "Reserve page for fit volumes",
           "Reserve an extra double-size page for shadow fit volumes.", 0),
    Toggle("render.contact_shadows_allowed", Shadows, "Contact shadows",
           "Allow small-scale contact shadows.", Unknown),
    Toggle("render.local_light_shadows_allowed", Shadows, "Local light shadows allowed",
           "Allow shadows from point and spot lights.", Unknown),
    Toggle("render.local_light_shadows_enabled", Shadows, "Local light shadows",
           "Shadows from point and spot lights.", 1),
    Toggle("render.force_min_res_transient_light_shadows", Shadows,
           "Minimum resolution for transient light shadows",
           "Lights marked transient use the smallest shadow maps.", Unknown),

    // Lighting
    Toggle("render.directional_lights_enabled", Lighting, "Sun and directional lights",
           "Directional lights.", 1),
    Toggle("render.area_lights_enabled", Lighting, "Area lights", "Area lights.", Unknown),
    Toggle("render.area_light_fallback_enabled", Lighting, "Area light fallback",
           "Replace distant or disabled area lights with spotlights.", 1),
    Toggle("render.disable_local_lights", Lighting, "Local lights",
           "Point and spot lights in the light grid.", 0, true),
    Toggle("render.disable_local_decals", Lighting, "Decals", "Decals in the light grid.", 0,
           true),
    Toggle("render.disable_local_probes", Lighting, "Light grid reflection probes",
           "Cubemap probes in the light grid.", 0, true),
    Toggle("render.disable_local_givols", Lighting, "Light grid GI volumes",
           "Global illumination volumes in the light grid.", 0, true),
    Toggle("render.local_probes_enabled", Lighting, "Local reflection probes",
           "Local light probes.", Unknown),
    Integer("render.max_probes", Lighting, "Maximum reflection probes",
            "Image-based lighting probes at once.", 64, 16, 256, 16),
    Toggle("render.gi_volumes_enabled", Lighting, "Global illumination volumes",
           "Baked global illumination volumes.", Unknown),

    // Ambient occlusion and reflections
    Toggle("render.ssao_allowed", Occlusion, "Ambient occlusion allowed",
           "Allow screen-space ambient occlusion.", Unknown),
    Toggle("render.ssao_enabled", Occlusion, "Ambient occlusion",
           "Screen-space ambient occlusion.", 1),
    Decimal("render.ssao_scale", Occlusion, "Ambient occlusion resolution",
            "Resolution of the ambient occlusion buffer relative to the render.", Unknown, 0.25,
            1.0, 0.05, 2),
    Toggle("render.planar_reflection_enabled", Occlusion, "Planar reflections",
           "Mirror reflections on flat surfaces.", 1),
    Decimal("render.planar_reflections_resolution_scale", Occlusion,
            "Planar reflection resolution", "Size of the reflection render targets.", 0.5, 0.25,
            1.0, 0.05, 2),
    Toggle("render.planar_reflection_blur_enabled", Occlusion, "Planar reflection blur",
           "Temporal blur on planar reflections.", 0),

    // Fog and atmosphere
    Toggle("render.volumetric_fog_allowed", Atmosphere, "Volumetric fog allowed",
           "Allow volumetric fog.", 1),
    Toggle("render.volumetric_fog_enabled", Atmosphere, "Volumetric fog", "Volumetric fog.", 1),
    Integer("render.volumetric_fog_h", Atmosphere, "Volumetric fog height cells",
            "Vertical cell count of the fog grid. Width follows the aspect ratio.", 50, 16, 192,
            2),
    Integer("render.volumetric_fog_d", Atmosphere, "Volumetric fog depth slices",
            "Depth cell count of the fog grid.", 50, 16, 192, 2),
    Toggle("render.sunshafts_enabled", Atmosphere, "Sun shafts", "Light shafts from the sun.", 1),

    // Post-processing
    Choice("render.tonemap", Post, "Tonemapper (SDR)", "Tone mapping curve for SDR output.", 2,
           Tonemappers),
    Decimal("render.gamma_correction", Post, "Gamma", "Gamma applied to the final image.", 1.0,
            0.5, 2.5, 0.05, 2),
    Toggle("render.bloom_allowed", Post, "Bloom", "Glow around bright areas.", 1),
    Toggle("render.flare_allowed", Post, "Lens flare", "Lens flares.", 1),
    Toggle("render.flare_wide_blur_allowed", Post, "Wide flare blur",
           "Wide blur on lens flares.", 1),
    Toggle("render.dof_allowed", Post, "Depth of field allowed", "Allow depth of field.",
           Unknown),
    Toggle("render.dof_enabled", Post, "Depth of field", "Depth of field blur.", 1),
    Toggle("render.motion_blur_allowed", Post, "Motion blur allowed", "Allow motion blur.",
           Unknown),
    Toggle("render.motion_blur_enabled", Post, "Motion blur", "Motion blur.", 1),
    Toggle("render.radial_blur_allowed", Post, "Radial blur",
           "Radial blur (boost and speed effects).", 1),
    Toggle("render.distortion_enabled", Post, "Screen distortion",
           "Heat haze and shockwave distortion. Turning it back on needs a restart.", Unknown),
    Toggle("render.lit_postprocessing_enabled", Post, "Post-processing on lit materials",
           "Post-processing for lit materials.", 1),

    // HDR
    Choice("render.hdr_tonemap", Hdr, "Tonemapper (HDR)",
           "Tone mapping curve for HDR output. The game uses mode 6; the names of modes 6 and 7 "
           "are not known.",
           6, HdrTonemappers),
    Decimal("render.hdr_paper_white", Hdr, "Paper white",
            "Brightness of white in HDR. The game may replace it with the console's HDR "
            "settings.",
            203, 80, 500, 1, 0, "nits"),
    Decimal("render.hdr_display_max_brightness", Hdr, "Peak brightness",
            "Brightest level the display is expected to reach. The game may replace it with the "
            "console's HDR settings.",
            1000, 100, 10000, 50, 0, "nits"),
    Decimal("render.hdr_display_min_brightness", Hdr, "Black level",
            "Darkest level the display is expected to reach.", 0.0, 0.0, 1.0, 0.005, 3, "nits"),
    Decimal("render.hdr_contrast", Hdr, "HDR contrast",
            "Contrast boost in HDR without changing brightness.", 1.0, 0.5, 2.0, 0.05, 2),
    Toggle("render.hdr_display_ootf", Hdr, "BT.2100 OOTF",
           "Apply the ITU-R BT.2100 OOTF correction before output.", 1),
    Decimal("render.hdr_ui_color_scale", Hdr, "HUD brightness",
            "Scale on HUD and menu colours in HDR.", 1.7, 0.5, 4.0, 0.05, 2),

    // Detail and textures
    Integer("render.lod_bias", Detail, "Model detail bias",
            "Negative values keep detailed models further away; positive values use simpler "
            "ones sooner.",
            0, -4, 4),
    Toggle("render.lod_resolution_scaling_enabled", Detail, "Detail follows resolution",
           "Lower model detail at lower render resolutions.", 1),
    Toggle("render.lod_resolution_use_present", Detail, "Detail uses output resolution",
           "Pick model detail from the output resolution instead of the render resolution.",
           Unknown),
    Toggle("render.cull_far_plane", Detail, "Cull beyond far plane",
           "Skip drawing objects past the camera's far plane.", 1),
    Toggle("render.occlusion_enabled", Detail, "GPU occlusion culling",
           "Skip drawing objects hidden behind others.", Unknown),
    Toggle("render.sampler_anisotropy_allowed", Detail, "Anisotropic filtering allowed",
           "Allow anisotropic texture filtering.", 1),
    Choice("render.sampler_anisotropy_boost", Detail, "Anisotropic filtering",
           "Raise texture filtering to at least this level.", 0, Anisotropy),
    Integer("render.streamer_max_used", Detail, "Texture streaming budget",
            "Memory for streamed textures and models.", 3072, 1024, 8192, 256, "MB"),
    Choice("render.terrain_vtex_size", Detail, "Terrain texture size",
           "Size of the terrain virtual texture.", Unknown, TerrainTextureSizes),
    Decimal("render.terrain_vtex_mip0_distance", Detail, "Terrain full detail distance",
            "Distance within which terrain uses its most detailed texture pages.", 2000, 250,
            20000, 250, 0, "cm"),
    Decimal("render.terrain_vtex_mip1_distance", Detail, "Terrain texture distance",
            "Distance within which terrain uses detailed texture pages at all.", 4000, 500,
            40000, 250, 0, "cm"),
    Toggle("render.terrain_enable_near_shading", Detail, "Terrain near shading",
           "Detailed shading for nearby terrain.", 1),
    Toggle("render.terrain_clutter_enabled", Detail, "Terrain clutter",
           "Procedurally placed rocks and plants on terrain.", 1),

    // Effects
    Toggle("vfx.enabled", Effects, "Particle effects", "Particle systems.", 1),
    Decimal("vfx.quality_level", Effects, "Particle quality",
            "Global particle effect quality, 0 to 1.", Unknown, 0.0, 1.0, 0.05, 2),

    // HUD
    Decimal("render.ui_hud_warp_x_strength", Hud, "HUD curvature (horizontal)",
            "Strength of the HUD's built-in warp across. 0 is flat.", 0.005, 0.0, 0.1, 0.005, 3),
    Decimal("render.ui_hud_warp_y_strength", Hud, "HUD curvature (vertical)",
            "Strength of the HUD's built-in warp down. 0 is flat.", 0.035, 0.0, 0.1, 0.005, 3),
    Toggle("render.ui_3d_distortion_enabled", Hud, "3D HUD distortion",
           "Distortion passes on 3D HUD elements.", 0),
    Toggle("render.ui_dissolve_enabled", Hud, "HUD dissolve", "HUD dissolve effect.", 0),
};

double Clamp(const Setting& setting, double value) {
    if (setting.kind == Kind::Toggle) {
        return value != 0 ? 1 : 0;
    }
    if (setting.kind == Kind::Choice) {
        const auto rounded = static_cast<int>(std::lround(value));
        const auto it = std::ranges::find(setting.options, rounded, &Option::value);
        return it != setting.options.end() ? rounded : std::numeric_limits<double>::quiet_NaN();
    }
    value = std::clamp(value, setting.min, setting.max);
    return setting.kind == Kind::Integer ? std::round(value) : value;
}

} // namespace

std::span<const Setting> Catalog() {
    return Settings;
}

const Setting* Find(std::string_view key) {
    const auto it = std::ranges::find(Settings, key, &Setting::key);
    return it != Settings.end() ? &*it : nullptr;
}

std::filesystem::path StoragePath() {
    return Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "custom" /
           fmt::format("{:016X}_graphics.cvar", TitleId);
}

Values Parse(std::string_view text) {
    Values values;
    const auto json = nlohmann::json::parse(text, nullptr, false);
    if (json.is_discarded() || !json.is_object()) {
        return values;
    }
    for (const auto& [key, value] : json.items()) {
        const Setting* const setting = Find(key);
        if (setting == nullptr || !(value.is_boolean() || value.is_number())) {
            continue;
        }
        const double raw = value.is_boolean() ? (value.get<bool>() ? 1 : 0) : value.get<double>();
        if (!std::isfinite(raw)) {
            continue;
        }
        const double clamped = Clamp(*setting, raw);
        if (!std::isnan(clamped)) {
            values[key] = clamped;
        }
    }
    return values;
}

std::string Serialize(const Values& values) {
    std::string body;
    for (const Setting& setting : Settings) {
        const auto it = values.find(setting.key);
        if (it == values.end()) {
            continue;
        }
        const double value = Clamp(setting, it->second);
        if (std::isnan(value)) {
            continue;
        }
        std::string text;
        switch (setting.kind) {
        case Kind::Toggle:
            text = value != 0 ? "true" : "false";
            break;
        case Kind::Integer:
        case Kind::Choice:
            text = fmt::format("{}", static_cast<s64>(value));
            break;
        case Kind::Decimal:
            // Always with a decimal point, so the game reads it as a float.
            text = fmt::format("{:.6f}", value);
            break;
        }
        body += fmt::format(",\n\t\"{}\": {}", setting.key, text);
    }
    if (body.empty()) {
        return {};
    }
    // The original file's only entry; the game reads it from this file.
    return fmt::format("{{\n\t\"system.is_shipping_build\": true{}\n}}\n", body);
}

Values Load(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return {};
    }
    const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    return Parse(text);
}

bool Save(const Values& values, const std::filesystem::path& path) {
    const std::string text = Serialize(values);
    std::error_code ec;
    if (text.empty()) {
        std::filesystem::remove(path, ec);
        return !ec;
    }
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        return false;
    }
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    return static_cast<bool>(file);
}

VirtualDir MakeRomFSLayer(const std::filesystem::path& path) {
    const std::string text = Serialize(Load(path));
    if (text.empty()) {
        return nullptr;
    }
    std::vector<u8> bytes(text.begin(), text.end());
    auto file = std::make_shared<VectorVfsFile>(std::move(bytes), std::string{OverrideFileName});
    return std::make_shared<VectorVfsDirectory>(std::vector<VirtualFile>{std::move(file)});
}

} // namespace FileSys::StarFoxGraphics
