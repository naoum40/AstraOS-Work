// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include "desktop.h"
#include "result.h"

#include <base/json.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace computer_use {

// Text goes in bursts the application can take in before the next one: a
// toolkit that stops reading while it handles a long burst can overflow its
// connection, and a commit overtakes keys still queued.
inline constexpr size_t kTextBurst = 32;

// Pieces of at most kTextBurst characters, never between a CR and its LF.
std::vector<std::string_view> chunks(std::string_view text);
// Runs of text and runs of the control characters typed as keys, in order.
std::vector<std::string_view> segments(std::string_view text);
// A file target as an absolute path, or a URL as it is.
Result<std::string> openTarget(std::string_view target);

class Server
{
public:
    explicit Server(Result<std::unique_ptr<desktop::Desktop>> desktop);

    // The response to one JSON-RPC message; nothing for a notification.
    std::optional<cutefish::base::json::Value> handle(const cutefish::base::json::Value& message);
    Result<cutefish::base::json::Value> call(std::string_view name,
                                             const cutefish::base::json::Value& arguments);

private:
    Result<desktop::Desktop*> desktop();
    Result<std::string> newWindow(const std::unordered_set<uint32_t>& before);
    Result<std::unordered_set<uint32_t>> handles();
    Result<cutefish::base::json::Value> actions(const cutefish::base::json::Value& arguments);

    Result<std::unique_ptr<desktop::Desktop>> m_desktop;
};

} // namespace computer_use
