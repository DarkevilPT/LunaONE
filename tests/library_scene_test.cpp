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
#include <thread>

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
    // Only the application's own logo, bundled with it.
    bool ImageReady(const std::string& address) override { return address == "lunaone:mark"; }
    void Play(const luna::LunaClient&, const luna::Game& game) override { played.push_back(game.title); }
    bool Fullscreen() override { return fullscreen; }
    void SetFullscreen(bool value) override { fullscreen = value; }
    bool TouchScreen() override { return touch; }
    void OpenUrl(const std::string&) override {}
    void Quit() override { quit = true; }
    std::string SystemStatus() override { return "12:00 · LAN"; }

    std::deque<std::function<void()>> tasks;
    std::vector<std::string> played;
    int redraws = 0;
    bool fullscreen = false;
    bool touch = false;
    bool quit = false;
};

bool HasText(const std::vector<ui::Paint>& paints, const std::string& text)
{
    return std::ranges::any_of(paints, [&](const auto& paint) {
        return paint.kind == ui::Paint::Kind::Text && paint.text.find(text) != std::string::npos;
    });
}

// The text drawn exactly so, or the end of the list.
auto Find(const std::vector<ui::Paint>& paints, const std::string& text)
{
    return std::ranges::find_if(paints, [&](const auto& paint) {
        return paint.kind == ui::Paint::Kind::Text && paint.text == text;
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
    // As on the TV: the sections in capitals in the header, no Play button
    // and no game line under the wall, the name and version at the bottom.
    assert(HasText(paints, "Jeu 1") && HasText(paints, "TOUS LES JEUX") && !HasText(paints, "▶"));
    assert(HasText(paints, "L U N A O N E") && Find(paints, "V2.0") != paints.end());
    // The version as small as the time and plan under it.
    assert(Find(paints, "V2.0")->size == Find(paints, "12:00 · LAN")->size);
    // The space behind it, under the header and the footer too.
    assert(std::ranges::count_if(paints, [](const auto& paint) { return paint.kind == ui::Paint::Kind::Space; }) == 3);
    // A wall of covers, their titles under them in capitals: seven a row on
    // a TV, from the left margin and the top.
    {
        const auto first = Find(paints, "JEU 1"), seventh = Find(paints, "JEU 7"), eighth = Find(paints, "JEU 8");
        assert(first != paints.end() && first->box.x < 150 && first->box.x > 0);
        assert(seventh != paints.end() && std::abs(seventh->box.y - first->box.y) < 1);
        assert(eighth != paints.end() && std::abs(eighth->box.x - first->box.x) < 1 && eighth->box.y > first->box.y);
    }
    // No game picture fills the screen behind it any more.
    assert(std::ranges::none_of(paints, [](const auto& paint) {
        return paint.kind == ui::Paint::Kind::Image && paint.box.w >= 1900;
    }));

    // Controller: across a row, then down to the next one.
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
    assert(scene.Selected() == 6);
    press(input::kDpadDown);
    assert(scene.Selected() == 13);
    for (int i = 0; i < 3; ++i) press(input::kDpadLeft);
    assert(scene.Selected() == 10);
    paints = scene.Draw(1280, 720);
    assert(HasText(paints, "Jeu 11") && HasText(paints, "JEU 11"));
    // No hints: the footer stays light.
    assert(!HasText(paints, "Share + Options") && !HasText(paints, "Naviguer") && !HasText(paints, "Valider"));
    // On the right of the brand's line: ✕ Jouer, □ Rechercher and △
    // Réglages, each letter ringed like a controller button, no slash.
    {
        const auto brand = Find(paints, "L U N A O N E");
        assert(brand != paints.end());
        const float line = brand->box.y + brand->box.h / 2;
        const auto on_line = [&](const std::string& text) {
            return std::ranges::find_if(paints, [&](const auto& paint) {
                return paint.kind == ui::Paint::Kind::Text && paint.text == text &&
                       std::abs(paint.box.y + paint.box.h / 2 - line) < 1;
            });
        };
        const auto cross = on_line("✕"), play = on_line("Jouer"), square = on_line("□"),
                   search = on_line("Rechercher"), triangle = on_line("△"), settings = on_line("Réglages");
        assert(cross != paints.end() && play != paints.end() && square != paints.end() && search != paints.end() &&
               triangle != paints.end() && settings != paints.end());
        assert(cross->box.x < play->box.x && play->box.x < square->box.x && square->box.x < search->box.x &&
               search->box.x < triangle->box.x && triangle->box.x < settings->box.x);
        assert(cross->box.x > 640 && settings->box.x + settings->box.w > 1180);
        const auto ringed = [&](const auto& glyph) {
            return std::ranges::any_of(paints, [&](const auto& paint) {
                return paint.kind == ui::Paint::Kind::Rect && paint.stroke > 0 && paint.box.x == glyph->box.x &&
                       paint.box.w == glyph->box.w;
            });
        };
        assert(ringed(cross) && ringed(square) && ringed(triangle));
        assert(!HasText(paints, " / ") && !HasText(paints, " : Jouer"));
    }
    // △ opens the settings from the library.
    press(input::kY);
    assert(scene.SettingsOpen());
    assert(scene.Escape() && !scene.SettingsOpen());

    // A pad printed B A Y X (Nintendo's, an Anbernic's), its buttons read by
    // place: the one marked Y, on the left, opens the settings, the one marked
    // B, at the bottom, closes them, and the footer names A and Y.
    {
        const auto nintendo = [&](std::uint16_t buttons) {
            pad = {};
            scene.Gamepad(&pad, input::ControllerFamily::Nintendo);
            pad.buttons = buttons;
            scene.Gamepad(&pad, input::ControllerFamily::Nintendo);
            pad = {};
            scene.Gamepad(&pad, input::ControllerFamily::Nintendo);
        };
        // The one marked X, at the top, opens the search.
        nintendo(input::kY);
        assert(!scene.SettingsOpen() && scene.PanelOpen());
        assert(scene.Escape() && !scene.PanelOpen());
        nintendo(input::kX);
        assert(scene.SettingsOpen());
        nintendo(input::kA);
        assert(!scene.SettingsOpen());
        paints = scene.Draw(1280, 720);
        const auto a = Find(paints, "A"), play = Find(paints, "Jouer"), x = Find(paints, "X"),
                   y = Find(paints, "Y");
        assert(a != paints.end() && play != paints.end() && x != paints.end() && y != paints.end());
        assert(a->box.x < play->box.x && play->box.x < x->box.x && x->box.x < y->box.x);
        assert(!HasText(paints, "Clavier"));
    }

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

    // Settings: two panes, one level back at a time. Up goes a row up the
    // wall, then to the icons.
    for (int i = 0; i < 2; ++i) scene.Navigate(ui::Move::Up, ui::InputDevice::Keyboard);
    assert(scene.Selected() == 3);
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
    // Scrolled back up by a finger or the wheel, the list stays there even
    // with the focused row out of view, until a key moves the focus.
    for (int i = 0; i < 60; ++i) scene.Wheel(0, 1);
    for (int i = 0; i < 2; ++i)
    {
        paints = scene.Draw(1280, 720);
        assert(HasText(paints, "Boutons et joysticks"));
        assert(!HasText(paints, "Raccourcis"));
    }
    scene.Navigate(ui::Move::Left, ui::InputDevice::Keyboard);
    scene.Navigate(ui::Move::Up, ui::InputDevice::Keyboard);
    host.touch = false;
    for (int i = 0; i < 4; ++i) scene.Navigate(ui::Move::Down, ui::InputDevice::Keyboard);
    paints = scene.Draw(1280, 720);
    assert(HasText(paints, "À propos") && HasText(paints, "LunaONE  V2.0") &&
           HasText(paints, "Projet non affilié à Amazon ni à Amazon Luna."));
    // The LunaONE logo under the disclaimer, on the left like it; no
    // navigation hints along the bottom.
    {
        const auto disclaimer = Find(paints, "Projet non affilié à Amazon ni à Amazon Luna.");
        const auto logo = std::ranges::find_if(paints, [](const auto& paint) {
            return paint.kind == ui::Paint::Kind::Image && paint.text == "lunaone:mark";
        });
        assert(logo != paints.end() && logo->box.x == disclaimer->box.x && logo->box.y > disclaimer->box.y);
        assert(!HasText(paints, "Naviguer") && !HasText(paints, "Valider"));
    }
    {
        // The version is information only: clicking it does nothing.
        const auto version = Find(paints, "LunaONE  V2.0");
        assert(version != paints.end());
        scene.Click(version->box.x + version->box.w / 2, version->box.y + version->box.h / 2, 1);
        assert(scene.SettingsOpen() && !scene.PanelOpen());
    }
    // « Quitter LunaONE », the last row of Général.
    for (int i = 0; i < 3; ++i) scene.Navigate(ui::Move::Up, ui::InputDevice::Keyboard);
    scene.Navigate(ui::Move::Right, ui::InputDevice::Keyboard);
    for (int i = 0; i < 30; ++i) scene.Navigate(ui::Move::Down, ui::InputDevice::Keyboard);
    assert(HasText(scene.Draw(1280, 720), "Quitter LunaONE") && !host.quit);
    scene.Navigate(ui::Move::Activate, ui::InputDevice::Keyboard);
    assert(host.quit);
    scene.Navigate(ui::Move::Left, ui::InputDevice::Keyboard);
    assert(scene.Escape() && !scene.SettingsOpen());
    // The text size setting: every text larger, and measured as drawn.
    {
        auto larger = LoadPlaybackPreferences();
        assert(larger.text_size == 100);
        // The name and version at the bottom.
        const auto title = [](const std::vector<ui::Paint>& all) {
            const auto play = std::ranges::find_if(all, [](const auto& paint) {
                return paint.kind == ui::Paint::Kind::Text && paint.text.starts_with("L U N A O N E");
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
    assert(host.played.size() == 1 && host.played.back() == "Jeu 4");
    scene.ToggleFullscreen();
    assert(host.fullscreen);
    paints = scene.Draw(1280, 720);
    // No keyboard hints under the covers, full screen or not.
    assert(!HasText(paints, "Fenêtre") && !HasText(paints, "Naviguer"));
    scene.ToggleFullscreen();

    // Every game on one wall that scrolls: only the rows on screen are
    // drawn, so only their covers load.
    {
        std::vector<luna::Game> many;
        for (int i = 0; i < 40; ++i)
        {
            luna::Game game;
            game.title = "Jeu " + std::to_string(i + 1);
            game.asin = "C" + std::to_string(i);
            many.push_back(game);
        }
        ui::LibraryScene wall(host);
        wall.ShowGames(std::make_shared<luna::LunaClient>(luna::CookieJar {}), many);
        paints = wall.Draw(1280, 720);
        assert(Find(paints, "JEU 2") != paints.end() && Find(paints, "JEU 40") == paints.end());
        // A wheel or a finger pulls it; it stops at its ends.
        for (int i = 0; i < 40; ++i) wall.Wheel(0, -120);
        paints = wall.Draw(1280, 720);
        assert(Find(paints, "JEU 2") == paints.end() && Find(paints, "JEU 40") != paints.end());
        for (int i = 0; i < 40; ++i) wall.Wheel(0, 120);
        paints = wall.Draw(1280, 720);
        const auto top = Find(paints, "JEU 2");
        assert(top != paints.end() && Find(paints, "JEU 40") == paints.end());
        const float top_y = top->box.y;
        // A slow release does not throw it.
        wall.Fling(0, 100);
        paints = wall.Draw(1280, 720);
        assert(Find(paints, "JEU 2") != paints.end() && Find(paints, "JEU 2")->box.y == top_y);
        // The selection brings its row into view; past the last row, down
        // stays there.
        for (int i = 0; i < 5; ++i) wall.Navigate(ui::Move::Down, ui::InputDevice::Gamepad);
        assert(wall.Selected() == 35);
        wall.Navigate(ui::Move::Down, ui::InputDevice::Gamepad);
        assert(wall.Selected() == 35);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        paints = wall.Draw(1280, 720);
        assert(Find(paints, "JEU 40") != paints.end() && Find(paints, "JEU 2") == paints.end());
        wall.Navigate(ui::Move::Activate, ui::InputDevice::Gamepad);
        assert(host.played.back() == "Jeu 36");
    }

    // The sign-in, in the library's frame: its menu and the steps.
    {
        Host signed_out;
        ui::LibraryScene login(signed_out);
        paints = login.Draw(1280, 720);
        assert(HasText(paints, "Connexion Amazon") && HasText(paints, "Comment se connecter") &&
               HasText(paints, "Réglages") && HasText(paints, "Connexion"));
        // No clock or connection, and Réglages only once, in the form.
        assert(!HasText(paints, "12:00 · LAN") &&
               std::ranges::count_if(paints, [](const auto& paint) {
                   return paint.kind == ui::Paint::Kind::Text && paint.text == "Réglages";
               }) == 1);
        // Enter on the first button shows every country at once; a tap on
        // one chooses it and goes back.
        login.Navigate(ui::Move::Activate, ui::InputDevice::Keyboard);
        paints = login.Draw(1280, 720);
        const auto germany = Find(paints, "Deutschland");
        assert(!login.PanelOpen() && germany != paints.end() && Find(paints, "Canada") != paints.end() &&
               HasText(paints, "Choisis le pays de ton compte Amazon."));
        login.Click(germany->box.x + germany->box.w / 2, germany->box.y + germany->box.h / 2, 1);
        paints = login.Draw(1280, 720);
        assert(Find(paints, "Canada") == paints.end() && HasText(paints, "Deutschland   ▾"));
        // With a controller or the arrows: right, then A; Esc goes back.
        login.Navigate(ui::Move::Activate, ui::InputDevice::Keyboard);
        login.Navigate(ui::Move::Left, ui::InputDevice::Keyboard);
        login.Navigate(ui::Move::Activate, ui::InputDevice::Keyboard);
        paints = login.Draw(1280, 720);
        assert(HasText(paints, "France   ▾"));
        login.Navigate(ui::Move::Activate, ui::InputDevice::Keyboard);
        assert(login.Escape());
        paints = login.Draw(1280, 720);
        assert(Find(paints, "Canada") == paints.end() && HasText(paints, "France   ▾"));
        // Held upright: the form, then the steps under it.
        paints = login.Draw(720, 1560);
        const auto form = Find(paints, "France   ▾"), steps = Find(paints, "Comment se connecter");
        assert(form != paints.end() && steps != paints.end() && steps->box.y > form->box.y &&
               steps->box.x < 100);
    }

    // A handheld: A Jouer, X Rechercher and Y Réglages on the right of the
    // footer, no shortcuts under them.
    {
        Host handheld;
        ui::LibraryScene small(handheld);
        small.ShowGames(std::make_shared<luna::LunaClient>(luna::CookieJar {}), games);
        input::GamepadState none;
        small.Gamepad(&none, input::ControllerFamily::Nintendo);
        small.Navigate(ui::Move::Right, ui::InputDevice::Gamepad);
        const auto drawn = small.Draw(640, 480);
        const auto play = Find(drawn, "Jouer"), settings = Find(drawn, "Réglages");
        assert(play != drawn.end() && settings != drawn.end() && play->box.x > 320);
        assert(settings->box.x + settings->box.w > 600);
        assert(std::ranges::none_of(drawn, [](const auto& paint) {
            return paint.text.find("Clavier") != std::string::npos || paint.text.find("Quitter") != std::string::npos;
        }));
    }

    // Held upright: the header in two rows, three covers a row under it, the
    // footer at the bottom; the settings one list at a time.
    {
        ui::LibraryScene upright(host);
        upright.ShowGames(std::make_shared<luna::LunaClient>(luna::CookieJar {}), games);
        auto drawn = upright.Draw(720, 1560);
        const auto tab = Find(drawn, "TOUS LES JEUX"), first = Find(drawn, "JEU 1"), third = Find(drawn, "JEU 3"),
                   fourth = Find(drawn, "JEU 4"), brand = Find(drawn, "L U N A O N E"), play = Find(drawn, "Jouer");
        assert(tab != drawn.end() && first != drawn.end() && third != drawn.end() && fourth != drawn.end() &&
               brand != drawn.end() && play != drawn.end());
        assert(tab->box.y > 90 && first->box.y > tab->box.y + 72);
        assert(std::abs(third->box.y - first->box.y) < 1 && fourth->box.y > first->box.y + 100);
        assert(brand->box.y > 1300 && play->box.y > brand->box.y);
        // The white logo between the account and the discs.
        assert(std::ranges::any_of(drawn, [](const auto& paint) {
            return paint.kind == ui::Paint::Kind::Image && paint.text == "lunaone:mark" && paint.box.y < 90;
        }));
        upright.Navigate(ui::Move::Menu, ui::InputDevice::Keyboard);
        drawn = upright.Draw(720, 1560);
        const auto general = Find(drawn, "Général");
        assert(general != drawn.end() && HasText(drawn, "Réglages avancés") && !HasText(drawn, "Taille du texte"));
        upright.Click(general->box.x + 10, general->box.y + 10, 1);
        drawn = upright.Draw(720, 1560);
        assert(HasText(drawn, "‹   Général") && HasText(drawn, "Taille du texte") &&
               !HasText(drawn, "Réglages avancés"));
        upright.Click(Find(drawn, "‹   Général")->box.x + 10, Find(drawn, "‹   Général")->box.y + 10, 1);
        assert(HasText(upright.Draw(720, 1560), "Réglages avancés"));
    }
}
