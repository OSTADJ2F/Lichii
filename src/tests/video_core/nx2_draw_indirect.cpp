// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <utility>
#include <vector>
#include <catch2/catch_test_macros.hpp>

#include "common/common_types.h"
#include "video_core/macro_turing.h"
#include "video_core/nx2_draw_indirect_macro.h"

namespace {

namespace DrawIndirect = Tegra::Nx2DrawIndirect;

/// The macro's code at `start`, as the guest uploads it there.
std::vector<u32> CodeAt(u32 start) {
    std::vector<u32> code(static_cast<size_t>(start) * 3, 0);
    code.insert(code.end(), DrawIndirect::DrawArraysIndirectCode.begin(),
                DrawIndirect::DrawArraysIndirectCode.end());
    return code;
}

/// What a call writes, in order.
std::vector<std::pair<u32, u32>> Run(u32 start, std::vector<u32> parameters) {
    const auto code = CodeAt(start);
    Tegra::TuringMacroInterpreter interpreter;
    std::vector<std::pair<u32, u32>> writes;
    const auto result = interpreter.Execute(
        code, start, parameters, [](u32) { return 0U; },
        [&writes](u32 method, u32 value) {
            writes.emplace_back(method, value);
            return true;
        });
    REQUIRE(result.success);
    return writes;
}

constexpr u32 VertexFirst = 0x35d;
constexpr u32 VertexCount = 0x35e;
constexpr u32 BaseInstance = 0x50e;
constexpr u32 CbOffset = 0x8e3;
constexpr u32 CbData = 0x8e4;
constexpr u32 DrawEnd = 0x585;
constexpr u32 DrawBegin = 0x586;

} // Anonymous namespace

TEST_CASE("Draw indirect macro: Hyrule Warriors' DrawArraysIndirect is recognized anywhere",
          "[video_core][macro]") {
    CHECK(DrawIndirect::IsDrawArraysIndirect(CodeAt(0x1d2), 0x1d2));
    CHECK(DrawIndirect::IsDrawArraysIndirect(CodeAt(0), 0));
    auto changed = CodeAt(0);
    changed[3 * 1 + 1] ^= 1; // Another method in its second instruction
    CHECK_FALSE(DrawIndirect::IsDrawArraysIndirect(changed, 0));
    CHECK_FALSE(DrawIndirect::IsDrawArraysIndirect(CodeAt(0), 9)); // Past the code
}

TEST_CASE("Draw indirect macro: a call is the indirect command it is given",
          "[video_core][macro]") {
    // draw.begin (topology 7), vertex count 6, 3 instances, first vertex 2, base instance 9.
    const auto writes = Run(0x1d2, {7, 6, 3, 2, 9});
    // The base instance reaches the driver constant buffer at 0x644 before the first draw.
    std::vector<std::pair<u32, u32>> before_draw;
    for (const auto& write : writes) {
        if (write.first == DrawBegin) {
            break;
        }
        before_draw.push_back(write);
    }
    const auto has = [](const auto& list, u32 method, u32 value) {
        for (const auto& write : list) {
            if (write.first == method && write.second == value) {
                return true;
            }
        }
        return false;
    };
    CHECK(has(before_draw, BaseInstance, 9));
    CHECK(has(before_draw, CbOffset, DrawIndirect::BaseInstanceOffset));
    CHECK(has(before_draw, CbData, 9));
    // One draw per instance, each with the command's vertices; the topology on the first.
    u32 draws = 0;
    for (size_t i = 0; i < writes.size(); ++i) {
        if (writes[i].first == DrawBegin) {
            if (draws == 0) {
                CHECK(DrawIndirect::Topology(writes[i].second) == 7);
            }
            ++draws;
        }
    }
    CHECK(draws == 3);
    CHECK(has(writes, VertexFirst, 2));
    CHECK(has(writes, VertexCount, 6));
    CHECK(has(writes, DrawEnd, 0));
    // It ends with the base instance back at 0, in the register and the constant buffer.
    REQUIRE(writes.size() >= 3);
    const auto tail = std::vector(writes.end() - 3, writes.end());
    CHECK(tail[0] == std::pair{BaseInstance, 0U});
    CHECK(tail[1] == std::pair{CbOffset, DrawIndirect::BaseInstanceOffset});
    CHECK(tail[2] == std::pair{CbData, 0U});
}
