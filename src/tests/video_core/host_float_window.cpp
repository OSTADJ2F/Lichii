// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "video_core/host_float_window.h"

namespace HostFloat = VideoCore::HostFloatWindow;

TEST_CASE("The RenoDX window upgrade needs Wonder and its add-on turned on", "[host_float_window]") {
    const std::string key{"+RenoDX Compositor (built-in)"};
    const std::array<std::string, 2> on{"Other", key};
    const std::array<std::string, 1> off{"Other"};
    REQUIRE(HostFloat::IsEnabled(HostFloat::WonderProgramId, on, key));
    REQUIRE_FALSE(HostFloat::IsEnabled(HostFloat::WonderProgramId, off, key));
    REQUIRE_FALSE(HostFloat::IsEnabled(0x04003F40232DE000ULL, on, key));
}

TEST_CASE("Only display-sized buffers are windows", "[host_float_window]") {
    REQUIRE(HostFloat::IsWindowSize(1920, 1080));
    REQUIRE(HostFloat::IsWindowSize(3840, 2160));
    REQUIRE_FALSE(HostFloat::IsWindowSize(640, 360));
    REQUIRE_FALSE(HostFloat::IsWindowSize(1920, 360));
}

TEST_CASE("Window buffers are found by address until the last copy is removed",
          "[host_float_window]") {
    auto& registry = HostFloat::Registry::Instance();
    registry.Clear();
    REQUIRE(registry.Empty());
    REQUIRE(registry.Add({0x1000, 1920, 1080}));
    REQUIRE_FALSE(registry.Add({0x1000, 1920, 1080}));
    REQUIRE(registry.Add({0x9000, 1920, 1080}));
    REQUIRE(registry.Find(0x1000)->width == 1920);
    REQUIRE_FALSE(registry.Find(0x2000));
    registry.Remove(0x1000);
    REQUIRE(registry.Find(0x1000));
    registry.Remove(0x1000);
    REQUIRE_FALSE(registry.Find(0x1000));
    registry.Clear();
    REQUIRE(registry.Empty());
}

TEST_CASE("Only window-sized targets are the main scene and the gate is explicit",
          "[host_float_window]") {
    REQUIRE(HostFloat::IsSceneTarget(1920, 1080));
    REQUIRE_FALSE(HostFloat::IsSceneTarget(960, 540));
    REQUIRE_FALSE(HostFloat::IsSceneTarget(14, 14));
    auto& registry = HostFloat::Registry::Instance();
    registry.Clear();
    REQUIRE_FALSE(registry.GateOpen());
    registry.SetGate(true);
    REQUIRE(registry.GateOpen());
    registry.Clear();
    REQUIRE_FALSE(registry.GateOpen());
}
