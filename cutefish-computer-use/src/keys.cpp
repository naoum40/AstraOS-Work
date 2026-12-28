// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

// Key names as agents write them: "ctrl+shift+t", "Return".

#include "keys.h"

#include <base/strings.h>
#include <unicode/uchar.h>
#include <unicode/unistr.h>

#include <algorithm>
#include <initializer_list>
#include <optional>
#include <string>

namespace computer_use::keys {

namespace {

namespace strings = cutefish::base::strings;

struct NamedCode
{
    std::initializer_list<std::string_view> names;
    uint32_t code;
};

const NamedCode kNamedCodes[] = {
    {{"ctrl", "control", "control_l", "ctrl_l"}, kKeyLeftCtrl},
    {{"control_r", "ctrl_r"}, 97},
    {{"shift", "shift_l"}, kKeyLeftShift},
    {{"shift_r"}, 54},
    {{"alt", "alt_l", "option"}, kKeyLeftAlt},
    {{"alt_r"}, 100},
    {{"super", "super_l", "meta", "meta_l", "cmd", "command", "win"}, kKeyLeftMeta},
    {{"super_r", "meta_r"}, 126},
    {{"return", "enter"}, 28},
    {{"kp_enter"}, 96},
    {{"tab"}, 15},
    {{"escape", "esc"}, 1},
    {{"backspace"}, 14},
    {{"delete", "del"}, 111},
    {{"insert"}, 110},
    {{"home"}, 102},
    {{"end"}, 107},
    {{"page_up", "pageup", "prior"}, 104},
    {{"page_down", "pagedown", "next"}, 109},
    {{"up"}, 103},
    {{"down"}, 108},
    {{"left"}, 105},
    {{"right"}, 106},
    {{"space"}, 57},
    {{"caps_lock", "capslock"}, 58},
    {{"num_lock"}, 69},
    {{"scroll_lock"}, 70},
    {{"print"}, 99},
    {{"pause"}, 119},
    {{"menu"}, 127},
    {{"xf86audiomute"}, 113},
    {{"xf86audiolowervolume"}, 114},
    {{"xf86audioraisevolume"}, 115},
    {{"xf86launcha"}, 120},
    {{"xf86audionext"}, 163},
    {{"xf86audioplay", "xf86audiopause"}, 164},
    {{"xf86audioprev"}, 165},
    {{"xf86monbrightnessdown"}, 224},
    {{"xf86monbrightnessup"}, 225},
    {{"xf86kbdbrightnessdown"}, 229},
    {{"xf86kbdbrightnessup"}, 230},
    {{"xf86audiomicmute"}, 248},
};

struct NamedSym
{
    std::string_view name;
    char32_t character;
};

constexpr NamedSym kNamedSyms[] = {
    {"minus", U'-'},
    {"equal", U'='},
    {"plus", U'+'},
    {"comma", U','},
    {"period", U'.'},
    {"slash", U'/'},
    {"backslash", U'\\'},
    {"semicolon", U';'},
    {"apostrophe", U'\''},
    {"grave", U'`'},
    {"bracketleft", U'['},
    {"bracketright", U']'},
};

std::optional<uint32_t> functionKey(std::string_view name)
{
    if (name.size() < 2 || name[0] != 'f')
        return std::nullopt;
    std::string_view digits = name.substr(1);
    for (char c : digits) {
        if (!strings::isAsciiDigit(c))
            return std::nullopt;
    }
    std::optional<uint32_t> number = strings::toNumber<uint32_t>(digits);
    if (!number)
        return std::nullopt;
    if (*number >= 1 && *number <= 10)
        return 58 + *number;
    if (*number == 11)
        return 87;
    if (*number == 12)
        return 88;
    if (*number >= 13 && *number <= 24)
        return 170 + *number;
    return std::nullopt;
}

// Latin-1 keysyms are their code points; the rest of Unicode is offset.
uint32_t keysym(char32_t character)
{
    const uint32_t code = static_cast<uint32_t>(character);
    if ((code >= 0x20 && code <= 0x7e) || (code >= 0xa0 && code <= 0xff))
        return code;
    return 0x01000000u + code;
}

Result<std::vector<Key>> token(std::string_view name)
{
    const std::u32string codePoints = strings::utf8ToUtf32(name);
    if (codePoints.size() == 1) {
        const char32_t character = codePoints[0];
        // A capital letter is the letter with Shift.
        if (u_isupper(static_cast<UChar32>(character))) {
            icu::UnicodeString lowered(static_cast<UChar32>(character));
            lowered.toLower();
            if (lowered.countChar32() == 1) {
                const char32_t lower = static_cast<char32_t>(lowered.char32At(0));
                return Result<std::vector<Key>>::ok({Key::code(kKeyLeftShift), Key::sym(keysym(lower))});
            }
        }
        return Result<std::vector<Key>>::ok({Key::sym(keysym(character))});
    }

    const std::string lower = strings::toAsciiLower(name);
    for (const NamedCode& entry : kNamedCodes) {
        for (std::string_view alias : entry.names) {
            if (alias == lower)
                return Result<std::vector<Key>>::ok({Key::code(entry.code)});
        }
    }
    if (std::optional<uint32_t> code = functionKey(lower))
        return Result<std::vector<Key>>::ok({Key::code(*code)});
    for (const NamedSym& entry : kNamedSyms) {
        if (entry.name == lower)
            return Result<std::vector<Key>>::ok({Key::sym(keysym(entry.character))});
    }
    return Result<std::vector<Key>>::err("Unknown key \"" + std::string(name) + "\".");
}

} // namespace

Result<std::vector<Key>> parseChord(std::string_view chord)
{
    chord = strings::trimmed(chord);
    if (chord.empty())
        return Result<std::vector<Key>>::err("No keys given.");

    std::string_view modifiers;
    std::string_view last;
    if (chord == "+") {
        modifiers = "";
        last = "+";
    } else if (chord.size() >= 2 && chord.ends_with("++")) {
        modifiers = chord.substr(0, chord.size() - 2);
        last = "+";
    } else if (const size_t plus = chord.rfind('+'); plus != std::string_view::npos) {
        modifiers = chord.substr(0, plus);
        last = chord.substr(plus + 1);
    } else {
        modifiers = "";
        last = chord;
    }

    std::vector<Key> keys;
    for (std::string_view part : strings::splitViews(modifiers, '+')) {
        part = strings::trimmed(part);
        if (part.empty())
            continue;
        auto parsed = token(part);
        if (!parsed)
            return Result<std::vector<Key>>::err(std::move(parsed).error());
        keys.insert(keys.end(), parsed.value().begin(), parsed.value().end());
    }

    auto parsedLast = token(strings::trimmed(last));
    if (!parsedLast)
        return Result<std::vector<Key>>::err(std::move(parsedLast).error());
    keys.insert(keys.end(), parsedLast.value().begin(), parsedLast.value().end());

    std::vector<Key> unique;
    for (const Key& key : keys) {
        if (std::find(unique.begin(), unique.end(), key) == unique.end())
            unique.push_back(key);
    }
    return Result<std::vector<Key>>::ok(std::move(unique));
}

} // namespace computer_use::keys
