// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include "core/file_sys/starfox_graphics.h"
#include "core/file_sys/vfs/vfs.h"

namespace SFG = FileSys::StarFoxGraphics;

TEST_CASE("Star Fox graphics catalog is consistent", "[starfox_graphics]") {
    std::set<std::string_view> keys;
    for (const SFG::Setting& setting : SFG::Catalog()) {
        INFO(setting.key);
        CHECK(keys.insert(setting.key).second);
        CHECK(!setting.name.empty());
        CHECK(!setting.section.empty());
        CHECK(!setting.description.empty());
        if (setting.kind == SFG::Kind::Choice) {
            REQUIRE(!setting.options.empty());
            if (setting.game_value) {
                bool listed = false;
                for (const auto& option : setting.options) {
                    listed |= option.value == *setting.game_value;
                }
                CHECK(listed);
            }
        } else if (setting.kind != SFG::Kind::Toggle) {
            CHECK(setting.min < setting.max);
            CHECK(setting.step > 0);
            if (setting.game_value) {
                CHECK(*setting.game_value >= setting.min);
                CHECK(*setting.game_value <= setting.max);
            }
        }
    }
    CHECK(SFG::Find("render.shadow_target_size") != nullptr);
    CHECK(SFG::Find("render.not_a_setting") == nullptr);
}

TEST_CASE("Star Fox graphics file round-trips in the game's format", "[starfox_graphics]") {
    const SFG::Values values{
        {"render.resolution_scale_console", 1.0},
        {"render.dynres_enabled", 0},
        {"render.shadow_target_size", 4096},
        {"render.lod_bias", -2},
    };
    const std::string text = SFG::Serialize(values);
    const auto json = nlohmann::json::parse(text);
    CHECK(json.at("system.is_shipping_build") == true);
    CHECK(json.at("render.dynres_enabled") == false);
    CHECK(json.at("render.shadow_target_size").is_number_integer());
    CHECK(json.at("render.shadow_target_size") == 4096);
    CHECK(json.at("render.lod_bias") == -2);
    // Floats are written with a decimal point so the game reads a float cvar.
    CHECK(json.at("render.resolution_scale_console").is_number_float());
    CHECK(text.find("\"render.resolution_scale_console\": 1.000000") != std::string::npos);
    CHECK(SFG::Parse(text) == values);
}

TEST_CASE("Star Fox graphics file ignores what the tab cannot show", "[starfox_graphics]") {
    CHECK(SFG::Serialize({}).empty());
    CHECK(SFG::Parse("not json").empty());
    CHECK(SFG::Parse("[1, 2]").empty());
    const auto values = SFG::Parse(R"({
        "system.is_shipping_build": true,
        "render.unknown": 3,
        "render.shadow_target_size": 3000,
        "render.resolution_scale_console": 9.0,
        "render.lod_bias": "high",
        "render.dynres_enabled": false,
        "render.volumetric_fog_h": 97.6
    })");
    // Not a listed shadow size: dropped. Out of range: clamped. Integer: rounded.
    CHECK(values == SFG::Values{{"render.resolution_scale_console", 2.0},
                                {"render.dynres_enabled", 0},
                                {"render.volumetric_fog_h", 98}});
}

TEST_CASE("Star Fox graphics are saved, removed when empty and layered", "[starfox_graphics]") {
    const auto path = std::filesystem::temp_directory_path() / "lichii_starfox_graphics_test.cvar";
    std::filesystem::remove(path);
    CHECK(SFG::MakeRomFSLayer(path) == nullptr);

    REQUIRE(SFG::Save({{"render.ssao_scale", 1.0}}, path));
    CHECK(SFG::Load(path) == SFG::Values{{"render.ssao_scale", 1.0}});
    const auto layer = SFG::MakeRomFSLayer(path);
    REQUIRE(layer != nullptr);
    const auto file = layer->GetFile(SFG::OverrideFileName);
    REQUIRE(file != nullptr);
    const auto bytes = file->ReadAllBytes();
    const auto json = nlohmann::json::parse(bytes.begin(), bytes.end());
    CHECK(json.at("render.ssao_scale") == 1.0);

    REQUIRE(SFG::Save({}, path));
    CHECK(!std::filesystem::exists(path));
    CHECK(SFG::MakeRomFSLayer(path) == nullptr);
}
