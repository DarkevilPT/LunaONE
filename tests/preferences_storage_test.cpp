// SPDX-License-Identifier: GPL-3.0-only
// Settings written then read back, as every client does between two games.

#include "core/playback_preferences.hpp"

#include <cassert>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

int main()
{
    using namespace lunanx;
    const auto directory = std::filesystem::temp_directory_path() /
                           ("lunaone-preferences-" + std::to_string(std::rand()) + std::to_string(::time(nullptr)));
#if defined(_WIN32)
    _putenv_s("LUNAONE_DATA_DIR", directory.string().c_str());
#else
    setenv("LUNAONE_DATA_DIR", directory.c_str(), 1);
#endif

    // A new installation follows the device.
    assert(LoadPlaybackPreferences().automatic);

    PlaybackPreferences settings;
    settings.height = 720;
    settings.mbps = 10;
    settings.fps = 30;
    settings.swap_ab = true;
    settings.swap_xy = false;
    settings.invert_left_y = true;
    settings.virtual_keyboard = false;
    settings.fullscreen = true;
    settings.touch_controls = false;
    assert(SavePlaybackPreferences(settings));
    auto loaded = LoadPlaybackPreferences();
    assert(loaded.height == 720 && loaded.mbps == 10 && loaded.fps == 30 && !loaded.automatic);
    assert(loaded.swap_ab && !loaded.swap_xy && loaded.invert_left_y && !loaded.virtual_keyboard && loaded.fullscreen);
    // The on-screen controller hidden with its own button stays hidden.
    assert(!loaded.touch_controls);
    loaded.touch_controls = true;
    loaded.touch_opacity = 100;
    assert(SavePlaybackPreferences(loaded) && LoadPlaybackPreferences().touch_controls &&
           LoadPlaybackPreferences().touch_opacity == 100);
    loaded.touch_opacity = 35;
    assert(!SavePlaybackPreferences(loaded));
    loaded.touch_opacity = 100;
    // Its size and the layout chosen in its editor.
    loaded.touch_size = 70;
    loaded.touch_layout = "w-dpad=2100,4500,120;t-abxy=8000,9000,80";
    assert(SavePlaybackPreferences(loaded));
    assert(LoadPlaybackPreferences().touch_size == 70 &&
           LoadPlaybackPreferences().touch_layout == "w-dpad=2100,4500,120;t-abxy=8000,9000,80");
    loaded.touch_size = 75;
    assert(!SavePlaybackPreferences(loaded));
    loaded.touch_size = 70;
    loaded.touch_layout = "w-dpad=1 2";
    assert(!SavePlaybackPreferences(loaded));
    loaded.touch_layout.clear();
    assert(SavePlaybackPreferences(loaded) && LoadPlaybackPreferences().touch_layout.empty() &&
           LoadPlaybackPreferences().touch_size == 70);
    loaded.touch_size = 100;
    // The D-pad as the left stick.
    loaded.dpad_as_stick = true;
    assert(SavePlaybackPreferences(loaded) && LoadPlaybackPreferences().dpad_as_stick);
    loaded.dpad_as_stick = false;
    assert(SavePlaybackPreferences(loaded) && !LoadPlaybackPreferences().dpad_as_stick);
    // The Select combinations, off until chosen, each kept on its own.
    assert(!LoadPlaybackPreferences().select_stick_clicks && !LoadPlaybackPreferences().select_dpad &&
           !LoadPlaybackPreferences().select_face_stick);
    loaded.select_stick_clicks = true;
    loaded.select_face_stick = true;
    assert(SavePlaybackPreferences(loaded));
    {
        const auto combos = LoadPlaybackPreferences();
        assert(combos.select_stick_clicks && !combos.select_dpad && combos.select_face_stick &&
               combos.keyboard_x == loaded.keyboard_x && combos.keyboard_y == loaded.keyboard_y);
    }
    loaded.select_stick_clicks = loaded.select_face_stick = false;
    loaded.select_dpad = true;
    assert(SavePlaybackPreferences(loaded) && LoadPlaybackPreferences().select_dpad &&
           !LoadPlaybackPreferences().select_stick_clicks);
    loaded.select_dpad = false;
    assert(SavePlaybackPreferences(loaded) && !LoadPlaybackPreferences().select_dpad);
    // The face buttons as the right stick, off until chosen.
    assert(!LoadPlaybackPreferences().face_buttons_stick);
    loaded.face_buttons_stick = true;
    assert(SavePlaybackPreferences(loaded) && LoadPlaybackPreferences().face_buttons_stick &&
           !LoadPlaybackPreferences().select_face_stick);
    loaded.face_buttons_stick = false;
    assert(SavePlaybackPreferences(loaded) && !LoadPlaybackPreferences().face_buttons_stick);
    // The « ABC » button of the on-screen controller, shown unless hidden.
    assert(LoadPlaybackPreferences().keyboard_button);
    loaded.keyboard_button = false;
    assert(SavePlaybackPreferences(loaded) && !LoadPlaybackPreferences().keyboard_button &&
           LoadPlaybackPreferences().virtual_keyboard == loaded.virtual_keyboard);
    loaded.keyboard_button = true;
    assert(SavePlaybackPreferences(loaded) && LoadPlaybackPreferences().keyboard_button);
    // The opacities of show/hide and « ABC », 60 % unless changed, down to 0 %.
    assert(LoadPlaybackPreferences().touch_toggle_opacity == 60 && LoadPlaybackPreferences().keyboard_button_opacity == 60);
    loaded.touch_toggle_opacity = 0;
    loaded.keyboard_button_opacity = 20;
    assert(SavePlaybackPreferences(loaded) && LoadPlaybackPreferences().touch_toggle_opacity == 0 &&
           LoadPlaybackPreferences().keyboard_button_opacity == 20 && LoadPlaybackPreferences().keyboard_button);
    loaded.keyboard_button_opacity = 33;
    assert(!SavePlaybackPreferences(loaded) && LoadPlaybackPreferences().keyboard_button_opacity == 20);
    loaded.touch_toggle_opacity = loaded.keyboard_button_opacity = 60;
    assert(SavePlaybackPreferences(loaded));
    // The size of the text, 100 % unless changed.
    assert(LoadPlaybackPreferences().text_size == 100);
    loaded.text_size = 120;
    assert(SavePlaybackPreferences(loaded) && LoadPlaybackPreferences().text_size == 120);
    loaded.text_size = 90;
    assert(SavePlaybackPreferences(loaded) && LoadPlaybackPreferences().text_size == 90);
    loaded.text_size = 120;
    assert(SavePlaybackPreferences(loaded));
    loaded.text_size = 115;
    assert(!SavePlaybackPreferences(loaded) && LoadPlaybackPreferences().text_size == 120);
    loaded.text_size = 100;
    assert(SavePlaybackPreferences(loaded));
    // The video optimization, on by default since V1.5, kept after the text size.
    assert(loaded.deblocking && loaded.low_delay);
    loaded.deblocking = false;
    assert(SavePlaybackPreferences(loaded));
    loaded = LoadPlaybackPreferences();
    assert(!loaded.deblocking && loaded.low_delay && loaded.text_size == 100);
    loaded.low_delay = false;
    assert(SavePlaybackPreferences(loaded));
    loaded = LoadPlaybackPreferences();
    assert(!loaded.deblocking && !loaded.low_delay);
    // A file from V1.4 or before (no mark after the keyboard mode) had both off
    // by default: they come on.
    {
        std::ifstream in(directory / "playback_preferences.txt");
        std::string first, second;
        std::getline(in, first);
        std::getline(in, second);
        in.close();
        const auto suffix = std::string(" 1 100 100 100 100 50 100 0 0 0 0");
        assert(second.size() > suffix.size() && second.ends_with(suffix));
        std::ofstream out(directory / "playback_preferences.txt");
        out << first << '\n' << second.substr(0, second.size() - suffix.size()) << '\n';
    }
    loaded = LoadPlaybackPreferences();
    assert(loaded.deblocking && loaded.low_delay && loaded.text_size == 100 && loaded.mouse_sensitivity == 100);
    // Turned off again, they stay off.
    loaded.deblocking = loaded.low_delay = false;
    assert(SavePlaybackPreferences(loaded));
    loaded = LoadPlaybackPreferences();
    assert(!loaded.deblocking && !loaded.low_delay);
    // The sensitivities, 100 % unless changed, kept last.
    assert(loaded.mouse_sensitivity == 100 && loaded.stick_sensitivity == 100);
    loaded.mouse_sensitivity = 25;
    loaded.stick_sensitivity = 175;
    assert(SavePlaybackPreferences(loaded));
    loaded = LoadPlaybackPreferences();
    assert(loaded.mouse_sensitivity == 25 && loaded.stick_sensitivity == 175 && !loaded.deblocking);
    loaded.mouse_sensitivity = 60;
    assert(!SavePlaybackPreferences(loaded) && LoadPlaybackPreferences().mouse_sensitivity == 25);
    loaded.mouse_sensitivity = loaded.stick_sensitivity = 100;
    assert(SavePlaybackPreferences(loaded));
    // The on-screen keyboard's size, opacity and place, kept last.
    assert(loaded.keyboard_size == 100 && loaded.keyboard_opacity == 100 && loaded.keyboard_x == 50 &&
           loaded.keyboard_y == 100);
    loaded.keyboard_size = 60;
    loaded.keyboard_opacity = 40;
    loaded.keyboard_x = 0;
    loaded.keyboard_y = 35;
    assert(SavePlaybackPreferences(loaded));
    loaded = LoadPlaybackPreferences();
    assert(loaded.keyboard_size == 60 && loaded.keyboard_opacity == 40 && loaded.keyboard_x == 0 &&
           loaded.keyboard_y == 35 && loaded.stick_sensitivity == 100);
    loaded.keyboard_size = 35;
    assert(!SavePlaybackPreferences(loaded) && LoadPlaybackPreferences().keyboard_size == 60);
    // A file from V1.8 (nothing after the Select combinations): the face
    // buttons as the stick off, the rest kept.
    {
        std::ifstream in(directory / "playback_preferences.txt");
        std::string first, second;
        std::getline(in, first);
        std::getline(in, second);
        in.close();
        const auto suffix = std::string(" 0");
        assert(second.ends_with(" 60 40 0 35 0 0 0" + suffix));
        std::ofstream out(directory / "playback_preferences.txt");
        out << first << '\n' << second.substr(0, second.size() - suffix.size()) << '\n';
    }
    assert(LoadPlaybackPreferences().keyboard_y == 35 && !LoadPlaybackPreferences().face_buttons_stick);
    // A file from V1.7 (nothing after the keyboard's place): the Select
    // combinations off, the rest kept.
    {
        std::ifstream in(directory / "playback_preferences.txt");
        std::string first, second;
        std::getline(in, first);
        std::getline(in, second);
        in.close();
        const auto suffix = std::string(" 0 0 0");
        assert(second.ends_with(" 60 40 0 35" + suffix));
        std::ofstream out(directory / "playback_preferences.txt");
        out << first << '\n' << second.substr(0, second.size() - suffix.size()) << '\n';
    }
    {
        const auto older = LoadPlaybackPreferences();
        assert(older.keyboard_size == 60 && older.keyboard_y == 35 && !older.select_stick_clicks &&
               !older.select_dpad && !older.select_face_stick);
    }
    // A file from V1.5 (nothing after the sensitivities): as it first was.
    {
        std::ifstream in(directory / "playback_preferences.txt");
        std::string first, second;
        std::getline(in, first);
        std::getline(in, second);
        in.close();
        const auto suffix = std::string(" 60 40 0 35");
        assert(second.ends_with(suffix));
        std::ofstream out(directory / "playback_preferences.txt");
        out << first << '\n' << second.substr(0, second.size() - suffix.size()) << '\n';
    }
    loaded = LoadPlaybackPreferences();
    assert(loaded.keyboard_size == 100 && loaded.keyboard_opacity == 100 && loaded.keyboard_x == 50 &&
           loaded.keyboard_y == 100 && loaded.stick_sensitivity == 100 && !loaded.deblocking);
    assert(SavePlaybackPreferences(loaded));
    // The keyboard mode: Automatic by default, each choice kept.
    assert(loaded.keyboard_mode == KeyboardMode::Automatic);
    for (const auto mode : {KeyboardMode::Controller, KeyboardMode::KeyboardMouse, KeyboardMode::Automatic})
    {
        loaded.keyboard_mode = mode;
        assert(SavePlaybackPreferences(loaded) && LoadPlaybackPreferences().keyboard_mode == mode);
    }
    loaded.touch_controls = false;

    // Each controller row of the settings screen changes only its option.
    auto rows = PlaybackChoices(loaded);
    for (std::size_t i = 0; i < rows.size(); ++i)
        if (rows[i].title == "Swap X/Y" || rows[i].title == "Intervertir X/Y")
            rows[i].apply(loaded, 1);
    assert(SavePlaybackPreferences(loaded));
    loaded = LoadPlaybackPreferences();
    assert(loaded.swap_ab && loaded.swap_xy);

    // Ultra: saved, and it overrides the video values for a session.
    loaded.profile = QualityProfile::Ultra;
    assert(SavePlaybackPreferences(loaded));
    loaded = LoadPlaybackPreferences();
    const auto ultra = ResolvedPlaybackPreferences(loaded);
    assert(loaded.profile == QualityProfile::Ultra && ultra.height == 1080 && ultra.fps == 60 && ultra.mbps == 25 &&
           ultra.priority == PlaybackPriority::Maximum && ultra.buffer_ms >= 60 &&
           ultra.profile == QualityProfile::Ultra);
    // The other profiles, and their H.264 profile.
    loaded.profile = QualityProfile::Low;
    assert(SavePlaybackPreferences(loaded) && LoadPlaybackPreferences().profile == QualityProfile::Low);
    const auto low = ResolvedPlaybackPreferences(loaded);
    assert(low.height == 720 && low.fps == 30 && low.mbps == 5 && low.priority == PlaybackPriority::Stable &&
           low.buffer_ms >= 60);
    loaded.profile = QualityProfile::Medium;
    assert(ResolvedPlaybackPreferences(loaded).height == 720 && ResolvedPlaybackPreferences(loaded).fps == 60);
    assert(OfferedH264Profile(QualityProfile::Low, H264Profile::High) == H264Profile::ConstrainedBaseline &&
           OfferedH264Profile(QualityProfile::Medium, H264Profile::ConstrainedBaseline) == H264Profile::Main &&
           OfferedH264Profile(QualityProfile::High, H264Profile::ConstrainedBaseline) == H264Profile::High &&
           OfferedH264Profile(QualityProfile::None, H264Profile::High) == H264Profile::High);
    // A file written before V0.1 (here with the former Ultra switch) starts
    // again on the automatic quality, its other choices kept.
    {
        std::ofstream file(directory / "playback_preferences.txt");
        file << "1080 20 0\n60 100 100 1 1 0 0 Auto - - 0 1 1 0 0 0 1 1 4\n";
    }
    const auto reset = LoadPlaybackPreferences();
    assert(reset.automatic && reset.profile == QualityProfile::None && reset.buffer_ms == 40 && reset.swap_ab &&
           reset.swap_xy);
    loaded.profile = QualityProfile::Ultra;
    assert(PlaybackDisplay(loaded).max_bitrate == 25'000'000 && PlaybackDisplay(loaded).start_bitrate == 25'000'000 &&
           PlaybackDisplay(loaded).min_bitrate == 15'000'000);

    // A file of an earlier version: one value swapped A/B and X/Y together.
    {
        std::ofstream file(directory / "playback_preferences.txt");
        file << "720 10 1\n30 100 40 1 1 0 0 Auto - - 0 1\n";
    }
    loaded = LoadPlaybackPreferences();
    assert(loaded.swap_ab && loaded.swap_xy && !loaded.invert_left_y && loaded.virtual_keyboard);
    // Files written before the on-screen controller show it, at 60 %.
    assert(loaded.touch_controls && loaded.touch_opacity == 60 && loaded.touch_size == 100 && loaded.touch_layout.empty());
    // Files of V1.0 end with the opacity: the usual size and layout.
    {
        std::ofstream file(directory / "playback_preferences.txt");
        file << "720 10 1\n30 100 40 1 1 0 0 Auto - - 0 1 0 0 0 0 1 0 0 1 1 40\n";
    }
    loaded = LoadPlaybackPreferences();
    assert(loaded.touch_controls && loaded.touch_opacity == 40 && loaded.touch_size == 100 && loaded.touch_layout.empty());
    std::filesystem::remove_all(directory);
}
