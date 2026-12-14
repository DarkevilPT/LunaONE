// SPDX-License-Identifier: GPL-3.0-only
// The on-screen keyboard over an Android game, or over the library's search:
// ui::PaintGameKeyboard draws into a RecordingCanvas that GameKeyboardView
// replays on its canvas. A finger (or a click) on a key types it, − and +
// change its size and opacity, held 3 s beside the keys it moves the keyboard.
#include "player.hpp"
#include "recording_canvas.hpp"

#include "core/i18n.hpp"
#include "core/playback_preferences.hpp"
#include "input/controller_labels.hpp"
#include "ui/game_keyboard.hpp"

#include <jni.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace
{
lunaone::android::RecordingCanvas recorded;

// The library's search on the TV: the same keyboard, outside a game, typing
// into the search instead of a game (under search_mutex).
std::mutex search_mutex;
std::unique_ptr<lunanx::ui::GameKeyboard> search;
std::string search_text;
bool search_capture = false, search_submitted = false;
std::uint64_t search_changes = 0;
// Its revisions, apart from the game's.
constexpr std::uint64_t kSearchRevisions = 1ull << 40;

void ApplyTyped(const std::vector<lunanx::ui::TypedKey>& typed)
{
    for (const auto& key : typed)
    {
        ++search_changes;
        if (key.key == "Enter")
        {
            search_submitted = true;
            if (search) search->Close();
            return;
        }
        if (key.key != "Backspace") search_text += key.key;
        else if (!search_text.empty()) lunanx::ui::VirtualKeyboard::Backspace(search_text);
        // Delete once the field is empty: the keyboard hides.
        else if (search) search->Close();
    }
}

// Its size, opacity or place changed: kept in the settings.
void KeepLook()
{
    if (!search || !search->TakeLookChanged()) return;
    const auto look = search->Look();
    try
    {
        auto preferences = lunanx::LoadPlaybackPreferences();
        preferences.keyboard_size = look.size;
        preferences.keyboard_opacity = look.opacity;
        preferences.keyboard_x = look.x;
        preferences.keyboard_y = look.y;
        lunanx::SavePlaybackPreferences(preferences);
    }
    catch (const std::exception&)
    {
    }
}

std::uint64_t SearchRevision()
{
    std::lock_guard lock(search_mutex);
    if (!search) return kSearchRevisions;
    // Asked each frame: a finger held long enough picks it up, a value just
    // changed gives way to the hint.
    search->Hold(std::chrono::steady_clock::now());
    return kSearchRevisions + search->Revision() + search_changes;
}
} // namespace

extern "C" JNIEXPORT jlong JNICALL Java_app_lunacore_android_GameKeyboardView_nativeRevision(JNIEnv*, jclass)
{
    if (!lunaone::android::PlayingGame()) return static_cast<jlong>(SearchRevision());
    return static_cast<jlong>(lunaone::android::GameKeyboardRevision());
}

// Draws the keyboard for a view of width × height pixels; false when it is closed.
extern "C" JNIEXPORT jboolean JNICALL Java_app_lunacore_android_GameKeyboardView_nativePaint(
    JNIEnv* env, jclass, jfloat width, jfloat height, jfloat max_unit, jint vendor)
{
    recorded = lunaone::android::RecordingCanvas(env);
    const auto family = lunanx::input::ControllerFamilyFromVendor(static_cast<unsigned>(vendor));
    std::optional<lunanx::ui::GameKeyboardView> keyboard;
    if (lunaone::android::PlayingGame())
    {
        keyboard = lunaone::android::GameKeyboard(family);
    }
    else
    {
        std::lock_guard lock(search_mutex);
        if (search && search->Open())
        {
            const auto preferences = lunanx::LoadPlaybackPreferences();
            keyboard = search->View(family, preferences.swap_ab, preferences.swap_xy);
            keyboard->text = search_text;
        }
    }
    if (!keyboard)
    {
        recorded.Detach();
        return JNI_FALSE;
    }
    lunanx::ui::PaintGameKeyboard(recorded, *keyboard, width, height, max_unit);
    recorded.Detach();
    return JNI_TRUE;
}

extern "C" JNIEXPORT jintArray JNICALL Java_app_lunacore_android_GameKeyboardView_nativeItems(JNIEnv* env, jclass)
{
    return recorded.ItemArray(env);
}

extern "C" JNIEXPORT jobjectArray JNICALL Java_app_lunacore_android_GameKeyboardView_nativeTexts(JNIEnv* env, jclass)
{
    return recorded.TextArray(env);
}

// phase: 0 a finger lands (true when on the keyboard), 1 it moves, 2 it
// lifts, 3 the system took it.
extern "C" JNIEXPORT jboolean JNICALL Java_app_lunacore_android_GameKeyboardView_nativeTouch(
    JNIEnv*, jclass, jint phase, jlong finger, jfloat x, jfloat y, jfloat width, jfloat height, jfloat max_unit)
{
    if (lunaone::android::PlayingGame())
        return lunaone::android::TouchGameKeyboard(phase, static_cast<std::uint64_t>(finger), x, y, width, height,
                                                   max_unit)
                   ? JNI_TRUE
                   : JNI_FALSE;
    std::lock_guard lock(search_mutex);
    if (!search) return JNI_FALSE;
    std::vector<lunanx::ui::TypedKey> typed;
    bool hit = true;
    switch (phase & 3)
    {
    case 0:
        hit = search->TouchDown(static_cast<std::uint64_t>(finger), x, y, width, height, max_unit,
                                std::chrono::steady_clock::now(), typed);
        break;
    case 1: search->TouchMove(static_cast<std::uint64_t>(finger), x, y, width, height, max_unit); break;
    case 2: search->TouchUp(static_cast<std::uint64_t>(finger), x, y, width, height, max_unit); break;
    default: search->TouchCancel(static_cast<std::uint64_t>(finger)); break;
    }
    ApplyTyped(typed);
    KeepLook();
    return hit ? JNI_TRUE : JNI_FALSE;
}

// The library's search: opens the keyboard with the text so far, or closes it.
extern "C" JNIEXPORT void JNICALL Java_app_lunacore_android_MainActivity_nativeSearchKeyboard(JNIEnv* env, jclass,
                                                                                             jboolean open, jstring text)
{
    std::lock_guard lock(search_mutex);
    if (!open)
    {
        search.reset();
        search_capture = search_submitted = false;
        return;
    }
    const char* chars = text ? env->GetStringUTFChars(text, nullptr) : nullptr;
    search_text = chars ? chars : "";
    if (chars) env->ReleaseStringUTFChars(text, chars);
    search_submitted = false;
    try
    {
        const auto preferences = lunanx::LoadPlaybackPreferences();
        search = std::make_unique<lunanx::ui::GameKeyboard>(lunanx::UiLanguage());
        search->SetLook({preferences.keyboard_size, preferences.keyboard_opacity, preferences.keyboard_x,
                         preferences.keyboard_y});
    }
    catch (const std::exception&)
    {
        search = std::make_unique<lunanx::ui::GameKeyboard>(lunanx::UiLanguage());
    }
    // Opened by buttons still held: it waits until they are let go.
    search->Toggle();
    search_capture = true;
    ++search_changes;
}

// The controller as Android reports it (A and B already as the player set
// them): true while the keyboard has it.
extern "C" JNIEXPORT jboolean JNICALL Java_app_lunacore_android_MainActivity_nativeSearchPad(
    JNIEnv*, jclass, jint buttons, jint left_trigger, jint right_trigger, jint left_x, jint left_y)
{
    std::lock_guard lock(search_mutex);
    if (!search) return JNI_FALSE;
    lunanx::input::GamepadState pad;
    pad.buttons = static_cast<std::uint16_t>(buttons);
    pad.left_trigger = static_cast<std::uint8_t>(std::clamp(left_trigger, 0, 255));
    pad.right_trigger = static_cast<std::uint8_t>(std::clamp(right_trigger, 0, 255));
    pad.left_x = static_cast<std::int16_t>(std::clamp(left_x, -32768, 32767));
    pad.left_y = static_cast<std::int16_t>(std::clamp(left_y, -32768, 32767));
    bool swap_xy = false;
    try { swap_xy = lunanx::LoadPlaybackPreferences().swap_xy; }
    catch (const std::exception&) {}
    std::vector<lunanx::ui::TypedKey> typed;
    search_capture = search->Update(lunanx::input::ApplyControllerOptions(pad, {false, swap_xy}),
                                    std::chrono::steady_clock::now(), typed);
    ApplyTyped(typed);
    KeepLook();
    return search_capture ? JNI_TRUE : JNI_FALSE;
}

// A key of a real keyboard: a character, « Backspace » or « Enter ».
extern "C" JNIEXPORT void JNICALL Java_app_lunacore_android_MainActivity_nativeSearchType(JNIEnv* env, jclass,
                                                                                         jstring key)
{
    const char* chars = key ? env->GetStringUTFChars(key, nullptr) : nullptr;
    const std::string typed = chars ? chars : "";
    if (chars) env->ReleaseStringUTFChars(key, chars);
    std::lock_guard lock(search_mutex);
    if (search && !typed.empty()) ApplyTyped({{typed, false}});
}

// The search as typed, whether the keyboard is open, whether Enter searched.
extern "C" JNIEXPORT jobjectArray JNICALL Java_app_lunacore_android_MainActivity_nativeSearchPoll(JNIEnv* env, jclass)
{
    std::string text, open, submitted;
    {
        std::lock_guard lock(search_mutex);
        text = search_text;
        open = search && search->Open() ? "1" : "0";
        submitted = search_submitted ? "1" : "0";
        search_submitted = false;
    }
    jobjectArray result = env->NewObjectArray(3, env->FindClass("java/lang/String"), nullptr);
    env->SetObjectArrayElement(result, 0, env->NewStringUTF(text.c_str()));
    env->SetObjectArrayElement(result, 1, env->NewStringUTF(open.c_str()));
    env->SetObjectArrayElement(result, 2, env->NewStringUTF(submitted.c_str()));
    return result;
}
