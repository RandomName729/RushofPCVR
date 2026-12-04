// SPDX-FileCopyrightText: Copyright 2024-2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_video.h>
#include <cmrc/cmrc.hpp>
#include <stb_image.h>

#include "common/assert.h"
#include "common/elf_info.h"
#include "common/io_file.h"
#include "common/logging/formatter.h"
#include "common/scope_exit.h"
#include "core/debug_state.h"
#include "core/devtools/layer.h"
#include "core/emulator_settings.h"
#include "core/known_title.h"
#include "core/libraries/kernel/time.h"
#include "core/libraries/pad/pad.h"
#include "core/libraries/system/userservice.h"
#include "core/user_settings.h"
#include "imgui/renderer/imgui_core.h"
#include "input/controller.h"
#include "input/input_handler.h"
#include "input/input_mouse.h"
#include "core/vr/vr_runtime.h"
#include "sdl_window.h"
#include "video_core/renderdoc.h"

#ifdef __APPLE__
#include <SDL3/SDL_metal.h>
#endif
#include <core/emulator_settings.h>
#include "core/libraries/mouse/sdl_mouse.h"

CMRC_DECLARE(res);

namespace Frontend {

using namespace Libraries::Pad;

// Flat mode's mouse wheel (see the wheel in WaitEvent): the arms glide to where the wheel puts
// them, quickly and easing in at the end, so each notch is a smooth move and not a jump. A timer
// moves both sticks a step every few milliseconds while they are not there yet.
namespace FlatWheel {
static constexpr float Widest = 125.0f;
static constexpr Uint32 TickMs = 5;
static std::atomic<float> target{0.0f}; // -1 (together) to 1 (apart)
static std::atomic<float> shown{0.0f};
static std::atomic<bool> gliding{false};
static float glide_ms = 25.0f; // time constant (SHADPS4_FLAT_WHEEL_GLIDE_MS, 0: jump)

static void Set(Input::GameController* pad, float spread) {
    // Where the game still has its dead zone (its build was not patched), the sticks start past
    // it: smaller amounts would do nothing.
    static const float dead_zone =
        Core::KnownTitle::RushSticksWithoutDeadZone() ? 0.0f : 30.0f;
    const float size =
        spread == 0.0f ? 0.0f : dead_zone + std::abs(spread) * (Widest - dead_zone);
    const int stick = static_cast<int>(std::lround(spread < 0.0f ? -size : size));
    pad->Axes(Input::Axis::LeftX, Input::GetAxis(-0x80, 0x7f, -stick), Input::Axis::RightX,
              Input::GetAxis(-0x80, 0x7f, stick));
}

static Uint32 Tick(void* userdata, SDL_TimerID, Uint32) {
    auto* pad = static_cast<Input::GameController*>(userdata);
    const float goal = target.load();
    float now = shown.load();
    const float left = goal - now;
    if (std::abs(left) < 0.004f) {
        now = goal;
    } else {
        now += left * (1.0f - std::exp(-static_cast<float>(TickMs) / glide_ms));
    }
    shown = now;
    Set(pad, std::abs(now) < 0.004f ? 0.0f : now);
    if (now == goal) {
        gliding = false;
        // A notch that came in just now is picked up by a new timer.
        if (target.load() != goal && !gliding.exchange(true)) {
            return TickMs;
        }
        return 0;
    }
    return TickMs;
}
} // namespace FlatWheel

static OrbisPadButtonDataOffset SDLGamepadToOrbisButton(u8 button) {
    using OPBDO = OrbisPadButtonDataOffset;

    switch (button) {
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
        return OPBDO::Down;
    case SDL_GAMEPAD_BUTTON_DPAD_UP:
        return OPBDO::Up;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
        return OPBDO::Left;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
        return OPBDO::Right;
    case SDL_GAMEPAD_BUTTON_SOUTH:
        return OPBDO::Cross;
    case SDL_GAMEPAD_BUTTON_NORTH:
        return OPBDO::Triangle;
    case SDL_GAMEPAD_BUTTON_WEST:
        return OPBDO::Square;
    case SDL_GAMEPAD_BUTTON_EAST:
        return OPBDO::Circle;
    case SDL_GAMEPAD_BUTTON_START:
        return OPBDO::Options;
    case SDL_GAMEPAD_BUTTON_TOUCHPAD:
        return OPBDO::TouchPad;
    case SDL_GAMEPAD_BUTTON_BACK:
        return OPBDO::TouchPad;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
        return OPBDO::L1;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
        return OPBDO::R1;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK:
        return OPBDO::L3;
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK:
        return OPBDO::R3;
    default:
        return OPBDO::None;
    }
}

static Uint32 SDLCALL PollController(void* userdata, SDL_TimerID timer_id, Uint32 interval) {
    auto* controller = reinterpret_cast<Input::GameController*>(userdata);
    controller->UpdateAxisSmoothing();
    controller->Gyro(0);
    controller->Acceleration(0);
    return interval;
}

static Uint32 SDLCALL PollControllerLightColour(void* userdata, SDL_TimerID timer_id,
                                                Uint32 interval) {
    auto* controller = reinterpret_cast<Input::GameController*>(userdata);
    controller->PollLightColour();
    return interval;
}

/// Flat mode with keyboard and mouse: the window keeps the mouse (hidden, held inside it) so
/// that moving it turns the view. Asked for again whenever the window gets the mouse back.
static void LockFlatMouse(SDL_Window* window, const char* why) {
    if (SDL_GetWindowRelativeMouseMode(window)) {
        return;
    }
    if (SDL_SetWindowRelativeMouseMode(window, true)) {
        LOG_INFO(Input, "Flat mode: the mouse is held by the game ({})", why);
    } else {
        LOG_WARNING(Input, "Flat mode: the mouse could not be held ({}): {}", why, SDL_GetError());
    }
}

WindowSDL::WindowSDL(s32 width_, s32 height_, Input::GameControllers* controllers_,
                     std::string_view window_title)
    : width{width_}, height{height_}, controllers{*controllers_} {
    if (!SDL_SetHint(SDL_HINT_APP_NAME, "shadPS4")) {
        UNREACHABLE_MSG("Failed to set SDL window hint: {}", SDL_GetError());
    }
    // With SHADPS4_HEADLESS there is no display to show the game on: the frames go to a VR host
    // (or nowhere), and SDL only has to provide events.
    const bool headless = std::getenv("SHADPS4_HEADLESS") != nullptr;
    if (headless) {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "dummy");
    }
    LOG_INFO(Input, "Initializing SDL video subsystem");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        UNREACHABLE_MSG("Failed to initialize SDL video subsystem: {}", SDL_GetError());
    }
    LOG_INFO(Input, "SDL video subsystem initialized");
    if (!SDL_Init(SDL_INIT_CAMERA)) {
        LOG_ERROR(Input, "Failed to initialize SDL camera subsystem: {}", SDL_GetError());
    }
    SDL_InitSubSystem(SDL_INIT_AUDIO);

    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetStringProperty(props, SDL_PROP_WINDOW_CREATE_TITLE_STRING,
                          std::string(window_title).c_str());
#ifdef ENABLE_BACHATA_RUNTIME
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, 0);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, 0);
#else
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_X_NUMBER, SDL_WINDOWPOS_CENTERED);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_Y_NUMBER, SDL_WINDOWPOS_CENTERED);
#endif
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, width);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, height);
    SDL_SetNumberProperty(props, SDL_PROP_WINDOW_CREATE_FLAGS_NUMBER,
                          headless ? 0 : SDL_WINDOW_VULKAN);
    SDL_SetBooleanProperty(props, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true);
    LOG_INFO(Input, "Creating SDL Vulkan window");
    window = SDL_CreateWindowWithProperties(props);
    LOG_INFO(Input, "SDL Vulkan window creation returned");
    SDL_DestroyProperties(props);
    if (window == nullptr) {
        UNREACHABLE_MSG("Failed to create window handle: {}", SDL_GetError());
    }

    SDL_SetWindowMinimumSize(window, 640, 360);

    bool error = false;
    const SDL_DisplayID displayIndex = SDL_GetDisplayForWindow(window);
    if (displayIndex < 0) {
        LOG_ERROR(Frontend, "Error getting display index: {}", SDL_GetError());
        error = true;
    }
    const SDL_DisplayMode* displayMode;
    if ((displayMode = SDL_GetCurrentDisplayMode(displayIndex)) == 0) {
        LOG_ERROR(Frontend, "Error getting display mode: {}", SDL_GetError());
        error = true;
    }
    if (!error) {
        SDL_SetWindowFullscreenMode(
            window, EmulatorSettings.GetFullScreenMode() == "Fullscreen" ? displayMode : NULL);
    }
    SDL_SetWindowFullscreen(window, EmulatorSettings.IsFullScreen());
    SDL_SyncWindow(window);

#ifndef ENABLE_BACHATA_RUNTIME
    SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    // SHADPS4_TEST_VIRTUAL_GAMEPADS=<n>, for tests: that many gamepads that nobody holds, an
    // Xbox controller first and DualSenses after it, as if they were plugged in.
    if (const char* count = std::getenv("SHADPS4_TEST_VIRTUAL_GAMEPADS"); count != nullptr) {
        for (int i = 0; i < std::clamp(std::atoi(count), 0, 4); ++i) {
            SDL_VirtualJoystickDesc desc;
            SDL_INIT_INTERFACE(&desc);
            desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
            desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
            desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
            desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
            desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
            desc.vendor_id = i == 0 ? 0x045e : 0x054c;
            desc.product_id = i == 0 ? 0x028e : 0x0ce6;
            desc.name = i == 0 ? "Test Xbox 360 Controller" : "Test DualSense";
            const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
            LOG_INFO(Input, "Test gamepad {} plugged in: {}", desc.name, id != 0 ? "yes" : SDL_GetError());
        }
    }
#endif

#if defined(SDL_PLATFORM_WIN32)
    window_info.type = WindowSystemType::Windows;
    window_info.render_surface = SDL_GetPointerProperty(SDL_GetWindowProperties(window),
                                                        SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
#elif defined(SDL_PLATFORM_LINUX) || defined(__FreeBSD__)
    // SDL doesn't have a platform define for FreeBSD AAAAAAAAAA
    if (SDL_strcmp(SDL_GetCurrentVideoDriver(), "x11") == 0) {
        window_info.type = WindowSystemType::X11;
        window_info.display_connection = SDL_GetPointerProperty(
            SDL_GetWindowProperties(window), SDL_PROP_WINDOW_X11_DISPLAY_POINTER, NULL);
        window_info.render_surface = (void*)SDL_GetNumberProperty(
            SDL_GetWindowProperties(window), SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
    } else if (SDL_strcmp(SDL_GetCurrentVideoDriver(), "wayland") == 0) {
        window_info.type = WindowSystemType::Wayland;
        window_info.display_connection = SDL_GetPointerProperty(
            SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, NULL);
        window_info.render_surface = SDL_GetPointerProperty(
            SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, NULL);
    }
#elif defined(SDL_PLATFORM_MACOS)
    window_info.type = WindowSystemType::Metal;
    window_info.render_surface = SDL_Metal_GetLayer(SDL_Metal_CreateView(window));
#endif
    if (headless) {
        window_info = {};
    }
    // input handler init-s
    Input::ControllerOutput::LinkJoystickAxes();
    Input::ParseInputConfig(std::string(Common::ElfInfo::Instance().GameSerial()));
#ifndef ENABLE_BACHATA_RUNTIME
    controllers.TryOpenSDLControllers();
#endif

    if (EmulatorSettings.IsBackgroundControllerInput()) {
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    }

    // Flat mode with keyboard and mouse: the window keeps the mouse, which turns the view.
    if (Core::Vr::Runtime::Instance().FlatUsesMouse() && !headless) {
        LOG_INFO(Input, "Flat mode: the mouse turns the view (Alt+Tab to get it back, click the "
                        "window to hand it to the game again)");
        LockFlatMouse(window, "the window opened");
    }
}

WindowSDL::~WindowSDL() = default;

void WindowSDL::SetIcon(const std::filesystem::path& path) {
#ifdef ENABLE_BACHATA_RUNTIME
    // Desktop X11 icons become a megabyte-scale property request. The embedded Android X server
    // does not need window-manager metadata, and processing it blocks Vulkan WSI negotiation.
    return;
#endif
    if (!std::filesystem::exists(path)) {
        LOG_WARNING(Core, "Could not find icon file '{}', using default icon.",
                    fmt::UTF(path.u8string()));
        SetDefaultWindowIcon(window);
        return;
    }

    Common::FS::IOFile file{path, Common::FS::FileAccessMode::Read,
                            Common::FS::FileType::BinaryFile,
                            Common::FS::FileShareFlag::ShareReadWrite};
    if (!file.IsOpen()) {
        LOG_ERROR(Core, "Failed to open window icon file '{}'.", fmt::UTF(path.u8string()));
        SetDefaultWindowIcon(window);
        return;
    }

    const u64 fileSize = file.GetSize();
    std::vector<u8> buf(fileSize);
    const size_t bytesRead = file.ReadRaw<u8>(buf.data(), fileSize);
    file.Close();
    if (bytesRead < fileSize) {
        LOG_ERROR(Core, "Failed to read window icon file '{}'.", fmt::UTF(path.u8string()));
        SetDefaultWindowIcon(window);
        return;
    }

    SetWindowIcon(window, buf);
}

void WindowSDL::WaitEvent() {
    // Called on main thread
    SDL_Event event;

    if (!SDL_WaitEvent(&event)) {
        return;
    }

    if (Libraries::Mouse::PushSDLEvent(event)) {
        return;
    }

    if (ImGui::Core::ProcessEvent(&event)) {
        return;
    }

    switch (event.type) {
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_MAXIMIZED:
    case SDL_EVENT_WINDOW_RESTORED:
        OnResize();
        break;
    case SDL_EVENT_WINDOW_MINIMIZED:
    case SDL_EVENT_WINDOW_EXPOSED:
        is_shown = event.type == SDL_EVENT_WINDOW_EXPOSED;
        OnResize();
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_MOUSE_WHEEL_OFF:
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        // Flat mode: a click into the window while the mouse is free hands it to the game; that
        // click fires nothing.
        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
            Core::Vr::Runtime::Instance().FlatUsesMouse() &&
            !SDL_GetWindowRelativeMouseMode(window)) {
            LockFlatMouse(window, "the window was clicked");
            break;
        }
        // Flat mode with keyboard and mouse: the mouse wheel moves the two arms apart (up) or
        // together (down). The sticks, which move each arm, are free there: both are held off
        // the middle by the same amount, the left one to the left and the right one to the right.
        // The wheel's own amount is used (a smooth-scrolling wheel turns in fractions of a
        // notch), 6 notches from the middle to the widest (SHADPS4_FLAT_WHEEL_NOTCHES), both
        // sticks set at once. In this mode the game is patched so that the arms are where the
        // sticks point, without its dead zone (see PatchRushArms in known_title.cpp); the sticks
        // glide to the wheel's new spot in well under a tenth of a second (FlatWheel above),
        // starting at once.
        if (event.type == SDL_EVENT_MOUSE_WHEEL &&
            Core::Vr::Runtime::Instance().FlatUsesMouse()) {
            static const auto env_number = [](const char* name, float fallback, float lowest,
                                              float highest) {
                const char* value = std::getenv(name);
                return value == nullptr || *value == '\0'
                           ? fallback
                           : std::clamp(static_cast<float>(std::atof(value)), lowest, highest);
            };
            static const float notches_to_widest =
                env_number("SHADPS4_FLAT_WHEEL_NOTCHES", 6.0f, 1.0f, 30.0f);
            static const bool glide = [&] {
                FlatWheel::glide_ms = env_number("SHADPS4_FLAT_WHEEL_GLIDE_MS", 25.0f, 0.0f, 500.0f);
                return FlatWheel::glide_ms > 0.0f;
            }();
            const float steps = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.y
                                                                                 : event.wheel.y;
            float spread = std::clamp(FlatWheel::target.load() + steps / notches_to_widest, -1.0f,
                                      1.0f);
            if (std::abs(spread) < 0.01f) {
                spread = 0.0f;
            }
            FlatWheel::target = spread;
            auto* pad = controllers[0];
            if (!glide) {
                FlatWheel::shown = spread;
                FlatWheel::Set(pad, spread);
            } else if (!FlatWheel::gliding.exchange(true)) {
                // The first step now, the rest from the timer.
                if (FlatWheel::Tick(pad, 0, 0) != 0) {
                    SDL_AddTimer(FlatWheel::TickMs, FlatWheel::Tick, pad);
                }
            }
            break;
        }
        // Flat mode with keyboard and mouse: A and D lean the head left and right, S or Ctrl
        // ducks, while held (the game does not see these keys).
        if ((event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) &&
            Core::Vr::Runtime::Instance().FlatUsesMouse()) {
            using Move = Core::Vr::Runtime::FlatMove;
            std::optional<Move> move;
            switch (event.key.scancode) {
            case SDL_SCANCODE_A:
                move = Move::LeanLeft;
                break;
            case SDL_SCANCODE_D:
                move = Move::LeanRight;
                break;
            case SDL_SCANCODE_S:
            case SDL_SCANCODE_LCTRL:
            case SDL_SCANCODE_RCTRL:
                move = Move::Duck;
                break;
            default:
                break;
            }
            if (move) {
                Core::Vr::Runtime::Instance().FlatBody(*move, event.type == SDL_EVENT_KEY_DOWN);
                break;
            }
        }
        OnKeyboardMouseInput(&event);
        break;
    case SDL_EVENT_MOUSE_MOTION:
        if (Core::Vr::Runtime::Instance().FlatUsesMouse()) {
            if (SDL_GetWindowRelativeMouseMode(window)) {
                Core::Vr::Runtime::Instance().FlatMouseMoved(event.motion.xrel, event.motion.yrel);
            } else if (SDL_GetKeyboardFocus() == window) {
                LockFlatMouse(window, "the mouse moved in the window");
            }
        }
        break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        // Back from another window: the mouse turns the view again.
        if (Core::Vr::Runtime::Instance().FlatUsesMouse()) {
            LockFlatMouse(window, "the window got the focus");
        }
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        if (Core::Vr::Runtime::Instance().FlatUsesMouse() &&
            SDL_GetWindowRelativeMouseMode(window)) {
            SDL_SetWindowRelativeMouseMode(window, false);
            LOG_INFO(Input, "Flat mode: the mouse is free (the window lost the focus)");
        }
        break;
    case SDL_EVENT_GAMEPAD_ADDED:
    case SDL_EVENT_GAMEPAD_REMOVED:
#ifndef ENABLE_BACHATA_RUNTIME
        controllers.TryOpenSDLControllers();
#endif
        break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
    case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN:
    case SDL_EVENT_GAMEPAD_TOUCHPAD_UP:
    case SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION:
    case SDL_EVENT_GAMEPAD_SENSOR_UPDATE:
        OnGamepadEvent(&event);
        break;
    case SDL_EVENT_QUIT:
        is_open = false;
        break;
    case SDL_EVENT_QUIT_DIALOG:
        Overlay::ToggleQuitWindow();
        break;
    case SDL_EVENT_TOGGLE_FULLSCREEN: {
        if (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) {
            SDL_SetWindowFullscreen(window, 0);
        } else {
            SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN);
        }
        break;
    }
    case SDL_EVENT_TOGGLE_PAUSE:
        if (DebugState.IsGuestThreadsPaused()) {
            LOG_INFO(Frontend, "Game Resumed");
            DebugState.ResumeGuestThreads();
        } else {
            LOG_INFO(Frontend, "Game Paused");
            DebugState.PauseGuestThreads();
        }
        break;
    case SDL_EVENT_CHANGE_CONTROLLER:
        UNREACHABLE_MSG("todo");
        break;
    case SDL_EVENT_TOGGLE_SIMPLE_FPS:
        Overlay::ToggleSimpleFps();
        break;
    case SDL_EVENT_RELOAD_INPUTS:
        Input::ParseInputConfig(std::string(Common::ElfInfo::Instance().GameSerial()));
        break;
    case SDL_EVENT_MOUSE_TO_JOYSTICK:
        SDL_SetWindowRelativeMouseMode(this->GetSDLWindow(),
                                       Input::ToggleMouseModeTo(Input::MouseMode::Joystick));
        break;
    case SDL_EVENT_MOUSE_TO_GYRO:
        SDL_SetWindowRelativeMouseMode(this->GetSDLWindow(),
                                       Input::ToggleMouseModeTo(Input::MouseMode::Gyro));
        break;
    case SDL_EVENT_MOUSE_TO_TOUCHPAD:
        SDL_SetWindowRelativeMouseMode(this->GetSDLWindow(),
                                       Input::ToggleMouseModeTo(Input::MouseMode::Touchpad));
        SDL_SetWindowRelativeMouseMode(this->GetSDLWindow(), false);
        break;
    case SDL_EVENT_ADD_VIRTUAL_USER:
        for (int i = 0; i < 4; i++) {
            if (controllers[i]->user_id == -1) {
                auto u = UserManagement.GetUserByPlayerIndex(i + 1);
                if (!u) {
                    break;
                }
                controllers[i]->user_id = u->user_id;
                controllers[i]->ConnectController(controllers[i]->m_sdl_gamepad);
                UserManagement.LoginUser(u, i + 1);
                break;
            }
        }
        break;
    case SDL_EVENT_REMOVE_VIRTUAL_USER:
        LOG_INFO(Input, "Remove user");
        for (int i = 3; i >= 0; i--) {
            if (controllers[i]->user_id != -1) {
                UserManagement.LogoutUser(UserManagement.GetUserByID(controllers[i]->user_id));
                controllers[i]->DisconnectController();
                controllers[i]->user_id = -1;
                break;
            }
        }
        break;
    case SDL_EVENT_RDOC_CAPTURE:
        if (VideoCore::IsRenderDocLoaded()) {
            VideoCore::TriggerCapture();
        } else {
            VideoCore::RequestScreenshot(VideoCore::ScreenshotRequest::GameOnly);
        }
        break;
    case SDL_EVENT_SCREENSHOT_WITH_OVERLAYS:
        VideoCore::RequestScreenshot(VideoCore::ScreenshotRequest::WithOverlays);
        break;
    default:
        break;
    }
}

void WindowSDL::InitTimers() {
    for (int i = 0; i < 4; ++i) {
        SDL_AddTimer(4, &PollController, controllers[i]);
    }
    SDL_AddTimer(33, Input::MousePolling, (void*)controllers[0]);
}

void WindowSDL::RequestKeyboard() {
    if (keyboard_grab == 0) {
        SDL_RunOnMainThread(
            [](void* userdata) { SDL_StartTextInput(static_cast<SDL_Window*>(userdata)); }, window,
            true);
    }
    keyboard_grab++;
}

void WindowSDL::ReleaseKeyboard() {
    ASSERT(keyboard_grab > 0);
    keyboard_grab--;
    if (keyboard_grab == 0) {
        SDL_RunOnMainThread(
            [](void* userdata) { SDL_StopTextInput(static_cast<SDL_Window*>(userdata)); }, window,
            true);
    }
}

void WindowSDL::OnResize() {
    SDL_GetWindowSizeInPixels(window, &width, &height);
    ImGui::Core::OnResize();
}

Uint32 wheelOffCallback(void* og_event, Uint32 timer_id, Uint32 interval) {
    SDL_Event off_event = *(SDL_Event*)og_event;
    off_event.type = SDL_EVENT_MOUSE_WHEEL_OFF;
    SDL_PushEvent(&off_event);
    delete (SDL_Event*)og_event;
    return 0;
}

void WindowSDL::OnKeyboardMouseInput(const SDL_Event* event) {
    using Libraries::Pad::OrbisPadButtonDataOffset;

    // get the event's id, if it's keyup or keydown
    const bool input_down = event->type == SDL_EVENT_KEY_DOWN ||
                            event->type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                            event->type == SDL_EVENT_MOUSE_WHEEL;
    Input::InputEvent input_event = Input::InputBinding::GetInputEventFromSDLEvent(*event);

    // if it's a wheel event, make a timer that turns it off after a set time
    if (event->type == SDL_EVENT_MOUSE_WHEEL) {
        const SDL_Event* copy = new SDL_Event(*event);
        SDL_AddTimer(33, wheelOffCallback, (void*)copy);
    }

    // add/remove it from the list
    bool inputs_changed = Input::UpdatePressedKeys(input_event);

    // update bindings
    if (inputs_changed) {
        Input::ActivateOutputsFromInputs();
    }
}

void WindowSDL::OnGamepadEvent(const SDL_Event* event) {
    bool input_down = event->type == SDL_EVENT_GAMEPAD_AXIS_MOTION ||
                      event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    Input::InputEvent input_event = Input::InputBinding::GetInputEventFromSDLEvent(*event);

    // The PS button is nothing a title ever sees. In a headset it resets the view.
    if ((event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
         event->type == SDL_EVENT_GAMEPAD_BUTTON_UP) &&
        event->gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE) {
        Core::Vr::Runtime::Instance().NotePadButton(Core::Vr::Runtime::PadButton::Home,
                                                    event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
    }

    // Flat mode: the d-pad turns the view while it is held, and the title does not see it.
    if ((event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
         event->type == SDL_EVENT_GAMEPAD_BUTTON_UP) &&
        Core::Vr::Runtime::Instance().IsFlat()) {
        using Look = Core::Vr::Runtime::FlatLook;
        std::optional<Look> look;
        switch (event->gbutton.button) {
        case SDL_GAMEPAD_BUTTON_DPAD_UP:
            look = Look::Up;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
            look = Look::Down;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
            look = Look::Left;
            break;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
            look = Look::Right;
            break;
        default:
            break;
        }
        if (look) {
            Core::Vr::Runtime::Instance().FlatDpad(*look,
                                                   event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
            return;
        }
        // The stick clicks lean the head: L3 to the left, R3 to the right, both to duck.
        if (event->gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_STICK ||
            event->gbutton.button == SDL_GAMEPAD_BUTTON_RIGHT_STICK) {
            using Move = Core::Vr::Runtime::FlatMove;
            Core::Vr::Runtime::Instance().FlatBody(
                event->gbutton.button == SDL_GAMEPAD_BUTTON_LEFT_STICK ? Move::LeanLeft
                                                                       : Move::LeanRight,
                event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
            return;
        }
    }

    // the touchpad button shouldn't be rebound to anything else,
    // as it would break the entire touchpad handling
    // You can still bind other things to it though
    if (event->gbutton.button == SDL_GAMEPAD_BUTTON_TOUCHPAD) {
        controllers[controllers.GetGamepadIndexFromJoystickId(event->gbutton.which)]->Button(
            OrbisPadButtonDataOffset::TouchPad, input_down);
        return;
    }

    u8 gamepad;

    switch (event->type) {
    case SDL_EVENT_GAMEPAD_SENSOR_UPDATE:
        switch ((SDL_SensorType)event->gsensor.sensor) {
        case SDL_SENSOR_GYRO:
            gamepad = controllers.GetGamepadIndexFromJoystickId(event->gsensor.which);
            if (gamepad < 5) {
                controllers[gamepad]->UpdateGyro(event->gsensor.data);
            }
            if (gamepad == 0) {
                const float* gyro = event->gsensor.data;
                Core::Vr::Runtime::Instance().UpdatePadGyro({gyro[0], gyro[1], gyro[2]});
            }
            break;
        case SDL_SENSOR_ACCEL:
            gamepad = controllers.GetGamepadIndexFromJoystickId(event->gsensor.which);
            if (gamepad < 5) {
                controllers[gamepad]->UpdateAcceleration(event->gsensor.data);
            }
            if (gamepad == 0) {
                const float* accel = event->gsensor.data;
                Core::Vr::Runtime::Instance().UpdatePadAcceleration({accel[0], accel[1], accel[2]});
            }
            break;
        default:
            break;
        }
        return;
    case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN:
    case SDL_EVENT_GAMEPAD_TOUCHPAD_UP:
    case SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION:
        controllers[controllers.GetGamepadIndexFromJoystickId(event->gtouchpad.which)]
            ->SetTouchpadState(event->gtouchpad.finger,
                               event->type != SDL_EVENT_GAMEPAD_TOUCHPAD_UP, event->gtouchpad.x,
                               event->gtouchpad.y);
        return;
    default:
        break;
    }

    // add/remove it from the list
    bool inputs_changed = Input::UpdatePressedKeys(input_event);

    if (inputs_changed) {
        // update bindings
        Input::ActivateOutputsFromInputs();
    }
}

#ifndef __APPLE__
void SetWindowIcon(SDL_Window* window, const std::vector<u8>& png) {
    int imageWidth = 0;
    int imageHeight = 0;
    constexpr int numChannels = 4;
    unsigned char* imageData = stbi_load_from_memory(png.data(), png.size(), &imageWidth,
                                                     &imageHeight, nullptr, numChannels);
    if (imageData == nullptr) {
        LOG_ERROR(Core, "Failed to load window icon image: {}", stbi_failure_reason());
        return;
    }
    SCOPE_EXIT {
        stbi_image_free(imageData);
    };

    SDL_Surface* surface = SDL_CreateSurfaceFrom(imageWidth, imageHeight, SDL_PIXELFORMAT_RGBA32,
                                                 imageData, imageWidth * numChannels);
    if (surface == nullptr) {
        LOG_ERROR(Core, "Failed to create SDL surface for window icon: {}", SDL_GetError());
    }
    if (!SDL_SetWindowIcon(window, surface)) {
        LOG_ERROR(Core, "Failed to set SDL window icon: {}", SDL_GetError());
    }
    SDL_DestroySurface(surface);
}
#endif

void SetDefaultWindowIcon(SDL_Window* window) {
    const auto resource = cmrc::res::get_filesystem();
    const auto file = resource.open("src/resources/shadps4.png");
    const std::vector<u8> texData = std::vector<u8>(file.begin(), file.end());
    SetWindowIcon(window, texData);
}

} // namespace Frontend
