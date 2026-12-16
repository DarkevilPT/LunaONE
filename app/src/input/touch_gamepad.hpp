// SPDX-License-Identifier: GPL-3.0-only
// The on-screen controller of the iPhone, iPad and Android phone and tablet
// players, laid out as an Xbox controller: two sticks, a D-pad, A B X Y, the
// shoulders and triggers, the stick buttons, View and Menu, plus a small
// button that shows or hides it. Held down, that button opens the editor,
// where each control can be moved and resized.
// The layout, the fingers and the editor are handled here once; each player
// draws the shapes it returns and forwards its touches.
#pragma once

#include "input/luna_input_encoder.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace lunanx::input
{
// Buttons, triggers and sticks of two sources together: the controller in
// hand and the on-screen one. Each stick follows the source pushing it further.
GamepadState MergeGamepads(const GamepadState& a, const GamepadState& b);

// Sizes of the whole controller, in percent, as the settings offer them.
inline constexpr std::array<int, 11> kTouchSizes {20, 30, 40, 50, 60, 70, 80, 90, 100, 120, 140};
// Its opacities, in percent: from barely visible to solid.
inline constexpr std::array<int, 7> kTouchOpacities {5, 10, 20, 40, 60, 80, 100};
// Opacities of the show/hide and « ABC » buttons, in percent. At 0 % they
// are out of sight but still answer a finger.
inline constexpr std::array<int, 8> kTouchButtonOpacities {0, 5, 10, 20, 40, 60, 80, 100};

struct TouchShape
{
    // Circle: a round button, radius `w`. Pill: a shoulder or trigger, `w` by
    // `h`. DPad: a cross whose arms reach `w` from the centre and are `h`
    // wide. Stick: a base of radius `w` and a knob of radius `h` at `knob_x`,
    // `knob_y`. Toggle: the show/hide button, radius `w`, drawn as a small
    // controller. Text: the label alone, centred, at most `w` wide, in a font
    // `h` high. Editor only: Panel, a card `w` by `h` filled with `color`
    // (a veil or a divider without `corner`); Slider, a track `w` long that a
    // finger slides along (`h` high to the touch), filled up to `value`;
    // Icon, the small drawing `icon`, radius `w`.
    enum class Kind { Circle, Pill, DPad, Stick, Toggle, Text, Panel, Slider, Icon } kind = Kind::Circle;
    float x = 0, y = 0, w = 0, h = 0;
    // The text on the button. "<" and ">" are View and Menu, drawn as the
    // Xbox symbols: two overlapping squares and three lines.
    std::string label;
    bool pressed = false;
    float knob_x = 0, knob_y = 0;
    // D-pad directions held: kDpadUp, kDpadDown, kDpadLeft, kDpadRight.
    std::uint16_t dpad = 0;
    // Editor: the control being moved or resized is outlined.
    bool selected = false;
    // Editor: a part hidden in game, drawn faintly so that it can be shown again.
    bool masked = false;
    // Editor: its own buttons and text are drawn fully opaque, whatever the
    // opacity setting; Primary (Done) stands out in colour.
    enum class Role { Control, Tool, Primary } role = Role::Control;
    // The show/hide and « ABC » buttons: their own opacity, in percent, which
    // replaces the controller's (never below 30 % in the editor). -1 for the
    // other shapes.
    int opacity = -1;
    // Editor: the colour of a Text or a Panel (0xAARRGGBB), a Panel's
    // outline (none when 0; purple when `selected`: the card being moved)
    // and rounded corners, how full a Slider is (0 to 1), what an Icon shows.
    std::uint32_t color = 0xffffffffu;
    std::uint32_t edge_color = 0;
    float corner = 0;
    float value = 0;
    enum class Icon { None, Controller, Size, Opacity } icon = Icon::None;
    // Editor: how solid the card's parts are (its opacity, 0.2 to 1); its
    // text and purple stay more readable, as on the purple keyboard.
    float fade = 1.0f;
};

// What a lifted finger did. Keyboard: « ABC » was tapped, so the player opens
// or closes the on-screen keyboard.
enum class TouchEvent { None, Toggled, EditStarted, EditFinished, Keyboard };

class TouchGamepad
{
  public:
    // How long show/hide is held to open the editor.
    static constexpr double kHoldSeconds = 0.6;
    // The editor's card, held still on its background: a bar fills from
    // kCardHoldShown, and at kCardHoldToMove it follows the finger.
    static constexpr double kCardHoldShown = 0.6, kCardHoldToMove = 3.0;

    // The view size and its safe area, in the units of the touches. `max_unit`
    // caps the size of the controls (a hundredth of their band's height), so
    // they stay thumb-sized on a tablet: about 4.2 points on an iPhone, 3.3 on
    // an iPad.
    void Layout(float width, float height, float safe_left, float safe_top, float safe_right, float safe_bottom,
                float max_unit);
    // The size setting, one of kTouchSizes. Above 100 %, the controls grow
    // only as far as the screen leaves room.
    void SetSize(int percent);
    int Size() const { return size_; }
    // The opacity setting, one of kTouchOpacities, which the players draw
    // the controls with. The editor changes it too.
    void SetOpacity(int percent);
    int Opacity() const { return opacity_; }
    // The places and sizes chosen in the editor, for the screen held upright
    // and on its side, as SaveLayout wrote them. Unknown parts are skipped.
    void LoadLayout(const std::string& text);
    // Letters, digits and = , ; - only: no spaces. Empty without changes.
    std::string SaveLayout() const;
    bool Customized() const;

    // A finger touches the screen at `now` seconds (any clock, the same for
    // every call). True when it landed on a control, which then follows it
    // until it lifts: other touches go to the views below. In the editor,
    // every touch is the editor's.
    bool Begin(std::uint64_t finger, float x, float y, double now = 0);
    void Move(std::uint64_t finger, float x, float y);
    // The finger lifts. A tap on show/hide toggles Visible(), a tap on « ABC »
    // returns Keyboard; either held for kHoldSeconds opens the editor. Done
    // closes the editor, after which Size(), Opacity(), ToggleOpacity(),
    // KeyboardOpacity() and SaveLayout() hold what to keep.
    TouchEvent End(std::uint64_t finger, double now = 0);
    // Called every frame (at least while a finger is down or the editor is
    // open), so that the editor opens while show/hide or « ABC » is still
    // held (true when it opened), and that the editor's card, held long
    // enough, can be moved.
    bool Hold(double now);
    // The editor shows something that changes with time alone: the card's
    // bar filling under a finger, or a value about to give way to the card's
    // caption. Players then redraw after each Hold.
    bool Animating() const { return editing_ && (card_hold_.active || card_hint_ != 0); }
    // The system took this finger: it lets go without pressing show/hide.
    void Drop(std::uint64_t finger);
    // Every finger lifts at once.
    void Cancel();

    // Whether a point lies on a control, without touching it. Everywhere in
    // the editor.
    bool Hits(float x, float y) const;

    bool Visible() const { return visible_; }
    // The « ABC » button beside show/hide, which opens and closes the
    // on-screen keyboard during a game (TouchEvent::Keyboard). Shown unless
    // the keyboard or the button is turned off in the settings.
    void SetKeyboardButton(bool shown);
    // The opacities of show/hide and « ABC », each one of
    // kTouchButtonOpacities. The editor changes them too.
    void SetButtonOpacities(int toggle, int keyboard);
    int ToggleOpacity() const { return toggle_opacity_; }
    int KeyboardOpacity() const { return keyboard_opacity_; }
    // Hiding the controller lets go of everything it held.
    void SetVisible(bool visible);

    bool Editing() const { return editing_; }
    void StartEditing();

    // Nothing is held while the editor is open.
    GamepadState State() const;
    // The shapes to draw, the show/hide button last. Only that button while
    // the controller is hidden. In the editor: every control, then the
    // editor's text and buttons.
    std::vector<TouchShape> Shapes() const;
    float Unit() const { return unit_; }

  private:
    enum class Control { None, Button, Trigger, DPad, Face, Stick, Toggle, Tool, Keyboard };
    enum Tool
    {
        kSmaller = 1, kLarger, kFainter, kStronger, kHide, kReset, kDone, kSizeTrack, kOpacityTrack,
        // The card's own size and opacity.
        kCardSmaller, kCardLarger, kCardFainter, kCardStronger
    };
    struct Item
    {
        Control control = Control::None;
        TouchShape shape;
        // Button: its bit. Tool: what it does.
        std::uint16_t button = 0;
        // Trigger: 1 left, 2 right. Stick: 1 left, 2 right.
        int side = 0;
        // The part of the controller it moves with in the editor, or -1.
        int group = -1;
    };
    struct Finger
    {
        std::size_t item = 0;
        // The face button under the finger, which can slide from one to the next.
        std::size_t face = 0;
        bool on_face = false;
        float x = 0, y = 0;
        // Where the finger landed: the left stick's centre follows it.
        float origin_x = 0, origin_y = 0;
        // When it landed, and whether it left show/hide since.
        double since = 0;
        bool strayed = false;
    };
    // Where a part of the controller sits, as a share of the safe area, and
    // its size relative to the others.
    struct Placement
    {
        int x = 5000, y = 5000; // ten-thousandths
        int scale = 100;        // percent
    };

    // Places every item from the stored size, places and editor state.
    void Arrange();
    // The control a touch at (x, y) lands on, or items_.size().
    std::size_t Find(float x, float y) const;
    void Track(Finger& finger, float x, float y);
    // The stick under a finger: how far it is pushed, at most 1 long, with y
    // growing downwards; then the value sent to the game.
    void StickVector(const Item& item, const Finger& finger, float& dx, float& dy) const;
    static void StickOutput(const Item& item, float& dx, float& dy);
    std::size_t NearestFace(float x, float y, std::size_t fallback) const;
    // Show/hide or « ABC »: a tap does something, a long press opens the editor.
    bool Holdable(const Item& item) const;

    // Editor.
    bool Wide() const;
    std::string Key(int group) const;
    // A part's centre, now.
    void Anchor(int group, float& x, float& y) const;
    Placement PlacementOf(int group) const;
    // A point on screen as a placement: its share of the safe area.
    Placement PlacementAt(float x, float y, int scale) const;
    void Place(int group, float x, float y, int scale);
    void Act(int tool);
    // A finger on the Size or Opacity track, `fraction` along it: the step there.
    void Slide(int track, float fraction);
    void EditMove(std::uint64_t finger, float x, float y);

    std::vector<Item> items_;
    std::map<std::uint64_t, Finger> fingers_;
    float unit_ = 4;
    bool visible_ = true;
    bool keyboard_button_ = true;
    int toggle_opacity_ = 60;
    int keyboard_opacity_ = 60;

    // The last Layout call.
    float width_ = 0, height_ = 0, safe_left_ = 0, safe_top_ = 0, safe_right_ = 0, safe_bottom_ = 0, max_unit_ = 0;
    bool laid_out_ = false;
    int size_ = 100;
    int opacity_ = 60;
    // "w-dpad" (screen on its side) or "t-dpad" (upright) → placement.
    std::map<std::string, Placement> custom_;
    // Parts hidden in game, in both orientations, by their index.
    std::array<bool, 17> hidden_ {};
    // "w-card" or "t-card" → where the editor's card was moved: its centre,
    // as a share of the safe area. Saved with the layout, but not a change
    // of the controls (Customized ignores it).
    std::map<std::string, Placement> card_;
    // The card, as last arranged, and the finger held on it.
    struct CardBox
    {
        float left = 0, top = 0, width = 0, height = 0;
        std::size_t item = 0;
    } card_box_;
    struct CardHold
    {
        std::uint64_t finger = 0;
        bool active = false, moving = false;
        double since = 0;
        float start_x = 0, start_y = 0, centre_x = 0, centre_y = 0;
    } card_hold_;
    // How close the held card is to moving, 0 to 1.
    float card_progress_ = 0;
    // The card's size (50 to 100 %) and opacity (20 to 100 %), saved with
    // the layout. Just changed: its caption shows the value (1 size,
    // 2 opacity) for a moment.
    int card_size_ = 100, card_opacity_ = 100;
    int card_hint_ = 0;
    double card_hint_since_ = 0, last_now_ = 0;

    bool editing_ = false;
    int selected_ = -1;
    // The finger moving the selected part, and a second one resizing it.
    struct Drag
    {
        std::uint64_t finger = 0;
        bool active = false;
        float start_x = 0, start_y = 0, x = 0, y = 0, anchor_x = 0, anchor_y = 0;
    } drag_;
    struct Pinch
    {
        std::uint64_t finger = 0;
        bool active = false;
        float x = 0, y = 0, distance = 0;
        int scale = 100;
    } pinch_;
    // Fingers on the editor's buttons → the button, and where they are.
    struct ToolFinger
    {
        int tool = 0;
        float x = 0, y = 0;
        // A track: where it was when the finger landed.
        float track_left = 0, track_width = 0;
    };
    std::map<std::uint64_t, ToolFinger> tool_fingers_;
};
} // namespace lunanx::input
