// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstdint>
#include <span>

#include "common/common_types.h"
#include "video_core/macro_turing.h"

// The Switch 2 driver's DrawArraysIndirect 3D macro (Turing ISA): a call's parameters are the
// draw.begin word, then the four words of a VkDrawIndirectCommand: vertex count, instance count,
// first vertex, base instance. It writes the base instance to global_base_instance_index and to
// the driver constant buffer at 0x644, loops over the instances (draw.begin, vertex_buffer.first,
// vertex_buffer.count, draw.end) and resets both to 0.
//
// Hyrule Warriors: Age of Imprisonment's particles call it with the four words in a command list
// a compute dispatch writes (~700 calls a second in fights). Run as written, the split GPU thread's
// front has to wait for the host GPU to run that dispatch and copy the words back before it can
// parse the call: 3-4 s of every 10 s in fights. Nx2DrawIndirect takes those calls over: the back
// draws them with vkCmdDrawIndirect from the list's own memory, which the buffer cache holds on
// the host GPU, and the front never reads the words.
namespace Tegra::Nx2DrawIndirect {

/// The macro's code hash (TuringMacroInterpreter::CodeHash), as the list macro trace names it.
inline constexpr u64 DrawArraysIndirectHash = 0x503b615eb823efa9ULL;

/// Its code, as Hyrule Warriors: Age of Imprisonment uploads it (at 0x1d2): code[pc * 3],
/// code[pc * 3 + 1], code[pc * 3 + 2] per instruction, from the macro's start.
inline constexpr std::array<u32, 27> DrawArraysIndirectCode{
    0x00000003, 0x1d100000, 0x31c18300, 0x00940003, 0x18c000d7, 0x71c08300, 0x0c74638f,
    0x18c00143, 0xb1c00300, 0x20c01913, 0x00c00001, 0x301c5f00, 0x2c340d7b, 0x02c00161,
    0xb03c0300, 0x01140003, 0x18c00161, 0x718c0300, 0x00000007, 0x18c01a10, 0x3431c300,
    0x0d14638f, 0x18c00143, 0xb18c0301, 0x60a00003, 0x18c00191, 0x318c0300,
};

/// The driver constant buffer word the macro writes the base instance to (bank 0, with
/// const_buffer.offset; the base vertex is at 0x640).
inline constexpr u32 BaseInstanceOffset = 0x644;
/// The parameters a call takes: draw.begin, then the indirect command.
inline constexpr u32 CallParameters = 5;
inline constexpr u32 CommandWords = 4;

/// Whether the macro at `start` is DrawArraysIndirect. Hashing walks the code a call can run:
/// callers keep the answer per code generation and start.
[[nodiscard]] inline bool IsDrawArraysIndirect(std::span<const u32> code, u32 start) {
    if (static_cast<size_t>(start) * 3 >= code.size()) {
        return false;
    }
    const auto effects = TuringMacroInterpreter::AnalyzeEffects(code, start);
    return TuringMacroInterpreter::CodeHash(code, start, effects) == DrawArraysIndirectHash;
}

/// A call's primitive topology: draw.begin's low 16 bits (the instance flags above them are for
/// the instances after the first, which an instanced draw makes itself).
[[nodiscard]] constexpr u32 Topology(u32 draw_begin) {
    return draw_begin & 0xffff;
}

} // namespace Tegra::Nx2DrawIndirect
