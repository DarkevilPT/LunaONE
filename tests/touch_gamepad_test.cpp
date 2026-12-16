// SPDX-License-Identifier: GPL-3.0-only
// The on-screen controller of the iOS and Android players: layout on a phone
// and a tablet, buttons, triggers, sticks, D-pad, sliding between face
// buttons, several fingers at once, and the show/hide button.
#include "input/touch_gamepad.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
#include <tuple>
#include <vector>

using namespace lunanx::input;

namespace
{
const TouchShape& Shape(const std::vector<TouchShape>& shapes, const std::string& label, TouchShape::Kind kind)
{
    for (const auto& shape : shapes)
        if (shape.label == label && shape.kind == kind)
            return shape;
    std::fprintf(stderr, "no shape %s\n", label.c_str());
    assert(false);
    return shapes.front();
}

const TouchShape& Labelled(const TouchGamepad& pad, const std::string& label)
{
    static std::vector<TouchShape> shapes;
    shapes = pad.Shapes();
    for (const auto& shape : shapes)
        if (shape.label == label)
            return shape;
    std::fprintf(stderr, "no shape %s\n", label.c_str());
    assert(false);
    return shapes.front();
}

const TouchShape& OfKind(const TouchGamepad& pad, TouchShape::Kind kind, int nth = 0)
{
    static std::vector<TouchShape> shapes;
    shapes = pad.Shapes();
    for (const auto& shape : shapes)
        if (shape.kind == kind && nth-- == 0)
            return shape;
    assert(false);
    return shapes.front();
}

// Whether two controls overlap: circles by their radius, pills by their box.
bool Overlap(const TouchShape& a, const TouchShape& b)
{
    const auto pill = [](const TouchShape& s) { return s.kind == TouchShape::Kind::Pill; };
    if (pill(a) && pill(b))
        return std::abs(a.x - b.x) * 2 < a.w + b.w && std::abs(a.y - b.y) * 2 < a.h + b.h;
    if (pill(a) || pill(b))
    {
        const auto& box = pill(a) ? a : b;
        const auto& round = pill(a) ? b : a;
        const float nx = std::clamp(round.x, box.x - box.w / 2, box.x + box.w / 2);
        const float ny = std::clamp(round.y, box.y - box.h / 2, box.y + box.h / 2);
        return std::hypot(round.x - nx, round.y - ny) < round.w;
    }
    return std::hypot(a.x - b.x, a.y - b.y) < a.w + b.w;
}

void NoOverlap(const TouchGamepad& pad)
{
    const auto shapes = pad.Shapes();
    for (std::size_t i = 0; i < shapes.size(); ++i)
        for (std::size_t j = i + 1; j < shapes.size(); ++j)
            if (Overlap(shapes[i], shapes[j]))
            {
                std::fprintf(stderr, "%s and %s overlap\n", shapes[i].label.c_str(), shapes[j].label.c_str());
                assert(false);
            }
}

bool Inside(const TouchShape& shape, float width, float height)
{
    const float reach = shape.kind == TouchShape::Kind::Pill ? shape.w / 2 : shape.w;
    const float reach_y = shape.kind == TouchShape::Kind::Pill ? shape.h / 2 : shape.w;
    return shape.x - reach >= 0 && shape.x + reach <= width && shape.y - reach_y >= 0 && shape.y + reach_y <= height;
}
} // namespace

int main()
{
    // An iPhone held sideways: 844 x 390 points, notch and home indicator.
    TouchGamepad pad;
    pad.Layout(844, 390, 47, 0, 47, 21, 4.2f);
    assert(pad.Visible());
    const auto shapes = pad.Shapes();
    assert(shapes.size() == 17);
    assert(shapes.back().kind == TouchShape::Kind::Toggle);
    // « ABC » beside show/hide: a tap opens or closes the on-screen
    // keyboard, without pressing anything in the game.
    {
        const auto keyboard = Labelled(pad, "ABC");
        assert(std::abs(keyboard.y - shapes.back().y) < 1 && keyboard.x > shapes.back().x);
        assert(keyboard.opacity == 60 && shapes.back().opacity == 60);
        assert(pad.Begin(40, keyboard.x, keyboard.y, 10.0));
        assert(pad.State() == GamepadState {});
        assert(pad.End(40, 10.2) == TouchEvent::Keyboard && pad.State() == GamepadState {} && pad.Visible());
        // Slid away from it: nothing.
        assert(pad.Begin(41, keyboard.x, keyboard.y, 11.0));
        pad.Move(41, keyboard.x, keyboard.y + 120);
        assert(pad.End(41, 11.1) == TouchEvent::None);
        TouchGamepad without;
        without.SetKeyboardButton(false);
        without.Layout(844, 390, 47, 0, 47, 21, 4.2f);
        assert(without.Shapes().size() == 16);
        // Held down, it opens the editor, like show/hide.
        TouchGamepad held;
        held.Layout(844, 390, 47, 0, 47, 21, 4.2f);
        assert(held.Begin(42, keyboard.x, keyboard.y, 20.0) && !held.Hold(20.3));
        assert(held.Hold(20.7) && held.Editing());
        assert(held.End(42, 20.8) == TouchEvent::None);
        // Their own opacities, down to 0 %: out of sight, still under the finger.
        TouchGamepad faint;
        faint.SetButtonOpacities(0, 0);
        faint.SetButtonOpacities(7, 33); // not offered: kept as they were
        faint.Layout(844, 390, 47, 0, 47, 21, 4.2f);
        assert(faint.ToggleOpacity() == 0 && faint.KeyboardOpacity() == 0);
        assert(Labelled(faint, "ABC").opacity == 0 && faint.Shapes().back().opacity == 0);
        assert(std::ranges::all_of(faint.Shapes(), [](const auto& s) {
            return s.kind == TouchShape::Kind::Toggle || s.label == "ABC" || s.opacity == -1;
        }));
        assert(faint.Begin(43, keyboard.x, keyboard.y, 30.0) && faint.End(43, 30.1) == TouchEvent::Keyboard);
        const auto hide_button = faint.Shapes().back();
        assert(faint.Begin(44, hide_button.x, hide_button.y, 31.0) && faint.End(44, 31.1) == TouchEvent::Toggled);
        assert(!faint.Visible());
        // The editor shows them faintly, so that they can be found.
        faint.StartEditing();
        assert(Labelled(faint, "ABC").opacity == 30);
    }
    for (const auto& shape : shapes)
        assert(Inside(shape, 844, 390));
    // Left controls on the left, right ones on the right.
    assert(Shape(shapes, "LT", TouchShape::Kind::Pill).x < 422 && Shape(shapes, "RT", TouchShape::Kind::Pill).x > 422);
    assert(OfKind(pad, TouchShape::Kind::DPad).x < 422);
    assert(OfKind(pad, TouchShape::Kind::Stick, 0).x < 422 && OfKind(pad, TouchShape::Kind::Stick, 1).x > 422);
    assert(Labelled(pad, "A").y > Labelled(pad, "Y").y && Labelled(pad, "B").x > Labelled(pad, "X").x);
    // No guide button: View and Menu only.
    assert(std::ranges::none_of(shapes, [](const auto& shape) { return shape.label == "K" || shape.label == "G"; }));
    // No two controls overlap.
    NoOverlap(pad);

    // A tap in an empty area goes to the views below.
    assert(!pad.Begin(1, 422, 200));
    assert(pad.State() == GamepadState {});

    // A, held by one finger, then the right trigger by another.
    const auto a = Labelled(pad, "A");
    assert(pad.Begin(1, a.x + 2, a.y - 1));
    assert(pad.State().buttons == kA);
    assert(Labelled(pad, "A").pressed);
    const auto rt = Labelled(pad, "RT");
    assert(pad.Begin(2, rt.x, rt.y));
    assert(pad.State().right_trigger == 255 && pad.State().buttons == kA);
    // The first finger slides onto B.
    const auto b = Labelled(pad, "B");
    pad.Move(1, b.x, b.y);
    assert(pad.State().buttons == kB);
    assert(pad.End(1) == TouchEvent::None);
    assert(pad.End(2) == TouchEvent::None);
    assert(pad.State() == GamepadState {});

    // The left stick pushed fully right and up; further than the base still counts as full.
    const auto left = OfKind(pad, TouchShape::Kind::Stick, 0);
    assert(pad.Begin(3, left.x, left.y));
    pad.Move(3, left.x + left.w * 2, left.y);
    assert(pad.State().left_x == 32767 && pad.State().left_y == 0);
    assert(OfKind(pad, TouchShape::Kind::Stick, 0).knob_x == left.x + left.w);
    // Full speed is reached before the edge of the base.
    pad.Move(3, left.x, left.y - left.w * 0.6f);
    assert(pad.State().left_x == 0 && pad.State().left_y == 32767);
    // A short push already walks: past the fifth of travel games ignore.
    pad.Move(3, left.x, left.y - left.w * 0.06f);
    assert(pad.State().left_y > 32767 / 5 && pad.State().left_y < 32767 / 3);
    // A thumb resting still sends nothing.
    pad.Move(3, left.x + 1, left.y);
    assert(pad.State().left_x == 0 && pad.State().left_y == 0);
    pad.End(3);
    // The left stick's centre is where the thumb lands: no jump when it lands off-centre.
    assert(pad.Begin(3, left.x + left.w * 0.5f, left.y + left.w * 0.3f));
    assert(pad.State().left_x == 0 && pad.State().left_y == 0);
    pad.Move(3, left.x + left.w * 0.5f, left.y + left.w * 0.3f - left.w * 0.3f);
    assert(pad.State().left_x == 0 && pad.State().left_y > 16384);
    pad.Move(3, left.x, left.y - left.w / 2);
    // The right stick at the same time, down and left.
    const auto right = OfKind(pad, TouchShape::Kind::Stick, 1);
    assert(pad.Begin(4, right.x - right.w, right.y));
    assert(pad.State().right_x == -32767 && pad.State().left_y > 16384);
    pad.End(3);
    pad.End(4);
    assert(pad.State() == GamepadState {});

    // D-pad: up, the up-right diagonal, then right.
    const auto dpad = OfKind(pad, TouchShape::Kind::DPad);
    assert(pad.Begin(5, dpad.x, dpad.y - dpad.w * 0.7f));
    assert(pad.State().buttons == kDpadUp);
    pad.Move(5, dpad.x + dpad.w * 0.5f, dpad.y - dpad.w * 0.5f);
    assert(pad.State().buttons == (kDpadUp | kDpadRight));
    assert(OfKind(pad, TouchShape::Kind::DPad).dpad == (kDpadUp | kDpadRight));
    pad.Move(5, dpad.x + dpad.w * 0.8f, dpad.y - dpad.w * 0.1f);
    assert(pad.State().buttons == kDpadRight);
    // Near the centre: nothing held.
    pad.Move(5, dpad.x + 1, dpad.y);
    assert(pad.State().buttons == 0);
    pad.End(5);

    // View, Menu, Guide and the stick buttons.
    for (const auto& [label, button] : {std::pair {"<", kBack}, {">", kStart}, {"LS", kLeftThumb},
                                        {"RS", kRightThumb}, {"LB", kLeftShoulder}, {"RB", kRightShoulder}})
    {
        const auto shape = Labelled(pad, label);
        assert(pad.Begin(6, shape.x, shape.y));
        assert(pad.State().buttons == button);
        pad.End(6);
    }
    const auto lt = Labelled(pad, "LT");
    assert(pad.Begin(6, lt.x, lt.y) && pad.State().left_trigger == 255);
    pad.Cancel();
    assert(pad.State() == GamepadState {});

    // The show/hide button: hiding lets go of what was held and leaves only itself.
    auto toggle = OfKind(pad, TouchShape::Kind::Toggle);
    assert(pad.Begin(7, a.x, a.y));
    assert(pad.Begin(8, toggle.x, toggle.y));
    assert(pad.End(8) == TouchEvent::Toggled);
    assert(!pad.Visible());
    assert(pad.State() == GamepadState {});
    assert(pad.Shapes().size() == 1);
    assert(!pad.Begin(9, a.x, a.y));
    assert(!pad.Hits(a.x, a.y) && pad.Hits(toggle.x, toggle.y));
    // A finger that slides away from the button before lifting changes nothing.
    assert(pad.Begin(10, toggle.x, toggle.y));
    pad.Move(10, toggle.x + 200, toggle.y + 200);
    assert(pad.End(10) == TouchEvent::None && !pad.Visible());
    // A touch the system cancels does not press it either.
    assert(pad.Begin(13, toggle.x, toggle.y));
    pad.Drop(13);
    assert(!pad.Visible() && pad.End(13) == TouchEvent::None);
    assert(pad.Begin(11, toggle.x, toggle.y) && pad.End(11) == TouchEvent::Toggled);
    assert(pad.Visible());

    // The same layout again keeps the fingers; a new size releases them.
    assert(pad.Begin(12, a.x, a.y));
    pad.Layout(844, 390, 47, 0, 47, 21, 4.2f);
    assert(pad.State().buttons == kA);
    pad.Layout(390, 844, 0, 47, 0, 34, 4.2f);
    assert(pad.State() == GamepadState {});
    // Upright phone: everything still on screen, in the lower part, and no
    // two controls touching: View and Menu move up between the D-pad and A B X Y.
    for (const auto& shape : pad.Shapes())
        if (shape.kind != TouchShape::Kind::Toggle && shape.label != "ABC")
            assert(Inside(shape, 390, 844) && shape.y > 844 / 2);
    NoOverlap(pad);
    assert(Labelled(pad, "<").y < OfKind(pad, TouchShape::Kind::Stick).y - OfKind(pad, TouchShape::Kind::Stick).w);

    // An iPad held upright, then on its side.
    pad.Layout(834, 1194, 0, 24, 0, 20, 4.2f);
    NoOverlap(pad);
    // A tablet: the controls keep their thumb size at the bottom of the screen.
    pad.Layout(1194, 834, 0, 24, 0, 20, 4.2f);
    assert(pad.Unit() == 4.2f);
    NoOverlap(pad);
    for (const auto& shape : pad.Shapes())
    {
        assert(Inside(shape, 1194, 834));
        if (shape.kind != TouchShape::Kind::Toggle && shape.label != "ABC")
            assert(shape.y > 834 - 20 - 100 * 4.2f);
    }

    // An iPad-sized limit: the controls shrink to the tablet's thumb size.
    pad.Layout(1194, 834, 0, 24, 0, 20, 3.3f);
    assert(pad.Unit() == 3.3f);
    NoOverlap(pad);

    // The size setting: smaller towards the corners, larger only where the
    // screen has room. Show/hide keeps its size.
    {
        TouchGamepad sized;
        sized.Layout(844, 390, 47, 0, 47, 21, 4.2f);
        const float full = sized.Unit();
        const auto toggle_full = OfKind(sized, TouchShape::Kind::Toggle);
        const auto stick_full = OfKind(sized, TouchShape::Kind::Stick, 0);
        sized.SetSize(60);
        assert(sized.Size() == 60 && std::abs(sized.Unit() - full * 0.6f) < 0.001f);
        NoOverlap(sized);
        const auto stick = OfKind(sized, TouchShape::Kind::Stick, 0);
        assert(stick.w < stick_full.w && stick.x < stick_full.x && stick.y > stick_full.y);
        assert(OfKind(sized, TouchShape::Kind::Toggle).w == toggle_full.w);
        for (const auto& shape : sized.Shapes())
            assert(Inside(shape, 844, 390));
        // A phone on its side is already full: 140 % stays at what fits.
        sized.SetSize(140);
        assert(sized.Unit() == full);
        // A tablet grows.
        sized.Layout(1194, 834, 0, 24, 0, 20, 3.3f);
        assert(std::abs(sized.Unit() - 3.3f * 1.4f) < 0.001f);
        NoOverlap(sized);
        // Sizes not offered snap to the nearest one.
        sized.SetSize(73);
        assert(sized.Size() == 70);
        // Down to a fifth.
        sized.Layout(844, 390, 47, 0, 47, 21, 4.2f);
        sized.SetSize(20);
        assert(sized.Size() == 20 && std::abs(sized.Unit() - full * 0.2f) < 0.001f);
        NoOverlap(sized);
    }

    // The editor: show/hide held opens it; then every touch is its own and
    // nothing reaches the game.
    {
        TouchGamepad edit;
        edit.Layout(844, 390, 47, 0, 47, 21, 4.2f);
        assert(!edit.Customized() && edit.SaveLayout().empty());
        auto toggle_shape = OfKind(edit, TouchShape::Kind::Toggle);
        // A short tap still shows and hides.
        assert(edit.Begin(1, toggle_shape.x, toggle_shape.y, 10.0));
        assert(!edit.Hold(10.3));
        assert(edit.End(1, 10.3) == TouchEvent::Toggled && !edit.Visible() && !edit.Editing());
        // Held, it opens the editor while the finger is still down, even with
        // the controller hidden, and lifting it then does nothing more.
        assert(edit.Begin(2, toggle_shape.x, toggle_shape.y, 20.0));
        assert(!edit.Hold(20.4) && edit.Hold(20.7) && edit.Editing());
        assert(edit.End(2, 21.0) == TouchEvent::None && edit.Editing());
        assert(edit.Hits(422, 330) && edit.Begin(3, 422, 330, 22.0));
        edit.End(3);
        // Every control shows, show/hide and « ABC » too (to be moved), and
        // the editor's buttons.
        auto shapes = edit.Shapes();
        assert(std::ranges::count_if(shapes, [](const auto& s) { return s.kind == TouchShape::Kind::Toggle; }) == 1);
        assert(std::ranges::count_if(shapes, [](const auto& s) { return s.label == "ABC"; }) == 1);
        // The card: its help, the size and opacity rows (− , track, +),
        // its own − and +, Reset and Done.
        const auto count = [&](TouchShape::Kind kind, const char* label) {
            return std::ranges::count_if(shapes, [&](const auto& s) {
                return s.role != TouchShape::Role::Control && s.kind == kind && s.label == label;
            });
        };
        assert(count(TouchShape::Kind::Circle, "−") == 4 && count(TouchShape::Kind::Circle, "+") == 4);
        assert(count(TouchShape::Kind::Slider, "") == 2 && count(TouchShape::Kind::Panel, "") >= 2);
        assert(std::ranges::count_if(shapes, [](const auto& s) { return s.role != TouchShape::Role::Control; }) == 27);
        // The editor's buttons stay clear of the controls, on a phone either
        // way round and on a tablet.
        for (const auto& [w, h, l, t, r, b, max] : {std::tuple {844.f, 390.f, 47.f, 0.f, 47.f, 21.f, 4.2f},
                                                   {390.f, 844.f, 0.f, 47.f, 0.f, 34.f, 4.2f},
                                                   {1194.f, 834.f, 0.f, 24.f, 0.f, 20.f, 3.3f},
                                                   {834.f, 1194.f, 0.f, 24.f, 0.f, 20.f, 3.3f}})
        {
            TouchGamepad check;
            check.Layout(w, h, l, t, r, b, max);
            check.StartEditing();
            const auto all = check.Shapes();
            for (const auto& tool : all)
                if (tool.role != TouchShape::Role::Control && tool.kind == TouchShape::Kind::Pill)
                {
                    assert(Inside(tool, w, h));
                    for (const auto& control : all)
                        if (control.role == TouchShape::Role::Control && Overlap(tool, control))
                        {
                            std::fprintf(stderr, "%s covers %s at %gx%g\n", tool.label.c_str(), control.label.c_str(), w, h);
                            assert(false);
                        }
                }
        }
        const auto done = *std::ranges::find_if(shapes, [](const auto& s) { return s.role == TouchShape::Role::Primary; });
        assert(done.label == "Terminé" || done.label == "Done");
        // A press on A selects A alone and sends nothing to the game.
        const auto face_a = Labelled(edit, "A");
        const auto face_y = Labelled(edit, "Y");
        assert(edit.Begin(4, face_a.x, face_a.y));
        assert(edit.State() == GamepadState {});
        assert(Labelled(edit, "A").selected && !Labelled(edit, "Y").selected && !Labelled(edit, "LT").selected);
        // Dragged 100 points left and 30 up: A moves, Y stays where it was.
        edit.Move(4, face_a.x - 100, face_a.y - 30);
        assert(std::abs(Labelled(edit, "A").x - (face_a.x - 100)) < 0.5f && std::abs(Labelled(edit, "A").y - (face_a.y - 30)) < 0.5f);
        assert(std::abs(Labelled(edit, "Y").x - face_y.x) < 0.01f && std::abs(Labelled(edit, "Y").y - face_y.y) < 0.01f);
        assert(edit.State() == GamepadState {});
        // A second finger spreads to twice the distance: twice the size.
        const auto moved_a = Labelled(edit, "A");
        assert(edit.Begin(5, face_a.x - 100 + 40, face_a.y - 30));
        edit.Move(5, face_a.x - 100 + 80, face_a.y - 30);
        assert(std::abs(Labelled(edit, "A").w - moved_a.w * 2) < 0.01f);
        edit.End(5);
        edit.End(4);
        // − then takes it down by tens: 200 → 190.
        // The editor's buttons of that label, the card's own small − and + left out.
        const auto tools = [&](const char* label) {
            std::vector<TouchShape> found;
            float largest = 0;
            for (const auto& s : edit.Shapes())
                if (s.role != TouchShape::Role::Control && s.label == label)
                {
                    found.push_back(s);
                    largest = std::max(largest, s.w);
                }
            std::erase_if(found, [&](const auto& s) { return s.w < largest - 0.01f; });
            assert(!found.empty());
            return found;
        };
        const auto tool = [&](const char* label) { return tools(label).front(); };
        // The size (0) or opacity (1) shown between − and +, and its buttons.
        const auto value = [&](int row) {
            const auto all = edit.Shapes();
            int seen = 0;
            for (const auto& s : all)
                if (s.role != TouchShape::Role::Control && s.kind == TouchShape::Kind::Text && s.label.ends_with(" %") &&
                    seen++ == row)
                    return s.label.substr(s.label.rfind(' ', s.label.size() - 3) + 1);
            assert(false);
            return std::string();
        };
        const auto button = [&](const char* label, int row) { return tools(label).at(row); };
        auto minus = tool("−");
        assert(edit.Begin(6, minus.x, minus.y) && edit.End(6) == TouchEvent::None);
        assert(std::abs(Labelled(edit, "A").w - moved_a.w * 1.9f) < 0.01f && value(0) == "190 %");
        // A part dragged off screen stays whole on it.
        const auto dpad = OfKind(edit, TouchShape::Kind::DPad);
        assert(edit.Begin(7, dpad.x, dpad.y));
        edit.Move(7, -500, -500);
        edit.End(7);
        assert(Inside(OfKind(edit, TouchShape::Kind::DPad), 844, 390));
        // A tap on empty space deselects: − and + then size the whole controller.
        assert(edit.Begin(8, 422, 330));
        edit.End(8);
        assert(!Labelled(edit, "A").selected && value(0) == "100 %" && value(1) == "60 %");
        auto plus = tool("+");
        minus = tool("−");
        assert(edit.Begin(9, minus.x, minus.y) && edit.End(9) == TouchEvent::None);
        assert(value(0) == "90 %");
        // The second row: the opacity, through the values of the settings.
        const auto fainter = button("−", 1);
        assert(edit.Begin(14, fainter.x, fainter.y) && edit.End(14) == TouchEvent::None);
        assert(edit.Opacity() == 40 && value(1) == "40 %" && edit.Size() == 90);
        const auto stronger = button("+", 1);
        for (int i = 0; i < 5; ++i)
        {
            assert(edit.Begin(15, stronger.x, stronger.y));
            edit.End(15);
        }
        assert(edit.Opacity() == 100);
        assert(edit.Begin(16, fainter.x, fainter.y) && edit.End(16) == TouchEvent::None && edit.Opacity() == 80);
        // Lifting away from a button does not press it.
        assert(edit.Begin(10, plus.x, plus.y));
        edit.Move(10, plus.x, plus.y + 150);
        assert(edit.End(10) == TouchEvent::None && edit.Size() == 90);
        // Done closes the editor and shows the controller.
        const auto finish = tool(done.label.c_str());
        assert(edit.Begin(11, finish.x, finish.y) && edit.End(11) == TouchEvent::EditFinished);
        assert(!edit.Editing() && edit.Visible() && edit.Size() == 90 && edit.Opacity() == 80 && edit.Customized());
        assert(edit.Shapes().back().kind == TouchShape::Kind::Toggle);
        // The saved layout comes back in another controller.
        const auto saved = edit.SaveLayout();
        assert(saved.find("w-a=") != std::string::npos && saved.find("w-dpad=") != std::string::npos);
        assert(saved.find("w-y=") == std::string::npos && saved.find("abxy") == std::string::npos);
        assert(saved.find(' ') == std::string::npos && saved.find("t-") == std::string::npos);
        TouchGamepad again;
        again.LoadLayout(saved);
        again.SetSize(90);
        again.Layout(844, 390, 47, 0, 47, 21, 4.2f);
        assert(std::abs(Labelled(again, "A").x - Labelled(edit, "A").x) < 0.5f &&
               std::abs(Labelled(again, "A").w - Labelled(edit, "A").w) < 0.01f);
        assert(again.SaveLayout() == saved);
        // Upright, the usual layout: each orientation keeps its own.
        again.Layout(390, 844, 0, 47, 0, 34, 4.2f);
        NoOverlap(again);
        // The moved controls still play.
        again.Layout(844, 390, 47, 0, 47, 21, 4.2f);
        const auto new_a = Labelled(again, "A");
        assert(again.Begin(1, new_a.x, new_a.y) && again.State().buttons == kA);
        again.End(1);
        // Reset brings this orientation back.
        assert(edit.Begin(12, OfKind(edit, TouchShape::Kind::Toggle).x, OfKind(edit, TouchShape::Kind::Toggle).y, 50.0));
        assert(edit.End(12, 51.0) == TouchEvent::EditStarted && edit.Editing());
        const auto editing_shapes = edit.Shapes();
        const auto reset = *std::ranges::find_if(editing_shapes, [](const auto& s) {
            return s.role == TouchShape::Role::Tool && (s.label == "Réinitialiser" || s.label == "Reset");
        });
        assert(edit.Begin(13, reset.x, reset.y) && edit.End(13) == TouchEvent::None);
        assert(!edit.Customized() && edit.Size() == 100 && edit.Opacity() == 60);
        assert(std::abs(Labelled(edit, "A").x - face_a.x) < 0.01f);
        // Damaged text is skipped.
        TouchGamepad damaged;
        damaged.LoadLayout("w-dpad=1,2;x-abxy=1,2,100;w-nothing=1,2,100;w-lt=99999,1,100;w-rt=1,2,300;w-rb=100,200,150");
        assert(damaged.SaveLayout() == "w-rb=100,200,150");
        // A layout saved when A B X Y moved and hid together: each button
        // keeps the place and size it had in the block, then moves alone.
        TouchGamepad usual;
        usual.Layout(844, 390, 47, 0, 47, 21, 4.2f);
        TouchGamepad legacy;
        legacy.LoadLayout("w-abxy=5000,5000,150;t-abxy=3000,6000,100;hide=abxy");
        legacy.Layout(844, 390, 47, 0, 47, 21, 4.2f);
        // Hidden in game: the editor shows them.
        legacy.StartEditing();
        float centre_x = 0, centre_y = 0;
        for (const char* label : {"A", "B", "X", "Y"})
        {
            centre_x += Labelled(legacy, label).x / 4;
            centre_y += Labelled(legacy, label).y / 4;
            assert(std::abs(Labelled(legacy, label).w - Labelled(usual, label).w * 1.5f) < 0.01f);
        }
        const float area_x = 47 + (844 - 94) * 0.5f, area_y = (390 - 21) * 0.5f;
        assert(std::abs(centre_x - area_x) < 0.5f && std::abs(centre_y - area_y) < 0.5f);
        const float usual_gap = Labelled(usual, "A").y - Labelled(usual, "Y").y;
        assert(std::abs((Labelled(legacy, "A").y - Labelled(legacy, "Y").y) - usual_gap * 1.5f) < 0.5f);
        const auto converted = legacy.SaveLayout();
        assert(converted.find("w-abxy") == std::string::npos && converted.find("w-a=") != std::string::npos &&
               converted.find("w-y=") != std::string::npos && converted.find("t-abxy=3000,6000,100") != std::string::npos);
        assert(converted.ends_with("hide=y,x,b,a"));
        // Read back, the buttons stay where they were.
        TouchGamepad reread;
        reread.LoadLayout(converted);
        reread.Layout(844, 390, 47, 0, 47, 21, 4.2f);
        reread.StartEditing();
        for (const char* label : {"A", "B", "X", "Y"})
            assert(std::abs(Labelled(reread, label).x - Labelled(legacy, label).x) < 0.5f &&
                   std::abs(Labelled(reread, label).y - Labelled(legacy, label).y) < 0.5f && Labelled(reread, label).masked);

        // Before V2.0 View and Menu moved and grew together, as "menu": each
        // keeps its place and size in the pair, then is a part of its own.
        TouchGamepad pair;
        pair.LoadLayout("w-menu=4867,9179,111;hide=menu");
        pair.Layout(844, 390, 47, 0, 47, 21, 4.2f);
        pair.StartEditing();
        const auto view = Labelled(pair, "<"), menu = Labelled(pair, ">");
        assert(std::abs(view.w - Labelled(usual, "<").w * 1.11f) < 0.01f && view.masked && menu.masked);
        assert(std::abs((menu.x - view.x) - (Labelled(usual, ">").x - Labelled(usual, "<").x) * 1.11f) < 0.5f);
        const auto split = pair.SaveLayout();
        assert(split.find("w-menu") == std::string::npos && split.find("w-view=") != std::string::npos &&
               split.find("w-start=") != std::string::npos && split.ends_with("hide=view,start"));
        // Resizing View leaves Menu as it was.
        TouchGamepad alone;
        alone.LoadLayout(split + ";w-view=4000,9000,160");
        alone.Layout(844, 390, 47, 0, 47, 21, 4.2f);
        alone.StartEditing();
        assert(std::abs(Labelled(alone, "<").w - Labelled(usual, "<").w * 1.6f) < 0.01f);
        assert(std::abs(Labelled(alone, ">").w - menu.w) < 0.01f && std::abs(Labelled(alone, ">").x - menu.x) < 0.5f);
    }

    // Hiding a part: chosen in the editor, gone in game, kept in the saved layout.
    {
        TouchGamepad hide;
        hide.Layout(844, 390, 47, 0, 47, 21, 4.2f);
        const auto dpad = OfKind(hide, TouchShape::Kind::DPad);
        const auto press = [&](const char* french, const char* english, std::uint64_t finger) {
            const auto all = hide.Shapes();
            const auto found = std::ranges::find_if(all, [&](const auto& s) {
                return s.role != TouchShape::Role::Control && (s.label == french || s.label == english);
            });
            assert(found != all.end());
            assert(hide.Begin(finger, found->x, found->y));
            return hide.End(finger);
        };
        const auto offers = [&](const char* french, const char* english) {
            const auto all = hide.Shapes();
            return std::ranges::any_of(all, [&](const auto& s) {
                return s.role != TouchShape::Role::Control && (s.label == french || s.label == english);
            });
        };
        hide.StartEditing();
        // Nothing selected: the last row resets.
        assert(offers("Réinitialiser", "Reset") && !offers("Masquer", "Hide"));
        assert(hide.Begin(1, dpad.x, dpad.y));
        hide.End(1);
        assert(offers("Masquer", "Hide") && !offers("Réinitialiser", "Reset"));
        assert(press("Masquer", "Hide", 2) == TouchEvent::None);
        assert(OfKind(hide, TouchShape::Kind::DPad).masked && OfKind(hide, TouchShape::Kind::DPad).selected);
        assert(offers("Afficher", "Show"));
        assert(hide.Begin(3, 422, 330));
        hide.End(3);
        assert(press("Terminé", "Done", 4) == TouchEvent::EditFinished);
        // In game: no D-pad to see or touch.
        const auto playing = hide.Shapes();
        assert(std::ranges::none_of(playing, [](const auto& s) { return s.kind == TouchShape::Kind::DPad || s.masked; }));
        assert(!hide.Begin(5, dpad.x, dpad.y) && hide.State() == GamepadState {});
        assert(hide.Customized() && hide.SaveLayout() == "hide=dpad");
        // Read back with other changes; both orientations hide it.
        TouchGamepad copy;
        copy.LoadLayout("hide=dpad,rstick,nothing;w-lt=1000,1000,100");
        copy.Layout(390, 844, 0, 47, 0, 34, 4.2f);
        const auto upright = copy.Shapes();
        assert(std::ranges::none_of(upright, [](const auto& s) { return s.kind == TouchShape::Kind::DPad; }));
        assert(std::ranges::count_if(upright, [](const auto& s) { return s.kind == TouchShape::Kind::Stick; }) == 1);
        assert(copy.SaveLayout() == "w-lt=1000,1000,100;hide=dpad,rstick");
        // A alone hidden: X, B and Y stay, and a finger sliding from B
        // towards it does not press it.
        TouchGamepad no_a;
        no_a.LoadLayout("hide=a");
        no_a.Layout(844, 390, 47, 0, 47, 21, 4.2f);
        const auto in_game = no_a.Shapes();
        assert(std::ranges::none_of(in_game, [](const auto& s) { return s.label == "A"; }));
        for (const char* label : {"B", "X", "Y"})
            assert(std::ranges::count_if(in_game, [&](const auto& s) { return s.label == label; }) == 1);
        TouchGamepad full;
        full.Layout(844, 390, 47, 0, 47, 21, 4.2f);
        const auto hidden_a = Labelled(full, "A");
        const auto face_b = Labelled(no_a, "B");
        assert(no_a.Begin(1, face_b.x, face_b.y) && no_a.State().buttons == kB);
        no_a.Move(1, hidden_a.x, hidden_a.y);
        assert((no_a.State().buttons & kA) == 0);
        no_a.End(1);
        assert(no_a.SaveLayout() == "hide=a");
        // Shown again from the editor, or with Reset.
        hide.StartEditing();
        assert(OfKind(hide, TouchShape::Kind::DPad).masked);
        assert(press("Réinitialiser", "Reset", 6) == TouchEvent::None && !hide.Customized());
        assert(press("Terminé", "Done", 7) == TouchEvent::EditFinished);
        assert(std::ranges::any_of(hide.Shapes(), [](const auto& s) { return s.kind == TouchShape::Kind::DPad; }));
    }

    // Show/hide and « ABC » in the editor: moved and resized one by one,
    // their own opacity on the opacity row, never hidden.
    {
        TouchGamepad top;
        top.Layout(844, 390, 47, 0, 47, 21, 4.2f);
        const auto abc = Labelled(top, "ABC");
        const auto toggle = top.Shapes().back();
        top.StartEditing();
        // The editor's button labelled `french` (or `english`), the row-th of
        // them, the card's own small − and + left out.
        const auto press = [&](const char* french, const char* english, int row, std::uint64_t finger) {
            const auto all = top.Shapes();
            float largest = 0;
            for (const auto& s : all)
                if (s.role != TouchShape::Role::Control && (s.label == french || s.label == english))
                    largest = std::max(largest, s.w);
            int seen = 0;
            for (const auto& s : all)
                if (s.role != TouchShape::Role::Control && (s.label == french || s.label == english) &&
                    s.w > largest - 0.01f && seen++ == row)
                {
                    assert(top.Begin(finger, s.x, s.y));
                    return top.End(finger);
                }
            assert(false);
            return TouchEvent::None;
        };
        const auto offers = [&](const char* french, const char* english) {
            const auto all = top.Shapes();
            return std::ranges::any_of(all, [&](const auto& s) {
                return s.role != TouchShape::Role::Control && (s.label == french || s.label == english);
            });
        };
        // « ABC » dragged 200 points down: show/hide stays.
        assert(top.Begin(1, abc.x, abc.y));
        assert(Labelled(top, "ABC").selected && !OfKind(top, TouchShape::Kind::Toggle).selected);
        top.Move(1, abc.x, abc.y + 200);
        top.End(1);
        assert(std::abs(Labelled(top, "ABC").y - (abc.y + 200)) < 0.5f);
        assert(std::abs(OfKind(top, TouchShape::Kind::Toggle).y - toggle.y) < 0.01f);
        // Neither Hide nor Reset for it; its opacity goes down to 0 %.
        assert(!offers("Masquer", "Hide") && !offers("Réinitialiser", "Reset"));
        for (int i = 0; i < 8; ++i)
            assert(press("−", "−", 1, 10 + i) == TouchEvent::None);
        assert(top.KeyboardOpacity() == 0 && top.ToggleOpacity() == 60 && top.Opacity() == 60);
        assert(Labelled(top, "ABC").opacity == 30);
        assert(press("+", "+", 1, 20) == TouchEvent::None && top.KeyboardOpacity() == 5);
        // Show/hide: moved, and fainter, on its own.
        assert(top.Begin(2, toggle.x, toggle.y));
        top.Move(2, toggle.x - 150, toggle.y + 100);
        top.End(2);
        assert(press("−", "−", 1, 21) == TouchEvent::None && top.ToggleOpacity() == 40 && top.KeyboardOpacity() == 5);
        assert(press("Terminé", "Done", 0, 22) == TouchEvent::EditFinished && !top.Editing());
        const auto saved = top.SaveLayout();
        assert(saved.find("w-abc=") != std::string::npos && saved.find("w-toggle=") != std::string::npos);
        // In game, at their places and opacities; « ABC » still answers.
        const auto moved = Labelled(top, "ABC");
        assert(std::abs(moved.y - (abc.y + 200)) < 0.5f && moved.opacity == 5);
        assert(top.Shapes().back().kind == TouchShape::Kind::Toggle && top.Shapes().back().opacity == 40);
        assert(top.Begin(3, moved.x, moved.y, 50.0) && top.End(3, 50.1) == TouchEvent::Keyboard);
        // Read back elsewhere; "hide=" never hides them.
        TouchGamepad again;
        again.LoadLayout(saved + ";hide=toggle,abc,lt");
        again.Layout(844, 390, 47, 0, 47, 21, 4.2f);
        assert(std::abs(Labelled(again, "ABC").y - moved.y) < 0.5f);
        assert(again.Shapes().back().kind == TouchShape::Kind::Toggle);
        assert(std::ranges::none_of(again.Shapes(), [](const auto& s) { return s.label == "LT"; }));
        assert(again.SaveLayout().ends_with("hide=lt"));
        // Reset brings them back, at 60 %.
        top.StartEditing();
        assert(press("Réinitialiser", "Reset", 0, 30) == TouchEvent::None);
        assert(top.ToggleOpacity() == 60 && top.KeyboardOpacity() == 60 && !top.Customized());
        assert(std::abs(Labelled(top, "ABC").y - abc.y) < 0.01f);
    }

    // A controller in hand and the screen together.
    GamepadState held;
    held.buttons = kA;
    held.left_trigger = 40;
    held.left_x = 1000;
    held.right_x = -30000;
    GamepadState touch;
    touch.buttons = kB;
    touch.left_trigger = 255;
    touch.left_x = 20000;
    touch.left_y = -100;
    touch.right_x = 10;
    const auto merged = MergeGamepads(held, touch);
    assert(merged.buttons == (kA | kB) && merged.left_trigger == 255);
    assert(merged.left_x == 20000 && merged.left_y == -100);
    assert(merged.right_x == -30000);

    std::puts("Touch controller layout, sizes, fingers, sticks, D-pad, show/hide and editor: passed");
    return 0;
}
