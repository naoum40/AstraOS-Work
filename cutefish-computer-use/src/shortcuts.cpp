// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

// The session's keyboard shortcuts, from the compositor's
// org.cutefish.Shortcuts1, written as the chords press_keys takes.

#include "shortcuts.h"

#include <base/json.h>
#include <base/strings.h>

#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace computer_use::shortcuts {

namespace {

namespace json = cutefish::base::json;
namespace strings = cutefish::base::strings;

// Accelerator modifier bits (the compositor's ui::EventFlags subset).
constexpr uint64_t kShift = 1ull << 0;
constexpr uint64_t kControl = 1ull << 1;
constexpr uint64_t kAlt = 1ull << 2;
constexpr uint64_t kMeta = 1ull << 3;

std::string_view conventionText(std::string_view convention)
{
    if (convention == "command") {
        return "The shortcut key is Command, which press_keys calls super. Applications "
               "get super and ctrl both as Ctrl: super+c copies, super+v pastes, super+z undoes. "
               "In a terminal super+c and super+v copy and paste, and ctrl+c interrupts.";
    }
    return "The shortcut key is Ctrl: applications use ctrl+c, ctrl+v and ctrl+z; "
           "terminals copy and paste with ctrl+shift+c and ctrl+shift+v.";
}

std::optional<std::string> chord(const json::Value& accelerator)
{
    const json::Value& keyValue = accelerator["keyName"];
    if (!keyValue.isString())
        return std::nullopt;
    const std::string key = keyValue.toString();
    if (key.empty())
        return std::nullopt;

    const json::Value& modifiersValue = accelerator["modifiers"];
    if (!modifiersValue.isNumber())
        return std::nullopt;
    const double rawModifiers = modifiersValue.toDouble();
    if (!std::isfinite(rawModifiers) || rawModifiers < 0.0 || rawModifiers != std::trunc(rawModifiers))
        return std::nullopt;
    const uint64_t modifiers = static_cast<uint64_t>(rawModifiers);

    // A release shortcut is a modifier tapped on its own.
    const json::Value& keyState = accelerator["keyState"];
    if (keyState.isString() && keyState.toString() == "released")
        return strings::toAsciiLower(key) + " (tapped alone)";

    std::vector<std::string_view> parts;
    constexpr std::pair<uint64_t, std::string_view> kModifiers[] = {
        {kControl, "ctrl"},
        {kAlt, "alt"},
        {kShift, "shift"},
        {kMeta, "super"},
    };
    for (const auto& [bit, name] : kModifiers) {
        if ((modifiers & bit) != 0)
            parts.push_back(name);
    }
    parts.push_back(key);
    return strings::join(parts, "+");
}

} // namespace

std::string describe(std::string_view convention, std::string_view accelerators)
{
    std::vector<std::string> lines;
    lines.emplace_back(conventionText(convention));

    const json::Value actions = json::Value::parse(accelerators).value_or(json::Value());
    std::vector<std::string> shortcuts;
    for (const json::Value& action : actions["actions"].toArray()) {
        const json::Value& nameValue = action["name"];
        if (!nameValue.isString())
            continue;
        std::vector<std::string> chords;
        for (const json::Value& accel : action["accelerators"].toArray()) {
            if (std::optional<std::string> text = chord(accel))
                chords.push_back(std::move(*text));
        }
        if (!chords.empty())
            shortcuts.push_back(nameValue.toString() + ": " + strings::join(chords, ", "));
    }

    if (!shortcuts.empty()) {
        lines.emplace_back("System shortcuts (desks count from 0):");
        lines.insert(lines.end(), shortcuts.begin(), shortcuts.end());
    }
    return strings::join(lines, "\n");
}

} // namespace computer_use::shortcuts
