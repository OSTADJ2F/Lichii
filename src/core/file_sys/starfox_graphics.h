// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "common/common_types.h"
#include "core/file_sys/vfs/vfs_types.h"

// Star Fox (0400E88025B1A000) graphics settings: the game's own engine settings ("cvars"), set
// from the Star Fox Graphics tab of the game's properties.
//
// The game reads its shipped settings from a project file in data.zip, then the loose
// veclipse_build.cvar at the RomFS root, which overrides the project file (checked in game memory
// for game version 2.0.0). Lichii stores the user's choices in that file's format and lays the file
// over the RomFS when the game starts; only settings the user changed are in it.
namespace FileSys::StarFoxGraphics {

constexpr u64 TitleId = 0x0400E88025B1A000ULL;
/// The RomFS file the game applies after its project settings.
constexpr std::string_view OverrideFileName = "veclipse_build.cvar";

enum class Kind {
    Toggle,  ///< true/false
    Integer, ///< whole number in [min, max]
    Decimal, ///< number in [min, max]
    Choice,  ///< one of the listed whole-number values
};

struct Option {
    int value;
    std::string_view name;
};

struct Setting {
    std::string_view key;         ///< the game's cvar name
    std::string_view section;     ///< group shown in the tab
    std::string_view name;        ///< label shown in the tab
    std::string_view description; ///< tooltip
    Kind kind;
    /// The game's own value on Switch 2, when it is known. Toggles use 0/1.
    std::optional<double> game_value;
    double min = 0;
    double max = 1;
    double step = 1;
    int decimals = 0;
    std::span<const Option> options{};
    std::string_view unit{};
    /// Shown as on when the cvar is false (for the game's "disable_*" cvars).
    bool inverted = false;
};

/// Every setting the tab offers, in display order.
std::span<const Setting> Catalog();
const Setting* Find(std::string_view key);

/// Changed settings by cvar name. Toggles hold 0/1 (the cvar's value, not the inverted label).
using Values = std::map<std::string, double, std::less<>>;

/// Where Lichii keeps the user's choices (in its per-game config folder).
std::filesystem::path StoragePath();

/// Reads the stored file: catalog keys only, values clamped to their range. Malformed text gives
/// an empty result.
Values Parse(std::string_view text);
/// The override file for the given values, or an empty string when there are none.
std::string Serialize(const Values& values);

Values Load(const std::filesystem::path& path = StoragePath());
/// Writes the file, or removes it when there is nothing to override. Returns false on failure.
bool Save(const Values& values, const std::filesystem::path& path = StoragePath());

/// A RomFS layer holding the override file, or nullptr when nothing is changed.
VirtualDir MakeRomFSLayer(const std::filesystem::path& path = StoragePath());

} // namespace FileSys::StarFoxGraphics
