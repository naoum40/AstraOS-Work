// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

// An MCP server over stdio that lets an agent see the Cutefish desktop and use
// its pointer and keyboard, once the user allows it.

#include "server.h"

#include "apps.h"
#include "image.h"
#include "keys.h"
#include "session.h"
#include "shortcuts.h"
#include "tools.h"

#include <base/strings.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <sys/mman.h>
#include <thread>
#include <unistd.h>

namespace computer_use {

namespace {

namespace fs = std::filesystem;
namespace json = cutefish::base::json;
namespace strings = cutefish::base::strings;

using SteadyClock = std::chrono::steady_clock;

constexpr std::string_view kProtocolVersions[] = {"2025-06-18", "2025-03-26", "2024-11-05"};
constexpr auto kTextPause = std::chrono::milliseconds(100);
// The longest to wait for the screen to settle after a window change or
// before a screenshot in actions; something that keeps animating costs this.
constexpr auto kSettleTimeout = std::chrono::seconds(1);
// How long a started application gets to show a window before the tool returns.
constexpr auto kLaunchTimeout = std::chrono::seconds(5);
constexpr auto kLaunchPoll = std::chrono::milliseconds(250);
// The compositor reads no more than this.
constexpr size_t kMaxClipboardBytes = 16 * 1024 * 1024;

json::Value textResult(std::string message)
{
    return json::Value::object({
        {"content",
         json::Value::Array {
             json::Value::object({
                 {"type", "text"},
                 {"text", std::move(message)},
             }),
         }},
    });
}

json::Value failureResult(std::string message)
{
    return json::Value::object({
        {"content",
         json::Value::Array {
             json::Value::object({
                 {"type", "text"},
                 {"text", std::move(message)},
             }),
         }},
        {"isError", true},
    });
}

json::Value captionedImage(const std::vector<uint8_t>& data,
                           const char* mimeType,
                           std::string caption)
{
    return json::Value::object({
        {"content",
         json::Value::Array {
             json::Value::object({
                 {"type", "image"},
                 {"data", image::base64Encode(data)},
                 {"mimeType", mimeType},
             }),
             json::Value::object({
                 {"type", "text"},
                 {"text", std::move(caption)},
             }),
         }},
    });
}

std::string formatNumber(double value)
{
    if (value == 0.0)
        value = 0.0;
    if (value == std::trunc(value) && std::fabs(value) < 9007199254740992.0)
        return std::to_string(static_cast<long long>(value));
    return strings::number(value, 'g', -1);
}

Result<double> numberArg(const json::Value& arguments, std::string_view name)
{
    const json::Value& value = arguments[name];
    if (!value.isNumber() || !std::isfinite(value.toDouble()))
        return Result<double>::err("\"" + std::string(name) + "\" must be a number.");
    return Result<double>::ok(value.toDouble());
}

Result<int64_t> optionalIntegerArg(const json::Value& arguments,
                                   std::string_view name,
                                   int64_t fallback)
{
    const json::Value& value = arguments[name];
    if (value.isNull())
        return Result<int64_t>::ok(fallback);
    if (!value.isNumber())
        return Result<int64_t>::err("\"" + std::string(name) + "\" must be an integer.");
    const double raw = value.toDouble();
    if (!std::isfinite(raw) || raw != std::trunc(raw)
        || raw < static_cast<double>(std::numeric_limits<int64_t>::min())
        || raw >= 9223372036854775808.0) {
        return Result<int64_t>::err("\"" + std::string(name) + "\" must be an integer.");
    }
    return Result<int64_t>::ok(static_cast<int64_t>(raw));
}

Result<uint32_t> buttonArg(const json::Value& arguments)
{
    const json::Value& value = arguments["button"];
    const std::string name = value.isString() ? value.toString() : "left";
    if (name == "left")
        return Result<uint32_t>::ok(keys::kBtnLeft);
    if (name == "right")
        return Result<uint32_t>::ok(keys::kBtnRight);
    if (name == "middle")
        return Result<uint32_t>::ok(keys::kBtnMiddle);
    return Result<uint32_t>::err("Unknown button \"" + name + "\".");
}

Result<std::vector<keys::Key>> modifiersArg(const json::Value& arguments)
{
    const json::Value& list = arguments["modifiers"];
    if (!list.isArray())
        return Result<std::vector<keys::Key>>::ok({});

    std::vector<keys::Key> result;
    result.reserve(list.size());
    for (const json::Value& item : list.toArray()) {
        if (item.isString()) {
            const std::string name = item.toString();
            if (name == "ctrl") {
                result.push_back(keys::Key::code(keys::kKeyLeftCtrl));
                continue;
            }
            if (name == "shift") {
                result.push_back(keys::Key::code(keys::kKeyLeftShift));
                continue;
            }
            if (name == "alt") {
                result.push_back(keys::Key::code(keys::kKeyLeftAlt));
                continue;
            }
            if (name == "super") {
                result.push_back(keys::Key::code(keys::kKeyLeftMeta));
                continue;
            }
        }
        return Result<std::vector<keys::Key>>::err("Unknown modifier " + item.serialize() + ".");
    }
    return Result<std::vector<keys::Key>>::ok(std::move(result));
}

Result<uint32_t> windowHandleArg(const json::Value& arguments)
{
    const json::Value& value = arguments["window"];
    if (!value.isNumber())
        return Result<uint32_t>::err("\"window\" must be a number from list_windows.");
    const double raw = value.toDouble();
    if (!std::isfinite(raw) || raw != std::trunc(raw) || raw < 0.0
        || raw > static_cast<double>(std::numeric_limits<uint32_t>::max())) {
        return Result<uint32_t>::err("\"window\" must be a number from list_windows.");
    }
    return Result<uint32_t>::ok(static_cast<uint32_t>(raw));
}

Result<std::optional<std::pair<double, double>>> optionalPointArg(desktop::Desktop& desktop,
                                                                  const json::Value& arguments)
{
    const bool hasX = arguments.contains("x") && !arguments["x"].isNull();
    const bool hasY = arguments.contains("y") && !arguments["y"].isNull();
    if (!hasX && !hasY)
        return Result<std::optional<std::pair<double, double>>>::ok(std::nullopt);
    if (hasX && hasY) {
        Result<double> x = numberArg(arguments, "x");
        if (!x)
            return Result<std::optional<std::pair<double, double>>>::err(std::move(x).error());
        Result<double> y = numberArg(arguments, "y");
        if (!y)
            return Result<std::optional<std::pair<double, double>>>::err(std::move(y).error());
        Result<std::pair<double, double>> logical = desktop.toLogical(x.value(), y.value());
        if (!logical) {
            return Result<std::optional<std::pair<double, double>>>::err(
                std::move(logical).error());
        }
        return Result<std::optional<std::pair<double, double>>>::ok(logical.value());
    }
    return Result<std::optional<std::pair<double, double>>>::ok(std::nullopt);
}

Result<std::string> stringArg(const json::Value& arguments, std::string_view name)
{
    const json::Value& value = arguments[name];
    if (!value.isString())
        return Result<std::string>::err("\"" + std::string(name) + "\" must be a string.");
    return Result<std::string>::ok(value.toString());
}

// A memfd holding `bytes`, read from the start.
Result<int> memoryFile(std::string_view bytes)
{
    static constexpr const char* kFailed = "Could not hold the text.";
    const int fd = ::memfd_create("cutefish-clipboard", MFD_CLOEXEC);
    if (fd < 0)
        return Result<int>::err(kFailed);

    size_t written = 0;
    while (written < bytes.size()) {
        const ssize_t n = ::write(fd, bytes.data() + written, bytes.size() - written);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            ::close(fd);
            return Result<int>::err(kFailed);
        }
        written += static_cast<size_t>(n);
    }
    return Result<int>::ok(fd);
}

std::string describeWindow(const desktop::Window& window,
                           std::span<const apps::App> appList,
                           const image::Layout& layout)
{
    std::string line = std::to_string(window.handle) + ". \"" + window.title + "\"";
    if (const apps::App* app = apps::forWindow(appList, window.appId))
        line += ", " + app->displayName() + " (" + app->id + ")";
    else if (!window.appId.empty())
        line += ", " + window.appId;

    if (window.active)
        line += ", active";
    if (window.minimized)
        line += ", minimized";
    if (window.hidden)
        line += ", hidden";
    if (window.otherDesk)
        line += ", on another desk";

    if (!window.minimized && !window.hidden && !window.otherDesk) {
        const image::Rect rect = window.rect;
        const auto [left, top] =
            layout.toImagePoint(static_cast<double>(rect.x), static_cast<double>(rect.y));
        const auto [right, bottom] =
            layout.toImagePoint(static_cast<double>(rect.x + rect.width),
                                static_cast<double>(rect.y + rect.height));
        line += ", at " + formatNumber(std::round(left)) + "," + formatNumber(std::round(top))
                + " size " + formatNumber(std::round(right - left)) + "x"
                + formatNumber(std::round(bottom - top));
    }
    return line;
}

std::string untypable(bool typed)
{
    if (typed)
        return std::string(desktop::kUntypable) + " The text before that was typed.";
    return desktop::kUntypable;
}

// Length of one UTF-8 character starting at `text[offset]`.
size_t utf8CharLength(std::string_view text, size_t offset)
{
    const unsigned char lead = static_cast<unsigned char>(text[offset]);
    size_t len = 1;
    if ((lead & 0x80) == 0)
        len = 1;
    else if ((lead & 0xe0) == 0xc0)
        len = 2;
    else if ((lead & 0xf0) == 0xe0)
        len = 3;
    else if ((lead & 0xf8) == 0xf0)
        len = 4;
    return std::min(len, text.size() - offset);
}

} // namespace

std::vector<std::string_view> chunks(std::string_view text)
{
    std::vector<std::string_view> pieces;
    std::string_view rest = text;
    while (!rest.empty()) {
        size_t offset = 0;
        size_t chars = 0;
        while (offset < rest.size() && chars < kTextBurst) {
            offset += utf8CharLength(rest, offset);
            ++chars;
        }
        if (offset < rest.size()) {
            if (offset > 0 && rest[offset - 1] == '\r')
                --offset;
            pieces.push_back(rest.substr(0, offset));
            rest.remove_prefix(offset);
        } else {
            pieces.push_back(rest);
            break;
        }
    }
    return pieces;
}

std::vector<std::string_view> segments(std::string_view text)
{
    const auto isControl = [](char c) {
        return c == '\n' || c == '\r' || c == '\t' || c == '\b';
    };
    std::vector<std::string_view> parts;
    size_t start = 0;
    std::optional<bool> previous;
    for (size_t i = 0; i < text.size();) {
        const size_t len = utf8CharLength(text, i);
        const bool kind = (len == 1) && isControl(text[i]);
        if (previous && *previous != kind) {
            parts.push_back(text.substr(start, i - start));
            start = i;
        }
        previous = kind;
        i += len;
    }
    if (start < text.size())
        parts.push_back(text.substr(start));
    return parts;
}

Result<std::string> openTarget(std::string_view target)
{
    target = strings::trimmed(target);
    if (const size_t colon = target.find(':'); colon != std::string_view::npos) {
        const std::string_view scheme = target.substr(0, colon);
        bool isScheme = scheme.size() > 1 && strings::isAsciiAlpha(scheme[0]);
        for (size_t i = 1; isScheme && i < scheme.size(); ++i) {
            const char c = scheme[i];
            if (!strings::isAsciiAlpha(c) && !strings::isAsciiDigit(c) && c != '+' && c != '-'
                && c != '.') {
                isScheme = false;
            }
        }
        if (isScheme)
            return Result<std::string>::ok(std::string(target));
    }

    fs::path path;
    if (target.starts_with("~/")) {
        const std::optional<std::string> home = session::variable("HOME");
        if (!home)
            return Result<std::string>::err("The home folder is unknown.");
        path = fs::path(*home) / target.substr(2);
    } else {
        path = fs::path(target);
    }
    if (!path.is_absolute())
        return Result<std::string>::err("Give an absolute path, one starting with ~/, or a URL.");
    std::error_code ec;
    if (!fs::exists(path, ec) || ec)
        return Result<std::string>::err(path.string() + " does not exist.");
    return Result<std::string>::ok(path.string());
}

Server::Server(Result<std::unique_ptr<desktop::Desktop>> desktop)
    : m_desktop(std::move(desktop))
{
}

Result<desktop::Desktop*> Server::desktop()
{
    if (!m_desktop)
        return Result<desktop::Desktop*>::err(m_desktop.error());
    return Result<desktop::Desktop*>::ok(m_desktop.value().get());
}

Result<std::string> Server::newWindow(const std::unordered_set<uint32_t>& before)
{
    const auto deadline = SteadyClock::now() + kLaunchTimeout;
    Result<desktop::Desktop*> d = desktop();
    if (!d)
        return Result<std::string>::err(std::move(d).error());

    for (;;) {
        std::this_thread::sleep_for(kLaunchPoll);
        Result<std::vector<desktop::Window>> windows = d.value()->windows();
        if (!windows)
            return Result<std::string>::err(std::move(windows).error());
        for (const desktop::Window& window : windows.value()) {
            if (!before.contains(window.handle)) {
                Result<image::Layout> currentLayout = d.value()->layout();
                if (!currentLayout)
                    return Result<std::string>::err(std::move(currentLayout).error());
                const std::vector<apps::App> namedApps = apps::named();
                return Result<std::string>::ok(
                    "Its window: " + describeWindow(window, namedApps, currentLayout.value()) + ".");
            }
        }
        if (SteadyClock::now() >= deadline)
            return Result<std::string>::ok("No new window has shown yet; take a screenshot.");
    }
}

Result<std::unordered_set<uint32_t>> Server::handles()
{
    Result<desktop::Desktop*> d = desktop();
    if (!d)
        return Result<std::unordered_set<uint32_t>>::err(std::move(d).error());
    Result<std::vector<desktop::Window>> windows = d.value()->windows();
    if (!windows)
        return Result<std::unordered_set<uint32_t>>::err(std::move(windows).error());
    std::unordered_set<uint32_t> result;
    for (const desktop::Window& window : windows.value())
        result.insert(window.handle);
    return Result<std::unordered_set<uint32_t>>::ok(std::move(result));
}

Result<json::Value> Server::actions(const json::Value& arguments)
{
    const json::Value& stepsValue = arguments["steps"];
    if (!stepsValue.isArray() || stepsValue.size() == 0)
        return Result<json::Value>::err("\"steps\" must be a list of steps.");
    const json::Value::Array& steps = stepsValue.toArray();
    if (steps.size() > kMaxActionSteps) {
        return Result<json::Value>::err("Give at most " + std::to_string(kMaxActionSteps)
                                        + " steps.");
    }

    // A misspelt tool fails the call before any step runs.
    const json::Value allTools = toolDefinitions();
    const auto known = [&allTools](std::string_view name) {
        for (const json::Value& tool : allTools.toArray()) {
            if (tool["name"].toString() == name)
                return true;
        }
        return false;
    };
    for (size_t i = 0; i < steps.size(); ++i) {
        const std::string name = steps[i]["tool"].toString();
        if (name == "actions" || !known(name)) {
            return Result<json::Value>::err("Step " + std::to_string(i + 1) + ": \"" + name
                                            + "\" is not a tool actions can run.");
        }
    }

    const json::Value noArguments = json::Value::object();
    std::vector<std::string> lines;
    std::optional<json::Value> image;
    bool failed = false;
    bool acted = false;

    for (size_t i = 0; i < steps.size(); ++i) {
        const size_t number = i + 1;
        const std::string name = steps[i]["tool"].toString();
        const json::Value& stepArguments =
            steps[i].contains("arguments") ? steps[i]["arguments"] : noArguments;

        // An application shows input a moment after it arrives, which the
        // agent's own round trip covers between single calls.
        if (name == "screenshot" || name == "zoom") {
            if (acted && stepArguments["delay"].isNull()) {
                Result<desktop::Desktop*> d = desktop();
                if (!d)
                    return Result<json::Value>::err(std::move(d).error());
                Result<bool> settled = d.value()->settle(kSettleTimeout);
                if (!settled)
                    return Result<json::Value>::err(std::move(settled).error());
            }
            acted = false;
        } else if (!isReadOnlyTool(name)) {
            acted = true;
        }

        Result<json::Value> stepResult = call(name, stepArguments);
        if (stepResult) {
            std::vector<std::string> texts;
            for (const json::Value& block : stepResult.value()["content"].toArray()) {
                if (block["type"].toString() == "image")
                    image = block;
                else if (block["text"].isString())
                    texts.push_back(block["text"].toString());
            }
            lines.push_back(std::to_string(number) + ". " + name + ": " + strings::join(texts, " "));
        } else {
            lines.push_back(std::to_string(number) + ". " + name + " failed: " + stepResult.error());
            const size_t remaining = steps.size() - number;
            if (remaining == 1) {
                lines.push_back("Step " + std::to_string(steps.size()) + " did not run.");
            } else if (remaining > 1) {
                lines.push_back("Steps " + std::to_string(number + 1) + " to "
                                + std::to_string(steps.size()) + " did not run.");
            }
            failed = true;
            break;
        }
    }

    json::Value::Array content;
    if (image)
        content.push_back(std::move(*image));
    content.push_back(json::Value::object({
        {"type", "text"},
        {"text", strings::join(lines, "\n")},
    }));
    return Result<json::Value>::ok(json::Value::object({
        {"content", std::move(content)},
        {"isError", failed},
    }));
}

Result<json::Value> Server::call(std::string_view name, const json::Value& arguments)
{
    if (name == "screenshot") {
        double delay = 0.0;
        if (!arguments["delay"].isNull()) {
            Result<double> parsed = numberArg(arguments, "delay");
            if (!parsed)
                return Result<json::Value>::err(std::move(parsed).error());
            delay = std::clamp(parsed.value(), 0.0, kMaxDelaySeconds);
        }
        if (delay > 0.0)
            std::this_thread::sleep_for(std::chrono::duration<double>(delay));

        Result<desktop::Desktop*> d = desktop();
        if (!d)
            return Result<json::Value>::err(std::move(d).error());

        std::optional<desktop::Window> window;
        if (!arguments["window"].isNull()) {
            Result<uint32_t> handle = windowHandleArg(arguments);
            if (!handle)
                return Result<json::Value>::err(std::move(handle).error());
            Result<std::vector<desktop::Window>> windows = d.value()->windows();
            if (!windows)
                return Result<json::Value>::err(std::move(windows).error());
            for (desktop::Window& candidate : windows.value()) {
                if (candidate.handle == handle.value()) {
                    window = std::move(candidate);
                    break;
                }
            }
            if (!window)
                return Result<json::Value>::err("That window is gone; list the windows again.");
            if (window->minimized || window->hidden || window->otherDesk) {
                return Result<json::Value>::err(
                    "That window is not on screen: activate it first.");
            }
        }

        Result<desktop::ScreenshotResult> shot =
            window ? d.value()->windowScreenshot(window->rect) : d.value()->screenshot();
        if (!shot)
            return Result<json::Value>::err(std::move(shot).error());

        const auto& result = shot.value();
        std::string caption;
        if (window) {
            caption = "Window " + std::to_string(window->handle) + " \"" + window->title + "\" at "
                      + std::to_string(result.layout.width) + "x"
                      + std::to_string(result.layout.height)
                      + " pixels. The other tools' coordinates now refer to this image.";
        } else {
            caption = "The desktop at " + std::to_string(result.layout.width) + "x"
                      + std::to_string(result.layout.height) + " pixels.";
        }
        return Result<json::Value>::ok(
            captionedImage(result.data, result.mimeType, std::move(caption)));
    }

    if (name == "zoom") {
        Result<double> x = numberArg(arguments, "x");
        if (!x)
            return Result<json::Value>::err(std::move(x).error());
        Result<double> y = numberArg(arguments, "y");
        if (!y)
            return Result<json::Value>::err(std::move(y).error());
        Result<double> width = numberArg(arguments, "width");
        if (!width)
            return Result<json::Value>::err(std::move(width).error());
        Result<double> height = numberArg(arguments, "height");
        if (!height)
            return Result<json::Value>::err(std::move(height).error());
        if (width.value() < 1.0 || height.value() < 1.0)
            return Result<json::Value>::err("\"width\" and \"height\" must be at least 1.");

        Result<desktop::Desktop*> d = desktop();
        if (!d)
            return Result<json::Value>::err(std::move(d).error());
        Result<desktop::ScreenshotResult> shot =
            d.value()->zoom(x.value(), y.value(), width.value(), height.value());
        if (!shot)
            return Result<json::Value>::err(std::move(shot).error());

        const auto& result = shot.value();
        std::string caption = "Screenshot pixels " + formatNumber(x.value()) + ","
                              + formatNumber(y.value()) + " to "
                              + formatNumber(x.value() + width.value()) + ","
                              + formatNumber(y.value() + height.value()) + " at "
                              + std::to_string(result.layout.width) + "x"
                              + std::to_string(result.layout.height)
                              + " pixels. Coordinates still refer to the screenshot.";
        return Result<json::Value>::ok(
            captionedImage(result.data, result.mimeType, std::move(caption)));
    }

    if (name == "click") {
        Result<double> x = numberArg(arguments, "x");
        if (!x)
            return Result<json::Value>::err(std::move(x).error());
        Result<double> y = numberArg(arguments, "y");
        if (!y)
            return Result<json::Value>::err(std::move(y).error());
        Result<uint32_t> btn = buttonArg(arguments);
        if (!btn)
            return Result<json::Value>::err(std::move(btn).error());
        Result<int64_t> count = optionalIntegerArg(arguments, "count", 1);
        if (!count)
            return Result<json::Value>::err(std::move(count).error());
        const int64_t clicks = std::clamp<int64_t>(count.value(), 1, 3);
        Result<std::vector<keys::Key>> mods = modifiersArg(arguments);
        if (!mods)
            return Result<json::Value>::err(std::move(mods).error());

        Result<desktop::Desktop*> d = desktop();
        if (!d)
            return Result<json::Value>::err(std::move(d).error());
        Result<std::pair<double, double>> point = d.value()->toLogical(x.value(), y.value());
        if (!point)
            return Result<json::Value>::err(std::move(point).error());

        const auto pt = point.value();
        const uint32_t button = btn.value();
        const std::vector<keys::Key>& modifiers = mods.value();
        Result<void> injected = d.value()->inject([&](desktop::Batch& batch) {
            batch.motion(pt);
            batch.pause(20);
            for (const keys::Key& key : modifiers)
                batch.key(key, true);
            for (int64_t click = 0; click < clicks; ++click) {
                if (click > 0)
                    batch.pause(60);
                batch.button(button, true);
                batch.button(button, false);
            }
            for (auto it = modifiers.rbegin(); it != modifiers.rend(); ++it)
                batch.key(*it, false);
        });
        if (!injected)
            return Result<json::Value>::err(std::move(injected).error());
        return Result<json::Value>::ok(textResult("Clicked."));
    }

    if (name == "move_pointer") {
        Result<double> x = numberArg(arguments, "x");
        if (!x)
            return Result<json::Value>::err(std::move(x).error());
        Result<double> y = numberArg(arguments, "y");
        if (!y)
            return Result<json::Value>::err(std::move(y).error());

        Result<desktop::Desktop*> d = desktop();
        if (!d)
            return Result<json::Value>::err(std::move(d).error());
        Result<std::pair<double, double>> point = d.value()->toLogical(x.value(), y.value());
        if (!point)
            return Result<json::Value>::err(std::move(point).error());

        const auto pt = point.value();
        Result<void> injected = d.value()->inject([&](desktop::Batch& batch) { batch.motion(pt); });
        if (!injected)
            return Result<json::Value>::err(std::move(injected).error());
        return Result<json::Value>::ok(textResult("Moved."));
    }

    if (name == "drag") {
        Result<uint32_t> btn = buttonArg(arguments);
        if (!btn)
            return Result<json::Value>::err(std::move(btn).error());
        Result<double> startX = numberArg(arguments, "start_x");
        if (!startX)
            return Result<json::Value>::err(std::move(startX).error());
        Result<double> startY = numberArg(arguments, "start_y");
        if (!startY)
            return Result<json::Value>::err(std::move(startY).error());
        Result<double> endX = numberArg(arguments, "end_x");
        if (!endX)
            return Result<json::Value>::err(std::move(endX).error());
        Result<double> endY = numberArg(arguments, "end_y");
        if (!endY)
            return Result<json::Value>::err(std::move(endY).error());

        Result<desktop::Desktop*> d = desktop();
        if (!d)
            return Result<json::Value>::err(std::move(d).error());
        Result<std::pair<double, double>> start = d.value()->toLogical(startX.value(), startY.value());
        if (!start)
            return Result<json::Value>::err(std::move(start).error());
        Result<std::pair<double, double>> end = d.value()->toLogical(endX.value(), endY.value());
        if (!end)
            return Result<json::Value>::err(std::move(end).error());

        const auto from = start.value();
        const auto to = end.value();
        const uint32_t button = btn.value();
        Result<void> injected = d.value()->inject([&](desktop::Batch& batch) {
            constexpr uint32_t kSteps = 12;
            batch.motion(from);
            batch.pause(30);
            batch.button(button, true);
            batch.pause(50);
            for (uint32_t step = 1; step <= kSteps; ++step) {
                const double t = static_cast<double>(step) / static_cast<double>(kSteps);
                batch.motion({from.first + (to.first - from.first) * t,
                              from.second + (to.second - from.second) * t});
                batch.pause(16);
            }
            batch.pause(50);
            batch.button(button, false);
        });
        if (!injected)
            return Result<json::Value>::err(std::move(injected).error());
        return Result<json::Value>::ok(textResult("Dragged."));
    }

    if (name == "mouse_down" || name == "mouse_up") {
        Result<uint32_t> btn = buttonArg(arguments);
        if (!btn)
            return Result<json::Value>::err(std::move(btn).error());
        const bool pressed = (name == "mouse_down");
        Result<desktop::Desktop*> d = desktop();
        if (!d)
            return Result<json::Value>::err(std::move(d).error());
        Result<std::optional<std::pair<double, double>>> point = optionalPointArg(*d.value(), arguments);
        if (!point)
            return Result<json::Value>::err(std::move(point).error());

        const auto pt = point.value();
        const uint32_t button = btn.value();
        Result<void> injected = d.value()->inject([&](desktop::Batch& batch) {
            if (pt) {
                batch.motion(*pt);
                batch.pause(20);
            }
            batch.button(button, pressed);
        });
        if (!injected)
            return Result<json::Value>::err(std::move(injected).error());
        return Result<json::Value>::ok(textResult(pressed ? "Pressed." : "Released."));
    }

    if (name == "cursor_position") {
        Result<desktop::Desktop*> d = desktop();
        if (!d)
            return Result<json::Value>::err(std::move(d).error());
        Result<std::pair<double, double>> ptr = d.value()->pointer();
        if (!ptr)
            return Result<json::Value>::err(std::move(ptr).error());
        Result<image::Layout> currentLayout = d.value()->layout();
        if (!currentLayout)
            return Result<json::Value>::err(std::move(currentLayout).error());
        const auto [x, y] = currentLayout.value().toImagePoint(ptr.value().first, ptr.value().second);
        return Result<json::Value>::ok(
            textResult("The pointer is at " + formatNumber(std::floor(x)) + ","
                       + formatNumber(std::floor(y)) + "."));
    }

    if (name == "scroll") {
        Result<int64_t> verticalRaw = optionalIntegerArg(arguments, "vertical", 0);
        if (!verticalRaw)
            return Result<json::Value>::err(std::move(verticalRaw).error());
        Result<int64_t> horizontalRaw = optionalIntegerArg(arguments, "horizontal", 0);
        if (!horizontalRaw)
            return Result<json::Value>::err(std::move(horizontalRaw).error());
        const int32_t vertical = static_cast<int32_t>(std::clamp<int64_t>(verticalRaw.value(), -100, 100));
        const int32_t horizontal =
            static_cast<int32_t>(std::clamp<int64_t>(horizontalRaw.value(), -100, 100));
        if (vertical == 0 && horizontal == 0)
            return Result<json::Value>::err("Give \"vertical\" or \"horizontal\" clicks.");

        Result<desktop::Desktop*> d = desktop();
        if (!d)
            return Result<json::Value>::err(std::move(d).error());
        Result<std::optional<std::pair<double, double>>> point = optionalPointArg(*d.value(), arguments);
        if (!point)
            return Result<json::Value>::err(std::move(point).error());

        const auto pt = point.value();
        Result<void> injected = d.value()->inject([&](desktop::Batch& batch) {
            if (pt) {
                batch.motion(*pt);
                batch.pause(20);
            }
            batch.axis(horizontal, vertical);
        });
        if (!injected)
            return Result<json::Value>::err(std::move(injected).error());
        return Result<json::Value>::ok(textResult("Scrolled."));
    }

    if (name == "type_text") {
        Result<std::string> textArgument = stringArg(arguments, "text");
        if (!textArgument)
            return Result<json::Value>::err(std::move(textArgument).error());
        Result<desktop::Desktop*> d = desktop();
        if (!d)
            return Result<json::Value>::err(std::move(d).error());

        // Each piece on its own, so a paused piece is not typed twice.
        // The pause between pieces lets the application take the keys
        // of one before the next arrives as a commit, which overtakes
        // them.
        bool typed = false;
        for (std::string_view piece : chunks(textArgument.value())) {
            if (typed)
                std::this_thread::sleep_for(kTextPause);
            Result<bool> ok = d.value()->tryInject([piece](desktop::Batch& batch) {
                batch.typeText(piece);
            });
            if (!ok)
                return Result<json::Value>::err(std::move(ok).error());
            if (ok.value()) {
                typed = true;
                continue;
            }
            // A string the layout cannot type goes as one commit, which
            // cannot also carry Enter, Tab or Backspace: send those apart.
            const std::vector<std::string_view> parts = segments(piece);
            if (parts.size() == 1)
                return Result<json::Value>::err(untypable(typed));
            for (std::string_view part : parts) {
                if (typed)
                    std::this_thread::sleep_for(kTextPause);
                Result<bool> partOk = d.value()->tryInject([part](desktop::Batch& batch) {
                    batch.typeText(part);
                });
                if (!partOk)
                    return Result<json::Value>::err(std::move(partOk).error());
                if (!partOk.value())
                    return Result<json::Value>::err(untypable(typed));
                typed = true;
            }
        }
        return Result<json::Value>::ok(textResult("Typed."));
    }

    if (name == "press_keys") {
        Result<std::string> chord = stringArg(arguments, "keys");
        if (!chord)
            return Result<json::Value>::err(std::move(chord).error());
        Result<std::vector<keys::Key>> parsedKeys = keys::parseChord(chord.value());
        if (!parsedKeys)
            return Result<json::Value>::err(std::move(parsedKeys).error());
        Result<int64_t> repeatRaw = optionalIntegerArg(arguments, "repeat", 1);
        if (!repeatRaw)
            return Result<json::Value>::err(std::move(repeatRaw).error());
        const int64_t repeat = std::clamp<int64_t>(repeatRaw.value(), 1, 50);

        Result<desktop::Desktop*> d = desktop();
        if (!d)
            return Result<json::Value>::err(std::move(d).error());
        const std::vector<keys::Key>& keyList = parsedKeys.value();
        for (int64_t i = 0; i < repeat; ++i) {
            Result<void> injected = d.value()->inject([&keyList](desktop::Batch& batch) {
                for (const keys::Key& key : keyList)
                    batch.key(key, true);
                for (auto it = keyList.rbegin(); it != keyList.rend(); ++it)
                    batch.key(*it, false);
            });
            if (!injected)
                return Result<json::Value>::err(std::move(injected).error());
        }
        return Result<json::Value>::ok(textResult("Pressed."));
    }

    if (name == "hold_keys") {
        Result<std::string> chord = stringArg(arguments, "keys");
        if (!chord)
            return Result<json::Value>::err(std::move(chord).error());
        Result<std::vector<keys::Key>> parsedKeys = keys::parseChord(chord.value());
        if (!parsedKeys)
            return Result<json::Value>::err(std::move(parsedKeys).error());
        Result<double> secondsRaw = numberArg(arguments, "seconds");
        if (!secondsRaw)
            return Result<json::Value>::err(std::move(secondsRaw).error());
        const double seconds = std::clamp(secondsRaw.value(), 0.0, kMaxHoldSeconds);

        Result<desktop::Desktop*> d = desktop();
        if (!d)
            return Result<json::Value>::err(std::move(d).error());
        const std::vector<keys::Key>& keyList = parsedKeys.value();
        Result<void> injected = d.value()->inject([&keyList, seconds](desktop::Batch& batch) {
            for (const keys::Key& key : keyList)
                batch.key(key, true);
            batch.pause(static_cast<uint64_t>(seconds * 1000.0));
            for (auto it = keyList.rbegin(); it != keyList.rend(); ++it)
                batch.key(*it, false);
        });
        if (!injected)
            return Result<json::Value>::err(std::move(injected).error());
        return Result<json::Value>::ok(textResult("Held."));
    }

    if (name == "set_clipboard") {
        Result<std::string> content = stringArg(arguments, "text");
        if (!content)
            return Result<json::Value>::err(std::move(content).error());
        if (content.value().size() > kMaxClipboardBytes)
            return Result<json::Value>::err("The text is over 16 MiB.");
        Result<int> fd = memoryFile(content.value());
        if (!fd)
            return Result<json::Value>::err(std::move(fd).error());

        Result<desktop::Desktop*> d = desktop();
        if (!d) {
            ::close(fd.value());
            return Result<json::Value>::err(std::move(d).error());
        }
        const int rawFd = fd.value();
        Result<void> injected = d.value()->inject([rawFd](desktop::Batch& batch) {
            batch.setClipboard(rawFd);
        });
        ::close(rawFd);
        if (!injected)
            return Result<json::Value>::err(std::move(injected).error());
        return Result<json::Value>::ok(textResult("On the clipboard."));
    }

    if (name == "keyboard_shortcuts") {
        const std::optional<std::string> convention = session::shortcutConvention();
        if (!convention) {
            return Result<json::Value>::err(
                "The compositor did not say which shortcut key is in use.");
        }
        const std::string accelerators = session::accelerators().value_or("");
        return Result<json::Value>::ok(textResult(shortcuts::describe(*convention, accelerators)));
    }

    if (name == "list_windows") {
        Result<desktop::Desktop*> d = desktop();
        if (!d)
            return Result<json::Value>::err(std::move(d).error());
        Result<std::vector<desktop::Window>> windows = d.value()->windows();
        if (!windows)
            return Result<json::Value>::err(std::move(windows).error());
        if (windows.value().empty())
            return Result<json::Value>::ok(textResult("No application windows are open."));
        Result<image::Layout> currentLayout = d.value()->layout();
        if (!currentLayout)
            return Result<json::Value>::err(std::move(currentLayout).error());
        const std::vector<apps::App> namedApps = apps::named();
        std::vector<std::string> lines;
        lines.reserve(windows.value().size());
        for (const desktop::Window& w : windows.value())
            lines.push_back(describeWindow(w, namedApps, currentLayout.value()));
        return Result<json::Value>::ok(textResult(strings::join(lines, "\n")));
    }

    if (name == "activate_window") {
        Result<uint32_t> handle = windowHandleArg(arguments);
        if (!handle)
            return Result<json::Value>::err(std::move(handle).error());
        Result<desktop::Desktop*> d = desktop();
        if (!d)
            return Result<json::Value>::err(std::move(d).error());
        const uint32_t h = handle.value();
        Result<void> injected = d.value()->inject([h](desktop::Batch& batch) {
            batch.activateWindow(h);
        });
        if (!injected)
            return Result<json::Value>::err(std::move(injected).error());
        Result<bool> settled = d.value()->settle(kSettleTimeout);
        if (!settled)
            return Result<json::Value>::err(std::move(settled).error());
        return Result<json::Value>::ok(textResult("Activated."));
    }

    if (name == "close_window") {
        Result<uint32_t> handle = windowHandleArg(arguments);
        if (!handle)
            return Result<json::Value>::err(std::move(handle).error());
        Result<desktop::Desktop*> d = desktop();
        if (!d)
            return Result<json::Value>::err(std::move(d).error());
        const uint32_t h = handle.value();
        Result<void> injected = d.value()->inject([h](desktop::Batch& batch) {
            batch.closeWindow(h);
        });
        if (!injected)
            return Result<json::Value>::err(std::move(injected).error());
        Result<bool> settled = d.value()->settle(kSettleTimeout);
        if (!settled)
            return Result<json::Value>::err(std::move(settled).error());
        return Result<json::Value>::ok(textResult("Asked the window to close."));
    }

    if (name == "set_window_frame") {
        Result<uint32_t> handle = windowHandleArg(arguments);
        if (!handle)
            return Result<json::Value>::err(std::move(handle).error());
        Result<double> x = numberArg(arguments, "x");
        if (!x)
            return Result<json::Value>::err(std::move(x).error());
        Result<double> y = numberArg(arguments, "y");
        if (!y)
            return Result<json::Value>::err(std::move(y).error());
        Result<double> width = numberArg(arguments, "width");
        if (!width)
            return Result<json::Value>::err(std::move(width).error());
        Result<double> height = numberArg(arguments, "height");
        if (!height)
            return Result<json::Value>::err(std::move(height).error());

        Result<desktop::Desktop*> d = desktop();
        if (!d)
            return Result<json::Value>::err(std::move(d).error());
        Result<image::Layout> currentLayout = d.value()->layout();
        if (!currentLayout)
            return Result<json::Value>::err(std::move(currentLayout).error());
        const image::Rect frame = currentLayout.value().toLogicalFrame(
            x.value(), y.value(), width.value(), height.value());

        const uint32_t h = handle.value();
        Result<void> injected = d.value()->inject([h, frame](desktop::Batch& batch) {
            batch.setWindowFrame(h, frame);
        });
        if (!injected)
            return Result<json::Value>::err(std::move(injected).error());
        Result<bool> settled = d.value()->settle(kSettleTimeout);
        if (!settled)
            return Result<json::Value>::err(std::move(settled).error());
        Result<std::vector<desktop::Window>> windows = d.value()->windows();
        if (!windows)
            return Result<json::Value>::err(std::move(windows).error());
        for (const desktop::Window& w : windows.value()) {
            if (w.handle == h) {
                const std::vector<apps::App> namedApps = apps::named();
                return Result<json::Value>::ok(
                    textResult(describeWindow(w, namedApps, currentLayout.value())));
            }
        }
        return Result<json::Value>::err("The window closed.");
    }

    if (name == "list_applications") {
        const std::vector<apps::App> appList = apps::installed();
        std::vector<std::string> lines;
        lines.reserve(appList.size());
        for (const apps::App& app : appList)
            lines.push_back(app.displayName() + " (" + app.id + ")");
        return Result<json::Value>::ok(textResult(strings::join(lines, "\n")));
    }

    if (name == "open_application") {
        Result<std::string> query = stringArg(arguments, "name");
        if (!query)
            return Result<json::Value>::err(std::move(query).error());
        const std::vector<apps::App> appList = apps::installed();
        Result<apps::App> app = apps::find(appList, query.value());
        if (!app)
            return Result<json::Value>::err(std::move(app).error());
        Result<std::unordered_set<uint32_t>> before = handles();
        if (!before)
            return Result<json::Value>::err(std::move(before).error());
        Result<uint32_t> launched = session::launchApplication(app.value().id);
        if (!launched)
            return Result<json::Value>::err(std::move(launched).error());
        Result<std::string> window = newWindow(before.value());
        if (!window)
            return Result<json::Value>::err(std::move(window).error());
        return Result<json::Value>::ok(
            textResult("Started " + app.value().displayName() + ". " + window.value()));
    }

    if (name == "open") {
        Result<std::string> rawTarget = stringArg(arguments, "target");
        if (!rawTarget)
            return Result<json::Value>::err(std::move(rawTarget).error());
        Result<std::string> target = openTarget(rawTarget.value());
        if (!target)
            return Result<json::Value>::err(std::move(target).error());
        Result<std::unordered_set<uint32_t>> before = handles();
        if (!before)
            return Result<json::Value>::err(std::move(before).error());
        Result<uint32_t> launched = session::open(target.value());
        if (!launched)
            return Result<json::Value>::err(std::move(launched).error());
        Result<std::string> window = newWindow(before.value());
        if (!window)
            return Result<json::Value>::err(std::move(window).error());
        return Result<json::Value>::ok(textResult("Opened " + target.value() + ". " + window.value()));
    }

    if (name == "actions")
        return actions(arguments);

    return Result<json::Value>::err("Unknown tool \"" + std::string(name) + "\".");
}

std::optional<json::Value> Server::handle(const json::Value& message)
{
    if (!message.contains("id"))
        return std::nullopt;
    const json::Value& id = message["id"];
    const std::string method = message["method"].toString();
    const json::Value& params = message["params"];

    json::Value result;
    if (method == "initialize") {
        const json::Value& client = params["clientInfo"];
        std::optional<std::string> clientName;
        if (client["title"].isString())
            clientName = client["title"].toString();
        else if (client["name"].isString())
            clientName = client["name"].toString();
        if (clientName && m_desktop)
            m_desktop.value()->agentName() = *clientName;

        const std::string requested = params["protocolVersion"].toString();
        std::string_view version = kProtocolVersions[0];
        for (std::string_view candidate : kProtocolVersions) {
            if (candidate == requested) {
                version = candidate;
                break;
            }
        }
        result = json::Value::object({
            {"protocolVersion", version},
            {"capabilities", json::Value::object({{"tools", json::Value::object()}})},
            {"serverInfo",
             json::Value::object({
                 {"name", "cutefish-computer-use"},
                 {"version", CUTEFISH_COMPUTER_USE_VERSION},
             })},
            {"instructions", kInstructions},
        });
    } else if (method == "ping") {
        result = json::Value::object();
    } else if (method == "tools/list") {
        result = json::Value::object({{"tools", toolDefinitions()}});
    } else if (method == "tools/call") {
        const std::string toolName = params["name"].toString();
        const json::Value arguments =
            params.contains("arguments") ? params["arguments"] : json::Value::object();
        Result<json::Value> called = call(toolName, arguments);
        result = called ? std::move(called).value() : failureResult(std::move(called).error());
    } else {
        return json::Value::object({
            {"jsonrpc", "2.0"},
            {"id", id},
            {"error",
             json::Value::object({
                 {"code", -32601},
                 {"message", "Method not found: " + method},
             })},
        });
    }

    return json::Value::object({
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", std::move(result)},
    });
}

} // namespace computer_use
