// SPDX-License-Identifier: GPL-3.0-only

#include "library_scene.hpp"
#include "core/i18n.hpp"
#include "core/playback_preferences.hpp"
#include "core/update_check.hpp"
#include "luna/amazon_auth.hpp"
#include "stream/launch_status.hpp"
#include "ui/device_qr.hpp"
#include "ui/image_url_policy.hpp"
#include "ui/library_sections.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <set>

namespace lunanx::ui
{
namespace
{
using namespace std::chrono_literals;
using luna::AccountPlan;
using luna::AmazonAuth;
using luna::DeviceRegistration;
using luna::Game;

// A cockpit in deep space: dark navy glass, ion cyan and plasma violet. Every
// screen of the client shares these colours.
constexpr std::uint32_t kSpace = 0xff060a18, kText = 0xfff2f6ff, kSecondary = 0xff9db0d8, kCyan = 0xff6fe3ff,
                        kGreen = 0xff6ef0c8, kAmber = 0xffffc98a, kInk = 0xff04101f, kShell = 0xe0141c38,
                        kCard = 0xff1a2244, kQuiet = 0x66a9c4e8, kRing = 0x59a9c8ff, kPill = 0xff8fe8ff,
                        kPanelEdge = 0x3d8fd6ff;
constexpr std::size_t kPageSize = 10;
const char* const kSections[] = {"Top 10", "Reprendre", "Tous les jeux", "Luna Premium"};

float Progress(LibraryScene::Clock::time_point start, std::chrono::milliseconds length)
{
    const auto elapsed = LibraryScene::Clock::now() - start;
    return std::clamp(std::chrono::duration<float>(elapsed).count() / std::chrono::duration<float>(length).count(), 0.f, 1.f);
}

std::vector<Point> Arc(float l, float t, float r, float b, float start, float sweep, bool close = false)
{
    std::vector<Point> points;
    const float cx = (l + r) / 2, cy = (t + b) / 2, rx = (r - l) / 2, ry = (b - t) / 2;
    const int steps = std::max(8, static_cast<int>(std::abs(sweep) / 10));
    for (int i = 0; i <= steps; ++i)
    {
        const float angle = (start + sweep * i / steps) * std::numbers::pi_v<float> / 180;
        points.push_back({cx + rx * std::cos(angle), cy + ry * std::sin(angle)});
    }
    if (close) points.push_back(points.front());
    return points;
}

std::vector<Point> RoundedSquare(float l, float t, float r, float b)
{
    std::vector<Point> points;
    const auto corner = [&](float cx, float cy, float start) {
        const auto arc = Arc(cx - 2, cy - 2, cx + 2, cy + 2, start, 90);
        points.insert(points.end(), arc.begin(), arc.end());
    };
    corner(r - 2, t + 2, 270);
    corner(r - 2, b - 2, 0);
    corner(l + 2, b - 2, 90);
    corner(l + 2, t + 2, 180);
    points.push_back(points.front());
    return points;
}
} // namespace

std::vector<std::vector<Point>> IconStrokes(const std::string& name)
{
    std::vector<std::vector<Point>> strokes;
    const auto circle = [&](float x, float y, float r) { strokes.push_back(Arc(x - r, y - r, x + r, y + r, 0, 360, true)); };
    if (name == "clock")
    {
        circle(12, 12, 8);
        strokes.push_back({{12, 7}, {12, 12}, {15, 13}});
    }
    else if (name == "search")
    {
        circle(10, 10, 5.8f);
        strokes.push_back({{14.5f, 14.5f}, {20, 20}});
    }
    else if (name == "grid")
    {
        for (float x : {4.f, 13.f})
            for (float y : {4.f, 13.f}) strokes.push_back(RoundedSquare(x, y, x + 7, y + 7));
    }
    else if (name == "trophy")
    {
        strokes.push_back(RoundedSquare(8, 4, 16, 14));
        strokes.push_back({{8, 6}, {4, 6}, {5, 10}, {8, 11}});
        strokes.push_back({{16, 6}, {20, 6}, {19, 10}, {16, 11}});
        strokes.push_back({{12, 14}, {12, 20}});
        strokes.push_back({{8, 20}, {16, 20}});
    }
    else if (name == "account")
    {
        circle(12, 8, 3.5f);
        strokes.push_back(Arc(5, 13, 19, 25, 186, 168));
    }
    else if (name == "settings")
    {
        circle(12, 12, 6);
        circle(12, 12, 2.1f);
        for (int i = 0; i < 8; ++i)
        {
            const float angle = i * std::numbers::pi_v<float> / 4;
            strokes.push_back({{12 + 9 * std::sin(angle), 12 - 9 * std::cos(angle)},
                               {12 + 6 * std::sin(angle), 12 - 6 * std::cos(angle)}});
        }
    }
    else if (name == "lock")
    {
        strokes.push_back(RoundedSquare(6, 10, 18, 20));
        strokes.push_back(Arc(8, 4, 16, 14, 180, 180));
    }
    else if (name == "gamepad")
    {
        // Body with rounded ends, a cross and two buttons.
        auto body = Arc(3, 7, 13, 18, 90, 180);
        const auto right = Arc(11, 7, 21, 18, 270, 180);
        body.insert(body.end(), right.begin(), right.end());
        body.push_back(body.front());
        strokes.push_back(body);
        strokes.push_back({{7, 12.5f}, {10, 12.5f}});
        strokes.push_back({{8.5f, 11}, {8.5f, 14}});
        circle(15.5f, 11.5f, .7f);
        circle(17.5f, 13.5f, .7f);
    }
    else if (name == "display")
    {
        strokes.push_back({{5, 5}, {19, 5}, {21, 7}, {21, 14}, {19, 16}, {5, 16}, {3, 14}, {3, 7}, {5, 5}});
        strokes.push_back({{12, 16}, {12, 19}});
        strokes.push_back({{8, 19.5f}, {16, 19.5f}});
    }
    else if (name == "info")
    {
        circle(12, 12, 8.5f);
        strokes.push_back({{12, 11}, {12, 16.5f}});
        circle(12, 7.8f, .5f);
    }
    return strokes;
}

LibraryScene::LibraryScene(SceneHost& host) : host_(host) {}

LibraryScene::~LibraryScene()
{
    if (exploring_) exploring_->store(false);
    alive_->store(false);
    cancelled_ = true;
    if (worker_.joinable()) worker_.join();
}

void LibraryScene::Start()
{
    DeviceRegistration registration;
    saved_ = AmazonAuth::Load(registration);
    const auto preferences = LoadPlaybackPreferences();
    simple_ = preferences.simple_library;
    if (!preferences.market.empty()) market_ = preferences.market;
    SetUiLanguageForMarket(saved_ ? registration.market_code : preferences.market);
    sign_in_open_ = !saved_;
    if (!saved_)
    {
        // The welcome dashboard starts on the account tab of the header.
        zone_ = kTop;
        top_index_ = 3;
    }
    if (saved_) Connect();
}


void LibraryScene::ShowGames(std::shared_ptr<luna::LunaClient> client, std::vector<Game> games)
{
    client_ = std::move(client);
    catalog_ = games;
    shown_ = std::move(games);
    section_ = 2;
    query_.clear();
    selected_ = 0;
    loading_ = busy_ = false;
    sign_in_open_ = false;
    FollowSelection(true);
    host_.Redraw();
}

Box LibraryScene::At(float x, float y, float w, float h) const
{
    return {x * scale_, offset_y_ + y * scale_, std::max(0.f, w * scale_), std::max(0.f, h * scale_)};
}

void LibraryScene::Rect(Box box, std::uint32_t color, float radius, float stroke, std::uint32_t stroke_color, float opacity)
{
    Paint paint;
    paint.box = box;
    paint.color = color;
    paint.radius = radius * scale_;
    paint.stroke = stroke * scale_;
    paint.stroke_color = stroke_color;
    paint.opacity = opacity;
    paints_.push_back(std::move(paint));
}

void LibraryScene::Label(Box box, const std::string& text, float size, std::uint32_t color, Font font, Align align,
                         bool wrap, bool middle)
{
    if (text.empty()) return;
    Paint paint;
    paint.kind = Paint::Kind::Text;
    paint.box = box;
    paint.text = text;
    paint.color = color;
    paint.size = size * scale_;
    paint.font = font;
    paint.align = align;
    paint.wrap = wrap;
    paint.middle = middle;
    paints_.push_back(std::move(paint));
}

void LibraryScene::Image(Box box, const std::string& address, float radius, float opacity, bool fit)
{
    if (address.empty() || !host_.ImageReady(address)) return;
    Paint paint;
    paint.kind = Paint::Kind::Image;
    paint.box = box;
    paint.text = address;
    paint.radius = radius * scale_;
    paint.opacity = opacity;
    paint.fit = fit;
    paints_.push_back(std::move(paint));
}

void LibraryScene::Icon(Box box, const std::string& name, std::uint32_t color)
{
    Paint paint;
    paint.kind = Paint::Kind::Icon;
    paint.box = box;
    paint.text = name;
    paint.color = color;
    paints_.push_back(std::move(paint));
}

void LibraryScene::Clickable(Box box, std::function<void(int)> action) { hits_.push_back({box, std::move(action)}); }

float LibraryScene::Width(const std::string& text, float size, Font font)
{
    return host_.TextWidth(text, size * scale_, font) / scale_;
}



// The window's shape decides the frame: a wide console, a tablet held in
// both hands, or a phone. Everything is laid out in logical units, so the
// same screen keeps its proportions from a TV to a phone without letterboxing.
void LibraryScene::Layout(float width, float height)
{
    const float aspect = width / std::max(1.f, height);
    form_ = aspect >= 1.5f ? Form::Wide : (aspect >= .98f ? Form::Tablet : Form::Phone);
    if (form_ == Form::Wide)
        scale_ = std::clamp(height / 720.f, .62f, 4.f);
    else if (form_ == Form::Tablet)
        scale_ = std::clamp(height / 720.f, .68f, 4.f);
    else
        scale_ = std::clamp(width / 620.f, .9f, 2.4f);
    width_ = width / scale_;
    height_ = height / scale_;
    offset_y_ = 0;
    dock_ = form_ == Form::Phone;
    margin_ = form_ == Form::Phone ? 22.f : form_ == Form::Tablet ? 40.f : 56.f;
    header_h_ = form_ == Form::Phone ? 58.f : form_ == Form::Tablet ? 62.f : 80.f;

    if (form_ == Form::Wide)
    {
        // The tabs sit in the header, the account and settings discs on its right.
        float x = margin_ + 208;
        const std::string labels[] = {Tr(kSections[0]), Tr(kSections[1]), Tr(kSections[2]), Tr("Rechercher")};
        for (int i = 0; i < 4; ++i)
        {
            const float w = Width(labels[i], 14, Font::Bold) + 52;
            nav_boxes_[i] = At(x, 14, w, 50);
            x += w + 8;
        }
        nav_boxes_[4] = At(width_ - margin_ - 176, 8, 84, 64);
        nav_boxes_[5] = At(width_ - margin_ - 84, 8, 84, 64);
    }
    else if (form_ == Form::Tablet)
    {
        const float total = width_ - 2 * margin_, item = std::min(112.f, total / 6);
        float x = margin_ + (total - item * 6) / 2;
        for (int i = 0; i < 6; ++i)
        {
            nav_boxes_[i] = At(x, header_h_ + 8, item, 66);
            x += item;
        }
    }
    else
    {
        const float dock_y = height_ - 96, inner = width_ - 2 * margin_ - 12, item = inner / 6;
        for (int i = 0; i < 6; ++i)
            nav_boxes_[i] = At(margin_ + 6 + i * item, dock_y + 4, item, 68);
    }

    content_top_ = form_ == Form::Wide ? header_h_ + 10 : dock_ ? header_h_ + 10 : header_h_ + 8 + 66 + 12;
    hints_y_ = height_ - (dock_ ? 132.f : 34.f);
    heading_h_ = form_ == Form::Phone ? 42.f : 46.f;
    covers_top_ = content_top_ + heading_h_;

    const float available = std::max(150.f, hints_y_ - covers_top_);
    details_height_ = std::clamp(available * .36f, 110.f, form_ == Form::Phone ? 250.f : 200.f);
    card_height_ = std::clamp(hints_y_ - covers_top_ - details_height_ - 16.f, 120.f,
                              form_ == Form::Phone ? 420.f : 340.f);
    card_width_ = card_height_ * .75f;
    card_gap_ = std::clamp(card_width_ * .12f, 10.f, 26.f);
    details_top_ = hints_y_ - details_height_ - 6;
}

// The live wallpaper: a nebula, drifting game covers and a starfield, under
// the selected game's artwork. Drawn every frame, it gives the dashboard the
// depth of a cockpit window.
void LibraryScene::DrawSpace(float width, float height)
{
    // A deterministic star map: the same sky, whatever the window size.
    const auto mix = [](std::uint32_t value) {
        value ^= value >> 16;
        value *= 0x7feb352dU;
        value ^= value >> 15;
        value *= 0x846ca68bU;
        value ^= value >> 16;
        return value;
    };
    const auto unit = [&](std::uint32_t seed) { return (mix(seed) & 0xffffff) / 16777216.f; };

    if (client_ && !loading_)
    {
        const auto now = Clock::now();
        if (!backdrop_wanted_.empty() && backdrop_wanted_ != backdrop_shown_ && now >= backdrop_due_ &&
            host_.ImageReady(backdrop_wanted_))
        {
            backdrop_previous_ = backdrop_shown_;
            backdrop_shown_ = backdrop_wanted_;
            fade_started_ = now;
        }
        const float fade = Progress(fade_started_, 350ms);
        if (fade >= 1) backdrop_previous_.clear();
        Image({0, 0, width, height}, backdrop_previous_, 0, 1);
        Image({0, 0, width, height}, backdrop_shown_, 0, fade);
    }

    const float seconds = std::chrono::duration<float>(last_frame_ - wall_start_).count();
    const float diagonal = std::min(width_, height_);

    // Nebula clouds, slowly breathing over the artwork.
    struct Cloud
    {
        float x, y, diameter;
        std::uint32_t colour;
    };
    const Cloud clouds[] = {{-.05f, -.28f, .95f, 0x4a7b5cff}, {.82f, -.1f, .6f, 0x3a2f6dff},
                            {.18f, .82f, .85f, 0x302ec8ff}, {1.05f, .62f, .5f, 0x336fe0ff}};
    for (int i = 0; i < 4; ++i)
    {
        const auto& cloud = clouds[i];
        const float pulse = .72f + .28f * std::sin(seconds * .18f + i * 1.7f);
        const float d = cloud.diameter * diagonal * (0.9f + .1f * pulse);
        Rect(At(cloud.x * width_ - d / 2, cloud.y * height_ - d / 2, d, d), cloud.colour, d / 2, 0, 0, pulse);
    }

    // Game covers drifting past, far behind the stars.
    if (client_ && !shown_.empty() && !loading_)
    {
        const int tiles = static_cast<int>(std::min<std::size_t>(shown_.size(), 8));
        const float tile_width = std::clamp(card_width_ * .82f, 80.f, 158.f), tile_height = tile_width * 4 / 3;
        const float gap = tile_width * .2f, period = tiles * (tile_width + gap);
        for (int row = 0; row < 2; ++row)
        {
            const float speed = 6.f + row * 5.f;
            const float top = height_ * (row == 0 ? .06f : .62f);
            for (int i = 0; i < tiles; ++i)
            {
                float x = std::fmod(i * (tile_width + gap) + seconds * speed + row * period * .45f, period) - tile_width;
                if (x > width_) continue;
                const auto presentation = PresentLibraryGame(shown_[i], client_->Plan());
                Image(At(x, top, tile_width, tile_height), ResizeAmazonImageUrl(presentation.cover, 360), 14, .13f);
            }
        }
    }

    // Dark glass between the wallpaper and the interface.
    Paint shade;
    shade.kind = Paint::Kind::Shade;
    shade.box = {0, 0, width, height};
    paints_.push_back(shade);

    // Orbits around the upper right, like a hologram of a solar system.
    const float orbit_x = width_ * .82f, orbit_y = height_ * .22f;
    for (int i = 0; i < 3; ++i)
    {
        const float radius = diagonal * (.22f + i * .11f);
        Rect(At(orbit_x - radius, orbit_y - radius, radius * 2, radius * 2), 0, radius, 1.f,
             0x668fd6ff, .18f + .1f * std::sin(seconds * .3f + i));
    }

    // The stars, three parallax layers, twinkling.
    const int count = std::clamp(static_cast<int>(width_ * height_ / 12000.f), 40, 120);
    for (int i = 0; i < count; ++i)
    {
        const int layer = i % 3;
        const float depth = layer / 2.f;
        const float speed = 2.5f + depth * 5.f;
        const float x = std::fmod(unit(i * 6 + 1) * width_ + seconds * speed, width_ + 10) - 5;
        const float y = std::fmod(unit(i * 6 + 2) * height_ + seconds * (.3f + depth * .8f), height_);
        const float twinkle = .35f + .65f * (.5f + .5f * std::sin(seconds * (.9f + unit(i * 6 + 4) * 2.2f) + i));
        const float size = (1.1f + depth * .9f) * std::clamp(scale_, .8f, 1.6f);
        Rect(At(x, y, size, size), layer == 2 ? 0xffd9f4ff : 0xffcfe3ff, size / 2, 0, 0, .25f + twinkle * .55f);
    }
}

std::vector<Paint> LibraryScene::Draw(float width, float height)
{
    paints_.clear();
    hits_.clear();
    Layout(width, height);
    last_frame_ = Clock::now();
    Rect({0, 0, pixel_width_, pixel_height_}, kSpace);
    DrawSpace(width, height);
    if (!settings_)
    {
        if (loading_)
            DrawLoading();
        else if (!client_)
            DrawGuest();
        else
            DrawLibrary();
    }
    if (sign_in_open_ && !settings_) DrawSignIn();
    if (settings_) DrawSettings();
    if (panel_) DrawPanel();
    return std::move(paints_);
}

bool LibraryScene::Animating() const
{
    if (!live_) return false;
    const auto now = Clock::now();
    // 30 frames a second while the player is moving around the dashboard,
    // 6 when it rests, so the wallpaper never keeps the fan busy. Nothing
    // redraws while a game has the screen.
    const auto interval = now - active_at_ < 3s ? 33ms : 160ms;
    return now - last_frame_ >= interval;
}

void LibraryScene::DrawLoading()
{
    DrawHeader();
    if (dock_) DrawDock();
    const bool compact = form_ != Form::Wide;
    const float w = compact ? width_ - 2 * margin_ : 430.f;
    const float h = 296, x = (width_ - w) / 2;
    const float top = content_top_ + std::max(0.f, (hints_y_ - content_top_ - h) / 2);
    Rect(At(x, top, w, h), 0xff101830, 26, 1.5f, kPanelEdge);
    Rect(At(x, top, w, 3), kCyan, 2, 0, 0, .8f);
    // An orbit, a planet and the application: a launch sequence in space.
    Rect(At(x + w / 2 - 64, top + 26, 128, 128), 0, 64, 1.f, 0x558fd6ff, .8f);
    Rect(At(x + w / 2 - 96, top + 26, 192, 192), 0, 96, 1.f, 0x558fd6ff, .35f);
    Rect(At(x + w / 2 - 30, top + 44, 60, 60), kShell, 20);
    Image(At(x + w / 2 - 30, top + 44, 60, 60), "lunaone:logo", 18);
    Label(At(x + 24, top + 124, w - 48, 34), "LunaONE", 24, kText, Font::Bold, Align::Center);
    Label(At(x + 24, top + 162, w - 48, 30), message_.empty() ? Tr("Chargement…") : message_, 15, kSecondary,
          Font::Regular, Align::Center);
    const int active = LaunchPulseIndex(Clock::now() - loading_since_);
    for (int i = 0; i < 3; ++i)
        Rect(At(x + w / 2 - 26.5f + i * 21, top + 204, 11, 11), kCyan, 5.5f, 0, 0, i == active ? 1 : .22f);
    Pill(At(x + w / 2 - 74, top + 230, 148, 46), Tr("Annuler"), false, device_ != InputDevice::Mouse, [this] { Cancel(); });
}

void LibraryScene::DrawHeader()
{
    Rect(At(0, 0, width_, header_h_), 0xe6080e20);
    Rect(At(0, header_h_ - 1, width_, 1.5f), kPanelEdge, 0, 0, 0, .7f);
    const bool compact = form_ != Form::Wide;
    const float side = compact ? 38.f : 46.f;
    const float logo_x = margin_, logo_y = (header_h_ - side) / 2;
    Rect(At(logo_x, logo_y, side, side), kShell, side * .3f, 1, kPanelEdge);
    Image(At(logo_x, logo_y, side, side), "lunaone:logo", side * .3f);
    Label(At(logo_x + side + (compact ? 9 : 12), logo_y, 220, side), "LunaONE", compact ? 19 : 24, kText,
          Font::Bold);

    std::string status = host_.SystemStatus();
    if (client_)
    {
        const auto plan = client_->Plan();
        const auto plan_label = plan == AccountPlan::Premium ? std::string("Luna Premium") :
                                plan == AccountPlan::Standard ? std::string("Luna Standard") : client_->PlanLabel();
        if (!plan_label.empty()) status += "   │   " + plan_label;
    }
    if (status.empty()) return;
    const float size = compact ? 11 : 13;
    const float w = std::min(Width(status, size, Font::Regular) + (compact ? 24 : 32), compact ? width_ * .5f : 280.f);
    const float h = compact ? 26 : 32, y = (header_h_ - h) / 2;
    float x = width_ - margin_ - w;
    if (form_ == Form::Wide)
    {
        // Right of the tabs, left of the account and settings discs.
        x = nav_boxes_[4].x - 14 - w;
        if (nav_boxes_[4].x < nav_boxes_[3].x) x = width_ - margin_ - w;
        if (x < nav_boxes_[3].x + nav_boxes_[3].w + 10) return;
    }
    Rect(At(x, y, w, h), kShell, h / 2, 1, kRing);
    Label(At(x, y, w, h), status, size, kSecondary, Font::Regular, Align::Center);
}

void LibraryScene::DrawDock()
{
    const float dock_y = height_ - 96, dock_h = 76;
    Rect(At(margin_, dock_y, width_ - 2 * margin_, dock_h), 0xf20c1329, 26, 1.2f, kPanelEdge, .96f);
    Rect(At(margin_ + 20, dock_y + 2, width_ - 2 * margin_ - 40, 1.5f), 0x996fe3ff, 0, 0, 0, .45f);
}

void LibraryScene::DrawNavigation(const Box& box, const std::string& icon, const std::string& text, bool selected,
                                  int index, std::function<void()> action, const std::string& avatar)
{
    const bool focused = device_ != InputDevice::Mouse && zone_ == kTop && top_index_ == index;
    const bool marked = selected || focused;
    // Wide header tabs stay one line whatever the language names them.
    const bool inline_item = box.w > box.h * 1.7f || (form_ == Form::Wide && index <= 4);
    float disc = 0, disc_x = 0, disc_y = 0;
    Box label = box;
    if (inline_item)
    {
        disc = box.h - 22;
        disc_x = box.x + 10;
        disc_y = box.y + (box.h - disc) / 2;
        label = {box.x + 10 + disc + 8, box.y, box.w - disc - 22, box.h};
    }
    else
    {
        disc = std::min({dock_ ? 36.f : 44.f, box.w * .62f, box.h * .58f});
        disc_x = box.x + (box.w - disc) / 2;
        disc_y = box.y + 3;
        label = {box.x, box.y + disc + 6, box.w, box.h - disc - 6};
    }
    if (marked)
        Rect(box, 0x3d6fe3ff, inline_item ? box.h / 2 : 16, focused ? 2 : 1.4f, kCyan, .9f);
    const auto disc_box = At(disc_x, disc_y, disc, disc);
    Rect(disc_box, focused ? 0xff2a4a7a : 0x66101a33, disc / 2, marked ? 1.5f : 1, marked ? kCyan : kRing);
    Icon(At(disc_x + disc / 4, disc_y + disc / 4, disc / 2, disc / 2), icon, marked ? kCyan : kText);
    if (!avatar.empty()) Image(disc_box, avatar, disc / 2);
    if (!text.empty())
        Label(label, text, inline_item ? 14 : (dock_ ? 8.5f : box.w < 90 ? 10.5f : 11.5f), marked ? kText : kSecondary,
              Font::Bold, Align::Center, dock_, dock_ ? false : true);
    Clickable(box, [this, index, action](int) {
        if (busy_) return;
        zone_ = kTop;
        top_index_ = index;
        action();
    });
}

void LibraryScene::DrawLibrary()
{
    DrawHeader();
    if (dock_) DrawDock();
    const bool searching = !query_.empty();
    const char* const icons[] = {"trophy", "clock", "grid"};
    for (int i = 0; i < 3; ++i)
        DrawNavigation(nav_boxes_[i], icons[i], Tr(kSections[i]),
                       (section_ == i || (i == 2 && section_ == 3)) && !searching, i + 1, [this, i] { OpenSection(i); },
                       {});
    DrawNavigation(nav_boxes_[3], "search", Tr("Rechercher"), searching, 4, [this] { ShowSearch(); }, {});
    DrawNavigation(nav_boxes_[4], "account", Tr("Compte"), false, 5, [this] { ShowAccount(); },
                   profile_.avatar_url);
    DrawNavigation(nav_boxes_[5], "settings", Tr("Réglages"), false, 6, [this] { ShowSettings(-1); }, {});

    // Section heading, catalogue count, and the last status in the corner.
    const float y = content_top_;
    const auto heading = searching ? Tr("Rechercher") : Tr(kSections[section_]);
    Rect(At(margin_, y + 12, 4, heading_h_ - 24), kCyan, 2);
    Label(At(margin_ + 14, y, width_ * .58f, heading_h_), heading, form_ == Form::Phone ? 20 : 22, kText, Font::Bold);
    const float heading_width = Width(heading, form_ == Form::Phone ? 20 : 22, Font::Bold);
    if (!shown_.empty())
    {
        const auto count = TrFormat("{} jeux", {std::to_string(shown_.size())});
        const float w = Width(count, 12, Font::Bold) + 22, h = 24;
        const float x = margin_ + 14 + heading_width + 10;
        Rect(At(x, y + (heading_h_ - h) / 2, w, h), 0x3310d0ff, h / 2, 1, 0x556fe3ff, .9f);
        Label(At(x, y + (heading_h_ - h) / 2, w, h), count, 12, kCyan, Font::Bold, Align::Center);
    }
    if (!message_.empty())
        Label(At(width_ * .45f, y, width_ - margin_ - width_ * .45f, heading_h_), message_, 12,
              busy_ ? kCyan : kAmber, Font::Regular, Align::Right, false, true);

    DrawCovers();
    DrawDetails();
    Label(At(margin_, hints_y_, width_ - 2 * margin_ - 80, 22),
          form_ == Form::Phone ? CompactHints() : Hints(), form_ == Form::Phone ? 10 : 12, kSecondary);
    Label(At(width_ - margin_ - 76, hints_y_, 76, 22), VersionLabel(), 11, kSecondary, Font::Regular, Align::Right);
}

void LibraryScene::DrawCovers()
{
    first_ = selected_ / kPageSize * kPageSize;
    const std::size_t last = std::min(first_ + kPageSize, shown_.size());
    const bool ranked = section_ == 0 && query_.empty();
    const auto plan = client_->Plan();
    const float grow = Progress(grow_started_, 160ms);

    if (shown_.empty())
    {
        Rect(At(margin_, covers_top_, width_ - 2 * margin_, card_height_), 0x55101a33, 22, 1, kPanelEdge);
        Icon(At(width_ / 2 - 24, covers_top_ + card_height_ * .28f, 48, 48), "grid", kSecondary);
        Label(At(margin_ + 16, covers_top_ + card_height_ * .28f + 58, width_ - 2 * margin_ - 32, 46),
              Tr("Aucun jeu dans cette rubrique."), 17, kSecondary, Font::Regular, Align::Center);
        return;
    }

    if (simple_)
    {
        const float row = 52, width = std::min(width_ - 2 * margin_ - 8, 620.f);
        const std::size_t visible = static_cast<std::size_t>(std::max(2.f, (card_height_) / row));
        first_ = selected_ / visible * visible;
        const std::size_t end = std::min(first_ + visible, shown_.size());
        track_length_ = margin_ * 2 + float(end - first_) * row;
        track_to_ = std::clamp(track_to_, 0.f, std::max(0.f, track_length_ - width_));
        const float offset = TrackOffset();
        for (std::size_t i = first_; i < end; ++i)
        {
            const float top = covers_top_ + (i - first_) * row - offset;
            if (top < covers_top_ - row || top > covers_top_ + card_height_) continue;
            const auto box = At(margin_ + 6, top, width, row - 6);
            const bool chosen = i == selected_;
            Rect(box, chosen ? 0x4d6fe3ff : kShell, 14, chosen ? 2 : 1, chosen ? kCyan : kRing);
            Label(At(margin_ + 22, top, width - 36, row - 6),
                  (ranked ? "#" + std::to_string(i + 1) + "  " : std::string()) + shown_[i].title, 16,
                  chosen ? kText : kSecondary, Font::Bold);
            Clickable(box, [this, i](int clicks) { CoverClicked(i, clicks); });
        }
        // Keep the old vertical list semantics of the simple layout.
        first_ = selected_ / kPageSize * kPageSize;
        return;
    }

    track_length_ = margin_ * 2 + float(last - first_) * (card_width_ + card_gap_) - card_gap_;
    const float limit = std::max(0.f, track_length_ - width_);
    track_to_ = std::clamp(track_to_, 0.f, limit);
    if (track_from_ > limit) track_from_ = limit;
    const float offset = TrackOffset();
    for (std::size_t i = first_; i < last; ++i)
    {
        const auto& game = shown_[i];
        const auto presentation = PresentLibraryGame(game, plan);
        const bool chosen = i == selected_;
        const float factor = chosen ? grow : i == shrinking_ ? 1 - grow : 0;
        const float extra = .03f * factor;
        const float x = margin_ + (i - first_) * (card_width_ + card_gap_) - offset;
        if (x + card_width_ < -24 || x > width_ + 24) continue;
        const auto box = At(x - card_width_ * extra, covers_top_ - card_height_ * extra,
                            card_width_ * (1 + 2 * extra), card_height_ * (1 + 2 * extra));
        if (chosen) Rect(At(x - 5, covers_top_ - 5, card_width_ + 10, card_height_ + 10), 0x266fe3ff, 22, 1.8f, kCyan);
        Rect(box, kCard, 18);
        Label(At(x + 8, covers_top_, card_width_ - 16, card_height_), game.title, 15, kSecondary, Font::Bold,
              Align::Center, true);
        Image(box, ResizeAmazonImageUrl(presentation.cover, 480), 18);
        Rect(At(x + 10, covers_top_ + 3, card_width_ - 20, 1.5f), 0x33ffffff, 1, 0, 0, .6f);
        Rect(box, 0, 18, chosen ? 2.5f : 1, chosen ? kCyan : kQuiet);
        if (ranked)
        {
            const auto badge = At(x + 10, covers_top_ + 10, 38, 25);
            Rect(badge, 0xcc7a5cff, 12, 1, 0x66ffffff);
            Label(badge, "#" + std::to_string(i + 1), 13, 0xffffffff, Font::Bold, Align::Center);
        }
        if (presentation.locked)
        {
            const auto holder = At(x + card_width_ - 36, covers_top_ + 9, 27, 27);
            Rect(holder, 0xdd080e20, 13, 1, kPanelEdge);
            Icon(holder, "lock", kText);
        }
        Clickable(box, [this, i](int clicks) { CoverClicked(i, clicks); });
    }

    // The page turns: a soft edge on both sides of the carousel.
    if (offset > 1) Rect(At(0, covers_top_, margin_ + 16, card_height_), 0x66060a18, 0, 0, 0, 1);
    if (offset + width_ < track_length_)
        Rect(At(width_ - margin_ - 16, covers_top_, margin_ + 16, card_height_), 0x66060a18, 0, 0, 0, 1);
}

void LibraryScene::Pill(Box box, const std::string& title, bool primary, bool focused, std::function<void()> action)
{
    if (primary)
        Rect({box.x - 3, box.y - 3, box.w + 6, box.h + 6}, 0x336fe3ff, box.h / 2 + 3, 0, 0, .9f);
    Rect(box, primary ? kPill : kShell, box.h / 2, focused ? 3 : (primary ? 0 : 1.f), focused ? kCyan : kRing);
    Label(box, title, primary ? 17 : 15, primary ? kInk : kText, Font::Bold, Align::Center);
    Clickable(box, [action](int) { action(); });
}

void LibraryScene::DrawDetails()
{
    if (shown_.empty() || selected_ >= shown_.size()) return;
    const auto& game = shown_.at(selected_);
    const auto presentation = PresentLibraryGame(game, client_->Plan());
    const bool keys = device_ != InputDevice::Mouse;
    const bool compact = form_ != Form::Wide;
    const float card_x = margin_, card_w = width_ - 2 * margin_;
    Rect(At(card_x, details_top_, card_w, details_height_), 0xcc0c1428, 20, 1.2f, kPanelEdge);
    Rect(At(card_x + 18, details_top_ + 2, card_w - 36, 1.5f), 0x556fe3ff, 1, 0, 0, .6f);
    const float padding = compact ? 18.f : 24.f;
    const float play_w = compact ? card_w - padding * 2 : std::min(190.f, card_w * .24f);
    const float text_w = compact ? card_w - padding * 2 : card_w - padding * 2 - play_w - 20;
    const float button_h = compact ? 50.f : 48.f;
    const float button_y = details_top_ + details_height_ - button_h - 16;
    const bool room_beside = compact && card_w >= 500;
    float y = details_top_ + 16;
    Label(At(card_x + padding, y, text_w, 38), game.title, compact ? 23 : 28, kText, Font::Bold, Align::Left, false,
          true);
    y += compact ? 34 : 40;
    float x = card_x + padding;
    if (!presentation.offer.empty())
    {
        const float w = Width(presentation.offer, 12, Font::Bold) + 20;
        Rect(At(x, y, w, 24), presentation.locked ? 0x33ffc98a : 0x336ef0c8, 12, 1,
             presentation.locked ? kAmber : kGreen);
        Label(At(x, y, w, 24), presentation.offer, 12, presentation.locked ? kAmber : kGreen, Font::Bold,
              Align::Center);
        x += w + 10;
    }
    Label(At(x, y, card_x + card_w - padding - x, 24), presentation.metadata, 12, kSecondary, Font::Regular,
          Align::Left, false, true);
    y += 30;
    if (!game.description.empty())
    {
        std::string description = game.description;
        std::replace(description.begin(), description.end(), '\n', ' ');
        const float lower = compact && !room_beside ? button_y - 48 : button_y - 10;
        Label(At(card_x + padding, y + 2, text_w, std::max(24.f, lower - y)), description, compact ? 13 : 12,
              kSecondary, Font::Regular, Align::Left, true, false);
    }

    if (compact)
    {
        const float width = room_beside ? 210.f : card_w - padding * 2;
        const float left = room_beside ? card_x + card_w - padding - width : card_x + padding;
        Pill(At(left, button_y, width, button_h), "▶   " + Tr("JOUER"), true, keys && zone_ == kActions && action_index_ == kPlay,
             [this] {
                 zone_ = kActions;
                 action_index_ = kPlay;
                 PlaySelected();
             });
    }
    else
        Pill(At(card_x + card_w - padding - play_w, button_y, play_w, button_h), "▶   " + Tr("JOUER"), true,
             keys && zone_ == kActions && action_index_ == kPlay, [this] {
                 zone_ = kActions;
                 action_index_ = kPlay;
                 PlaySelected();
             });

    if (shown_.size() > kPageSize)
    {
        const std::size_t pages = (shown_.size() + kPageSize - 1) / kPageSize, page = first_ / kPageSize;
        const float cy = compact ? (room_beside ? button_y + 7 : button_y - 44) : details_top_ + details_height_ - 44;
        const float cx = card_x + padding;
        if (page > 0)
            Pill(At(cx, cy, 34, 34), "‹", false, keys && zone_ == kActions && action_index_ == kPrevious, [this] {
                zone_ = kActions;
                action_index_ = kPrevious;
                TurnPage(-1);
            });
        Label(At(cx + 40, cy, 64, 34), std::to_string(page + 1) + " / " + std::to_string(pages), 12, kSecondary,
              Font::Bold, Align::Center);
        if (page + 1 < pages)
            Pill(At(cx + 110, cy, 34, 34), "›", false, keys && zone_ == kActions && action_index_ == kNext, [this] {
                zone_ = kActions;
                action_index_ = kNext;
                TurnPage(1);
            });
    }
    if (busy_)
    {
        const float w = 118;
        const float cancel_x = compact ? card_x + card_w - padding - w : card_x + padding;
        Pill(At(cancel_x, button_y, w, button_h), Tr("Annuler"), false, keys, [this] { Cancel(); });
    }
}

void LibraryScene::SignInButton(const Box& box, const std::string& title, bool primary, std::function<void()> action)
{
    const std::size_t index = login_count_++;
    sign_in_actions_.push_back(action);
    const bool focused = device_ != InputDevice::Mouse && index == login_focus_;
    Rect(box, primary ? (focused ? 0xff7ee8ff : kPill) : (focused ? 0x3d6fe3ff : kShell), box.h / 2,
         focused ? 2.5f : (primary ? 0 : 1.f), focused ? kCyan : kRing);
    Label(box, title, primary ? 15 : 14, primary ? kInk : kText, Font::Bold, Align::Center);
    Clickable(box, [this, index, action](int) {
        login_focus_ = index;
        action();
    });
}

void LibraryScene::OpenSignIn()
{
    sign_in_open_ = true;
    login_focus_ = 0;
    host_.Redraw();
}

void LibraryScene::CloseSignIn()
{
    sign_in_open_ = false;
    host_.Redraw();
}

void LibraryScene::DrawGuest()
{
    DrawHeader();
    if (dock_) DrawDock();
    const char* const icons[] = {"trophy", "clock", "grid"};
    for (int i = 0; i < 3; ++i)
        DrawNavigation(nav_boxes_[i], icons[i], Tr(kSections[i]), false, i + 1, [this] { OpenSignIn(); }, {});
    DrawNavigation(nav_boxes_[3], "search", Tr("Rechercher"), false, 4, [this] { OpenSignIn(); }, {});
    DrawNavigation(nav_boxes_[4], "account", Tr("Compte"), false, 5, [this] { OpenSignIn(); }, {});
    DrawNavigation(nav_boxes_[5], "settings", Tr("Réglages"), false, 6, [this] { ShowSettings(-1); }, {});

    // The welcome card: the dashboard, waiting for an Amazon account.
    const bool compact = form_ != Form::Wide;
    if (!message_.empty())
        Label(At(margin_, content_top_, width_ - 2 * margin_, 24), message_, 12, busy_ ? kCyan : kAmber,
              Font::Regular, Align::Right);
    const float w = compact ? width_ - 2 * margin_ : std::min(660.f, width_ - 2 * margin_);
    const float h = std::min(compact ? 330.f : 286.f, hints_y_ - content_top_ - 12);
    const float x = (width_ - w) / 2, top = content_top_ + std::max(0.f, (hints_y_ - content_top_ - h) / 2);
    Rect(At(x, top, w, h), 0xd9101830, 26, 1.5f, kPanelEdge);
    Rect(At(x, top, w, 3), kCyan, 2, 0, 0, .85f);
    const float seconds = std::chrono::duration<float>(last_frame_ - wall_start_).count();
    // A planet with its rings, to the right of the card on wide windows.
    const float planet = compact ? 92.f : 150.f;
    const float px = x + w - planet - (compact ? 18.f : 34.f), py = top + (compact ? 14.f : 24.f);
    Rect(At(px, py, planet, planet), 0x331e6cff, planet / 2, 1.5f, 0x666fe3ff, .9f);
    Rect(At(px + planet * .18f, py + planet * .18f, planet * .64f, planet * .64f), 0x332f8cff, planet * .32f, 0, 0,
         .9f);
    Rect(At(px + planet * .3f, py + planet * .3f, planet * .4f, planet * .4f), 0x44a98cff, planet * .2f, 0, 0, .7f);
    Rect(At(px - planet * .22f, py + planet * .42f, planet * 1.44f, planet * .18f), 0, planet * .09f, 1.2f,
        0x886fe3ff, .5f + .2f * std::sin(seconds * .5f));
    const float text_w = compact ? w - 36 : w - 36 - (planet + 20);
    Label(At(x + 22, top + (compact ? 50.f : 30.f), text_w, compact ? 56.f : 70.f),
          compact ? Tr("Amazon Luna, en plein écran") : Tr("Ton espace de jeu Luna"), compact ? 21 : 24, kText,
          Font::Bold, Align::Left, true);
    Label(At(x + 22, top + (compact ? 110.f : 100.f), text_w, compact ? 84.f : 74.f),
          Tr("Connecte ton compte Amazon pour parcourir le catalogue et lancer une partie."), compact ? 13 : 14,
          kSecondary, Font::Regular, Align::Left, true, false);
    // What the console offers, in three chips, where a wide card leaves room.
    if (!compact)
    {
        const char* const icons[] = {"grid", "gamepad", "display"};
        const char* const labels[] = {"Catalogue", "Manette", "1080p · 60"};
        float chip = x + 22;
        const float chip_y = top + 178;
        for (int i = 0; i < 3; ++i)
        {
            const std::string title = i == 2 ? std::string(labels[i]) : Tr(labels[i]);
            const float chip_w = Width(title, 11, Font::Bold) + 40;
            if (chip + chip_w > x + w - 16) break;
            Rect(At(chip, chip_y, chip_w, 26), 0x3310d0ff, 13, 1, kPanelEdge, .9f);
            Icon(At(chip + 10, chip_y + 5, 16, 16), icons[i], kCyan);
            Label(At(chip + 30, chip_y, chip_w - 36, 26), title, 11, kSecondary, Font::Bold);
            chip += chip_w + 8;
        }
    }
    const float button_h = 46;
    float by = top + h - button_h - 20;
    const float primary_w = compact ? w - 44 : 176, secondary_w = compact ? w - 44 : 132;
    if (compact) by = top + h - button_h * 2 - 28;
    const bool connect_focused = device_ != InputDevice::Mouse && zone_ == kActions && action_index_ == 0;
    const bool settings_focused = device_ != InputDevice::Mouse && zone_ == kActions && action_index_ == 1;
    Rect(At(x + 22, by, primary_w, button_h), connect_focused ? 0xff7ee8ff : kPill, button_h / 2,
         connect_focused ? 2.5f : 0, kCyan);
    Label(At(x + 22, by, primary_w, button_h), Tr("Se connecter"), 15, kInk, Font::Bold, Align::Center);
    Clickable(At(x + 22, by, primary_w, button_h), [this](int) {
        zone_ = kActions;
        action_index_ = 0;
        OpenSignIn();
    });
    const float sx = compact ? x + 22 : x + 22 + primary_w + 12, sy = compact ? by + button_h + 10 : by;
    Rect(At(sx, sy, secondary_w, button_h), settings_focused ? 0x3d6fe3ff : kShell, button_h / 2,
         settings_focused ? 2.5f : 1, settings_focused ? kCyan : kRing);
    Label(At(sx, sy, secondary_w, button_h), Tr("Réglages"), 14, kText, Font::Bold, Align::Center);
    Clickable(At(sx, sy, secondary_w, button_h), [this](int) {
        zone_ = kActions;
        action_index_ = 1;
        ShowSettings(-1);
    });
    Label(At(margin_, hints_y_, width_ - 2 * margin_ - 70, 22),
          form_ == Form::Phone ? CompactHints() : Hints(), form_ == Form::Phone ? 10 : 12, kSecondary);
    Label(At(width_ - margin_ - 70, hints_y_, 70, 22), VersionLabel(), 11, kSecondary, Font::Regular, Align::Right);
}

void LibraryScene::DrawSignIn()
{
    // The dashboard dims; the account forms open where the account disc is.
    Rect({0, 0, pixel_width_, pixel_height_}, 0x8c04070f);
    Clickable({0, 0, pixel_width_, pixel_height_}, [this](int) {
        if (!busy_) CloseSignIn();
    });
    const bool wide = form_ == Form::Wide;
    const bool code = !code_.empty();
    const float w = wide ? std::min(430.f, width_ - 2 * margin_) : width_ - 2 * margin_;
    const float side = std::min(126.f, w * .34f);
    float h = 24 + 44;
    h += saved_ ? 116 : 156;
    h += 52;
    if (code) h += side + 42;
    if (!message_.empty()) h += 40;
    if (busy_) h += 50;
    h = std::min(h, height_ - 20);
    const float x = wide ? std::max(margin_, nav_boxes_[4].x + nav_boxes_[4].w - w) : margin_;
    const float top = wide ? header_h_ + 2 : height_ - 12 - h;
    sign_in_box_ = At(x, top, w, h);
    Rect(sign_in_box_, 0xff0f1830, 22, 1.6f, kCyan, 1);
    Rect(At(x + 20, top + 1.5f, w - 40, 2.5f), kCyan, 1.2f, 0, 0, .8f);
    Clickable(sign_in_box_, [](int) {});
    login_count_ = 0;
    sign_in_actions_.clear();
    float y = top + 18;
    Label(At(x + 22, y, w - 74, 30), Tr("Connexion Amazon"), 19, kText, Font::Bold);
    Rect(At(x + w - 42, y - 2, 28, 28), kShell, 14, 1, kRing);
    Label(At(x + w - 42, y - 2, 28, 28), "✕", 13, kSecondary, Font::Bold, Align::Center);
    Clickable(At(x + w - 42, y - 2, 28, 28), [this](int) {
        if (!busy_) CloseSignIn();
    });
    y += 40;
    const float inner = w - 44;
    if (saved_)
    {
        SignInButton(At(x + 22, y, inner, 46), Tr("Réessayer le chargement"), true, [this] { Connect(); });
        y += 56;
        SignInButton(At(x + 22, y, inner, 46), Tr("Se déconnecter"), false, [this] { ConfirmSignOut(); });
        y += 60;
    }
    else
    {
        std::string market = market_;
        for (const auto& entry : luna::AmazonMarkets())
            if (entry.code == market_) market = entry.native_name;
        Label(At(x + 22, y, inner, 18), Tr("Pays du compte"), 12, kSecondary);
        y += 20;
        SignInButton(At(x + 22, y, inner, 44), market + "   ▾", false, [this] { ShowMarkets(); });
        y += 54;
        SignInButton(At(x + 22, y, inner, 48), Tr("Créer un code"), true, [this] { Connect(); });
        y += 62;
    }
    SignInButton(At(x + 22, y, inner, 40), Tr("Réglages"), false, [this] {
        CloseSignIn();
        ShowSettings(-1);
    });
    y += 48;
    if (code)
    {
        Rect(At(x + 22, y, side + 16, side + 16), 0xffffffff, 12);
        const auto qr = MakeDeviceQr(code_address_);
        if (qr.size)
        {
            const float cell = side / qr.size;
            for (int row = 0; row < qr.size; ++row)
                for (int column = 0; column < qr.size; ++column)
                    if (qr.dark[row * qr.size + column])
                        Rect(At(x + 30 + column * cell, y + 8 + row * cell, cell + .06f, cell + .06f), 0xff06101f);
        }
        const float right = x + 30 + side + 10, right_w = w - (right - x) - 22;
        Label(At(right, y + 2, right_w, 20), Tr("Code Amazon"), 11, kSecondary, Font::Bold);
        Label(At(right, y + 22, right_w, 34), code_, 28, kText, Font::Mono);
        Label(At(right, y + 56, right_w, 40), code_address_, 10, kCyan, Font::Regular, Align::Left, true, false);
        Rect(At(right, y + side - 8, right_w, 38), 0x3d6fe3ff, 19, 1.4f, kCyan);
        Label(At(right, y + side - 8, right_w, 38), Tr("Ouvrir la page Amazon"), 12, kText, Font::Bold, Align::Center);
        Clickable(At(right, y + side - 8, right_w, 38), [this](int) { host_.OpenUrl(code_address_); });
        y += side + 42;
    }
    if (!message_.empty())
    {
        Label(At(x + 22, y, inner, 36), message_, 12, busy_ ? kCyan : kAmber, Font::Regular, Align::Left, true, false);
        y += 40;
    }
    if (busy_)
    {
        const int active = LaunchPulseIndex(Clock::now() - loading_since_);
        for (int i = 0; i < 3; ++i)
            Rect(At(x + 22 + i * 18, y + 8, 9, 9), kCyan, 4.5f, 0, 0, i == active ? 1 : .22f);
        SignInButton(At(x + 22 + 70, y, inner - 70, 38), Tr("Annuler"), false, [this] { Cancel(); });
    }
}

std::string LibraryScene::Name(input::PadButton button) const { return input::PadButtonName(family_, button); }

std::string LibraryScene::Hints() const
{
    using input::PadButton;
    const auto preferences = LoadPlaybackPreferences();
    const std::string fullscreen = host_.Fullscreen() ? "Esc  " + Tr("Fenêtre") : "F11  " + Tr("Plein écran");
    switch (device_)
    {
    case InputDevice::Gamepad:
        return Name(preferences.swap_ab ? PadButton::B : PadButton::A) + "  " + Tr("Valider") + "    " +
               Name(preferences.swap_ab ? PadButton::A : PadButton::B) + "  " + Tr("Retour") + "    " +
               Name(PadButton::Menu) + "  " + Tr("Menu") +
               (preferences.virtual_keyboard && client_ ? "    " + input::KeyboardChordName(family_) + "  " + Tr("Clavier") : "") +
               "    " + TrFormat("Quitter une partie : {}", {input::ExitChordName(family_)});
    case InputDevice::Keyboard:
        return "← → ↑ ↓ " + Tr("Naviguer") + "    ↵ " + Tr("Valider") + "    ⌫ " + Tr("Retour") + "    " + fullscreen;
    case InputDevice::Mouse:
        return client_ ? Tr("Double-clic : jouer") + "    " + fullscreen : fullscreen;
    }
    return {};
}

std::string LibraryScene::CompactHints() const
{
    // On a phone the bar is short: the gestures, without the words that repeat.
    switch (device_)
    {
    case InputDevice::Gamepad: return "Ⓐ " + Tr("Valider") + "   Ⓑ " + Tr("Retour") + "   ☰ " + Tr("Menu");
    case InputDevice::Keyboard: return "← → ↑ ↓   ↵   ⌫   " + std::string(host_.Fullscreen() ? "Esc" : "F11");
    case InputDevice::Mouse: return width_ < 460 ? Tr("Double-clic : jouer") : Tr("Double-clic : jouer") + "   " +
        std::string(host_.Fullscreen() ? "Esc" : "F11");
    }
    return {};
}

void LibraryScene::DrawPanel()
{
    Rect({0, 0, pixel_width_, pixel_height_}, 0x9c04070f);
    Clickable({0, 0, pixel_width_, pixel_height_}, [this](int) {
        if (panel_back_) panel_back_();
    });
    const bool compact = form_ != Form::Wide;
    const float width = std::min(keyboard_ ? (compact ? width_ - 16 : 900.f) : (compact ? width_ - 16 : 640.f),
                                 width_ - 16);
    const float inner = width - 48;
    const float key_unit = std::clamp((inner - 26) / 12.f, 18.f, 64.f);
    const float key_height = key_unit * .82f, key_gap = std::max(3.f, key_unit * .1f);
    const float keyboard_height = keyboard_ ? keyboard_->Rows().size() * (key_height + key_gap) + 32 : 0;
    const float field_height = field_ ? 62 + keyboard_height : 0;
    std::vector<int> buttons;
    for (std::size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].kind == 4) buttons.push_back(static_cast<int>(i));
    const float bar = buttons.empty() ? 0 : 74;
    const auto height_of = [&](const Row& row) -> float {
        switch (row.kind)
        {
        case 1: return 38;
        case 2: return 32;
        case 3: return host_.TextHeight(row.title, 15 * scale_, Font::Regular, inner * scale_) / scale_ + 12;
        case 4: return 0;
        default: return 46;
        }
    };
    const float max_height = height_ - 14;
    const float limit = std::max(80.f, max_height - 76 - field_height - bar - 18);
    const auto fits = [&](int first, int last) {
        float total = 0;
        for (int i = first; i <= last; ++i) total += height_of(rows_[i]);
        return total <= limit;
    };
    const int list_focus = panel_focus_ >= 0 && rows_[panel_focus_].kind == 4 ? -1 : panel_focus_;
    if (list_focus >= 0 && list_focus < panel_first_) panel_first_ = list_focus;
    while (list_focus >= 0 && !fits(panel_first_, list_focus)) ++panel_first_;
    if (panel_first_ > 0 && rows_[panel_first_ - 1].kind == 1 && list_focus >= 0 && fits(panel_first_ - 1, list_focus))
        --panel_first_;
    int last = panel_first_;
    float height = 0;
    while (last < static_cast<int>(rows_.size()) && fits(panel_first_, last)) height += height_of(rows_[last++]);
    const float card_height = std::min(max_height, 76 + field_height + height + bar + 18);
    const float left = (width_ - width) / 2;
    const float top = std::max(8.f, compact ? height_ - 12 - card_height : (height_ - card_height) / 2);
    Rect(At(left, top, width, card_height), 0xff0f1830, 24, 1.5f, kPanelEdge);
    Rect(At(left + 18, top + 1.5f, width - 36, 2.5f), kCyan, 1.2f, 0, 0, .8f);
    Clickable(At(left, top, width, card_height), [](int) {});
    Label(At(left + 24, top + 20, inner, 38), panel_title_, 21, kText, Font::Bold);
    if (panel_first_ > 0) Label(At(left + width - 42, top + 26, 20, 20), "▲", 11, kSecondary);
    if (last < static_cast<int>(rows_.size()))
        Label(At(left + width - 42, top + card_height - 28, 20, 20), "▼", 11, kSecondary);
    const bool keys = device_ != InputDevice::Mouse;
    float y = top + 70;
    if (field_)
    {
        // The search field: text centred with a margin, caret at the end.
        Rect(At(left + 24, y, inner, 48), kCard, 12, 2, kCyan);
        const bool empty = field_text_.empty();
        const bool caret = field_focused_ && (std::chrono::duration_cast<std::chrono::milliseconds>(
                                                  Clock::now().time_since_epoch()).count() / 530) % 2 == 0;
        Label(At(left + 38, y, inner - 28, 48), empty ? Tr("Titre du jeu") : field_text_ + (caret ? "|" : ""), 17,
              empty ? kSecondary : kText);
        Clickable(At(left + 24, y, inner, 48), [this](int) { field_focused_ = true; });
        if (keyboard_) DrawKeyboard(left + 24, y + 58, inner);
        y += field_height;
    }
    for (int i = panel_first_; i < last; ++i)
    {
        const auto& row = rows_[i];
        const float row_height = height_of(row);
        if (row.kind == 4) continue;
        if (row.kind == 1)
            Label(At(left + 26, y + 8, inner, 30), row.title, 12, kCyan, Font::Bold);
        else if (row.kind == 2)
            Label(At(left + 26, y, inner, row_height), row.title, 14, kSecondary);
        else if (row.kind == 3)
            Label(At(left + 26, y + 4, inner, row_height), row.title, 14, kText, Font::Regular, Align::Left, true, false);
        else
        {
            const auto box = At(left + 16, y + 2, width - 32, row_height - 4);
            const bool focused = i == panel_focus_ && (keys || !field_);
            Rect(box, focused ? 0x3d6fe3ff : 0x1affffff, 12, focused && keys ? 2 : 0, kCyan);
            Label(At(left + 28, y + 2, inner * .62f, row_height - 4), (row.checked ? "✓  " : "") + row.title, 15,
                  row.checked ? kCyan : kText, row.checked ? Font::Bold : Font::Regular);
            if (!row.value.empty())
                Label(At(left + 16 + inner * .62f, y + 2, width - 44 - inner * .62f, row_height - 4), row.value + "   ›",
                      13, kSecondary, Font::Regular, Align::Right);
            Clickable(box, [this, i](int) {
                panel_focus_ = i;
                if (rows_[i].action) rows_[i].action();
            });
        }
        y += row_height;
    }
    // Buttons along the bottom: the first on the left, the main one on the far right.
    float right = left + width - 24;
    for (std::size_t n = 0; n < buttons.size(); ++n)
    {
        const int i = buttons[buttons.size() - 1 - n];
        const bool primary = n == 0;
        const float button_width = std::max(118.f, Width(rows_[i].title, 15, Font::Bold) + 38);
        const bool leftmost = n + 1 == buttons.size() && buttons.size() > 1;
        const float x = leftmost ? left + 24 : right - button_width;
        right = x - 12;
        const auto box = At(x, top + card_height - 18 - 46, button_width, 46);
        const bool focused = i == panel_focus_ && keys && !field_focused_;
        if (primary) Rect(At(x - 2, top + card_height - 20 - 46, button_width + 4, 50), 0x2e6fe3ff, 25, 0, 0, 1);
        Rect(box, primary ? kPill : kShell, 23, focused ? 2.5f : (primary ? 0 : 1), focused ? kCyan : kRing);
        Label(box, rows_[i].title, 15, primary ? kInk : kText, Font::Bold, Align::Center);
        Clickable(box, [this, i](int) {
            panel_focus_ = i;
            if (rows_[i].action) rows_[i].action();
        });
    }
}

void LibraryScene::DrawKeyboard(float left, float top, float width)
{
    const auto& rows = keyboard_->Rows();
    const float unit = std::clamp((width - 26) / 12.f, 18.f, 64.f);
    const float gap = std::max(3.f, unit * .1f), height = unit * .82f;
    float y = top;
    for (std::size_t r = 0; r < rows.size(); ++r)
    {
        int units = 0;
        for (const auto& key : rows[r]) units += key.span;
        float x = left + (width - (units * unit)) / 2;
        for (std::size_t c = 0; c < rows[r].size(); ++c)
        {
            const auto& key = rows[r][c];
            const auto box = At(x, y, key.span * unit - gap, height);
            const bool focused = r == keyboard_->Row() && c == keyboard_->Column();
            const bool active = key.kind == KeyKind::Shift && keyboard_->Shifted();
            Rect(box, focused ? 0x3d6fe3ff : active ? 0x3d6fe3ff : kCard, 9, focused ? 2 : (active ? 1.5f : 0),
                 active ? kCyan : kRing);
            Label(box, key.label, key.span > 1 ? height * .38f : height * .46f, kText, Font::Bold, Align::Center);
            Clickable(box, [this, r, c](int) {
                if (!keyboard_) return;
                keyboard_->Focus(r, c);
                KeyboardMove(Move::Activate);
            });
            x += key.span * unit;
        }
        y += height + gap;
    }
    using input::PadButton;
    const bool swapped = LoadPlaybackPreferences().swap_ab;
    const std::string hint = Name(swapped ? PadButton::B : PadButton::A) + "  " + Tr("Saisir") + "    " +
        Name(swapped ? PadButton::A : PadButton::B) + "  " + Tr("Effacer") + "    " + Name(PadButton::X) + "  " +
        Tr("Espace") + "    " + Name(PadButton::Y) + "  " + Tr("Maj") + "    " + Name(PadButton::Menu) + "  " +
        Tr("Valider") + "    " + input::KeyboardChordName(family_) + "  " + Tr("Masquer le clavier");
    Label(At(left + 12, y + 4, width - 24, 28), hint, width < 500 ? 10 : 12, kSecondary, Font::Regular, Align::Center);
}

float LibraryScene::TrackOffset() const
{
    const float t = Progress(track_started_, 250ms);
    const float eased = 1 - (1 - t) * (1 - t) * (1 - t);
    return track_from_ + (track_to_ - track_from_) * eased;
}

void LibraryScene::SetTrack(float offset, bool animated)
{
    const float visible = simple_ ? 280 : width_;
    offset = std::clamp(offset, 0.f, std::max(0.f, track_length_ - visible));
    track_from_ = animated ? TrackOffset() : offset;
    track_to_ = offset;
    track_started_ = animated ? Clock::now() : Clock::time_point{};
}

void LibraryScene::FollowSelection(bool immediate)
{
    if (shown_.empty() || selected_ >= shown_.size()) return;
    first_ = selected_ / kPageSize * kPageSize;
    const std::size_t last = std::min(first_ + kPageSize, shown_.size());
    // As a float: an unsigned index would wrap below zero.
    const float index = static_cast<float>(selected_ - first_);
    if (simple_)
    {
        track_length_ = margin_ * 2 + (last - first_) * 52;
        const float top = index * 52;
        float offset = track_to_;
        if (top < offset) offset = top;
        if (top + 46 > offset + card_height_) offset = top + 46 - card_height_;
        SetTrack(offset, !immediate);
    }
    else
    {
        track_length_ = margin_ * 2 + float(last - first_) * (card_width_ + card_gap_) - card_gap_;
        const float centre = margin_ + index * (card_width_ + card_gap_) + card_width_ / 2;
        SetTrack(centre - width_ / 2, !immediate);
    }
    const auto presentation = PresentLibraryGame(shown_.at(selected_), client_->Plan());
    backdrop_wanted_ = ResizeAmazonImageUrl(presentation.backdrop, 1280);
    backdrop_due_ = Clock::now() + (immediate ? 0ms : 130ms);
}

void LibraryScene::Select(std::size_t index)
{
    if (index >= shown_.size() || busy_) return;
    const bool same_page = index / kPageSize == selected_ / kPageSize;
    shrinking_ = same_page ? selected_ : SIZE_MAX;
    selected_ = index;
    grow_started_ = same_page ? Clock::now() : Clock::time_point{};
    FollowSelection(!same_page);
    host_.Redraw();
}

void LibraryScene::TurnPage(int direction)
{
    const auto next = direction > 0 ? first_ + kPageSize : first_ == 0 ? shown_.size() : first_ - 1;
    if (next >= shown_.size() || busy_) return;
    selected_ = next;
    shrinking_ = SIZE_MAX;
    grow_started_ = {};
    FollowSelection(true);
    host_.Redraw();
}

void LibraryScene::OpenSection(int section)
{
    if (busy_ || !client_) return;
    const auto sections = std::array{LibrarySection::Top, LibrarySection::Recent, LibrarySection::All, LibrarySection::Premium};
    section_ = section;
    query_.clear();
    shown_ = LibraryGames(sections.at(section), shelves_, catalog_, client_->Plan());
    selected_ = 0;
    shrinking_ = SIZE_MAX;
    grow_started_ = {};
    track_from_ = track_to_ = 0;
    FollowSelection(true);
    host_.Redraw();
}

void LibraryScene::CoverClicked(std::size_t index, int clicks)
{
    if (busy_) return;
    zone_ = kCovers;
    // One click selects the cover; a double click opens the game. Selecting
    // and playing on the same click used to enter a game twice when the
    // window delivered the press and then the double-click.
    Select(index);
    if (clicks >= 2) PlaySelected();
}

void LibraryScene::Used(InputDevice device)
{
    active_at_ = Clock::now();
    if (device_ == device) return;
    device_ = device;
    host_.Redraw();
}



void LibraryScene::Navigate(Move move, InputDevice device)
{
    Used(device);
    if (panel_)
    {
        if (keyboard_ && field_) KeyboardMove(move);
        else PanelMove(move);
    }
    else if (settings_) SettingsMove(move);
    else if (loading_)
    {
        if (move == Move::Activate || move == Move::Back) Cancel();
    }
    else if (!client_ && sign_in_open_) LoginMove(move);
    else if (!client_) GuestMove(move);
    else LibraryMove(move);
    host_.Redraw();
}

void LibraryScene::LibraryMove(Move move)
{
    if (busy_)
    {
        if (move == Move::Activate || move == Move::Back) Cancel();
        return;
    }
    const bool searching = !query_.empty();
    const int active_top = searching ? 4 : std::min(section_, 2) + 1;
    switch (move)
    {
    case Move::Menu: ShowSettings(-1); return;
    case Move::Search: ShowSearch(); return;
    case Move::PreviousSection: OpenSection((std::min(section_, 2) + 2) % 3); return;
    case Move::NextSection: OpenSection((std::min(section_, 2) + 1) % 3); return;
    case Move::Back:
        if (searching) OpenSection(section_);
        return;
    default: break;
    }
    if (zone_ == kTop)
    {
        if (move == Move::Left) top_index_ = std::max(1, top_index_ - 1);
        else if (move == Move::Right) top_index_ = std::min(6, top_index_ + 1);
        else if (move == Move::Down && !shown_.empty()) zone_ = kCovers;
        else if (move == Move::Activate)
        {
            switch (top_index_)
            {
            case 1: case 2: case 3: OpenSection(top_index_ - 1); break;
            case 4: ShowSearch(); break;
            case 5: ShowAccount(); break;
            default: ShowSettings(-1); break;
            }
        }
    }
    else if (zone_ == kCovers)
    {
        const auto back = simple_ ? Move::Up : Move::Left, forward = simple_ ? Move::Down : Move::Right;
        const std::size_t last = std::min(first_ + kPageSize, shown_.size()) - 1;
        if (move == back)
        {
            if (selected_ > first_) Select(selected_ - 1);
            else if (first_ > 0) TurnPage(-1);
            else if (simple_) { zone_ = kTop; top_index_ = active_top; }
        }
        else if (move == forward)
        {
            if (selected_ < last) Select(selected_ + 1);
            else if (last + 1 < shown_.size()) TurnPage(1);
            else if (simple_) { zone_ = kActions; action_index_ = kPlay; }
        }
        else if (move == Move::Up) { zone_ = kTop; top_index_ = active_top; }
        else if (move == Move::Down) { zone_ = kActions; action_index_ = kPlay; }
        else if (move == Move::Activate) PlaySelected();
    }
    else
    {
        std::vector<int> order{kPlay};
        const std::size_t pages = (shown_.size() + kPageSize - 1) / kPageSize, page = first_ / kPageSize;
        if (shown_.size() > kPageSize && page > 0) order.push_back(kPrevious);
        if (shown_.size() > kPageSize && page + 1 < pages) order.push_back(kNext);
        auto at = std::ranges::find(order, action_index_);
        if (at == order.end()) at = order.begin();
        if (move == Move::Left && at != order.begin()) action_index_ = *(at - 1);
        else if (move == Move::Right && at + 1 != order.end()) action_index_ = *(at + 1);
        else if (move == Move::Up && !shown_.empty()) zone_ = kCovers;
        else if (move == Move::Activate)
        {
            if (*at == kPlay) PlaySelected();
            else TurnPage(*at == kNext ? 1 : -1);
        }
    }
}

void LibraryScene::LoginMove(Move move)
{
    if (move == Move::Menu) { CloseSignIn(); ShowSettings(-1); return; }
    if (move == Move::Back)
    {
        if (busy_) Cancel();
        else CloseSignIn();
        return;
    }
    if (sign_in_actions_.empty()) return;
    login_focus_ = std::min(login_focus_, sign_in_actions_.size() - 1);
    if (move == Move::Up || move == Move::Left)
        login_focus_ = login_focus_ == 0 ? sign_in_actions_.size() - 1 : login_focus_ - 1;
    else if (move == Move::Down || move == Move::Right)
        login_focus_ = (login_focus_ + 1) % sign_in_actions_.size();
    else if (move == Move::Activate && login_focus_ < sign_in_actions_.size())
    {
        const auto action = sign_in_actions_[login_focus_];
        action();
    }
}

// The dashboard without an account: the tabs open the sign-in forms, and the
// welcome card offers « Se connecter » and « Réglages ».
void LibraryScene::GuestMove(Move move)
{
    if (busy_) return;
    if (move == Move::Menu) { ShowSettings(-1); return; }
    if (move == Move::Search) { OpenSignIn(); return; }
    if (zone_ == kActions)
    {
        if (move == Move::Left || move == Move::Right) action_index_ = action_index_ == 0 ? 1 : 0;
        else if (move == Move::Up) zone_ = kTop, top_index_ = 5;
        else if (move == Move::Activate)
        {
            if (action_index_ == 0) OpenSignIn();
            else ShowSettings(-1);
        }
        return;
    }
    if (move == Move::Left) top_index_ = std::max(1, top_index_ - 1);
    else if (move == Move::Right) top_index_ = std::min(6, top_index_ + 1);
    else if (move == Move::Down) { zone_ = kActions; action_index_ = 0; }
    else if (move == Move::Activate)
    {
        if (top_index_ == 6) ShowSettings(-1);
        else OpenSignIn();
    }
    else if (move == Move::Back && sign_in_open_) CloseSignIn();
}

void LibraryScene::PanelMove(Move move)
{
    const int count = static_cast<int>(rows_.size());
    const bool on_button = panel_focus_ >= 0 && rows_[panel_focus_].kind == 4;
    const auto next = [&](int from, int direction) {
        for (int i = from + direction; i >= 0 && i < count; i += direction)
            if (rows_[i].kind == 0) return i;
        return -1;
    };
    const auto button = [&](int direction) {
        for (int i = panel_focus_ + direction; i >= 0 && i < count; i += direction)
            if (rows_[i].kind == 4) { panel_focus_ = i; return; }
    };
    switch (move)
    {
    case Move::Up:
        if (!on_button) { if (const int row = next(panel_focus_, -1); row >= 0) panel_focus_ = row; }
        else if (const int row = next(count, -1); row >= 0) panel_focus_ = row;
        else if (field_) field_focused_ = true;
        break;
    case Move::Down:
        if (field_focused_) { field_focused_ = false; panel_focus_ = count - 1; break; }
        if (on_button) break;
        if (const int row = next(panel_focus_, 1); row >= 0) panel_focus_ = row;
        else if (!rows_.empty() && rows_.back().kind == 4) panel_focus_ = count - 1;
        break;
    case Move::Left: if (on_button && !field_focused_) button(-1); break;
    case Move::Right: if (on_button && !field_focused_) button(1); break;
    case Move::Activate:
        if (field_ && field_focused_) SubmitSearch();
        else if (panel_focus_ >= 0 && rows_[panel_focus_].action) rows_[panel_focus_].action();
        break;
    case Move::Back:
    case Move::Menu:
        if (panel_back_) panel_back_();
        break;
    default: break;
    }
}

void LibraryScene::KeyboardMove(Move move)
{
    switch (move)
    {
    case Move::Left: keyboard_->Move(-1, 0); break;
    case Move::Right: keyboard_->Move(1, 0); break;
    case Move::Up: keyboard_->Move(0, -1); break;
    case Move::Down: keyboard_->Move(0, 1); break;
    case Move::Search: keyboard_->ToggleShift(); break;
    case Move::Space: field_text_ += ' '; break;
    case Move::Activate:
        if (keyboard_->Press(field_text_)) SubmitSearch();
        break;
    case Move::Back:
        // Delete, or hide the keyboard once the field is empty.
        if (field_text_.empty()) keyboard_.reset();
        else VirtualKeyboard::Backspace(field_text_);
        break;
    case Move::Menu: SubmitSearch(); break;
    default: break;
    }
}

void LibraryScene::ToggleKeyboard()
{
    if (!client_ || busy_ || loading_) return;
    if (!LoadPlaybackPreferences().virtual_keyboard && !keyboard_) return;
    if (!field_)
    {
        ShowSearch();
        if (!field_) return;
        keyboard_ = std::make_unique<VirtualKeyboard>(UiLanguage());
    }
    else if (keyboard_) keyboard_.reset();
    else keyboard_ = std::make_unique<VirtualKeyboard>(UiLanguage());
    host_.Redraw();
}

void LibraryScene::Click(float x, float y, int clicks)
{
    Used(InputDevice::Mouse);
    for (auto hit = hits_.rbegin(); hit != hits_.rend(); ++hit)
        if (hit->box.Contains(x, y))
        {
            const auto action = hit->action;
            action(clicks);
            break;
        }
    host_.Redraw();
}

void LibraryScene::PointerMoved() { Used(InputDevice::Mouse); }

void LibraryScene::Wheel(float dx, float dy)
{
    active_at_ = Clock::now();
    if (settings_ && !panel_)
    {
        if (std::abs(dy) >= 1 && settings_editing_ < 0)
        {
            settings_first_ = std::max(0, settings_first_ + (dy > 0 ? -1 : 1));
            settings_column_ = std::min(settings_column_, 1);
        }
    }
    else if (panel_)
    {
        if (std::abs(dy) >= 1) PanelMove(dy > 0 ? Move::Up : Move::Down);
    }
    else if (client_ && !loading_)
    {
        const float delta = std::abs(dx) > std::abs(dy) ? dx : dy;
        SetTrack(TrackOffset() - delta / scale_, false);
    }
    host_.Redraw();
}

bool LibraryScene::Typing() const { return panel_ && field_; }

void LibraryScene::TypeText(const std::string& text)
{
    active_at_ = Clock::now();
    if (!Typing()) return;
    field_focused_ = true;
    field_text_ += text;
    host_.Redraw();
}

void LibraryScene::Backspace()
{
    if (Typing() && !field_text_.empty())
    {
        VirtualKeyboard::Backspace(field_text_);
        host_.Redraw();
    }
    else Navigate(Move::Back, InputDevice::Keyboard);
}

bool LibraryScene::Escape()
{
    Used(InputDevice::Keyboard);
    if (panel_)
    {
        if (panel_back_) panel_back_();
    }
    else if (settings_) SettingsMove(Move::Back);
    else if (sign_in_open_ && !client_)
    {
        if (busy_) Cancel();
        else CloseSignIn();
    }
    else if (loading_)
        Cancel();
    else return false;
    host_.Redraw();
    return true;
}

void LibraryScene::ToggleFullscreen()
{
    const bool fullscreen = !host_.Fullscreen();
    host_.SetFullscreen(fullscreen);
    auto preferences = LoadPlaybackPreferences();
    preferences.fullscreen = fullscreen;
    SavePlaybackPreferences(preferences);
    host_.Redraw();
}

void LibraryScene::Gamepad(const input::GamepadState* state, input::ControllerFamily family)
{
    if (!state)
    {
        pad_ = shoulders_ = 0;
        chord_held_ = false;
        return;
    }
    family_ = family;
    const auto& pad = *state;
    const bool swapped = LoadPlaybackPreferences().swap_ab;
    enum : std::uint32_t { kUp = 1, kDown = 2, kLeft = 4, kRight = 8, kA = 16, kB = 32, kMenu = 64, kY = 128, kX = 256 };
    std::uint32_t buttons = 0;
    const auto set = [&](bool on, std::uint32_t bit) { if (on) buttons |= bit; };
    set((pad.buttons & input::kDpadUp) || pad.left_y > 18000, kUp);
    set((pad.buttons & input::kDpadDown) || pad.left_y < -18000, kDown);
    set((pad.buttons & input::kDpadLeft) || pad.left_x < -18000, kLeft);
    set((pad.buttons & input::kDpadRight) || pad.left_x > 18000, kRight);
    set(pad.buttons & (swapped ? input::kB : input::kA), kA);
    set(pad.buttons & (swapped ? input::kA : input::kB), kB);
    set(pad.buttons & input::kStart, kMenu);
    set(pad.buttons & input::kY, kY);
    set(pad.buttons & input::kX, kX);
    // L1 and R1 alone change the section when released; the four shoulders
    // and triggers together show or hide the keyboard.
    const std::uint32_t shoulders = (pad.buttons & input::kLeftShoulder ? 1u : 0u) |
                                    (pad.buttons & input::kRightShoulder ? 2u : 0u) |
                                    (pad.left_trigger >= 128 ? 4u : 0u) | (pad.right_trigger >= 128 ? 8u : 0u);
    if (latched_)
    {
        latched_ = buttons != 0 || shoulders != 0;
        pad_ = buttons;
        shoulders_ = 0;
        return;
    }
    if (VirtualKeyboardChord(pad) && !chord_held_)
    {
        chord_held_ = true;
        Used(InputDevice::Gamepad);
        ToggleKeyboard();
    }
    if (shoulders) shoulders_ |= shoulders;
    else if (shoulders_)
    {
        const auto gesture = shoulders_;
        const bool chord = chord_held_;
        shoulders_ = 0;
        chord_held_ = false;
        if (!chord && (gesture == 1 || gesture == 2))
            Navigate(gesture == 1 ? Move::PreviousSection : Move::NextSection, InputDevice::Gamepad);
    }
    const std::uint32_t pressed = buttons & ~pad_;
    pad_ = buttons;
    if (chord_held_) return;
    const auto now = Clock::now();
    const std::pair<std::uint32_t, Move> directions[] = {{kUp, Move::Up}, {kDown, Move::Down}, {kLeft, Move::Left},
                                                         {kRight, Move::Right}};
    for (const auto& [bit, move] : directions)
    {
        if (pressed & bit)
        {
            repeat_move_ = static_cast<int>(bit);
            repeat_at_ = now + 420ms;
            Navigate(move, InputDevice::Gamepad);
        }
        else if ((buttons & bit) && repeat_move_ == static_cast<int>(bit) && now >= repeat_at_)
        {
            repeat_at_ = now + 110ms;
            Navigate(move, InputDevice::Gamepad);
        }
    }
    const std::pair<std::uint32_t, Move> actions[] = {{kA, Move::Activate}, {kB, Move::Back}, {kMenu, Move::Menu},
                                                      {kY, Move::Search}, {kX, Move::Space}};
    for (const auto& [bit, move] : actions)
        if (pressed & bit)
        {
            Navigate(move, InputDevice::Gamepad);
            return;
        }
}



void LibraryScene::OpenPanel(std::string title, std::vector<Row> rows, std::function<void()> back)
{
    if (title != Tr("Rechercher un jeu"))
    {
        field_ = false;
        keyboard_.reset();
    }
    panel_ = true;
    panel_title_ = std::move(title);
    rows_ = std::move(rows);
    panel_back_ = std::move(back);
    panel_first_ = 0;
    panel_focus_ = -1;
    for (std::size_t i = 0; i < rows_.size() && panel_focus_ < 0; ++i)
        if (rows_[i].kind == 0) panel_focus_ = static_cast<int>(i);
    if (panel_focus_ < 0 && !rows_.empty() && rows_.back().kind == 4) panel_focus_ = static_cast<int>(rows_.size()) - 1;
    for (std::size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].checked) panel_focus_ = static_cast<int>(i);
    host_.Redraw();
}

void LibraryScene::ClosePanel()
{
    panel_ = false;
    field_ = false;
    field_focused_ = false;
    keyboard_.reset();
    rows_.clear();
    panel_back_ = nullptr;
    host_.Redraw();
}

void LibraryScene::ShowAccount()
{
    if (busy_ || !client_) return;
    std::vector<Row> rows;
    if (!profile_.name.empty()) rows.push_back({2, profile_.name});
    if (const auto plan = client_->PlanLabel(); !plan.empty()) rows.push_back({2, plan});
    rows.push_back({4, Tr("Annuler"), {}, false, [this] { ClosePanel(); }});
    rows.push_back({4, Tr("Se déconnecter"), {}, false, [this] { ConfirmSignOut(); }});
    OpenPanel(Tr("Compte"), std::move(rows), [this] { ClosePanel(); });
}

void LibraryScene::ShowSearch()
{
    if (busy_ || !client_) return;
    const bool keyboard = LoadPlaybackPreferences().virtual_keyboard;
    field_ = true;
    field_focused_ = true;
    field_text_ = query_;
    std::vector<Row> rows{{4, Tr("Annuler"), {}, false, [this] { ClosePanel(); }}};
    if (keyboard)
        rows.push_back({4, Tr("Clavier"), {}, false, [this] {
            if (keyboard_) keyboard_.reset();
            else keyboard_ = std::make_unique<VirtualKeyboard>(UiLanguage());
            host_.Redraw();
        }});
    rows.push_back({4, Tr("Rechercher"), {}, false, [this] { SubmitSearch(); }});
    OpenPanel(Tr("Rechercher un jeu"), std::move(rows), [this] { ClosePanel(); });
    // With a controller in hand, the search opens with the keyboard.
    if (keyboard && device_ == InputDevice::Gamepad) keyboard_ = std::make_unique<VirtualKeyboard>(UiLanguage());
}

void LibraryScene::SubmitSearch()
{
    auto query = field_text_;
    query.erase(0, query.find_first_not_of(" \t"));
    query.erase(query.find_last_not_of(" \t") + 1);
    if (query.empty())
    {
        field_focused_ = true;
        return;
    }
    ClosePanel();
    Search(std::move(query));
}

// The settings screen, as on the Mac: categories on the left, the rows of the
// chosen one on the right. A no/yes or off/on choice is a switch; another
// opens its values in the right pane. Left or Back returns one level.
std::vector<LibraryScene::SettingsCategory> LibraryScene::SettingsCategories()
{
    const auto choices = PlaybackChoices(LoadPlaybackPreferences(), false, false, true);
    std::vector<SettingsCategory> categories;
    const auto section = [&](PlaybackSection which, const char* icon) {
        SettingsCategory category {Tr(PlaybackSectionTitle(which)), icon, {}};
        for (std::size_t i = 0; i < choices.size(); ++i)
        {
            const auto& choice = choices[i];
            if (choice.section != which) continue;
            SettingsEntry entry;
            entry.title = choice.title;
            entry.value = choice.labels.at(choice.selected);
            entry.choice = static_cast<int>(i);
            const bool binary = choice.labels.size() == 2 &&
                ((choice.labels[0] == Tr("Non") && choice.labels[1] == Tr("Oui")) ||
                 (choice.labels[0] == Tr("Désactivé") && choice.labels[1] == Tr("Activé")));
            entry.kind = binary ? 1 : 0;
            entry.on = choice.selected == 1;
            category.rows.push_back(std::move(entry));
        }
        return category;
    };
    categories.push_back(section(PlaybackSection::General, "settings"));
    auto controller = section(PlaybackSection::Controller, "gamepad");
    // The shortcuts, named for the controller in hand.
    for (auto note : {TrFormat("Quitter une partie : {}", {input::ExitChordName(family_)}),
                      TrFormat("Clavier virtuel : {}", {input::KeyboardChordName(family_)}),
                      TrFormat("Infos techniques en jeu : {}", {input::OverlayChordName(family_)})})
        controller.rows.push_back({std::move(note), {}, 3});
    categories.push_back(std::move(controller));
    categories.push_back(section(PlaybackSection::Advanced, "display"));
    if (saved_)
    {
        SettingsCategory account {Tr("Compte"), "account", {}};
        for (const auto& line : {profile_.name, client_ ? client_->PlanLabel() : std::string()})
            if (!line.empty()) account.rows.push_back({line, {}, 3});
        account.rows.push_back({Tr("Se déconnecter"), {}, 2, -1, false, [this] { ConfirmSignOut(); }});
        categories.push_back(std::move(account));
    }
    SettingsCategory about {Tr("À propos"), "info", {}};
    about.rows.push_back({Tr("Vérifier les mises à jour"), {}, 2, -1, false, [this] { CheckUpdates(); }});
    about.rows.push_back({"LunaONE  " + VersionLabel(), {}, 3});
    about.rows.push_back({Tr("Crédit") + "  " + ProjectCredit, {}, 3});
    about.rows.push_back({Tr(Disclaimer), {}, 3});
    categories.push_back(std::move(about));
    return categories;
}

void LibraryScene::ShowSettings(int)
{
    if (busy_) return;
    if (sign_in_open_) CloseSignIn();
    if (panel_) ClosePanel();
    settings_ = true;
    settings_category_ = settings_column_ = settings_row_ = settings_first_ = 0;
    settings_editing_ = -1;
    settings_motion_ = 3;
    settings_motion_at_ = Clock::now();
    host_.Redraw();
}

void LibraryScene::CloseSettings()
{
    settings_ = false;
    host_.Redraw();
}

void LibraryScene::SettingsActivate(const SettingsEntry& entry, int row)
{
    settings_column_ = 1;
    settings_row_ = row;
    if (entry.kind == 2)
    {
        if (entry.action) entry.action();
        return;
    }
    if (entry.kind == 1)
    {
        ApplyChoice(entry.choice, entry.on ? 0 : 1);
        return;
    }
    const auto choices = PlaybackChoices(LoadPlaybackPreferences(), false, false, true);
    settings_editing_ = entry.choice;
    settings_value_ = static_cast<int>(choices.at(entry.choice).selected);
    settings_column_ = 2;
    settings_motion_ = 1;
    settings_motion_at_ = Clock::now();
}

void LibraryScene::SettingsMove(Move move)
{
    const auto categories = SettingsCategories();
    settings_category_ = std::clamp(settings_category_, 0, static_cast<int>(categories.size()) - 1);
    const auto& category = categories[settings_category_];
    std::vector<int> targets;
    for (std::size_t i = 0; i < category.rows.size(); ++i)
        if (category.rows[i].kind != 3) targets.push_back(static_cast<int>(i));
    const auto change_category = [&](int index) {
        index = std::clamp(index, 0, static_cast<int>(categories.size()) - 1);
        if (index == settings_category_) return;
        settings_category_ = index;
        settings_editing_ = -1;
        settings_first_ = 0;
        settings_motion_ = 3;
        settings_motion_at_ = Clock::now();
    };
    const auto step = [&](int direction) {
        auto at = std::ranges::find(targets, settings_row_);
        if (at == targets.end()) { if (!targets.empty()) settings_row_ = targets.front(); return; }
        if (direction < 0 && at != targets.begin()) settings_row_ = *(at - 1);
        if (direction > 0 && at + 1 != targets.end()) settings_row_ = *(at + 1);
    };
    const auto back_to_rows = [&] {
        settings_column_ = 1;
        settings_editing_ = -1;
        settings_motion_ = 2;
        settings_motion_at_ = Clock::now();
    };
    if (move == Move::Menu) { CloseSettings(); return; }
    if (move == Move::PreviousSection || move == Move::NextSection)
    {
        change_category(settings_category_ + (move == Move::NextSection ? 1 : -1));
        settings_column_ = 0;
        return;
    }
    // Column -1: the « Fermer » button, above the first category.
    if (settings_column_ == -1)
    {
        if (move == Move::Activate || move == Move::Back) { CloseSettings(); return; }
        if (move == Move::Down || move == Move::Left) settings_column_ = 0;
    }
    else if (settings_column_ == 0 && form_ != Form::Wide)
    {
        // On a phone the categories are a strip: left and right walk it,
        // down opens the rows.
        if (move == Move::Left) change_category(settings_category_ - 1);
        else if (move == Move::Right) change_category(settings_category_ + 1);
        else if (move == Move::Up) settings_column_ = -1;
        else if ((move == Move::Down || move == Move::Activate) && !targets.empty())
        {
            settings_column_ = 1;
            settings_row_ = targets.front();
        }
        else if (move == Move::Back) CloseSettings();
    }
    else if (settings_column_ == 0)
    {
        if (move == Move::Up && settings_category_ == 0) settings_column_ = -1;
        else if (move == Move::Up) change_category(settings_category_ - 1);
        else if (move == Move::Down) change_category(settings_category_ + 1);
        else if ((move == Move::Right || move == Move::Activate) && !targets.empty())
        {
            settings_column_ = 1;
            settings_row_ = targets.front();
        }
        else if (move == Move::Back || move == Move::Left) CloseSettings();
    }
    else if (settings_column_ == 1)
    {
        if (move == Move::Up) step(-1);
        else if (move == Move::Down) step(1);
        else if (move == Move::Left || move == Move::Back) settings_column_ = 0;
        else if ((move == Move::Activate || (form_ != Form::Wide && move == Move::Right)) &&
                 settings_row_ < static_cast<int>(category.rows.size()))
            SettingsActivate(category.rows[settings_row_], settings_row_);
    }
    else
    {
        const auto choices = PlaybackChoices(LoadPlaybackPreferences(), false, false, true);
        const int count = settings_editing_ >= 0 ? static_cast<int>(choices.at(settings_editing_).labels.size()) : 0;
        if (move == Move::Up) settings_value_ = std::max(0, settings_value_ - 1);
        else if (move == Move::Down) settings_value_ = std::min(count - 1, settings_value_ + 1);
        else if (move == Move::Left || move == Move::Back) back_to_rows();
        else if (move == Move::Activate && settings_editing_ >= 0)
        {
            const int choice = settings_editing_;
            back_to_rows();
            ApplyChoice(choice, settings_value_);
        }
    }
}

void LibraryScene::DrawSettings()
{
    const auto categories = SettingsCategories();
    settings_category_ = std::clamp(settings_category_, 0, static_cast<int>(categories.size()) - 1);
    const auto& category = categories[settings_category_];
    const bool keys = device_ != InputDevice::Mouse;
    const bool compact = form_ != Form::Wide;
    DrawSpace(static_cast<float>(pixel_width_), static_cast<float>(pixel_height_));
    Rect({0, 0, pixel_width_, pixel_height_}, 0xd904070f);
    Clickable({0, 0, pixel_width_, pixel_height_}, [](int) {});
    Rect(At(0, 0, width_, header_h_), 0xe6080e20, 0, 1.5f, kPanelEdge);
    Label(At(margin_, 18, width_ * .6f, 40), Tr("Réglages"), compact ? 22 : 26, kText, Font::Bold);
    const bool close_focused = keys && settings_column_ == -1;
    const float close_w = compact ? 84.f : 132.f, close_h = 40;
    const auto close_box = At(width_ - margin_ - close_w, 16, close_w, close_h);
    Rect(close_box, close_focused ? 0x3d6fe3ff : kShell, close_h / 2, close_focused ? 2.5f : 1,
         close_focused ? kCyan : kRing);
    Label(close_box, Tr("Fermer"), 14, kText, Font::Bold, Align::Center);
    Clickable(close_box, [this](int) { CloseSettings(); });

    const std::size_t pane_start = paints_.size();
    float pane_x = 0, pane_width = 0, pane_top = 0, pane_height = 0;
    if (compact)
    {
        // Phones and tablets: a strip of categories, then the rows underneath.
        const float chip_w = (width_ - 2 * margin_) / std::max(1.f, static_cast<float>(categories.size()));
        for (std::size_t i = 0; i < categories.size(); ++i)
        {
            const bool chosen = static_cast<int>(i) == settings_category_;
            const bool focused = chosen && keys && settings_column_ == 0;
            const auto box = At(margin_ + i * chip_w + 2, header_h_ + 8, chip_w - 4, 64);
            Rect(box, chosen ? 0x3d6fe3ff : 0x66101830, 14, focused ? 2.5f : (chosen ? 1.5f : 1),
                 focused ? kCyan : chosen ? kCyan : kRing);
            Icon(At(margin_ + i * chip_w + chip_w / 2 - 13, header_h_ + 14, 26, 26), categories[i].icon,
                 chosen ? kCyan : kText);
            Label(At(margin_ + i * chip_w + 2, header_h_ + 38, chip_w - 4, 30), categories[i].title, 8.5f,
                  chosen ? kText : kSecondary, Font::Bold, Align::Center, true, false);
            Clickable(box, [this, i](int) {
                if (settings_category_ != static_cast<int>(i))
                {
                    settings_motion_ = 3;
                    settings_motion_at_ = Clock::now();
                }
                settings_category_ = static_cast<int>(i);
                settings_column_ = 0;
                settings_editing_ = -1;
                settings_first_ = 0;
            });
        }
        pane_x = margin_;
        pane_width = width_ - 2 * margin_;
        pane_top = header_h_ + 92;
        pane_height = hints_y_ - pane_top - 6;
        Rect(At(pane_x, pane_top - 8, pane_width, 1.2f), kPanelEdge, 0, 0, 0, .8f);
    }
    else
    {
        const float rail_w = std::clamp(width_ * .24f, 176.f, 280.f);
        for (std::size_t i = 0; i < categories.size(); ++i)
        {
            const bool chosen = static_cast<int>(i) == settings_category_;
            const bool focused = chosen && keys && settings_column_ == 0;
            const float y = 92 + i * 58;
            const auto box = At(margin_, y, rail_w, 50);
            Rect(box, chosen ? 0x3d6fe3ff : 0, 14, focused ? 2.5f : (chosen ? 1.5f : 0), kCyan);
            if (chosen) Rect(At(margin_, y + 13, 4, 24), kCyan, 2);
            Icon(At(margin_ + 16, y + 13, 24, 24), categories[i].icon, chosen ? kCyan : kText);
            Label(At(margin_ + 48, y, rail_w - 58, 50), categories[i].title, 16, chosen ? kText : kSecondary,
                  chosen ? Font::Bold : Font::Regular);
            Clickable(box, [this, i](int) {
                if (settings_category_ != static_cast<int>(i))
                {
                    settings_motion_ = 3;
                    settings_motion_at_ = Clock::now();
                }
                settings_category_ = static_cast<int>(i);
                settings_column_ = 0;
                settings_editing_ = -1;
                settings_first_ = 0;
            });
        }
        Rect(At(margin_ + rail_w + 20, 92, 1.2f, hints_y_ - 104), 0x338fd6ff, 0, 0, 0, .8f);
        pane_x = margin_ + rail_w + 40;
        pane_width = width_ - pane_x - margin_;
        pane_top = header_h_ + 12;
        pane_height = hints_y_ - pane_top - 6;
    }

    if (settings_editing_ >= 0)
    {
        const auto choices = PlaybackChoices(LoadPlaybackPreferences(), false, false, true);
        const auto& choice = choices.at(settings_editing_);
        Rect(At(pane_x, pane_top, pane_width, pane_height), 0x66101830, 18, 1, kPanelEdge);
        Label(At(pane_x + 18, pane_top + 10, pane_width - 36, 40), "‹   " + choice.title, compact ? 18 : 20, kText,
              Font::Bold);
        Clickable(At(pane_x + 18, pane_top + 10, pane_width - 36, 40), [this](int) { SettingsMove(Move::Back); });
        const int count = static_cast<int>(choice.labels.size());
        const float row_h = compact ? 46.f : 50.f, step = row_h + 8;
        const int visible = std::max(1, static_cast<int>((pane_height - 70) / step));
        int first = std::clamp(settings_value_ - visible + 1, 0, std::max(0, count - visible));
        first = std::min(first, settings_value_);
        for (int v = first; v < std::min(count, first + visible); ++v)
        {
            const bool current = static_cast<std::size_t>(v) == choice.selected;
            const bool focused = v == settings_value_ && keys;
            const float y = pane_top + 60 + (v - first) * step;
            const auto box = At(pane_x + 14, y, pane_width - 28, row_h);
            Rect(box, focused ? 0x3d6fe3ff : 0x14ffffff, 12, focused ? 2.5f : 0, kCyan);
            Rect(At(pane_x + 30, y + row_h / 2 - 10, 20, 20), current ? kCyan : 0, 10, 2, current ? kCyan : kRing);
            if (current) Rect(At(pane_x + 36, y + row_h / 2 - 4, 8, 8), kInk, 4);
            Label(At(pane_x + 60, y, pane_width - 90, row_h), choice.labels[v], compact ? 15 : 16,
                  current ? kText : kSecondary, current ? Font::Bold : Font::Regular);
            const int index = settings_editing_;
            Clickable(box, [this, v, index](int) {
                settings_value_ = v;
                settings_column_ = 1;
                settings_editing_ = -1;
                settings_motion_ = 2;
                settings_motion_at_ = Clock::now();
                ApplyChoice(index, v);
            });
        }
        if (first > 0) Label(At(pane_x + pane_width - 30, pane_top + 18, 20, 20), "▲", 11, kSecondary);
        if (first + visible < count)
            Label(At(pane_x + pane_width / 2, pane_top + pane_height - 22, 20, 20), "▼", 11, kSecondary);
    }
    else
    {
        if (!compact)
            Label(At(pane_x, pane_top + 6, pane_width, 40), category.title, 20, kText, Font::Bold);
        else
            Label(At(pane_x, pane_top, pane_width, 36), category.title, 18, kText, Font::Bold);
        const auto height = [](const SettingsEntry& entry) { return entry.kind == 3 ? 36.f : 54.f; };
        const int rows = static_cast<int>(category.rows.size());
        if (settings_column_ == 1 && settings_row_ < rows)
        {
            settings_first_ = std::min(settings_first_, settings_row_);
            const auto fits = [&](int first) {
                float total = 0;
                for (int i = first; i <= settings_row_; ++i) total += height(category.rows[i]);
                return total <= pane_height - (compact ? 10 : 54);
            };
            while (settings_first_ < settings_row_ && !fits(settings_first_)) ++settings_first_;
        }
        settings_first_ = std::clamp(settings_first_, 0, std::max(0, rows - 1));
        float y = compact ? 40.f : 56.f;
        int shown_until = settings_first_;
        for (int i = settings_first_; i < rows && y + height(category.rows[i]) - 6 <= pane_height; ++i)
        {
            shown_until = i + 1;
            const auto& entry = category.rows[i];
            if (entry.kind == 3)
            {
                Label(At(pane_x + 10, pane_top + y + 2, pane_width - 20, 34), entry.title, compact ? 12 : 13,
                      kSecondary, Font::Regular, Align::Left, true, false);
                y += 36;
                continue;
            }
            const bool focused = keys && settings_column_ == 1 && i == settings_row_;
            const auto box = At(pane_x, pane_top + y, pane_width, 48);
            Rect(box, focused ? 0x3d6fe3ff : 0x14ffffff, 12, focused ? 2.5f : 0, kCyan);
            const bool accent = entry.kind == 2;
            Label(At(pane_x + 16, pane_top + y, pane_width * .52f, 48), entry.title, compact ? 14 : 16,
                  accent ? kCyan : kText, entry.kind == 2 ? Font::Bold : Font::Regular);
            if (entry.kind == 1)
            {
                // A switch: cyan and to the right when on.
                Rect(At(pane_x + pane_width - 70, pane_top + y + 12, 50, 26), entry.on ? kCyan : 0x33ffffff, 13);
                Rect(At(pane_x + pane_width - 70 + (entry.on ? 26 : 3), pane_top + y + 15, 20, 20), kText, 10);
            }
            else if (entry.kind == 0)
                Label(At(pane_x + pane_width * .48f, pane_top + y, pane_width * .52f - 20, 48), entry.value + "   ›",
                      13, kSecondary, Font::Regular, Align::Right);
            else
                Label(At(pane_x + pane_width - 46, pane_top + y, 30, 48), "›", 18, kCyan, Font::Bold, Align::Right);
            Clickable(box, [this, entry, i](int) { SettingsActivate(entry, i); });
            y += 54;
        }
        if (settings_first_ > 0) Label(At(pane_x + pane_width - 28, pane_top + 12, 20, 20), "▲", 11, kSecondary);
        if (shown_until < rows)
            Label(At(pane_x + pane_width / 2, pane_top + pane_height - 18, 20, 20), "▼", 11, kSecondary);
    }
    // The pane slides in: from the right going deeper, from the left coming back.
    const float progress = Progress(settings_motion_at_, 220ms);
    if (progress < 1 && settings_motion_)
    {
        const float eased = 1 - (1 - progress) * (1 - progress) * (1 - progress);
        const float shift = (settings_motion_ == 1 ? 32.f : settings_motion_ == 2 ? -32.f : 0.f) * scale_ * (1 - eased);
        const float rise = (settings_motion_ == 3 ? 8.f : 0.f) * scale_ * (1 - eased);
        for (std::size_t i = pane_start; i < paints_.size(); ++i)
        {
            paints_[i].box.x += shift;
            paints_[i].box.y += rise;
            paints_[i].opacity *= eased;
        }
    }

    // Hints for the device in use.
    using input::PadButton;
    const bool swapped = LoadPlaybackPreferences().swap_ab;
    const std::string hint = device_ == InputDevice::Gamepad
        ? Name(swapped ? PadButton::B : PadButton::A) + "  " + Tr("Valider") + "    " +
              Name(swapped ? PadButton::A : PadButton::B) + "  " + Tr("Retour") + "    " + Name(PadButton::LeftShoulder) +
              " / " + Name(PadButton::RightShoulder) + "  " + Tr("Rubriques")
        : "↑ ↓ ← →  " + Tr("Naviguer") + "    ↵  " + Tr("Valider") + "    Esc  " + Tr("Retour");
    Label(At(margin_, hints_y_, width_ - 2 * margin_, 22), hint, form_ == Form::Phone ? 10 : 12, kSecondary);
}

void LibraryScene::ApplyChoice(std::size_t index, std::size_t value)
{
    auto preferences = LoadPlaybackPreferences();
    PlaybackChoices(preferences, false, false, true).at(index).apply(preferences, value);
    if (!SavePlaybackPreferences(preferences))
    {
        message_ = Tr("Impossible d’enregistrer les réglages vidéo.");
        return;
    }
    DeviceRegistration saved;
    SetUiLanguageForMarket(AmazonAuth::Load(saved) ? saved.market_code : preferences.market);
    if (!preferences.market.empty() && !saved_) market_ = preferences.market;
    if (host_.Fullscreen() != preferences.fullscreen) host_.SetFullscreen(preferences.fullscreen);
    if (simple_ != preferences.simple_library)
    {
        simple_ = preferences.simple_library;
        track_from_ = track_to_ = 0;
        if (client_) FollowSelection(true);
    }
}

void LibraryScene::ShowMarkets()
{
    std::vector<Row> rows;
    for (const auto& market : luna::AmazonMarkets())
    {
        const std::string code = market.code;
        rows.push_back({0, market.native_name, {}, code == market_, [this, code] {
            market_ = code;
            ClosePanel();
        }});
    }
    OpenPanel(Tr("Pays du compte"), std::move(rows), [this] { ClosePanel(); });
}

void LibraryScene::ConfirmSignOut()
{
    OpenPanel(Tr("Déconnecter ce compte de LunaONE ?"),
              {{4, Tr("Annuler"), {}, false, [this] { ClosePanel(); }},
               {4, Tr("Se déconnecter"), {}, false, [this] { ClosePanel(); SignOut(); }}},
              [this] { ClosePanel(); });
}

void LibraryScene::CheckUpdates()
{
    if (checking_updates_) return;
    checking_updates_ = true;
    OpenPanel(Tr("Vérifier les mises à jour"), {{3, Tr("Vérification des mises à jour…")}}, [this] { ClosePanel(); });
    std::thread([this, alive = alive_] {
        auto result = CheckForUpdates();
        host_.Post([this, alive, result] {
            if (!alive->load()) return;
            checking_updates_ = false;
            OpenPanel(Tr("Vérifier les mises à jour"),
                      {{3, result},
                       {4, Tr("Versions GitHub"), {}, false, [this] { host_.OpenUrl(ReleasesUrl); }},
                       {4, "OK", {}, false, [this] { ClosePanel(); }}},
                      [this] { ClosePanel(); });
        });
    }).detach();
}



void LibraryScene::Run(std::function<void()> job)
{
    if (worker_.joinable()) worker_.join();
    worker_ = std::thread(std::move(job));
}

void LibraryScene::Cancel()
{
    if (!busy_) return;
    cancelled_ = true;
    message_ = Tr("Annulation…");
    host_.Redraw();
}

void LibraryScene::Connect()
{
    if (busy_) return;
    busy_ = true;
    cancelled_ = false;
    const bool saved = saved_;
    message_ = Tr(saved ? "Chargement du catalogue Luna…" : "Création du code Amazon…");
    loading_ = saved;
    loading_since_ = Clock::now();
    if (panel_) ClosePanel();
    host_.Redraw();
    Run([this, saved, market = market_, alive = alive_] {
        try
        {
            DeviceRegistration registration;
            if (!saved)
            {
                registration = AmazonAuth::SignInWithCode(market, [this, alive](const auto& code) {
                    host_.Post([this, alive, user_code = code.user_code, address = code.verification_url] {
                        if (!alive->load()) return;
                        code_ = user_code;
                        code_address_ = address;
                        message_ = Tr("Confirme ce code sur Amazon, puis reviens dans LunaONE.");
                        host_.Redraw();
                    });
                }, [this] { return cancelled_.load(); });
                if (cancelled_ || !AmazonAuth::Save(registration))
                {
                    try { AmazonAuth::Deregister(registration); } catch (const std::exception&) {}
                    throw std::runtime_error("Could not save sign-in.");
                }
            }
            else if (!AmazonAuth::Load(registration))
                throw std::runtime_error("Could not read the saved Amazon sign-in.");
            SetUiLanguageForMarket(registration.market_code);
            luna::CookieJar jar;
            jar.SetCookies(registration.cookies);
            auto client = std::make_shared<luna::LunaClient>(std::move(jar), std::move(registration));
            client->SignIn();
            auto shelves = client->FetchShelves();
            std::vector<Game> games;
            std::set<std::string> keys;
            for (const auto& shelf : shelves)
                for (const auto& game : shelf.games)
                    if (luna::InsertGameKeys(keys, game)) games.push_back(game);
            auto profile = client->Profile();
            host_.Post([this, alive, client, shelves = std::move(shelves), games = std::move(games),
                        profile = std::move(profile)]() mutable {
                if (!alive->load()) return;
                busy_ = loading_ = false;
                saved_ = true;
                code_.clear();
                sign_in_open_ = false;
                client_ = std::move(client);
                shelves_ = std::move(shelves);
                catalog_ = std::move(games);
                profile_ = std::move(profile);
                message_.clear();
                zone_ = kCovers;
                OpenSection(2);
                ExploreQuietly();
            });
        }
        catch (const std::exception& error)
        {
            auto message = cancelled_ ? Tr("Opération annulée.") : std::string(error.what());
            host_.Post([this, alive, message] {
                if (!alive->load()) return;
                busy_ = loading_ = false;
                code_.clear();
                message_ = message;
                host_.Redraw();
            });
        }
    });
}

void LibraryScene::Search(std::string query)
{
    if (busy_ || !client_ || query.empty()) return;
    busy_ = true;
    cancelled_ = false;
    message_ = Tr("Recherche dans le catalogue Luna…");
    host_.Redraw();
    Run([this, query, client = client_, alive = alive_] {
        std::vector<Game> found;
        std::string error;
        try { found = client->SearchGames(query, [this] { return !cancelled_.load(); }); }
        catch (const std::exception& failure) { error = failure.what(); }
        host_.Post([this, alive, query, found = std::move(found), error]() mutable {
            if (!alive->load()) return;
            busy_ = false;
            if (cancelled_) message_ = Tr("Opération annulée.");
            else if (!error.empty()) message_ = error;
            else
            {
                shown_ = std::move(found);
                query_ = query;
                selected_ = 0;
                track_from_ = track_to_ = 0;
                zone_ = kCovers;
                message_.clear();
                FollowSelection(true);
            }
            host_.Redraw();
        });
    });
}

void LibraryScene::Explore()
{
    if (busy_ || !client_) return;
    busy_ = true;
    cancelled_ = false;
    message_ = Tr("Exploration du catalogue Luna…");
    host_.Redraw();
    std::set<std::string> known;
    for (const auto& game : catalog_) luna::InsertGameKeys(known, game);
    const std::size_t base = catalog_.size();
    Run([this, known = std::move(known), base, client = client_, alive = alive_]() mutable {
        std::vector<Game> found;
        std::string error;
        try
        {
            client->ExploreCatalog(std::move(known), [&](std::vector<Game> batch) {
                for (auto& game : batch) found.push_back(std::move(game));
                host_.Post([this, alive, count = base + found.size()] {
                    if (!alive->load()) return;
                    message_ = TrFormat("{} titres trouvés…", {std::to_string(count)});
                    host_.Redraw();
                });
            }, [this] { return !cancelled_.load(); });
        }
        catch (const std::exception& failure) { error = failure.what(); }
        host_.Post([this, alive, found = std::move(found), error]() mutable {
            if (!alive->load()) return;
            busy_ = false;
            for (auto& game : found) catalog_.push_back(std::move(game));
            message_ = error.empty() ? TrFormat("{} titres", {std::to_string(catalog_.size())}) : error;
            OpenSection(2);
        });
    });
}

// The home page lists only part of Luna: the linked pages are explored
// quietly after loading, and « Tous les jeux » grows as games arrive. A game
// stops the exploration until it ends.
void LibraryScene::ExploreQuietly()
{
    if (exploring_) exploring_->store(false);
    if (!client_) return;
    auto running = std::make_shared<std::atomic<bool>>(true);
    exploring_ = running;
    std::set<std::string> known;
    for (const auto& game : catalog_) luna::InsertGameKeys(known, game);
    std::thread([this, client = client_, running, known = std::move(known), alive = alive_]() mutable {
        try
        {
            client->ExploreCatalog(std::move(known), [&](std::vector<Game> batch) {
                host_.Post([this, client, alive, batch = std::move(batch)]() mutable {
                    if (alive->load()) AddExplored(client, std::move(batch));
                });
            }, [running, alive] { return running->load() && alive->load(); });
        }
        catch (const std::exception&) {}
    }).detach();
}

void LibraryScene::AddExplored(std::shared_ptr<luna::LunaClient> client, std::vector<Game> games)
{
    if (client != client_ || games.empty()) return;
    std::set<std::string> known;
    for (const auto& game : catalog_) luna::InsertGameKeys(known, game);
    for (auto& game : games)
        if (luna::InsertGameKeys(known, game)) catalog_.push_back(std::move(game));
    if (section_ != 2 || !query_.empty() || busy_) return;
    // The selected game stays selected while the list grows.
    const std::string asin = shown_.empty() ? std::string() : shown_.at(selected_).asin;
    shown_ = LibraryGames(LibrarySection::All, shelves_, catalog_, client_->Plan());
    for (std::size_t i = 0; i < shown_.size(); ++i)
        if (!asin.empty() && shown_[i].asin == asin) selected_ = i;
    first_ = selected_ / kPageSize * kPageSize;
    host_.Redraw();
}

void LibraryScene::SignOut()
{
    if (busy_) return;
    busy_ = true;
    message_ = Tr("Déconnexion…");
    host_.Redraw();
    Run([this, alive = alive_] {
        DeviceRegistration registration;
        if (AmazonAuth::Load(registration))
            try { AmazonAuth::Deregister(registration); } catch (const std::exception&) {}
        const bool erased = AmazonAuth::EraseAccountData();
        host_.Post([this, alive, erased] {
            if (!alive->load()) return;
            busy_ = false;
            if (!erased)
            {
                message_ = Tr("Impossible d’effacer la connexion enregistrée.");
                host_.Redraw();
                return;
            }
            SetUiLanguageForMarket(LoadPlaybackPreferences().market);
            sign_in_open_ = true;
            client_.reset();
            catalog_.clear();
            shown_.clear();
            shelves_.clear();
            profile_ = {};
            saved_ = false;
            settings_ = false;
            message_.clear();
            backdrop_wanted_ = backdrop_shown_ = backdrop_previous_ = {};
            host_.Redraw();
        });
    });
}

void LibraryScene::PlaySelected()
{
    if (busy_ || !client_ || shown_.empty() || selected_ >= shown_.size()) return;
    const auto game = shown_.at(selected_);
    if (PresentLibraryGame(game, client_->Plan()).locked)
    {
        message_ = Tr("Nécessite Luna Premium");
        host_.Redraw();
        return;
    }
    if (panel_) ClosePanel();
    // The game gets the whole connection.
    const bool exploring = exploring_ && exploring_->load();
    if (exploring_) exploring_->store(false);
    std::string result;
    live_ = false;
    try { host_.Play(*client_, game); }
    catch (const std::exception& error) { result = error.what(); }
    live_ = true;
    // Buttons still held from the exit chord must not act on the catalog.
    latched_ = true;
    zone_ = kCovers;
    message_ = result.empty() ? Tr("Partie fermée.") : result;
    if (exploring) ExploreQuietly();
    if (section_ == 1 && query_.empty())
    {
        const auto selected = selected_;
        OpenSection(1);
        selected_ = std::min(selected, shown_.empty() ? 0 : shown_.size() - 1);
        FollowSelection(true);
    }
    host_.Redraw();
}

} // namespace lunanx::ui
