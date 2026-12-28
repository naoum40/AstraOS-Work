// SPDX-FileCopyrightText: 2026 Reion Wong <reionwong@gmail.com>
// SPDX-License-Identifier: BSD-3-Clause

// The compositor side: outputs, the control and screen capture.

#include "desktop.h"
#include "session.h"

#include "cutefish-computer-control-v1-client-protocol.h"
#include "ext-image-capture-source-v1-client-protocol.h"
#include "ext-image-copy-capture-v1-client-protocol.h"
#include "xdg-output-unstable-v1-client-protocol.h"

#include <wayland-client.h>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <poll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

namespace computer_use::desktop {

namespace {

using SteadyClock = std::chrono::steady_clock;

// How long the user has to answer the permission prompt.
constexpr auto kConsentTimeout = std::chrono::seconds(120);
constexpr auto kPromptClose = std::chrono::milliseconds(300);
// Real input pauses the agent for two seconds; this waits out a little more.
constexpr auto kPauseTimeout = std::chrono::seconds(6);
constexpr auto kPauseRetry = std::chrono::milliseconds(500);
constexpr auto kCaptureTimeout = std::chrono::seconds(5);

uint32_t keyState(bool pressed)
{
    return pressed ? CUTEFISH_COMPUTER_CONTROL_V1_STATE_PRESSED
                   : CUTEFISH_COMPUTER_CONTROL_V1_STATE_RELEASED;
}

std::string revokeMessage(std::optional<uint32_t> reason)
{
    if (!reason)
        return "Control of the computer ended.";
    switch (*reason) {
    case CUTEFISH_COMPUTER_CONTROL_V1_REVOKE_REASON_DENIED:
        return "The user did not allow control of the computer. Do not ask again unless the user asks you to.";
    case CUTEFISH_COMPUTER_CONTROL_V1_REVOKE_REASON_STOPPED:
        return "The user stopped your control of the computer. Do not continue unless the user asks you to.";
    case CUTEFISH_COMPUTER_CONTROL_V1_REVOKE_REASON_LOCKED:
        return "The session is locked, which ended control of the computer.";
    case CUTEFISH_COMPUTER_CONTROL_V1_REVOKE_REASON_BUSY:
        return "Another app is controlling the computer.";
    case CUTEFISH_COMPUTER_CONTROL_V1_REVOKE_REASON_UNAVAILABLE:
        return "The user could not be asked for permission to control the computer.";
    default:
        return "Control of the computer ended.";
    }
}

std::string protocolError(wl_display* display)
{
    const int err = display ? wl_display_get_error(display) : errno;
    if (err != 0)
        return std::string("Lost the connection to the compositor: ") + std::strerror(err);
    return "Lost the connection to the compositor.";
}

Result<wl_display*> connectToSession()
{
    const std::optional<std::string> displayName = session::exported("WAYLAND_DISPLAY");
    if (!displayName)
        return Result<wl_display*>::err("Cannot find the Wayland display of the session.");

    const std::filesystem::path socketPath = session::runtimeDir() / *displayName;
    const std::string pathStr = socketPath.string();
    sockaddr_un addr {};
    if (pathStr.size() >= sizeof(addr.sun_path)) {
        return Result<wl_display*>::err("Cannot connect to the Wayland display " + *displayName
                                        + ": socket path too long");
    }

    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        return Result<wl_display*>::err("Cannot connect to the Wayland display " + *displayName
                                        + ": " + std::strerror(errno));
    }

    addr.sun_family = AF_UNIX;
    std::memcpy(addr.sun_path, pathStr.c_str(), pathStr.size() + 1);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        const int saved = errno;
        ::close(fd);
        return Result<wl_display*>::err("Cannot connect to the Wayland display " + *displayName
                                        + ": " + std::strerror(saved));
    }

    wl_display* display = wl_display_connect_to_fd(fd);
    if (!display) {
        const int saved = errno;
        ::close(fd);
        return Result<wl_display*>::err("Cannot connect to the Wayland display " + *displayName
                                        + ": " + std::strerror(saved));
    }
    return Result<wl_display*>::ok(display);
}

Result<wl_display*> connectToDisplay()
{
    if (std::getenv("WAYLAND_SOCKET") != nullptr || std::getenv("WAYLAND_DISPLAY") != nullptr) {
        wl_display* display = wl_display_connect(nullptr);
        if (!display) {
            return Result<wl_display*>::err(std::string("Cannot connect to the Wayland display: ")
                                            + std::strerror(errno));
        }
        return Result<wl_display*>::ok(display);
    }
    return connectToSession();
}

Result<image::EncodedImage> render(const image::Layout& layout,
                                   const std::vector<std::pair<image::Rect, image::Frame>>& frames)
{
    std::vector<uint8_t> canvas(static_cast<size_t>(layout.width)
                                    * static_cast<size_t>(layout.height) * 3,
                                0);
    for (const auto& [rect, frame] : frames)
        image::draw(canvas, layout, rect, frame);
    return image::encode(canvas, layout.width, layout.height);
}

} // namespace

Batch::Batch(cutefish_computer_control_v1* control, wl_display* display)
    : m_control(control)
    , m_display(display)
{
}

void Batch::motion(std::pair<double, double> point)
{
    cutefish_computer_control_v1_motion(m_control,
                                        wl_fixed_from_double(point.first),
                                        wl_fixed_from_double(point.second));
}

void Batch::button(uint32_t button, bool pressed)
{
    cutefish_computer_control_v1_button(m_control, button, keyState(pressed));
}

void Batch::axis(int32_t horizontal, int32_t vertical)
{
    cutefish_computer_control_v1_axis(m_control, horizontal, vertical);
}

void Batch::key(keys::Key key, bool pressed)
{
    if (key.kind == keys::Key::Kind::Code)
        cutefish_computer_control_v1_key(m_control, key.value, keyState(pressed));
    else
        cutefish_computer_control_v1_keysym(m_control, key.value, keyState(pressed));
}

void Batch::typeText(std::string_view text)
{
    const std::string nulTerminated(text);
    cutefish_computer_control_v1_type_text(m_control, nulTerminated.c_str());
}

void Batch::activateWindow(uint32_t handle)
{
    cutefish_computer_control_v1_activate_window(m_control, handle);
}

void Batch::closeWindow(uint32_t handle)
{
    cutefish_computer_control_v1_close_window(m_control, handle);
}

void Batch::setWindowFrame(uint32_t handle, const image::Rect& frame)
{
    cutefish_computer_control_v1_set_window_frame(m_control,
                                                  handle,
                                                  frame.x,
                                                  frame.y,
                                                  frame.width,
                                                  frame.height);
}

void Batch::setClipboard(int fd)
{
    cutefish_computer_control_v1_set_clipboard(m_control, fd);
}

void Batch::pause(uint64_t milliseconds)
{
    wl_display_flush(m_display);
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}

Desktop::~Desktop()
{
    dropControl();
    for (const std::unique_ptr<Output>& output : m_outputs) {
        if (output->xdg)
            zxdg_output_v1_destroy(output->xdg);
        if (output->output) {
            if (output->version >= 3)
                wl_output_release(output->output);
            else
                wl_output_destroy(output->output);
        }
    }
    m_outputs.clear();

    if (m_copy)
        ext_image_copy_capture_manager_v1_destroy(m_copy);
    if (m_sources)
        ext_output_image_capture_source_manager_v1_destroy(m_sources);
    if (m_controlManager)
        cutefish_computer_control_manager_v1_destroy(m_controlManager);
    if (m_xdgOutputManager)
        zxdg_output_manager_v1_destroy(m_xdgOutputManager);
    if (m_shm)
        wl_shm_destroy(m_shm);
    if (m_registry)
        wl_registry_destroy(m_registry);
    if (m_display)
        wl_display_disconnect(m_display);
}

Result<std::unique_ptr<Desktop>> Desktop::connect()
{
    Result<wl_display*> connected = connectToDisplay();
    if (!connected)
        return Result<std::unique_ptr<Desktop>>::err(std::move(connected).error());

    std::unique_ptr<Desktop> desktop(new Desktop());
    desktop->m_display = connected.value();
    desktop->m_registry = wl_display_get_registry(desktop->m_display);
    if (!desktop->m_registry)
        return Result<std::unique_ptr<Desktop>>::err(protocolError(desktop->m_display));

    static constexpr wl_registry_listener kRegistryListener = {
        .global = &Desktop::onRegistryGlobal,
        .global_remove = &Desktop::onRegistryGlobalRemove,
    };
    wl_registry_add_listener(desktop->m_registry, &kRegistryListener, desktop.get());
    if (wl_display_roundtrip(desktop->m_display) < 0)
        return Result<std::unique_ptr<Desktop>>::err(protocolError(desktop->m_display));

    if (!desktop->m_controlManager) {
        return Result<std::unique_ptr<Desktop>>::err(
            "This session does not let cutefish-computer-use control the computer.");
    }
    if (!desktop->m_shm)
        return Result<std::unique_ptr<Desktop>>::err("The compositor has no wl_shm.");
    if (!desktop->m_sources || !desktop->m_copy)
        return Result<std::unique_ptr<Desktop>>::err("The compositor has no screen capture.");
    if (!desktop->m_xdgOutputManager)
        return Result<std::unique_ptr<Desktop>>::err("The compositor has no xdg_output.");

    for (const std::unique_ptr<Output>& output : desktop->m_outputs)
        desktop->attachXdgOutput(*output);

    if (wl_display_roundtrip(desktop->m_display) < 0)
        return Result<std::unique_ptr<Desktop>>::err(protocolError(desktop->m_display));

    return Result<std::unique_ptr<Desktop>>::ok(std::move(desktop));
}

void Desktop::addOutput(uint32_t global, uint32_t version)
{
    auto output = std::make_unique<Output>();
    output->desktop = this;
    output->global = global;
    output->version = std::min(version, 4u);
    output->output = static_cast<wl_output*>(
        wl_registry_bind(m_registry, global, &wl_output_interface, output->version));
    if (m_xdgOutputManager)
        attachXdgOutput(*output);
    m_outputs.push_back(std::move(output));
}

void Desktop::attachXdgOutput(Output& output)
{
    if (output.xdg || !m_xdgOutputManager || !output.output)
        return;
    output.xdg = zxdg_output_manager_v1_get_xdg_output(m_xdgOutputManager, output.output);
    static constexpr zxdg_output_v1_listener kXdgOutputListener = {
        .logical_position = &Desktop::onXdgOutputLogicalPosition,
        .logical_size = &Desktop::onXdgOutputLogicalSize,
        .done = &Desktop::onXdgOutputDone,
        .name = &Desktop::onXdgOutputName,
        .description = &Desktop::onXdgOutputDescription,
    };
    zxdg_output_v1_add_listener(output.xdg, &kXdgOutputListener, &output);
}

void Desktop::removeOutput(uint32_t global)
{
    auto it = std::find_if(m_outputs.begin(), m_outputs.end(), [global](const auto& output) {
        return output->global == global;
    });
    if (it == m_outputs.end())
        return;
    Output& output = **it;
    if (output.xdg)
        zxdg_output_v1_destroy(output.xdg);
    if (output.output) {
        if (output.version >= 3)
            wl_output_release(output.output);
        else
            wl_output_destroy(output.output);
    }
    m_outputs.erase(it);
}

Result<bool> Desktop::dispatchUntil(SteadyClock::time_point deadline,
                                    const std::function<bool()>& done)
{
    for (;;) {
        if (wl_display_dispatch_pending(m_display) < 0)
            return Result<bool>::err(protocolError(m_display));
        if (done())
            return Result<bool>::ok(true);
        if (wl_display_flush(m_display) < 0 && errno != EAGAIN)
            return Result<bool>::err(protocolError(m_display));

        const auto now = SteadyClock::now();
        if (now >= deadline)
            return Result<bool>::ok(false);

        while (wl_display_prepare_read(m_display) != 0) {
            if (wl_display_dispatch_pending(m_display) < 0)
                return Result<bool>::err(protocolError(m_display));
            if (done())
                return Result<bool>::ok(true);
        }

        const auto remainingMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
        const int timeout = static_cast<int>(std::clamp<int64_t>(remainingMs, 0, INT_MAX));
        pollfd pfd {wl_display_get_fd(m_display), POLLIN, 0};
        const int ready = ::poll(&pfd, 1, timeout);
        if (ready > 0) {
            if (wl_display_read_events(m_display) < 0)
                return Result<bool>::err(protocolError(m_display));
        } else {
            wl_display_cancel_read(m_display);
            if (ready < 0 && errno != EINTR)
                return Result<bool>::err(protocolError(m_display));
        }
    }
}

Result<void> Desktop::pump()
{
    if (wl_display_prepare_read(m_display) == 0) {
        pollfd pfd {wl_display_get_fd(m_display), POLLIN, 0};
        const int ready = ::poll(&pfd, 1, 0);
        if (ready > 0) {
            if (wl_display_read_events(m_display) < 0)
                return Result<void>::err(protocolError(m_display));
        } else {
            wl_display_cancel_read(m_display);
            if (ready < 0 && errno != EINTR)
                return Result<void>::err(protocolError(m_display));
        }
    }
    if (wl_display_dispatch_pending(m_display) < 0)
        return Result<void>::err(protocolError(m_display));
    return Result<void>::ok();
}

void Desktop::dropControl()
{
    if (m_control) {
        cutefish_computer_control_v1_destroy(m_control);
        m_control = nullptr;
    }
    if (m_display)
        wl_display_flush(m_display);
}

std::string Desktop::revoked(std::optional<uint32_t> reason)
{
    m_grant = Grant::Revoked;
    m_revokeReason = reason;
    m_revokeReported = true;
    dropControl();
    return revokeMessage(reason);
}

Result<cutefish_computer_control_v1*> Desktop::ensureControl()
{
    Result<void> pumped = pump();
    if (!pumped)
        return Result<cutefish_computer_control_v1*>::err(std::move(pumped).error());

    if (m_grant == Grant::Granted && m_control)
        return Result<cutefish_computer_control_v1*>::ok(m_control);
    if (m_grant == Grant::Revoked && !m_revokeReported)
        return Result<cutefish_computer_control_v1*>::err(revoked(m_revokeReason));

    dropControl();
    m_control = cutefish_computer_control_manager_v1_request_control(m_controlManager,
                                                                     m_agentName.c_str());
    static constexpr cutefish_computer_control_v1_listener kControlListener = {
        .granted = &Desktop::onControlGranted,
        .revoked = &Desktop::onControlRevoked,
        .rejected = &Desktop::onControlRejected,
        .window = &Desktop::onControlWindow,
        .windows_done = &Desktop::onControlWindowsDone,
        .pointer = &Desktop::onControlPointer,
    };
    cutefish_computer_control_v1_add_listener(m_control, &kControlListener, this);
    m_grant = Grant::Pending;
    m_revokeReason.reset();
    m_revokeReported = false;

    Result<bool> waited = dispatchUntil(SteadyClock::now() + kConsentTimeout, [this] {
        return m_grant != Grant::Pending;
    });
    if (!waited)
        return Result<cutefish_computer_control_v1*>::err(std::move(waited).error());

    if (m_grant == Grant::Granted) {
        // The prompt takes a moment to animate away; a screenshot right
        // away would still show it.
        std::this_thread::sleep_for(kPromptClose);
        return Result<cutefish_computer_control_v1*>::ok(m_control);
    }
    if (m_grant == Grant::Revoked)
        return Result<cutefish_computer_control_v1*>::err(revoked(m_revokeReason));

    // Destroying the control withdraws the prompt.
    dropControl();
    m_grant = Grant::None;
    return Result<cutefish_computer_control_v1*>::err(
        "The user did not answer the permission prompt in time.");
}

Result<void> Desktop::inject(const std::function<void(Batch&)>& batch)
{
    Result<bool> ok = tryInject(batch);
    if (!ok)
        return Result<void>::err(std::move(ok).error());
    if (!ok.value())
        return Result<void>::err(kUntypable);
    return Result<void>::ok();
}

Result<std::vector<uint32_t>> Desktop::exchange(
    const std::function<void(cutefish_computer_control_v1*)>& send)
{
    Result<cutefish_computer_control_v1*> control = ensureControl();
    if (!control)
        return Result<std::vector<uint32_t>>::err(std::move(control).error());
    m_rejections.clear();
    send(control.value());
    if (wl_display_roundtrip(m_display) < 0)
        return Result<std::vector<uint32_t>>::err(protocolError(m_display));
    if (m_grant == Grant::Revoked && !m_revokeReported)
        return Result<std::vector<uint32_t>>::err(revoked(m_revokeReason));
    return Result<std::vector<uint32_t>>::ok(std::move(m_rejections));
}

Result<bool> Desktop::tryInject(const std::function<void(Batch&)>& batch)
{
    // The retry window starts once the control is granted; the consent
    // prompt can take minutes.
    Result<cutefish_computer_control_v1*> granted = ensureControl();
    if (!granted)
        return Result<bool>::err(std::move(granted).error());

    const auto deadline = SteadyClock::now() + kPauseTimeout;
    for (;;) {
        Result<std::vector<uint32_t>> rejections = exchange(
            [this, &batch](cutefish_computer_control_v1* control) {
                Batch b(control, m_display);
                batch(b);
            });
        if (!rejections)
            return Result<bool>::err(std::move(rejections).error());

        const std::vector<uint32_t>& list = rejections.value();
        if (list.empty())
            return Result<bool>::ok(true);

        const auto has = [&list](uint32_t reason) {
            return std::find(list.begin(), list.end(), reason) != list.end();
        };
        if (has(CUTEFISH_COMPUTER_CONTROL_V1_REJECTION_PROTECTED)) {
            return Result<bool>::err(
                "That is a system dialog, which only the user may answer. Ask the user to do it.");
        }
        if (has(CUTEFISH_COMPUTER_CONTROL_V1_REJECTION_UNTYPABLE))
            return Result<bool>::ok(false);
        if (has(CUTEFISH_COMPUTER_CONTROL_V1_REJECTION_NO_WINDOW)) {
            return Result<bool>::err(
                "That window is gone or cannot do that; list the windows again. "
                "Activate a minimized, hidden or other-desk window before moving it.");
        }
        if (has(CUTEFISH_COMPUTER_CONTROL_V1_REJECTION_PAUSED)) {
            if (SteadyClock::now() + kPauseRetry < deadline) {
                std::this_thread::sleep_for(kPauseRetry);
                continue;
            }
            return Result<bool>::err(
                "The user is using the pointer or keyboard, so your input is paused. "
                "Wait and try again.");
        }
        return Result<bool>::err("The compositor did not take the input.");
    }
}

Result<bool> Desktop::settle(std::chrono::milliseconds timeout)
{
    if (!m_control)
        return Result<bool>::ok(true);
    m_settled.reset();
    const uint32_t ms = static_cast<uint32_t>(std::clamp<int64_t>(timeout.count(), 0, UINT32_MAX));
    wl_callback* callback = cutefish_computer_control_v1_settle(m_control, ms);
    static constexpr wl_callback_listener kCallbackListener = {
        .done = &Desktop::onSettleDone,
    };
    wl_callback_add_listener(callback, &kCallbackListener, this);

    // The compositor answers by the timeout; the margin covers a busy one.
    Result<bool> waited = dispatchUntil(
        SteadyClock::now() + timeout + std::chrono::seconds(1),
        [this] { return m_settled.has_value(); });
    wl_callback_destroy(callback);
    if (!waited)
        return Result<bool>::err(std::move(waited).error());
    return Result<bool>::ok(m_settled.value_or(false));
}

Result<void> Desktop::query(const std::function<void(cutefish_computer_control_v1*)>& send)
{
    Result<std::vector<uint32_t>> rejections = exchange(send);
    if (!rejections)
        return Result<void>::err(std::move(rejections).error());
    if (!rejections.value().empty())
        return Result<void>::err("The compositor did not answer.");
    return Result<void>::ok();
}

std::vector<image::Rect> Desktop::outputRects() const
{
    std::vector<image::Rect> rects;
    rects.reserve(m_outputs.size());
    for (const std::unique_ptr<Output>& output : m_outputs)
        rects.push_back(output->rect);
    return rects;
}

Result<image::Layout> Desktop::layout()
{
    Result<void> pumped = pump();
    if (!pumped)
        return Result<image::Layout>::err(std::move(pumped).error());
    if (m_layout)
        return Result<image::Layout>::ok(*m_layout);
    const std::vector<image::Rect> rects = outputRects();
    const std::optional<image::Layout> computed = image::Layout::of(rects);
    if (!computed)
        return Result<image::Layout>::err("There is no display.");
    return Result<image::Layout>::ok(*computed);
}

Result<std::pair<double, double>> Desktop::toLogical(double x, double y)
{
    Result<image::Layout> current = layout();
    if (!current)
        return Result<std::pair<double, double>>::err(std::move(current).error());
    return Result<std::pair<double, double>>::ok(current.value().toLogical(x, y));
}

Result<std::vector<Window>> Desktop::windows()
{
    m_windows.clear();
    m_windowsDone = false;
    Result<void> queried = query([](cutefish_computer_control_v1* control) {
        cutefish_computer_control_v1_list_windows(control);
    });
    if (!queried)
        return Result<std::vector<Window>>::err(std::move(queried).error());
    if (!m_windowsDone)
        return Result<std::vector<Window>>::err("The compositor did not list the windows.");
    return Result<std::vector<Window>>::ok(std::move(m_windows));
}

Result<std::pair<double, double>> Desktop::pointer()
{
    m_pointer.reset();
    Result<void> queried = query([](cutefish_computer_control_v1* control) {
        cutefish_computer_control_v1_get_pointer(control);
    });
    if (!queried)
        return Result<std::pair<double, double>>::err(std::move(queried).error());
    if (!m_pointer)
        return Result<std::pair<double, double>>::err(
            "The compositor did not tell where the pointer is.");
    return Result<std::pair<double, double>>::ok(*m_pointer);
}

Result<ScreenshotResult> Desktop::screenshot()
{
    Result<cutefish_computer_control_v1*> granted = ensureControl();
    if (!granted)
        return Result<ScreenshotResult>::err(std::move(granted).error());

    const std::vector<image::Rect> rects = outputRects();
    const std::optional<image::Layout> computed = image::Layout::of(rects);
    if (!computed)
        return Result<ScreenshotResult>::err("There is no display.");

    Result<std::vector<std::pair<image::Rect, image::Frame>>> frames = captureAll();
    if (!frames)
        return Result<ScreenshotResult>::err(std::move(frames).error());

    Result<image::EncodedImage> encoded = render(*computed, frames.value());
    if (!encoded)
        return Result<ScreenshotResult>::err(std::move(encoded).error());

    m_layout = *computed;
    return Result<ScreenshotResult>::ok({
        std::move(encoded.value().data),
        encoded.value().mimeType,
        *computed,
    });
}

Result<ScreenshotResult> Desktop::zoom(double x, double y, double width, double height)
{
    Result<image::Layout> current = layout();
    if (!current)
        return Result<ScreenshotResult>::err(std::move(current).error());
    const std::optional<image::Rect> region = current.value().toLogicalRect(x, y, width, height);
    if (!region)
        return Result<ScreenshotResult>::err("That region is outside the screenshot.");
    return crop(*region);
}

Result<ScreenshotResult> Desktop::windowScreenshot(const image::Rect& frame)
{
    const std::vector<image::Rect> rects = outputRects();
    const std::optional<image::Layout> desktop = image::Layout::of(rects);
    if (!desktop)
        return Result<ScreenshotResult>::err("That window is off the screen.");
    const std::optional<image::Rect> region = frame.intersection(desktop->bounds);
    if (!region)
        return Result<ScreenshotResult>::err("That window is off the screen.");
    Result<ScreenshotResult> shot = crop(*region);
    if (!shot)
        return shot;
    m_layout = shot.value().layout;
    return shot;
}

Result<ScreenshotResult> Desktop::crop(const image::Rect& region)
{
    Result<cutefish_computer_control_v1*> granted = ensureControl();
    if (!granted)
        return Result<ScreenshotResult>::err(std::move(granted).error());

    Result<std::vector<std::pair<image::Rect, image::Frame>>> frames = captureAll();
    if (!frames)
        return Result<ScreenshotResult>::err(std::move(frames).error());

    double native = 1.0;
    for (const auto& [rect, frame] : frames.value()) {
        if (rect.intersection(region).has_value() && rect.width > 0)
            native = std::max(native, static_cast<double>(frame.width) / static_cast<double>(rect.width));
    }
    const image::Layout fitted = image::Layout::fit(region, native);
    Result<image::EncodedImage> encoded = render(fitted, frames.value());
    if (!encoded)
        return Result<ScreenshotResult>::err(std::move(encoded).error());

    return Result<ScreenshotResult>::ok({
        std::move(encoded.value().data),
        encoded.value().mimeType,
        fitted,
    });
}

Result<std::vector<std::pair<image::Rect, image::Frame>>> Desktop::captureAll()
{
    std::vector<uint32_t> globals;
    globals.reserve(m_outputs.size());
    for (const std::unique_ptr<Output>& output : m_outputs)
        globals.push_back(output->global);

    std::vector<std::pair<image::Rect, image::Frame>> results;
    results.reserve(globals.size());
    for (uint32_t global : globals) {
        auto it = std::find_if(m_outputs.begin(), m_outputs.end(), [global](const auto& output) {
            return output->global == global;
        });
        if (it == m_outputs.end())
            continue;
        const image::Rect rect = (*it)->rect;
        Result<image::Frame> frame = capture((*it)->output);
        if (!frame)
            return Result<std::vector<std::pair<image::Rect, image::Frame>>>::err(
                std::move(frame).error());
        results.emplace_back(rect, std::move(frame).value());
    }
    return Result<std::vector<std::pair<image::Rect, image::Frame>>>::ok(std::move(results));
}

Result<image::Frame> Desktop::capture(wl_output* output)
{
    ext_image_capture_source_v1* source =
        ext_output_image_capture_source_manager_v1_create_source(m_sources, output);
    ext_image_copy_capture_session_v1* session = ext_image_copy_capture_manager_v1_create_session(
        m_copy,
        source,
        EXT_IMAGE_COPY_CAPTURE_MANAGER_V1_OPTIONS_PAINT_CURSORS);
    m_capture = CaptureState {};
    Result<image::Frame> result = captureSession(session);
    ext_image_copy_capture_session_v1_destroy(session);
    ext_image_capture_source_v1_destroy(source);
    wl_display_flush(m_display);
    return result;
}

Result<image::Frame> Desktop::captureSession(ext_image_copy_capture_session_v1* session)
{
    static constexpr const char* kFailed = "The screen could not be captured.";
    static constexpr ext_image_copy_capture_session_v1_listener kSessionListener = {
        .buffer_size = &Desktop::onCaptureBufferSize,
        .shm_format = &Desktop::onCaptureShmFormat,
        .dmabuf_device = &Desktop::onCaptureDmabufDevice,
        .dmabuf_format = &Desktop::onCaptureDmabufFormat,
        .done = &Desktop::onCaptureDone,
        .stopped = &Desktop::onCaptureStopped,
    };
    ext_image_copy_capture_session_v1_add_listener(session, &kSessionListener, this);

    const auto deadline = SteadyClock::now() + kCaptureTimeout;
    Result<bool> negotiated = dispatchUntil(deadline, [this] {
        return m_capture.done || m_capture.stopped;
    });
    if (!negotiated)
        return Result<image::Frame>::err(std::move(negotiated).error());
    if (!m_capture.done || m_capture.stopped || m_capture.width == 0 || m_capture.height == 0)
        return Result<image::Frame>::err(kFailed);

    std::optional<uint32_t> format;
    for (uint32_t candidate : {static_cast<uint32_t>(WL_SHM_FORMAT_XRGB8888),
                               static_cast<uint32_t>(WL_SHM_FORMAT_ARGB8888)}) {
        if (std::find(m_capture.formats.begin(), m_capture.formats.end(), candidate)
            != m_capture.formats.end()) {
            format = candidate;
            break;
        }
    }
    if (!format)
        return Result<image::Frame>::err(kFailed);

    const size_t width = m_capture.width;
    const size_t height = m_capture.height;
    const size_t stride = width * 4;
    const size_t size = stride * height;

    const int fd = ::memfd_create("cutefish-computer-use", MFD_CLOEXEC);
    if (fd < 0)
        return Result<image::Frame>::err(kFailed);
    if (::ftruncate(fd, static_cast<off_t>(size)) != 0) {
        ::close(fd);
        return Result<image::Frame>::err(kFailed);
    }
    void* memory = ::mmap(nullptr, size, PROT_READ, MAP_SHARED, fd, 0);
    if (memory == MAP_FAILED) {
        ::close(fd);
        return Result<image::Frame>::err(kFailed);
    }

    wl_shm_pool* pool = wl_shm_create_pool(m_shm, fd, static_cast<int32_t>(size));
    wl_buffer* buffer = wl_shm_pool_create_buffer(pool,
                                                  0,
                                                  static_cast<int32_t>(width),
                                                  static_cast<int32_t>(height),
                                                  static_cast<int32_t>(stride),
                                                  *format);
    ext_image_copy_capture_frame_v1* frame = ext_image_copy_capture_session_v1_create_frame(session);
    static constexpr ext_image_copy_capture_frame_v1_listener kFrameListener = {
        .transform = &Desktop::onFrameTransform,
        .damage = &Desktop::onFrameDamage,
        .presentation_time = &Desktop::onFramePresentationTime,
        .ready = &Desktop::onFrameReady,
        .failed = &Desktop::onFrameFailed,
    };
    ext_image_copy_capture_frame_v1_add_listener(frame, &kFrameListener, this);
    ext_image_copy_capture_frame_v1_attach_buffer(frame, buffer);
    ext_image_copy_capture_frame_v1_damage_buffer(frame,
                                                  0,
                                                  0,
                                                  static_cast<int32_t>(width),
                                                  static_cast<int32_t>(height));
    ext_image_copy_capture_frame_v1_capture(frame);

    Result<bool> finished = dispatchUntil(deadline, [this] {
        return m_capture.ready || m_capture.failed || m_capture.stopped;
    });

    ext_image_copy_capture_frame_v1_destroy(frame);
    wl_buffer_destroy(buffer);
    wl_shm_pool_destroy(pool);

    if (!finished) {
        ::munmap(memory, size);
        ::close(fd);
        return Result<image::Frame>::err(std::move(finished).error());
    }
    if (!m_capture.ready) {
        ::munmap(memory, size);
        ::close(fd);
        return Result<image::Frame>::err(kFailed);
    }
    if (m_capture.transform && *m_capture.transform != WL_OUTPUT_TRANSFORM_NORMAL) {
        ::munmap(memory, size);
        ::close(fd);
        return Result<image::Frame>::err("Rotated displays cannot be captured yet.");
    }

    const auto* bytes = static_cast<const uint8_t*>(memory);
    image::Frame captured {width, height, stride, std::vector<uint8_t>(bytes, bytes + size)};
    ::munmap(memory, size);
    ::close(fd);
    return Result<image::Frame>::ok(std::move(captured));
}

void Desktop::onRegistryGlobal(void* data,
                               wl_registry* registry,
                               uint32_t name,
                               const char* interface,
                               uint32_t version)
{
    auto* self = static_cast<Desktop*>(data);
    if (std::strcmp(interface, cutefish_computer_control_manager_v1_interface.name) == 0) {
        self->m_controlManager = static_cast<cutefish_computer_control_manager_v1*>(
            wl_registry_bind(registry, name, &cutefish_computer_control_manager_v1_interface, 1));
    } else if (std::strcmp(interface, wl_shm_interface.name) == 0) {
        self->m_shm = static_cast<wl_shm*>(wl_registry_bind(registry, name, &wl_shm_interface, 1));
    } else if (std::strcmp(interface, ext_output_image_capture_source_manager_v1_interface.name)
               == 0) {
        self->m_sources = static_cast<ext_output_image_capture_source_manager_v1*>(
            wl_registry_bind(registry,
                             name,
                             &ext_output_image_capture_source_manager_v1_interface,
                             1));
    } else if (std::strcmp(interface, ext_image_copy_capture_manager_v1_interface.name) == 0) {
        self->m_copy = static_cast<ext_image_copy_capture_manager_v1*>(
            wl_registry_bind(registry, name, &ext_image_copy_capture_manager_v1_interface, 1));
    } else if (std::strcmp(interface, zxdg_output_manager_v1_interface.name) == 0 && version >= 2) {
        self->m_xdgOutputManager = static_cast<zxdg_output_manager_v1*>(
            wl_registry_bind(registry, name, &zxdg_output_manager_v1_interface, std::min(version, 3u)));
    } else if (std::strcmp(interface, wl_output_interface.name) == 0) {
        self->addOutput(name, version);
    }
}

void Desktop::onRegistryGlobalRemove(void* data, wl_registry*, uint32_t name)
{
    static_cast<Desktop*>(data)->removeOutput(name);
}

void Desktop::onXdgOutputLogicalPosition(void* data, zxdg_output_v1*, int32_t x, int32_t y)
{
    auto* output = static_cast<Output*>(data);
    output->rect.x = x;
    output->rect.y = y;
}

void Desktop::onXdgOutputLogicalSize(void* data, zxdg_output_v1*, int32_t width, int32_t height)
{
    auto* output = static_cast<Output*>(data);
    output->rect.width = width;
    output->rect.height = height;
}

void Desktop::onXdgOutputDone(void*, zxdg_output_v1*) {}
void Desktop::onXdgOutputName(void*, zxdg_output_v1*, const char*) {}
void Desktop::onXdgOutputDescription(void*, zxdg_output_v1*, const char*) {}

void Desktop::onControlGranted(void* data, cutefish_computer_control_v1* control)
{
    auto* self = static_cast<Desktop*>(data);
    if (self->m_control != control)
        return;
    self->m_grant = Grant::Granted;
}

void Desktop::onControlRevoked(void* data, cutefish_computer_control_v1* control, uint32_t reason)
{
    auto* self = static_cast<Desktop*>(data);
    if (self->m_control != control)
        return;
    self->m_grant = Grant::Revoked;
    self->m_revokeReason = reason;
    self->m_revokeReported = false;
}

void Desktop::onControlRejected(void* data, cutefish_computer_control_v1* control, uint32_t reason)
{
    auto* self = static_cast<Desktop*>(data);
    if (self->m_control != control)
        return;
    self->m_rejections.push_back(reason);
}

void Desktop::onControlWindow(void* data,
                              cutefish_computer_control_v1* control,
                              uint32_t handle,
                              const char* appId,
                              const char* title,
                              int32_t x,
                              int32_t y,
                              int32_t width,
                              int32_t height,
                              uint32_t state)
{
    auto* self = static_cast<Desktop*>(data);
    if (self->m_control != control)
        return;
    Window window;
    window.handle = handle;
    window.appId = appId ? appId : "";
    window.title = title ? title : "";
    window.rect = {x, y, width, height};
    window.active = (state & CUTEFISH_COMPUTER_CONTROL_V1_WINDOW_STATE_ACTIVE) != 0;
    window.minimized = (state & CUTEFISH_COMPUTER_CONTROL_V1_WINDOW_STATE_MINIMIZED) != 0;
    window.hidden = (state & CUTEFISH_COMPUTER_CONTROL_V1_WINDOW_STATE_HIDDEN) != 0;
    window.otherDesk = (state & CUTEFISH_COMPUTER_CONTROL_V1_WINDOW_STATE_OTHER_DESK) != 0;
    self->m_windows.push_back(std::move(window));
}

void Desktop::onControlWindowsDone(void* data, cutefish_computer_control_v1* control)
{
    auto* self = static_cast<Desktop*>(data);
    if (self->m_control != control)
        return;
    self->m_windowsDone = true;
}

void Desktop::onControlPointer(void* data,
                               cutefish_computer_control_v1* control,
                               int32_t x,
                               int32_t y)
{
    auto* self = static_cast<Desktop*>(data);
    if (self->m_control != control)
        return;
    self->m_pointer = {wl_fixed_to_double(x), wl_fixed_to_double(y)};
}

void Desktop::onCaptureBufferSize(void* data,
                                  ext_image_copy_capture_session_v1*,
                                  uint32_t width,
                                  uint32_t height)
{
    auto* self = static_cast<Desktop*>(data);
    self->m_capture.width = width;
    self->m_capture.height = height;
}

void Desktop::onCaptureShmFormat(void* data, ext_image_copy_capture_session_v1*, uint32_t format)
{
    static_cast<Desktop*>(data)->m_capture.formats.push_back(format);
}

void Desktop::onCaptureDmabufDevice(void*, ext_image_copy_capture_session_v1*, wl_array*) {}
void Desktop::onCaptureDmabufFormat(void*, ext_image_copy_capture_session_v1*, uint32_t, wl_array*) {}

void Desktop::onCaptureDone(void* data, ext_image_copy_capture_session_v1*)
{
    static_cast<Desktop*>(data)->m_capture.done = true;
}

void Desktop::onCaptureStopped(void* data, ext_image_copy_capture_session_v1*)
{
    static_cast<Desktop*>(data)->m_capture.stopped = true;
}

void Desktop::onFrameTransform(void* data, ext_image_copy_capture_frame_v1*, uint32_t transform)
{
    static_cast<Desktop*>(data)->m_capture.transform = transform;
}

void Desktop::onFrameDamage(void*, ext_image_copy_capture_frame_v1*, int32_t, int32_t, int32_t, int32_t) {}
void Desktop::onFramePresentationTime(void*, ext_image_copy_capture_frame_v1*, uint32_t, uint32_t, uint32_t) {}

void Desktop::onFrameReady(void* data, ext_image_copy_capture_frame_v1*)
{
    static_cast<Desktop*>(data)->m_capture.ready = true;
}

void Desktop::onFrameFailed(void* data, ext_image_copy_capture_frame_v1*, uint32_t)
{
    static_cast<Desktop*>(data)->m_capture.failed = true;
}

void Desktop::onSettleDone(void* data, wl_callback*, uint32_t callbackData)
{
    static_cast<Desktop*>(data)->m_settled = (callbackData == 1);
}

} // namespace computer_use::desktop
