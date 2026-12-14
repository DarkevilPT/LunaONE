// SPDX-License-Identifier: GPL-3.0-only
// LunaONE for KNULLI handhelds: a game in full screen, decoded in software
// (FFmpeg) and shown by SDL, with the built-in controls and sound.
#pragma once

#include "canvas.hpp"
#include "input/luna_input_encoder.hpp"
#include "luna/luna_client.hpp"

#include <SDL.h>

#include <chrono>
#include <string>

namespace lunaone::knulli
{
struct Screen
{
    SDL_Window* window;
    SDL_Renderer* renderer;
    Fonts& fonts;
    // The folder of the program: fonts, logo, mappings.
    std::string folder;
};

// The way out of the library on a handheld: MENU, or SELECT and START held
// together for 5 seconds (pressed briefly, they open the search keyboard).
// MENU counts only when it is not SELECT itself, as on handhelds whose hotkey
// is SELECT. In game, only MENU: SELECT + START are View + Menu there, for the
// keyboard and, held 5 seconds, to leave (lunanx::PerformanceOverlay).
class LeaveButtons
{
  public:
    explicit LeaveButtons(bool select_start = true) : select_start_(select_start) {}
    // True once, when the buttons ask to leave.
    bool Update(SDL_GameController* controller, const lunanx::input::GamepadState& state);
    void Reset();

  private:
    std::chrono::steady_clock::time_point held_since_ {};
    bool select_start_ = true;
    bool holding_ = false, menu_was_down_ = false, fired_ = false;
};

// Plays until the game ends or the player leaves; throws with the reason when
// the game could not start or stopped with an error.
void Play(Screen& screen, const lunanx::luna::LunaClient& client, const lunanx::luna::Game& game);
} // namespace lunaone::knulli
