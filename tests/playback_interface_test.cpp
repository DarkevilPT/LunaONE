// SPDX-License-Identifier: GPL-3.0-only

#include "core/i18n.hpp"
#include "core/playback_preferences.hpp"
#include "input/controller_labels.hpp"
#include "stream/performance_overlay.hpp"
#include "input/menu_pair_filter.hpp"
#include "stream/audio/AudioReorderBuffer.hpp"
#include "stream/audio/PcmBuffer.hpp"
#include "stream/DecodeQueuePolicy.hpp"
#include "stream/launch_status.hpp"
#include "ui/device_qr.hpp"
#include "ui/library_sections.hpp"

#include <algorithm>
#include <cassert>
#include <cstdint>

int main()
{
    using namespace lunanx;
    for (const auto height : PlaybackHeights)
        for (const auto rate : PlaybackBitrates)
            for (const auto fps : PlaybackFrameRates)
                for (const auto priority : PlaybackPriorities)
                {
                    const auto request = PlaybackDisplay({height, rate, priority, fps});
                    assert(request.height == height && request.width == height * 16 / 9);
                    const auto ceiling = priority == PlaybackPriority::Stable
                        ? std::min(rate, StableBitrateCeilingMbps) : rate;
                    assert(request.fps == fps && request.max_bitrate == ceiling * 1'000'000u);
                    assert(request.min_bitrate <= request.start_bitrate && request.start_bitrate <= request.max_bitrate);
                }
    assert(!ValidPlaybackPreferences({1080, 42}));

    // Picture filter: the LunaNX and NxNow strengths, listed only by the
    // players that apply it, Standard by default.
    assert(PictureFilter(PlaybackFilter::Off).denoise == 0.0f && PictureFilter(PlaybackFilter::Off).sharpen == 0.0f);
    assert(PictureFilter(PlaybackFilter::Standard).denoise == 0.10f &&
           PictureFilter(PlaybackFilter::Standard).sharpen == 0.14f);
    assert(PictureFilter(PlaybackFilter::Strong).denoise == 0.13f && PictureFilter(PlaybackFilter::Strong).sharpen == 0.20f);
    const auto listed = PlaybackChoices(PlaybackPreferences{}, true, true);
    assert(listed.size() == PlaybackChoices(PlaybackPreferences{}).size() + 2);
    // The video optimization rows, last in the advanced settings under their
    // heading, each with a line that says what it does, both on at first.
    // The deblocking filter only where the decoder can skip it.
    {
        const auto tuned = PlaybackChoices(PlaybackPreferences{}, false, false, false, false, true, false, true, true);
        assert(tuned.size() == PlaybackChoices(PlaybackPreferences{}).size() + 2);
        const auto& deblock = tuned[tuned.size() - 2];
        const auto& low_delay = tuned.back();
        assert(deblock.title == Tr("Filtre de déblocage") && low_delay.title == Tr("Mode faible latence"));
        assert(deblock.section == PlaybackSection::Advanced && deblock.group == Tr("Optimisation vidéo") &&
               low_delay.group == deblock.group && !deblock.note.empty() && !low_delay.note.empty());
        assert(deblock.selected == 1 && low_delay.selected == 1);
        PlaybackPreferences changed;
        deblock.apply(changed, 0);
        low_delay.apply(changed, 0);
        assert(!changed.deblocking && !changed.low_delay);
        const auto latency_only = PlaybackChoices(PlaybackPreferences{}, false, false, false, false, true, false, true, false);
        assert(latency_only.size() == tuned.size() - 1 && latency_only.back().title == Tr("Mode faible latence") &&
               latency_only.back().group == Tr("Optimisation vidéo"));
        // Elsewhere, only the keyboard mode, the bitrate mode, the two
        // sensitivities, the controller without sticks and the on-screen
        // keyboard say what they do.
        const auto plain = PlaybackChoices(PlaybackPreferences{});
        const char* const sticks[] = {"Croix directionnelle pour joystick gauche", "A/B/X/Y pour joystick droit",
                                      "Select + A/B/X/Y pour joystick droit", "Select + L1/R1 pour L3/R3",
                                      "Select + croix directionnelle"};
        assert(std::ranges::count_if(plain, [](const auto& row) { return !row.note.empty(); }) == 12);
        for (const auto& row : plain)
            assert(row.note.empty() || row.title == Tr("Clavier en jeu") || row.title == Tr("Mode de débit") ||
                   row.title == Tr("Sensibilité des joysticks") || row.title == Tr("Sensibilité de la souris") ||
                   row.title == Tr("Clavier virtuel") || row.title == Tr("Taille du clavier virtuel") ||
                   row.title == Tr("Opacité du clavier virtuel") ||
                   std::ranges::any_of(sticks, [&](const char* title) { return row.title == Tr(title); }));
        // « Manette sans joysticks »: five rows in this order, right after
        // the buttons and sticks, each saying what it does, all off at first.
        {
            const auto first = std::ranges::find_if(plain, [&](const auto& choice) { return choice.title == Tr(sticks[0]); });
            assert(first != plain.end() && first != plain.begin() && std::prev(first)->group == Tr("Boutons et joysticks"));
            for (std::size_t i = 0; i < std::size(sticks); ++i)
            {
                const auto& row = *(first + static_cast<std::ptrdiff_t>(i));
                assert(row.title == Tr(sticks[i]) && row.section == PlaybackSection::Controller &&
                       row.group == Tr("Manette sans joysticks") && row.selected == 0 && !row.note.empty());
            }
            PlaybackPreferences value;
            for (std::size_t i = 0; i < std::size(sticks); ++i) (first + static_cast<std::ptrdiff_t>(i))->apply(value, 1);
            // A/B/X/Y and Select + A/B/X/Y as the right stick exclude each
            // other: the last one turned on stays.
            assert(value.dpad_as_stick && !value.face_buttons_stick && value.select_face_stick &&
                   value.select_stick_clicks && value.select_dpad);
            (first + 1)->apply(value, 1);
            assert(value.face_buttons_stick && !value.select_face_stick);
            (first + 1)->apply(value, 0);
            assert(!value.face_buttons_stick && !value.select_face_stick);
            assert(std::ranges::none_of(plain, [](const auto& choice) { return choice.section == PlaybackSection::Advanced &&
                                                                               choice.title.find("A/B/X/Y") != std::string::npos; }));
        }
        // The sensitivities: 25 to 200 %, 100 % at first, the mouse's only
        // with the keyboard and mouse in game.
        for (const char* title : {"Sensibilité des joysticks", "Sensibilité de la souris"})
        {
            const auto row = std::ranges::find_if(plain, [&](const auto& choice) { return choice.title == Tr(title); });
            assert(row != plain.end() && row->labels.size() == 8 && row->labels.front() == "25 %" &&
                   row->labels.back() == "200 %" && row->labels[static_cast<std::size_t>(row->selected)] == "100 %");
            PlaybackPreferences slow;
            row->apply(slow, 0);
            assert((slow.stick_sensitivity == 25) != (slow.mouse_sensitivity == 25) && ValidPlaybackPreferences(slow));
        }
        assert(std::ranges::none_of(PlaybackChoices(PlaybackPreferences{}, false, false, false, false, true, false, false, false, false),
                                    [](const auto& row) { return row.title == Tr("Sensibilité de la souris"); }));
        assert(!ValidPlaybackPreferences({.mouse_sensitivity = 30}) && !ValidPlaybackPreferences({.stick_sensitivity = 0}));
    }
    const auto filter_row = std::ranges::find_if(listed, [](const auto& row) { return row.title == Tr("Filtre d’image"); });
    assert(filter_row != listed.end() && filter_row->labels.size() == 3 && filter_row->selected == 1);
    PlaybackPreferences strong;
    filter_row->apply(strong, 2);
    assert(strong.filter == PlaybackFilter::Strong && ValidPlaybackPreferences(strong));
    assert(!ValidPlaybackPreferences({.filter = static_cast<PlaybackFilter>(7)}));
    assert(PlaybackDisplay({1080, 42}).height == 1080);
    assert(PlaybackDisplay({1080, 20, PlaybackPriority::Maximum, 30}).fps == 30);
    const auto maximum = PlaybackDisplay({1080, 20, PlaybackPriority::Maximum, 60});
    assert(maximum.fps == 60 && maximum.start_bitrate == maximum.max_bitrate);
    // Without a raised floor Luna stays near 6 Mbit/s: « Qualité maximale »
    // chosen by hand asks for 60 % of the ceiling, at most 15 Mbit/s.
    assert(maximum.min_bitrate == 12'000'000);
    assert(PlaybackDisplay({1080, 25, PlaybackPriority::Maximum, 60}).min_bitrate == 15'000'000);
    assert(PlaybackDisplay({720, 10, PlaybackPriority::Maximum, 60}).min_bitrate == 6'000'000);
    // A raised floor made the sender queue pictures over Wi-Fi: the other
    // modes keep it low.
    assert(PlaybackDisplay({1080, 20, PlaybackPriority::Automatic, 60}).min_bitrate == 4'000'000);
    assert(PlaybackDisplay({1080, 25, PlaybackPriority::Stable, 60}).min_bitrate == 4'000'000);
    {
        PlaybackPreferences high;
        high.profile = QualityProfile::High;
        assert(PlaybackDisplay(high).min_bitrate == 4'000'000);
        high.profile = QualityProfile::Ultra;
        assert(PlaybackDisplay(high).min_bitrate == 15'000'000);
    }
    // The keyboard mode: as a controller unless the game accepts a keyboard
    // and a mouse, or as the setting chooses.
    assert(KeyboardAsController(KeyboardMode::Automatic, {}));
    assert(KeyboardAsController(KeyboardMode::Automatic, {"CONTROLLER"}));
    assert(!KeyboardAsController(KeyboardMode::Automatic, {"CONTROLLER", "MOUSE_AND_KEYBOARD"}));
    assert(KeyboardAsController(KeyboardMode::Controller, {"MOUSE_AND_KEYBOARD"}));
    assert(!KeyboardAsController(KeyboardMode::KeyboardMouse, {"CONTROLLER"}));
    const auto encoded = input::EncodeDisplayRequest(PlaybackDisplay({1080, 20}));
    const std::string message(encoded.begin(), encoded.end());
    assert(message.find("dynamic-downsampling") == std::string::npos);
    auto downsampling = PlaybackDisplay({1080, 20});
    downsampling.dynamic_downsampling = true;
    const auto announced = input::EncodeDisplayRequest(downsampling);
    const std::string with_profile(announced.begin(), announced.end());
    // Field 5 (wire type 2) carries the profile name, as LunaNX sends it.
    assert(with_profile.find(std::string("\x2a\x14") + "dynamic-downsampling") != std::string::npos);
    assert(with_profile.size() == message.size() + 22);
    // Controller options: each swap is separate, the left stick Y axis flips.
    input::GamepadState face{static_cast<std::uint16_t>(input::kA | input::kX | input::kStart)};
    face.left_y = 1200;
    face.right_y = 900;
    const auto ab = input::ApplyControllerOptions(face, {true, false, false});
    assert(ab.buttons == (input::kB | input::kX | input::kStart) && ab.left_y == 1200);
    const auto xy = input::ApplyControllerOptions(face, {false, true, false});
    assert(xy.buttons == (input::kA | input::kY | input::kStart));
    const auto inverted = input::ApplyControllerOptions(face, {true, true, true});
    assert(inverted.buttons == (input::kB | input::kY | input::kStart) && inverted.left_y == -1200 &&
           inverted.right_y == 900);
    face.left_y = -32768;
    assert(input::ApplyControllerOptions(face, {false, false, true}).left_y == 32767);
    assert(input::ApplyControllerOptions(face, {}) == face);
    // The D-pad as the left stick: straight, diagonal, and a stick pushed further wins.
    {
        input::GamepadState pad;
        pad.buttons = input::kDpadUp | input::kA;
        auto moved = input::ApplyControllerOptions(pad, {false, false, false, true});
        assert(moved.left_y == 32767 && moved.left_x == 0 && moved.buttons == input::kA);
        pad.buttons = input::kDpadLeft | input::kDpadDown;
        moved = input::ApplyControllerOptions(pad, {false, false, false, true});
        assert(moved.left_x == -23170 && moved.left_y == -23170 && moved.buttons == 0);
        pad.buttons = input::kDpadRight;
        pad.left_x = 0;
        pad.left_y = 32767;
        pad.right_x = 1234;
        moved = input::ApplyControllerOptions(pad, {false, false, false, true});
        assert(moved.left_x == 32767 && moved.left_y == 0 && moved.right_x == 1234);
        pad.buttons = input::kDpadRight;
        pad.left_x = -32767;
        pad.left_y = -32767;
        moved = input::ApplyControllerOptions(pad, {false, false, false, true});
        assert(moved.left_x == -32767 && moved.left_y == -32767 && moved.buttons == 0);
        // Off: the D-pad stays a D-pad.
        assert(input::ApplyControllerOptions(pad, {}).buttons == input::kDpadRight);
        // The sensitivity scales both sticks, held at the edge, and leaves
        // the D-pad pushed all the way.
        pad = {};
        pad.left_x = 20000;
        pad.left_y = -32768;
        pad.right_x = -1000;
        pad.right_y = 400;
        moved = input::ApplyControllerOptions(pad, {.stick_percent = 50});
        assert(moved.left_x == 10000 && moved.left_y == -16384 && moved.right_x == -500 && moved.right_y == 200);
        moved = input::ApplyControllerOptions(pad, {.stick_percent = 200});
        assert(moved.left_x == 32767 && moved.left_y == -32768 && moved.right_x == -2000 && moved.right_y == 800);
        pad = {input::kDpadUp};
        assert(input::ApplyControllerOptions(pad, {.dpad_as_left_stick = true, .stick_percent = 25}).left_y == 32767);
    }

    // Automatic mode: the device screen picks the stream, capped at 1080p.
    PlaybackPreferences automatic_mode;
    automatic_mode.automatic = true;
    automatic_mode.height = 720;
    automatic_mode.mbps = 5;
    const auto unknown = PlaybackDisplay(automatic_mode);
    assert(unknown.height == 1080 && unknown.fps == 30 && unknown.max_bitrate == 25'000'000 &&
           unknown.start_bitrate == unknown.max_bitrate);
    // The automatic mode uses « Qualité maximale » but keeps the low floor.
    assert(unknown.min_bitrate == 4'000'000);
    // 1080p at 30 FPS by default, even on a 120 Hz screen; 720p at 30 FPS on
    // a small one.
    SetDeviceDisplay({1964, 120});
    assert(PlaybackDisplay(automatic_mode).height == 1080 && PlaybackDisplay(automatic_mode).fps == 30);
    SetDeviceDisplay({768, 60});
    assert(PlaybackDisplay(automatic_mode).height == 720 && PlaybackDisplay(automatic_mode).fps == 30);
    SetDeviceDisplay({2160, 30});
    assert(PlaybackDisplay(automatic_mode).height == 1080 && PlaybackDisplay(automatic_mode).fps == 30);
    // A custom choice keeps its own values whatever the screen.
    automatic_mode.automatic = false;
    assert(PlaybackDisplay(automatic_mode).height == 720 && PlaybackDisplay(automatic_mode).max_bitrate == 5'000'000);
    SetDeviceDisplay({});

    // Settings rows: changing a video row leaves the automatic mode and keeps
    // the values it was using; « Automatique » brings it back.
    PlaybackPreferences rows_settings;
    rows_settings.automatic = true;
    const auto rows = PlaybackChoices(rows_settings, true, true, true);
    const auto row = [&](const char* title) {
        const auto found = std::ranges::find_if(rows, [&](const auto& choice) { return choice.title == Tr(title); });
        assert(found != rows.end());
        return *found;
    };
    assert(row("Intervertir A/B").section == PlaybackSection::Controller);
    assert(row("Résolution").section == PlaybackSection::Advanced && row("Résolution").labels[row("Résolution").selected] == "1080p");
    assert(row("Profil de qualité").selected == 0 && row("Affichage").section == PlaybackSection::General &&
           row("Profil de qualité").section == PlaybackSection::General && row("Profil de qualité").labels.size() == 6);
    // The on-screen controller rows only on touch screens.
    assert(std::ranges::none_of(rows, [](const auto& choice) { return choice.title == Tr("Manette tactile"); }));
    {
        const auto touch_rows = PlaybackChoices(rows_settings, false, false, false, true);
        const auto opacity = std::ranges::find_if(touch_rows, [](const auto& choice) {
            return choice.title == Tr("Opacité de la manette tactile");
        });
        assert(opacity != touch_rows.end() && opacity->section == PlaybackSection::Controller);
        assert(opacity->labels.size() == 7 && opacity->labels[opacity->selected] == "60 %");
        auto lighter = rows_settings;
        opacity->apply(lighter, 0);
        assert(lighter.touch_opacity == 5);
        const auto shown = std::ranges::find_if(touch_rows, [](const auto& choice) {
            return choice.title == Tr("Manette tactile");
        });
        assert(shown != touch_rows.end() && shown->selected == 1);
        // Its « ABC » button can be hidden on its own.
        const auto button = std::ranges::find_if(touch_rows, [](const auto& choice) {
            return choice.title == Tr("Bouton du clavier virtuel");
        });
        assert(button != touch_rows.end() && button->selected == 1 && button->section == PlaybackSection::Controller);
        auto hidden = rows_settings;
        button->apply(hidden, 0);
        assert(!hidden.keyboard_button && hidden.virtual_keyboard == rows_settings.virtual_keyboard);
        assert(std::ranges::none_of(PlaybackChoices(rows_settings), [](const auto& choice) {
            return choice.title == Tr("Bouton du clavier virtuel");
        }));
        // The opacity of show/hide, from 0 % (« ABC »'s is set in the editor).
        {
            const auto row = std::ranges::find_if(touch_rows, [&](const auto& choice) {
                return choice.title == Tr("Opacité du bouton Manette");
            });
            assert(row != touch_rows.end() && row->labels.size() == 8 && row->labels.front() == "0 %" &&
                   row->labels[row->selected] == "60 %");
            auto faded = rows_settings;
            row->apply(faded, 0);
            assert(faded.touch_toggle_opacity == 0 && faded.keyboard_button_opacity == 60);
            assert(std::ranges::none_of(touch_rows, [](const auto& choice) {
                return choice.title == "Opacité du bouton Clavier";
            }));
        }
        // The on-screen keyboard: its size from 40 %, its opacity from 20 %,
        // its place back to the usual one.
        {
            const auto find = [&](const char* title) {
                const auto row = std::ranges::find_if(touch_rows, [&](const auto& c) { return c.title == Tr(title); });
                assert(row != touch_rows.end() && row->group == Tr("Clavier virtuel"));
                return *row;
            };
            const auto size = find("Taille du clavier virtuel");
            assert(size.labels.front() == "40 %" && size.labels[size.selected] == "100 %");
            const auto opacity = find("Opacité du clavier virtuel");
            assert(opacity.labels.front() == "20 %" && opacity.labels.size() == 9);
            auto moved = rows_settings;
            moved.keyboard_x = 10;
            moved.keyboard_y = 20;
            const auto moved_rows = PlaybackChoices(moved);
            const auto place = std::ranges::find_if(moved_rows, [](const auto& c) {
                return c.title == Tr("Position du clavier virtuel");
            });
            assert(place->selected == 1);
            place->apply(moved, 0);
            assert(moved.keyboard_x == 50 && moved.keyboard_y == 100);
            assert(find("Position du clavier virtuel").selected == 0);
        }
        const auto size = std::ranges::find_if(touch_rows, [](const auto& choice) {
            return choice.title == Tr("Taille de la manette tactile");
        });
        assert(size != touch_rows.end() && size->labels[size->selected] == "100 %" && size->labels.front() == "20 %");
        auto smaller = rows_settings;
        size->apply(smaller, 5);
        assert(smaller.touch_size == 70);
        // The layout row: back to the usual one forgets the editor's choices.
        auto custom = rows_settings;
        custom.touch_layout = "w-dpad=2100,4500,120";
        const auto custom_rows = PlaybackChoices(custom, false, false, false, true);
        const auto layout = std::ranges::find_if(custom_rows, [](const auto& choice) {
            return choice.title == Tr("Disposition de la manette tactile");
        });
        assert(layout != custom_rows.end() && layout->selected == 1 && layout->labels.size() == 2);
        layout->apply(custom, 1);
        assert(!custom.touch_layout.empty());
        layout->apply(custom, 0);
        assert(custom.touch_layout.empty());
    }
    auto changed = rows_settings;
    row("Images par seconde").apply(changed, 1);
    assert(!changed.automatic && changed.fps == 60 && changed.height == 1080 && changed.mbps == 25 &&
           changed.priority == PlaybackPriority::Maximum);
    row("Profil de qualité").apply(changed, 0);
    assert(changed.automatic);
    // A profile, then a technical row: back to custom values.
    row("Profil de qualité").apply(changed, 2);
    assert(changed.profile == QualityProfile::Medium && !changed.automatic);
    row("Résolution").apply(changed, 1);
    assert(changed.profile == QualityProfile::None && changed.height == 1080 && changed.fps == 60 && changed.mbps == 10);
    row("Profil de qualité").apply(changed, 0);
    assert(changed.automatic && changed.profile == QualityProfile::None);
    row("Inverser l’axe Y du joystick gauche").apply(changed, 1);
    assert(changed.invert_left_y && ValidPlaybackPreferences(changed));
    assert(row("Clavier virtuel").section == PlaybackSection::Controller &&
           row("Clavier virtuel").selected == 1);
    row("Clavier virtuel").apply(changed, 0);
    assert(!changed.virtual_keyboard);
    assert(PlaybackChoices(rows_settings).size() + 3 == rows.size());

    // Button names follow the controller in hand.
    using input::ControllerFamily;
    assert(input::ControllerFamilyFromName("DualSense Wireless Controller") == ControllerFamily::PlayStation);
    assert(input::ControllerFamilyFromName("Pro Controller") == ControllerFamily::Nintendo);
    assert(input::ControllerFamilyFromName("Xbox Wireless Controller") == ControllerFamily::Xbox);
    assert(input::ControllerFamilyFromVendor(0x054c) == ControllerFamily::PlayStation);
    assert(input::ExitChordName(ControllerFamily::Xbox) == "View + ☰ (5 s)");
    assert(input::ExitChordName(ControllerFamily::PlayStation) == "Share + Options (5 s)");
    assert(input::ExitChordName(ControllerFamily::Nintendo) == "(−) + (+) (5 s)");
    assert(input::OverlayChordName(ControllerFamily::Xbox) == "LB + RB + View");
    assert(input::OverlayChordName(ControllerFamily::PlayStation) == "L1 + R1 + Share");
    assert(input::OverlayChordName(ControllerFamily::Nintendo) == "L + R + (−)");
    assert(input::KeyboardChordName(ControllerFamily::Xbox) == "View + ☰");
    assert(input::KeyboardChordName(ControllerFamily::PlayStation) == "Share + Options");
    assert(input::KeyboardChordName(ControllerFamily::Nintendo) == "(−) + (+)");
    assert(input::PadButtonName(ControllerFamily::PlayStation, input::PadButton::A) == "✕");
    assert(Tr("Infos techniques en jeu") != "" && TrFormat("Quitter une partie : {}", {"LS + RS + RB"}).find("RB") != std::string::npos);
    assert(LaunchStage("Preparing WebRTC and measuring Luna regions") == 1);
    assert(LaunchStage("Requesting a Luna game session") == 2);
    assert(LaunchStage("WebRTC completed") == 3);
    assert(LaunchPulseIndex(std::chrono::milliseconds(0)) == 0);
    assert(LaunchPulseIndex(std::chrono::milliseconds(200)) == 1);
    assert(LaunchPulseIndex(std::chrono::milliseconds(400)) == 2);
    assert(LaunchPulseIndex(std::chrono::milliseconds(600)) == 0);

    using namespace std::chrono_literals;
    const auto start = audio::AudioReorderBuffer::Clock::time_point{};
    audio::AudioReorderBuffer jitter(20ms);
    const std::array<std::uint8_t, 1> packet{42};
    std::vector<std::uint16_t> heard;
    const auto deliver = [&](auto bytes, auto sequence) {
        assert(bytes[0] == 42);
        heard.push_back(sequence);
    };
    jitter.Submit(packet, 65534, start, deliver);
    jitter.Submit(packet, 0, start + 5ms, deliver);
    jitter.Tick(start + 22ms, deliver);
    assert(heard.size() == 1);
    jitter.Submit(packet, 65535, start + 23ms, deliver);
    assert((heard == std::vector<std::uint16_t>{65534, 65535, 0}));
    jitter.Submit(packet, 2, start + 30ms, deliver);
    jitter.Tick(start + 50ms, deliver);
    jitter.Submit(packet, 1, start + 51ms, deliver);
    assert((heard == std::vector<std::uint16_t>{65534, 65535, 0, 2}));

    assert(video::MaximumBurstAccessUnits(60) >= 10);
    assert(video::MaximumBurstAccessUnits(30) >= 6);
    const std::array<std::uint8_t, 6> idr{0, 0, 0, 1, 0x65, 0xff};
    assert(video::IsH264Keyframe(idr));

    jitter.Submit(packet, 4, start + 60ms, deliver);
    jitter.Submit(packet, 6, start + 61ms, deliver);
    jitter.Tick(start + 81ms, deliver);
    assert((heard == std::vector<std::uint16_t>{65534, 65535, 0, 2, 4, 6}));

    jitter.Submit(packet, 8, start + 100ms, deliver, packet);
    jitter.Tick(start + 120ms, deliver);
    assert(heard[heard.size() - 2] == 7 && heard.back() == 8 && jitter.RedRepairs() == 1);
    jitter.Submit(packet, 9, start + 130ms, deliver, packet);
    assert(heard.back() == 9 && jitter.RedRepairs() == 1);

    audio::PcmBuffer pcm(30);
    std::array<std::int16_t, 960> block;
    block.fill(99);
    std::array<std::int16_t, 960> output{};
    pcm.Submit(block);
    assert(pcm.Render(output) == 0 && output.front() == 0);
    pcm.Submit(block);
    pcm.Submit(block);
    for (int i = 0; i < 3; ++i)
        assert(pcm.Render(output) == output.size() && output.front() == 99);
    assert(pcm.Render(output) == 0 && pcm.Underruns() == 1);
    pcm.Submit(block);
    assert(pcm.Render(output) == 0 && pcm.Underruns() == 1);
    // After an underrun, half of the 30 ms target is enough to resume, and
    // playback fades in from the silence instead of clicking back.
    pcm.Submit(block);
    assert(pcm.Render(output) == output.size() && output.front() == 0 && output[1] == 0);
    assert(output[64] > 0 && output[64] < 99 && output[128] == 99 && output.back() == 99);

    for (int i = 0; i < 3; ++i) pcm.Render(output);
    assert(pcm.Underruns() == 2 && pcm.TargetMs() == 50);
    for (int i = 0; i < 20; ++i) pcm.Submit(block);
    // A burst is kept: playback needs it to get through the next stall.
    assert(pcm.Render(output) == output.size() && pcm.TrimmedFrames() == 0);
    // Latency that stays above the target for a whole second is trimmed.
    for (int i = 0; i < 100; ++i)
    {
        pcm.Submit(block);
        assert(pcm.Render(output) == output.size());
    }
    assert(pcm.TrimmedFrames() > 0);
    // A stall right after a burst is then bridged without an underrun.
    pcm.Submit(block);
    for (int i = 0; i < 20; ++i) pcm.Submit(block);
    const auto underruns = pcm.Underruns();
    for (int i = 0; i < 20; ++i)
        assert(pcm.Render(output) == output.size());
    assert(pcm.Underruns() == underruns);

    // A long stall then its burst overflows the buffer: playback jumps once
    // to the newest audio, and both joins are smooth instead of clicking.
    {
        audio::PcmBuffer burst(30);
        for (int i = 0; i < 40; ++i) burst.Submit(block);
        assert(burst.Dropped() == 6);
        std::vector<std::int16_t> heard_pcm;
        assert(burst.Render(output) == output.size());
        heard_pcm.insert(heard_pcm.end(), output.begin(), output.end());
        std::array<std::int16_t, 960> other;
        other.fill(-99);
        burst.Submit(other);
        // Only the target and the new packet are left: 40 ms.
        for (int i = 0; i < 4; ++i)
        {
            assert(burst.Render(output) == output.size());
            heard_pcm.insert(heard_pcm.end(), output.begin(), output.end());
        }
        assert(heard_pcm.back() == -99 && burst.Render(output) == 0);
        for (std::size_t i = 2; i < heard_pcm.size(); ++i)
            assert(std::abs(heard_pcm[i] - heard_pcm[i - 2]) <= 4);
    }

    const auto stable =PlaybackDisplay({1080, 25, PlaybackPriority::Stable});
    assert(stable.start_bitrate == 6'500'000 && stable.max_bitrate == 10'000'000);
    const auto automatic = PlaybackDisplay({720, 25, PlaybackPriority::Automatic, 30});
    assert(automatic.start_bitrate == 15'000'000 && automatic.max_bitrate == 25'000'000);

    SetUiLanguageForMarket("");
    assert(UiLanguage() == "en" && Tr("Créer un code") == "Create a code");
    SetUiLanguageForMarket("pl");
    assert(UiLanguage() == "pl" && Tr("Créer un code") == "Utwórz kod");
    SetUiLanguageForMarket("fr");
    assert(UiLanguage() == "fr" && Tr("Créer un code") == "Créer un code");

    const auto qr = ui::MakeDeviceQr("https://www.amazon.fr/code");
    assert(qr.size > 28 && qr.dark.size() == static_cast<std::size_t>(qr.size * qr.size));
    assert(qr.dark[4 * qr.size + 4]);
    for (int y = 0; y < qr.size; ++y)
        for (int x = 0; x < qr.size; ++x)
            if (x < 4 || y < 4 || x >= qr.size - 4 || y >= qr.size - 4)
                assert(qr.dark[y * qr.size + x] == 0);
    assert(ui::MakeDeviceQr("http://insecure").size == 0);

    // LB + RB + View: the technical info, the three kept from the game until
    // let go. View + Menu held 5 seconds: leave once; they still reach the
    // session, which opens the keyboard when they are let go sooner.
    {
        using OverlayClock = PerformanceOverlay::Clock;
        const auto t0 = OverlayClock::time_point {} + std::chrono::hours(1);
        PerformanceOverlay overlay;
        input::GamepadState pad{};
        pad.buttons = input::kLeftShoulder | input::kRightShoulder;
        assert(overlay.Update(pad, t0).buttons == pad.buttons && !overlay.Visible());
        pad.buttons = input::kLeftShoulder | input::kRightShoulder | input::kBack | input::kA;
        assert(overlay.Update(pad, t0).buttons == input::kA && overlay.Visible());
        pad.buttons = input::kLeftShoulder;
        assert(overlay.Update(pad, t0).buttons == 0 && overlay.Visible());
        assert(overlay.Update({}, t0).buttons == 0);
        pad.buttons = input::kBack;
        assert(overlay.Update(pad, t0).buttons == input::kBack && overlay.Visible());
        overlay.Update({}, t0);
        // Again: hidden.
        pad.buttons = input::kLeftShoulder | input::kRightShoulder | input::kBack;
        assert(overlay.Update(pad, t0).buttons == 0 && !overlay.Visible());
        overlay.Update({}, t0);
        // View + Menu: through, and a leave after 5 seconds only, once.
        pad.buttons = input::kBack | input::kStart;
        assert(overlay.Update(pad, t0 + std::chrono::seconds(10)).buttons == pad.buttons && !overlay.Visible());
        assert(!overlay.TakeLeave(t0 + std::chrono::milliseconds(14900)));
        assert(overlay.TakeLeave(t0 + std::chrono::seconds(15)) && !overlay.Visible());
        assert(!overlay.TakeLeave(t0 + std::chrono::seconds(16)));
        assert(overlay.Update(pad, t0 + std::chrono::seconds(16)).buttons == pad.buttons);
        assert(!overlay.TakeLeave(t0 + std::chrono::seconds(30)));
        // Let go before 5 seconds: no leave.
        overlay.Update({}, t0 + std::chrono::seconds(31));
        overlay.Update(pad, t0 + std::chrono::seconds(32));
        overlay.Update({}, t0 + std::chrono::seconds(36));
        assert(!overlay.TakeLeave(t0 + std::chrono::seconds(40)));
    }

    // View and Menu wait for each other before reaching the game: together,
    // never; alone, a moment late, or as a short tap when let go sooner.
    {
        using input::MenuPairFilter;
        const auto t0 = MenuPairFilter::Clock::time_point {} + std::chrono::hours(1);
        const auto ms = [&](int n) { return t0 + std::chrono::milliseconds(n); };
        MenuPairFilter filter;
        const std::uint16_t menu = input::kStart, view = input::kBack, a = input::kA;
        assert(filter.Filter(menu | a, ms(0), false) == a && filter.Waiting());
        assert(filter.Filter(menu | a, ms(50), false) == a);
        assert(filter.Filter(menu, ms(100), false) == menu && !filter.Waiting());
        assert(filter.Filter(0, ms(200), false) == 0);
        // A tap.
        assert(filter.Filter(view, ms(300), false) == 0);
        assert(filter.Filter(0, ms(330), false) == view && filter.Waiting());
        assert(filter.Filter(0, ms(400), false) == 0 && !filter.Waiting());
        // Together: never, until both are up.
        assert(filter.Filter(view, ms(500), false) == 0);
        assert(filter.Filter(view | menu, ms(540), false) == 0 && !filter.Waiting());
        assert(filter.Filter(menu, ms(2000), false) == 0);
        assert(filter.Filter(0, ms(2100), false) == 0);
        assert(filter.Filter(0, ms(2200), false) == 0);
        // Pressed while captured (the keyboard open): never.
        assert(filter.Filter(view, ms(3000), true) == 0);
        assert(filter.Filter(view, ms(3200), false) == 0);
        assert(filter.Filter(0, ms(3300), false) == 0 && !filter.Waiting());
    }

    luna::Game hero; hero.title = "Featured"; hero.asin = "1"; hero.image_landscape = "cover";
    luna::Game first; first.title = "Ranking"; first.asin = "2";
    std::vector<luna::Shelf> shelves{{"Suggestions", "FEATURED_ROW", {hero}}, {"Top", "RANKINGS_ROW", {first, first}}};
    const auto top = ui::LibraryGames(ui::LibrarySection::Top, shelves, {first, hero});
    assert(top.size() == 1 && top.front().asin == first.asin);
    assert(ui::LibraryGames(ui::LibrarySection::All, shelves, {first, hero}).front().asin == hero.asin);
    auto premium = first;
    premium.premium_only = true;
    // All the games: the included ones first, the locked ones after.
    const auto included = ui::LibraryGames(ui::LibrarySection::All, shelves, {premium, hero}, luna::AccountPlan::Standard);
    assert(included.size() == 2 && included.front().asin == hero.asin && included.back().premium_only);
    const auto upgrades = ui::LibraryGames(ui::LibrarySection::Premium, shelves, {premium, hero}, luna::AccountPlan::Premium);
    assert(upgrades.size() == 1 && upgrades.front().asin == first.asin);
}
