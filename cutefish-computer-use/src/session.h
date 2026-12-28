// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include "result.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace computer_use::session {

std::filesystem::path runtimeDir();
std::optional<std::string> exported(std::string_view name);
// A variable of this process, or else of the session.
std::optional<std::string> variable(std::string_view name);

// Launches the desktop entry `id`.
Result<uint32_t> launchApplication(std::string_view id);
// Opens a file or URL in its default application, as the shell does.
Result<uint32_t> open(std::string_view target);

// "command" or "pc".
std::optional<std::string> shortcutConvention();
// The accelerator table as JSON.
std::optional<std::string> accelerators();

} // namespace computer_use::session
