// SPDX-License-Identifier: GPL-3.0-only

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include "player.hpp"
#include "fullscreen.hpp"
#include "../desktop/sdl_controllers.hpp"
#include "../desktop/touch_pad.hpp"
#include "ui/game_keyboard.hpp"
#include "video_decoder.hpp"
#include "keyboard_mouse.hpp"
#include "artwork.hpp"
#include "stream/launch_status.hpp"
#include "core/runtime_journal.hpp"
#include "webrtc/luna_stream_session.hpp"
#include "stream/performance_overlay.hpp"
#include "core/playback_preferences.hpp"
#include "core/i18n.hpp"
#include "stream/audio/AudioLatencyPolicy.hpp"
#include "stream/audio/OpusRecovery.hpp"

#include <d2d1.h>
#include <dwrite.h>
#include <mmsystem.h>
#include <windowsx.h>
#include <wrl/client.h>
#include <opus.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <future>
#include <limits>
#include <map>
#include <objbase.h>
#include <set>
#include <stdexcept>
#include <utility>

namespace lunaone::windows
{
namespace
{
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr wchar_t player_class[] = L"LunaONE.PlayerWindow";
constexpr UINT new_frame = WM_APP + 5;
constexpr UINT playback_ended = WM_APP + 6;
constexpr UINT exit_requested = WM_APP + 7;
// B on the launch screen: « Êtes-vous sûr ? ».
constexpr UINT confirm_cancel = WM_APP + 8;

std::wstring Wide(const std::string& text)
{
    if (text.empty())
        return {};
    const int size = static_cast<int>(text.size());
    const int chars = MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0);
    std::wstring result(chars, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), size, result.data(), chars);
    return result;
}

using Microsoft::WRL::ComPtr;

D2D1_COLOR_F TouchColor(std::uint32_t argb)
{
    return {((argb >> 16) & 255) / 255.f, ((argb >> 8) & 255) / 255.f, (argb & 255) / 255.f, ((argb >> 24) & 255) / 255.f};
}

// The on-screen controller drawn with Direct2D, its text with DirectWrite.
class Direct2DCanvas final : public lunaone::desktop::TouchCanvas
{
  public:
    Direct2DCanvas(ID2D1RenderTarget* target, ID2D1Factory* factory, IDWriteFactory* write)
        : target_(target), factory_(factory), write_(write)
    {
        target_->CreateSolidColorBrush(TouchColor(0xffffffff), brush_.GetAddressOf());
        const D2D1_STROKE_STYLE_PROPERTIES round {D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                                  D2D1_LINE_JOIN_ROUND, 10, D2D1_DASH_STYLE_SOLID, 0};
        factory_->CreateStrokeStyle(round, nullptr, 0, style_.GetAddressOf());
    }

    bool Ready() const { return brush_ != nullptr; }

    void Circle(float x, float y, float radius, std::uint32_t fill, std::uint32_t stroke, float line) override
    {
        const D2D1_ELLIPSE ellipse {{x, y}, radius, radius};
        if (Use(fill)) target_->FillEllipse(ellipse, brush_.Get());
        if (line > 0 && Use(stroke)) target_->DrawEllipse(ellipse, brush_.Get(), line, style_.Get());
    }

    void RoundRect(float left, float top, float width, float height, float radius, std::uint32_t fill,
                   std::uint32_t stroke, float line) override
    {
        const D2D1_ROUNDED_RECT rect {{left, top, left + width, top + height}, radius, radius};
        if (Use(fill)) target_->FillRoundedRectangle(rect, brush_.Get());
        if (line > 0 && Use(stroke)) target_->DrawRoundedRectangle(rect, brush_.Get(), line, style_.Get());
    }

    void Polygon(const std::vector<float>& points, std::uint32_t fill, std::uint32_t stroke, float line) override
    {
        if (points.size() < 6) return;
        ComPtr<ID2D1PathGeometry> geometry;
        ComPtr<ID2D1GeometrySink> sink;
        if (FAILED(factory_->CreatePathGeometry(geometry.GetAddressOf())) || FAILED(geometry->Open(sink.GetAddressOf())))
            return;
        sink->BeginFigure({points[0], points[1]}, D2D1_FIGURE_BEGIN_FILLED);
        for (std::size_t i = 2; i + 1 < points.size(); i += 2)
            sink->AddLine({points[i], points[i + 1]});
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (FAILED(sink->Close())) return;
        if (Use(fill)) target_->FillGeometry(geometry.Get(), brush_.Get());
        if (line > 0 && Use(stroke)) target_->DrawGeometry(geometry.Get(), brush_.Get(), line, style_.Get());
    }

    void Line(float x1, float y1, float x2, float y2, std::uint32_t color, float line) override
    {
        if (Use(color)) target_->DrawLine({x1, y1}, {x2, y2}, brush_.Get(), line, style_.Get());
    }

    float TextWidth(const std::string& text, float size) override
    {
        DWRITE_TEXT_METRICS metrics {};
        const auto layout = Layout(text, size);
        return layout && SUCCEEDED(layout->GetMetrics(&metrics)) ? metrics.width : 0;
    }

    void Text(const std::string& text, float x, float y, float size, std::uint32_t color) override
    {
        DWRITE_TEXT_METRICS metrics {};
        const auto layout = Layout(text, size);
        if (!layout || FAILED(layout->GetMetrics(&metrics)) || !Use(color)) return;
        target_->DrawTextLayout({x - metrics.width / 2 - metrics.left, y - metrics.height / 2 - metrics.top},
                                layout.Get(), brush_.Get());
    }

  private:
    bool Use(std::uint32_t color)
    {
        if ((color >> 24) == 0 || !brush_) return false;
        brush_->SetColor(TouchColor(color));
        return true;
    }

    ComPtr<IDWriteTextLayout> Layout(const std::string& text, float size)
    {
        auto& format = formats_[static_cast<int>(std::lround(size * 4))];
        if (!format && FAILED(write_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_BOLD,
                                                       DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"",
                                                       format.GetAddressOf())))
            return {};
        const auto wide = Wide(text);
        ComPtr<IDWriteTextLayout> layout;
        if (FAILED(write_->CreateTextLayout(wide.c_str(), static_cast<UINT32>(wide.size()), format.Get(), 100000.f,
                                            100000.f, layout.GetAddressOf())))
            return {};
        layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        return layout;
    }

    ID2D1RenderTarget* target_;
    ID2D1Factory* factory_;
    IDWriteFactory* write_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    ComPtr<ID2D1StrokeStyle> style_;
    std::map<int, ComPtr<IDWriteTextFormat>> formats_;
};

std::string Connection()
{
    sockaddr_in destination{};
    destination.sin_family = AF_INET;
    destination.sin_addr.s_addr = htonl(0x01010101); // Route lookup only.
    DWORD index = 0;
    if (GetBestInterfaceEx(reinterpret_cast<sockaddr*>(&destination), &index) != NO_ERROR)
        return {};
    MIB_IF_ROW2 active{};
    active.InterfaceIndex = index;
    if (GetIfEntry2(&active) != NO_ERROR)
        return {};
    switch (active.Type)
    {
    case IF_TYPE_IEEE80211: return "Wi-Fi";
    case IF_TYPE_ETHERNET_CSMACD: return "LAN";
    case IF_TYPE_WWANPP: case IF_TYPE_WWANPP2: return "Mobile";
    default: return {};
    }
}

class Audio
{
  public:
    Audio() : settings_(lunanx::ResolvedPlaybackPreferences(lunanx::LoadPlaybackPreferences())) {}

    ~Audio()
    {
        if (output_)
        {
            waveOutReset(output_);
            for (auto& block : blocks_)
                if (block.header.dwFlags & WHDR_PREPARED)
                    waveOutUnprepareHeader(output_, &block.header, sizeof(WAVEHDR));
            waveOutClose(output_);
        }
        if (decoder_)
            opus_decoder_destroy(decoder_);
    }

    void Submit(std::span<const std::uint8_t> bytes, std::uint16_t sequence)
    {
        if (!settings_.audio || error_.load())
            return;
        if (!output_ && !Open())
            return;
        const int frames = recovery_.Decode(decoder_, bytes, sequence, pcm_);
        if (frames <= 0)
            return;
        if (running_ && std::ranges::all_of(blocks_, [](const auto& block) { return block.free.load(); }))
        {
            if (waveOutPause(output_) != MMSYSERR_NOERROR)
            {
                error_ = true;
                return;
            }
            running_ = false;
            underrun_ = true;
            primed_ = 0;
        }
        // Latency that persists would keep the sound behind the picture for
        // the rest of the session, so skip packets until the queue is back
        // near its target. Only when the lowest level of the last second shows
        // it: a burst after a network stall is needed to bridge the next one.
        std::size_t queued = 0;
        for (const auto& block : blocks_)
            if (!block.free.load())
                queued += block.header.dwBufferLength / sizeof(std::int16_t);
        const int target = lunanx::audio::StereoSamples(settings_.buffer_ms);
        const auto now = Clock::now();
        if (!running_)
        {
            draining_ = false;
            low_water_ = std::numeric_limits<std::size_t>::max();
            window_start_ = now;
        }
        else
        {
            low_water_ = std::min(low_water_, queued);
            if (now - window_start_ >= 1s)
            {
                draining_ = low_water_ > static_cast<std::size_t>(target + lunanx::audio::StereoSamples(40));
                low_water_ = std::numeric_limits<std::size_t>::max();
                window_start_ = now;
            }
        }
        if (draining_)
        {
            if (queued > static_cast<std::size_t>(target + lunanx::audio::StereoSamples(20)))
                return;
            draining_ = false;
        }
        for (auto& block : blocks_)
        {
            if (!block.free.exchange(false))
                continue;
            const auto samples = static_cast<std::size_t>(frames) * 2;
            lunanx::audio::ApplyVolume({pcm_.data(), samples}, settings_.volume);
            std::copy_n(pcm_.data(), samples, block.samples.data());
            block.header.dwBufferLength = static_cast<DWORD>(samples * sizeof(std::int16_t));
            if (waveOutWrite(output_, &block.header, sizeof(WAVEHDR)) != MMSYSERR_NOERROR)
            {
                block.free = true;
                error_ = true;
            }
            else if (!running_)
            {
                primed_ += samples;
                // After an underrun, half the target is enough to resume:
                // waiting for all of it added that much silence to each hiccup.
                const int resume = underrun_ ? std::max(target / 2, lunanx::audio::StereoSamples(10)) : target;
                if (primed_ >= resume)
                {
                    running_ = true;
                    if (waveOutRestart(output_) != MMSYSERR_NOERROR) error_ = true;
                }
            }
            return;
        }
    }

    bool Failed() const { return error_.load(); }

  private:
    using Samples = std::array<std::int16_t, 5760 * 2>;
    struct Block
    {
        Samples samples{};
        WAVEHDR header{};
        std::atomic_bool free = true;
    };

    static void CALLBACK OutputCallback(HWAVEOUT, UINT message, DWORD_PTR, DWORD_PTR value, DWORD_PTR)
    {
        if (message == WOM_DONE)
        {
            const auto header = reinterpret_cast<WAVEHDR*>(value);
            reinterpret_cast<Block*>(header->dwUser)->free = true;
        }
    }

    bool Open()
    {
        decoder_ = opus_decoder_create(48000, 2, nullptr);
        constexpr WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, 48000, 48000 * 4, 4, 16, 0};
        if (!decoder_ || waveOutOpen(&output_, WAVE_MAPPER, &format, reinterpret_cast<DWORD_PTR>(OutputCallback),
                                     0, CALLBACK_FUNCTION) != MMSYSERR_NOERROR)
        {
            error_ = true;
            return false;
        }
        if (waveOutPause(output_) != MMSYSERR_NOERROR)
        {
            error_ = true;
            return false;
        }
        for (auto& block : blocks_)
        {
            block.header.lpData = reinterpret_cast<LPSTR>(block.samples.data());
            block.header.dwBufferLength = static_cast<DWORD>(block.samples.size() * sizeof(std::int16_t));
            block.header.dwUser = reinterpret_cast<DWORD_PTR>(&block);
            if (waveOutPrepareHeader(output_, &block.header, sizeof(WAVEHDR)) != MMSYSERR_NOERROR)
            {
                error_ = true;
                return false;
            }
        }
        return true;
    }

    OpusDecoder* decoder_{};
    HWAVEOUT output_{};
    const lunanx::PlaybackPreferences settings_;
    bool running_ = false;
    bool underrun_ = false;
    bool draining_ = false;
    std::size_t low_water_ = std::numeric_limits<std::size_t>::max();
    Clock::time_point window_start_{};
    int primed_ = 0;
    std::array<Block, 14> blocks_{};
    Samples pcm_{};
    lunanx::audio::OpusRecovery recovery_;
    std::atomic_bool error_ = false;
};

class Player
{
  public:
    Player(HWND owner, const lunanx::luna::LunaClient& client, lunanx::luna::Game game)
        : owner_(owner), title_(L"LunaONE · " + Wide(game.title)),
          game_title_(Wide(game.title)), cover_url_(game.image_portrait.empty() ? game.image_landscape : game.image_portrait),
          session_(client, std::move(game), {
              [this](auto bytes, auto time) { return video_->Submit(bytes, time); },
              [this](auto bytes, auto sequence) { audio_.Submit(bytes, sequence); },
              [this](const std::string& status) {
                  lunanx::LogRuntimeEvent("windows", "stream_status", status);
                  std::lock_guard lock(status_mutex_);
                  const auto stage = lunanx::LaunchStage(status);
                  if (stage < loading_stage_) return;
                  loading_stage_ = stage;
                  status_ = Wide(lunanx::LaunchStatusText(status, stage));
              }})
    {
    }

    ~Player()
    {
        Capture(false);
        StopInput();
        ReleaseBackBuffer();
        if (cleanup_.joinable())
            cleanup_.join();
        else if (started_)
            session_.Stop(true);
        video_.reset();
        if (window_)
            DestroyWindow(window_);
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        for (const HCURSOR cursor : {game_cursor_, retired_cursor_})
            if (cursor) DestroyCursor(cursor);
        if (IsWindow(owner_))
            EnableWindow(owner_, TRUE);
    }

    void Run()
    {
        // The on-screen controller, on a touch screen, unless the settings turned it off.
        if (const auto preferences = lunanx::LoadPlaybackPreferences();
            preferences.touch_controls && GetSystemMetrics(SM_MAXIMUMTOUCHES) > 0)
            touch_ = std::make_unique<lunaone::desktop::TouchPad>(preferences);
        const auto instance = GetModuleHandleW(nullptr);
        WNDCLASSW wc{};
        wc.lpfnWndProc = Procedure;
        wc.hInstance = instance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = player_class;
        if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            throw std::runtime_error(lunanx::Tr("Impossible d’ouvrir le lecteur LunaONE."));
        if (!CreateWindowExW(0, player_class, title_.c_str(), WS_OVERLAPPEDWINDOW,
                             CW_USEDEFAULT, CW_USEDEFAULT, 1040, 620, owner_, nullptr, instance, this))
            throw std::runtime_error(lunanx::Tr("Impossible d’ouvrir le lecteur LunaONE."));

        if (!cover_url_.empty())
            cover_download_ = std::async(std::launch::async, [address = cover_url_] {
                if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return Bitmap{};
                Bitmap bitmap;
                try { bitmap.reset(LoadArtwork(address, 146, 192), [](auto image) { if (image) DeleteObject(image); }); }
                catch (const std::exception&) {}
                CoUninitialize();
                return bitmap;
            });
        video_ = std::make_unique<VideoDecoder>([this, target = window_](std::shared_ptr<const VideoFrame> frame) {
            bool notify;
            {
                std::lock_guard lock(frame_mutex_);
                notify = !next_frame_;
                next_frame_ = std::move(frame);
            }
            if (notify)
                PostMessageW(target, new_frame, 0, 0);
        }, lunanx::ResolvedPlaybackPreferences(lunanx::LoadPlaybackPreferences()).fps);
        if (!SetTimer(window_, 1, 10, nullptr))
            throw std::runtime_error(lunanx::Tr("Impossible de démarrer la lecture LunaONE."));
        EnableWindow(owner_, FALSE);
        ShowWindow(window_, SW_SHOW);
        if (lunanx::LoadPlaybackPreferences().fullscreen) SetFullscreen(true);
        SetForegroundWindow(window_);
        MSG message{};
        while (window_ && GetMessageW(&message, nullptr, 0, 0) > 0)
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (message.message == WM_QUIT)
            PostQuitMessage(static_cast<int>(message.wParam));
        if (!error_.empty())
            throw std::runtime_error(error_);
    }

  private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
    {
        if (message == WM_NCCREATE)
        {
            const auto self = static_cast<Player*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
            self->window_ = window;
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        auto* self = reinterpret_cast<Player*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (!self)
            return DefWindowProcW(window, message, wparam, lparam);

        try
        {
            switch (message)
            {
            case WM_PAINT: self->Paint(); return 0;
            case WM_LBUTTONDOWN:
            {
                // « Annuler le lancement du jeu », bottom right of the launch screen.
                const POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
                if (self->launching_.load() && PtInRect(&self->cancel_rect_, point))
                {
                    self->ConfirmCancel();
                    return 0;
                }
                if (self->KeyboardClick(message, point.x, point.y)) return 0;
                if (self->MouseButton(lunanx::input::kMouseLeft, true)) return 0;
                break;
            }
            // Keyboard and mouse go to the game once it shows, as on Luna's web client.
            case WM_LBUTTONUP:
                if (self->KeyboardClick(message, GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam))) return 0;
                if (self->MouseButton(lunanx::input::kMouseLeft, false)) return 0;
                break;
            case WM_RBUTTONDOWN: if (self->MouseButton(lunanx::input::kMouseRight, true)) return 0; break;
            case WM_RBUTTONUP: if (self->MouseButton(lunanx::input::kMouseRight, false)) return 0; break;
            case WM_MBUTTONDOWN: if (self->MouseButton(lunanx::input::kMouseMiddle, true)) return 0; break;
            case WM_MBUTTONUP: if (self->MouseButton(lunanx::input::kMouseMiddle, false)) return 0; break;
            case WM_XBUTTONDOWN:
            case WM_XBUTTONUP:
                if (self->MouseButton(GET_XBUTTON_WPARAM(wparam) == XBUTTON1 ? lunanx::input::kMouseBack
                                                                             : lunanx::input::kMouseForward,
                                      message == WM_XBUTTONDOWN))
                    return TRUE;
                break;
            case WM_MOUSEMOVE:
                if (self->KeyboardClick(message, GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam))) return 0;
                self->MouseMove(GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam));
                break;
            // Fingers on the on-screen controller play; the others become the
            // mouse, as Windows makes them when they are left to it.
            case WM_POINTERDOWN:
            case WM_POINTERUPDATE:
            case WM_POINTERUP:
            case WM_POINTERCAPTURECHANGED:
                if (self->Pointer(message, wparam)) return 0;
                break;
            // Windows counts up and right as positive; Luna counts down and right.
            case WM_MOUSEWHEEL: if (self->Wheel(0, -GET_WHEEL_DELTA_WPARAM(wparam))) return 0; break;
            case WM_MOUSEHWHEEL: if (self->Wheel(GET_WHEEL_DELTA_WPARAM(wparam), 0)) return TRUE; break;
            case WM_INPUT: self->RawMotion(reinterpret_cast<HRAWINPUT>(lparam)); break;
            case WM_SETCURSOR:
                if (LOWORD(lparam) == HTCLIENT && self->Playing())
                {
                    self->ShowCursorNow();
                    return TRUE;
                }
                break;
            case WM_KILLFOCUS: self->LoseFocus(); break;
            // Back from Alt+Tab or the taskbar: full screen again, the picture
            // repainted, the keyboard and a click going to the game.
            case WM_ACTIVATE:
                if (LOWORD(wparam) != WA_INACTIVE) self->Reactivate();
                break;
            case WM_DISPLAYCHANGE:
                if (self->fullscreen_) CoverMonitor(window);
                break;
            case WM_SIZE:
                if (wparam == SIZE_RESTORED && self->fullscreen_) CoverMonitor(window);
                InvalidateRect(window, nullptr, FALSE);
                return 0;
            case WM_ERASEBKGND: return 1;
            case WM_TIMER: self->Tick(); return 0;
            case WM_CLOSE: self->Finish(); return 0;
            case WM_KEYDOWN:
            case WM_SYSKEYDOWN:
                // F11 and Alt+Enter switch full screen. Before the game shows,
                // Esc leaves full screen, and in a window ends the game; then
                // every key goes to the game, but Ctrl+Alt+Shift+Q or Space + Esc leaves it,
                // Ctrl+Alt+Shift+Z frees the mouse and Alt+F4 closes the window.
                if (wparam == VK_F11 || (message == WM_SYSKEYDOWN && wparam == VK_RETURN))
                {
                    self->ToggleFullscreen();
                    return 0;
                }
                if (!self->Playing())
                {
                    if (message == WM_KEYDOWN && wparam == VK_ESCAPE)
                    {
                        if (self->fullscreen_) self->ToggleFullscreen();
                        else self->Finish();
                        return 0;
                    }
                    break;
                }
                if (IsLunaShortcut(wparam, 'q'))
                {
                    self->Finish();
                    return 0;
                }
                if (IsLunaShortcut(wparam, 'z'))
                {
                    self->FreeMouse();
                    return 0;
                }
                if (message == WM_SYSKEYDOWN && wparam == VK_F4)
                    break;
                if (self->Key(wparam, lparam, true)) return 0;
                break;
            case WM_KEYUP:
            case WM_SYSKEYUP:
                if (self->Playing() && self->Key(wparam, lparam, false)) return 0;
                break;
            case WM_SYSCOMMAND:
                if (IsMaximizeCommand(wparam))
                {
                    if (!self->fullscreen_) self->ToggleFullscreen();
                    return 0;
                }
                break;
            case new_frame: self->Present(); return 0;
            case exit_requested: self->Finish(); return 0;
            case confirm_cancel: self->ConfirmCancel(); return 0;
            case playback_ended:
                self->cleanup_.join();
                DestroyWindow(window);
                return 0;
            case WM_NCDESTROY:
                self->window_ = nullptr;
                SetWindowLongPtrW(window, GWLP_USERDATA, 0);
                break;
            }
        }
        catch (const std::exception& error)
        {
            self->error_ = error.what();
            self->Finish();
            return 0;
        }
        return DefWindowProcW(window, message, wparam, lparam);
    }

    void SetFullscreen(bool fullscreen)
    {
        if (fullscreen == fullscreen_ || !window_) return;
        SetBorderlessFullscreen(window_, fullscreen, placement_);
        fullscreen_ = fullscreen;
    }

    void ToggleFullscreen()
    {
        SetFullscreen(!fullscreen_);
        auto preferences = lunanx::LoadPlaybackPreferences();
        preferences.fullscreen = fullscreen_;
        lunanx::SavePlaybackPreferences(preferences);
    }

    bool Playing() const { return !launching_.load() && displayed_ > 0 && !stopping_; }

    bool Key(WPARAM vk, LPARAM lparam, bool down)
    {
        std::string key;
        lunanx::input::KeyLocation location;
        if (!LunaKey(vk, lparam, key, location)) return false;
        // Space + Escape leaves the game, as Ctrl+Alt+Shift+Q does.
        if (session_.SendKey(key, location, down)) Finish();
        return true;
    }

    // Position in percent of the picture, which Paint keeps in shape and centered.
    std::pair<double, double> Percent(int x, int y) const
    {
        RECT bounds{};
        GetClientRect(window_, &bounds);
        const double width = displayed_frame_ ? displayed_frame_->width : 16;
        const double height = displayed_frame_ ? displayed_frame_->height : 9;
        const double scale = std::min(bounds.right / width, bounds.bottom / height);
        const double shown_width = width * scale, shown_height = height * scale;
        if (shown_width <= 0 || shown_height <= 0) return {50, 50};
        return {(x - (bounds.right - shown_width) / 2) / shown_width * 100,
                (y - (bounds.bottom - shown_height) / 2) / shown_height * 100};
    }

    // The on-screen controller fills the window; it stays thumb-sized on a large screen.
    void LayoutTouch()
    {
        if (!touch_) return;
        RECT client{};
        GetClientRect(window_, &client);
        touch_->Layout(static_cast<float>(client.right), static_cast<float>(client.bottom),
                       3.0f * static_cast<float>(GetDpiForWindow(window_)) / 96.0f);
    }

    // A finger on the touch screen. True when the on-screen controller has it.
    bool Pointer(UINT message, WPARAM wparam)
    {
        if (!touch_) return false;
        const UINT32 id = GET_POINTERID_WPARAM(wparam);
        const bool owned = touch_fingers_.count(id) != 0;
        const bool typing = keyboard_fingers_.count(id) != 0;
        using KeyboardTouch = lunanx::LunaStreamSession::KeyboardTouch;
        if (message == WM_POINTERCAPTURECHANGED)
        {
            if (typing)
            {
                session_.TouchKeyboard(KeyboardTouch::Cancel, id, 0, 0, 0, 0);
                keyboard_fingers_.erase(id);
            }
            if (owned)
            {
                touch_->Drop(id);
                touch_fingers_.erase(id);
                InvalidateRect(window_, nullptr, FALSE);
            }
            return false;
        }
        POINTER_INPUT_TYPE type{};
        POINTER_INFO info{};
        if (!GetPointerType(id, &type) || type != PT_TOUCH || !GetPointerInfo(id, &info)) return false;
        POINT point = info.ptPixelLocation;
        ScreenToClient(window_, &point);
        const auto x = static_cast<float>(point.x), y = static_cast<float>(point.y);
        RECT client{};
        GetClientRect(window_, &client);
        const auto width = static_cast<float>(client.right), height = static_cast<float>(client.bottom);
        // A finger on the on-screen keyboard is its own until it lifts.
        if (typing && message != WM_POINTERDOWN)
        {
            const bool lifted = message != WM_POINTERUPDATE;
            session_.TouchKeyboard(lifted ? KeyboardTouch::Up : KeyboardTouch::Move, id, x, y, width, height,
                                   KeyboardUnit());
            if (lifted) keyboard_fingers_.erase(id);
            return true;
        }
        switch (message)
        {
        case WM_POINTERDOWN:
            if (!Playing()) return false;
            if (session_.TouchKeyboard(KeyboardTouch::Down, id, x, y, width, height, KeyboardUnit()))
            {
                keyboard_fingers_.insert(id);
                InvalidateRect(window_, nullptr, FALSE);
                return true;
            }
            LayoutTouch();
            if (!touch_->Begin(id, x, y)) return false;
            touch_fingers_.insert(id);
            break;
        case WM_POINTERUPDATE:
            if (!owned) return false;
            touch_->Move(id, x, y);
            break;
        default:
            if (!owned) return false;
            touch_->Move(id, x, y);
            touch_->End(id);
            touch_fingers_.erase(id);
            break;
        }
        InvalidateRect(window_, nullptr, FALSE);
        return true;
    }

    // The left button on the on-screen keyboard: its keys, − and +, held 3 s
    // to move it. True when the keyboard has the click, until it lifts.
    bool KeyboardClick(UINT message, int x, int y)
    {
        using KeyboardTouch = lunanx::LunaStreamSession::KeyboardTouch;
        if (message == WM_LBUTTONDOWN && (!Playing() || captured_ || !keyboard_)) return false;
        if (message != WM_LBUTTONDOWN && !keyboard_click_) return false;
        RECT client{};
        GetClientRect(window_, &client);
        const auto phase = message == WM_LBUTTONDOWN ? KeyboardTouch::Down
                           : message == WM_LBUTTONUP ? KeyboardTouch::Up
                                                     : KeyboardTouch::Move;
        const bool hit = session_.TouchKeyboard(phase, kMouseFinger, static_cast<float>(x), static_cast<float>(y),
                                                static_cast<float>(client.right), static_cast<float>(client.bottom),
                                                KeyboardUnit());
        if (phase == KeyboardTouch::Down && !hit) return false;
        keyboard_click_ = phase != KeyboardTouch::Up;
        if (phase == KeyboardTouch::Down) SetCapture(window_);
        else if (phase == KeyboardTouch::Up && GetCapture() == window_) ReleaseCapture();
        return true;
    }

    bool MouseButton(int button, bool down)
    {
        if (!Playing()) return false;
        // A game with a captured mouse takes it back with the click.
        if (down && session_.PointerRelative() && !captured_)
        {
            freed_ = false;
            Capture(true);
            return true;
        }
        if (down) SetCapture(window_);
        else if (GetCapture() == window_) ReleaseCapture();
        session_.SendMouseButton(button, down);
        return true;
    }

    void MouseMove(int x, int y)
    {
        const int dx = have_mouse_ ? x - mouse_x_ : 0, dy = have_mouse_ ? y - mouse_y_ : 0;
        mouse_x_ = x;
        mouse_y_ = y;
        have_mouse_ = true;
        // A captured mouse reports its movements through raw input.
        if (!Playing() || captured_) return;
        const auto [x_percent, y_percent] = Percent(x, y);
        session_.SendMouseMotion(dx, dy, x_percent, y_percent);
    }

    bool Wheel(int dx, int dy)
    {
        if (!Playing()) return false;
        session_.SendMouseWheel(dx, dy);
        return true;
    }

    void RawMotion(HRAWINPUT handle)
    {
        if (!captured_ || !Playing()) return;
        RAWINPUT input{};
        UINT size = sizeof input;
        if (GetRawInputData(handle, RID_INPUT, &input, &size, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1) ||
            input.header.dwType != RIM_TYPEMOUSE || (input.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE))
            return;
        POINT cursor{};
        GetCursorPos(&cursor);
        ScreenToClient(window_, &cursor);
        const auto [x_percent, y_percent] = Percent(cursor.x, cursor.y);
        session_.SendMouseMotion(input.data.mouse.lLastX, input.data.mouse.lLastY, x_percent, y_percent);
    }

    // A captured mouse is hidden, kept inside the window, and read as raw
    // movements, as first-person games ask.
    void Capture(bool capture)
    {
        if (capture == captured_ || !window_) return;
        captured_ = capture;
        RAWINPUTDEVICE mouse{1, 2, capture ? 0u : static_cast<DWORD>(RIDEV_REMOVE), capture ? window_ : nullptr};
        RegisterRawInputDevices(&mouse, 1, sizeof mouse);
        if (capture)
        {
            ClipToWindow();
            SetCursor(nullptr);
            shown_cursor_ = nullptr;
        }
        else
        {
            ClipCursor(nullptr);
            UpdateCursor();
        }
    }

    // The pointer over the game: none while the mouse is captured, a
    // controller is in hand or the on-screen controller shows; otherwise the
    // game's own, as Luna sends it (none when the game hides it), or the
    // arrow until it comes. The mouse works either way.
    HCURSOR WantedCursor() const
    {
        if (captured_ || pad_connected_.load() || (touch_ && touch_->Shown()))
            return nullptr;
        return have_game_cursor_ ? game_cursor_ : LoadCursorW(nullptr, IDC_ARROW);
    }

    void ShowCursorNow()
    {
        shown_cursor_ = WantedCursor();
        SetCursor(shown_cursor_);
    }

    bool MouseOverPicture() const
    {
        POINT cursor{};
        return window_ && GetCursorPos(&cursor) && WindowFromPoint(cursor) == window_;
    }

    // A new image from the game, a controller in or out: shown at once,
    // without waiting for the mouse to move.
    void UpdateCursor()
    {
        if (!Playing()) return;
        // A replaced pointer is destroyed once another one shows.
        const auto retire = [this] {
            if (retired_cursor_ && retired_cursor_ != shown_cursor_)
            {
                DestroyCursor(retired_cursor_);
                retired_cursor_ = nullptr;
            }
        };
        retire();
        const auto revision = session_.CursorRevision();
        const UINT dpi = GetDpiForWindow(window_);
        if (revision != cursor_revision_ || dpi != cursor_dpi_)
        {
            cursor_revision_ = revision;
            cursor_dpi_ = dpi;
            const HCURSOR old = game_cursor_;
            const auto image = session_.GameCursor();
            have_game_cursor_ = image != nullptr;
            game_cursor_ = image && !image->transparent ? MakeCursor(*image, dpi) : nullptr;
            // The retired one, if any, is the one showing, so not `old`.
            if (old && old == shown_cursor_ && !retired_cursor_) retired_cursor_ = old;
            else if (old && old != shown_cursor_) DestroyCursor(old);
        }
        if (WantedCursor() != shown_cursor_ && MouseOverPicture()) ShowCursorNow();
        retire();
    }

    // The game's pointer at the size Luna's web client gives it: one pixel of
    // the image per 96 dpi pixel of the screen.
    static HCURSOR MakeCursor(const lunanx::input::CursorImage& image, UINT dpi)
    {
        const double scale = std::max(1.0, dpi / 96.0);
        const int width = std::max(1, static_cast<int>(std::lround(image.width * scale)));
        const int height = std::max(1, static_cast<int>(std::lround(image.height * scale)));
        BITMAPV5HEADER header{};
        header.bV5Size = sizeof header;
        header.bV5Width = width;
        header.bV5Height = -height;
        header.bV5Planes = 1;
        header.bV5BitCount = 32;
        header.bV5Compression = BI_BITFIELDS;
        header.bV5RedMask = 0x00ff0000;
        header.bV5GreenMask = 0x0000ff00;
        header.bV5BlueMask = 0x000000ff;
        header.bV5AlphaMask = 0xff000000;
        void* bits = nullptr;
        const HDC screen = GetDC(nullptr);
        const HBITMAP color = CreateDIBSection(screen, reinterpret_cast<BITMAPINFO*>(&header), DIB_RGB_COLORS, &bits,
                                               nullptr, 0);
        ReleaseDC(nullptr, screen);
        if (!color || !bits) return nullptr;
        GdiFlush();
        auto* out = static_cast<std::uint8_t*>(bits);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
            {
                const int source_x = std::min(image.width - 1, x * image.width / width);
                const int source_y = std::min(image.height - 1, y * image.height / height);
                const auto* in = &image.rgba[(static_cast<std::size_t>(source_y) * image.width + source_x) * 4];
                auto* pixel = out + (static_cast<std::size_t>(y) * width + x) * 4;
                pixel[0] = in[2];
                pixel[1] = in[1];
                pixel[2] = in[0];
                pixel[3] = in[3];
            }
        // The alpha channel does the masking; the AND mask leaves all bits set.
        std::vector<std::uint8_t> mask(static_cast<std::size_t>((width + 15) / 16) * 2 * height, 0xff);
        const HBITMAP monochrome = CreateBitmap(width, height, 1, 1, mask.data());
        ICONINFO info{};
        info.fIcon = FALSE;
        info.xHotspot = static_cast<DWORD>(std::min(width - 1, static_cast<int>(image.hotspot_x * scale)));
        info.yHotspot = static_cast<DWORD>(std::min(height - 1, static_cast<int>(image.hotspot_y * scale)));
        info.hbmMask = monochrome;
        info.hbmColor = color;
        const HCURSOR cursor = monochrome ? CreateIconIndirect(&info) : nullptr;
        if (monochrome) DeleteObject(monochrome);
        DeleteObject(color);
        return cursor;
    }

    void ClipToWindow()
    {
        RECT client{};
        GetClientRect(window_, &client);
        MapWindowPoints(window_, nullptr, reinterpret_cast<POINT*>(&client), 2);
        ClipCursor(&client);
    }

    void FreeMouse()
    {
        freed_ = captured_;
        if (freed_) Capture(false);
    }

    void Reactivate()
    {
        if (fullscreen_) CoverMonitor(window_);
        SetFocus(window_);
        InvalidateRect(window_, nullptr, FALSE);
    }

    // Keys still held when the window loses focus would stay held in the game.
    void LoseFocus()
    {
        session_.ReleaseKeyboardMouse();
        Capture(false);
    }

    void Tick()
    {
        if (stopping_)
            return;
        {
            const bool focused = GetForegroundWindow() == window_;
            if (!focused && focused_) LoseFocus();
            focused_ = focused;
            const bool relative = session_.PointerRelative();
            if (!relative) freed_ = false;
            // The on-screen keyboard frees the mouse, to click its keys.
            Capture(focused && relative && !freed_ && Playing() && !keyboard_);
            if (captured_) ClipToWindow();
            UpdateCursor();
        }
        if (auto error = video_->Error(); !error.empty())
        {
            error_ = std::move(error);
            Finish();
            return;
        }
        const auto now = Clock::now();
        if (!started_)
        {
            if (!video_->Ready())
                return;
            session_.SetArrowMovementKeys(ArrowMovementKeys());
            session_.Start();
            started_ = true;
            began_ = now;
            StartInput();
        }
        if (session_.Finished())
        {
            error_ = session_.Error();
            Finish();
            return;
        }
        if (displayed_ == 0)
        {
            // Provisioning can take minutes. Time the decoder only once video is arriving.
            if (video_arrival_ == Clock::time_point{} && session_.Stats().video_units > 0)
                video_arrival_ = now;
            if (video_arrival_ != Clock::time_point{} && now - video_arrival_ > 12s)
            {
                error_ = lunanx::Tr("Le flux vidéo est reçu, mais le décodeur Windows n’a affiché aucune image.");
                Finish();
                return;
            }
            if (cover_download_.valid() && cover_download_.wait_for(0s) == std::future_status::ready)
            {
                cover_ = cover_download_.get();
                InvalidateRect(window_, nullptr, FALSE);
            }
            std::scoped_lock lock(status_mutex_);
            const auto pulse = lunanx::LaunchPulseIndex(now - began_);
            if (paint_status_ != status_ || paint_pulse_ != pulse)
            {
                paint_status_ = status_;
                paint_pulse_ = pulse;
                InvalidateRect(window_, nullptr, FALSE);
            }
        }
        if (touch_)
        {
            bool changed = touch_->SetControllerConnected(pad_connected_.load());
            changed = touch_->Hold() || changed;
            if (changed) InvalidateRect(window_, nullptr, FALSE);
        }
        overlay_.Sample({session_.Stats().received_bytes, displayed_});
        if (overlay_.Visible() && (hud_.empty() || now >= next_hud_))
        {
            SYSTEM_POWER_STATUS power{};
            const int battery = GetSystemPowerStatus(&power) && power.BatteryFlag != 128 &&
                power.BatteryLifePercent <= 100 ? power.BatteryLifePercent : -1;
            hud_ = Wide(overlay_.Format(Connection(), battery, displayed_frame_ ? displayed_frame_->height : 0));
            next_hud_ = now + 1s;
            InvalidateRect(window_, nullptr, FALSE);
        }
        else if (!overlay_.Visible() && !hud_.empty())
        {
            hud_.clear();
            InvalidateRect(window_, nullptr, FALSE);
        }
        if (audio_.Failed() && !audio_warning_)
        {
            audio_warning_ = true;
            SetWindowTextW(window_, (title_ + L" · Sortie audio indisponible").c_str());
        }
    }

    // The pad state has no change notification. Poll it on a thread of its
    // own every 2 ms: WM_TIMER ticks every 15.6 ms at best and is only
    // delivered once every other message, including each new picture, has
    // been handled. SDL reads Xbox, PlayStation, Nintendo and 8BitDo pads, over
    // USB or Bluetooth, and belongs to this thread for the whole game.
    void StartInput()
    {
        input_running_ = true;
        input_ = std::thread([this, target = window_] {
            const bool fine_timer = timeBeginPeriod(1) == TIMERR_NOERROR;
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
            lunaone::desktop::SdlControllers controllers;
            std::uint32_t previous_buttons = 0;
            std::uint64_t keyboard_revision = 0;
            while (input_running_.load())
            {
                lunanx::input::GamepadState pad;
                const bool connected = controllers.Read(pad);
                // The on-screen controller adds its buttons and sticks, and
                // steps aside while a controller is in hand.
                pad_connected_ = connected;
                if (touch_) pad = lunanx::input::MergeGamepads(pad, touch_->State());
                if (connected)
                {
                    controller_seen_ = true;
                    family_ = controllers.Family();
                    session_.SetControllerFamily(controllers.Family());
                }
                // A controller takes priority over the keyboard and the mouse.
                session_.SetControllerConnected(connected);
                // The confirmation box of the launch screen belongs to the window too.
                const HWND box = GetWindow(target, GW_ENABLEDPOPUP);
                const HWND foreground = GetForegroundWindow();
                if (foreground == target || (box && box != target && foreground == box))
                {
                    const std::uint32_t pressed = pad.buttons & ~previous_buttons;
                    previous_buttons = pad.buttons;
                    // LB + RB + View: the technical info; View + Menu held 5 seconds: the game is left.
                    const auto sent = overlay_.Update(pad);
                    if (overlay_.TakeLeave())
                    {
                        PostMessageW(target, exit_requested, 0, 0);
                        break;
                    }
                    // Launch screen: B asks « Êtes-vous sûr ? », where A answers Oui and B Non,
                    // as printed on the pad.
                    if (launching_.load() && (pressed & (lunanx::input::kA | lunanx::input::kB)))
                    {
                        const auto menu = MenuButtons();
                        const auto read = lunanx::input::MenuPressed(static_cast<std::uint16_t>(pressed), menu);
                        if (box && box != target)
                            PostMessageW(box, WM_COMMAND, (read & lunanx::input::kA) ? IDYES : IDNO, 0);
                        else if (read & lunanx::input::kB)
                            PostMessageW(target, confirm_cancel, 0, 0);
                    }
                    session_.SetGamepad(sent);
                }
                else
                {
                    session_.SetGamepad(overlay_.Update({}));
                }
                // The on-screen keyboard opened, closed or changed: draw it again.
                if (const auto revision = session_.KeyboardRevision(); revision != keyboard_revision)
                {
                    keyboard_revision = revision;
                    InvalidateRect(target, nullptr, FALSE);
                }
                std::this_thread::sleep_for(2ms);
            }
            if (fine_timer)
                timeEndPeriod(1);
        });
    }

    void StopInput()
    {
        input_running_ = false;
        if (input_.joinable())
            input_.join();
    }

    // « Oui » leaves, « Non » (the default) stays on the launch screen. The
    // controller answers too: A Oui, B Non.
    // A and B as LunaONE's own screens read them: by the letters on the pad.
    lunanx::input::ControllerOptions MenuButtons() const
    {
        const auto preferences = lunanx::LoadPlaybackPreferences();
        return lunanx::input::MenuButtons(family_.load() == lunanx::input::ControllerFamily::Nintendo,
                                          preferences.swap_ab, preferences.swap_xy);
    }

    void ConfirmCancel()
    {
        if (confirming_ || !launching_.load()) return;
        confirming_ = true;
        using lunanx::input::PadButton;
        const bool swapped = MenuButtons().swap_ab;
        const auto title = Wide(lunanx::Tr("Annuler le lancement du jeu"));
        const auto question = Wide(lunanx::Tr("Êtes-vous sûr ?") + "\n\n" +
                                   lunanx::TrFormat("{} : Oui    {} : Non",
                                       {lunanx::input::PadButtonName(family_, swapped ? PadButton::B : PadButton::A),
                                        lunanx::input::PadButtonName(family_, swapped ? PadButton::A : PadButton::B)}));
        const int answer = MessageBoxW(window_, question.c_str(), title.c_str(), MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
        confirming_ = false;
        if (answer == IDYES) Finish();
    }

    void Finish()
    {
        if (stopping_)
            return;
        Capture(false);
        stopping_ = true;
        KillTimer(window_, 1);
        StopInput();
        if (!started_)
        {
            video_.reset();
            DestroyWindow(window_);
            return;
        }
        paint_status_ = Wide(lunanx::Tr("Fin de la partie…"));
        displayed_frame_.reset();
        InvalidateRect(window_, nullptr, FALSE);
        const HWND target = window_;
        try
        {
            cleanup_ = std::thread([this, target] {
                session_.Stop(true);
                video_.reset();
                PostMessageW(target, playback_ended, 0, 0);
            });
        }
        catch (const std::system_error&)
        {
            session_.Stop(true);
            video_.reset();
            DestroyWindow(window_);
        }
        LogMetrics();
    }

    void LogMetrics() noexcept
    {
        try
        {
            const auto counters = session_.Stats();
            lunanx::LogRuntimeEvent("windows", "stream_metrics",
                "displayed=" + std::to_string(displayed_) +
                " first_frame_ms=" + std::to_string(displayed_ ?
                    std::chrono::duration_cast<std::chrono::milliseconds>(first_frame_ - began_).count() : 0) +
                " max_frame_gap_ms=" + std::to_string(max_frame_gap_.count()) +
                " playback_ms=" + std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
                    last_frame_ - first_frame_).count()) +
                " video_units=" + std::to_string(counters.video_units) +
                " audio_packets=" + std::to_string(counters.audio_packets) +
                " transport_rtt_ms=" + std::to_string(counters.transport_rtt_ms) +
                " gamepad_reports=" + std::to_string(counters.gamepad_reports) +
                " gamepad_changes=" + std::to_string(counters.gamepad_changes) +
                " controller_detected=" + std::to_string(controller_seen_.load()));
        }
        catch (...) {}
    }

    void Present()
    {
        {
            std::lock_guard lock(frame_mutex_);
            if (stopping_)
            {
                next_frame_.reset();
                return;
            }
            displayed_frame_ = std::exchange(next_frame_, {});
            if (displayed_frame_) launching_ = false;
        }
        // The game started: a pending confirmation means « Non ».
        if (confirming_)
            if (const HWND box = GetWindow(window_, GW_ENABLEDPOPUP); box && box != window_)
                PostMessageW(box, WM_COMMAND, IDNO, 0);
        // Paint now: an invalidated window is only painted once the message
        // queue is empty, which held each picture behind any pending message.
        InvalidateRect(window_, nullptr, FALSE);
        UpdateWindow(window_);
    }

    void Paint()
    {
        PAINTSTRUCT paint{};
        const HDC window_dc = BeginPaint(window_, &paint);
        RECT bounds{};
        GetClientRect(window_, &bounds);
        // With the on-screen controller, the picture and the controller are
        // drawn off screen and shown together, so that it never flickers.
        // The on-screen keyboard (View + Menu) goes over the picture the same way.
        keyboard_ = Playing() ? session_.Keyboard() : std::nullopt;
        const bool layered = (touch_ || keyboard_) && Playing() && bounds.right > 0 && bounds.bottom > 0 &&
                             BackBuffer(window_dc, bounds);
        const HDC dc = layered ? back_dc_ : window_dc;
        const auto* frame = displayed_frame_.get();
        if (!frame)
        {
            FillRect(dc, &bounds, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            SetTextColor(dc, RGB(255, 255, 255));
            SetBkMode(dc, TRANSPARENT);
            SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
            if (auto logo = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1)))
                DrawIconEx(dc, 20, 20, logo, 44, 44, 0, nullptr, DI_NORMAL);
            const int center = bounds.right / 2;
            const int top = std::max(48L, bounds.bottom / 2 - 133);
            if (cover_)
            {
                if (const auto source = CreateCompatibleDC(dc))
                {
                    auto original = SelectObject(source, cover_.get());
                    BitBlt(dc, center - 73, top, 146, 192, source, 0, 0, SRCCOPY);
                    SelectObject(source, original);
                    DeleteDC(source);
                }
            }
            else
            {
                RECT empty{center - 73, top, center + 73, top + 192};
                auto brush = CreateSolidBrush(RGB(32, 23, 57));
                FillRect(dc, &empty, brush);
                DeleteObject(brush);
            }
            RECT name{18, top + 201, bounds.right - 18, top + 226};
            DrawTextW(dc, game_title_.c_str(), -1, &name, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            RECT status{18, top + 230, bounds.right - 18, top + 255};
            DrawTextW(dc, paint_status_.c_str(), -1, &status, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            for (int i = 0; i < 3; ++i)
            {
                const int x = center - 22 + i * 17;
                RECT square{x, top + 266, x + 10, top + 276};
                FillRect(dc, &square, static_cast<HBRUSH>(GetStockObject(i == paint_pulse_ ? WHITE_BRUSH : DKGRAY_BRUSH)));
            }
            // Bottom right: back to the catalog before the game starts.
            const auto cancel = Wide(lunanx::Tr("Annuler le lancement du jeu"));
            cancel_rect_ = {bounds.right - 28 - 300, bounds.bottom - 28 - 44, bounds.right - 28, bounds.bottom - 28};
            auto fill = CreateSolidBrush(RGB(24, 20, 43));
            auto edge = CreatePen(PS_SOLID, 1, RGB(125, 113, 142));
            auto old_brush = SelectObject(dc, fill);
            auto old_pen = SelectObject(dc, edge);
            RoundRect(dc, cancel_rect_.left, cancel_rect_.top, cancel_rect_.right, cancel_rect_.bottom, 44, 44);
            SelectObject(dc, old_brush);
            SelectObject(dc, old_pen);
            DeleteObject(fill);
            DeleteObject(edge);
            RECT label = cancel_rect_;
            DrawTextW(dc, cancel.c_str(), -1, &label, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
        else
        {
            const double scale = std::min(static_cast<double>(bounds.right) / frame->width,
                                          static_cast<double>(bounds.bottom) / frame->height);
            const int width = static_cast<int>(frame->width * scale);
            const int height = static_cast<int>(frame->height * scale);
            RECT picture{(bounds.right - width) / 2, (bounds.bottom - height) / 2,
                         (bounds.right - width) / 2 + width, (bounds.bottom - height) / 2 + height};
            const auto black = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
            const RECT bars[]{{0, 0, bounds.right, picture.top}, {0, picture.bottom, bounds.right, bounds.bottom},
                              {0, picture.top, picture.left, picture.bottom},
                              {picture.right, picture.top, bounds.right, picture.bottom}};
            for (const auto& bar : bars)
                if (!IsRectEmpty(&bar))
                    FillRect(dc, &bar, black);
            BITMAPINFO bitmap{};
            bitmap.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bitmap.bmiHeader.biWidth = frame->width;
            bitmap.bmiHeader.biHeight = -frame->height;
            bitmap.bmiHeader.biPlanes = 1;
            bitmap.bmiHeader.biBitCount = 32;
            bitmap.bmiHeader.biCompression = BI_RGB;
            SetStretchBltMode(dc, HALFTONE);
            SetBrushOrgEx(dc, 0, 0, nullptr);
            const int drawn = StretchDIBits(dc, picture.left, picture.top, width, height, 0, 0,
                frame->width, frame->height, frame->pixels.data(), &bitmap, DIB_RGB_COLORS, SRCCOPY);
            if (drawn > 0 && frame != last_painted_.get())
            {
                const auto now = Clock::now();
                if (!displayed_++)
                    first_frame_ = now;
                else
                    max_frame_gap_ = std::max(max_frame_gap_, std::chrono::duration_cast<std::chrono::milliseconds>(now - last_frame_));
                last_frame_ = now;
                last_painted_ = displayed_frame_;
            }
        }
        if (!hud_.empty())
        {
            SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
            SIZE size{};
            GetTextExtentPoint32W(dc, hud_.c_str(), static_cast<int>(hud_.size()), &size);
            RECT badge{bounds.right - size.cx - 24, 12, bounds.right - 12, size.cy + 24};
            FillRect(dc, &badge, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            SetTextColor(dc, RGB(255, 255, 255));
            SetBkMode(dc, TRANSPARENT);
            DrawTextW(dc, hud_.c_str(), -1, &badge, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        if (layered)
        {
            PaintTouch(dc, bounds);
            BitBlt(window_dc, 0, 0, bounds.right, bounds.bottom, dc, 0, 0, SRCCOPY);
        }
        EndPaint(window_, &paint);
    }

    bool BackBuffer(HDC window_dc, const RECT& bounds)
    {
        if (back_dc_ && back_width_ == bounds.right && back_height_ == bounds.bottom) return true;
        ReleaseBackBuffer();
        back_dc_ = CreateCompatibleDC(window_dc);
        back_bitmap_ = back_dc_ ? CreateCompatibleBitmap(window_dc, bounds.right, bounds.bottom) : nullptr;
        if (!back_bitmap_)
        {
            ReleaseBackBuffer();
            return false;
        }
        back_original_ = SelectObject(back_dc_, back_bitmap_);
        back_width_ = bounds.right;
        back_height_ = bounds.bottom;
        return true;
    }

    void ReleaseBackBuffer()
    {
        if (back_dc_)
        {
            if (back_original_) SelectObject(back_dc_, back_original_);
            DeleteDC(back_dc_);
        }
        if (back_bitmap_) DeleteObject(back_bitmap_);
        back_dc_ = nullptr;
        back_bitmap_ = nullptr;
        back_original_ = nullptr;
        back_width_ = back_height_ = 0;
    }

    void PaintTouch(HDC dc, const RECT& bounds)
    {
        if (touch_) LayoutTouch();
        if (!d2d_ && FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_.GetAddressOf()))) return;
        if (!write_ && FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                                  reinterpret_cast<IUnknown**>(write_.GetAddressOf()))))
            return;
        if (!touch_target_)
        {
            // Pixels as they are: 96 DPI maps one unit to one pixel.
            const auto properties = D2D1_RENDER_TARGET_PROPERTIES {D2D1_RENDER_TARGET_TYPE_DEFAULT,
                {DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE}, 96, 96, D2D1_RENDER_TARGET_USAGE_NONE,
                D2D1_FEATURE_LEVEL_DEFAULT};
            if (FAILED(d2d_->CreateDCRenderTarget(&properties, touch_target_.GetAddressOf()))) return;
            touch_target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        }
        if (FAILED(touch_target_->BindDC(dc, &bounds))) return;
        touch_target_->BeginDraw();
        {
            Direct2DCanvas canvas(touch_target_.Get(), d2d_.Get(), write_.Get());
            if (canvas.Ready() && touch_) touch_->Paint(canvas);
            if (canvas.Ready() && keyboard_)
                lunanx::ui::PaintGameKeyboard(canvas, *keyboard_, static_cast<float>(bounds.right),
                                              static_cast<float>(bounds.bottom), KeyboardUnit());
        }
        if (touch_target_->EndDraw() == D2DERR_RECREATE_TARGET) touch_target_.Reset();
    }

    // Keys stay as large on a dense screen as on a 96 DPI one.
    float KeyboardUnit() const { return 76.0f * static_cast<float>(GetDpiForWindow(window_)) / 96.0f; }

    HWND owner_, window_{};
    std::atomic<bool> launching_{true};
    bool confirming_ = false;
    RECT cancel_rect_{};
    bool fullscreen_ = false;
    WINDOWPLACEMENT placement_{sizeof(WINDOWPLACEMENT)};
    std::wstring title_, game_title_;
    using Bitmap = std::shared_ptr<std::remove_pointer_t<HBITMAP>>;
    std::string cover_url_;
    std::future<Bitmap> cover_download_;
    Bitmap cover_;
    int paint_pulse_ = 0, loading_stage_ = 1;
    std::wstring hud_;
    lunanx::PerformanceOverlay overlay_{lunanx::LoadPlaybackPreferences().diagnostics};
    Clock::time_point next_hud_{};
    std::wstring paint_status_ = Wide(lunanx::LaunchStatusText({}, 1));
    std::mutex status_mutex_, frame_mutex_;
    std::wstring status_ = paint_status_;
    std::shared_ptr<const VideoFrame> next_frame_, displayed_frame_, last_painted_;
    std::unique_ptr<VideoDecoder> video_;
    Audio audio_;
    lunanx::LunaStreamSession session_;
    std::thread cleanup_;
    std::thread input_;
    std::atomic<bool> input_running_{false};
    Clock::time_point began_{}, first_frame_{}, last_frame_{}, video_arrival_{};
    std::chrono::milliseconds max_frame_gap_{};
    std::uint64_t displayed_ = 0;
    std::atomic<bool> controller_seen_{false};
    // The labels of the pad in hand, for the launch screen's question.
    std::atomic<lunanx::input::ControllerFamily> family_{lunanx::input::ControllerFamily::Xbox};
    bool audio_warning_ = false, started_ = false, stopping_ = false;
    // The mouse in the game: captured for games that ask for it, unless
    // Ctrl+Alt+Shift+Z freed it; the last position gives movements.
    bool captured_ = false, freed_ = false, focused_ = true, have_mouse_ = false;
    int mouse_x_ = 0, mouse_y_ = 0;
    // The game's pointer (null when it hides it), the revision and screen
    // density it was made for, and the one last set.
    HCURSOR game_cursor_{}, shown_cursor_{}, retired_cursor_{};
    bool have_game_cursor_ = false;
    std::uint64_t cursor_revision_ = 0;
    UINT cursor_dpi_ = 0;
    // The on-screen controller on a touch screen, the fingers it holds, and
    // whether a controller is in hand (read by the input thread).
    std::unique_ptr<lunaone::desktop::TouchPad> touch_;
    std::optional<lunanx::ui::GameKeyboardView> keyboard_;
    std::set<UINT32> touch_fingers_;
    // Fingers and the left button on the on-screen keyboard.
    std::set<UINT32> keyboard_fingers_;
    static constexpr std::uint64_t kMouseFinger = ~std::uint64_t{0};
    bool keyboard_click_ = false;
    std::atomic<bool> pad_connected_{false};
    HDC back_dc_{};
    HBITMAP back_bitmap_{};
    HGDIOBJ back_original_{};
    int back_width_ = 0, back_height_ = 0;
    ComPtr<ID2D1Factory> d2d_;
    ComPtr<IDWriteFactory> write_;
    ComPtr<ID2D1DCRenderTarget> touch_target_;
    std::string error_;
};
} // namespace

void Play(HWND owner, const lunanx::luna::LunaClient& client, lunanx::luna::Game game)
{
    auto player = std::make_unique<Player>(owner, client, std::move(game));
    player->Run();
}
} // namespace lunaone::windows
