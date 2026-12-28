// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

// Installed applications, from their desktop entries, filtered as the
// Cutefish application registry filters them.

#include "apps.h"
#include "session.h"

#include <base/strings.h>
#include <unicode/unistr.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <unordered_set>
#include <utility>

namespace computer_use::apps {

namespace {

namespace fs = std::filesystem;
namespace strings = cutefish::base::strings;

std::string toLower(std::string_view text)
{
    icu::UnicodeString unicode = icu::UnicodeString::fromUTF8(
        icu::StringPiece(text.data(), static_cast<int32_t>(text.size())));
    unicode.toLower();
    std::string out;
    unicode.toUTF8String(out);
    return out;
}

// The locale's names for Name[...] lookups, most specific first: zh_CN.UTF-8
// gives zh_CN and zh.
std::vector<std::string> localeNames()
{
    std::string locale;
    for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANG"}) {
        if (std::optional<std::string> value = session::variable(name)) {
            locale = std::move(*value);
            break;
        }
    }
    std::string_view base = locale;
    if (const size_t cut = base.find_first_of(".@"); cut != std::string_view::npos)
        base = base.substr(0, cut);
    if (base.empty() || base == "C" || base == "POSIX")
        return {};
    std::vector<std::string> names;
    names.emplace_back(base);
    if (const size_t underscore = base.find('_'); underscore != std::string_view::npos)
        names.emplace_back(base.substr(0, underscore));
    return names;
}

bool isExecutableFile(const fs::path& path)
{
    struct stat st;
    if (::stat(path.c_str(), &st) != 0)
        return false;
    return S_ISREG(st.st_mode) && (st.st_mode & 0111) != 0;
}

bool executableExists(std::string_view program)
{
    if (program.find('/') != std::string_view::npos)
        return isExecutableFile(fs::path(program));
    const std::string pathEnv =
        session::variable("PATH").value_or("/usr/local/bin:/usr/bin:/bin");
    for (std::string_view dir : strings::splitViews(pathEnv, ':')) {
        if (isExecutableFile(fs::path(dir) / program))
            return true;
    }
    return false;
}

bool listedIn(std::string_view list, std::span<const std::string> desktops)
{
    for (std::string_view wanted : strings::splitViews(list, ';')) {
        for (const std::string& desktop : desktops) {
            if (strings::equalsIgnoreAsciiCase(desktop, wanted))
                return true;
        }
    }
    return false;
}

std::vector<fs::path> applicationDirs()
{
    const std::string home = session::variable("HOME").value_or("");
    const std::string dataHome =
        session::variable("XDG_DATA_HOME").value_or(home + "/.local/share");
    const std::string dataDirs =
        session::variable("XDG_DATA_DIRS").value_or("/usr/local/share:/usr/share");

    std::vector<fs::path> dirs;
    if (!dataHome.empty())
        dirs.push_back(fs::path(dataHome) / "applications");
    for (std::string_view dir : strings::splitViews(dataDirs, ':')) {
        if (!dir.empty())
            dirs.push_back(fs::path(dir) / "applications");
    }
    return dirs;
}

// Desktop files under `dir`, with their ids: the path below it, with dashes
// for slashes.
void desktopFiles(const fs::path& dir,
                  const std::string& prefix,
                  std::vector<std::pair<std::string, fs::path>>& files)
{
    std::error_code ec;
    fs::directory_iterator it(dir, ec);
    if (ec)
        return;
    for (const fs::directory_entry& entry : it) {
        const fs::path path = entry.path();
        const std::string name = path.filename().string();
        std::error_code typeEc;
        if (entry.is_directory(typeEc) && !typeEc) {
            desktopFiles(path, prefix + name + "-", files);
        } else if (name.ends_with(".desktop")) {
            const std::string stem = name.substr(0, name.size() - 8);
            files.emplace_back(prefix + stem, path);
        }
    }
}

std::optional<std::string> readTextFile(const fs::path& path)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
        return std::nullopt;
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    return buffer.str();
}

// Every application entry, the first of each id winning, shown or not.
std::vector<App> entries()
{
    const std::vector<std::string> locales = localeNames();
    const std::string currentDesktop =
        session::variable("XDG_CURRENT_DESKTOP").value_or("Cutefish");
    std::vector<std::string> desktops;
    for (std::string_view desktop :
         strings::splitViews(currentDesktop, ':', strings::SplitBehavior::SkipEmptyParts)) {
        desktops.emplace_back(desktop);
    }

    std::unordered_set<std::string> seen;
    std::vector<App> apps;
    for (const fs::path& dir : applicationDirs()) {
        std::vector<std::pair<std::string, fs::path>> files;
        desktopFiles(dir, "", files);
        for (const auto& [id, path] : files) {
            if (!seen.insert(id).second)
                continue;
            const std::optional<std::string> text = readTextFile(path);
            if (!text)
                continue;
            const std::string fileName = path.stem().string();
            if (std::optional<App> app = parse(id, fileName, *text, locales, desktops))
                apps.push_back(std::move(*app));
        }
    }
    return apps;
}

// Whether `value` is `prefix` or starts with it followed by a word break.
bool startsWithWord(std::string_view value, std::string_view prefix)
{
    if (prefix.empty() || !value.starts_with(prefix))
        return false;
    const std::string_view rest = value.substr(prefix.size());
    return rest.empty() || rest[0] == '-' || rest[0] == '.' || rest[0] == '_' || rest[0] == ' ';
}

bool nameEquals(const App& app, const std::string& lowerQuery)
{
    if (toLower(app.name) == lowerQuery)
        return true;
    return app.localName && toLower(*app.localName) == lowerQuery;
}

bool nameContains(const App& app, const std::string& lowerQuery)
{
    if (toLower(app.name).find(lowerQuery) != std::string::npos)
        return true;
    return app.localName && toLower(*app.localName).find(lowerQuery) != std::string::npos;
}

} // namespace

std::optional<App> parse(std::string_view id,
                         std::string_view fileName,
                         std::string_view text,
                         std::span<const std::string> locales,
                         std::span<const std::string> desktops)
{
    bool inEntry = false;
    std::vector<std::pair<std::string_view, std::string_view>> values;
    for (std::string_view line : strings::splitViews(text, '\n')) {
        line = strings::trimmed(line);
        if (line.starts_with('[')) {
            inEntry = (line == "[Desktop Entry]");
        } else if (inEntry) {
            if (const size_t eq = line.find('='); eq != std::string_view::npos) {
                values.emplace_back(strings::trimmed(line.substr(0, eq)),
                                    strings::trimmed(line.substr(eq + 1)));
            }
        }
    }

    const auto get = [&values](std::string_view key) -> std::optional<std::string_view> {
        for (const auto& [k, value] : values) {
            if (k == key)
                return value;
        }
        return std::nullopt;
    };
    const auto yes = [&get](std::string_view key) -> bool {
        const std::optional<std::string_view> value = get(key);
        return value && strings::equalsIgnoreAsciiCase(*value, "true");
    };

    if (get("Type") != std::optional<std::string_view>("Application"))
        return std::nullopt;

    const std::string name(get("Name").value_or(""));
    std::optional<std::string> localName;
    for (const std::string& locale : locales) {
        if (const std::optional<std::string_view> local = get("Name[" + locale + "]")) {
            if (*local != name)
                localName = std::string(*local);
            break;
        }
    }

    std::string program;
    if (const std::optional<std::string_view> exec = get("Exec")) {
        const std::vector<std::string> words = strings::splitWhitespace(*exec);
        if (!words.empty()) {
            std::string_view first = words[0];
            while (!first.empty() && first.front() == '"')
                first.remove_prefix(1);
            while (!first.empty() && first.back() == '"')
                first.remove_suffix(1);
            program = std::string(first);
        }
    }

    const bool hidden = yes("Hidden");
    const bool noDisplay = yes("NoDisplay");
    const std::optional<std::string_view> exec = get("Exec");
    const std::optional<std::string_view> tryExec = get("TryExec");
    const std::optional<std::string_view> onlyShowIn = get("OnlyShowIn");
    const std::optional<std::string_view> notShowIn = get("NotShowIn");

    const bool shown = !hidden
        && !noDisplay
        && !name.empty()
        && ((exec && !exec->empty()) || yes("DBusActivatable"))
        && (!tryExec || tryExec->empty() || executableExists(*tryExec))
        && (!onlyShowIn || onlyShowIn->empty() || listedIn(*onlyShowIn, desktops))
        && !(notShowIn && listedIn(*notShowIn, desktops));

    App app;
    app.id = std::string(id);
    app.name = name;
    app.localName = std::move(localName);
    if (const std::optional<std::string_view> wmClass = get("StartupWMClass"))
        app.wmClass = std::string(*wmClass);
    app.program = std::move(program);
    app.icon = std::string(get("Icon").value_or(""));
    app.fileName = std::string(fileName);
    app.hidden = hidden;
    app.noDisplay = noDisplay;
    app.shown = shown;
    return app;
}

std::vector<App> installed()
{
    std::vector<App> apps;
    for (App& app : entries()) {
        if (app.shown)
            apps.push_back(std::move(app));
    }
    std::sort(apps.begin(), apps.end(), [](const App& a, const App& b) {
        return toLower(a.displayName()) < toLower(b.displayName());
    });
    return apps;
}

std::vector<App> named()
{
    std::vector<App> apps;
    for (App& app : entries()) {
        if (!app.hidden && !app.name.empty())
            apps.push_back(std::move(app));
    }
    return apps;
}

const App* forWindow(std::span<const App> apps, std::string_view appId)
{
    const std::string wanted = toLower(strings::trimmed(appId));
    if (wanted.empty())
        return nullptr;

    const App* best = nullptr;
    uint32_t bestScore = 0;
    uint32_t bestPreference = 0;

    for (const App& app : apps) {
        const std::string id = toLower(app.id);
        const std::string wmClass = app.wmClass ? toLower(strings::trimmed(*app.wmClass)) : "";
        const std::pair<bool, uint32_t> rules[] = {
            {id == wanted, 100},
            {wmClass == wanted, 95},
            {startsWithWord(wmClass, wanted), 70},
            {startsWithWord(id, wanted), 60},
            {startsWithWord(toLower(app.fileName), wanted), 60},
            {startsWithWord(toLower(app.program), wanted), 55},
            {startsWithWord(toLower(app.icon), wanted), 55},
            {startsWithWord(toLower(app.name), wanted), 50},
        };
        uint32_t score = 0;
        for (const auto& [hit, value] : rules) {
            if (hit && value > score)
                score = value;
        }
        if (score == 0)
            continue;
        // On equal scores, a launcher entry beats one for another desktop,
        // and either beats a NoDisplay helper.
        const uint32_t preference = app.shown ? 2u : (app.noDisplay ? 0u : 1u);
        if (best == nullptr || score > bestScore
            || (score == bestScore && preference > bestPreference)) {
            best = &app;
            bestScore = score;
            bestPreference = preference;
        }
    }
    return best;
}

Result<App> find(std::span<const App> apps, std::string_view query)
{
    query = strings::trimmed(query);
    if (query.ends_with(".desktop"))
        query.remove_suffix(8);
    const std::string lowerQuery = toLower(query);
    if (lowerQuery.empty())
        return Result<App>::err("Name an application.");

    for (const App& app : apps) {
        if (toLower(app.id) == lowerQuery)
            return Result<App>::ok(app);
    }
    for (const App& app : apps) {
        if (nameEquals(app, lowerQuery))
            return Result<App>::ok(app);
    }

    std::vector<const App*> matches;
    for (const App& app : apps) {
        if (toLower(app.id).find(lowerQuery) != std::string::npos
            || nameContains(app, lowerQuery)) {
            matches.push_back(&app);
        }
    }
    if (matches.size() == 1)
        return Result<App>::ok(*matches[0]);
    if (matches.empty()) {
        return Result<App>::err("No application is called \"" + lowerQuery
                                + "\". Use list_applications.");
    }

    std::vector<std::string> names;
    const size_t limit = std::min<size_t>(matches.size(), 10);
    names.reserve(limit);
    for (size_t i = 0; i < limit; ++i)
        names.push_back(matches[i]->displayName() + " (" + matches[i]->id + ")");
    return Result<App>::err("Several applications match \"" + lowerQuery + "\": "
                            + strings::join(names, ", ") + ". Give the id.");
}

} // namespace computer_use::apps
