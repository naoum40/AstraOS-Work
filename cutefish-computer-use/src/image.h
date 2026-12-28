// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include "result.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace computer_use::image {

// The long edge and the pixel count a model sees without scaling the image
// itself.
inline constexpr double kMaxEdge = 1568.0;
inline constexpr double kMaxPixels = 1150000.0;
// Agent apps refuse a tool result over 1 MB, and base64 adds a third.
inline constexpr size_t kMaxBytes = 700000;

struct Rect
{
    int32_t x = 0;
    int32_t y = 0;
    int32_t width = 0;
    int32_t height = 0;

    std::optional<Rect> intersection(const Rect& other) const;
    bool operator==(const Rect& other) const = default;
};

// Maps screenshot pixels to the compositor's global logical coordinates.
struct Layout
{
    Rect bounds;
    double scale = 1.0;
    uint32_t width = 1;
    uint32_t height = 1;

    // The whole desktop at no more than its logical size.
    static std::optional<Layout> of(std::span<const Rect> outputs);
    // `bounds` at up to `maxScale` image pixels per logical pixel.
    static Layout fit(Rect bounds, double maxScale);

    // The centre of a screenshot pixel, in logical coordinates.
    std::pair<double, double> toLogical(double x, double y) const;
    // A logical point in image pixels.
    std::pair<double, double> toImagePoint(double x, double y) const;
    // A window frame given in image pixels, in logical pixels; it may reach off
    // the desktop, which the compositor limits.
    Rect toLogicalFrame(double x, double y, double width, double height) const;
    // The logical area an image rectangle covers, whole pixels outwards, within
    // the bounds; nothing when it misses them.
    std::optional<Rect> toLogicalRect(double x, double y, double width, double height) const;

    bool operator==(const Layout& other) const = default;
};

// Pixels of one captured output: rows of 32-bit XRGB in memory order B, G, R, X.
struct Frame
{
    size_t width = 0;
    size_t height = 0;
    size_t stride = 0;
    std::vector<uint8_t> data;
};

struct EncodedImage
{
    std::vector<uint8_t> data;
    const char* mimeType = "image/png";
};

// Draws the part of `frame`, an output at `rect`, that falls in the layout's
// bounds into an RGB canvas the size of `layout`.
void draw(std::span<uint8_t> canvas, const Layout& layout, const Rect& rect, const Frame& frame);

// PNG keeps text exact, but a photo wallpaper makes it too big; JPEG fits then.
Result<EncodedImage> encode(std::span<const uint8_t> rgb, uint32_t width, uint32_t height);

std::string base64Encode(std::span<const uint8_t> bytes);

} // namespace computer_use::image
