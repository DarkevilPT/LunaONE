// SPDX-License-Identifier: GPL-3.0-only
// The shared Windows and Linux library, driven without a window or network.

#include "core/i18n.hpp"
#include "ui/library_scene.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <filesystem>

namespace
{
using namespace lunanx;

class Host final : public ui::SceneHost
{
  public:
    void Post(std::function<void()> task) override { tasks.push_back(std::move(task)); }
    void Redraw() override { ++redraws; }
    float TextWidth(const std::string& text, float size, ui::Font) override { return text.size() * size * .55f; }
    float TextHeight(const std::string&, float size, ui::Font, float) override { return size * 1.3f; }
    bool ImageReady(const std::string&) override { return false; }
    void Play(const luna::LunaClient&, const luna::Game& game) override { played.push_back(game.title); }
    bool Fullscreen() override { return fullscreen; }
    void SetFullscreen(bool value) override { fullscreen = value; }
    bool TouchScreen() override { return touch; }
    void OpenUrl(const std::string&) override {}
    void Quit() override {}
    std::string SystemStatus() override { return "12:00 · LAN"; }

    std::deque<std::function<void()>> tasks;
    std::vector<std::string> played;
    int redraws = 0;
    bool fullscreen = false;
    bool touch = false;
};

bool HasText(const std::vector<ui::Paint>& paints, const std::string& text)
{
    return std::ranges::any_of(paints, [&](const auto& paint) {
        return paint.kind == ui::Paint::Kind::Text && paint.text.find(text) != std::string::npos;
    });
}
} // namespace

int main()
{
    // Settings in a folder of their own, not the user's.
    const auto directory = std::filesystem::temp_directory_path() /
                           ("lunaone-scene-" + std::to_string(std::rand()) + std::to_string(::time(nullptr)));
#if defined(_WIN32)
    _putenv_s("LUNAONE_DATA_DIR", directory.string().c_str());
#else
    setenv("LUNAONE_DATA_DIR", directory.c_str(), 1);
#endif
    SetUiLanguageForMarket("fr");
    Host host;
    ui::LibraryScene scene(host);

    // Sign-in screen: the TV layout, scaled to the window.
    auto paints = scene.Draw(1280, 720);
    assert(HasText(paints, "LunaONE") && HasText(paints, "Créer un code"));

    std::vector<luna::Game> games;
    for (int i = 0; i < 14; ++i)
    {
        luna::Game game;
        game.title = "Jeu " + std::to_string(i + 1);
        game.asin = "B" + std::to_string(i);
        games.push_back(game);
    }
    scene.ShowGames(std::make_shared<luna::LunaClient>(luna::CookieJar {}), games);
    paints = scene.Draw(1920, 1080);
    assert(HasText(paints, "Jeu 1") && HasText(paints, "Tous les jeux") && HasText(paints, "JOUER"));
    // The first cover starts at the left margin: the carousel is not scrolled.
    const auto first = std::ranges::find_if(paints, [](const auto& paint) { return paint.text == "Jeu 1"; });
    assert(first != paints.end() && first->box.x < 150 && first->box.x > 0);
    assert(HasText(paints, "1 / 2"));

    // Controller: right moves the selection; past the page it turns.
    input::GamepadState pad;
    const auto press = [&](std::uint16_t buttons) {
        pad = {};
        pad.buttons = buttons;
        scene.Gamepad(&pad, input::ControllerFamily::PlayStation);
        pad = {};
        scene.Gamepad(&pad, input::ControllerFamily::PlayStation);
    };
    press(input::kDpadRight);
    assert(scene.Selected() == 1);
    for (int i = 0; i < 9; ++i) press(input::kDpadRight);
    assert(scene.Selected() == 10);
    paints = scene.Draw(1280, 720);
    assert(HasText(paints, "2 / 2") && HasText(paints, "Jeu 11"));
    // Hints name the PlayStation buttons.
    assert(HasText(paints, "Share + Options  Clavier") && HasText(paints, "Share + Options (5 s)"));

    // Share + Options, once let go, opens the search with the purple keyboard
    // of the games; ✕ types.
    pad = {};
    pad.buttons = input::kBack | input::kStart;
    scene.Gamepad(&pad, input::ControllerFamily::PlayStation);
    assert(!scene.PanelOpen());
    pad = {};
    scene.Gamepad(&pad, input::ControllerFamily::PlayStation);
    assert(scene.PanelOpen() && scene.KeyboardShown() && !scene.SettingsOpen());
    press(input::kA);
    press(input::kA);
    assert(scene.SearchText() == "aa" && scene.PanelOpen());
    // Drawn as in a game: its keys, the search in its line, its icons as paths.
    paints = scene.Draw(1280, 720);
    assert(HasText(paints, "aa|") && HasText(paints, "@#&") && HasText(paints, "Rechercher un jeu"));
    assert(std::ranges::any_of(paints, [](const auto& paint) { return paint.kind == ui::Paint::Kind::Path; }));
    // A click on a key types it.
    const auto key_a = std::ranges::find_if(paints, [](const auto& paint) {
        return paint.kind == ui::Paint::Kind::Text && paint.text == "a";
    });
    assert(key_a != paints.end());
    scene.Click(key_a->box.x + key_a->box.w / 2, key_a->box.y + key_a->box.h / 2, 1);
    assert(scene.SearchText() == "aaa" && scene.KeyboardShown());
    press(input::kB);
    // ○ deletes, then hides the keyboard once the field is empty.
    press(input::kB);
    press(input::kB);
    press(input::kB);
    assert(scene.SearchText().empty() && !scene.KeyboardShown() && scene.PanelOpen());
    assert(scene.Escape() && !scene.PanelOpen());
    assert(!scene.Escape());

    // Settings: two panes, one level back at a time.
    for (int i = 0; i < 2; ++i) scene.Navigate(ui::Move::Up, ui::InputDevice::Keyboard);
    for (int i = 0; i < 6; ++i) scene.Navigate(ui::Move::Right, ui::InputDevice::Keyboard);
    scene.Navigate(ui::Move::Activate, ui::InputDevice::Keyboard);
    assert(scene.SettingsOpen());
    paints = scene.Draw(1280, 720);
    assert(HasText(paints, "Général") && HasText(paints, "Manette") && HasText(paints, "Réglages avancés"));
    scene.Navigate(ui::Move::Right, ui::InputDevice::Keyboard);
    scene.Navigate(ui::Move::Activate, ui::InputDevice::Keyboard);
    paints = scene.Draw(1280, 720);
    assert(HasText(paints, "‹   Langue") && HasText(paints, "Automatique"));
    assert(scene.Escape() && scene.SettingsOpen());
    scene.Navigate(ui::Move::Left, ui::InputDevice::Keyboard);
    // Manette: its rows under sub-headings, the touch controller's on a
    // touch screen, then the shortcuts.
    // A scrollbar shows, in the margin right of the rows, only when they do
    // not all fit.
    const auto scrollbar = [](const std::vector<ui::Paint>& all) {
        return std::ranges::any_of(all, [](const auto& paint) {
            return paint.kind == ui::Paint::Kind::Rect && paint.box.x > 1280 - 64 && paint.box.y > 150 && paint.box.w < 10;
        });
    };
    assert(!scrollbar(scene.Draw(1280, 720)));
    host.touch = true;
    scene.Navigate(ui::Move::Down, ui::InputDevice::Keyboard);
    paints = scene.Draw(1280, 720);
    assert(HasText(paints, "Boutons et joysticks") && HasText(paints, "Intervertir A/B") &&
           !HasText(paints, "Raccourcis") && scrollbar(paints));
    // The rows take the focus, never a heading; the last one brings the
    // shortcuts into view.
    scene.Navigate(ui::Move::Right, ui::InputDevice::Keyboard);
    for (int i = 0; i < 20; ++i) scene.Navigate(ui::Move::Down, ui::InputDevice::Keyboard);
    paints = scene.Draw(1280, 720);
    assert(HasText(paints, "Clavier virtuel") && HasText(paints, "Position du clavier virtuel") &&
           HasText(paints, "Raccourcis") && !HasText(paints, "Boutons et joysticks"));
    scene.Navigate(ui::Move::Left, ui::InputDevice::Keyboard);
    scene.Navigate(ui::Move::Up, ui::InputDevice::Keyboard);
    host.touch = false;
    for (int i = 0; i < 4; ++i) scene.Navigate(ui::Move::Down, ui::InputDevice::Keyboard);
    paints = scene.Draw(1280, 720);
    assert(HasText(paints, "À propos") && HasText(paints, "LunaONE  V1.8") &&
           HasText(paints, "Projet non affilié à Amazon ni à Amazon Luna."));
    assert(scene.Escape() && !scene.SettingsOpen());
    // The text size setting: every text larger, and measured as drawn.
    {
        auto larger = LoadPlaybackPreferences();
        assert(larger.text_size == 100);
        // The play button's label ("▶   JOUER" on KNULLI, drawn without icons).
        const auto title = [](const std::vector<ui::Paint>& all) {
            const auto play = std::ranges::find_if(all, [](const auto& paint) {
                return paint.kind == ui::Paint::Kind::Text && paint.text.ends_with("JOUER");
            });
            assert(play != all.end());
            return play->size;
        };
        const float usual = title(scene.Draw(1280, 720));
        larger.text_size = 130;
        assert(SavePlaybackPreferences(larger));
        ui::LibraryScene bigger(host);
        bigger.ShowGames(std::make_shared<luna::LunaClient>(luna::CookieJar {}), games);
        assert(std::abs(title(bigger.Draw(1280, 720)) - usual * 1.3f) < 0.01f);
        larger.text_size = 100;
        assert(SavePlaybackPreferences(larger));
    }
    // Back down from the icons to the covers.
    scene.Navigate(ui::Move::Down, ui::InputDevice::Keyboard);

    // Keyboard and mouse: Enter plays, a click on the selected cover plays.
    scene.Navigate(ui::Move::Activate, ui::InputDevice::Keyboard);
    assert(host.played.size() == 1 && host.played.back() == "Jeu 11");
    scene.ToggleFullscreen();
    assert(host.fullscreen);
    paints = scene.Draw(1280, 720);
    assert(HasText(paints, "Esc") && HasText(paints, "Fenêtre"));
    scene.ToggleFullscreen();

    // Ten games at a time: the buttons say how many they bring, and pulling
    // the row past its last cover shows the next ten, past its first the
    // previous ten, as a finger does on a touch screen.
    scene.ShowGames(std::make_shared<luna::LunaClient>(luna::CookieJar {}), games);
    paints = scene.Draw(1280, 720);
    assert(HasText(paints, "4 suivants") && HasText(paints, "10 précédents"));
    for (int i = 0; i < 60 && scene.Selected() < 10; ++i)
    {
        scene.Wheel(-60, 0);
        scene.Draw(1280, 720);
    }
    assert(scene.Selected() == 10);
    paints = scene.Draw(1280, 720);
    assert(HasText(paints, "10 précédents") && HasText(paints, "2 / 2"));
    for (int i = 0; i < 60 && scene.Selected() >= 10; ++i)
    {
        scene.Wheel(60, 0);
        scene.Draw(1280, 720);
    }
    assert(scene.Selected() == 9);

    // The sign-in, in the library's frame: its menu and the steps.
    {
        Host signed_out;
        ui::LibraryScene login(signed_out);
        paints = login.Draw(1280, 720);
        assert(HasText(paints, "Connexion Amazon") && HasText(paints, "Comment se connecter") &&
               HasText(paints, "Réglages") && HasText(paints, "Connexion") && HasText(paints, "12:00 · LAN"));
        // Enter on the first button opens the market list, as before.
        login.Navigate(ui::Move::Activate, ui::InputDevice::Keyboard);
        assert(login.PanelOpen());
    }
}
