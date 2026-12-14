// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "input/luna_input_encoder.hpp"

#include <chrono>
#include <cstdint>

namespace lunanx::input
{
// View + Menu (Select + Start) opens the on-screen keyboard and, held, leaves
// the game: neither may reach the game then. Pressed alone, each still goes to
// the game, a moment late: the other has kWait to join it. Let go sooner, the
// press goes as a short tap of kTap. Once both were down, neither goes until
// both are up; a press while the caller captured the controller (the keyboard
// open) never goes.
class MenuPairFilter
{
  public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::chrono::milliseconds kWait {90}, kTap {60};

    // The buttons held, with View and Menu as the game should get them.
    std::uint16_t Filter(std::uint16_t buttons, Clock::time_point now, bool captured)
    {
        const auto held = static_cast<std::uint16_t>(buttons & kPair);
        if (held == kPair) chord_ = true;
        if (captured)
        {
            swallowed_ |= held;
            tapping_ = 0;
        }
        for (int i = 0; i < 2; ++i)
        {
            const std::uint16_t bit = kBits[i];
            if ((held & bit) && !(previous_ & bit)) since_[i] = now;
            if (!(held & bit) && (previous_ & bit))
            {
                // A tap shorter than the wait goes now, briefly.
                if (!chord_ && !(swallowed_ & bit) && !(passed_ & bit))
                {
                    tapping_ |= bit;
                    tap_until_[i] = now + kTap;
                }
                passed_ &= static_cast<std::uint16_t>(~bit);
                swallowed_ &= static_cast<std::uint16_t>(~bit);
            }
        }
        previous_ = held;
        if (!held) chord_ = false;
        auto out = static_cast<std::uint16_t>(buttons & ~kPair);
        for (int i = 0; i < 2; ++i)
        {
            const std::uint16_t bit = kBits[i];
            if (!chord_ && (held & bit) && !(swallowed_ & bit) && ((passed_ & bit) || now - since_[i] >= kWait))
            {
                passed_ |= bit;
                out |= bit;
            }
            if (tapping_ & bit)
            {
                if (now < tap_until_[i]) out |= bit;
                else tapping_ &= static_cast<std::uint16_t>(~bit);
            }
        }
        return out;
    }

    // A press waits or a tap is going: call Filter again within a few
    // milliseconds, even without a new report.
    bool Waiting() const
    {
        return tapping_ != 0 || (!chord_ && (previous_ & ~(passed_ | swallowed_) & kPair) != 0);
    }

  private:
    static constexpr std::uint16_t kPair = kBack | kStart;
    static constexpr std::uint16_t kBits[2] = {kBack, kStart};
    std::uint16_t previous_ = 0, passed_ = 0, swallowed_ = 0, tapping_ = 0;
    bool chord_ = false;
    Clock::time_point since_[2] {}, tap_until_[2] {};
};
} // namespace lunanx::input
