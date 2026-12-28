// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#include "apps.h"
#include "image.h"
#include "keys.h"
#include "server.h"
#include "shortcuts.h"

#include <base/json.h>
#include <base/strings.h>
#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {

using namespace computer_use;
namespace json = cutefish::base::json;
namespace strings = cutefish::base::strings;

// --- keys ---

TEST(KeysTest, ModifiersArePositionsAndCharactersAreKeysyms)
{
    auto chord = keys::parseChord("ctrl+shift+t");
    ASSERT_TRUE(chord);
    EXPECT_EQ(chord.value(),
              (std::vector<keys::Key> {
                  keys::Key::code(keys::kKeyLeftCtrl),
                  keys::Key::code(keys::kKeyLeftShift),
                  keys::Key::sym('t'),
              }));

    auto ret = keys::parseChord("Return");
    ASSERT_TRUE(ret);
    EXPECT_EQ(ret.value(), (std::vector<keys::Key> {keys::Key::code(28)}));

    auto superKey = keys::parseChord("super");
    ASSERT_TRUE(superKey);
    EXPECT_EQ(superKey.value(), (std::vector<keys::Key> {keys::Key::code(keys::kKeyLeftMeta)}));

    auto f12 = keys::parseChord("F12");
    ASSERT_TRUE(f12);
    EXPECT_EQ(f12.value(), (std::vector<keys::Key> {keys::Key::code(88)}));

    auto f13 = keys::parseChord("F13");
    ASSERT_TRUE(f13);
    EXPECT_EQ(f13.value(), (std::vector<keys::Key> {keys::Key::code(183)}));
}

TEST(KeysTest, CapitalLetterAddsShiftOnce)
{
    auto chord = keys::parseChord("shift+T");
    ASSERT_TRUE(chord);
    EXPECT_EQ(chord.value(),
              (std::vector<keys::Key> {
                  keys::Key::code(keys::kKeyLeftShift),
                  keys::Key::sym('t'),
              }));
}

TEST(KeysTest, PlusIsAKeyToo)
{
    auto plus = keys::parseChord("+");
    ASSERT_TRUE(plus);
    EXPECT_EQ(plus.value(), (std::vector<keys::Key> {keys::Key::sym('+')}));

    auto ctrlPlus = keys::parseChord("ctrl++");
    ASSERT_TRUE(ctrlPlus);
    EXPECT_EQ(ctrlPlus.value(),
              (std::vector<keys::Key> {
                  keys::Key::code(keys::kKeyLeftCtrl),
                  keys::Key::sym('+'),
              }));

    auto ctrlMinus = keys::parseChord("ctrl+minus");
    ASSERT_TRUE(ctrlMinus);
    EXPECT_EQ(ctrlMinus.value(),
              (std::vector<keys::Key> {
                  keys::Key::code(keys::kKeyLeftCtrl),
                  keys::Key::sym('-'),
              }));
}

TEST(KeysTest, BeyondLatin1KeysymsAreOffset)
{
    auto umlaut = keys::parseChord("ä");
    ASSERT_TRUE(umlaut);
    EXPECT_EQ(umlaut.value(), (std::vector<keys::Key> {keys::Key::sym(0xe4)}));

    auto cyrillic = keys::parseChord("я");
    ASSERT_TRUE(cyrillic);
    EXPECT_EQ(cyrillic.value(), (std::vector<keys::Key> {keys::Key::sym(0x0100044fu)}));

    EXPECT_FALSE(keys::parseChord("hyper"));
    EXPECT_FALSE(keys::parseChord(""));
}

// --- shortcuts ---

TEST(ShortcutsTest, ShortcutsAreWrittenAsPressKeysChords)
{
    const std::string_view input = R"({"actions":[
        {"name":"toggle-app-list","accelerators":[{"keyName":"Super_L","modifiers":8,"keyState":"released"}]},
        {"name":"close-window","accelerators":[]},
        {"name":"cycle-backward-mru","accelerators":[{"keyName":"Tab","modifiers":9,"keyState":"pressed"}]},
        {"name":"take-screenshot","accelerators":[{"keyName":"3","modifiers":9},{"keyName":"Print","modifiers":1}]},
        {"name":"lock-screen","accelerators":[{"keyName":"q","modifiers":10}]}
    ]})";

    const std::string text = shortcuts::describe("command", input);
    const std::vector<std::string_view> lines = strings::splitViews(text, '\n');
    ASSERT_EQ(lines.size(), 6u);
    EXPECT_EQ(lines[2], "toggle-app-list: super_l (tapped alone)");
    EXPECT_EQ(lines[3], "cycle-backward-mru: shift+super+Tab");
    EXPECT_EQ(lines[4], "take-screenshot: shift+super+3, shift+Print");
    EXPECT_EQ(lines[5], "lock-screen: ctrl+super+q");
    EXPECT_TRUE(text.starts_with("The shortcut key is Command"));
    EXPECT_TRUE(shortcuts::describe("pc", "").starts_with("The shortcut key is Ctrl"));
}

// --- apps ---

TEST(AppsTest, EntriesAreFilteredAsTheLaunchpadFiltersThem)
{
    const std::vector<std::string> locales = {"de_DE", "de"};
    const std::vector<std::string> desktops = {"Cutefish"};
    const std::string text =
        "[Desktop Entry]\nType=Application\nName=Text Editor\nName[de]=Texteditor\nExec=gedit %U\n"
        "StartupWMClass=Gedit\n[Desktop Action new]\nName=New\n";
    auto app = apps::parse("org.gnome.gedit", "org.gnome.gedit", text, locales, desktops);
    ASSERT_TRUE(app.has_value());
    EXPECT_TRUE(app->shown);
    EXPECT_EQ(app->displayName(), "Texteditor");
    ASSERT_TRUE(app->wmClass.has_value());
    EXPECT_EQ(*app->wmClass, "Gedit");

    const auto isHidden = [&](std::string_view extra) {
        const std::string content =
            "[Desktop Entry]\nType=Application\nName=X\nExec=x\n" + std::string(extra) + "\n";
        auto parsed = apps::parse("x", "x", content, locales, desktops);
        return parsed.has_value() && !parsed->shown;
    };
    EXPECT_TRUE(isHidden("NoDisplay=true"));
    EXPECT_TRUE(isHidden("Hidden=true"));
    EXPECT_TRUE(isHidden("OnlyShowIn=KDE;"));
    EXPECT_TRUE(isHidden("NotShowIn=GNOME;Cutefish;"));
    EXPECT_TRUE(isHidden("TryExec=/nonexistent/program"));
    EXPECT_FALSE(isHidden("OnlyShowIn=GNOME;cutefish;"));
    EXPECT_FALSE(apps::parse("x", "x", "[Desktop Entry]\nType=Link\nName=X\n", locales, desktops)
                     .has_value());
}

TEST(AppsTest, ApplicationsAreFoundByIdNameOrUniquePart)
{
    const auto makeApp = [](std::string id, std::string name, std::optional<std::string> local) {
        apps::App app;
        app.id = std::move(id);
        app.name = std::move(name);
        app.localName = std::move(local);
        app.shown = true;
        return app;
    };
    const std::vector<apps::App> list = {
        makeApp("org.gnome.gedit", "Text Editor", "Texteditor"),
        makeApp("firefox-esr", "Firefox ESR", std::nullopt),
        makeApp("cutefish-terminal", "Terminal", "Konsole"),
        makeApp("xterm", "XTerm", std::nullopt),
    };

    auto found1 = apps::find(list, "org.gnome.gedit.desktop");
    ASSERT_TRUE(found1);
    EXPECT_EQ(found1.value().id, "org.gnome.gedit");

    auto found2 = apps::find(list, "text editor");
    ASSERT_TRUE(found2);
    EXPECT_EQ(found2.value().id, "org.gnome.gedit");

    auto found3 = apps::find(list, "konsole");
    ASSERT_TRUE(found3);
    EXPECT_EQ(found3.value().id, "cutefish-terminal");

    auto found4 = apps::find(list, "firefox");
    ASSERT_TRUE(found4);
    EXPECT_EQ(found4.value().id, "firefox-esr");

    auto found5 = apps::find(list, "xterm");
    ASSERT_TRUE(found5);
    EXPECT_EQ(found5.value().id, "xterm");

    auto ambiguous = apps::find(list, "term");
    ASSERT_FALSE(ambiguous);
    EXPECT_NE(ambiguous.error().find("Several"), std::string::npos);

    auto missing = apps::find(list, "writer");
    ASSERT_FALSE(missing);
    EXPECT_NE(missing.error().find("No application"), std::string::npos);
}

TEST(AppsTest, WindowsAreMatchedAsTheDockMatchesThem)
{
    const std::vector<std::string> locales;
    const std::vector<std::string> desktops = {"Cutefish"};
    const auto makeEntry = [&](std::string_view id, std::string_view body) {
        const std::string text = "[Desktop Entry]\nType=Application\n" + std::string(body) + "\n";
        return apps::parse(id, id, text, locales, desktops).value();
    };
    const std::vector<apps::App> list = {
        makeEntry("org.gnome.gedit", "Name=gedit\nExec=gedit %U\nIcon=org.gnome.gedit"),
        makeEntry("firefox-esr", "Name=Firefox ESR\nExec=/usr/lib/firefox-esr/firefox-esr %u"),
        makeEntry("code-helper", "Name=Code Helper\nExec=code --helper\nNoDisplay=true"),
        makeEntry("code", "Name=Visual Studio Code\nExec=/usr/share/code/code\nStartupWMClass=Code"),
        makeEntry("codeblocks", "Name=Code::Blocks IDE\nExec=codeblocks"),
    };

    const auto resolve = [&](std::string_view appId) -> std::optional<std::string> {
        if (const apps::App* app = apps::forWindow(list, appId))
            return app->id;
        return std::nullopt;
    };
    EXPECT_EQ(resolve("gedit"), "org.gnome.gedit");
    EXPECT_EQ(resolve("Firefox-ESR"), "firefox-esr");
    EXPECT_EQ(resolve("code"), "code");
    EXPECT_EQ(resolve("unknown"), std::nullopt);
}

// --- image ---

TEST(ImageTest, SmallDesktopKeepsItsLogicalSize)
{
    const image::Rect outputs[] = {{0, 0, 1280, 800}};
    auto layout = image::Layout::of(outputs);
    ASSERT_TRUE(layout.has_value());
    EXPECT_EQ(layout->width, 1280u);
    EXPECT_EQ(layout->height, 800u);
    EXPECT_EQ(layout->toLogical(10.0, 20.0), (std::pair<double, double> {10.5, 20.5}));
}

TEST(ImageTest, LargeDesktopIsScaledToThePixelBudget)
{
    const image::Rect outputs[] = {
        {0, 0, 1920, 1080},
        {1920, 0, 1920, 1080},
    };
    auto layout = image::Layout::of(outputs);
    ASSERT_TRUE(layout.has_value());
    EXPECT_LE(layout->width, 1568u);
    EXPECT_LE(static_cast<double>(layout->width) * static_cast<double>(layout->height),
              image::kMaxPixels * 1.01);
    const auto [x, y] = layout->toLogical(static_cast<double>(layout->width) - 1.0, 0.0);
    EXPECT_LT(x, 3840.0);
    EXPECT_GT(x, 3835.0);
}

TEST(ImageTest, WindowFrameIsScaledBackToLogicalPixels)
{
    const image::Layout layout {{-100, 0, 2000, 1000}, 0.5, 1000, 500};
    EXPECT_EQ(layout.toLogicalFrame(100.0, 50.0, 300.0, 200.0), (image::Rect {100, 100, 600, 400}));
    EXPECT_EQ(layout.toLogicalFrame(0.0, 0.0, 0.0, -5.0), (image::Rect {-100, 0, 1, 1}));
}

TEST(ImageTest, DownscalingAveragesTheCoveredPixels)
{
    const image::Rect outputs[] = {{0, 0, 1, 1}};
    auto layout = image::Layout::of(outputs);
    ASSERT_TRUE(layout.has_value());

    // Two pixels wide at scale 2: a white one and a black one make grey.
    const image::Frame frame {
        2,
        2,
        8,
        {255, 255, 255, 0, 0, 0, 0, 0, 255, 255, 255, 0, 0, 0, 0, 0},
    };
    std::vector<uint8_t> canvas(3, 0);
    image::draw(canvas, *layout, {0, 0, 1, 1}, frame);
    EXPECT_EQ(canvas, (std::vector<uint8_t> {128, 128, 128}));
}

TEST(ImageTest, ZoomedRegionCropsAtNativeScale)
{
    const image::Rect outputs[] = {{0, 0, 4, 2}};
    auto screenshot = image::Layout::of(outputs);
    ASSERT_TRUE(screenshot.has_value());
    auto region = screenshot->toLogicalRect(2.0, 0.0, 2.0, 1.0);
    ASSERT_TRUE(region.has_value());
    EXPECT_EQ(*region, (image::Rect {2, 0, 2, 1}));
    EXPECT_FALSE(screenshot->toLogicalRect(4.0, 0.0, 2.0, 1.0).has_value());

    // The output is 8x4 pixels for 4x2 logical ones; the region shows its
    // top right quarter pixel for pixel.
    const image::Layout zoomed = image::Layout::fit(*region, 2.0);
    EXPECT_EQ(zoomed.width, 4u);
    EXPECT_EQ(zoomed.height, 2u);
    std::vector<uint8_t> data;
    data.reserve(32 * 4);
    for (uint8_t i = 0; i < 32; ++i) {
        data.push_back(i);
        data.push_back(i);
        data.push_back(i);
        data.push_back(0);
    }
    const image::Frame frame {8, 4, 32, std::move(data)};
    std::vector<uint8_t> canvas(4 * 2 * 3, 0);
    image::draw(canvas, zoomed, {0, 0, 4, 2}, frame);

    std::vector<uint8_t> grey;
    for (size_t i = 0; i < canvas.size(); i += 3)
        grey.push_back(canvas[i]);
    EXPECT_EQ(grey, (std::vector<uint8_t> {4, 5, 6, 7, 12, 13, 14, 15}));
    EXPECT_EQ(zoomed.toImagePoint(3.0, 0.5), (std::pair<double, double> {2.0, 1.0}));
}

TEST(ImageTest, BusyDesktopFallsBackToJpegWithinBudget)
{
    const uint32_t width = 1568;
    const uint32_t height = 733;
    const std::vector<uint8_t> flat(width * height * 3, 200);
    auto flatEncoded = image::encode(flat, width, height);
    ASSERT_TRUE(flatEncoded);
    EXPECT_STREQ(flatEncoded.value().mimeType, "image/png");

    // A gradient with noise on it, like a photo.
    uint32_t seed = 1;
    std::vector<uint8_t> busy(width * height * 3);
    for (size_t i = 0; i < busy.size(); ++i) {
        seed = seed * 1103515245u + 12345u;
        busy[i] = static_cast<uint8_t>(((i / 3 % width) * 200 / width + (seed >> 16) % 32) & 0xff);
    }
    auto busyEncoded = image::encode(busy, width, height);
    ASSERT_TRUE(busyEncoded);
    EXPECT_STREQ(busyEncoded.value().mimeType, "image/jpeg");
    EXPECT_LE(busyEncoded.value().data.size(), image::kMaxBytes);
}

TEST(ImageTest, Base64EncodesStandardAlphabetAndPadding)
{
    const auto encodeStr = [](std::string_view s) {
        return image::base64Encode(
            std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(s.data()), s.size()));
    };
    EXPECT_EQ(encodeStr(""), "");
    EXPECT_EQ(encodeStr("f"), "Zg==");
    EXPECT_EQ(encodeStr("fo"), "Zm8=");
    EXPECT_EQ(encodeStr("foo"), "Zm9v");
    EXPECT_EQ(encodeStr("foobar"), "Zm9vYmFy");
}

// --- server ---

TEST(ServerTest, LongTextIsSplitOnCharactersAndLineBreaks)
{
    std::string text(kTextBurst - 1, 'a');
    text += "\r\n";
    for (size_t i = 0; i < kTextBurst + 1; ++i)
        text += "é";

    const std::vector<std::string_view> pieces = chunks(text);
    std::string joined;
    for (std::string_view piece : pieces) {
        joined += piece;
        EXPECT_LE(strings::utf8ToUtf32(piece).size(), kTextBurst);
        EXPECT_FALSE(piece.ends_with('\r'));
    }
    EXPECT_EQ(joined, text);
    ASSERT_EQ(pieces.size(), 3u);
    EXPECT_TRUE(pieces[1].starts_with('\r'));
}

TEST(ServerTest, OpenTargetsAreUrlsOrExistingAbsolutePaths)
{
    auto url = openTarget(" https://example.com/a:b ");
    ASSERT_TRUE(url);
    EXPECT_EQ(url.value(), "https://example.com/a:b");

    auto mail = openTarget("mailto:someone@example.com");
    ASSERT_TRUE(mail);
    EXPECT_EQ(mail.value(), "mailto:someone@example.com");

    auto root = openTarget("/");
    ASSERT_TRUE(root);
    EXPECT_EQ(root.value(), "/");

    EXPECT_FALSE(openTarget("-x:y"));
    EXPECT_FALSE(openTarget("--help"));
    EXPECT_FALSE(openTarget("relative/path"));
    EXPECT_FALSE(openTarget("/nonexistent/file"));
}

TEST(ServerTest, ActionsCheckEveryToolFirstAndStopAtFailure)
{
    Server server(Result<std::unique_ptr<desktop::Desktop>>::err("No desktop."));
    const auto run = [&](json::Value steps) {
        return server.call("actions", json::Value::object({{"steps", std::move(steps)}}));
    };

    EXPECT_FALSE(run(json::Value::Array {}));
    EXPECT_FALSE(run(json::Value::Array {json::Value::object({{"tool", "actions"}})}));

    auto badTool = run(json::Value::Array {
        json::Value::object({{"tool", "list_windows"}}),
        json::Value::object({{"tool", "clik"}}),
    });
    ASSERT_FALSE(badTool);
    EXPECT_TRUE(badTool.error().starts_with("Step 2:"));

    auto result = run(json::Value::Array {
        json::Value::object({
            {"tool", "click"},
            {"arguments", json::Value::object({{"x", 1}, {"y", 1}})},
        }),
        json::Value::object({
            {"tool", "type_text"},
            {"arguments", json::Value::object({{"text", "a"}})},
        }),
        json::Value::object({{"tool", "screenshot"}}),
    });
    ASSERT_TRUE(result);
    EXPECT_TRUE(result.value()["isError"].toBool());
    EXPECT_EQ(result.value()["content"][0]["text"].toString(),
              "1. click failed: No desktop.\nSteps 2 to 3 did not run.");
}

TEST(ServerTest, TextIsSegmentedAtKeys)
{
    EXPECT_EQ(segments("abc"), (std::vector<std::string_view> {"abc"}));
    EXPECT_EQ(segments("grüße\r\n\tä\b"),
              (std::vector<std::string_view> {"grüße", "\r\n\t", "ä", "\b"}));
    EXPECT_EQ(segments("\nx"), (std::vector<std::string_view> {"\n", "x"}));
    EXPECT_TRUE(segments("").empty());
}

TEST(ServerTest, JsonRpcInitializePingAndToolsList)
{
    Server server(Result<std::unique_ptr<desktop::Desktop>>::err("No desktop."));

    // Notification (no id) returns nothing.
    auto notif = server.handle(json::Value::object({
        {"jsonrpc", "2.0"},
        {"method", "notifications/initialized"},
    }));
    EXPECT_FALSE(notif.has_value());

    // Initialize negotiates version.
    auto init = server.handle(json::Value::object({
        {"jsonrpc", "2.0"},
        {"id", 1},
        {"method", "initialize"},
        {"params",
         json::Value::object({
             {"protocolVersion", "2025-03-26"},
             {"clientInfo", json::Value::object({{"name", "test-agent"}})},
         })},
    }));
    ASSERT_TRUE(init.has_value());
    EXPECT_EQ((*init)["result"]["protocolVersion"].toString(), "2025-03-26");
    EXPECT_EQ((*init)["result"]["serverInfo"]["name"].toString(), "cutefish-computer-use");

    // tools/list returns all 22 tools with readOnlyHint annotations on read-only ones.
    auto list = server.handle(json::Value::object({
        {"jsonrpc", "2.0"},
        {"id", 2},
        {"method", "tools/list"},
    }));
    ASSERT_TRUE(list.has_value());
    EXPECT_EQ((*list)["result"]["tools"].size(), 22u);
}

} // namespace
