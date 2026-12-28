// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

// The user's session: its environment, its application runtime and its
// keyboard shortcuts.

#include "session.h"

#include <base/json.h>
#include <base/strings.h>

#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace computer_use::session {

namespace {

namespace json = cutefish::base::json;
namespace strings = cutefish::base::strings;

struct CommandOutput
{
    bool success = false;
    std::string stdoutText;
};

CommandOutput runCommand(const std::vector<std::string>& args)
{
    if (args.empty())
        return {};

    int pipefd[2];
    if (::pipe2(pipefd, O_CLOEXEC) != 0)
        return {};

    const std::string runtime = runtimeDir().string();
    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(pipefd[0]);
        ::close(pipefd[1]);
        return {};
    }

    if (pid == 0) {
        ::close(pipefd[0]);
        ::dup2(pipefd[1], STDOUT_FILENO);
        ::close(pipefd[1]);
        const int devnull = ::open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            ::dup2(devnull, STDERR_FILENO);
            ::close(devnull);
        }
        ::setenv("XDG_RUNTIME_DIR", runtime.c_str(), 1);
        std::vector<char*> argv;
        argv.reserve(args.size() + 1);
        for (const std::string& arg : args)
            argv.push_back(const_cast<char*>(arg.c_str()));
        argv.push_back(nullptr);
        ::execvp(argv[0], argv.data());
        ::_exit(127);
    }

    ::close(pipefd[1]);
    std::string output;
    char buffer[4096];
    for (;;) {
        const ssize_t n = ::read(pipefd[0], buffer, sizeof(buffer));
        if (n > 0) {
            output.append(buffer, static_cast<size_t>(n));
        } else if (n == 0) {
            break;
        } else if (errno != EINTR) {
            break;
        }
    }
    ::close(pipefd[0]);

    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    const bool ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
    return {ok, std::move(output)};
}

// Calls org.cutefish.AppRuntime, which starts applications with the session's
// environment, and returns the pid it reports.
Result<uint32_t> callAppRuntime(std::string_view method,
                                std::string_view signature,
                                const std::vector<std::string>& arguments)
{
    static constexpr const char* kFailed = "The session could not start it.";
    // "--" keeps an argument that starts with a dash from reading as an option.
    std::vector<std::string> cmd = {
        "busctl",
        "--user",
        "--",
        "call",
        "org.cutefish.AppRuntime",
        "/AppRuntime",
        "org.cutefish.AppRuntime",
        std::string(method),
        std::string(signature),
    };
    cmd.insert(cmd.end(), arguments.begin(), arguments.end());

    const CommandOutput output = runCommand(cmd);
    if (!output.success)
        return Result<uint32_t>::err(kFailed);

    std::string_view trimmed = strings::trimmed(output.stdoutText);
    if (!trimmed.starts_with("u "))
        return Result<uint32_t>::err(kFailed);
    trimmed.remove_prefix(2);
    const std::optional<uint32_t> pid = strings::toNumber<uint32_t>(trimmed);
    if (!pid || *pid == 0)
        return Result<uint32_t>::err(kFailed);
    return Result<uint32_t>::ok(*pid);
}

// Runs busctl on the session bus and returns the "data" of its JSON answer.
std::optional<json::Value> busctl(const std::vector<std::string>& arguments)
{
    std::vector<std::string> cmd = {"busctl", "--user", "--json=short", "--"};
    cmd.insert(cmd.end(), arguments.begin(), arguments.end());

    const CommandOutput output = runCommand(cmd);
    if (!output.success)
        return std::nullopt;
    std::optional<json::Value> answer = json::Value::parse(output.stdoutText);
    if (!answer)
        return std::nullopt;
    return (*answer)["data"];
}

constexpr const char* kShortcutsService = "org.cutefish.Shortcuts1";
constexpr const char* kShortcutsPath = "/org/cutefish/Shortcuts1";
constexpr const char* kShortcutsInterface = "org.cutefish.Shortcuts1";

} // namespace

std::filesystem::path runtimeDir()
{
    if (const char* dir = std::getenv("XDG_RUNTIME_DIR"); dir != nullptr && *dir != '\0')
        return std::filesystem::path(dir);
    return std::filesystem::path("/run/user/" + std::to_string(::getuid()));
}

// Some agent apps start MCP servers with a trimmed environment, without the
// Wayland variables; the session exports its own to systemd.
std::optional<std::string> exported(std::string_view name)
{
    static const std::vector<std::pair<std::string, std::string>> kExported = [] {
        std::vector<std::pair<std::string, std::string>> entries;
        const CommandOutput output = runCommand({"systemctl", "--user", "show-environment"});
        if (!output.success)
            return entries;
        for (std::string_view line : strings::splitViews(output.stdoutText, '\n')) {
            if (!line.empty() && line.back() == '\r')
                line.remove_suffix(1);
            const size_t eq = line.find('=');
            if (eq == std::string_view::npos)
                continue;
            entries.emplace_back(std::string(line.substr(0, eq)), std::string(line.substr(eq + 1)));
        }
        return entries;
    }();

    for (const auto& [key, value] : kExported) {
        if (key == name)
            return value;
    }
    return std::nullopt;
}

std::optional<std::string> variable(std::string_view name)
{
    const std::string key(name);
    if (const char* value = std::getenv(key.c_str()); value != nullptr && *value != '\0')
        return std::string(value);
    return exported(name);
}

Result<uint32_t> launchApplication(std::string_view id)
{
    return callAppRuntime("launchApplication", "sas", {std::string(id), "0"});
}

Result<uint32_t> open(std::string_view target)
{
    return callAppRuntime("launchCommand", "sass", {"", "2", "xdg-open", std::string(target), ""});
}

std::optional<std::string> shortcutConvention()
{
    const std::optional<json::Value> data = busctl({
        "get-property",
        kShortcutsService,
        kShortcutsPath,
        kShortcutsInterface,
        "shortcutConvention",
    });
    if (!data || !data->isString())
        return std::nullopt;
    return data->toString();
}

std::optional<std::string> accelerators()
{
    const std::optional<json::Value> data = busctl({
        "call",
        kShortcutsService,
        kShortcutsPath,
        kShortcutsInterface,
        "accelerators",
    });
    if (!data || !data->isArray() || data->size() == 0)
        return std::nullopt;
    const json::Value& first = (*data)[0];
    if (!first.isString())
        return std::nullopt;
    return first.toString();
}

} // namespace computer_use::session
