// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include <base/json.h>

#include <cstddef>
#include <string_view>

namespace computer_use {

inline constexpr double kMaxHoldSeconds = 10.0;
inline constexpr double kMaxDelaySeconds = 30.0;
inline constexpr size_t kMaxActionSteps = 50;

inline constexpr const char* kInstructions =
    "Controls the Cutefish desktop the user is sitting at. "
    "Take a screenshot first: every x and y is a pixel of the latest screenshot. "
    "A screenshot of one window shows it at full resolution in fewer pixels. "
    "Use zoom to read small text. Prefer open_application, open and "
    "activate_window over clicking through the desktop to reach an application, "
    "and close_window and set_window_frame over dragging window edges. "
    "Call keyboard_shortcuts before using shortcuts: the shortcut key may be "
    "Command (super) or Ctrl. For long or multi-line text, or an editor that "
    "indents and closes brackets by itself, set_clipboard and paste instead of "
    "type_text. "
    "When the next steps need no look at the screen in between, run them in one "
    "actions call, e.g. click a field, type, press Return and take a screenshot. "
    "The first action asks the user for permission. "
    "Input pauses while the user uses the pointer or keyboard, and system dialogs "
    "(permission and password prompts) are only for the user to answer.";

bool isReadOnlyTool(std::string_view name);
cutefish::base::json::Value toolDefinitions();

} // namespace computer_use
