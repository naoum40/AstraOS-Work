// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

// The desktop, or a part of it, as one image: every output scaled into the
// logical layout, then down to a size a model reads whole.

#include "image.h"

#include <algorithm>
#include <cmath>
#include <csetjmp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <jpeglib.h>
#include <png.h>
#include <tuple>

namespace computer_use::image {

namespace {

constexpr int kJpegQualities[] = {85, 70, 55, 40};

struct SpanWeights
{
    size_t first = 0;
    std::vector<float> weights;
};

// Area weights: each target pixel averages the part of the source span
// `start..end` it covers, out of `limit` source pixels.
std::vector<SpanWeights> weights(double start, double end, size_t target, size_t limit)
{
    const double ratio = (end - start) / static_cast<double>(target);
    std::vector<SpanWeights> result;
    result.reserve(target);
    for (size_t i = 0; i < target; ++i) {
        const double from = start + static_cast<double>(i) * ratio;
        const double to = from + ratio;
        const size_t first = std::min(static_cast<size_t>(std::max(0.0, std::floor(from))),
                                      limit - 1);
        const size_t last = std::clamp(static_cast<size_t>(std::max(0.0, std::ceil(to))),
                                       first + 1,
                                       limit);
        SpanWeights entry;
        entry.first = first;
        entry.weights.reserve(last - first);
        for (size_t j = first; j < last; ++j) {
            const double overlap = std::max(0.0, std::min(to, static_cast<double>(j) + 1.0)
                                                 - std::max(from, static_cast<double>(j)));
            entry.weights.push_back(static_cast<float>(overlap / ratio));
        }
        result.push_back(std::move(entry));
    }
    return result;
}

std::tuple<size_t, size_t, size_t, size_t> toImage(const Layout& layout, const Rect& rect)
{
    const auto edge = [&layout](int32_t value, int32_t origin, uint32_t limit) -> size_t {
        const double scaled = std::max(0.0, std::round(static_cast<double>(value - origin) * layout.scale));
        return std::min(static_cast<size_t>(scaled), static_cast<size_t>(limit));
    };
    return {
        edge(rect.x, layout.bounds.x, layout.width),
        edge(rect.y, layout.bounds.y, layout.height),
        edge(rect.x + rect.width, layout.bounds.x, layout.width),
        edge(rect.y + rect.height, layout.bounds.y, layout.height),
    };
}

void pngWriteCallback(png_structp png, png_bytep data, png_size_t length)
{
    auto* out = static_cast<std::vector<uint8_t>*>(png_get_io_ptr(png));
    out->insert(out->end(), data, data + length);
}

void pngFlushCallback(png_structp) {}

Result<std::vector<uint8_t>> encodePng(std::span<const uint8_t> rgb, uint32_t width, uint32_t height)
{
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!png)
        return Result<std::vector<uint8_t>>::err("Could not create PNG encoder.");
    png_infop info = png_create_info_struct(png);
    if (!info) {
        png_destroy_write_struct(&png, nullptr);
        return Result<std::vector<uint8_t>>::err("Could not create PNG info.");
    }

    std::vector<uint8_t> out;
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, &info);
        return Result<std::vector<uint8_t>>::err("PNG encoding failed.");
    }

    png_set_write_fn(png, &out, pngWriteCallback, pngFlushCallback);
    png_set_compression_level(png, 1);
    png_set_IHDR(png,
                 info,
                 width,
                 height,
                 8,
                 PNG_COLOR_TYPE_RGB,
                 PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_DEFAULT,
                 PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);

    const size_t rowStride = static_cast<size_t>(width) * 3;
    for (uint32_t y = 0; y < height; ++y) {
        auto* row = const_cast<png_bytep>(rgb.data() + static_cast<size_t>(y) * rowStride);
        png_write_row(png, row);
    }
    png_write_end(png, info);
    png_destroy_write_struct(&png, &info);
    return Result<std::vector<uint8_t>>::ok(std::move(out));
}

struct JpegErrorManager
{
    jpeg_error_mgr pub;
    jmp_buf jump;
};

void jpegErrorExit(j_common_ptr cinfo)
{
    auto* mgr = reinterpret_cast<JpegErrorManager*>(cinfo->err);
    longjmp(mgr->jump, 1);
}

Result<std::vector<uint8_t>> encodeJpeg(std::span<const uint8_t> rgb,
                                        uint32_t width,
                                        uint32_t height,
                                        int quality)
{
    jpeg_compress_struct cinfo {};
    JpegErrorManager err {};
    cinfo.err = jpeg_std_error(&err.pub);
    err.pub.error_exit = jpegErrorExit;

    struct MemDest
    {
        unsigned char* buffer = nullptr;
        unsigned long size = 0;
    };
    MemDest dest;
    if (setjmp(err.jump)) {
        jpeg_destroy_compress(&cinfo);
        std::free(dest.buffer);
        return Result<std::vector<uint8_t>>::err("JPEG encoding failed.");
    }

    jpeg_create_compress(&cinfo);
    jpeg_mem_dest(&cinfo, &dest.buffer, &dest.size);

    cinfo.image_width = width;
    cinfo.image_height = height;
    cinfo.input_components = 3;
    cinfo.in_color_space = JCS_RGB;
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, quality, TRUE);
    jpeg_start_compress(&cinfo, TRUE);

    const size_t rowStride = static_cast<size_t>(width) * 3;
    while (cinfo.next_scanline < cinfo.image_height) {
        JSAMPROW row = const_cast<JSAMPROW>(rgb.data()
                                            + static_cast<size_t>(cinfo.next_scanline) * rowStride);
        jpeg_write_scanlines(&cinfo, &row, 1);
    }

    jpeg_finish_compress(&cinfo);
    jpeg_destroy_compress(&cinfo);

    std::vector<uint8_t> out(dest.buffer, dest.buffer + dest.size);
    std::free(dest.buffer);
    return Result<std::vector<uint8_t>>::ok(std::move(out));
}

} // namespace

std::optional<Rect> Rect::intersection(const Rect& other) const
{
    const int32_t left = std::max(x, other.x);
    const int32_t top = std::max(y, other.y);
    const int32_t right = std::min(x + width, other.x + other.width);
    const int32_t bottom = std::min(y + height, other.y + other.height);
    if (right <= left || bottom <= top)
        return std::nullopt;
    return Rect {left, top, right - left, bottom - top};
}

std::optional<Layout> Layout::of(std::span<const Rect> outputs)
{
    bool any = false;
    int32_t left = 0;
    int32_t top = 0;
    int32_t right = 0;
    int32_t bottom = 0;
    for (const Rect& rect : outputs) {
        if (rect.width <= 0 || rect.height <= 0)
            continue;
        if (!any) {
            left = rect.x;
            top = rect.y;
            right = rect.x + rect.width;
            bottom = rect.y + rect.height;
            any = true;
        } else {
            left = std::min(left, rect.x);
            top = std::min(top, rect.y);
            right = std::max(right, rect.x + rect.width);
            bottom = std::max(bottom, rect.y + rect.height);
        }
    }
    if (!any)
        return std::nullopt;
    return Layout::fit(Rect {left, top, right - left, bottom - top}, 1.0);
}

Layout Layout::fit(Rect bounds, double maxScale)
{
    const double w = static_cast<double>(std::max<int32_t>(bounds.width, 1));
    const double h = static_cast<double>(std::max<int32_t>(bounds.height, 1));
    const double scale = std::min({maxScale, kMaxEdge / std::max(w, h), std::sqrt(kMaxPixels / (w * h))});
    return Layout {
        bounds,
        scale,
        std::max<uint32_t>(static_cast<uint32_t>(std::round(w * scale)), 1),
        std::max<uint32_t>(static_cast<uint32_t>(std::round(h * scale)), 1),
    };
}

std::pair<double, double> Layout::toLogical(double x, double y) const
{
    x = std::clamp(x, 0.0, static_cast<double>(width) - 1.0);
    y = std::clamp(y, 0.0, static_cast<double>(height) - 1.0);
    return {
        static_cast<double>(bounds.x) + (x + 0.5) / scale,
        static_cast<double>(bounds.y) + (y + 0.5) / scale,
    };
}

std::pair<double, double> Layout::toImagePoint(double x, double y) const
{
    return {
        (x - static_cast<double>(bounds.x)) * scale,
        (y - static_cast<double>(bounds.y)) * scale,
    };
}

Rect Layout::toLogicalFrame(double x, double y, double w, double h) const
{
    return Rect {
        static_cast<int32_t>(std::round(static_cast<double>(bounds.x) + x / scale)),
        static_cast<int32_t>(std::round(static_cast<double>(bounds.y) + y / scale)),
        static_cast<int32_t>(std::max(1.0, std::round(w / scale))),
        static_cast<int32_t>(std::max(1.0, std::round(h / scale))),
    };
}

std::optional<Rect> Layout::toLogicalRect(double x, double y, double w, double h) const
{
    const int32_t left = static_cast<int32_t>(std::floor(static_cast<double>(bounds.x) + x / scale));
    const int32_t top = static_cast<int32_t>(std::floor(static_cast<double>(bounds.y) + y / scale));
    const int32_t right = static_cast<int32_t>(std::ceil(static_cast<double>(bounds.x) + (x + w) / scale));
    const int32_t bottom = static_cast<int32_t>(std::ceil(static_cast<double>(bounds.y) + (y + h) / scale));
    return Rect {left, top, right - left, bottom - top}.intersection(bounds);
}

void draw(std::span<uint8_t> canvas, const Layout& layout, const Rect& rect, const Frame& frame)
{
    const std::optional<Rect> visible = rect.intersection(layout.bounds);
    if (!visible)
        return;
    const auto [x0, y0, x1, y1] = toImage(layout, *visible);
    const size_t width = x1 > x0 ? x1 - x0 : 0;
    const size_t height = y1 > y0 ? y1 - y0 : 0;
    if (width == 0 || height == 0 || frame.width == 0 || frame.height == 0)
        return;

    const double sx = static_cast<double>(frame.width) / static_cast<double>(rect.width);
    const double sy = static_cast<double>(frame.height) / static_cast<double>(rect.height);
    const double left = static_cast<double>(visible->x - rect.x) * sx;
    const double right = static_cast<double>(visible->x + visible->width - rect.x) * sx;
    const double top = static_cast<double>(visible->y - rect.y) * sy;
    const double bottom = static_cast<double>(visible->y + visible->height - rect.y) * sy;

    const std::vector<SpanWeights> columns = weights(left, right, width, frame.width);
    std::vector<SpanWeights> rows = weights(top, bottom, height, frame.height);

    // Horizontal pass over the rows in use into floats, then vertical into
    // the canvas.
    const size_t firstRow = rows[0].first;
    size_t lastRow = firstRow;
    for (const SpanWeights& row : rows)
        lastRow = std::max(lastRow, row.first + row.weights.size());
    for (SpanWeights& row : rows)
        row.first -= firstRow;

    std::vector<float> narrowed((lastRow - firstRow) * width * 3, 0.0f);
    for (size_t y = 0; y < lastRow - firstRow; ++y) {
        const uint8_t* line = frame.data.data() + (firstRow + y) * frame.stride;
        for (size_t i = 0; i < width; ++i) {
            const SpanWeights& column = columns[i];
            float sum[3] = {0.0f, 0.0f, 0.0f};
            for (size_t k = 0; k < column.weights.size(); ++k) {
                const uint8_t* pixel = line + (column.first + k) * 4;
                const float w = column.weights[k];
                sum[0] += w * static_cast<float>(pixel[2]);
                sum[1] += w * static_cast<float>(pixel[1]);
                sum[2] += w * static_cast<float>(pixel[0]);
            }
            float* dst = narrowed.data() + (y * width + i) * 3;
            dst[0] = sum[0];
            dst[1] = sum[1];
            dst[2] = sum[2];
        }
    }

    const size_t canvasWidth = static_cast<size_t>(layout.width);
    for (size_t j = 0; j < height; ++j) {
        const SpanWeights& row = rows[j];
        uint8_t* out = canvas.data() + ((y0 + j) * canvasWidth + x0) * 3;
        for (size_t i = 0; i < width; ++i) {
            float sum[3] = {0.0f, 0.0f, 0.0f};
            for (size_t k = 0; k < row.weights.size(); ++k) {
                const float* pixel = narrowed.data() + ((row.first + k) * width + i) * 3;
                const float w = row.weights[k];
                sum[0] += w * pixel[0];
                sum[1] += w * pixel[1];
                sum[2] += w * pixel[2];
            }
            for (int c = 0; c < 3; ++c) {
                const float clamped = std::clamp(std::round(sum[c]), 0.0f, 255.0f);
                out[i * 3 + c] = static_cast<uint8_t>(clamped);
            }
        }
    }
}

Result<EncodedImage> encode(std::span<const uint8_t> rgb, uint32_t width, uint32_t height)
{
    Result<std::vector<uint8_t>> png = encodePng(rgb, width, height);
    if (!png)
        return Result<EncodedImage>::err(std::move(png).error());
    if (png.value().size() <= kMaxBytes)
        return Result<EncodedImage>::ok({std::move(png).value(), "image/png"});

    std::vector<uint8_t> jpeg;
    for (int quality : kJpegQualities) {
        Result<std::vector<uint8_t>> encoded = encodeJpeg(rgb, width, height, quality);
        if (!encoded)
            return Result<EncodedImage>::err(std::move(encoded).error());
        jpeg = std::move(encoded).value();
        if (jpeg.size() <= kMaxBytes)
            break;
    }
    return Result<EncodedImage>::ok({std::move(jpeg), "image/jpeg"});
}

std::string base64Encode(std::span<const uint8_t> bytes)
{
    static constexpr char kAlphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((bytes.size() + 2) / 3) * 4);
    for (size_t i = 0; i < bytes.size(); i += 3) {
        const uint32_t b0 = bytes[i];
        const bool has1 = i + 1 < bytes.size();
        const bool has2 = i + 2 < bytes.size();
        const uint32_t b1 = has1 ? bytes[i + 1] : 0;
        const uint32_t b2 = has2 ? bytes[i + 2] : 0;
        const uint32_t triple = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(kAlphabet[(triple >> 18) & 0x3f]);
        out.push_back(kAlphabet[(triple >> 12) & 0x3f]);
        out.push_back(has1 ? kAlphabet[(triple >> 6) & 0x3f] : '=');
        out.push_back(has2 ? kAlphabet[triple & 0x3f] : '=');
    }
    return out;
}

} // namespace computer_use::image
