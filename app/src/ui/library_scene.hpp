// SPDX-License-Identifier: GPL-3.0-only
// The Google TV library (app/android/.../LibraryScreen.java) for the Windows
// and Linux clients: layout, focus, panels, on-screen keyboard and the Luna
// jobs behind them, written once. A platform draws the paints it returns and
// forwards the mouse, keyboard and controller. The Mac client draws the same
// screen with AppKit (app/apple/macos_catalog.mm).
#pragma once

#include "core/playback_preferences.hpp"
#include "core/update_check.hpp"
#include "input/controller_labels.hpp"
#include "input/luna_input_encoder.hpp"
#include "luna/luna_client.hpp"
#include "ui/game_keyboard.hpp"
#include "ui/virtual_keyboard.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace lunanx::ui
{
enum class Font { Regular, Bold, Mono };
enum class Align { Left, Center, Right };

struct Box
{
    float x = 0, y = 0, w = 0, h = 0;
    bool Contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};

struct Point
{
    float x, y;
};

// One drawing operation, in window pixels, painted in order.
struct Paint
{
    // Shade: LibraryScreen's vertical gradient over the backdrop. Backdrop: the
    // sign-in screen's violet, deepening to night blue (#3a1f9a, #1b1150 at
    // 55 %, #0c0820) from the top left, with two soft glows: #7c4dff at 44 %
    // around (82 %, 18 %), radius 45 % of the width, and #b06bff at 25 %
    // around (8 %, 92 %), radius 40 %. Path: `points` joined by straight
    // lines, filled with `color` when closed, its edge `stroke` wide in
    // `stroke_color` (the on-screen keyboard's icons). Space: the starfield
    // over the whole drawing, shown only inside `box`: deep violet-black
    // #0b0716 with ninety small white stars, nothing else. A platform without
    // it shows the plain colour painted first.
    enum class Kind { Rect, Text, Image, Icon, Shade, Backdrop, Path, Space } kind = Kind::Rect;
    Box box;
    // Rect fill, text colour or icon stroke, as 0xAARRGGBB.
    std::uint32_t color = 0;
    // Rect and image corner radius.
    float radius = 0;
    float stroke = 0;
    std::uint32_t stroke_color = 0;
    // Text, image address ("lunaone:logo" for the application icon) or icon name.
    std::string text;
    float size = 0;
    Font font = Font::Regular;
    Align align = Align::Left;
    // Text: wrap within the width; otherwise one line ending with an ellipsis.
    bool wrap = false;
    // Text: centred vertically in the box.
    bool middle = true;
    float opacity = 1;
    // Image: whole picture inside the box instead of filling it.
    bool fit = false;
    // Path: its corners, and whether the last one joins the first.
    std::vector<Point> points;
    bool closed = true;
};

// LibraryScreen.Icon in a 24 × 24 grid, as polylines stroked 1.85 wide.
std::vector<std::vector<Point>> IconStrokes(const std::string& name);

enum class Move { Left, Right, Up, Down, Activate, Back, Menu, Search, Space, PreviousSection, NextSection };
enum class InputDevice { Mouse, Keyboard, Gamepad };

// What the scene needs from the platform. Called on the interface thread,
// except Post, which any thread may call.
class SceneHost
{
  public:
    virtual ~SceneHost() = default;
    virtual void Post(std::function<void()> task) = 0;
    virtual void Redraw() = 0;
    virtual float TextWidth(const std::string& text, float size, Font font) = 0;
    virtual float TextHeight(const std::string& text, float size, Font font, float width) = 0;
    // Starts loading the picture if needed and redraws once it has arrived.
    virtual bool ImageReady(const std::string& address) = 0;
    // Opens the game and returns once it has ended; throws on failure.
    virtual void Play(const luna::LunaClient& client, const luna::Game& game) = 0;
    // Opens the game and calls `ended` on the interface thread once it has
    // ended, with the reason it failed, if any. A player that cannot block
    // the interface thread (iPhone, iPad) overrides it; by default it runs Play().
    virtual void PlayGame(const luna::LunaClient& client, const luna::Game& game,
                          std::function<void(const std::string&)> ended)
    {
        std::string result;
        try { Play(client, game); }
        catch (const std::exception& error) { result = error.what(); }
        ended(result);
    }
    // A touch screen with no mouse or keyboard: the hints, the settings and
    // the search keyboard follow it.
    virtual bool TouchScreen() { return false; }
    // The players show the on-screen controller: on a touch screen, also
    // beside a keyboard and a mouse (a Windows or Linux tablet or laptop).
    virtual bool TouchControls() { return TouchScreen(); }
    // The players send a keyboard to the game, as a controller or as keys,
    // and a mouse (not the iPhone and iPad).
    virtual bool KeyboardInGame() { return true; }
    virtual bool MouseInGame() { return KeyboardInGame(); }
    // Settings › Advanced settings › Video optimization: the low latency
    // mode on every player, the deblocking filter where the player has one
    // (the software decoder's on Windows, Linux, FreeBSD and KNULLI, a GPU
    // pass on iPhone and iPad).
    virtual bool LowLatencyChoice() { return true; }
    // Settings › Video: the decoder (hardware or software) and the picture
    // filter, where the player offers them (the Mac).
    virtual bool DecoderChoice() { return false; }
    virtual bool FilterChoice() { return false; }
    virtual bool DeblockingChoice() { return false; }
    // The interface larger on a small screen (an iPhone, a handheld): the
    // whole layout, as far as the screen's height allows, then the text.
    virtual float InterfaceScale() { return 1; }
    // The buttons that leave a game, for the hints: View + Menu held 5 s, as the
    // device names them (a handheld adds its MENU).
    virtual std::string ExitShortcut(input::ControllerFamily family) { return input::ExitChordName(family); }
    // The buttons for the technical info in game, for the hints.
    virtual std::string OverlayShortcut(input::ControllerFamily family) { return input::OverlayChordName(family); }
    // The buttons for the on-screen keyboard, in game and in the library.
    virtual std::string KeyboardShortcut(input::ControllerFamily family) { return input::KeyboardChordName(family); }
    // Settings › Full screen and its hint: a window that can leave full
    // screen (not a phone, a tablet or Android TV).
    virtual bool FullscreenChoice() { return !TouchScreen(); }
    // The key that switches full screen, for the hints: ⌃⌘F on the Mac.
    virtual std::string FullscreenKey() { return "F11"; }
    virtual bool Fullscreen() = 0;
    virtual void SetFullscreen(bool fullscreen) = 0;
    virtual void OpenUrl(const std::string& address) = 0;
    virtual void Quit() = 0;
    // Android installs an update through its own installer: the host
    // downloads the release's file and opens it.
    virtual bool InstallsUpdates() { return false; }
    virtual void InstallUpdate(const UpdateInfo&) {}
    // Clock, connection and battery for the header.
    virtual std::string SystemStatus() = 0;
    // The device's country (ISO 3166, "FR"), to choose the account's country
    // at first; empty when unknown.
    virtual std::string DeviceCountry() { return {}; }
};

class LibraryScene
{
  public:
    using Clock = std::chrono::steady_clock;

    explicit LibraryScene(SceneHost& host);
    ~LibraryScene();
    LibraryScene(const LibraryScene&) = delete;
    LibraryScene& operator=(const LibraryScene&) = delete;

    // Loads the saved account, if any.
    void Start();
    // Shows games without signing in, for tests and layout checks.
    void ShowGames(std::shared_ptr<luna::LunaClient> client, std::vector<luna::Game> games);
    // State seen by tests.
    bool PanelOpen() const { return panel_; }
    bool SettingsOpen() const { return settings_; }
    bool KeyboardShown() const { return KeyboardOpen(); }
    std::size_t Selected() const { return selected_; }
    const std::string& SearchText() const { return field_text_; }
    std::vector<Paint> Draw(float width, float height);
    // True while something moves: the next frame should be drawn soon.
    bool Animating() const;

    void Navigate(Move move, InputDevice device);
    void Click(float x, float y, int clicks);
    void PointerMoved();
    void Wheel(float dx, float dy);
    // A finger let go while moving, in pixels a second: the wall of covers
    // carries on and slows down.
    void Fling(float dx, float dy);
    // The search field takes typed text.
    bool Typing() const;
    void TypeText(const std::string& text);
    void Backspace();
    // Esc: closes a panel and returns true; false when there is none, and the
    // platform then leaves full screen.
    bool Escape();
    void ToggleFullscreen();
    // The controller state, read about 60 times a second, or none.
    void Gamepad(const input::GamepadState* state, input::ControllerFamily family);

  private:
    struct Row
    {
        // 0 action, 1 heading, 2 information, 3 paragraph, 4 button at the bottom.
        int kind = 0;
        std::string title, value;
        bool checked = false;
        std::function<void()> action;
    };
    struct Hit
    {
        Box box;
        std::function<void(int)> action;
    };
    // A row of the settings screen: 0 choice with a list of values, 1 switch,
    // 2 action, 3 note, 4 sub-heading, 5 picture (its address as the title).
    struct SettingsEntry
    {
        std::string title, value;
        int kind = 0;
        int choice = -1;
        bool on = false;
        std::function<void()> action;
    };
    struct SettingsCategory
    {
        std::string title, icon;
        std::vector<SettingsEntry> rows;
    };
    enum Zone { kTop, kCovers, kActions };
    enum Action { kPlay, kPrevious, kNext, kCancel };

    // Layout.
    Box At(float x, float y, float w, float h) const;
    void Rect(Box box, std::uint32_t color, float radius = 0, float stroke = 0, std::uint32_t stroke_color = 0,
              float opacity = 1);
    void Label(Box box, const std::string& text, float size, std::uint32_t color, Font font = Font::Regular,
               Align align = Align::Left, bool wrap = false, bool middle = true);
    void Image(Box box, const std::string& address, float radius = 0, float opacity = 1, bool fit = false);
    void Icon(Box box, const std::string& name, std::uint32_t color);
    void Clickable(Box box, std::function<void(int)> action);
    // Text measured as Label draws it, at the text size setting.
    float Width(const std::string& text, float size, Font font);
    float TextHeight(const std::string& text, float size, Font font, float width);
    // A thin scrollbar at `x`, from `top`, `height` high: the thumb shows the
    // share of the list on screen and where it is. Nothing when all of it fits.
    void Scrollbar(float x, float top, float height, float before, float shown, float after);

    void DrawLoading();
    void DrawLogin();
    void DrawLibrary();
    void DrawHeader();
    void DrawMarkets();
    void MarketMove(Move move);
    void HeaderDisc(float x, float y, float size, const std::string& icon, const std::string& picture, bool marked,
                    int index, std::function<void()> action);
    void DrawFooter();
    void SpaceBackdrop(Box box);
    // The wall of covers: its columns and cells for the width, its height.
    void WallLayout();
    float WallHeight() const;
    // Where the wall of covers shows, between the header and the footer.
    float WallTop() const { return portrait_ ? 204.f : 118.f; }
    float WallBottom() const { return height_ - (portrait_ ? 176.f : 116.f); }
    float WallView() const { return WallBottom() - WallTop(); }
    void DrawCovers();
    void DrawPanel();
    // The purple keyboard of the games over the search, at its place, size
    // and opacity from the settings.
    void DrawGameKeyboard();
    float KeyboardUnit() const { return 76 * scale_; }
    void Pill(Box box, const std::string& title, bool primary, bool focused, std::function<void()> action);
    void LoginButton(float y, const std::string& title, bool primary, std::function<void()> action, float x = 88,
                     float w = 480);
    std::string Hints() const;
    // « Luna Standard », « Luna Premium » or what Luna calls the plan.
    std::string PlanName() const;
    std::string Name(input::PadButton button) const;
    // A/B and X/Y as LunaONE's screens read them: by the letters on the pad.
    input::ControllerOptions MenuButtons(const PlaybackPreferences& preferences) const;

    // State changes.
    void Select(std::size_t index);
    void OpenSection(int section);
    void CoverClicked(std::size_t index, int clicks);
    void LibraryMove(Move move);
    void LoginMove(Move move);
    void PanelMove(Move move);
    void ToggleKeyboard();
    bool KeyboardOpen() const { return keys_ && keys_->Open(); }
    void OpenKeyboard();
    void CloseKeyboard();
    // What the keyboard typed goes into the search field; Enter searches.
    void Typed(const std::vector<TypedKey>& typed);
    // Its size, opacity or place changed: kept in the settings.
    void KeepKeyboardLook();
    void SetTrack(float offset, bool animated, std::chrono::milliseconds length = std::chrono::milliseconds(250));
    float TrackOffset() const;
    void FollowSelection(bool immediate);
    void Used(InputDevice device);

    // Panels.
    void OpenPanel(std::string title, std::vector<Row> rows, std::function<void()> back);
    void ClosePanel();
    void ShowAccount();
    void ShowSearch();
    void SubmitSearch();
    void ShowSettings(int focus_choice);
    void CloseSettings();
    // The settings rows this device offers.
    std::vector<PlaybackChoice> SettingsChoices(const PlaybackPreferences& preferences);
    std::vector<SettingsCategory> SettingsCategories();
    void DrawSettings();
    void SettingsMove(Move move);
    void SettingsActivate(const SettingsEntry& entry, int row);
    void ApplyChoice(std::size_t index, std::size_t value);
    void ShowMarkets();
    void ConfirmSignOut();
    void CheckUpdates();
    // Downloads and installs the update, then quits so that the new version starts.
    void StartUpdate(UpdateInfo update);

    // Luna jobs on the worker thread.
    void Run(std::function<void()> job);
    void Connect();
    void Search(std::string query);
    void Explore();
    void ExploreQuietly();
    void AddExplored(std::shared_ptr<luna::LunaClient> client, std::vector<luna::Game> games);
    void SignOut();
    void PlaySelected();
    void Cancel();

    SceneHost& host_;
    std::vector<Paint> paints_;
    std::vector<Hit> hits_;
    float scale_ = 1, width_ = 1280, offset_y_ = 0, pixel_width_ = 1280, pixel_height_ = 720;
    // The layout's height: 720, or as tall as the screen held upright
    // (portrait), where the header takes two rows and screens stack.
    float height_ = 720;
    bool portrait_ = false;
    // The text size setting: 1 to 1.3.
    // The text size setting, and what InterfaceScale() adds to the text when
    // the layout could not take it.
    float text_scale_ = 1, text_zoom_ = 1;
    float TextScale() const { return text_scale_ * text_zoom_; }
    // The sign-in screen centres its 1280-wide design; the library uses the full width.
    float offset_x_ = 0;

    std::shared_ptr<luna::LunaClient> client_;
    std::vector<luna::Shelf> shelves_;
    std::vector<luna::Game> catalog_, shown_;
    luna::PlayerProfile profile_;
    std::string query_, market_ = "fr", message_, code_, code_address_;
    bool saved_ = false, busy_ = false, loading_ = false, simple_ = false;
    int section_ = 2;
    std::size_t selected_ = 0;
    std::thread worker_;
    std::atomic<bool> cancelled_ {false};
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
    // Quiet exploration of the whole catalog after loading.
    std::shared_ptr<std::atomic<bool>> exploring_;

    Zone zone_ = kCovers;
    int top_index_ = 3, action_index_ = kPlay;
    std::size_t login_focus_ = 0, login_count_ = 0;
    // Every country at once, to choose the account's.
    bool markets_ = false;
    std::size_t market_focus_ = 0;
    int market_columns_ = 4;
    InputDevice device_ = InputDevice::Mouse;

    // The wall of covers: columns, cell size, and its scroll from the top.
    int columns_ = 0;
    float cell_w_ = 0, cover_h_ = 0, cell_h_ = 0, wall_gap_ = 22;
    float track_from_ = 0, track_to_ = 0;
    std::chrono::milliseconds track_ms_ {250};
    Clock::time_point track_started_ {};
    // The selected cover grows; the one left shrinks back.
    std::size_t shrinking_ = SIZE_MAX;
    Clock::time_point grow_started_ {}, loading_since_ {};

    // Panel.
    bool panel_ = false;
    std::string panel_title_;
    std::vector<Row> rows_;
    int panel_focus_ = -1, panel_first_ = 0;
    // The card's width: narrower for the account.
    float panel_width_ = 640;
    std::function<void()> panel_back_;
    bool field_ = false, field_focused_ = false;
    std::string field_text_;
    // The keyboard of the games: while open, and until the buttons that closed
    // it are let go (keys_capture_), it has the controller.
    std::unique_ptr<GameKeyboard> keys_;
    bool keys_capture_ = false;
    std::uint64_t keys_revision_ = 0;
    bool checking_updates_ = false;

    // Settings screen: column 0 categories, 1 rows, 2 values of a row.
    bool settings_ = false;
    int settings_category_ = 0, settings_column_ = 0, settings_row_ = 0, settings_value_ = 0, settings_editing_ = -1,
        settings_first_ = 0;
    // Scrolled by touch or wheel: the list no longer follows the focus.
    bool settings_scrolled_ = false;
    // Pane entrance: 1 deeper, 2 back, 3 another category.
    int settings_motion_ = 0;
    Clock::time_point settings_motion_at_ {};

    // Controller.
    input::ControllerFamily family_ = input::ControllerFamily::Xbox;
    std::uint32_t pad_ = 0, shoulders_ = 0;
    // The controller as last read, for the keyboard opening meanwhile.
    input::GamepadState last_pad_;
    // View + Menu held (the keyboard once let go); Menu pressed alone, which
    // acts once let go.
    bool latched_ = false, chord_held_ = false, menu_armed_ = false;
    int repeat_move_ = 0;
    Clock::time_point repeat_at_ {};
};
} // namespace lunanx::ui
