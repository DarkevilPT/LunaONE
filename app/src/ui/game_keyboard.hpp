// SPDX-License-Identifier: GPL-3.0-only
// The on-screen keyboard during a game: Select + Start (View + Menu, − and +,
// Share + Options) pressed briefly shows it over the picture, in the layout of the interface language. The
// controller then types instead of playing: each key goes to the game as a
// key of a real keyboard, for a name or a message. A finger or a click types
// too. Its size, its opacity and its place are settings, also changed in the
// game: with the controller, with − and + beside its line of text, or a
// finger held 3 s on it to move it. Drawn once here, through the small canvas
// each player provides.
#pragma once

#include "input/controller_labels.hpp"
#include "input/luna_input_encoder.hpp"
#include "ui/virtual_keyboard.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace lunanx::ui
{
// Where the keyboard sits in the room around it: x from the left edge (0) to
// the right one (1), y from the top (0) to the bottom (1). It starts at the
// bottom, centred, and always stays whole on the screen.
struct KeyboardPlace
{
    float x = 0.5f, y = 1.0f;
};

// Its size and opacity in percent, as the settings offer them, and its place
// in percent of the room around it.
inline constexpr std::array<int, 7> kKeyboardSizes {40, 50, 60, 70, 80, 90, 100};
inline constexpr std::array<int, 9> kKeyboardOpacities {20, 30, 40, 50, 60, 70, 80, 90, 100};
struct KeyboardLook
{
    int size = 100, opacity = 100, x = 50, y = 100;
    bool operator==(const KeyboardLook&) const = default;
};

// What the players draw: a copy, taken under the session's lock.
struct GameKeyboardView
{
    std::vector<std::vector<VirtualKey>> rows;
    std::size_t row = 0, column = 0;
    bool shifted = false;
    // What was typed since the keyboard opened, as the game received it.
    std::string text;
    // The buttons that type, delete, close…, named as the controller shows
    // them, on two lines; or what a finger or a button just changed.
    std::string hint;
    KeyboardPlace place;
    // The size setting (0.4 to 1) and how solid it is (0.2 to 1).
    float scale = 1.0f, opacity = 1.0f;
    // A finger held on it: how close to picking it up (0 to 1), then it
    // follows the finger and its frame lights up.
    float holding = 0;
    bool moving = false;
};

// Where the keyboard and its keys are in a view of width × height, for
// drawing and touches. A key is at most `max_unit` wide (76 points; more
// pixels on a dense screen), times `scale`.
struct GameKeyboardLayout
{
    struct Key
    {
        float x = 0, y = 0, width = 0, height = 0;
        std::size_t row = 0, column = 0;
    };
    struct Box
    {
        float x = 0, y = 0, width = 0, height = 0;
        bool Contains(float px, float py) const { return px >= x && px <= x + width && py >= y && py <= y + height; }
    };
    float left = 0, top = 0, width = 0, height = 0, unit = 0;
    // The line showing what was typed, and the hint below the keys.
    float field_left = 0, field_width = 0, field_top = 0, field_height = 0, hint_y = 0;
    // Beside that line: − and + for the size on the left, for the opacity on
    // the right, each with its icon between them.
    Box size_less, size_more, fade_less, fade_more;
    float size_icon_x = 0, fade_icon_x = 0;
    std::vector<Key> keys;
};

GameKeyboardLayout LayoutGameKeyboard(const std::vector<std::vector<VirtualKey>>& rows, float width, float height,
                                      float max_unit = 76, float scale = 1.0f, KeyboardPlace place = {});

// A key typed for the game, named as a browser's KeyboardEvent.key ("a", "É",
// " ", "Backspace", "Enter"), and whether Shift goes with it.
struct TypedKey
{
    std::string key;
    bool shift = false;
};

class GameKeyboard
{
  public:
    using Clock = std::chrono::steady_clock;
    // A finger held still on the keyboard, beside its keys: a bar fills
    // from kHoldShown, and at kHoldToMove the keyboard follows the finger.
    static constexpr std::chrono::milliseconds kHoldShown {600}, kHoldToMove {3000};

    explicit GameKeyboard(std::string language) : language_(std::move(language)) {}

    // A controller report, with A/B and X/Y as the player set them. Returns
    // true when the game must not get it: while the keyboard is open, and
    // until every button that opened or closed it is let go. The keys typed
    // are added to `typed`. A types the focused key, B deletes, X adds a
    // space, Y switches the capitals, L3 the symbols; pressed alone and let
    // go, Menu sends Enter and closes, View closes, LB and RB make it more or
    // less transparent, LT and RT smaller or larger.
    bool Update(const input::GamepadState& pad, Clock::time_point now, std::vector<TypedKey>& typed);

    // Fingers and clicks, in a view of width × height, `max_unit` as given to
    // PaintGameKeyboard. A finger lands: true when on the keyboard, which then
    // has it until it lifts. A key types at once, the nearest one when the
    // finger lands between two; − and + change the size and the opacity.
    bool TouchDown(std::uint64_t finger, float x, float y, float width, float height, float max_unit,
                   Clock::time_point now, std::vector<TypedKey>& typed);
    void TouchMove(std::uint64_t finger, float x, float y, float width, float height, float max_unit);
    void TouchUp(std::uint64_t finger, float x, float y, float width, float height, float max_unit);
    void TouchCancel(std::uint64_t finger);
    // Often (each frame the players check Revision): a finger held long
    // enough picks the keyboard up, a value just changed gives way to the hint.
    void Hold(Clock::time_point now);
    bool Touched() const { return !touches_.empty(); }

    bool Open() const { return keys_ != nullptr; }
    void Close();
    // Opens or closes it without the chord: « ABC » on a touch screen.
    void Toggle();
    GameKeyboardView View(input::ControllerFamily family, bool swap_ab, bool swap_xy) const;
    // Changes with everything the keyboard shows, so that players redraw it.
    std::uint64_t Revision() const { return revision_; }

    // Its size, opacity and place, from the settings; and back to them once
    // changed in the game (true once after each change).
    void SetLook(const KeyboardLook& look);
    KeyboardLook Look() const;
    bool TakeLookChanged() { return std::exchange(look_changed_, false); }

  private:
    // A finger on the keyboard but on no key: it may pick the keyboard up.
    struct Touch
    {
        std::uint64_t finger = 0;
        // Where it landed, the keyboard's corner then, and how far it may
        // slide and still pick the keyboard up.
        float x = 0, y = 0, left = 0, top = 0, slop = 0;
        Clock::time_point down_at {};
        bool slid = false, moving = false;
    };
    // What the hint shows for a moment after a change.
    enum class Shown { Nothing, Size, Opacity };

    void Show();
    void Press(std::vector<TypedKey>& typed);
    void Type(const std::string& key, bool shift, std::vector<TypedKey>& typed);
    // One step smaller or larger, or more or less solid.
    void Step(bool size, bool more, Clock::time_point now);
    GameKeyboardLayout Layout(float width, float height, float max_unit) const;
    bool Moving() const;

    std::string language_;
    std::unique_ptr<VirtualKeyboard> keys_;
    std::string text_;
    std::uint64_t revision_ = 0;
    std::uint32_t previous_ = 0;
    // View + Menu held since chord_since_, until both are let go.
    bool chord_held_ = false;
    Clock::time_point chord_since_ {};
    // After opening or closing: wait until the controller is let go.
    bool latched_ = false;
    // LB, RB, LT, RT, View or Menu pressed alone: it acts when let go, unless
    // another button joined it (View + Menu closes the keyboard).
    std::uint32_t armed_ = 0;
    std::uint32_t repeat_bit_ = 0;
    Clock::time_point repeat_at_ {};
    std::vector<Touch> touches_;
    float holding_ = 0;
    int size_ = 100, opacity_ = 100;
    KeyboardPlace place_;
    bool look_changed_ = false;
    Shown shown_ = Shown::Nothing;
    Clock::time_point shown_until_ {};
};

// The keys of a text, one by one, as typed on a keyboard.
std::vector<std::string> SplitCharacters(const std::string& text);

namespace keyboard_paint
{
// Colours are 0xAARRGGBB, as the players' canvases take them.
inline std::uint32_t Fade(std::uint32_t color, float opacity)
{
    const float alpha = static_cast<float>(color >> 24) * std::clamp(opacity, 0.0f, 1.0f);
    return (static_cast<std::uint32_t>(alpha + 0.5f) << 24) | (color & 0xffffffu);
}

constexpr std::uint32_t kPanel = 0xeb120e1fu, kPanelEdge = 0x40ffffffu, kKey = 0xff2a2340u, kKeyEdge = 0x26ffffffu,
                        kFocus = 0xff7c4dffu, kShift = 0xff4a3a80u, kField = 0xff0b0916u, kText = 0xffffffffu,
                        kSecondary = 0xb3ffffffu;

// The end of `text` that fits in `width`, after an ellipsis.
template <class Canvas> std::string Tail(Canvas& canvas, const std::string& text, float size, float width)
{
    if (canvas.TextWidth(text, size) <= width) return text;
    auto characters = SplitCharacters(text);
    std::string shown;
    for (auto it = characters.rbegin(); it != characters.rend(); ++it)
    {
        if (canvas.TextWidth("…" + *it + shown, size) > width) break;
        shown = *it + shown;
    }
    return "…" + shown;
}

template <class Canvas> void Label(Canvas& canvas, const std::string& text, float x, float y, float size, float width,
                                   std::uint32_t color)
{
    if (text.empty()) return;
    const float needed = canvas.TextWidth(text, size);
    canvas.Text(text, x, y, needed > width && needed > 0 ? std::max(6.0f, size * width / needed) : size, color);
}

// The arrow of the shift key, centred on (x, y), `s` high; filled when on.
template <class Canvas> void ShiftIcon(Canvas& canvas, float x, float y, float s, bool filled, std::uint32_t color)
{
    const float w = s * 0.42f, stem = s * 0.2f;
    const std::vector<float> arrow {x,        y - s / 2, x + w,    y,         x + stem, y,
                                    x + stem, y + s / 2, x - stem, y + s / 2, x - stem, y,
                                    x - w,    y};
    canvas.Polygon(arrow, filled ? color : 0, color, std::max(1.0f, s * 0.09f));
}

// The size icon: a frame with a small square in its corner, centred on (x, y).
template <class Canvas> void SizeIcon(Canvas& canvas, float x, float y, float r, std::uint32_t color)
{
    const float line = std::max(1.0f, r * 0.18f);
    canvas.RoundRect(x - r, y - r, 2 * r, 2 * r, r * 0.2f, 0, color, line);
    canvas.RoundRect(x - r, y + r * 0.1f, r * 0.9f, r * 0.9f, r * 0.15f, color, 0, 0);
}

// The opacity icon: a circle, its left half filled, centred on (x, y), radius r.
template <class Canvas> void FadeIcon(Canvas& canvas, float x, float y, float r, std::uint32_t color)
{
    const float line = std::max(1.0f, r * 0.18f);
    canvas.RoundRect(x - r, y - r, 2 * r, 2 * r, r, 0, color, line);
    std::vector<float> half;
    for (int step = 0; step <= 12; ++step)
    {
        const float angle = 1.5707964f + 3.1415927f * static_cast<float>(step) / 12.0f;
        half.push_back(x + r * std::cos(angle));
        half.push_back(y - r * std::sin(angle));
    }
    canvas.Polygon(half, color, 0, 0);
}

// The delete key's left-pointing tag with a cross, centred on (x, y), `s` high.
template <class Canvas> void BackspaceIcon(Canvas& canvas, float x, float y, float s, std::uint32_t color)
{
    const float h = s * 0.4f, left = x - s * 0.75f, right = x + s * 0.6f, tip = x - s * 0.3f;
    const float line = std::max(1.0f, s * 0.09f);
    canvas.Polygon({left, y, tip, y - h, right, y - h, right, y + h, tip, y + h}, 0, color, line);
    const float c = x + s * 0.15f, d = s * 0.18f;
    canvas.Line(c - d, y - d, c + d, y + d, color, line);
    canvas.Line(c - d, y + d, c + d, y - d, color, line);
}
} // namespace keyboard_paint

// Draws the keyboard in a view of width × height, at its place, size and
// opacity: the panel and the keys fade fully, the focused key and the letters
// less, so that they stay readable. Canvas has
// RoundRect(left, top, width, height, radius, fill, stroke, line),
// Polygon(points, fill, stroke, line), Line(x1, y1, x2, y2, colour, line),
// Text(text, centre x, centre y, size, colour) and TextWidth(text, size).
template <class Canvas>
void PaintGameKeyboard(Canvas& canvas, const GameKeyboardView& view, float width, float height, float max_unit = 76)
{
    using namespace keyboard_paint;
    const auto layout = LayoutGameKeyboard(view.rows, width, height, max_unit, view.scale, view.place);
    if (layout.keys.empty()) return;
    const float opacity = std::clamp(view.opacity, 0.2f, 1.0f);
    const float focus = 0.45f + 0.55f * opacity, letters = 0.6f + 0.4f * opacity;
    const std::uint32_t text = Fade(kText, letters);
    const float u = layout.unit;
    // Held by a finger, it has a purple frame; until then, a purple bar
    // fills along its top.
    canvas.RoundRect(layout.left, layout.top, layout.width, layout.height, u * 0.3f, Fade(kPanel, opacity),
                     view.moving ? kFocus : Fade(kPanelEdge, opacity),
                     view.moving ? std::max(2.0f, u * 0.06f) : std::max(1.0f, u * 0.02f));
    if (!view.moving && view.holding > 0)
    {
        const float bar = std::max(3.0f, u * 0.08f), inset = u * 0.3f;
        canvas.RoundRect(layout.left + inset, layout.top + bar * 0.75f,
                         (layout.width - 2 * inset) * std::min(view.holding, 1.0f), bar, bar / 2, kFocus, 0, 0);
    }
    // What the game received, its end if it is long.
    canvas.RoundRect(layout.field_left, layout.field_top, layout.field_width, layout.field_height, u * 0.18f,
                     Fade(kField, opacity), Fade(kKeyEdge, opacity), std::max(1.0f, u * 0.02f));
    const float text_size = u * 0.36f;
    canvas.Text(Tail(canvas, view.text + "|", text_size, layout.field_width - u * 0.4f),
                layout.field_left + layout.field_width / 2, layout.field_top + layout.field_height / 2, text_size, text);
    for (const auto& key : layout.keys)
    {
        const auto& item = view.rows[key.row][key.column];
        const bool focused = key.row == view.row && key.column == view.column;
        const bool active = item.kind == KeyKind::Shift && view.shifted;
        const std::uint32_t fill = focused ? Fade(kFocus, focus) : Fade(active ? kShift : kKey, opacity);
        canvas.RoundRect(key.x, key.y, key.width, key.height, u * 0.14f, fill,
                         focused ? Fade(kText, focus) : Fade(kKeyEdge, opacity),
                         focused ? std::max(1.5f, u * 0.04f) : std::max(1.0f, u * 0.02f));
        const float cx = key.x + key.width / 2, cy = key.y + key.height / 2;
        if (item.kind == KeyKind::Shift)
            ShiftIcon(canvas, cx, cy, u * 0.42f, view.shifted, text);
        else if (item.kind == KeyKind::Backspace)
            BackspaceIcon(canvas, cx, cy, u * 0.42f, text);
        else
            Label(canvas, item.label, cx, cy, item.span > 1 ? u * 0.3f : u * 0.4f, key.width - u * 0.16f, text);
    }
    // − and + for the size and for the opacity, their icons between them.
    for (const auto* box : {&layout.size_less, &layout.size_more, &layout.fade_less, &layout.fade_more})
    {
        canvas.RoundRect(box->x, box->y, box->width, box->height, u * 0.14f, Fade(kKey, opacity),
                         Fade(kKeyEdge, opacity), std::max(1.0f, u * 0.02f));
        const float cx = box->x + box->width / 2, cy = box->y + box->height / 2, d = u * 0.16f;
        const float line = std::max(1.5f, u * 0.05f);
        canvas.Line(cx - d, cy, cx + d, cy, text, line);
        if (box == &layout.fade_more || box == &layout.size_more) canvas.Line(cx, cy - d, cx, cy + d, text, line);
    }
    SizeIcon(canvas, layout.size_icon_x, layout.field_top + layout.field_height / 2, u * 0.2f, text);
    FadeIcon(canvas, layout.fade_icon_x, layout.field_top + layout.field_height / 2, u * 0.2f, text);
    // The hint, on two lines when it has two.
    const auto hint = Fade(kSecondary, letters);
    const auto newline = view.hint.find('\n');
    if (newline == std::string::npos)
    {
        Label(canvas, view.hint, layout.left + layout.width / 2, layout.hint_y, u * 0.24f, layout.width - u * 0.4f,
              hint);
    }
    else
    {
        Label(canvas, view.hint.substr(0, newline), layout.left + layout.width / 2, layout.hint_y - u * 0.17f,
              u * 0.24f, layout.width - u * 0.4f, hint);
        Label(canvas, view.hint.substr(newline + 1), layout.left + layout.width / 2, layout.hint_y + u * 0.17f,
              u * 0.24f, layout.width - u * 0.4f, hint);
    }
}
} // namespace lunanx::ui
