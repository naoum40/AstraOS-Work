// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include "result.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace computer_use::keys {

// Linux evdev codes, from linux/input-event-codes.h.
inline constexpr uint32_t kKeyLeftCtrl = 29;
inline constexpr uint32_t kKeyLeftShift = 42;
inline constexpr uint32_t kKeyLeftAlt = 56;
inline constexpr uint32_t kKeyLeftMeta = 125;

inline constexpr uint32_t kBtnLeft = 0x110;
inline constexpr uint32_t kBtnRight = 0x111;
inline constexpr uint32_t kBtnMiddle = 0x112;

struct Key
{
    enum class Kind {
        // A key by its position, the same on every layout.
        Code,
        // Whichever key types the keysym on the current layout.
        Sym,
    };

    Kind kind;
    uint32_t value;

    static constexpr Key code(uint32_t c) { return {Kind::Code, c}; }
    static constexpr Key sym(uint32_t s) { return {Kind::Sym, s}; }

    bool operator==(const Key& other) const = default;
};

// The keys of a chord in the order they go down; they come up in reverse.
Result<std::vector<Key>> parseChord(std::string_view chord);

} // namespace computer_use::keys
