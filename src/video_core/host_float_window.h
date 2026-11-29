// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <atomic>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"

// Super Mario Bros. Wonder (Switch 1) creates its window as RGBA8 and its NVN rejects an RGBA16F
// one. With the "RenoDX Compositor (built-in)" add-on on, the host keeps the window's guest layout
// (RGBA8) but backs it with an RGBA16F image, so HDR values the RenoDX add-on writes survive to the
// presenter. Display buffers are recorded when the guest hands them to the buffer queue; the
// texture cache and the pipeline cache look draw targets up here by device address.
//
// The main scene colour buffer (guest B10G11R11_UFLOAT, at least window-sized) is backed by an
// RGBA16F host image under the same gate, so it keeps HDR values and negative scRGB. It is found
// by format and size instead of by address; see IsSceneTarget.
namespace VideoCore::HostFloatWindow {

inline constexpr u64 WonderProgramId = 0x010015100B514000ULL;
inline constexpr std::string_view AddonName = "RenoDX Compositor (built-in)";
/// Nits per 1.0 of the scRGB image the add-on writes.
inline constexpr u16 NitsPerUnit = 80;
/// Smaller buffers are not the game window.
inline constexpr u32 MinWidth = 1280;
inline constexpr u32 MinHeight = 720;

struct Window {
    DAddr address{};
    u32 width{};
    u32 height{};
};

/// `enabled_key` is what Add-Ons stores for the add-on turned on (FileSys::EnabledAddonKey).
[[nodiscard]] inline bool IsEnabled(u64 program_id, std::span<const std::string> addons,
                                    std::string_view enabled_key) {
    return program_id == WonderProgramId &&
           std::ranges::find(addons, enabled_key) != addons.end();
}

[[nodiscard]] inline bool IsWindowSize(u32 width, u32 height) {
    return width >= MinWidth && height >= MinHeight;
}

/// The main scene colour buffer: window-sized, guest B10G11R11_UFLOAT (checked by the caller).
[[nodiscard]] inline bool IsSceneTarget(u32 width, u32 height) {
    return IsWindowSize(width, height);
}

class Registry {
public:
    [[nodiscard]] static Registry& Instance() {
        static Registry instance;
        return instance;
    }

    /// Returns true when the address was not recorded yet.
    bool Add(const Window& window) {
        std::scoped_lock lock{mutex};
        const bool known = std::ranges::any_of(
            windows, [&](const Window& w) { return w.address == window.address; });
        windows.push_back(window);
        return !known;
    }

    void Remove(DAddr address) {
        std::scoped_lock lock{mutex};
        const auto it = std::ranges::find(windows, address, &Window::address);
        if (it != windows.end()) {
            windows.erase(it);
        }
    }

    [[nodiscard]] std::optional<Window> Find(DAddr address) const {
        std::scoped_lock lock{mutex};
        const auto it = std::ranges::find(windows, address, &Window::address);
        return it != windows.end() ? std::optional{*it} : std::nullopt;
    }

    /// Whether the title and add-on gate is open; the guest buffer queue sets it as buffers are
    /// created, before the game renders.
    void SetGate(bool open) {
        gate.store(open, std::memory_order_relaxed);
    }

    [[nodiscard]] bool GateOpen() const {
        return gate.load(std::memory_order_relaxed);
    }

    [[nodiscard]] bool Empty() const {
        std::scoped_lock lock{mutex};
        return windows.empty();
    }

    void Clear() {
        std::scoped_lock lock{mutex};
        windows.clear();
        gate.store(false, std::memory_order_relaxed);
    }

private:
    std::atomic<bool> gate{};
    mutable std::mutex mutex;
    std::vector<Window> windows;
};

} // namespace VideoCore::HostFloatWindow
