// SPDX-License-Identifier: GPL-3.0-only
// The on-screen controller of the Windows, Linux and FreeBSD players on a
// touch screen: the controller of input/touch_gamepad.hpp, as on the iPhone
// and Android, drawn once here through the small canvas each player provides
// (Direct2D on Windows, Cairo and Pango on Linux and FreeBSD).
#pragma once

#include "core/playback_preferences.hpp"
#include "input/touch_gamepad.hpp"
#include "input/touch_pad_paint.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace lunaone::desktop
{
// What a player draws with, and the drawing, shared with the iPhone and
// Android (input/touch_pad_paint.hpp).
using TouchCanvas = lunanx::input::TouchCanvas;
using lunanx::input::PaintTouchPad;

// The controller of one game, its settings and the controller in hand. The
// window's thread lays it out, feeds it the fingers and draws it; the thread
// that reads the controller in hand merges State() with it.
class TouchPad
{
  public:
    explicit TouchPad(const lunanx::PlaybackPreferences& settings)
    {
        pad_.SetSize(settings.touch_size);
        pad_.SetOpacity(settings.touch_opacity);
        pad_.SetKeyboardButton(settings.virtual_keyboard && settings.keyboard_button);
        pad_.SetButtonOpacities(settings.touch_toggle_opacity, settings.keyboard_button_opacity);
        pad_.LoadLayout(settings.touch_layout);
    }

    // The window's size in the units of the touches; `max_unit` keeps the
    // controls thumb-sized on a large screen.
    void Layout(float width, float height, float max_unit)
    {
        pad_.Layout(width, height, 0, 0, 0, 0, max_unit);
        Publish();
    }

    // True when the finger landed on a control (or the editor is open): it
    // is then the controller's until it lifts.
    bool Begin(std::uint64_t finger, float x, float y)
    {
        const bool hit = pad_.Begin(finger, x, y, Now());
        Publish();
        return hit;
    }

    void Move(std::uint64_t finger, float x, float y)
    {
        pad_.Move(finger, x, y);
        Publish();
    }

    void End(std::uint64_t finger)
    {
        switch (pad_.End(finger, Now()))
        {
        case lunanx::input::TouchEvent::Toggled:
            // For this game only; the setting stays as it is.
            wanted_ = pad_.Visible();
            break;
        case lunanx::input::TouchEvent::Keyboard:
        {
            // « ABC »: State() holds View + Menu for a moment, which the
            // session reads like the chord on a controller, let go at once.
            std::lock_guard lock(mutex_);
            keyboard_until_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
            break;
        }
        case lunanx::input::TouchEvent::EditFinished:
        {
            // Done: its size, opacity and places become the settings', and it
            // shows again unless a controller is in hand.
            auto settings = lunanx::LoadPlaybackPreferences();
            settings.touch_size = pad_.Size();
            settings.touch_opacity = pad_.Opacity();
            settings.touch_toggle_opacity = pad_.ToggleOpacity();
            settings.keyboard_button_opacity = pad_.KeyboardOpacity();
            settings.touch_layout = pad_.SaveLayout();
            lunanx::SavePlaybackPreferences(settings);
            wanted_ = true;
            pad_.SetVisible(!connected_);
            break;
        }
        default:
            break;
        }
        Publish();
    }

    void Drop(std::uint64_t finger)
    {
        pad_.Drop(finger);
        Publish();
    }

    // Show/hide held down opens the editor; the editor's card fills its bar
    // and moves. True when the picture changed.
    bool Hold()
    {
        const bool opened = pad_.Hold(Now());
        if (opened)
            Publish();
        const bool animating = pad_.Animating();
        const bool changed = opened || animating || animating_;
        animating_ = animating;
        return changed;
    }

    bool Hits(float x, float y) const { return pad_.Hits(x, y); }

    // On screen, or its editor open: the mouse pointer then stays hidden.
    bool Shown() const { return pad_.Visible() || pad_.Editing(); }

    // A controller in hand hides the on-screen one, which comes back when it
    // goes. True when the picture changed.
    bool SetControllerConnected(bool connected)
    {
        if (connected == connected_)
            return false;
        connected_ = connected;
        pad_.SetVisible(wanted_ && !connected_);
        Publish();
        return true;
    }

    void Paint(TouchCanvas& canvas) const
    {
        PaintTouchPad(canvas, pad_.Shapes(), pad_.Unit(), static_cast<float>(pad_.Opacity()) / 100, pad_.Visible(),
                      pad_.Editing());
    }

    // Any thread: the buttons and sticks held on screen.
    lunanx::input::GamepadState State() const
    {
        std::lock_guard lock(mutex_);
        auto state = state_;
        if (std::chrono::steady_clock::now() < keyboard_until_)
        {
            state.buttons |= lunanx::input::kBack | lunanx::input::kStart;
        }
        return state;
    }

  private:
    void Publish()
    {
        const auto state = pad_.State();
        std::lock_guard lock(mutex_);
        state_ = state;
    }

    double Now() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count(); }

    lunanx::input::TouchGamepad pad_;
    const std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now();
    bool wanted_ = true, connected_ = false, animating_ = false;
    mutable std::mutex mutex_;
    // « ABC » was tapped: until then, State() holds the keyboard's chord.
    std::chrono::steady_clock::time_point keyboard_until_ {};
    lunanx::input::GamepadState state_;
};
} // namespace lunaone::desktop
