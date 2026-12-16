// SPDX-License-Identifier: GPL-3.0-only
// The Select combinations for controllers without sticks (input/select_combos.hpp):
// Select + LB / RB give L3 / R3, Select + D-pad the real D-pad while the D-pad is
// the left stick, Select + A / B / X / Y the right stick, and Select alone still
// reaches the game.
#include "input/select_combos.hpp"

#include <cassert>
#include <chrono>

using namespace lunanx::input;
using namespace std::chrono_literals;

namespace
{
const auto t0 = SelectCombos::Clock::time_point {} + std::chrono::hours(1);
constexpr SelectComboOptions kAll {true, true, true};

GamepadState Pad(std::uint16_t buttons)
{
    GamepadState state;
    state.buttons = buttons;
    return state;
}
} // namespace

int main()
{
    // Off: the state goes through untouched.
    {
        SelectCombos combos;
        const auto result = combos.Update(Pad(kBack | kA), {}, t0);
        assert(result.state.buttons == (kBack | kA) && !result.right_x && !result.right_y);
        assert(!combos.Waiting());
    }
    // Select + LB: L3 until LB is let go, Select released or not; Select never
    // reaches the game.
    {
        SelectCombos combos;
        assert(!(combos.Update(Pad(kBack), kAll, t0).state.buttons & kBack));
        assert(combos.Waiting());
        auto out = combos.Update(Pad(kBack | kLeftShoulder), kAll, t0 + 50ms).state.buttons;
        assert(out == kLeftThumb);
        out = combos.Update(Pad(kLeftShoulder), kAll, t0 + 100ms).state.buttons;
        assert(out == kLeftThumb);
        out = combos.Update(Pad(0), kAll, t0 + 150ms).state.buttons;
        assert(out == 0);
        assert(!combos.Waiting());
        // RB alone stays RB.
        assert(combos.Update(Pad(kRightShoulder), kAll, t0 + 200ms).state.buttons == kRightShoulder);
    }
    // Only stick clicks asked: Select + A stays Select + A for the game.
    {
        SelectCombos combos;
        combos.Update(Pad(kBack), {true, false, false}, t0);
        const auto out = combos.Update(Pad(kBack | kA), {true, false, false}, t0 + 30ms).state.buttons;
        assert(out == (kBack | kA));
    }
    // A quick Select alone: a short tap once let go.
    {
        SelectCombos combos;
        assert(combos.Update(Pad(kBack), kAll, t0).state.buttons == 0);
        assert(combos.Update(Pad(0), kAll, t0 + 80ms).state.buttons == kBack);
        assert(combos.Waiting());
        assert(combos.Update(Pad(0), kAll, t0 + 120ms).state.buttons == kBack);
        assert(combos.Update(Pad(0), kAll, t0 + 150ms).state.buttons == 0);
        assert(!combos.Waiting());
    }
    // Select held longer than kHold goes as it is, until let go, without a tap.
    {
        SelectCombos combos;
        combos.Update(Pad(kBack), kAll, t0);
        assert(combos.Update(Pad(kBack), kAll, t0 + 300ms).state.buttons == 0);
        assert(combos.Update(Pad(kBack), kAll, t0 + 400ms).state.buttons == kBack);
        assert(combos.Update(Pad(0), kAll, t0 + 900ms).state.buttons == 0);
        assert(combos.Update(Pad(0), kAll, t0 + 920ms).state.buttons == 0);
    }
    // Select joined by a trigger goes through at once.
    {
        SelectCombos combos;
        combos.Update(Pad(kBack), kAll, t0);
        auto pad = Pad(kBack);
        pad.right_trigger = 255;
        assert(combos.Update(pad, kAll, t0 + 20ms).state.buttons == kBack);
    }
    // Select + Start (the keyboard, the exit): Select never reaches the game.
    {
        SelectCombos combos;
        combos.Update(Pad(kBack), kAll, t0);
        assert(!(combos.Update(Pad(kBack | kStart), kAll, t0 + 20ms).state.buttons & kBack));
        assert(!(combos.Update(Pad(kBack | kStart), kAll, t0 + 1s).state.buttons & kBack));
        assert(combos.Update(Pad(0), kAll, t0 + 1100ms).state.buttons == 0);
    }
    // The keyboard has the controller: Select is swallowed.
    {
        SelectCombos combos;
        combos.Update(Pad(kBack), kAll, t0, FaceLayout::Xbox, true);
        assert(combos.Update(Pad(0), kAll, t0 + 50ms).state.buttons == 0);
    }
    // The app's shortcut took Select (the info overlay): no tap afterwards.
    {
        SelectCombos combos;
        combos.Update(Pad(kBack), kAll, t0);
        combos.Swallow();
        assert(combos.Update(Pad(0), kAll, t0 + 50ms).state.buttons == 0);
    }
    // Select + D-pad: the real D-pad while held, the stick afterwards.
    {
        SelectCombos combos;
        combos.Update(Pad(kBack), kAll, t0);
        auto result = combos.Update(Pad(kBack | kDpadLeft), kAll, t0 + 30ms);
        assert(result.dpad_buttons && result.state.buttons == kDpadLeft);
        result = combos.Update(Pad(kDpadLeft), kAll, t0 + 60ms);
        assert(result.dpad_buttons);
        result = combos.Update(Pad(0), kAll, t0 + 90ms);
        assert(!result.dpad_buttons && result.state.buttons == 0);
        result = combos.Update(Pad(kDpadUp), kAll, t0 + 120ms);
        assert(!result.dpad_buttons && result.state.buttons == kDpadUp);
    }
    // The D-pad pressed before Select stays the left stick.
    {
        SelectCombos combos;
        combos.Update(Pad(kDpadUp), kAll, t0);
        combos.Update(Pad(kDpadUp | kBack), kAll, t0 + 20ms);
        auto result = combos.Update(Pad(kDpadUp | kBack), kAll, t0 + 40ms);
        assert(!result.dpad_buttons);
    }
    // Select + Y (the top button by place) pushes the right stick up, and Y
    // stays out of the game until let go; Y + B make a diagonal.
    {
        SelectCombos combos;
        combos.Update(Pad(kBack), kAll, t0);
        auto result = combos.Update(Pad(kBack | kY), kAll, t0 + 30ms);
        assert(result.state.buttons == 0 && result.right_x == 0 && result.right_y == 1);
        result = combos.Update(Pad(kBack | kY | kB), kAll, t0 + 60ms);
        assert(result.state.buttons == 0 && result.right_x == 1 && result.right_y == 1);
        result = combos.Update(Pad(kY | kB), kAll, t0 + 90ms);
        assert(result.state.buttons == 0 && result.right_x == 1 && result.right_y == 1);
        result = combos.Update(Pad(kB), kAll, t0 + 120ms);
        assert(result.right_x == 1 && result.right_y == 0);
        result = combos.Update(Pad(0), kAll, t0 + 150ms);
        assert(result.state.buttons == 0 && result.right_x == 0 && result.right_y == 0);
        // A alone is A again.
        assert(combos.Update(Pad(kA), kAll, t0 + 200ms).state.buttons == kA);
    }
    // Places on a Nintendo controller: X up, B down, Y left, A right.
    {
        SelectCombos combos;
        combos.Update(Pad(kBack), kAll, t0, FaceLayout::Nintendo);
        auto result = combos.Update(Pad(kBack | kX), kAll, t0 + 30ms, FaceLayout::Nintendo);
        assert(result.right_x == 0 && result.right_y == 1);
        result = combos.Update(Pad(kBack | kA), kAll, t0 + 60ms, FaceLayout::Nintendo);
        assert(result.right_x == 1 && result.right_y == 0);
        result = combos.Update(Pad(kBack | kB), kAll, t0 + 90ms, FaceLayout::Nintendo);
        assert(result.right_x == 0 && result.right_y == -1);
        result = combos.Update(Pad(kBack | kY), kAll, t0 + 120ms, FaceLayout::Nintendo);
        assert(result.right_x == -1 && result.right_y == 0);
    }
    // A face button held before Select is the game's, and lets Select through.
    {
        SelectCombos combos;
        combos.Update(Pad(kA), kAll, t0);
        const auto result = combos.Update(Pad(kA | kBack), kAll, t0 + 20ms);
        assert(result.state.buttons == (kA | kBack) && !result.right_y);
    }
    // The face buttons as the right stick: A / B / X / Y push it and never
    // reach the game; Select + a face button sends that button until it is let
    // go, and Select itself stays the app's. It wins over Select + A/B/X/Y.
    {
        constexpr SelectComboOptions kFace {false, false, true, true};
        SelectCombos combos;
        auto result = combos.Update(Pad(kY), kFace, t0);
        assert(result.state.buttons == 0 && result.right_x == 0 && result.right_y == 1);
        result = combos.Update(Pad(kY | kB), kFace, t0 + 20ms);
        assert(result.state.buttons == 0 && result.right_x == 1 && result.right_y == 1);
        result = combos.Update(Pad(0), kFace, t0 + 40ms);
        assert(result.state.buttons == 0 && !result.right_x && !result.right_y);
        combos.Update(Pad(kBack), kFace, t0 + 60ms);
        result = combos.Update(Pad(kBack | kA), kFace, t0 + 80ms);
        assert(result.state.buttons == kA && !result.right_x && !result.right_y);
        // Still A once Select is let go, and Select never reached the game.
        result = combos.Update(Pad(kA), kFace, t0 + 100ms);
        assert(result.state.buttons == kA && !result.right_y);
        result = combos.Update(Pad(kA | kX), kFace, t0 + 120ms);
        assert(result.state.buttons == kA && result.right_x == -1);
        result = combos.Update(Pad(0), kFace, t0 + 200ms);
        assert(result.state.buttons == 0 && !combos.Waiting());
        // A face button pushing the stick while Select is pressed keeps
        // pushing it, and a lone Select still reaches the game when held.
        combos.Update(Pad(kX), kFace, t0 + 300ms);
        result = combos.Update(Pad(kX | kBack), kFace, t0 + 320ms);
        assert(!(result.state.buttons & (kX | kBack)) && result.right_x == -1);
        result = combos.Update(Pad(kX | kBack), kFace, t0 + 800ms);
        assert(result.state.buttons == kBack && result.right_x == -1);
    }
    // The right stick pushed all the way, diagonals as far as straight lines,
    // unless the stick itself is pushed further.
    {
        auto state = PushRightStick({}, 0, 1);
        assert(state.right_x == 0 && state.right_y == 32767);
        state = PushRightStick({}, -1, -1);
        assert(state.right_x == -23170 && state.right_y == -23170);
        GamepadState pushed;
        pushed.right_x = 32767;
        pushed.right_y = 32767;
        state = PushRightStick(pushed, 0, -1);
        assert(state.right_x == 32767 && state.right_y == 32767);
        assert(PushRightStick(pushed, 0, 0) == pushed);
    }
    return 0;
}
