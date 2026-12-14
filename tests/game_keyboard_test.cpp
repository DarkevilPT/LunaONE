// SPDX-License-Identifier: GPL-3.0-only
// The on-screen keyboard during a game: View + Menu, pressed briefly, opens
// and closes it; while it is open the controller types instead of playing; what it types
// leaves as keys; a finger types the key under it, changes the size and the
// opacity, and moves the keyboard when held.
#include "ui/game_keyboard.hpp"

#include <cassert>
#include <chrono>
#include <cmath>

using namespace lunanx;
using namespace lunanx::ui;
using namespace std::chrono_literals;

namespace
{
input::GamepadState Pad(std::uint16_t buttons, int lt = 0, int rt = 0)
{
    input::GamepadState pad;
    pad.buttons = buttons;
    pad.left_trigger = static_cast<std::uint8_t>(lt);
    pad.right_trigger = static_cast<std::uint8_t>(rt);
    return pad;
}

const auto kChord = Pad(input::kBack | input::kStart);
} // namespace

int main()
{
    auto now = GameKeyboard::Clock::time_point {} + 1h;
    std::vector<TypedKey> typed;
    GameKeyboard keyboard("fr");
    const auto tick = [&](const input::GamepadState& pad) {
        now += 16ms;
        return keyboard.Update(pad, now, typed);
    };

    // Closed: the game gets the controller.
    assert(!tick(Pad(input::kA)));
    assert(!tick(Pad(0)));
    assert(!keyboard.Open());

    // The chord opens it once both are let go; nothing reaches the game
    // meanwhile, and after that the controller types.
    const auto revision = keyboard.Revision();
    assert(tick(kChord));
    assert(!keyboard.Open());
    assert(tick(Pad(input::kBack)));
    assert(!keyboard.Open());
    assert(tick(Pad(0)));
    assert(keyboard.Open() && keyboard.Revision() != revision);
    assert(typed.empty());

    // French layout: « a » first, « z » to its right.
    assert(tick(Pad(input::kA)));
    assert(tick(Pad(0)));
    assert(typed.size() == 1 && typed[0].key == "a" && !typed[0].shift);
    tick(Pad(input::kDpadRight));
    tick(Pad(0));
    tick(Pad(input::kA));
    tick(Pad(0));
    assert(typed.size() == 2 && typed[1].key == "z");

    // Y is Shift: one capital, then lower case again.
    tick(Pad(input::kY));
    tick(Pad(0));
    tick(Pad(input::kA));
    tick(Pad(0));
    assert(typed.size() == 3 && typed[2].key == "Z" && typed[2].shift);
    tick(Pad(input::kA));
    tick(Pad(0));
    assert(typed.size() == 4 && typed[3].key == "z" && !typed[3].shift);

    // B deletes, X is a space; what the game got shows in the field.
    tick(Pad(input::kB));
    tick(Pad(0));
    tick(Pad(input::kX));
    tick(Pad(0));
    assert(typed.size() == 6 && typed[4].key == "Backspace" && typed[5].key == " ");
    assert(keyboard.View(input::ControllerFamily::Xbox, false, false).text == "azZ ");

    // A held direction repeats after a pause: right four times within a second.
    const auto column = keyboard.View(input::ControllerFamily::Xbox, false, false).column;
    tick(Pad(input::kDpadRight));
    for (int i = 0; i < 40; ++i) tick(Pad(input::kDpadRight));
    tick(Pad(0));
    assert(keyboard.View(input::ControllerFamily::Xbox, false, false).column > column + 2);

    // The stick moves too.
    input::GamepadState stick;
    stick.left_y = -30000;
    tick(stick);
    tick(Pad(0));
    assert(keyboard.View(input::ControllerFamily::Xbox, false, false).row == 2);

    // Menu alone, let go, sends Enter and closes; then the game has the controller.
    typed.clear();
    assert(tick(Pad(input::kStart)));
    assert(keyboard.Open() && typed.empty());
    assert(tick(Pad(0)));
    assert(!keyboard.Open());
    assert(typed.size() == 1 && typed[0].key == "Enter");
    assert(!tick(Pad(0)));
    assert(!tick(Pad(input::kA)));
    assert(typed.size() == 1);

    // The chord again opens, and closes without Enter, even when View or
    // Menu went down first.
    tick(Pad(0));
    assert(tick(kChord));
    tick(Pad(0));
    assert(keyboard.Open());
    assert(tick(Pad(input::kStart)));
    assert(tick(kChord));
    assert(keyboard.Open());
    assert(!tick(Pad(0)));
    assert(!keyboard.Open());
    assert(typed.size() == 1);

    // Held 5 seconds, it leaves the game instead: the keyboard stays closed.
    assert(tick(kChord));
    now += kLeaveHold;
    assert(tick(kChord));
    assert(!tick(Pad(0)) && !keyboard.Open());

    // The hint names the controller's buttons, on two lines.
    tick(kChord);
    tick(Pad(0));
    const auto view = keyboard.View(input::ControllerFamily::PlayStation, false, false);
    assert(view.hint.find("✕") != std::string::npos && view.hint.find("L2 / R2") != std::string::npos);
    assert(view.hint.find('\n') != std::string::npos);
    assert(view.scale == 1.0f && view.opacity == 1.0f && view.place.y == 1.0f);

    // LB alone, let go: less opaque; RT alone: no change, it is already full size.
    // The chord changes neither.
    tick(Pad(input::kLeftShoulder));
    assert(keyboard.Look().opacity == 100);
    tick(Pad(0));
    assert(keyboard.Look().opacity == 90 && keyboard.TakeLookChanged() && !keyboard.TakeLookChanged());
    assert(keyboard.View(input::ControllerFamily::Xbox, false, false).hint.find("90 %") != std::string::npos);
    tick(Pad(0, 0, 255));
    tick(Pad(0));
    assert(keyboard.Look().size == 100);
    tick(Pad(0, 255));
    tick(Pad(0));
    assert(keyboard.Look().size == 90);
    tick(Pad(input::kLeftShoulder));
    tick(Pad(input::kLeftShoulder | input::kRightShoulder, 255));
    tick(Pad(0));
    assert(keyboard.Open() && keyboard.Look().opacity == 90 && keyboard.Look().size == 90);
    // The value shows a moment, then the hint again.
    keyboard.Hold(now + 2s);
    assert(keyboard.View(input::ControllerFamily::Xbox, false, false).hint.find("%") == std::string::npos);

    // L3 shows the symbols, the digits stay; again, the letters.
    tick(Pad(input::kLeftThumb));
    tick(Pad(0));
    auto symbols = keyboard.View(input::ControllerFamily::Xbox, false, false);
    assert(symbols.rows[0][0].label == "1" && symbols.rows[1][0].label == "@");
    tick(Pad(input::kLeftThumb));
    tick(Pad(0));
    assert(keyboard.View(input::ControllerFamily::Xbox, false, false).rows[1][0].label == "a");

    // View alone, let go, closes without Enter.
    typed.clear();
    tick(Pad(input::kBack));
    assert(keyboard.Open());
    tick(Pad(0));
    assert(!keyboard.Open() && typed.empty());
    tick(Pad(0));

    // Settings: the nearest step, a place in percent.
    keyboard.SetLook({100, 100, 50, 100});
    assert((keyboard.Look() == KeyboardLook {100, 100, 50, 100}));
    keyboard.SetLook({73, 14, 20, 0});
    assert((keyboard.Look() == KeyboardLook {70, 20, 20, 0}));
    keyboard.SetLook({});

    // Fingers: the layout fits the view, and a finger on a key types it as
    // it lands.
    tick(kChord);
    tick(Pad(0));
    const auto rows = keyboard.View(input::ControllerFamily::Xbox, false, false).rows;
    auto layout = LayoutGameKeyboard(rows, 1280, 720);
    assert(layout.left >= 0 && layout.left + layout.width <= 1280 && layout.top > 0 && layout.top + layout.height <= 720);
    assert(layout.height <= 720 * 0.63f);
    assert(layout.field_left > layout.size_more.x && layout.field_left + layout.field_width < layout.fade_less.x);
    const auto& key = layout.keys[1]; // « 2 » on the row of digits
    typed.clear();
    assert(keyboard.TouchDown(1, key.x + key.width / 2, key.y + key.height / 2, 1280, 720, 76, now, typed));
    assert(typed.size() == 1 && typed[0].key == "2");
    keyboard.TouchUp(1, key.x + key.width / 2, key.y + key.height / 2, 1280, 720, 76);
    // Between two keys: the nearer one.
    const auto& three = layout.keys[2];
    assert(keyboard.TouchDown(1, three.x - 1, three.y + three.height / 2, 1280, 720, 76, now, typed));
    assert(typed.size() == 2 && typed[1].key == "3");
    keyboard.TouchUp(1, 0, 0, 1280, 720, 76);
    // Above the keyboard: the game's.
    assert(!keyboard.TouchDown(1, 640, 10, 1280, 720, 76, now, typed));
    assert(typed.size() == 2 && !keyboard.Touched());

    // − beside the line of text: smaller, at the bottom still.
    const auto& less = layout.size_less;
    assert(keyboard.TouchDown(2, less.x + less.width / 2, less.y + less.height / 2, 1280, 720, 76, now, typed));
    keyboard.TouchUp(2, less.x + less.width / 2, less.y + less.height / 2, 1280, 720, 76);
    assert(keyboard.Look().size == 90 && keyboard.TakeLookChanged());
    keyboard.SetLook({90, 50, 50, 100});
    const auto more = LayoutGameKeyboard(rows, 1280, 720, 76, 0.9f).fade_more;
    keyboard.TouchDown(2, more.x + more.width / 2, more.y + more.height / 2, 1280, 720, 76, now, typed);
    keyboard.TouchUp(2, 0, 0, 1280, 720, 76);
    assert(keyboard.Look().opacity == 60);
    assert(typed.size() == 2);

    // Held 3 s on its line of text, it follows the finger up.
    layout = LayoutGameKeyboard(rows, 1280, 720, 76, 0.9f);
    const float fx = layout.field_left + layout.field_width / 2, fy = layout.field_top + layout.field_height / 2;
    assert(keyboard.TouchDown(3, fx, fy, 1280, 720, 76, now, typed));
    keyboard.Hold(now + 300ms);
    assert(keyboard.View(input::ControllerFamily::Xbox, false, false).holding == 0);
    keyboard.Hold(now + 1500ms);
    auto held = keyboard.View(input::ControllerFamily::Xbox, false, false);
    assert(held.holding > 0 && held.holding < 1 && !held.moving);
    keyboard.Hold(now + 3100ms);
    assert(keyboard.View(input::ControllerFamily::Xbox, false, false).moving);
    keyboard.TouchMove(3, fx, fy - 200, 1280, 720, 76);
    keyboard.TouchUp(3, fx, fy - 200, 1280, 720, 76);
    const auto moved = keyboard.Look();
    assert(moved.y < 100 && moved.y > 0 && moved.x == 50 && keyboard.TakeLookChanged());
    const auto after = LayoutGameKeyboard(rows, 1280, 720, 76, 0.9f, {moved.x / 100.0f, moved.y / 100.0f});
    assert(std::abs(after.top - (layout.top - 200)) < 8);
    // A finger that slides first does not pick it up.
    keyboard.TouchDown(4, fx, fy - 200, 1280, 720, 76, now, typed);
    keyboard.TouchMove(4, fx + 100, fy - 200, 1280, 720, 76);
    keyboard.Hold(now + 4s);
    assert(!keyboard.View(input::ControllerFamily::Xbox, false, false).moving);
    keyboard.TouchCancel(4);
    assert(!keyboard.Touched());

    // Never off the screen, nor larger than it.
    const auto corner = LayoutGameKeyboard(rows, 1280, 720, 76, 0.4f, {0, 0});
    assert(corner.left > 0 && corner.top > 0 && corner.left < 30 && corner.top < 30);
    const auto far = LayoutGameKeyboard(rows, 1280, 720, 76, 0.4f, {1, 1});
    assert(far.left + far.width < 1280 && far.top + far.height < 720 && far.left + far.width > 1250);
    // A small phone screen in portrait still fits.
    const auto narrow = LayoutGameKeyboard(rows, 390, 844);
    assert(narrow.left >= 0 && narrow.left + narrow.width <= 390);

    assert((SplitCharacters("é1Ж") == std::vector<std::string> {"é", "1", "Ж"}));
    return 0;
}
