// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <string>
#include <string_view>

namespace computer_use::shortcuts {

// `accelerators` is the JSON Shortcuts1.accelerators answers.
std::string describe(std::string_view convention, std::string_view accelerators);

} // namespace computer_use::shortcuts
