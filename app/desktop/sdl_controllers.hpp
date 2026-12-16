// SPDX-License-Identifier: GPL-3.0-only
// Controllers read through SDL2: Xbox, PlayStation (DualShock 4, DualSense),
// Nintendo (Pro Controller, Joy-Con), 8BitDo and the other pads SDL knows, over
// USB or Bluetooth. 8BitDo pads work in each of their modes: X-input like an
// Xbox pad, Switch like a Pro Controller, D-input through SDL's mappings. A pad
// SDL does not know (a cheap USB retro pad) gets a generic mapping (FindGamepad).
#pragma once

#include "input/controller_labels.hpp"
#include "input/luna_input_encoder.hpp"

#include <SDL.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <utility>

namespace lunaone::desktop
{
// Before SDL_Init(SDL_INIT_GAMECONTROLLER). A, B, X, Y by position, as Luna's
// Xbox layout and the button names expect: the bottom button is A, even where
// a Nintendo or 8BitDo pad prints B on it.
inline void SetControllerHints()
{
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
}

// The labels printed on the pad, for hints and settings.
inline lunanx::input::ControllerFamily ControllerFamilyOf(SDL_GameController* controller)
{
    using lunanx::input::ControllerFamily;
    if (!controller) return ControllerFamily::Xbox;
    switch (SDL_GameControllerGetType(controller))
    {
    case SDL_CONTROLLER_TYPE_PS3:
    case SDL_CONTROLLER_TYPE_PS4:
    case SDL_CONTROLLER_TYPE_PS5: return ControllerFamily::PlayStation;
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return ControllerFamily::Nintendo;
    default: break;
    }
    // SDL's mappings for pads that print B A Y X (8BitDo SN30, Pro 2, M30,
    // Zero…) depend on the button label hint. The Ultimate pads print A B X Y.
    if (char* mapping = SDL_GameControllerMapping(controller))
    {
        const bool nintendo_labels = std::strstr(mapping, "SDL_GAMECONTROLLER_USE_BUTTON_LABELS") != nullptr;
        SDL_free(mapping);
        if (nintendo_labels) return ControllerFamily::Nintendo;
    }
    return lunanx::input::ControllerFamilyFromVendor(SDL_GameControllerGetVendor(controller));
}

// KNULLI's handhelds (Anbernic, Powkiddy, TrimUI…) print B A Y X like
// Nintendo's pads, A on the right: their built-in controls, on the host bus,
// read as Nintendo's. SDL names their buttons by place, as Xbox's.
inline lunanx::input::ControllerFamily HandheldFamilyOf(SDL_GameController* controller)
{
    const auto family = ControllerFamilyOf(controller);
    if (!controller || family != lunanx::input::ControllerFamily::Xbox) return family;
    const auto guid = SDL_JoystickGetGUID(SDL_GameControllerGetJoystick(controller));
    const int bus = guid.data[0] | (guid.data[1] << 8);
    constexpr int kHostBus = 0x19;
    return bus == kHostBus ? lunanx::input::ControllerFamily::Nintendo : family;
}

// A pad SDL has no mapping for (a cheap USB retro pad, DirectInput or generic
// HID): its buttons as numbered on a PC, 1 top, 2 right, 3 bottom, 4 left,
// 5 / 6 L1 / R1, 7 / 8 L2 / R2, 9 Select, 10 Start, 11 / 12 L3 / R3, and its
// D-pad from the hat, or from its first two axes when it has no hat. Select
// and Start are then View and Menu, as on any other pad. Empty for a device
// with fewer than four buttons or nothing to steer with.
inline std::string GenericMapping(int index)
{
    SDL_Joystick* joystick = SDL_JoystickOpen(index);
    if (!joystick) return {};
    const int buttons = SDL_JoystickNumButtons(joystick), hats = SDL_JoystickNumHats(joystick),
              axes = SDL_JoystickNumAxes(joystick);
    SDL_JoystickClose(joystick);
    if (buttons < 4 || (hats == 0 && axes < 2)) return {};
    char guid[64] = {};
    SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(index), guid, sizeof guid);
    const char* label = SDL_JoystickNameForIndex(index);
    std::string name = label && *label ? label : "Gamepad";
    std::replace(name.begin(), name.end(), ',', ' ');
    static constexpr const char* kButtons[] = {"y", "b", "a", "x", "leftshoulder", "rightshoulder",
                                               "lefttrigger", "righttrigger", "back", "start", "leftstick",
                                               "rightstick"};
    std::string mapping = std::string(guid) + "," + name + ",";
    for (int button = 0; button < std::min(buttons, 12); ++button)
        mapping += std::string(kButtons[button]) + ":b" + std::to_string(button) + ",";
    if (hats > 0)
    {
        mapping += "dpup:h0.1,dpright:h0.2,dpdown:h0.4,dpleft:h0.8,";
        if (axes >= 2) mapping += "leftx:a0,lefty:a1,";
        if (axes >= 4) mapping += "rightx:a2,righty:a3,";
    }
    else if (axes >= 4) mapping += "leftx:a0,lefty:a1,rightx:a2,righty:a3,";
    else mapping += "dpleft:-a0,dpright:+a0,dpup:-a1,dpdown:+a1,";
    return mapping;
}

// The index of the pad to open: the first one SDL knows, or else the first
// unknown one that a generic mapping makes a pad (each tried once). -1: none.
inline int FindGamepad()
{
    const int count = SDL_NumJoysticks();
    for (int i = 0; i < count; ++i)
        if (SDL_IsGameController(i)) return i;
    static std::mutex mutex;
    static std::set<std::string> tried;
    const std::lock_guard lock(mutex);
    for (int i = 0; i < count; ++i)
    {
        char guid[64] = {};
        SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(i), guid, sizeof guid);
        if (!tried.insert(guid).second) continue;
        const auto mapping = GenericMapping(i);
        if (!mapping.empty() && SDL_GameControllerAddMapping(mapping.c_str()) >= 0 && SDL_IsGameController(i))
            return i;
    }
    return -1;
}

// The state of a controller in Luna's (XInput's) format.
inline lunanx::input::GamepadState ReadControllerState(SDL_GameController* controller)
{
    using namespace lunanx::input;
    GamepadState state;
    constexpr std::pair<SDL_GameControllerButton, std::uint16_t> buttons[] = {
        {SDL_CONTROLLER_BUTTON_A, kA}, {SDL_CONTROLLER_BUTTON_B, kB}, {SDL_CONTROLLER_BUTTON_X, kX},
        {SDL_CONTROLLER_BUTTON_Y, kY}, {SDL_CONTROLLER_BUTTON_DPAD_UP, kDpadUp},
        {SDL_CONTROLLER_BUTTON_DPAD_DOWN, kDpadDown}, {SDL_CONTROLLER_BUTTON_DPAD_LEFT, kDpadLeft},
        {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, kDpadRight}, {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, kLeftShoulder},
        {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, kRightShoulder}, {SDL_CONTROLLER_BUTTON_LEFTSTICK, kLeftThumb},
        {SDL_CONTROLLER_BUTTON_RIGHTSTICK, kRightThumb}, {SDL_CONTROLLER_BUTTON_START, kStart},
        {SDL_CONTROLLER_BUTTON_BACK, kBack}};
    for (const auto& [button, mask] : buttons)
        if (SDL_GameControllerGetButton(controller, button)) state.buttons |= mask;
    const auto axis = [controller](SDL_GameControllerAxis id) { return SDL_GameControllerGetAxis(controller, id); };
    // SDL's sticks point down for a positive Y, Luna's up.
    const auto up = [](std::int16_t value) { return static_cast<std::int16_t>(-std::max<int>(value, -32767)); };
    const auto trigger = [](std::int16_t value) {
        return static_cast<std::uint8_t>(std::max<int>(0, value) * 255 / 32767);
    };
    state.left_x = axis(SDL_CONTROLLER_AXIS_LEFTX);
    state.left_y = up(axis(SDL_CONTROLLER_AXIS_LEFTY));
    state.right_x = axis(SDL_CONTROLLER_AXIS_RIGHTX);
    state.right_y = up(axis(SDL_CONTROLLER_AXIS_RIGHTY));
    state.left_trigger = trigger(axis(SDL_CONTROLLER_AXIS_TRIGGERLEFT));
    state.right_trigger = trigger(axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT));
    return state;
}

// SDL's game controller subsystem and the pad in use. Create, read and destroy
// it on one thread: SDL's Windows drivers tie their devices to the thread that
// opened the subsystem.
class SdlControllers
{
  public:
    SdlControllers()
    {
        SetControllerHints();
        // The window reads the pad only while it is in front. SDL has no
        // window of its own to watch.
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        SDL_SetMainReady();
        ready_ = SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) == 0;
        if (ready_)
        {
            // Read() asks for the state: no event queue to fill.
            SDL_JoystickEventState(SDL_IGNORE);
            SDL_GameControllerEventState(SDL_IGNORE);
        }
    }

    ~SdlControllers()
    {
        if (controller_) SDL_GameControllerClose(controller_);
        if (ready_) SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
    }

    SdlControllers(const SdlControllers&) = delete;
    SdlControllers& operator=(const SdlControllers&) = delete;

    // Updates the pads and reads the one in use, or the first connected.
    bool Read(lunanx::input::GamepadState& state)
    {
        if (!ready_) return false;
        SDL_GameControllerUpdate();
        if (controller_ && !SDL_GameControllerGetAttached(controller_))
        {
            SDL_GameControllerClose(controller_);
            controller_ = nullptr;
        }
        if (!controller_)
            if (const int index = FindGamepad(); index >= 0 && (controller_ = SDL_GameControllerOpen(index)))
                family_ = ControllerFamilyOf(controller_);
        if (!controller_) return false;
        state = ReadControllerState(controller_);
        return true;
    }

    // The labels printed on the pad read last.
    lunanx::input::ControllerFamily Family() const { return family_; }

  private:
    bool ready_ = false;
    SDL_GameController* controller_ = nullptr;
    lunanx::input::ControllerFamily family_ = lunanx::input::ControllerFamily::Xbox;
};
} // namespace lunaone::desktop
