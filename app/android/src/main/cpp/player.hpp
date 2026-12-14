// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "core/playback_preferences.hpp"
#include "input/luna_input_encoder.hpp"
#include "luna/luna_client.hpp"
#include "ui/game_keyboard.hpp"

#include <android/native_window.h>

#include <cstdint>
#include <optional>
#include <string>

namespace lunaone::android
{
void UpdateGamepad(lunanx::input::GamepadState state);
// A keyboard key for the game being played (KeyboardEvent.key), and where
// it sits: 0 anywhere, 1 left, 2 right, 3 keypad (KeyboardEvent.location).
void QueueKey(std::string key, int location, bool down);
// A mouse during the game: a movement (with the pointer's place in percent of
// the picture), a button (1 left, 2 middle, 3 right, 4 back, 5 forward) or the
// wheel (120 a notch, positive down or right).
enum class MouseKind { Motion = 0, Button = 1, Wheel = 2 };
void QueueMouse(MouseKind kind, int a, int b, double x_percent, double y_percent);
// The game wants the mouse captured: its movements only, no pointer.
bool MouseCaptured();
// The window lost the focus: keys and buttons let go, the mouse freed.
void ReleaseKeyboardMouse();
// The game's pointer, as Luna sends it: its revision (0 outside a game) and
// image, null when none came yet (the arrow) or keys and mouse go to the
// controller; a transparent one when the game hides its pointer.
std::uint64_t GameCursorRevision();
std::shared_ptr<const lunanx::input::CursorImage> GameCursor();
// The on-screen keyboard of the game being played (View + Menu):
// nothing outside a game or while it is closed.
std::optional<lunanx::ui::GameKeyboardView> GameKeyboard(lunanx::input::ControllerFamily family);
// A game is open (the keyboard above is its own; otherwise the library's search).
bool PlayingGame();
std::uint64_t GameKeyboardRevision();
// A finger or a click on it, in the player's pixels: phase 0 lands (false
// when not on the keyboard), 1 moves, 2 lifts, 3 taken by the system.
bool TouchGameKeyboard(int phase, std::uint64_t finger, float x, float y, float width, float height, float max_unit);
// « ABC » on the on-screen controller: opens or closes it.
void ToggleGameKeyboard();
void Play(const lunanx::luna::LunaClient& client, lunanx::luna::Game game, ANativeWindow* surface,
          const lunanx::PlaybackPreferences& settings, const std::string& decoder,
          const std::function<bool()>& cancelled,
          const std::function<void(const std::string&)>& status,
          const std::function<void(const std::string&)>& metrics);
}
