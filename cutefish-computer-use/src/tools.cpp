// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

// MCP tool schemas and read-only annotations.

#include "tools.h"

#include <cstdint>

namespace computer_use {

namespace {

namespace json = cutefish::base::json;

constexpr std::string_view kReadOnlyTools[] = {
    "screenshot",
    "zoom",
    "cursor_position",
    "keyboard_shortcuts",
    "list_windows",
    "list_applications",
};

json::Value pointSchema(const char* description)
{
    return json::Value::object({
        {"type", "number"},
        {"description", description},
    });
}

json::Value buttonSchema()
{
    return json::Value::object({
        {"type", "string"},
        {"enum", json::Value::Array {"left", "right", "middle"}},
        {"default", "left"},
    });
}

json::Value emptySchema()
{
    return json::Value::object({
        {"type", "object"},
        {"properties", json::Value::object()},
    });
}

} // namespace

bool isReadOnlyTool(std::string_view name)
{
    for (std::string_view candidate : kReadOnlyTools) {
        if (candidate == name)
            return true;
    }
    return false;
}

json::Value toolDefinitions()
{
    json::Value::Array list = {
        json::Value::object({
            {"name", "screenshot"},
            {"description",
             "Captures the whole desktop, every display, as one image, or only one window's frame at up to the display's full resolution. Coordinates of the other tools are pixels of the latest screenshot, a window's one included. Give a delay to let an application start or a page load first."},
            {"inputSchema",
             json::Value::object({
                 {"type", "object"},
                 {"properties",
                  json::Value::object({
                      {"delay",
                       json::Value::object({
                           {"type", "number"},
                           {"minimum", 0},
                           {"maximum", kMaxDelaySeconds},
                           {"description", "Seconds to wait before capturing."},
                       })},
                      {"window",
                       json::Value::object({
                           {"type", "integer"},
                           {"description",
                            "A window number from list_windows. Whatever covers the window shows too: activate it first."},
                       })},
                  })},
             })},
        }),
        json::Value::object({
            {"name", "zoom"},
            {"description",
             "Captures the screen again and shows one region of it at up to the display's full resolution, to read small text. No screenshot is needed first. The region is in pixels of the latest screenshot, and the other tools' coordinates still refer to that screenshot."},
            {"inputSchema",
             json::Value::object({
                 {"type", "object"},
                 {"properties",
                  json::Value::object({
                      {"x", pointSchema("Left edge, a screenshot pixel column.")},
                      {"y", pointSchema("Top edge, a screenshot pixel row.")},
                      {"width", pointSchema("In screenshot pixels.")},
                      {"height", pointSchema("In screenshot pixels.")},
                  })},
                 {"required", json::Value::Array {"x", "y", "width", "height"}},
             })},
        }),
        json::Value::object({
            {"name", "click"},
            {"description", "Moves the pointer to a point and clicks."},
            {"inputSchema",
             json::Value::object({
                 {"type", "object"},
                 {"properties",
                  json::Value::object({
                      {"x", pointSchema("Screenshot pixel column.")},
                      {"y", pointSchema("Screenshot pixel row.")},
                      {"button", buttonSchema()},
                      {"count",
                       json::Value::object({
                           {"type", "integer"},
                           {"minimum", 1},
                           {"maximum", 3},
                           {"default", 1},
                           {"description", "2 for a double click."},
                       })},
                      {"modifiers",
                       json::Value::object({
                           {"type", "array"},
                           {"items",
                            json::Value::object({
                                {"type", "string"},
                                {"enum", json::Value::Array {"ctrl", "shift", "alt", "super"}},
                            })},
                           {"description", "Held during the click."},
                       })},
                  })},
                 {"required", json::Value::Array {"x", "y"}},
             })},
        }),
        json::Value::object({
            {"name", "move_pointer"},
            {"description", "Moves the pointer to a point, e.g. to hover."},
            {"inputSchema",
             json::Value::object({
                 {"type", "object"},
                 {"properties",
                  json::Value::object({
                      {"x", pointSchema("Screenshot pixel column.")},
                      {"y", pointSchema("Screenshot pixel row.")},
                  })},
                 {"required", json::Value::Array {"x", "y"}},
             })},
        }),
        json::Value::object({
            {"name", "drag"},
            {"description", "Presses a button at one point, moves to another and releases it."},
            {"inputSchema",
             json::Value::object({
                 {"type", "object"},
                 {"properties",
                  json::Value::object({
                      {"start_x", pointSchema("Where the drag starts.")},
                      {"start_y", pointSchema("Where the drag starts.")},
                      {"end_x", pointSchema("Where it ends.")},
                      {"end_y", pointSchema("Where it ends.")},
                      {"button", buttonSchema()},
                  })},
                 {"required", json::Value::Array {"start_x", "start_y", "end_x", "end_y"}},
             })},
        }),
        json::Value::object({
            {"name", "mouse_down"},
            {"description",
             "Presses a mouse button and keeps it pressed, at a point if one is given; mouse_up releases it. For drags that drag cannot do. The user's own input releases it too."},
            {"inputSchema",
             json::Value::object({
                 {"type", "object"},
                 {"properties",
                  json::Value::object({
                      {"x", pointSchema("Screenshot pixel column.")},
                      {"y", pointSchema("Screenshot pixel row.")},
                      {"button", buttonSchema()},
                  })},
             })},
        }),
        json::Value::object({
            {"name", "mouse_up"},
            {"description",
             "Releases a mouse button mouse_down pressed, at a point if one is given."},
            {"inputSchema",
             json::Value::object({
                 {"type", "object"},
                 {"properties",
                  json::Value::object({
                      {"x", pointSchema("Screenshot pixel column.")},
                      {"y", pointSchema("Screenshot pixel row.")},
                      {"button", buttonSchema()},
                  })},
             })},
        }),
        json::Value::object({
            {"name", "cursor_position"},
            {"description", "Tells where the pointer is, in pixels of the latest screenshot."},
            {"inputSchema", emptySchema()},
        }),
        json::Value::object({
            {"name", "scroll"},
            {"description", "Scrolls by wheel clicks, at a point if one is given."},
            {"inputSchema",
             json::Value::object({
                 {"type", "object"},
                 {"properties",
                  json::Value::object({
                      {"x", pointSchema("Screenshot pixel column.")},
                      {"y", pointSchema("Screenshot pixel row.")},
                      {"vertical",
                       json::Value::object({
                           {"type", "integer"},
                           {"description", "Clicks; positive scrolls down."},
                       })},
                      {"horizontal",
                       json::Value::object({
                           {"type", "integer"},
                           {"description", "Clicks; positive scrolls right."},
                       })},
                  })},
             })},
        }),
        json::Value::object({
            {"name", "type_text"},
            {"description",
             "Types text into whatever has the keyboard focus. Line breaks are typed as Enter and tabs as Tab."},
            {"inputSchema",
             json::Value::object({
                 {"type", "object"},
                 {"properties",
                  json::Value::object({
                      {"text", json::Value::object({{"type", "string"}})},
                  })},
                 {"required", json::Value::Array {"text"}},
             })},
        }),
        json::Value::object({
            {"name", "press_keys"},
            {"description",
             "Presses a key or shortcut, e.g. \"Return\", \"ctrl+s\", \"ctrl+shift+t\", \"super\". Modifiers are ctrl, shift, alt and super (the Meta or Command key). A character names the key that types it on the current layout. Use type_text to enter text."},
            {"inputSchema",
             json::Value::object({
                 {"type", "object"},
                 {"properties",
                  json::Value::object({
                      {"keys", json::Value::object({{"type", "string"}})},
                      {"repeat",
                       json::Value::object({
                           {"type", "integer"},
                           {"minimum", 1},
                           {"maximum", 50},
                           {"default", 1},
                       })},
                  })},
                 {"required", json::Value::Array {"keys"}},
             })},
        }),
        json::Value::object({
            {"name", "hold_keys"},
            {"description",
             "Holds a key or shortcut down for a while, then releases it, e.g. to repeat an arrow key. Keys are named as for press_keys."},
            {"inputSchema",
             json::Value::object({
                 {"type", "object"},
                 {"properties",
                  json::Value::object({
                      {"keys", json::Value::object({{"type", "string"}})},
                      {"seconds",
                       json::Value::object({
                           {"type", "number"},
                           {"minimum", 0},
                           {"maximum", kMaxHoldSeconds},
                       })},
                  })},
                 {"required", json::Value::Array {"keys", "seconds"}},
             })},
        }),
        json::Value::object({
            {"name", "set_clipboard"},
            {"description",
             "Puts text on the clipboard, replacing what the user copied, to paste with the application's paste shortcut. Faster and more exact than type_text for long or multi-line text."},
            {"inputSchema",
             json::Value::object({
                 {"type", "object"},
                 {"properties",
                  json::Value::object({
                      {"text", json::Value::object({{"type", "string"}})},
                  })},
                 {"required", json::Value::Array {"text"}},
             })},
        }),
        json::Value::object({
            {"name", "keyboard_shortcuts"},
            {"description",
             "Tells which key applications use for shortcuts (Command or Ctrl) and lists the system shortcuts, as press_keys chords."},
            {"inputSchema", emptySchema()},
        }),
        json::Value::object({
            {"name", "list_windows"},
            {"description",
             "Lists the application windows on every desk, most recently used first, with their numbers for the window tools and their frames in screenshot pixels."},
            {"inputSchema", emptySchema()},
        }),
        json::Value::object({
            {"name", "activate_window"},
            {"description",
             "Brings a window forward and gives it the keyboard focus, restoring it if it is minimized and switching to its desk."},
            {"inputSchema",
             json::Value::object({
                 {"type", "object"},
                 {"properties",
                  json::Value::object({
                      {"window",
                       json::Value::object({
                           {"type", "integer"},
                           {"description", "The number list_windows gave it."},
                       })},
                  })},
                 {"required", json::Value::Array {"window"}},
             })},
        }),
        json::Value::object({
            {"name", "close_window"},
            {"description",
             "Asks a window to close, as its close button does. The application may ask about unsaved work first: take a screenshot afterwards."},
            {"inputSchema",
             json::Value::object({
                 {"type", "object"},
                 {"properties",
                  json::Value::object({
                      {"window",
                       json::Value::object({
                           {"type", "integer"},
                           {"description", "The number list_windows gave it."},
                       })},
                  })},
                 {"required", json::Value::Array {"window"}},
             })},
        }),
        json::Value::object({
            {"name", "set_window_frame"},
            {"description",
             "Moves and resizes a window's frame, in screenshot pixels. A maximized or full-screen window becomes a normal one; the window keeps to its size limits and stays on screen enough to grab. Returns the frame it got."},
            {"inputSchema",
             json::Value::object({
                 {"type", "object"},
                 {"properties",
                  json::Value::object({
                      {"window",
                       json::Value::object({
                           {"type", "integer"},
                           {"description", "The number list_windows gave it."},
                       })},
                      {"x", pointSchema("Left edge of the frame.")},
                      {"y", pointSchema("Top edge of the frame.")},
                      {"width", pointSchema("Frame width.")},
                      {"height", pointSchema("Frame height.")},
                  })},
                 {"required", json::Value::Array {"window", "x", "y", "width", "height"}},
             })},
        }),
        json::Value::object({
            {"name", "list_applications"},
            {"description", "Lists the installed applications, by name and id."},
            {"inputSchema", emptySchema()},
        }),
        json::Value::object({
            {"name", "open_application"},
            {"description",
             "Starts an installed application and waits a few seconds for its window."},
            {"inputSchema",
             json::Value::object({
                 {"type", "object"},
                 {"properties",
                  json::Value::object({
                      {"name",
                       json::Value::object({
                           {"type", "string"},
                           {"description", "Its name or id, as list_applications gives them."},
                       })},
                  })},
                 {"required", json::Value::Array {"name"}},
             })},
        }),
        json::Value::object({
            {"name", "open"},
            {"description", "Opens a file, folder or URL in the application that handles it."},
            {"inputSchema",
             json::Value::object({
                 {"type", "object"},
                 {"properties",
                  json::Value::object({
                      {"target",
                       json::Value::object({
                           {"type", "string"},
                           {"description", "An absolute path, a path starting with ~/, or a URL."},
                       })},
                  })},
                 {"required", json::Value::Array {"target"}},
             })},
        }),
    };

    json::Value::Array names;
    names.reserve(list.size());
    for (const json::Value& tool : list)
        names.push_back(tool["name"]);

    list.push_back(json::Value::object({
        {"name", "actions"},
        {"description",
         "Runs several of the other tools in order in one call, to save a round trip for each. Use it for steps that need no look at the screen in between, and end with a screenshot to see the result. Stops at the first step that fails and says which one. Only the image of the last screenshot or zoom step is returned."},
        {"inputSchema",
         json::Value::object({
             {"type", "object"},
             {"properties",
              json::Value::object({
                  {"steps",
                   json::Value::object({
                       {"type", "array"},
                       {"minItems", 1},
                       {"maxItems", static_cast<int64_t>(kMaxActionSteps)},
                       {"items",
                        json::Value::object({
                            {"type", "object"},
                            {"properties",
                             json::Value::object({
                                 {"tool",
                                  json::Value::object({
                                      {"type", "string"},
                                      {"enum", std::move(names)},
                                  })},
                                 {"arguments",
                                  json::Value::object({
                                      {"type", "object"},
                                      {"description",
                                       "The arguments as that tool's own schema names them."},
                                  })},
                             })},
                            {"required", json::Value::Array {"tool"}},
                        })},
                   })},
              })},
             {"required", json::Value::Array {"steps"}},
         })},
    }));

    // Agent apps may ask the user before each tool; these only look.
    for (json::Value& tool : list) {
        if (isReadOnlyTool(tool["name"].toString()))
            tool.insert("annotations", json::Value::object({{"readOnlyHint", true}}));
    }
    return json::Value(std::move(list));
}

} // namespace computer_use
