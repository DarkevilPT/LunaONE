// SPDX-License-Identifier: GPL-3.0-only
#include "ui/game_keyboard.hpp"

#include "core/i18n.hpp"

#include <cmath>
#include <utility>

namespace lunanx::ui
{
namespace
{
using namespace std::chrono_literals;

// A stick pushed past half way counts as the D-pad.
constexpr int kStickDirection = 16000;
// The triggers, as buttons of their own beside the controller's.
constexpr std::uint32_t kLeftTrigger = 1u << 16, kRightTrigger = 1u << 17;
constexpr std::uint32_t kShoulders = input::kLeftShoulder | input::kRightShoulder | kLeftTrigger | kRightTrigger;
constexpr std::uint32_t kMenus = input::kBack | input::kStart;

std::uint32_t Buttons(const input::GamepadState& pad)
{
    std::uint32_t bits = pad.buttons;
    if (pad.left_y > kStickDirection) bits |= input::kDpadUp;
    if (pad.left_y < -kStickDirection) bits |= input::kDpadDown;
    if (pad.left_x < -kStickDirection) bits |= input::kDpadLeft;
    if (pad.left_x > kStickDirection) bits |= input::kDpadRight;
    if (pad.left_trigger >= 128) bits |= kLeftTrigger;
    if (pad.right_trigger >= 128) bits |= kRightTrigger;
    return bits;
}

bool Released(const input::GamepadState& pad)
{
    return (Buttons(pad) & ~(kLeftTrigger | kRightTrigger)) == 0 && pad.left_trigger < 32 && pad.right_trigger < 32;
}

bool Continuation(char byte) { return (static_cast<unsigned char>(byte) & 0xc0) == 0x80; }

// The space kept between the keyboard and the edges of the view.
float Edge(float unit, float height) { return std::min(unit * 0.4f, height * 0.02f); }

// The place of a keyboard laid out as `layout` with its corner at (left, top).
KeyboardPlace PlaceAt(const GameKeyboardLayout& layout, float width, float height, float left, float top)
{
    const float edge = Edge(layout.unit, height);
    const float room_x = width - layout.width - 2 * edge, room_y = height - layout.height - 2 * edge;
    KeyboardPlace place;
    place.x = room_x > 0 ? std::clamp((left - edge) / room_x, 0.0f, 1.0f) : 0.5f;
    place.y = room_y > 0 ? std::clamp((top - edge) / room_y, 0.0f, 1.0f) : 1.0f;
    return place;
}

// The nearest of a setting's choices.
template <class Steps> int Nearest(const Steps& steps, int value)
{
    int best = steps.back();
    for (const int step : steps)
        if (std::abs(step - value) < std::abs(best - value)) best = step;
    return best;
}
} // namespace

std::vector<std::string> SplitCharacters(const std::string& text)
{
    std::vector<std::string> characters;
    for (const char byte : text)
    {
        if (Continuation(byte) && !characters.empty()) characters.back() += byte;
        else characters.emplace_back(1, byte);
    }
    return characters;
}

GameKeyboardLayout LayoutGameKeyboard(const std::vector<std::vector<VirtualKey>>& rows, float width, float height,
                                      float max_unit, float scale, KeyboardPlace place)
{
    GameKeyboardLayout layout;
    if (rows.empty() || width <= 0 || height <= 0) return layout;
    int widest = 0;
    for (const auto& row : rows)
    {
        int units = 0;
        for (const auto& key : row) units += key.span;
        widest = std::max(widest, units);
    }
    // In key units: a margin, the typed text, the rows of keys, the hint (two lines).
    const float key_height = 0.86f, gap = 0.12f, field = 0.8f, hint = 0.85f, margin = 0.3f;
    const float units_high = margin + field + gap * 2 + rows.size() * (key_height + gap) + hint + margin;
    const float units_wide = widest + 2 * margin;
    // At most 62 % of the height, so the game still shows above it.
    const float unit =
        std::min({width * 0.96f / units_wide, height * 0.62f / units_high, max_unit}) * std::clamp(scale, 0.4f, 1.0f);
    layout.unit = unit;
    layout.width = units_wide * unit;
    layout.height = units_high * unit;
    // Anywhere on the screen, whole: at the bottom, centred, until moved.
    const float edge = Edge(unit, height);
    const float room_x = width - layout.width - 2 * edge, room_y = height - layout.height - 2 * edge;
    layout.left = room_x > 0 ? edge + room_x * std::clamp(place.x, 0.0f, 1.0f) : (width - layout.width) / 2;
    layout.top = room_y > 0 ? edge + room_y * std::clamp(place.y, 0.0f, 1.0f) : height - layout.height - edge;
    layout.field_top = layout.top + margin * unit;
    layout.field_height = field * unit;
    // − , the size icon and + ; the line of text ; − , the opacity icon and +.
    const float button = 0.9f * unit, icon = 0.7f * unit, space = gap * unit;
    layout.size_less = {layout.left + margin * unit, layout.field_top, button, layout.field_height};
    layout.size_icon_x = layout.size_less.x + button + space + icon / 2;
    layout.size_more = {layout.size_less.x + button + 2 * space + icon, layout.field_top, button, layout.field_height};
    layout.fade_more = {layout.left + layout.width - margin * unit - button, layout.field_top, button,
                        layout.field_height};
    layout.fade_icon_x = layout.fade_more.x - space - icon / 2;
    layout.fade_less = {layout.fade_more.x - 2 * space - icon - button, layout.field_top, button, layout.field_height};
    layout.field_left = layout.size_more.x + button + space;
    layout.field_width = layout.fade_less.x - space - layout.field_left;
    float y = layout.field_top + (field + gap * 2) * unit;
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        int units = 0;
        for (const auto& key : rows[r]) units += key.span;
        float x = layout.left + (layout.width - units * unit) / 2;
        for (std::size_t c = 0; c < rows[r].size(); ++c)
        {
            const float span = static_cast<float>(rows[r][c].span);
            layout.keys.push_back({x + gap * unit / 2, y, span * unit - gap * unit, key_height * unit, r, c});
            x += span * unit;
        }
        y += (key_height + gap) * unit;
    }
    layout.hint_y = y + hint * unit / 2;
    return layout;
}

void GameKeyboard::Show()
{
    keys_ = std::make_unique<VirtualKeyboard>(language_, true);
    text_.clear();
    armed_ = 0;
    touches_.clear();
    holding_ = 0;
    shown_ = Shown::Nothing;
    ++revision_;
}

void GameKeyboard::Close()
{
    if (!keys_) return;
    keys_.reset();
    text_.clear();
    touches_.clear();
    holding_ = 0;
    latched_ = true;
    ++revision_;
}

void GameKeyboard::Toggle()
{
    if (keys_) Close();
    else Show();
    // Whatever the controller holds then waits to be let go.
    latched_ = true;
}

void GameKeyboard::SetLook(const KeyboardLook& look)
{
    size_ = Nearest(kKeyboardSizes, look.size);
    opacity_ = Nearest(kKeyboardOpacities, look.opacity);
    place_.x = static_cast<float>(std::clamp(look.x, 0, 100)) / 100;
    place_.y = static_cast<float>(std::clamp(look.y, 0, 100)) / 100;
    ++revision_;
}

KeyboardLook GameKeyboard::Look() const
{
    return {size_, opacity_, static_cast<int>(std::lround(place_.x * 100)), static_cast<int>(std::lround(place_.y * 100))};
}

void GameKeyboard::Step(bool size, bool more, Clock::time_point now)
{
    // Steps of 10 %, as the settings' choices: size 40 to 100 %, opacity 20 to 100 %.
    int& value = size ? size_ : opacity_;
    value = std::clamp(value + (more ? 10 : -10), size ? kKeyboardSizes.front() : kKeyboardOpacities.front(), 100);
    look_changed_ = true;
    shown_ = size ? Shown::Size : Shown::Opacity;
    shown_until_ = now + 1500ms;
    ++revision_;
}

void GameKeyboard::Type(const std::string& key, bool shift, std::vector<TypedKey>& typed)
{
    typed.push_back({key, shift});
    if (key == "Backspace") VirtualKeyboard::Backspace(text_);
    else if (key != "Enter") text_ += key;
    ++revision_;
}

// The focused key: a character, space and delete go to the game; shift, the
// symbols and the alphabet change the keyboard; OK sends Enter and closes it.
void GameKeyboard::Press(std::vector<TypedKey>& typed)
{
    const auto& key = keys_->Rows()[keys_->Row()][keys_->Column()];
    switch (key.kind)
    {
    case KeyKind::Character:
    {
        std::string ignored;
        const auto label = key.label;
        const bool shift = keys_->Shifted();
        keys_->Press(ignored);
        Type(label, shift, typed);
        return;
    }
    case KeyKind::Space: Type(" ", false, typed); return;
    case KeyKind::Backspace: Type("Backspace", false, typed); return;
    case KeyKind::Submit:
        Type("Enter", false, typed);
        Close();
        return;
    case KeyKind::Shift:
    case KeyKind::Layout:
    case KeyKind::Symbols:
    {
        std::string ignored;
        keys_->Press(ignored);
        ++revision_;
        return;
    }
    }
}

bool GameKeyboard::Update(const input::GamepadState& pad, Clock::time_point now, std::vector<TypedKey>& typed)
{
    // View + Menu: shown or hidden once both are let go, if held less than
    // kLeaveHold (longer, the game is left). Nothing reaches the game meanwhile.
    if (VirtualKeyboardChord(pad) && !chord_held_)
    {
        chord_held_ = true;
        chord_since_ = now;
    }
    if (chord_held_)
    {
        if (pad.buttons & kMenus)
        {
            previous_ = Buttons(pad);
            armed_ = 0;
            return true;
        }
        chord_held_ = false;
        if (now - chord_since_ < kLeaveHold)
        {
            if (keys_) Close();
            else Show();
        }
        latched_ = true;
    }
    if (latched_)
    {
        if (!Released(pad))
        {
            previous_ = Buttons(pad);
            armed_ = 0;
            return true;
        }
        latched_ = false;
    }
    if (!keys_) return false;

    const std::uint32_t buttons = Buttons(pad);
    const std::uint32_t pressed = buttons & ~previous_;
    const std::uint32_t released = previous_ & ~buttons;
    previous_ = buttons;

    // LB, RB, LT, RT, View and Menu act when let go, if pressed alone and
    // nothing joined them: View + Menu, which closes the keyboard, is not
    // also View or Menu.
    constexpr std::uint32_t armable = kShoulders | kMenus;
    if (pressed & ~armable) armed_ = 0;
    if (pressed & armable)
    {
        const std::uint32_t button = pressed & armable;
        const bool alone = buttons == button && (button & (button - 1)) == 0;
        armed_ = alone ? button : 0;
    }
    if (released & armed_)
    {
        const std::uint32_t which = std::exchange(armed_, 0u);
        if (which == input::kStart)
        {
            Type("Enter", false, typed);
            Close();
        }
        else if (which == input::kBack) Close();
        else if (which == input::kLeftShoulder) Step(false, false, now);
        else if (which == input::kRightShoulder) Step(false, true, now);
        else if (which == kLeftTrigger) Step(true, false, now);
        else Step(true, true, now);
        return true;
    }

    const std::pair<std::uint32_t, std::pair<int, int>> moves[] = {{input::kDpadUp, {0, -1}},
                                                                    {input::kDpadDown, {0, 1}},
                                                                    {input::kDpadLeft, {-1, 0}},
                                                                    {input::kDpadRight, {1, 0}}};
    for (const auto& [bit, step] : moves)
    {
        if (pressed & bit)
        {
            repeat_bit_ = bit;
            repeat_at_ = now + 420ms;
        }
        else if (!((buttons & bit) && repeat_bit_ == bit && now >= repeat_at_))
        {
            continue;
        }
        else
        {
            repeat_at_ = now + 110ms;
        }
        keys_->Move(step.first, step.second);
        ++revision_;
    }
    if (pressed & input::kA) Press(typed);
    else if (pressed & input::kB) Type("Backspace", false, typed);
    else if (pressed & input::kX) Type(" ", false, typed);
    else if (pressed & input::kY)
    {
        keys_->ToggleShift();
        ++revision_;
    }
    else if (pressed & input::kLeftThumb)
    {
        keys_->ToggleSymbols();
        ++revision_;
    }
    return true;
}

GameKeyboardLayout GameKeyboard::Layout(float width, float height, float max_unit) const
{
    return LayoutGameKeyboard(keys_->Rows(), width, height, max_unit, static_cast<float>(size_) / 100, place_);
}

bool GameKeyboard::TouchDown(std::uint64_t finger, float x, float y, float width, float height, float max_unit,
                             Clock::time_point now, std::vector<TypedKey>& typed)
{
    if (!keys_) return false;
    const auto layout = Layout(width, height, max_unit);
    if (x < layout.left || x > layout.left + layout.width || y < layout.top || y > layout.top + layout.height)
        return false;
    TouchCancel(finger);
    if (layout.size_less.Contains(x, y)) Step(true, false, now);
    else if (layout.size_more.Contains(x, y)) Step(true, true, now);
    else if (layout.fade_less.Contains(x, y)) Step(false, false, now);
    else if (layout.fade_more.Contains(x, y)) Step(false, true, now);
    else
    {
        // The keys share the gaps between them: a finger there types the nearest.
        const float half_gap = layout.unit * 0.06f;
        const GameKeyboardLayout::Key* nearest = nullptr;
        float nearest_distance = 0;
        for (const auto& key : layout.keys)
        {
            if (x < key.x - half_gap || x > key.x + key.width + half_gap || y < key.y - half_gap ||
                y > key.y + key.height + half_gap)
                continue;
            const float distance = std::hypot(x - (key.x + key.width / 2), y - (key.y + key.height / 2));
            if (!nearest || distance < nearest_distance)
            {
                nearest = &key;
                nearest_distance = distance;
            }
        }
        if (nearest)
        {
            keys_->Focus(nearest->row, nearest->column);
            Press(typed);
            return true;
        }
        // Elsewhere: held still, it picks the keyboard up.
        Touch touch;
        touch.finger = finger;
        touch.x = x;
        touch.y = y;
        touch.left = layout.left;
        touch.top = layout.top;
        // Half a full-size key, whatever the keyboard's size.
        touch.slop = 0.5f * layout.unit / std::clamp(static_cast<float>(size_) / 100, 0.4f, 1.0f);
        touch.down_at = now;
        touches_.push_back(touch);
    }
    return true;
}

void GameKeyboard::TouchMove(std::uint64_t finger, float x, float y, float width, float height, float max_unit)
{
    for (auto& touch : touches_)
    {
        if (touch.finger != finger) continue;
        if (touch.moving && keys_)
        {
            place_ = PlaceAt(Layout(width, height, max_unit), width, height, touch.left + x - touch.x,
                             touch.top + y - touch.y);
            ++revision_;
        }
        else if (std::hypot(x - touch.x, y - touch.y) > touch.slop)
        {
            touch.slid = true;
        }
        return;
    }
}

void GameKeyboard::TouchUp(std::uint64_t finger, float x, float y, float width, float height, float max_unit)
{
    TouchMove(finger, x, y, width, height, max_unit);
    const auto it = std::find_if(touches_.begin(), touches_.end(),
                                 [finger](const Touch& touch) { return touch.finger == finger; });
    if (it == touches_.end()) return;
    if (it->moving) look_changed_ = true;
    touches_.erase(it);
    if (touches_.empty() && holding_ > 0) holding_ = 0;
    ++revision_;
}

void GameKeyboard::TouchCancel(std::uint64_t finger)
{
    const auto before = touches_.size();
    touches_.erase(std::remove_if(touches_.begin(), touches_.end(),
                                  [finger](const Touch& touch) { return touch.finger == finger; }),
                   touches_.end());
    if (touches_.size() != before)
    {
        if (touches_.empty()) holding_ = 0;
        ++revision_;
    }
}

void GameKeyboard::Hold(Clock::time_point now)
{
    if (shown_ != Shown::Nothing && now >= shown_until_)
    {
        shown_ = Shown::Nothing;
        ++revision_;
    }
    const float before = holding_;
    holding_ = 0;
    if (!Moving())
    {
        for (auto& touch : touches_)
        {
            if (touch.slid || now - touch.down_at < kHoldShown) continue;
            if (now - touch.down_at < kHoldToMove)
            {
                const std::chrono::duration<float> held = now - touch.down_at - kHoldShown,
                                                   needed = kHoldToMove - kHoldShown;
                holding_ = std::max(holding_, std::clamp(held / needed, 0.01f, 1.0f));
                continue;
            }
            touch.moving = true;
            // One finger moves it.
            for (auto& other : touches_)
                if (&other != &touch) other.slid = true;
            holding_ = 0;
            ++revision_;
            break;
        }
    }
    if (holding_ != before) ++revision_;
}

bool GameKeyboard::Moving() const
{
    return std::any_of(touches_.begin(), touches_.end(), [](const Touch& touch) { return touch.moving; });
}

GameKeyboardView GameKeyboard::View(input::ControllerFamily family, bool swap_ab, bool swap_xy) const
{
    GameKeyboardView view;
    if (!keys_) return view;
    view.rows = keys_->Rows();
    view.row = keys_->Row();
    view.column = keys_->Column();
    view.shifted = keys_->Shifted();
    view.text = text_;
    view.place = place_;
    view.scale = static_cast<float>(size_) / 100;
    view.opacity = static_cast<float>(opacity_) / 100;
    view.holding = holding_;
    view.moving = Moving();
    using input::PadButton;
    const auto name = [family](PadButton button) { return input::PadButtonName(family, button); };
    if (view.moving)
        view.hint = Tr("Glisse pour déplacer le clavier");
    else if (view.holding > 0)
        view.hint = Tr("Maintiens pour déplacer le clavier");
    else if (shown_ == Shown::Size)
        view.hint = Tr("Taille du clavier") + "  " + std::to_string(size_) + " %";
    else if (shown_ == Shown::Opacity)
        view.hint = Tr("Opacité du clavier") + "  " + std::to_string(opacity_) + " %";
    else
        view.hint = name(swap_ab ? PadButton::B : PadButton::A) + "  " + Tr("Saisir") + "    " +
                    name(swap_ab ? PadButton::A : PadButton::B) + "  " + Tr("Effacer") + "    " +
                    name(swap_xy ? PadButton::Y : PadButton::X) + "  " + Tr("Espace") + "    " +
                    name(swap_xy ? PadButton::X : PadButton::Y) + "  " + Tr("Maj") + "    " +
                    name(PadButton::LeftStick) + "  @#&\n" + name(PadButton::Menu) + "  " + Tr("Valider") + "    " +
                    name(PadButton::View) + "  " + Tr("Fermer") + "    " + name(PadButton::LeftShoulder) + " / " +
                    name(PadButton::RightShoulder) + "  " + Tr("Opacité") + "    " + name(PadButton::LeftTrigger) +
                    " / " + name(PadButton::RightTrigger) + "  " + Tr("Taille");
    return view;
}
} // namespace lunanx::ui
