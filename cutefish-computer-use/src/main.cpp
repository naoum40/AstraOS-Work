// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

// An MCP server over stdio that lets an agent see the Cutefish desktop and use
// its pointer and keyboard, once the user allows it.

#include "desktop.h"
#include "server.h"

#include <base/json.h>
#include <base/strings.h>

#include <iostream>
#include <string>
#include <sys/prctl.h>

int main()
{
    auto desktop = computer_use::desktop::Desktop::connect();
    // Only now: the compositor has identified this process by /proc, which a
    // non-dumpable process hides. From here, same-user processes cannot ptrace
    // it or read its memory.
    ::prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);

    if (!desktop)
        std::cerr << "cutefish-computer-use: " << desktop.error() << '\n';

    computer_use::Server server(std::move(desktop));

    std::string line;
    while (std::getline(std::cin, line)) {
        if (cutefish::base::strings::trimmed(line).empty())
            continue;
        std::optional<cutefish::base::json::Value> response;
        if (std::optional<cutefish::base::json::Value> message =
                cutefish::base::json::Value::parse(line)) {
            response = server.handle(*message);
        } else {
            response = cutefish::base::json::Value::object({
                {"jsonrpc", "2.0"},
                {"id", nullptr},
                {"error",
                 cutefish::base::json::Value::object({
                     {"code", -32700},
                     {"message", "Parse error"},
                 })},
            });
        }
        if (response) {
            std::cout << response->serialize(true) << '\n' << std::flush;
            if (!std::cout)
                break;
        }
    }
    return 0;
}
