// SPDX-License-Identifier: GPL-3.0-only
// The starfield of Paint::Kind::Space: the same ninety stars everywhere, at
// places relative to the whole drawing, on a violet-black sky.
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace lunanx::ui
{

inline constexpr std::uint32_t kSpaceSky = 0xff0b0716;

struct Star
{
    float x, y, radius;
    std::uint32_t color;  // ARGB
};

// For a drawing `width` × `height` pixels; the stars grow with the screen, as
// large as on an iPhone at 400 pixels high.
inline std::vector<Star> SpaceStars(float width, float height)
{
    std::vector<Star> stars;
    stars.reserve(90);
    std::uint32_t seed = 0x1A5EC;
    const auto next = [&seed] {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed >> 8) / 16777216.f;
    };
    const float unit = std::max(1.f, std::min(width, height) / 400);
    for (int i = 0; i < 90; ++i)
    {
        const float x = next() * width, y = next() * height;
        const float radius = (.7f + next() * 1.5f) * .5f * (i % 6 == 0 ? 1.6f : 1) * unit;
        const float alpha = (.35f + .65f * next()) * (i % 7 == 0 ? 220.f : 150.f);
        const std::uint32_t rgb = i % 5 == 0 ? 0xe1d7ff : 0xf5f0ff;
        stars.push_back({x, y, radius, (static_cast<std::uint32_t>(alpha) << 24) | rgb});
    }
    return stars;
}

} // namespace lunanx::ui
