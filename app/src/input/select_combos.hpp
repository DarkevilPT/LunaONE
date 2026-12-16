// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "input/luna_input_encoder.hpp"

#include <chrono>
#include <cstdint>

namespace lunanx::input
{
// Select (View, Share, −) combinations for controllers and handhelds without
// sticks, as in NxNow. Each one is a setting, off by default:
// - Select + LB / RB: L3 / R3, the stick clicks;
// - Select + D-pad: the real D-pad, while the D-pad is the left stick;
// - Select + A / B / X / Y: the right stick, each button pushing it toward
//   its place on the controller; two buttons side by side make a diagonal;
// - or the other way round: A / B / X / Y are the right stick, and Select +
//   A / B / X / Y the buttons themselves. This one wins over the one above.
// A bumper, the D-pad or a face button pressed while Select is down keeps
// its new job until it is let go, Select released or not.
//
// The menus, the app's own shortcuts (Select + Start, LB + RB + Select) and
// the on-screen keyboard read the controller before this: only what the game
// gets changes. Select itself still reaches the game: a quick press goes as a
// short tap once let go, and a press held longer than kHold, or joined by any
// other button, goes as it is. A Select used for a combination never reaches
// the game, and neither does one joined by Start (the keyboard and the exit).
struct SelectComboOptions
{
    bool stick_clicks = false;
    // Asked only while the D-pad is the left stick.
    bool dpad = false;
    bool face_stick = false;
    // A / B / X / Y push the right stick; with Select they are the buttons.
    bool face_buttons_stick = false;

    constexpr bool Any() const { return stick_clicks || dpad || face_stick || face_buttons_stick; }
};

// What the A, B, X and Y masks of the state stand for. Xbox: places, A at the
// bottom, B on the right, X on the left, Y at the top, as LunaONE reads every
// controller. Nintendo: the letters printed on a Nintendo controller, A on the
// right, B at the bottom, X at the top, Y on the left, as LunaNX reads the
// Switch.
enum class FaceLayout { Xbox, Nintendo };

struct SelectComboResult
{
    // What the game gets, the sticks as they were.
    GamepadState state;
    // The D-pad stays the D-pad this time, not the left stick.
    bool dpad_buttons = false;
    // Where the face buttons push the right stick: -1, 0 or 1, up positive.
    int right_x = 0;
    int right_y = 0;
};

// The right stick pushed all the way toward x, y (diagonals as far as
// straight lines), unless the stick itself is pushed further.
constexpr GamepadState PushRightStick(GamepadState state, int x, int y)
{
    if (!x && !y) return state;
    const auto stick_x = static_cast<std::int16_t>(x * (y ? 23170 : 32767));
    const auto stick_y = static_cast<std::int16_t>(y * (x ? 23170 : 32767));
    const auto length = [](long a, long b) { return a * a + b * b; };
    if (length(stick_x, stick_y) >= length(state.right_x, state.right_y))
    {
        state.right_x = stick_x;
        state.right_y = stick_y;
    }
    return state;
}

class SelectCombos
{
  public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::chrono::milliseconds kHold {400}, kTap {60};

    // `in` is the controller as read. `captured`: the on-screen keyboard has
    // the controller, so a Select pressed now never reaches the game.
    SelectComboResult Update(const GamepadState& in, SelectComboOptions options, Clock::time_point now,
                             FaceLayout layout = FaceLayout::Xbox, bool captured = false)
    {
        SelectComboResult result {in};
        if (!options.Any())
        {
            *this = {};
            return result;
        }
        constexpr std::uint16_t dpad = kDpadUp | kDpadDown | kDpadLeft | kDpadRight;
        constexpr std::uint16_t face = kA | kB | kX | kY;
        constexpr std::uint16_t bumpers = kLeftShoulder | kRightShoulder;
        const std::uint16_t buttons = in.buttons;
        const auto newly = static_cast<std::uint16_t>(buttons & ~was_);
        const bool select = (buttons & kBack) != 0;

        // Each bumper or face button pressed with Select keeps its new job
        // until it is let go.
        held_ &= buttons;
        plain_ &= buttons;
        if (select)
        {
            if (options.stick_clicks) held_ |= newly & bumpers;
            if (options.face_buttons_stick) plain_ |= newly & face;
            else if (options.face_stick) held_ |= newly & face;
        }
        if (!(buttons & dpad)) dpad_raw_ = false;
        else if (select && (newly & dpad) && options.dpad) dpad_raw_ = true;
        const bool combination = (held_ & newly) != 0 || (plain_ & newly) != 0 || (dpad_raw_ && (newly & dpad));
        // The face buttons that push the right stick.
        const auto stick = static_cast<std::uint16_t>(options.face_buttons_stick ? buttons & face & ~plain_
                                                                                 : held_ & face);

        // Buttons that let a waiting Select through: any other button held for
        // the game (the triggers, a face button not pushing the stick, a stick
        // click, Guide), or a bumper or the D-pad newly pressed.
        const bool other = in.left_trigger >= 64 || in.right_trigger >= 64 ||
                           (buttons & (kLeftThumb | kRightThumb | kGuide)) ||
                           (buttons & face & ~stick) || (newly & (bumpers | dpad));
        auto& out = result.state.buttons;
        if (select)
        {
            if (!(was_ & kBack))
            {
                phase_ = Phase::Pending;
                since_ = now;
            }
            if (captured || (buttons & kStart))
            {
                if (phase_ != Phase::Combination) phase_ = Phase::Swallowed;
            }
            else if (combination)
                phase_ = Phase::Combination;
            else if (phase_ == Phase::Pending && (other || now - since_ >= kHold))
                phase_ = Phase::Through;
        }
        else
        {
            // A quick lone press: the game gets it now, briefly.
            if ((was_ & kBack) && phase_ == Phase::Pending)
            {
                tapping_ = true;
                tap_until_ = now + kTap;
            }
            phase_ = Phase::Idle;
        }
        if (tapping_ && now >= tap_until_) tapping_ = false;
        const bool view = (select && phase_ == Phase::Through) || tapping_;
        out = static_cast<std::uint16_t>((out & ~kBack) | (view ? kBack : 0));

        if (held_ & kLeftShoulder) out = static_cast<std::uint16_t>((out & ~kLeftShoulder) | kLeftThumb);
        if (held_ & kRightShoulder) out = static_cast<std::uint16_t>((out & ~kRightShoulder) | kRightThumb);
        out = static_cast<std::uint16_t>(out & ~stick);
        const bool nintendo = layout == FaceLayout::Nintendo;
        const bool up = stick & (nintendo ? kX : kY);
        const bool down = stick & (nintendo ? kB : kA);
        const bool left = stick & (nintendo ? kY : kX);
        const bool right = stick & (nintendo ? kA : kB);
        result.right_x = (right ? 1 : 0) - (left ? 1 : 0);
        result.right_y = (up ? 1 : 0) - (down ? 1 : 0);
        result.dpad_buttons = dpad_raw_;
        was_ = buttons;
        return result;
    }

    // The Select held now belongs to one of the app's shortcuts (the info
    // overlay): it never reaches the game.
    void Swallow()
    {
        if (phase_ == Phase::Pending || phase_ == Phase::Through) phase_ = Phase::Swallowed;
    }

    // A Select waits or a tap is going: call Update again within a few
    // milliseconds, even without a new report.
    bool Waiting() const { return phase_ == Phase::Pending || tapping_; }

  private:
    enum class Phase
    {
        Idle,
        Pending,     // Select down, kept from the game for now
        Through,     // the game gets Select as it is
        Combination, // used for a combination: never the game's
        Swallowed,   // Select + Start, or the app's shortcut
    };

    std::uint16_t was_ = 0;
    // Bumpers and face buttons pressed with Select, until they are let go:
    // given a new job, or, when the face buttons are the stick, kept as
    // buttons (plain_).
    std::uint16_t held_ = 0, plain_ = 0;
    bool dpad_raw_ = false;
    bool tapping_ = false;
    Phase phase_ = Phase::Idle;
    Clock::time_point since_ {}, tap_until_ {};
};
} // namespace lunanx::input
