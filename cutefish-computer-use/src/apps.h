// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include "result.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace computer_use::apps {

struct App
{
    std::string id;
    std::string name;
    // The name in the user's language, when the entry has one.
    std::optional<std::string> localName;
    std::optional<std::string> wmClass;
    // What window matching also looks at: the first word of Exec, Icon and the
    // desktop file's own name.
    std::string program;
    std::string icon;
    std::string fileName;
    bool hidden = false;
    bool noDisplay = false;
    bool shown = false;

    const std::string& displayName() const
    {
        return localName ? *localName : name;
    }

    bool operator==(const App& other) const = default;
};

// The entry, or nothing when it is not an application. `shown` is false for
// one the launchpad leaves out; Hidden entries come back too, as they mask a
// system entry of the same id.
std::optional<App> parse(std::string_view id,
                         std::string_view fileName,
                         std::string_view text,
                         std::span<const std::string> locales,
                         std::span<const std::string> desktops);

// What the launchpad shows, by name.
std::vector<App> installed();
// Every entry that can own windows, including helpers the launchpad leaves out.
std::vector<App> named();

// The entry of a window's app_id, scored as the dock scores a Wayland window.
const App* forWindow(std::span<const App> apps, std::string_view appId);

// The application `query` names: its id, its name, or else the one name or id
// that contains it.
Result<App> find(std::span<const App> apps, std::string_view query);

} // namespace computer_use::apps
