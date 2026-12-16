// SPDX-License-Identifier: GPL-3.0-only
// The library screen of the iPhone, the Mac, Windows, Linux and KNULLI on
// Android: ui::LibraryScene, its paints replayed by SceneView.java, its
// tasks run on the interface thread through the main looper.

#include "scene_bridge.hpp"
#include "bridge.hpp"
#include "core/i18n.hpp"
#include "core/runtime_journal.hpp"
#include "input/controller_labels.hpp"
#include "ui/image_cache.hpp"
#include "ui/library_scene.hpp"

#include <android/looper.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace lunaone::android
{
void RememberUpdate(lunanx::UpdateInfo update);
}

namespace
{
using lunanx::ui::Font;
using lunanx::ui::Paint;
using namespace lunaone::android;

JavaVM* vm = nullptr;
jclass view_class = nullptr;

JNIEnv* Env()
{
    JNIEnv* env = nullptr;
    if (!vm || vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK) return nullptr;
    return env;
}

// A static method of SceneView; null if it is missing.
jmethodID Method(JNIEnv* env, const char* name, const char* signature)
{
    const auto method = env->GetStaticMethodID(view_class, name, signature);
    if (env->ExceptionCheck())
    {
        env->ExceptionClear();
        return nullptr;
    }
    return method;
}

void Clear(JNIEnv* env)
{
    if (env->ExceptionCheck())
    {
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
}

// The game the library opened, read by nativePlay on the engine thread.
std::mutex play_mutex;
const lunanx::luna::LunaClient* play_client = nullptr;
lunanx::luna::Game play_game;
std::function<void(const std::string&)> play_ended;

class Host final : public lunanx::ui::SceneHost
{
  public:
    Host(bool touch, bool tv, float scale, bool decoder) : touch_(touch), tv_(tv), scale_(scale), decoder_(decoder)
    {
        wake_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        looper_ = ALooper_forThread();
        if (looper_ && wake_ >= 0)
        {
            ALooper_acquire(looper_);
            ALooper_addFd(looper_, wake_, ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT, &Host::Wake, this);
        }
    }
    ~Host() override
    {
        if (looper_)
        {
            if (wake_ >= 0) ALooper_removeFd(looper_, wake_);
            ALooper_release(looper_);
        }
        if (wake_ >= 0) close(wake_);
    }

    // From any thread: the task runs on the interface thread, woken by the looper.
    void Post(std::function<void()> task) override
    {
        {
            std::lock_guard lock(tasks_mutex_);
            tasks_.push_back(std::move(task));
        }
        const std::uint64_t one = 1;
        if (wake_ >= 0) static_cast<void>(write(wake_, &one, sizeof one));
    }
    void Redraw() override { CallVoid("redraw"); }
    float TextWidth(const std::string& text, float size, Font font) override
    {
        return Measure("textWidth", "(Ljava/lang/String;FI)F", text, size, font, 0, false);
    }
    float TextHeight(const std::string& text, float size, Font font, float width) override
    {
        return Measure("textHeight", "(Ljava/lang/String;FIF)F", text, size, font, width, true);
    }
    bool ImageReady(const std::string& address) override
    {
        JNIEnv* env = Env();
        if (!env) return false;
        static const auto method = Method(env, "imageReady", "(Ljava/lang/String;)Z");
        if (!method) return false;
        auto value = Text(env, address);
        const bool ready = env->CallStaticBooleanMethod(view_class, method, value);
        env->DeleteLocalRef(value);
        Clear(env);
        return ready;
    }
    void Play(const lunanx::luna::LunaClient&, const lunanx::luna::Game&) override
    {
        throw std::logic_error("PlayGame opens the game on Android");
    }
    // The player screen of MainActivity, which calls nativeSceneEnded once
    // the game is over. The scene keeps its client until then.
    void PlayGame(const lunanx::luna::LunaClient& client, const lunanx::luna::Game& game,
                  std::function<void(const std::string&)> ended) override
    {
        {
            std::lock_guard lock(play_mutex);
            play_client = &client;
            play_game = game;
            play_ended = std::move(ended);
        }
        JNIEnv* env = Env();
        static const auto method = env ? Method(env, "play", "(Ljava/lang/String;Ljava/lang/String;)V") : nullptr;
        if (!method) throw std::runtime_error("Lecteur Android indisponible.");
        auto title = Text(env, game.title);
        auto cover = Text(env, !game.image_portrait.empty() ? game.image_portrait : game.image_landscape);
        env->CallStaticVoidMethod(view_class, method, title, cover);
        env->DeleteLocalRef(title);
        env->DeleteLocalRef(cover);
        Clear(env);
    }
    bool Fullscreen() override { return true; }
    void SetFullscreen(bool) override {}
    void OpenUrl(const std::string& address) override { CallString("openUrl", address); }
    void Quit() override { CallVoid("quit"); }
    std::string SystemStatus() override { return CallText("status"); }
    std::string DeviceCountry() override { return CallText("country"); }
    bool TouchScreen() override { return touch_; }
    // A phone or a tablet; on the TV the remote and the controller.
    bool FullscreenChoice() override { return false; }
    // Android 10 and later can choose a hardware or software decoder.
    bool DecoderChoice() override { return decoder_; }
    // MediaCodec always applies the deblocking filter.
    bool DeblockingChoice() override { return false; }
    float InterfaceScale() override { return scale_; }
    bool InstallsUpdates() override { return true; }
    void InstallUpdate(const lunanx::UpdateInfo& update) override
    {
        RememberUpdate(update);
        CallVoid("installUpdate");
    }

    void RunTasks()
    {
        std::deque<std::function<void()>> tasks;
        {
            std::lock_guard lock(tasks_mutex_);
            tasks.swap(tasks_);
        }
        for (auto& task : tasks)
            try { task(); }
            catch (const std::exception& error) { lunanx::LogRuntimeEvent("ui", "scene_task_failed", error.what()); }
    }

    bool tv() const { return tv_; }

  private:
    static int Wake(int fd, int, void* data)
    {
        std::uint64_t count = 0;
        while (read(fd, &count, sizeof count) > 0) {}
        static_cast<Host*>(data)->RunTasks();
        return 1;
    }

    void CallVoid(const char* name)
    {
        JNIEnv* env = Env();
        if (!env) return;
        if (const auto method = Method(env, name, "()V"))
        {
            env->CallStaticVoidMethod(view_class, method);
            Clear(env);
        }
    }
    void CallString(const char* name, const std::string& argument)
    {
        JNIEnv* env = Env();
        if (!env) return;
        if (const auto method = Method(env, name, "(Ljava/lang/String;)V"))
        {
            auto value = Text(env, argument);
            env->CallStaticVoidMethod(view_class, method, value);
            env->DeleteLocalRef(value);
            Clear(env);
        }
    }
    std::string CallText(const char* name)
    {
        JNIEnv* env = Env();
        if (!env) return {};
        const auto method = Method(env, name, "()Ljava/lang/String;");
        if (!method) return {};
        auto value = static_cast<jstring>(env->CallStaticObjectMethod(view_class, method));
        Clear(env);
        std::string text = value ? Utf8(env, value) : std::string();
        if (value) env->DeleteLocalRef(value);
        return text;
    }
    float Measure(const char* name, const char* signature, const std::string& text, float size, Font font, float width,
                  bool wrapped)
    {
        JNIEnv* env = Env();
        if (!env || text.empty()) return 0;
        const auto method = Method(env, name, signature);
        if (!method) return 0;
        auto value = Text(env, text);
        const float result = wrapped
            ? env->CallStaticFloatMethod(view_class, method, value, size, static_cast<jint>(font), width)
            : env->CallStaticFloatMethod(view_class, method, value, size, static_cast<jint>(font));
        env->DeleteLocalRef(value);
        Clear(env);
        return result;
    }

    bool touch_, tv_;
    float scale_;
    bool decoder_;
    int wake_ = -1;
    ALooper* looper_ = nullptr;
    std::mutex tasks_mutex_;
    std::deque<std::function<void()>> tasks_;
};

std::unique_ptr<Host> host;
std::unique_ptr<lunanx::ui::LibraryScene> scene;

template <typename Action> void Safely(const char* what, Action&& action) noexcept
{
    try
    {
        if (scene) action();
    }
    catch (const std::exception& error)
    {
        lunanx::LogRuntimeEvent("ui", what, error.what());
    }
}
} // namespace

namespace lunaone::android
{
bool SceneGame(const lunanx::luna::LunaClient*& client, lunanx::luna::Game& game)
{
    std::lock_guard lock(play_mutex);
    if (!play_client) return false;
    client = play_client;
    game = play_game;
    return true;
}
}

extern "C" JNIEXPORT void JNICALL Java_app_lunacore_android_SceneView_nativeCreate(
    JNIEnv* env, jclass type, jboolean touch, jboolean tv, jfloat scale, jboolean decoder)
{
    try
    {
        env->GetJavaVM(&vm);
        if (!view_class) view_class = static_cast<jclass>(env->NewGlobalRef(type));
        if (scene) return;
        host = std::make_unique<Host>(touch, tv, scale, decoder);
        scene = std::make_unique<lunanx::ui::LibraryScene>(*host);
        scene->Start();
    }
    catch (const std::exception& error)
    {
        lunanx::LogRuntimeEvent("ui", "scene_start_failed", error.what());
    }
}

extern "C" JNIEXPORT void JNICALL Java_app_lunacore_android_SceneView_nativeDestroy(JNIEnv*, jclass)
{
    scene.reset();
    host.reset();
}

// Nine ints a paint: kind, colour, stroke colour, font, alignment, flags (1
// wrap, 2 centred vertically, 4 fit, 8 closed), text index or -1, first point
// and number of points; eight floats: x, y, width, height, radius, stroke,
// size, opacity. An icon comes as open paths.
extern "C" JNIEXPORT jobjectArray JNICALL Java_app_lunacore_android_SceneView_nativeDraw(
    JNIEnv* env, jclass, jfloat width, jfloat height)
{
    std::vector<Paint> paints;
    Safely("scene_draw_failed", [&] { paints = scene->Draw(width, height); });
    std::vector<jint> ints;
    std::vector<jfloat> floats, points;
    std::vector<std::string> texts;
    ints.reserve(paints.size() * 9);
    floats.reserve(paints.size() * 8);
    const auto add = [&](const Paint& paint, int kind, std::uint32_t color, std::uint32_t stroke_color, float stroke,
                         const std::vector<lunanx::ui::Point>& corners, bool closed) {
        int text = -1;
        if (!paint.text.empty() && kind != static_cast<int>(Paint::Kind::Path))
        {
            text = static_cast<int>(texts.size());
            texts.push_back(paint.text);
        }
        const int flags = (paint.wrap ? 1 : 0) | (paint.middle ? 2 : 0) | (paint.fit ? 4 : 0) | (closed ? 8 : 0);
        ints.insert(ints.end(), {kind, static_cast<jint>(color), static_cast<jint>(stroke_color),
                                 static_cast<jint>(paint.font), static_cast<jint>(paint.align), flags, text,
                                 static_cast<jint>(points.size() / 2), static_cast<jint>(corners.size())});
        for (const auto& corner : corners)
        {
            points.push_back(corner.x);
            points.push_back(corner.y);
        }
        floats.insert(floats.end(), {paint.box.x, paint.box.y, paint.box.w, paint.box.h, paint.radius, stroke,
                                     paint.size, paint.opacity});
    };
    for (const auto& paint : paints)
    {
        if (paint.kind != Paint::Kind::Icon)
        {
            add(paint, static_cast<int>(paint.kind), paint.color, paint.stroke_color, paint.stroke, paint.points,
                paint.closed);
            continue;
        }
        // LibraryScreen.Icon: a 24 × 24 grid of polylines stroked 1.85 wide.
        const float side = std::min(paint.box.w, paint.box.h), unit = side / 24;
        const float left = paint.box.x + (paint.box.w - side) / 2, top = paint.box.y + (paint.box.h - side) / 2;
        for (const auto& stroke : lunanx::ui::IconStrokes(paint.text))
        {
            std::vector<lunanx::ui::Point> corners;
            for (const auto& point : stroke) corners.push_back({left + point.x * unit, top + point.y * unit});
            add(paint, static_cast<int>(Paint::Kind::Path), 0, paint.color, 1.85f * unit, corners, false);
        }
    }
    auto object = env->FindClass("java/lang/Object");
    auto result = env->NewObjectArray(4, object, nullptr);
    auto int_array = env->NewIntArray(static_cast<jsize>(ints.size()));
    env->SetIntArrayRegion(int_array, 0, static_cast<jsize>(ints.size()), ints.data());
    auto float_array = env->NewFloatArray(static_cast<jsize>(floats.size()));
    env->SetFloatArrayRegion(float_array, 0, static_cast<jsize>(floats.size()), floats.data());
    auto point_array = env->NewFloatArray(static_cast<jsize>(points.size()));
    env->SetFloatArrayRegion(point_array, 0, static_cast<jsize>(points.size()), points.data());
    auto string = env->FindClass("java/lang/String");
    auto text_array = env->NewObjectArray(static_cast<jsize>(texts.size()), string, nullptr);
    for (std::size_t i = 0; i < texts.size(); ++i)
    {
        auto value = Text(env, texts[i]);
        env->SetObjectArrayElement(text_array, static_cast<jsize>(i), value);
        env->DeleteLocalRef(value);
    }
    env->SetObjectArrayElement(result, 0, int_array);
    env->SetObjectArrayElement(result, 1, float_array);
    env->SetObjectArrayElement(result, 2, point_array);
    env->SetObjectArrayElement(result, 3, text_array);
    return result;
}

extern "C" JNIEXPORT jboolean JNICALL Java_app_lunacore_android_SceneView_nativeAnimating(JNIEnv*, jclass)
{
    return scene && scene->Animating();
}

extern "C" JNIEXPORT void JNICALL Java_app_lunacore_android_SceneView_nativeClick(
    JNIEnv*, jclass, jfloat x, jfloat y, jint clicks)
{
    Safely("scene_click_failed", [&] { scene->Click(x, y, clicks); });
}

extern "C" JNIEXPORT void JNICALL Java_app_lunacore_android_SceneView_nativePointerMoved(JNIEnv*, jclass)
{
    Safely("scene_pointer_failed", [&] { scene->PointerMoved(); });
}

extern "C" JNIEXPORT void JNICALL Java_app_lunacore_android_SceneView_nativeWheel(
    JNIEnv*, jclass, jfloat dx, jfloat dy)
{
    Safely("scene_wheel_failed", [&] { scene->Wheel(dx, dy); });
}

extern "C" JNIEXPORT void JNICALL Java_app_lunacore_android_SceneView_nativeFling(
    JNIEnv*, jclass, jfloat dx, jfloat dy)
{
    Safely("scene_fling_failed", [&] { scene->Fling(dx, dy); });
}

// 0 left, 1 right, 2 up, 3 down, 4 activate, 5 back, 6 menu, 7 search; from
// a keyboard or a remote (0), or a controller (1).
extern "C" JNIEXPORT void JNICALL Java_app_lunacore_android_SceneView_nativeNavigate(
    JNIEnv*, jclass, jint move, jint device)
{
    using lunanx::ui::Move;
    static const Move moves[] = {Move::Left, Move::Right, Move::Up, Move::Down, Move::Activate, Move::Back, Move::Menu,
                                 Move::Search};
    if (move < 0 || move >= static_cast<jint>(std::size(moves))) return;
    Safely("scene_navigate_failed", [&] {
        scene->Navigate(moves[move], device ? lunanx::ui::InputDevice::Gamepad : lunanx::ui::InputDevice::Keyboard);
    });
}

extern "C" JNIEXPORT jboolean JNICALL Java_app_lunacore_android_SceneView_nativeEscape(JNIEnv*, jclass)
{
    bool closed = false;
    Safely("scene_escape_failed", [&] { closed = scene->Escape(); });
    return closed;
}

extern "C" JNIEXPORT jboolean JNICALL Java_app_lunacore_android_SceneView_nativeTyping(JNIEnv*, jclass)
{
    return scene && scene->Typing();
}

extern "C" JNIEXPORT jboolean JNICALL Java_app_lunacore_android_SceneView_nativeLists(JNIEnv*, jclass)
{
    return scene && (scene->PanelOpen() || scene->SettingsOpen());
}

extern "C" JNIEXPORT void JNICALL Java_app_lunacore_android_SceneView_nativeType(JNIEnv* env, jclass, jstring text)
{
    const auto typed = Utf8(env, text);
    Safely("scene_type_failed", [&] { scene->TypeText(typed); });
}

extern "C" JNIEXPORT void JNICALL Java_app_lunacore_android_SceneView_nativeBackspace(JNIEnv*, jclass)
{
    Safely("scene_backspace_failed", [&] { scene->Backspace(); });
}

// The controller in hand about 60 times a second (`present` false: none),
// its family from the USB vendor.
extern "C" JNIEXPORT void JNICALL Java_app_lunacore_android_SceneView_nativeGamepad(
    JNIEnv*, jclass, jboolean present, jint buttons, jint left, jint right, jint lx, jint ly, jint rx, jint ry,
    jint vendor)
{
    Safely("scene_gamepad_failed", [&] {
        const auto family = lunanx::input::ControllerFamilyFromVendor(static_cast<unsigned>(vendor));
        if (!present)
        {
            scene->Gamepad(nullptr, family);
            return;
        }
        const lunanx::input::GamepadState state {static_cast<std::uint16_t>(buttons), static_cast<std::uint8_t>(left),
            static_cast<std::uint8_t>(right), static_cast<std::int16_t>(lx), static_cast<std::int16_t>(ly),
            static_cast<std::int16_t>(rx), static_cast<std::int16_t>(ry)};
        scene->Gamepad(&state, family);
    });
}

// The game opened by the library has ended, with the reason it failed, if any.
extern "C" JNIEXPORT void JNICALL Java_app_lunacore_android_SceneView_nativeEnded(JNIEnv* env, jclass, jstring error)
{
    const auto reason = error ? Utf8(env, error) : std::string();
    std::function<void(const std::string&)> ended;
    {
        std::lock_guard lock(play_mutex);
        ended = std::move(play_ended);
        play_ended = nullptr;
        play_client = nullptr;
    }
    if (ended) Safely("scene_ended_failed", [&] { ended(reason); });
}

// A picture's bytes, from the disk cache or downloaded and kept there: off
// the interface thread.
extern "C" JNIEXPORT jbyteArray JNICALL Java_app_lunacore_android_SceneView_nativeImageBytes(
    JNIEnv* env, jclass, jstring address)
{
    std::string bytes;
    try { bytes = lunanx::ui::ImageBytes(Utf8(env, address)); }
    catch (const std::exception&) { return nullptr; }
    if (bytes.empty()) return nullptr;
    auto array = env->NewByteArray(static_cast<jsize>(bytes.size()));
    if (array)
        env->SetByteArrayRegion(array, 0, static_cast<jsize>(bytes.size()), reinterpret_cast<const jbyte*>(bytes.data()));
    return array;
}

extern "C" JNIEXPORT void JNICALL Java_app_lunacore_android_SceneView_nativeForgetImage(JNIEnv* env, jclass, jstring address)
{
    try { lunanx::ui::ForgetImage(Utf8(env, address)); }
    catch (const std::exception&) {}
}
