// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

#pragma once

#include "image.h"
#include "keys.h"
#include "result.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct cutefish_computer_control_manager_v1;
struct cutefish_computer_control_v1;
struct ext_image_copy_capture_frame_v1;
struct ext_image_copy_capture_manager_v1;
struct ext_image_copy_capture_session_v1;
struct ext_output_image_capture_source_manager_v1;
struct wl_array;
struct wl_callback;
struct wl_display;
struct wl_output;
struct wl_registry;
struct wl_shm;
struct zxdg_output_manager_v1;
struct zxdg_output_v1;

namespace computer_use::desktop {

inline constexpr const char* kUntypable =
    "The keyboard layout cannot type that, and no text field has the focus.";

// An application window, as the compositor lists it.
struct Window
{
    uint32_t handle = 0;
    std::string appId;
    std::string title;
    // The frame in logical coordinates.
    image::Rect rect;
    bool active = false;
    bool minimized = false;
    bool hidden = false;
    bool otherDesk = false;
};

struct ScreenshotResult
{
    std::vector<uint8_t> data;
    const char* mimeType = "image/png";
    image::Layout layout;
};

// Requests sent in one go; `pause` lets the compositor and the target
// application see time pass between them.
class Batch
{
public:
    Batch(cutefish_computer_control_v1* control, wl_display* display);

    void motion(std::pair<double, double> point);
    void button(uint32_t button, bool pressed);
    void axis(int32_t horizontal, int32_t vertical);
    void key(keys::Key key, bool pressed);
    void typeText(std::string_view text);
    void activateWindow(uint32_t handle);
    void closeWindow(uint32_t handle);
    void setWindowFrame(uint32_t handle, const image::Rect& frame);
    // `fd` is a file descriptor holding the text, such as a memfd.
    void setClipboard(int fd);
    void pause(uint64_t milliseconds);

private:
    cutefish_computer_control_v1* m_control;
    wl_display* m_display;
};

class Desktop
{
public:
    ~Desktop();
    Desktop(const Desktop&) = delete;
    Desktop& operator=(const Desktop&) = delete;
    Desktop(Desktop&&) = delete;
    Desktop& operator=(Desktop&&) = delete;

    // Binds everything privileged at once: the compositor identifies this
    // process by its executable only while it is still dumpable.
    static Result<std::unique_ptr<Desktop>> connect();

    std::string& agentName() { return m_agentName; }

    // Sends `batch` and waits for the compositor to handle it. A batch must
    // release whatever it presses: a paused one is sent again from the start.
    Result<void> inject(const std::function<void(Batch&)>& batch);
    // As inject, but an untypable batch is Ok(false) rather than an error.
    Result<bool> tryInject(const std::function<void(Batch&)>& batch);

    // Waits until the screen stops changing and the focused applications have
    // read their input, for at most `timeout`; false when it did not settle.
    Result<bool> settle(std::chrono::milliseconds timeout);

    // The latest screenshot's layout, which every x and y refers to.
    Result<image::Layout> layout();
    // Screenshot pixels to logical coordinates, by the latest screenshot.
    Result<std::pair<double, double>> toLogical(double x, double y);

    // Application windows, most recently used first.
    Result<std::vector<Window>> windows();
    // Where the pointer is, in logical coordinates.
    Result<std::pair<double, double>> pointer();

    Result<ScreenshotResult> screenshot();
    // Part of the latest screenshot, at up to the displays' own resolution.
    // The latest screenshot stays what coordinates refer to.
    Result<ScreenshotResult> zoom(double x, double y, double width, double height);
    // A window's frame as it shows on screen, at up to the displays' own
    // resolution; coordinates refer to this image from now on.
    Result<ScreenshotResult> windowScreenshot(const image::Rect& frame);

private:
    Desktop() = default;

    struct Output
    {
        Desktop* desktop = nullptr;
        uint32_t global = 0;
        uint32_t version = 0;
        wl_output* output = nullptr;
        zxdg_output_v1* xdg = nullptr;
        image::Rect rect;
    };

    enum class Grant {
        None,
        Pending,
        Granted,
        Revoked,
    };

    struct CaptureState
    {
        uint32_t width = 0;
        uint32_t height = 0;
        std::vector<uint32_t> formats;
        std::optional<uint32_t> transform;
        bool done = false;
        bool stopped = false;
        bool ready = false;
        bool failed = false;
    };

    void addOutput(uint32_t global, uint32_t version);
    void attachXdgOutput(Output& output);
    void removeOutput(uint32_t global);

    Result<bool> dispatchUntil(std::chrono::steady_clock::time_point deadline,
                               const std::function<bool()>& done);
    Result<void> pump();
    void dropControl();
    std::string revoked(std::optional<uint32_t> reason);
    Result<cutefish_computer_control_v1*> ensureControl();
    Result<std::vector<uint32_t>> exchange(
        const std::function<void(cutefish_computer_control_v1*)>& send);
    Result<void> query(const std::function<void(cutefish_computer_control_v1*)>& send);

    std::vector<image::Rect> outputRects() const;
    Result<ScreenshotResult> crop(const image::Rect& region);
    Result<std::vector<std::pair<image::Rect, image::Frame>>> captureAll();
    Result<image::Frame> capture(wl_output* output);
    Result<image::Frame> captureSession(ext_image_copy_capture_session_v1* session);

    static void onRegistryGlobal(void* data,
                                 wl_registry* registry,
                                 uint32_t name,
                                 const char* interface,
                                 uint32_t version);
    static void onRegistryGlobalRemove(void* data, wl_registry* registry, uint32_t name);

    static void onXdgOutputLogicalPosition(void* data, zxdg_output_v1* xdg, int32_t x, int32_t y);
    static void onXdgOutputLogicalSize(void* data,
                                       zxdg_output_v1* xdg,
                                       int32_t width,
                                       int32_t height);
    static void onXdgOutputDone(void* data, zxdg_output_v1* xdg);
    static void onXdgOutputName(void* data, zxdg_output_v1* xdg, const char* name);
    static void onXdgOutputDescription(void* data, zxdg_output_v1* xdg, const char* description);

    static void onControlGranted(void* data, cutefish_computer_control_v1* control);
    static void onControlRevoked(void* data, cutefish_computer_control_v1* control, uint32_t reason);
    static void onControlRejected(void* data, cutefish_computer_control_v1* control, uint32_t reason);
    static void onControlWindow(void* data,
                                cutefish_computer_control_v1* control,
                                uint32_t handle,
                                const char* appId,
                                const char* title,
                                int32_t x,
                                int32_t y,
                                int32_t width,
                                int32_t height,
                                uint32_t state);
    static void onControlWindowsDone(void* data, cutefish_computer_control_v1* control);
    static void onControlPointer(void* data,
                                 cutefish_computer_control_v1* control,
                                 int32_t x,
                                 int32_t y);

    static void onCaptureBufferSize(void* data,
                                    ext_image_copy_capture_session_v1* session,
                                    uint32_t width,
                                    uint32_t height);
    static void onCaptureShmFormat(void* data,
                                   ext_image_copy_capture_session_v1* session,
                                   uint32_t format);
    static void onCaptureDmabufDevice(void* data,
                                      ext_image_copy_capture_session_v1* session,
                                      wl_array* device);
    static void onCaptureDmabufFormat(void* data,
                                      ext_image_copy_capture_session_v1* session,
                                      uint32_t format,
                                      wl_array* modifiers);
    static void onCaptureDone(void* data, ext_image_copy_capture_session_v1* session);
    static void onCaptureStopped(void* data, ext_image_copy_capture_session_v1* session);

    static void onFrameTransform(void* data,
                                 ext_image_copy_capture_frame_v1* frame,
                                 uint32_t transform);
    static void onFrameDamage(void* data,
                              ext_image_copy_capture_frame_v1* frame,
                              int32_t x,
                              int32_t y,
                              int32_t width,
                              int32_t height);
    static void onFramePresentationTime(void* data,
                                        ext_image_copy_capture_frame_v1* frame,
                                        uint32_t tvSecHi,
                                        uint32_t tvSecLo,
                                        uint32_t tvNsec);
    static void onFrameReady(void* data, ext_image_copy_capture_frame_v1* frame);
    static void onFrameFailed(void* data,
                              ext_image_copy_capture_frame_v1* frame,
                              uint32_t reason);

    static void onSettleDone(void* data, wl_callback* callback, uint32_t callbackData);

    wl_display* m_display = nullptr;
    wl_registry* m_registry = nullptr;
    wl_shm* m_shm = nullptr;
    zxdg_output_manager_v1* m_xdgOutputManager = nullptr;
    cutefish_computer_control_manager_v1* m_controlManager = nullptr;
    ext_output_image_capture_source_manager_v1* m_sources = nullptr;
    ext_image_copy_capture_manager_v1* m_copy = nullptr;

    std::vector<std::unique_ptr<Output>> m_outputs;
    cutefish_computer_control_v1* m_control = nullptr;
    Grant m_grant = Grant::None;
    std::optional<uint32_t> m_revokeReason;
    bool m_revokeReported = false;
    std::vector<uint32_t> m_rejections;
    CaptureState m_capture;
    std::vector<Window> m_windows;
    bool m_windowsDone = false;
    std::optional<std::pair<double, double>> m_pointer;
    std::optional<bool> m_settled;
    std::optional<image::Layout> m_layout;
    std::string m_agentName;
};

} // namespace computer_use::desktop
