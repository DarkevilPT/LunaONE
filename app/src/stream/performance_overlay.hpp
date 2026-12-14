// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include "input/luna_input_encoder.hpp"
#include "stream/live_metrics.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>

namespace lunanx
{
// LB + RB + View (L1 + R1 + Share on PlayStation, L + R + − on Nintendo,
// L1 + R1 + SELECT on a handheld), on a controller or the on-screen one, shows
// or hides the technical info; the three buttons stay out of the game until
// they are let go. View + Menu (Start + Select) held for 5 seconds leaves the
// game: pressed briefly, they open the keyboard, which the session handles.
// Update() runs on the controller thread. TakeLeave() may run on another one too
// (a timer, where controllers report their changes only); the other members run
// on the UI thread.
class PerformanceOverlay
{
  public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::chrono::seconds kLeaveHold {5};

    explicit PerformanceOverlay(bool visible = false) : visible_(visible) {}
    PerformanceOverlay(const PerformanceOverlay& other) : sampler_(other.sampler_) { CopyState(other); }
    PerformanceOverlay& operator=(const PerformanceOverlay& other)
    {
        sampler_ = other.sampler_;
        CopyState(other);
        return *this;
    }

    input::GamepadState Update(input::GamepadState gamepad, Clock::time_point now = Clock::now())
    {
        constexpr auto stats = static_cast<std::uint16_t>(input::kLeftShoulder | input::kRightShoulder | input::kBack);
        constexpr auto leave = static_cast<std::uint16_t>(input::kBack | input::kStart);
        // View joins LB and RB already held, or the three come together.
        const auto down = gamepad.buttons & stats;
        if (down == stats && !chord_)
        {
            chord_ = true;
            visible_.store(!visible_.load());
        }
        if (!down)
            chord_ = false;
        const bool pair = (gamepad.buttons & leave) == leave;
        if (pair && !paired_)
            since_.store(now.time_since_epoch().count());
        if (pair != paired_)
            holding_.store(pair);
        paired_ = pair;
        if (chord_)
            gamepad.buttons &= static_cast<std::uint16_t>(~stats);
        return gamepad;
    }

    // True once, when View + Menu have been held for 5 seconds.
    bool TakeLeave(Clock::time_point now = Clock::now())
    {
        const auto held = Clock::duration(now.time_since_epoch().count() - since_.load());
        return holding_.load() && held >= kLeaveHold && holding_.exchange(false);
    }

    void Sample(StreamCounters counters)
    {
        sampler_.Update(StreamRateSampler::Clock::now(), counters);
    }

    bool Visible() const { return visible_.load(); }

    std::string Format(const std::string& connection = {}, int battery_percent = -1, int decoded_height = 0) const
    {
        char rates[64];
        if (sampler_.ready())
            std::snprintf(rates, sizeof(rates), "%.0f FPS · %.1f Mbps", sampler_.fps(), sampler_.mbps());
        else
            std::snprintf(rates, sizeof(rates), "– FPS · – Mbps");
        std::string result = (decoded_height > 0 ? std::to_string(decoded_height) + "p · " : "") + std::string(rates);
        if (!connection.empty())
            result += " · " + connection;
        if (battery_percent >= 0 && battery_percent <= 100)
            result += " · " + std::to_string(battery_percent) + "%";
        return result;
    }

  private:
    void CopyState(const PerformanceOverlay& other)
    {
        visible_.store(other.visible_.load());
        holding_.store(other.holding_.load());
        since_.store(other.since_.load());
        chord_ = other.chord_;
        paired_ = other.paired_;
    }

    StreamRateSampler sampler_;
    std::atomic<bool> visible_ {false}, holding_ {false};
    std::atomic<Clock::rep> since_ {0};
    bool chord_ = false, paired_ = false;
};
}
