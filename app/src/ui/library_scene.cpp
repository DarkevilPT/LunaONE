// SPDX-License-Identifier: GPL-3.0-only

#include "library_scene.hpp"
#include "core/i18n.hpp"
#include "core/playback_preferences.hpp"
#include "core/update_check.hpp"
#include "core/self_update.hpp"
#include "luna/amazon_auth.hpp"
#include "stream/launch_status.hpp"
#include "ui/device_qr.hpp"
#include "ui/image_url_policy.hpp"
#include "ui/library_sections.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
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

// The logo's violet on a starry violet-black.
constexpr std::uint32_t kBackground = 0xff0b0716, kText = 0xfff7f3ff, kSecondary = 0xffc7bdd4, kAccent = 0xff9470ff,
                        kGreen = 0xff78e3bd, kShell = 0xe6140d26, kCard = 0xff1d1433, kQuiet = 0x99876bff,
                        kRing = 0x80876bff;
// The logo's own violet fills the main buttons, the A button, the ranks and
// the sign-in's steps; text on it is white.
constexpr std::uint32_t kLogo = 0xff7c4dff, kPill = kLogo, kRank = kLogo, kInk = 0xffffffff;
// A faint violet fill: a focused tab, button or row; and the settings' focus.
constexpr std::uint32_t kAccentFaint = 0x409470ff, kFocus = 0xff3a2c66;
// The edge of the header's pill and discs, the sign-in panels and buttons.
constexpr std::uint32_t kEdge = 0x80876bff;
const char* const kSections[] = {"Top 10", "Reprendre", "Tous les jeux", "Luna Premium"};
// The wall of covers, between the header and the footer.
constexpr float kWallLeft = 64;

float Progress(LibraryScene::Clock::time_point start, std::chrono::milliseconds length)
{
    const auto elapsed = LibraryScene::Clock::now() - start;
    return std::clamp(std::chrono::duration<float>(elapsed).count() / std::chrono::duration<float>(length).count(), 0.f, 1.f);
}

// Titles under the covers, in capitals: ASCII, Latin-1, Latin Extended-A and
// Cyrillic; other scripts stay as they are.
std::string Upper(const std::string& text)
{
    std::string result;
    result.reserve(text.size());
    const auto put = [&](char32_t c) {
        if (c < 0x80) result += static_cast<char>(c);
        else if (c < 0x800)
        {
            result += static_cast<char>(0xc0 | (c >> 6));
            result += static_cast<char>(0x80 | (c & 0x3f));
        }
        else
        {
            result += static_cast<char>(0xe0 | (c >> 12));
            result += static_cast<char>(0x80 | ((c >> 6) & 0x3f));
            result += static_cast<char>(0x80 | (c & 0x3f));
        }
    };
    for (std::size_t i = 0; i < text.size();)
    {
        const auto byte = static_cast<unsigned char>(text[i]);
        char32_t c = byte;
        std::size_t length = 1;
        if (byte >= 0xc0 && byte < 0xe0 && i + 1 < text.size())
        {
            c = ((byte & 0x1f) << 6) | (static_cast<unsigned char>(text[i + 1]) & 0x3f);
            length = 2;
        }
        else if (byte >= 0xe0)
        {
            // Three bytes and more stay as they are.
            length = byte >= 0xf0 ? 4 : 3;
            result.append(text, i, length);
            i += length;
            continue;
        }
        if (c >= 'a' && c <= 'z') c -= 32;
        else if ((c >= 0xe0 && c <= 0xfe && c != 0xf7)) c -= 32;
        else if ((c >= 0x100 && c <= 0x137) || (c >= 0x14a && c <= 0x177)) c &= ~char32_t {1};
        else if (((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17e)) && c % 2 == 0) c -= 1;
        else if (c >= 0x430 && c <= 0x44f) c -= 32;
        else if (c >= 0x450 && c <= 0x45f) c -= 80;
        if (length == 1 || c >= 0x80) put(c);
        else result.append(text, i, length);
        i += length;
    }
    return result;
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

LibraryScene::LibraryScene(SceneHost& host) : host_(host)
{
    text_scale_ = static_cast<float>(LoadPlaybackPreferences().text_size) / 100;
}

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
    else if (const auto country = host_.DeviceCountry(); !country.empty())
        for (const auto& market : luna::AmazonMarkets())
            if (market.country == country)
            {
                market_ = market.code;
                break;
            }
    SetUiLanguageForMarket(saved_ ? registration.market_code : preferences.market);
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
    FollowSelection(true);
    host_.Redraw();
}

Box LibraryScene::At(float x, float y, float w, float h) const
{
    return {offset_x_ + x * scale_, offset_y_ + y * scale_, std::max(0.f, w * scale_), std::max(0.f, h * scale_)};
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
    paint.size = size * scale_ * TextScale();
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
    return host_.TextWidth(text, size * scale_ * TextScale(), font) / scale_;
}

float LibraryScene::TextHeight(const std::string& text, float size, Font font, float width)
{
    return host_.TextHeight(text, size * scale_ * TextScale(), font, width * scale_) / scale_;
}

void LibraryScene::Scrollbar(float x, float top, float height, float before, float shown, float after)
{
    if (before <= 0.5f && after <= 0.5f) return;
    const float total = before + shown + after;
    const float thumb = std::clamp(height * shown / total, 36.f, height);
    const float at = top + (height - thumb) * before / std::max(1.f, before + after);
    Rect(At(x, top, 6, height), 0x24ffffff, 3);
    Rect(At(x, at, 6, thumb), kAccent, 3);
}



std::vector<Paint> LibraryScene::Draw(float width, float height)
{
    paints_.clear();
    hits_.clear();
    pixel_width_ = width;
    pixel_height_ = height;
    // The 1280 × 720 layout fills the height and stretches in width. Larger
    // on a small screen, it narrows to as little as 1280 / zoom wide when the
    // height leaves room (a 4:3 handheld); otherwise only the text grows (a
    // phone, whose height is already full).
    const float zoom = std::max(1.f, host_.InterfaceScale());
    // Held upright (a phone in portrait): the scale the screen has turned
    // sideways, so everything keeps its size, and a layout as tall as the
    // screen.
    portrait_ = height > width * 1.15f;
    const float across = portrait_ ? height : width, down = portrait_ ? width : height;
    const float fit = std::max(0.1f, std::min(across / 1280, down / 720));
    scale_ = std::max(0.1f, std::min(across * zoom / 1280, down / 720));
    text_zoom_ = std::max(1.f, zoom * fit / scale_);
    width_ = width / scale_;
    height_ = portrait_ ? height / scale_ : 720;
    offset_y_ = portrait_ ? 0 : (height - 720 * scale_) / 2;
    offset_x_ = 0;
    login_count_ = 0;
    // The Google TV's space behind every screen; no game picture (it slowed
    // everything down).
    SpaceBackdrop({0, 0, width, height});
    // The settings are opaque: nothing is drawn under them.
    if (settings_) DrawSettings();
    else if (loading_) DrawLoading();
    else if (client_) DrawLibrary();
    else DrawLogin();
    if (markets_ && !client_ && !settings_ && !loading_) DrawMarkets();
    if (panel_) DrawPanel();
    return std::move(paints_);
}

bool LibraryScene::Animating() const
{
    const auto now = Clock::now();
    // Frames only while something moves.
    return loading_ || now - track_started_ < track_ms_ + 20ms || now - grow_started_ < 170ms ||
           now - settings_motion_at_ < 240ms;
}

void LibraryScene::DrawLoading()
{
    // The white logo, without the icon's square, and the squares that say it
    // loads; nothing else.
    const float w = 360, h = w * 232 / 612, top = height_ / 2 - h / 2 - 30;
    if (host_.ImageReady("lunaone:mark"))
        Image(At(width_ / 2 - w / 2, top, w, h), "lunaone:mark", 0, 1, true);
    else
        Label(At(0, top, width_, h), "LunaONE", 44, kText, Font::Bold, Align::Center);
    const int active = LaunchPulseIndex(Clock::now() - loading_since_);
    for (int i = 0; i < 3; ++i)
        Rect(At(width_ / 2 - 26.5f + i * 21, top + h + 40, 11, 11), 0xffffffff, 2, 0, 0, i == active ? 1 : .23f);
}

void LibraryScene::LoginButton(float y, const std::string& title, bool primary, std::function<void()> action, float x,
                               float w)
{
    const std::size_t index = login_count_++;
    const bool focused = device_ != InputDevice::Mouse && index == login_focus_;
    const auto box = At(x, y, w, 56);
    // The library's buttons: light like Jouer for the main one, dark otherwise,
    // with a violet ring on focus.
    Rect(box, primary ? kPill : (focused ? 0xff3a2c66 : kShell), 28, focused ? 3 : (primary ? 0 : 1),
         focused ? (primary ? 0xffffffff : kAccent) : kEdge);
    Label(box, title, 19, primary ? kInk : kText, Font::Bold, Align::Center);
    Clickable(box, [this, index, action](int) {
        login_focus_ = index;
        action();
    });
}

// The sign-in in the library's frame, as on Google TV: the same header and
// menu (Connexion selected, Réglages on the right), the section heading, then
// two panels: the form on the left and, on the right, the steps of the
// sign-in or the code with its QR. It uses the full width like the library.
void LibraryScene::DrawLogin()
{
    offset_x_ = 0;
    // The form first: its buttons are the first hits, in focus order.
    // Upright, the form then the steps under it, each across the width.
    const float kTop = portrait_ ? 190 : 158, form_w = portrait_ ? width_ - 128 : 480, kFormX = 88,
                kFormWidth = form_w - 48;
    const float form_height = saved_ ? 24 + 3 * 56 + 2 * 12 + 24 : 22 + 34 + 3 * 56 + 2 * 12 + 24;
    Rect(At(64, kTop, form_w, form_height), kShell, 20, 1, kEdge);
    float y = kTop + 24;
    if (saved_)
    {
        LoginButton(y, Tr("Réessayer le chargement"), true, [this] { Connect(); }, kFormX, kFormWidth);
        LoginButton(y += 68, Tr("Se déconnecter"), false, [this] { ConfirmSignOut(); }, kFormX, kFormWidth);
    }
    else
    {
        Label(At(kFormX, y - 2, kFormWidth, 26), Tr("Pays du compte"), 16, kSecondary);
        y += 32;
        std::string market = market_;
        for (const auto& entry : luna::AmazonMarkets())
            if (entry.code == market_) market = entry.native_name;
        LoginButton(y, market + "   ▾", false, [this] { ShowMarkets(); }, kFormX, kFormWidth);
        LoginButton(y += 68, Tr("Créer un code"), true, [this] { Connect(); }, kFormX, kFormWidth);
    }
    LoginButton(y += 68, Tr("Réglages"), false, [this] { ShowSettings(-1); }, kFormX, kFormWidth);
    Label(At(64, kTop + form_height + 12, form_w, 28), message_, 16, kSecondary);
    if (busy_) LoginButton(kTop + form_height + 48, Tr("Annuler"), false, [this] { Cancel(); }, 64, form_w);
    if (login_focus_ >= login_count_) login_focus_ = login_count_ ? login_count_ - 1 : 0;

    // Header: the logo and name alone (the settings are in the form).
    Rect(At(40, 21, 46, 46), kShell, 12);
    Image(At(40, 21, 46, 46), "lunaone:logo", 12);
    Label(At(96, 21, 143, 46), "LunaONE", 25, kText, Font::Bold);
    // Heading: violet accent, the section, then what LunaONE is.
    Rect(At(64, 104, 4, 20), kAccent, 2);
    const auto heading = Tr("Connexion Amazon");
    Label(At(80, 96, 510, 36), heading, 20, kText, Font::Bold);
    if (portrait_)
        Label(At(80, 130, width_ - 144, 30), Tr("Tes jeux Amazon Luna, sans navigateur, sur tous tes écrans."), 15,
              kSecondary);
    else
        Label(At(80 + Width(heading, 20, Font::Bold) + 14, 96, width_ - 80 - Width(heading, 20, Font::Bold) - 14 - 64,
                 36),
              Tr("Tes jeux Amazon Luna, sans navigateur, sur tous tes écrans."), 15, kSecondary);

    // The right panel: the steps, then the code and its QR.
    const float left = portrait_ ? 64 : 576, width = width_ - left - 64, inner = left + 28, inner_width = width - 56;
    const float panel_top = portrait_ ? kTop + form_height + (busy_ ? 120 : 56) : kTop;
    Rect(At(left, panel_top, width, 420), kShell, 20, 1, kEdge);
    if (!code_.empty())
    {
        Label(At(inner, panel_top + 22, inner_width, 30), Tr("Scanne le QR code et saisis le code Amazon."), 18, kText,
              Font::Bold);
        // The QR keeps a white plate: phone cameras read it best that way.
        const float plate_top = panel_top + 72;
        Rect(At(inner, plate_top, 212, 212), 0xffffffff, 16);
        const auto qr = MakeDeviceQr(code_address_);
        if (qr.size)
        {
            const float side = 180, cell = side / qr.size, qr_left = inner + 16, qr_top = plate_top + 16;
            for (int row = 0; row < qr.size; ++row)
                for (int column = 0; column < qr.size; ++column)
                    if (qr.dark[row * qr.size + column])
                        Rect(At(qr_left + column * cell, qr_top + row * cell, cell + .05f, cell + .05f), 0xff000000);
        }
        const float text_left = inner + 212 + 32, text_width = left + width - 28 - text_left;
        Label(At(text_left, plate_top + 18, text_width, 26), Tr("Ou ouvre cette page :"), 15, kSecondary);
        Label(At(text_left, plate_top + 46, text_width, 30), code_address_, 19, kAccent);
        Label(At(text_left, plate_top + 100, text_width, 26), Tr("Puis saisis ce code :"), 15, kSecondary);
        Label(At(text_left, plate_top + 128, text_width, 72), code_, 50, kText, Font::Mono);
    }
    else
    {
        Label(At(inner, panel_top + 22, inner_width, 32), Tr("Comment se connecter"), 22, kText, Font::Bold);
        const char* steps[] = {"Choisis le pays de ton compte Amazon, puis crée un code.",
                               "Scanne le QR code avec ton téléphone ou ouvre la page Amazon.",
                               "Saisis le code et confirme : ta bibliothèque Luna s’ouvre ici."};
        for (int i = 0; i < 3; ++i)
        {
            const float top = panel_top + 80 + i * 92;
            Rect(At(inner, top, 44, 44), kRank, 22);
            Label(At(inner, top, 44, 44), std::to_string(i + 1), 20, kText, Font::Bold, Align::Center);
            Label(At(inner + 64, top - 4, inner_width - 64, 60), Tr(steps[i]), 17, kSecondary, Font::Regular,
                  Align::Left, true, false);
        }
    }
    Label(At(inner, panel_top + 420 - 46, inner_width, 28), Tr("Aucun mot de passe n’est saisi dans LunaONE."), 15, kAccent);

    Label(At(64, height_ - 38, std::max(200.f, width_ - 260), 30), Hints(), 13, kSecondary);
    Label(At(width_ - 165, height_ - 38, 130, 30), VersionLabel(), 13, kText, Font::Regular, Align::Right);
}

// The Google TV's space, over the plain colour for a platform that draws
// only that.
void LibraryScene::SpaceBackdrop(Box box)
{
    Rect(box, kBackground);
    Paint space;
    space.kind = Paint::Kind::Space;
    space.box = box;
    paints_.push_back(std::move(space));
}

// A round button of the header: the account (its picture), the search
// (lit while a search is shown) or the settings.
void LibraryScene::HeaderDisc(float x, float y, float size, const std::string& icon, const std::string& picture,
                              bool marked, int index, std::function<void()> action)
{
    const bool focused = device_ != InputDevice::Mouse && zone_ == kTop && top_index_ == index;
    const bool lit = marked || focused;
    const auto box = At(x, y, size, size);
    Rect(box, focused ? kAccentFaint : kShell, size / 2);
    const float glyph = size * .46f;
    Icon(At(x + (size - glyph) / 2, y + (size - glyph) / 2, glyph, glyph), icon, kText);
    if (!picture.empty()) Image(box, picture, size / 2);
    Rect(box, 0, size / 2, lit ? 3.f : 1.5f, lit ? kAccent : kEdge);
    Clickable(At(x - 6, y - 6, size + 12, size + 12), [this, index, action](int) {
        if (busy_) return;
        zone_ = kTop;
        top_index_ = index;
        action();
    });
}

// As on the TV: the account on the left, the sections in a pill between the
// shoulder buttons, the search and the settings on the right.
void LibraryScene::DrawHeader()
{
    constexpr float kMargin = 48, kRowTop = 20, kPillHeight = 72, kAvatar = 66, kDisc = 56;
    const bool keys = device_ != InputDevice::Mouse;
    const bool searching = !query_.empty();
    const float settings_x = width_ - kMargin - kDisc, search_x = settings_x - 18 - kDisc;
    // Upright, the pill takes a row of its own under the account, the logo
    // and the two discs.
    const float pill_top = portrait_ ? kRowTop + kPillHeight + 16 : kRowTop;
    HeaderDisc(kMargin, kRowTop + (kPillHeight - kAvatar) / 2, kAvatar, "account", profile_.avatar_url, false, 5,
               [this] { ShowAccount(); });
    HeaderDisc(search_x, kRowTop + (kPillHeight - kDisc) / 2, kDisc, "search", {}, searching, 4, [this] { ShowSearch(); });
    HeaderDisc(settings_x, kRowTop + (kPillHeight - kDisc) / 2, kDisc, "settings", {}, false, 6,
               [this] { ShowSettings(-1); });
    float pill_x = 0, pill_w = 0;
    if (portrait_)
    {
        // The white logo between the account and the discs.
        const float logo_w = std::min(150.f, search_x - kMargin - kAvatar - 48), logo_h = logo_w * 232 / 612;
        if (host_.ImageReady("lunaone:mark"))
            Image(At((width_ - logo_w) / 2, kRowTop + (kPillHeight - logo_h) / 2, logo_w, logo_h), "lunaone:mark", 0, 1,
                  true);
        pill_x = kMargin;
        pill_w = width_ - 2 * kMargin;
    }
    else
    {
        // The pill between the account and the two discs, centred when there is room.
        const float left_end = kMargin + kAvatar + 28, right_start = search_x - 28;
        pill_w = std::min(860.f, std::max(320.f, right_start - left_end));
        pill_x = std::clamp((width_ - pill_w) / 2, left_end, std::max(left_end, right_start - pill_w));
    }
    Rect(At(pill_x, pill_top, pill_w, kPillHeight), kShell, kPillHeight / 2, 1.5f, kEdge);
    constexpr float kBumper = 48, kInset = 12;
    const auto shoulder = [&](float x, input::PadButton button, int step) {
        const auto box = At(x, pill_top + (kPillHeight - kBumper) / 2, kBumper, kBumper);
        Rect(box, 0x26ffffff, kBumper / 2, 1, kEdge);
        Label(box, Name(button), 15, kText, Font::Bold, Align::Center);
        Clickable(At(x - 6, pill_top, kBumper + 12, kPillHeight), [this, step](int) {
            if (!busy_) OpenSection((std::min(section_, 2) + step + 3) % 3);
        });
    };
    shoulder(pill_x + kInset, input::PadButton::LeftShoulder, -1);
    shoulder(pill_x + pill_w - kInset - kBumper, input::PadButton::RightShoulder, 1);
    // Three equal tabs, their names at one size, the largest that fits.
    const float tabs_x = pill_x + kInset + kBumper + 8, tab_w = (pill_w - 2 * (kInset + kBumper + 8)) / 3;
    float size = 20;
    for (int i = 0; i < 3; ++i)
        if (const float wide = Width(Upper(Tr(kSections[i])), size, Font::Bold); wide > tab_w - 18)
            size *= (tab_w - 18) / wide;
    for (int i = 0; i < 3; ++i)
    {
        const float x = tabs_x + i * tab_w;
        const bool active = !searching && std::min(section_, 2) == i;
        const bool focused = keys && zone_ == kTop && top_index_ == i + 1;
        if (focused)
            Rect(At(x + 4, pill_top + 10, tab_w - 8, kPillHeight - 20), kAccentFaint, (kPillHeight - 20) / 2, 2, kAccent);
        Label(At(x, pill_top, tab_w, kPillHeight - (active ? 6 : 0)), Upper(Tr(kSections[i])), size,
              active || focused ? kText : 0xccf7f3ff, Font::Bold, Align::Center);
        if (active) Rect(At(x + tab_w / 2 - 30, pill_top + kPillHeight - 15, 60, 4), kAccent, 2);
        Clickable(At(x, pill_top, tab_w, kPillHeight), [this, i](int) {
            if (busy_) return;
            zone_ = kTop;
            top_index_ = i + 1;
            OpenSection(i);
        });
    }
}

void LibraryScene::DrawLibrary()
{
    // The wall first: what scrolls past its top or bottom goes under the
    // header and the footer, drawn over it on the same space.
    WallLayout();
    DrawCovers();
    {
        const float top = offset_y_ + WallTop() * scale_, bottom = offset_y_ + WallBottom() * scale_;
        SpaceBackdrop({0, 0, pixel_width_, top});
        SpaceBackdrop({0, bottom, pixel_width_, pixel_height_ - bottom});
        Clickable({0, 0, pixel_width_, top}, [](int) {});
        Clickable({0, bottom, pixel_width_, pixel_height_ - bottom}, [](int) {});
    }
    DrawHeader();
    DrawFooter();
}

// Every game of the section on one wall that scrolls up and down, as many
// covers a row as the width holds, each with its title under it.
void LibraryScene::WallLayout()
{
    const float available = width_ - 2 * kWallLeft;
    wall_gap_ = simple_ ? 5.f : 24.f;
    // Upright, fewer and larger covers: three a row on a phone.
    const float per_column = portrait_ ? 200 : 172;
    const int columns =
        simple_ ? 1 : std::clamp(static_cast<int>(std::lround((available + 22) / per_column)), portrait_ ? 2 : 3, 10);
    cell_w_ = simple_ ? std::min(available - 8, 590.f) : (available - wall_gap_ * (columns - 1)) / columns;
    cover_h_ = simple_ ? 42.f : cell_w_ * 1.45f;
    cell_h_ = cover_h_ + (simple_ ? 0.f : 34.f);
    // Turned or resized: the selected game stays on screen.
    if (columns != columns_)
    {
        columns_ = columns;
        FollowSelection(true);
    }
}

float LibraryScene::WallHeight() const
{
    const std::size_t columns = static_cast<std::size_t>(std::max(1, columns_));
    const std::size_t rows = (shown_.size() + columns - 1) / columns;
    return rows ? rows * cell_h_ + (rows - 1) * wall_gap_ + 16 : 0;
}

void LibraryScene::DrawCovers()
{
    const bool ranked = section_ == 0 && query_.empty();
    if (shown_.empty())
    {
        Label(At(kWallLeft, WallTop() + 47, width_ - kWallLeft * 2, 56), Tr("Aucun jeu dans cette rubrique."), 24,
              kSecondary);
        return;
    }
    const auto plan = client_->Plan();
    const float limit = std::max(0.f, WallHeight() - WallView());
    track_to_ = std::clamp(track_to_, 0.f, limit);
    track_from_ = std::clamp(track_from_, 0.f, limit);
    const float offset = TrackOffset(), grow = Progress(grow_started_, 160ms);
    const std::size_t columns = static_cast<std::size_t>(std::max(1, columns_));
    const float step = cell_h_ + wall_gap_;
    // Only the rows on screen are drawn, so only their covers are asked for:
    // the wall loads as it scrolls, never all at once.
    const auto first_row = static_cast<std::size_t>(std::max(0.f, (offset - 8) / step));
    const auto last_row = static_cast<std::size_t>(std::max(0.f, (offset + WallView()) / step)) + 1;
    for (std::size_t row = first_row; row <= last_row; ++row)
        for (std::size_t column = 0; column < columns; ++column)
        {
            const std::size_t i = row * columns + column;
            if (i >= shown_.size()) break;
            const auto& game = shown_[i];
            const bool chosen = i == selected_;
            const float x = kWallLeft + column * (cell_w_ + wall_gap_), y = WallTop() + 8 + row * step - offset;
            if (simple_)
            {
                const auto box = At(x + 4, y, cell_w_, cover_h_);
                Rect(box, kCard, 17, chosen ? 3 : 1, chosen ? kAccent : kQuiet);
                Label(At(x + 16, y, cell_w_ - 24, cover_h_),
                      (ranked ? "#" + std::to_string(i + 1) + "  " : std::string()) + game.title, 18, kText, Font::Bold);
                Clickable(box, [this, i](int clicks) { CoverClicked(i, clicks); });
                continue;
            }
            const auto presentation = PresentLibraryGame(game, plan);
            // The selected cover grows by 5.5 % around its centre, as on the TV.
            const float extra = .0275f * (chosen ? grow : i == shrinking_ ? 1 - grow : 0);
            const float w = cell_w_ * (1 + 2 * extra), h = cover_h_ * (1 + 2 * extra);
            const float left = x - cell_w_ * extra, top = y - cover_h_ * extra;
            const auto box = At(left, top, w, h);
            Rect(box, kCard, 15);
            Label(At(left + 8, top, w - 16, h), game.title, 16, kText, Font::Bold, Align::Center, true, true);
            Image(box, ResizeAmazonImageUrl(presentation.cover, 480), 15);
            Rect(box, 0, 15, chosen ? 3.5f : 1.5f, chosen ? kAccent : kQuiet);
            if (ranked)
            {
                const auto badge = At(left + 11, top + 11, 37, 26);
                Rect(badge, kRank, 13);
                Label(badge, "#" + std::to_string(i + 1), 14, 0xffffffff, Font::Bold, Align::Center);
            }
            if (presentation.locked)
            {
                const auto holder = At(left + w - 35, top + 9, 26, 26);
                Rect(holder, kShell, 12);
                Icon(holder, "lock", kText);
            }
            Label(At(x - 4, y + cover_h_ + 8, cell_w_ + 8, 24), Upper(game.title), 15, chosen ? kText : 0xddf7f3ff,
                  Font::Bold, Align::Center);
            Clickable(At(x, y, cell_w_, cell_h_), [this, i](int clicks) { CoverClicked(i, clicks); });
        }
    // No scrollbar beside the covers, as on the TV.
}

// As on the TV: the name and version, the time, connection and plan; on the
// right of the brand's line, the three buttons that matter; while a game
// starts, Cancel. No game line, no hints: the wall takes the room.
void LibraryScene::DrawFooter()
{
    using input::PadButton;
    const float right = width_ - kWallLeft, middle = portrait_ ? kWallLeft : kWallLeft + 400;
    // The brand's line and the status under it; upright, the buttons get a
    // row of their own under them, then the hints, centred.
    const float line1 = height_ - (portrait_ ? 158 : 102), line2 = line1 + 34;
    const float buttons_line = portrait_ ? line2 + 46 : line1, hints_line = portrait_ ? buttons_line + 42 : line2;
    const Align hints_align = portrait_ ? Align::Center : Align::Right;
    const auto spaced = [](const std::string& text) {
        std::string result;
        for (const char c : text)
        {
            if (!result.empty()) result += ' ';
            result += c;
        }
        return result;
    };
    const auto brand = spaced("LUNAONE");
    Label(At(kWallLeft, line1, 380, 32), brand, 19, kText, Font::Bold);
    Label(At(kWallLeft + Width(brand, 19, Font::Bold) + 18, line1, 120, 32), VersionLabel(), 15, kSecondary);
    std::string status = host_.SystemStatus();
    if (const auto plan = PlanName(); !plan.empty()) status += "   │   " + plan;
    Label(At(kWallLeft, line2, portrait_ ? right - kWallLeft : 380, 28), status, 15, kSecondary);
    const auto preferences = LoadPlaybackPreferences();
    if (busy_)
    {
        Pill(At(right - 180, line1 - 4, 180, 46), Tr("Annuler"), false, device_ != InputDevice::Mouse, [this] { Cancel(); });
        if (!message_.empty())
            Label(At(middle, portrait_ ? hints_line : line2 + 10, right - middle, 26), message_, 13, kSecondary,
                  Font::Regular, hints_align);
        return;
    }

    // Ⓐ Jouer   Ⓧ Rechercher   Ⓨ Réglages on the right, each letter ringed
    // like a controller button; tapped or clicked, each does it too. No hints:
    // the screen stays light.
    const auto menu = MenuButtons(preferences);
    const auto a = Name(menu.swap_ab ? PadButton::B : PadButton::A);
    const auto x_button = Name(menu.swap_xy ? PadButton::Y : PadButton::X);
    const auto y_button = Name(menu.swap_xy ? PadButton::X : PadButton::Y);
    constexpr float kButton = 36, kSize = 17, kGap = 10, kBetween = 40;
    struct FooterButton
    {
        std::string glyph, title;
        std::function<void()> action;
        float ring = 0, text = 0;
    };
    std::vector<FooterButton> buttons{
        {a, Tr("Jouer"), [this] { if (!busy_ && !shown_.empty()) PlaySelected(); }},
        {x_button, Tr("Rechercher"), [this] { if (!busy_) ShowSearch(); }},
        {y_button, Tr("Réglages"), [this] { if (!busy_) ShowSettings(-1); }},
    };
    float group = kBetween * (buttons.size() - 1);
    for (auto& button : buttons)
    {
        button.ring = std::max(kButton, Width(button.glyph, 16, Font::Bold) + 16);
        button.text = Width(button.title, kSize, Font::Bold);
        group += button.ring + kGap + button.text;
    }
    const float button_top = buttons_line + (32 - kButton) / 2;
    float x = right - group;
    for (const auto& button : buttons)
    {
        const float start = x;
        const auto ring = At(x, button_top, button.ring, kButton);
        Rect(ring, kShell, kButton / 2, 2, kAccent);
        Label(ring, button.glyph, 16, kText, Font::Bold, Align::Center);
        Label(At(x += button.ring + kGap, buttons_line, button.text + 4, 32), button.title, kSize, kText, Font::Bold);
        Clickable(At(start - 6, buttons_line - 8, button.ring + kGap + button.text + 12, 48),
                  [action = button.action](int) { action(); });
        x += button.text + kBetween;
    }
    // Under them, what just happened.
    if (!message_.empty())
        Label(At(middle, hints_line, right - middle, 28), message_, 13, kSecondary, Font::Regular, Align::Right);
}

void LibraryScene::Pill(Box box, const std::string& title, bool primary, bool focused, std::function<void()> action)
{
    Rect(box, primary ? kPill : kShell, 26, focused ? 3 : (primary ? 0 : 1.5f), focused ? kAccent : kEdge);
    Label(box, title, primary ? 20 : 17, primary ? kInk : kText, Font::Bold, Align::Center);
    Clickable(box, [action](int) { action(); });
}

std::string LibraryScene::PlanName() const
{
    if (!client_) return {};
    const auto plan = client_->Plan();
    return plan == AccountPlan::Premium ? std::string("Luna Premium") :
           plan == AccountPlan::Standard ? std::string("Luna Standard") : client_->PlanLabel();
}

std::string LibraryScene::Name(input::PadButton button) const { return input::PadButtonName(family_, button); }

input::ControllerOptions LibraryScene::MenuButtons(const PlaybackPreferences& preferences) const
{
    return input::MenuButtons(family_ == input::ControllerFamily::Nintendo, preferences.swap_ab, preferences.swap_xy);
}

std::string LibraryScene::Hints() const
{
    using input::PadButton;
    const auto preferences = LoadPlaybackPreferences();
    const std::string fullscreen = !host_.FullscreenChoice() ? std::string()
                                   : host_.Fullscreen()        ? "Esc  " + Tr("Fenêtre")
                                                               : host_.FullscreenKey() + "  " + Tr("Plein écran");
    const std::string then_fullscreen = fullscreen.empty() ? std::string() : "    " + fullscreen;
    switch (device_)
    {
    case InputDevice::Gamepad:
        return Name(MenuButtons(preferences).swap_ab ? PadButton::B : PadButton::A) + "  " + Tr("Valider") + "    " +
               Name(MenuButtons(preferences).swap_ab ? PadButton::A : PadButton::B) + "  " + Tr("Retour") + "    " +
               Name(PadButton::Menu) + "  " + Tr("Menu") +
               (preferences.virtual_keyboard && client_ ? "    " + host_.KeyboardShortcut(family_) + "  " + Tr("Clavier") : "") +
               "    " + TrFormat("Quitter une partie : {}", {host_.ExitShortcut(family_)});
    case InputDevice::Keyboard:
        return "← → ↑ ↓ " + Tr("Naviguer") + "    ↵ " + Tr("Valider") + "    ⌫ " + Tr("Retour") + then_fullscreen;
    case InputDevice::Mouse:
        if (host_.TouchScreen())
            return client_ ? Tr("Touche un jeu deux fois pour y jouer") : std::string();
        return client_ ? Tr("Double-clic : jouer") + then_fullscreen : fullscreen;
    }
    return {};
}

void LibraryScene::DrawPanel()
{
    Rect({0, 0, pixel_width_, pixel_height_}, 0x94000000);
    Clickable({0, 0, pixel_width_, pixel_height_}, [this](int) {
        if (panel_back_) panel_back_();
    });
    // With the purple keyboard, the card stays at the top, above it, and the
    // keyboard's own line shows the search.
    const bool keyboard = KeyboardOpen();
    const float width = std::min(panel_width_, width_ - 40), inner = width - 56, limit = height_ - 120;
    const float field_height = field_ && !keyboard ? 62 : 0;
    std::vector<int> buttons;
    for (std::size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].kind == 4) buttons.push_back(static_cast<int>(i));
    const float bar = buttons.empty() ? 0 : 78;
    const auto height_of = [&](const Row& row) -> float {
        switch (row.kind)
        {
        case 1: return 40;
        case 2: return 34;
        case 3: return TextHeight(row.title, 16, Font::Regular, inner) + 14;
        case 4: return 0;
        default: return 48;
        }
    };
    const auto fits = [&](int first, int last) {
        float total = 0;
        for (int i = first; i <= last; ++i) total += height_of(rows_[i]);
        return total <= limit - 84 - field_height - bar;
    };
    const int list_focus = panel_focus_ >= 0 && rows_[panel_focus_].kind == 4 ? -1 : panel_focus_;
    if (list_focus >= 0 && list_focus < panel_first_) panel_first_ = list_focus;
    while (list_focus >= 0 && !fits(panel_first_, list_focus)) ++panel_first_;
    if (panel_first_ > 0 && rows_[panel_first_ - 1].kind == 1 && list_focus >= 0 && fits(panel_first_ - 1, list_focus))
        --panel_first_;
    int last = panel_first_;
    float height = 0;
    while (last < static_cast<int>(rows_.size()) && fits(panel_first_, last)) height += height_of(rows_[last++]);
    const float card_height = 84 + field_height + height + bar + 18;
    const float left = (width_ - width) / 2, top = keyboard ? 12.f : std::max(12.f, (height_ - card_height) / 2);
    const auto card = At(left, top, width, card_height);
    Rect(card, kCard, 22, 1, kEdge);
    Clickable(card, [](int) {});
    Label(At(left + 28, top + 22, inner, 40), panel_title_, 24, kText, Font::Bold);
    if (panel_first_ > 0) Label(At(left + width - 44, top + 30, 20, 20), "▲", 12, kSecondary);
    if (last < static_cast<int>(rows_.size())) Label(At(left + width - 44, top + card_height - 30, 20, 20), "▼", 12, kSecondary);
    const bool keys = device_ != InputDevice::Mouse;
    float y = top + 76;
    if (field_ && !keyboard)
    {
        // The search field: text centred with a margin, caret at the end.
        Rect(At(left + 28, y, inner, 50), kCard, 12, 2, kAccent);
        const bool empty = field_text_.empty();
        const bool caret = field_focused_ && (std::chrono::duration_cast<std::chrono::milliseconds>(
                                                  Clock::now().time_since_epoch()).count() / 530) % 2 == 0;
        Label(At(left + 44, y, inner - 32, 50), empty ? Tr("Titre du jeu") : field_text_ + (caret ? "|" : ""), 19,
              empty ? kSecondary : kText);
        Clickable(At(left + 28, y, inner, 50), [this](int) { field_focused_ = true; });
        y += field_height;
    }
    for (int i = panel_first_; i < last; ++i)
    {
        const auto& row = rows_[i];
        const float row_height = height_of(row);
        if (row.kind == 4) continue;
        if (row.kind == 1)
            Label(At(left + 30, y + 10, inner, 30), row.title, 14, kAccent, Font::Bold);
        else if (row.kind == 2)
            Label(At(left + 30, y, inner, row_height), row.title, 15, kSecondary);
        else if (row.kind == 3)
            Label(At(left + 30, y + 4, inner, row_height), row.title, 16, kText, Font::Regular, Align::Left, true, false);
        else
        {
            const auto box = At(left + 20, y + 2, width - 40, row_height - 4);
            const bool focused = i == panel_focus_ && (keys || !field_);
            Rect(box, focused ? 0x409470ff : 0, 12, focused && keys ? 2 : 0, kAccent);
            Label(At(left + 32, y + 2, inner * .62f, row_height - 4), (row.checked ? "✓  " : "") + row.title, 17,
                  row.checked ? kAccent : kText, row.checked ? Font::Bold : Font::Regular);
            if (!row.value.empty())
                Label(At(left + 20 + inner * .62f, y + 2, width - 52 - inner * .62f, row_height - 4), row.value + "   ›",
                      15, kSecondary, Font::Regular, Align::Right);
            Clickable(box, [this, i](int) {
                panel_focus_ = i;
                if (rows_[i].action) rows_[i].action();
            });
        }
        y += row_height;
    }
    // Buttons along the bottom: the first on the left, the main one on the far right.
    float right = left + width - 28;
    for (std::size_t n = 0; n < buttons.size(); ++n)
    {
        const int i = buttons[buttons.size() - 1 - n];
        const bool primary = n == 0;
        const float button_width = std::max(150.f, Width(rows_[i].title, 17, Font::Bold) + 48);
        const bool leftmost = n + 1 == buttons.size() && buttons.size() > 1;
        const float x = leftmost ? left + 28 : right - button_width;
        right = x - 14;
        const auto box = At(x, top + card_height - 22 - 52, button_width, 52);
        const bool focused = i == panel_focus_ && keys && !field_focused_;
        Rect(box, primary ? kPill : kShell, 26, focused ? 3 : (primary ? 0 : 1), focused ? kAccent : kRing);
        Label(box, rows_[i].title, 17, primary ? kInk : kText, Font::Bold, Align::Center);
        Clickable(box, [this, i](int) {
            panel_focus_ = i;
            if (rows_[i].action) rows_[i].action();
        });
    }
    if (keyboard) DrawGameKeyboard();
}

namespace
{
// ui::PaintGameKeyboard's canvas over the library: its shapes become paints.
class SceneKeyboardCanvas
{
  public:
    SceneKeyboardCanvas(std::vector<Paint>& paints, SceneHost& host) : paints_(paints), host_(host) {}

    void RoundRect(float left, float top, float width, float height, float radius, std::uint32_t fill,
                   std::uint32_t stroke, float line)
    {
        Paint paint;
        paint.box = {left, top, width, height};
        paint.color = fill;
        paint.radius = radius;
        paint.stroke = (stroke >> 24) ? line : 0;
        paint.stroke_color = stroke;
        paints_.push_back(std::move(paint));
    }
    void Polygon(const std::vector<float>& points, std::uint32_t fill, std::uint32_t stroke, float line)
    {
        Paint paint;
        paint.kind = Paint::Kind::Path;
        for (std::size_t i = 0; i + 1 < points.size(); i += 2) paint.points.push_back({points[i], points[i + 1]});
        paint.color = fill;
        paint.stroke = (stroke >> 24) ? line : 0;
        paint.stroke_color = stroke;
        paints_.push_back(std::move(paint));
    }
    void Line(float x1, float y1, float x2, float y2, std::uint32_t color, float line)
    {
        Paint paint;
        paint.kind = Paint::Kind::Path;
        paint.points = {{x1, y1}, {x2, y2}};
        paint.closed = false;
        paint.stroke = line;
        paint.stroke_color = color;
        paints_.push_back(std::move(paint));
    }
    float TextWidth(const std::string& text, float size) { return host_.TextWidth(text, size, Font::Bold); }
    void Text(const std::string& text, float x, float y, float size, std::uint32_t color)
    {
        const float width = TextWidth(text, size);
        Paint paint;
        paint.kind = Paint::Kind::Text;
        paint.box = {x - width / 2 - size, y - size, width + 2 * size, 2 * size};
        paint.text = text;
        paint.color = color;
        paint.size = size;
        paint.font = Font::Bold;
        paint.align = Align::Center;
        paints_.push_back(std::move(paint));
    }

  private:
    std::vector<Paint>& paints_;
    SceneHost& host_;
};
} // namespace

void LibraryScene::DrawGameKeyboard()
{
    const auto preferences = LoadPlaybackPreferences();
    const auto menu = MenuButtons(preferences);
    auto view = keys_->View(family_, menu.swap_ab, menu.swap_xy);
    // The search, also typed on a real keyboard.
    view.text = field_text_;
    SceneKeyboardCanvas canvas(paints_, host_);
    PaintGameKeyboard(canvas, view, pixel_width_, pixel_height_, KeyboardUnit());
}

float LibraryScene::TrackOffset() const
{
    const float t = Progress(track_started_, track_ms_);
    const float eased = 1 - (1 - t) * (1 - t) * (1 - t);
    return track_from_ + (track_to_ - track_from_) * eased;
}

// The wall's scroll from its top, kept within the wall.
void LibraryScene::SetTrack(float offset, bool animated, std::chrono::milliseconds length)
{
    offset = std::clamp(offset, 0.f, std::max(0.f, WallHeight() - WallView()));
    track_from_ = animated ? TrackOffset() : offset;
    track_to_ = offset;
    track_ms_ = length;
    track_started_ = animated ? Clock::now() : Clock::time_point{};
}

// The selected game's row, scrolled into view.
void LibraryScene::FollowSelection(bool immediate)
{
    if (shown_.empty() || selected_ >= shown_.size()) return;
    const std::size_t columns = static_cast<std::size_t>(std::max(1, columns_));
    const float top = static_cast<float>(selected_ / columns) * (cell_h_ + wall_gap_), bottom = top + cell_h_ + 16;
    float offset = track_to_;
    if (top < offset) offset = top;
    else if (bottom > offset + WallView()) offset = bottom - WallView();
    SetTrack(offset, !immediate);
}

void LibraryScene::Select(std::size_t index)
{
    if (index >= shown_.size() || busy_) return;
    shrinking_ = index != selected_ ? selected_ : SIZE_MAX;
    selected_ = index;
    grow_started_ = Clock::now();
    FollowSelection(false);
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
    SetTrack(0, false);
    host_.Redraw();
}

void LibraryScene::CoverClicked(std::size_t index, int clicks)
{
    if (busy_) return;
    zone_ = kCovers;
    // As on a touch screen: the first click selects, the next one plays.
    if (index == selected_ || clicks >= 2)
    {
        Select(index);
        PlaySelected();
        return;
    }
    Select(index);
}

void LibraryScene::Used(InputDevice device)
{
    if (device_ == device) return;
    device_ = device;
    host_.Redraw();
}



void LibraryScene::Navigate(Move move, InputDevice device)
{
    Used(device);
    if (markets_) MarketMove(move);
    else if (panel_)
    {
        PanelMove(move);
    }
    else if (settings_) SettingsMove(move);
    else if (loading_)
    {
        if (move == Move::Activate || move == Move::Back) Cancel();
    }
    else if (!client_) LoginMove(move);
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
    case Move::Menu: case Move::Space: ShowSettings(-1); return;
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
        // Left to right: the account, the three sections, search, settings.
        static constexpr int kOrder[] = {5, 1, 2, 3, 4, 6};
        const auto at = std::ranges::find(kOrder, top_index_) - std::begin(kOrder);
        if (move == Move::Left) top_index_ = kOrder[std::max<std::ptrdiff_t>(0, at - 1)];
        else if (move == Move::Right) top_index_ = kOrder[std::min<std::ptrdiff_t>(5, at + 1)];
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
        if (shown_.empty())
        {
            if (move == Move::Up) { zone_ = kTop; top_index_ = active_top; }
            return;
        }
        // The wall: a cover at a time across, a row at a time up and down.
        const std::size_t columns = static_cast<std::size_t>(std::max(1, columns_)), count = shown_.size();
        if (move == Move::Left)
        {
            if (selected_ % columns > 0) Select(selected_ - 1);
        }
        else if (move == Move::Right)
        {
            if ((selected_ + 1) % columns != 0 && selected_ + 1 < count) Select(selected_ + 1);
        }
        else if (move == Move::Up)
        {
            if (selected_ >= columns) Select(selected_ - columns);
            else { zone_ = kTop; top_index_ = active_top; }
        }
        else if (move == Move::Down)
        {
            if (selected_ + columns < count) Select(selected_ + columns);
            else if (selected_ / columns < (count - 1) / columns) Select(count - 1);
        }
        else if (move == Move::Activate) PlaySelected();
    }
    else
    {
        // Under the wall: Play.
        action_index_ = kPlay;
        if (move == Move::Up && !shown_.empty()) zone_ = kCovers;
        else if (move == Move::Activate) PlaySelected();
    }
}

void LibraryScene::LoginMove(Move move)
{
    if (login_count_ == 0) return;
    if ((move == Move::Up || move == Move::Left) && login_focus_ > 0) --login_focus_;
    else if ((move == Move::Down || move == Move::Right) && login_focus_ + 1 < login_count_) ++login_focus_;
    else if (move == Move::Activate)
    {
        // The sign-in buttons are the only hits of this screen, in focus order.
        if (login_focus_ < hits_.size()) hits_[login_focus_].action(1);
    }
    else if (move == Move::Back && busy_) Cancel();
    else if (move == Move::Menu) ShowSettings(-1);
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

void LibraryScene::ToggleKeyboard()
{
    if (!client_ || busy_ || loading_) return;
    if (!LoadPlaybackPreferences().virtual_keyboard && !KeyboardOpen()) return;
    if (!field_)
    {
        ShowSearch();
        if (!field_) return;
        if (!KeyboardOpen()) OpenKeyboard();
    }
    else if (KeyboardOpen()) CloseKeyboard();
    else OpenKeyboard();
    host_.Redraw();
}

void LibraryScene::OpenKeyboard()
{
    const auto preferences = LoadPlaybackPreferences();
    // In the interface language, which the market may have changed.
    keys_ = std::make_unique<GameKeyboard>(UiLanguage());
    keys_->SetLook({preferences.keyboard_size, preferences.keyboard_opacity, preferences.keyboard_x,
                    preferences.keyboard_y});
    // Opened by a button still held: it waits until it is let go.
    keys_->Toggle();
    std::vector<TypedKey> none;
    keys_capture_ = keys_->Update(
        input::ApplyControllerOptions(last_pad_, MenuButtons(preferences)), Clock::now(), none);
    field_focused_ = true;
    host_.Redraw();
}

void LibraryScene::CloseKeyboard()
{
    if (keys_) keys_->Close();
}

void LibraryScene::Typed(const std::vector<TypedKey>& typed)
{
    for (const auto& key : typed)
    {
        field_focused_ = true;
        if (key.key == "Enter")
        {
            // The keyboard closed itself; the games found can be chosen.
            SubmitSearch();
            return;
        }
        if (key.key != "Backspace") field_text_ += key.key;
        else if (!field_text_.empty()) VirtualKeyboard::Backspace(field_text_);
        // Delete once the field is empty: the keyboard hides.
        else CloseKeyboard();
    }
}

void LibraryScene::KeepKeyboardLook()
{
    if (!keys_ || !keys_->TakeLookChanged()) return;
    const auto look = keys_->Look();
    auto preferences = LoadPlaybackPreferences();
    preferences.keyboard_size = look.size;
    preferences.keyboard_opacity = look.opacity;
    preferences.keyboard_x = look.x;
    preferences.keyboard_y = look.y;
    SavePlaybackPreferences(preferences);
}

void LibraryScene::Click(float x, float y, int clicks)
{
    Used(InputDevice::Mouse);
    // A key of the purple keyboard, or its − and +; elsewhere on it, nothing.
    if (KeyboardOpen())
    {
        std::vector<TypedKey> typed;
        if (keys_->TouchDown(0, x, y, pixel_width_, pixel_height_, KeyboardUnit(), Clock::now(), typed))
        {
            keys_->TouchUp(0, x, y, pixel_width_, pixel_height_, KeyboardUnit());
            Typed(typed);
            KeepKeyboardLook();
            host_.Redraw();
            return;
        }
    }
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
    if (settings_ && !panel_)
    {
        if (std::abs(dy) >= 1 && settings_editing_ < 0)
        {
            settings_first_ = std::max(0, settings_first_ + (dy > 0 ? -1 : 1));
            settings_column_ = std::min(settings_column_, 1);
            // The finger or the wheel now places the list, until a key moves
            // the focus again: a row just switched no longer pulls it back.
            settings_scrolled_ = true;
        }
    }
    else if (panel_)
    {
        if (std::abs(dy) >= 1) PanelMove(dy > 0 ? Move::Up : Move::Down);
    }
    else if (client_ && !loading_)
    {
        // The wall follows the wheel or the finger, up and down.
        const float delta = std::abs(dy) >= std::abs(dx) ? dy : dx;
        SetTrack(TrackOffset() - delta / scale_, false);
    }
    host_.Redraw();
}

// A flick carries the wall on, slowing down, about as far as the finger
// would have gone in a third of a second.
void LibraryScene::Fling(float dx, float dy)
{
    if (!client_ || loading_ || settings_ || panel_) return;
    const float velocity = std::abs(dy) >= std::abs(dx) ? dy : dx;
    if (std::abs(velocity) < 150) return;
    SetTrack(TrackOffset() - velocity * .32f / scale_, true, 900ms);
    host_.Redraw();
}

bool LibraryScene::Typing() const { return panel_ && field_; }

void LibraryScene::TypeText(const std::string& text)
{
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
    if (markets_) markets_ = false;
    else if (panel_)
    {
        if (panel_back_) panel_back_();
    }
    // Back or Escape leaves the settings, unless a value is being chosen.
    else if (settings_)
    {
        if (settings_editing_ >= 0) SettingsMove(Move::Back);
        else CloseSettings();
    }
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
    const auto now = Clock::now();
    if (keys_)
    {
        // The hint back after a size or opacity change, by any means.
        keys_->Hold(now);
        if (keys_->Revision() != keys_revision_)
        {
            keys_revision_ = keys_->Revision();
            host_.Redraw();
        }
    }
    if (!state)
    {
        pad_ = shoulders_ = 0;
        chord_held_ = menu_armed_ = false;
        last_pad_ = {};
        return;
    }
    family_ = family;
    const auto& pad = *state;
    last_pad_ = pad;
    const auto preferences = LoadPlaybackPreferences();
    const auto menu = MenuButtons(preferences);
    const bool swapped = menu.swap_ab;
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
    // The letters printed on the pad: Y opens the settings, X the search.
    set(pad.buttons & (menu.swap_xy ? input::kX : input::kY), kY);
    set(pad.buttons & (menu.swap_xy ? input::kY : input::kX), kX);
    // L1 and R1 alone change the section when released.
    const std::uint32_t shoulders = (pad.buttons & input::kLeftShoulder ? 1u : 0u) |
                                    (pad.buttons & input::kRightShoulder ? 2u : 0u) |
                                    (pad.left_trigger >= 128 ? 4u : 0u) | (pad.right_trigger >= 128 ? 8u : 0u);
    // The purple keyboard has the controller, as in a game.
    if (KeyboardOpen() || keys_capture_)
    {
        std::vector<TypedKey> typed;
        keys_capture_ = keys_->Update(input::ApplyControllerOptions(pad, menu),
                                      now, typed);
        if (pad.buttons || pad.left_trigger || pad.right_trigger) Used(InputDevice::Gamepad);
        Typed(typed);
        KeepKeyboardLook();
        if (keys_ && keys_->Revision() != keys_revision_)
        {
            keys_revision_ = keys_->Revision();
            host_.Redraw();
        }
        pad_ = buttons;
        shoulders_ = 0;
        chord_held_ = menu_armed_ = false;
        if (keys_capture_) return;
    }
    if (latched_)
    {
        latched_ = buttons != 0 || shoulders != 0;
        pad_ = buttons;
        shoulders_ = 0;
        return;
    }
    // View + Menu: the search with the keyboard once both are let go. Menu
    // alone acts when let go, so that it does not open the settings first.
    if (VirtualKeyboardChord(pad) && !chord_held_)
    {
        chord_held_ = true;
        menu_armed_ = false;
        Used(InputDevice::Gamepad);
    }
    if (chord_held_)
    {
        pad_ = buttons;
        shoulders_ = 0;
        if (pad.buttons & (input::kBack | input::kStart)) return;
        chord_held_ = false;
        ToggleKeyboard();
        latched_ = buttons != 0 || shoulders != 0;
        return;
    }
    if (shoulders) shoulders_ |= shoulders;
    else if (shoulders_)
    {
        const auto gesture = shoulders_;
        shoulders_ = 0;
        if (gesture == 1 || gesture == 2)
            Navigate(gesture == 1 ? Move::PreviousSection : Move::NextSection, InputDevice::Gamepad);
    }
    const std::uint32_t pressed = buttons & ~pad_;
    pad_ = buttons;
    if (pressed & kMenu) menu_armed_ = buttons == kMenu;
    else if (pressed) menu_armed_ = false;
    if (menu_armed_ && !(buttons & kMenu))
    {
        menu_armed_ = false;
        Navigate(Move::Menu, InputDevice::Gamepad);
        return;
    }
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
    // In the library, Y opens the settings, as its footer says, and X the
    // search; elsewhere Y searches and X is the space key.
    const bool library = client_ && !panel_ && !settings_ && !loading_ && !markets_;
    const std::pair<std::uint32_t, Move> actions[] = {{kA, Move::Activate}, {kB, Move::Back},
                                                      {kY, library ? Move::Space : Move::Search},
                                                      {kX, library ? Move::Search : Move::Space}};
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
        CloseKeyboard();
    }
    panel_ = true;
    panel_title_ = std::move(title);
    rows_ = std::move(rows);
    panel_back_ = std::move(back);
    panel_first_ = 0;
    panel_focus_ = -1;
    panel_width_ = 640;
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
    CloseKeyboard();
    rows_.clear();
    panel_back_ = nullptr;
    host_.Redraw();
}

void LibraryScene::ShowAccount()
{
    if (busy_ || !client_) return;
    // The profile and its plan on one line: « Name - Luna Standard ».
    std::string line = profile_.name;
    if (const auto plan = PlanName(); !plan.empty()) line += (line.empty() ? "" : " - ") + plan;
    std::vector<Row> rows;
    if (!line.empty()) rows.push_back({3, line});
    rows.push_back({4, Tr("Annuler"), {}, false, [this] { ClosePanel(); }});
    rows.push_back({4, Tr("Se déconnecter"), {}, false, [this] { ConfirmSignOut(); }});
    OpenPanel(Tr("Compte"), std::move(rows), [this] { ClosePanel(); });
    panel_width_ = 520;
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
            if (KeyboardOpen()) CloseKeyboard();
            else OpenKeyboard();
            host_.Redraw();
        }});
    rows.push_back({4, Tr("Rechercher"), {}, false, [this] { SubmitSearch(); }});
    OpenPanel(Tr("Rechercher un jeu"), std::move(rows), [this] { ClosePanel(); });
    // With a controller in hand, the search opens with the keyboard; on a
    // touch screen too, where it is the only one.
    if ((keyboard && device_ == InputDevice::Gamepad) || host_.TouchScreen()) OpenKeyboard();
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

std::vector<PlaybackChoice> LibraryScene::SettingsChoices(const PlaybackPreferences& preferences)
{
    return PlaybackChoices(preferences, host_.DecoderChoice(), host_.FilterChoice(), host_.FullscreenChoice(),
                           host_.TouchControls(), host_.KeyboardInGame(), true, host_.LowLatencyChoice(),
                           host_.DeblockingChoice(), host_.MouseInGame());
}

// The settings screen, as on the Mac: categories on the left, the rows of the
// chosen one on the right. A no/yes or off/on choice is a switch; another
// opens its values in the right pane. Left or Back returns one level.
std::vector<LibraryScene::SettingsCategory> LibraryScene::SettingsCategories()
{
    const auto choices = SettingsChoices(LoadPlaybackPreferences());
    std::vector<SettingsCategory> categories;
    // A section's rows under their sub-headings; `notes` adds lines at the
    // end of a sub-section, by its heading.
    const auto section = [&](PlaybackSection which, const char* icon,
                             std::map<std::string, std::vector<std::string>> notes = {}) {
        SettingsCategory category {Tr(PlaybackSectionTitle(which)), icon, {}};
        std::string group;
        const auto close_group = [&] {
            for (auto& note : notes[group]) category.rows.push_back({std::move(note), {}, 3});
        };
        for (std::size_t i = 0; i < choices.size(); ++i)
        {
            const auto& choice = choices[i];
            if (choice.section != which) continue;
            if (choice.group != group)
            {
                close_group();
                group = choice.group;
                if (!group.empty()) category.rows.push_back({group, {}, 4});
            }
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
            if (!choice.note.empty()) category.rows.push_back({choice.note, {}, 3});
        }
        close_group();
        return category;
    };
    categories.push_back(section(PlaybackSection::General, "settings"));
    categories.back().rows.push_back({Tr("Quitter LunaONE"), {}, 2, -1, false, [this] { host_.Quit(); }});
    // Under their sub-sections: how the keyboard plays, and the touch
    // controller's editor.
    std::map<std::string, std::vector<std::string>> controller_notes;
    if (host_.KeyboardInGame())
        for (const char* note : {"Clavier : flèches ou ZQSD bougent, Espace A, Échap B, X X, Y Y, Entrée Menu, Tab Vue", "A/E (Q/E en QWERTY) LB/RB, 1/3 LT/RT · Souris : un clic la prend, caméra, clic gauche RT, droit LT"})
            controller_notes[Tr("Clavier et souris")].push_back(Tr(note));
    if (host_.TouchControls())
        controller_notes[Tr("Manette tactile")].push_back(
            Tr("Manette tactile : en partie, maintiens son bouton en haut de l’écran pour "
               "déplacer et redimensionner les touches"));
    auto controller = section(PlaybackSection::Controller, "gamepad", std::move(controller_notes));
    // The shortcuts, named for the controller in hand, under their own heading.
    controller.rows.push_back({Tr("Raccourcis"), {}, 4});
    for (auto note : {TrFormat("Quitter une partie : {}", {host_.ExitShortcut(family_)}),
                      TrFormat("Clavier virtuel, menus et jeux : {}", {host_.KeyboardShortcut(family_)}),
                      TrFormat("Infos techniques en jeu : {}", {host_.OverlayShortcut(family_)}),
                      TrFormat("Clavier en jeu : {} quitte la partie, {} libère la souris",
                               {"Ctrl+Alt+Shift+Q / " + Tr("Espace + Échap"), "Ctrl+Alt+Shift+Z"})})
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
    // The version is information only.
    about.rows.push_back({"LunaONE  " + VersionLabel(), {}, 3});
    about.rows.push_back({Tr("Crédit") + "  " + ProjectCredit, {}, 3});
    about.rows.push_back({Tr(Disclaimer), {}, 3});
    about.rows.push_back({"lunaone:mark", {}, 5});
    categories.push_back(std::move(about));
    return categories;
}

void LibraryScene::ShowSettings(int)
{
    if (busy_) return;
    if (panel_) ClosePanel();
    settings_ = true;
    settings_category_ = settings_column_ = settings_row_ = settings_first_ = 0;
    settings_editing_ = -1;
    settings_scrolled_ = false;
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
    const auto choices = SettingsChoices(LoadPlaybackPreferences());
    settings_editing_ = entry.choice;
    settings_value_ = static_cast<int>(choices.at(entry.choice).selected);
    settings_column_ = 2;
    settings_motion_ = 1;
    settings_motion_at_ = Clock::now();
}

void LibraryScene::SettingsMove(Move move)
{
    settings_scrolled_ = false;
    const auto categories = SettingsCategories();
    settings_category_ = std::clamp(settings_category_, 0, static_cast<int>(categories.size()) - 1);
    const auto& category = categories[settings_category_];
    std::vector<int> targets;
    for (std::size_t i = 0; i < category.rows.size(); ++i)
        if (category.rows[i].kind < 3) targets.push_back(static_cast<int>(i));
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
        else if (move == Move::Activate && settings_row_ < static_cast<int>(category.rows.size()))
            SettingsActivate(category.rows[settings_row_], settings_row_);
    }
    else
    {
        const auto choices = SettingsChoices(LoadPlaybackPreferences());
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
    // On the space alone: nothing of the library under it.
    Clickable({0, 0, pixel_width_, pixel_height_}, [](int) {});
    Label(At(64, 32, 500, 50), Tr("Réglages"), 30, kText, Font::Bold);
    const bool close_focused = keys && settings_column_ == -1;
    Rect(At(width_ - 64 - 150, 34, 150, 46), close_focused ? 0x339470ff : kShell, 23, close_focused ? 3 : 1,
         close_focused ? kAccent : kRing);
    Label(At(width_ - 64 - 150, 34, 150, 46), Tr("Fermer"), 16, kText, Font::Bold, Align::Center);
    Clickable(At(width_ - 64 - 150, 34, 150, 46), [this](int) { CloseSettings(); });

    // Left: the categories, wider when the text is larger, up to a third of
    // the screen.
    float side = 300;
    for (const auto& item : categories) side = std::max(side, 58 + Width(item.title, 18, Font::Bold) + 14);
    side = std::min(side, std::max(300.f, width_ / 3));
    // Upright, one list at a time: the categories across the width, then the
    // one opened, its title leading back to them.
    const bool list_only = portrait_ && settings_column_ <= 0, pane_only = portrait_ && settings_column_ >= 1;
    if (portrait_) side = width_ - 128;
    for (std::size_t i = 0; i < categories.size() && !pane_only; ++i)
    {
        const bool chosen = static_cast<int>(i) == settings_category_;
        const bool focused = chosen && keys && settings_column_ == 0;
        const float y = 112 + i * 62;
        Rect(At(64, y, side, 54), chosen ? 0x339470ff : 0, 14, focused ? 2 : 0, kAccent);
        if (chosen) Rect(At(64, y + 14, 4, 26), kAccent, 2);
        Icon(At(84, y + 15, 24, 24), categories[i].icon, chosen ? kAccent : kText);
        Label(At(122, y, side - 70, 54), categories[i].title, 18, chosen ? kText : kSecondary, chosen ? Font::Bold : Font::Regular);
        Clickable(At(64, y, side, 54), [this, i](int) {
            if (settings_category_ != static_cast<int>(i))
            {
                settings_motion_ = 3;
                settings_motion_at_ = Clock::now();
            }
            settings_category_ = static_cast<int>(i);
            settings_column_ = 0;
            settings_editing_ = -1;
            settings_first_ = 0;
            if (portrait_)
            {
                // Upright, a tap opens the category.
                const auto& rows = SettingsCategories()[i].rows;
                const auto first = std::ranges::find_if(rows, [](const SettingsEntry& entry) { return entry.kind < 3; });
                settings_column_ = 1;
                settings_row_ = first == rows.end() ? 0 : static_cast<int>(first - rows.begin());
                settings_scrolled_ = false;
            }
        });
    }
    if (list_only) return;
    if (!portrait_) Rect(At(64 + side + 28, 112, 1, height_ - 180), 0x26ffffff);

    // Right: the rows of the category, or the values of the row being chosen.
    const float pane_x = pane_only ? 64 : 64 + side + 60, pane_width = width_ - pane_x - 64, pane_top = 104,
                pane_height = height_ - 172;
    const std::size_t pane_start = paints_.size();
    if (settings_editing_ >= 0)
    {
        const auto choices = SettingsChoices(LoadPlaybackPreferences());
        const auto& choice = choices.at(settings_editing_);
        Label(At(pane_x, pane_top + 8, pane_width, 44), "‹   " + choice.title, 22, kText, Font::Bold);
        Clickable(At(pane_x, pane_top + 8, pane_width, 44), [this](int) { SettingsMove(Move::Back); });
        const int visible = std::max(7, static_cast<int>((pane_height - 64) / 62)),
                  count = static_cast<int>(choice.labels.size());
        int first = std::clamp(settings_value_ - visible + 1, 0, std::max(0, count - visible));
        first = std::min(first, settings_value_);
        for (int v = first; v < std::min(count, first + visible); ++v)
        {
            const bool current = static_cast<std::size_t>(v) == choice.selected;
            const bool focused = v == settings_value_ && keys;
            const auto box = At(pane_x, pane_top + 64 + (v - first) * 62, pane_width, 54);
            Rect(box, focused ? 0x339470ff : 0x12ffffff, 14, focused ? 2 : 0, kAccent);
            Rect(At(pane_x + 20, pane_top + 64 + (v - first) * 62 + 17, 20, 20), current ? kAccent : 0, 10, 2,
                 current ? kAccent : kRing);
            if (current) Rect(At(pane_x + 26, pane_top + 64 + (v - first) * 62 + 23, 8, 8), 0xffffffff, 4);
            Label(At(pane_x + 56, pane_top + 64 + (v - first) * 62, pane_width - 76, 54), choice.labels[v], 18,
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
        // In the margin, clear of the values.
        Scrollbar(pane_x + pane_width + 22, pane_top + 64, visible * 62.f - 8, static_cast<float>(first),
                  static_cast<float>(std::min(count, first + visible) - first),
                  static_cast<float>(std::max(0, count - first - visible)));
    }
    else
    {
        if (pane_only)
        {
            Label(At(pane_x, pane_top + 8, pane_width, 44), "‹   " + category.title, 22, kText, Font::Bold);
            Clickable(At(pane_x, pane_top + 8, pane_width, 44), [this](int) {
                settings_column_ = 0;
                settings_motion_ = 2;
                settings_motion_at_ = Clock::now();
            });
        }
        else
            Label(At(pane_x, pane_top + 8, pane_width, 44), category.title, 22, kText, Font::Bold);
        // Notes wrap onto as many lines as their text needs.
        const auto height = [&](const SettingsEntry& entry) {
            if (entry.kind == 3) return std::max(40.f, TextHeight(entry.title, 15, Font::Regular, pane_width - 40) + 16);
            return entry.kind == 4 ? 44.f : entry.kind == 5 ? 100.f : 62.f;
        };
        const int rows = static_cast<int>(category.rows.size());
        // Keep the focused row inside the pane; on the last row that can be
        // focused, the notes after it come into view too.
        if (settings_column_ == 1 && settings_row_ < rows && !settings_scrolled_)
        {
            settings_first_ = std::min(settings_first_, settings_row_);
            int until = rows - 1;
            for (int i = settings_row_ + 1; i < rows; ++i)
                if (category.rows[i].kind < 3) until = settings_row_;
            const auto fits = [&](int first) {
                float total = 0;
                for (int i = first; i <= until; ++i) total += height(category.rows[i]);
                return total <= pane_height - 64;
            };
            while (settings_first_ < settings_row_ && !fits(settings_first_)) ++settings_first_;
            // A sub-section's first row brings its heading with it.
            if (settings_first_ > 0 && category.rows[settings_first_ - 1].kind == 4 && fits(settings_first_ - 1))
                --settings_first_;
        }
        settings_first_ = std::clamp(settings_first_, 0, std::max(0, rows - 1));
        float y = 64;
        int shown_until = settings_first_;
        for (int i = settings_first_; i < rows && y + height(category.rows[i]) - 8 <= pane_height; ++i)
        {
            shown_until = i + 1;
            const auto& entry = category.rows[i];
            if (entry.kind == 4)
            {
                // A sub-heading: small, violet and bold, a little apart from
                // the rows above.
                Label(At(pane_x + 20, pane_top + y + (i == settings_first_ ? 4 : 14), pane_width - 40, 26),
                      entry.title, 15, kAccent, Font::Bold);
                y += 44;
                continue;
            }
            if (entry.kind == 5)
            {
                // The white LunaONE logo of the start screen, on the left
                // under the text above it.
                Image(At(pane_x + 20, pane_top + y + 16, 180, 180 * 232 / 612.f), entry.title, 0, 1, true);
                y += height(entry);
                continue;
            }
            if (entry.kind == 3)
            {
                const float note = height(entry);
                Label(At(pane_x + 20, pane_top + y + 8, pane_width - 40, note - 8), entry.title, 15, kSecondary,
                      Font::Regular, Align::Left, true, false);
                y += note;
                continue;
            }
            const bool focused = keys && settings_column_ == 1 && i == settings_row_;
            const auto box = At(pane_x, pane_top + y, pane_width, 54);
            Rect(box, focused ? 0x339470ff : 0x12ffffff, 14, focused ? 2 : 0, kAccent);
            const bool accent = entry.kind == 2;
            Label(At(pane_x + 20, pane_top + y, pane_width * .55f, 54), entry.title, 18, accent ? kAccent : kText,
                  entry.kind == 2 ? Font::Bold : Font::Regular);
            if (entry.kind == 1)
            {
                // A switch: violet and to the right when on.
                Rect(At(pane_x + pane_width - 76, pane_top + y + 12, 54, 30), entry.on ? kAccent : 0x40ffffff, 15);
                Rect(At(pane_x + pane_width - 76 + (entry.on ? 27 : 3), pane_top + y + 15, 24, 24), 0xffffffff, 12);
            }
            else if (entry.kind == 0)
                Label(At(pane_x + pane_width * .5f, pane_top + y, pane_width * .5f - 22, 54), entry.value + "   ›", 15,
                      kSecondary, Font::Regular, Align::Right);
            else
                Label(At(pane_x + pane_width - 60, pane_top + y, 40, 54), "›", 20, kAccent, Font::Bold, Align::Right);
            Clickable(box, [this, entry, i](int) { SettingsActivate(entry, i); });
            y += 62;
        }
        // A scrollbar in the margin, clear of the rows, when they do not all fit.
        float before = 0, shown = 0, after = 0;
        for (int i = 0; i < rows; ++i)
            (i < settings_first_ ? before : i < shown_until ? shown : after) += height(category.rows[i]);
        Scrollbar(pane_x + pane_width + 22, pane_top + 64, pane_height - 72, before, shown, after);
    }
    // The right pane slides in: from the right going deeper, from the left coming back.
    const float progress = Progress(settings_motion_at_, 220ms);
    if (progress < 1 && settings_motion_)
    {
        const float eased = 1 - (1 - progress) * (1 - progress) * (1 - progress);
        const float shift = (settings_motion_ == 1 ? 36.f : settings_motion_ == 2 ? -36.f : 0.f) * scale_ * (1 - eased);
        const float rise = (settings_motion_ == 3 ? 10.f : 0.f) * scale_ * (1 - eased);
        for (std::size_t i = pane_start; i < paints_.size(); ++i)
        {
            paints_[i].box.x += shift;
            paints_[i].box.y += rise;
            paints_[i].opacity *= eased;
        }
    }

}

void LibraryScene::ApplyChoice(std::size_t index, std::size_t value)
{
    auto preferences = LoadPlaybackPreferences();
    SettingsChoices(preferences).at(index).apply(preferences, value);
    if (!SavePlaybackPreferences(preferences))
    {
        message_ = Tr("Impossible d’enregistrer les réglages vidéo.");
        return;
    }
    DeviceRegistration saved;
    SetUiLanguageForMarket(AmazonAuth::Load(saved) ? saved.market_code : preferences.market);
    if (!preferences.market.empty() && !saved_) market_ = preferences.market;
    if (host_.Fullscreen() != preferences.fullscreen) host_.SetFullscreen(preferences.fullscreen);
    text_scale_ = static_cast<float>(preferences.text_size) / 100;
    if (simple_ != preferences.simple_library)
    {
        simple_ = preferences.simple_library;
        track_from_ = track_to_ = 0;
        if (client_) FollowSelection(true);
    }
}

// Every country at once, on its own screen: a tap, a click or A chooses one,
// B or Esc goes back.
void LibraryScene::ShowMarkets()
{
    const auto& markets = luna::AmazonMarkets();
    market_focus_ = 0;
    for (std::size_t i = 0; i < markets.size(); ++i)
        if (markets[i].code == market_) market_focus_ = i;
    markets_ = true;
}

void LibraryScene::DrawMarkets()
{
    const auto& markets = luna::AmazonMarkets();
    const bool keys = device_ != InputDevice::Mouse;
    SpaceBackdrop({0, 0, pixel_width_, pixel_height_});
    Clickable({0, 0, pixel_width_, pixel_height_}, [](int) {});
    Label(At(64, 34, width_ - 128, 44), Tr("Pays du compte"), 28, kText, Font::Bold, Align::Center);
    Label(At(64, 80, width_ - 128, 30), Tr("Choisis le pays de ton compte Amazon."), 16, kSecondary, Font::Regular,
          Align::Center);
    const int columns = width_ >= 1000 ? 4 : 3;
    market_columns_ = columns;
    constexpr float kGap = 16, kCell = 74;
    const float grid_w = std::min(width_ - 128, 1080.f), cell_w = (grid_w - kGap * (columns - 1)) / columns;
    const float left = (width_ - grid_w) / 2, top = 132;
    for (std::size_t i = 0; i < markets.size(); ++i)
    {
        const auto& market = markets[i];
        const float x = left + static_cast<float>(i % columns) * (cell_w + kGap);
        const float y = top + static_cast<float>(i / columns) * (kCell + kGap);
        const bool chosen = market.code == market_, focused = keys && i == market_focus_;
        const auto box = At(x, y, cell_w, kCell);
        Rect(box, chosen ? kLogo : kShell, 18, focused ? 3 : 1.5f, focused ? (chosen ? 0xffffffff : kAccent) : kEdge);
        Label(At(x + 12, y + 9, cell_w - 24, 32), market.native_name, 19, kText, Font::Bold, Align::Center);
        Label(At(x + 12, y + 41, cell_w - 24, 24), "amazon." + market.domain, 13, chosen ? kText : kSecondary,
              Font::Regular, Align::Center);
        const std::string code = market.code;
        Clickable(box, [this, code, i](int) {
            market_focus_ = i;
            market_ = code;
            markets_ = false;
        });
    }
    const auto back = At(width_ / 2 - 110, height_ - 102, 220, 52);
    const bool back_focused = keys && market_focus_ >= markets.size();
    Rect(back, back_focused ? 0xff3a2c66 : kShell, 26, back_focused ? 3 : 1.5f, back_focused ? kAccent : kEdge);
    Label(back, Tr("Retour"), 17, kText, Font::Bold, Align::Center);
    Clickable(back, [this](int) { markets_ = false; });
}

void LibraryScene::MarketMove(Move move)
{
    const auto& markets = luna::AmazonMarkets();
    const std::size_t count = markets.size(), columns = static_cast<std::size_t>(std::max(1, market_columns_));
    auto& at = market_focus_;
    switch (move)
    {
    case Move::Left:
        if (at < count && at % columns > 0) --at;
        break;
    case Move::Right:
        if (at + 1 < count && (at + 1) % columns != 0) ++at;
        break;
    case Move::Up:
        if (at >= count) at = count - 1;
        else if (at >= columns) at -= columns;
        break;
    case Move::Down:
        if (at + columns < count) at += columns;
        else at = count;
        break;
    case Move::Activate:
        if (at < count) market_ = markets[at].code;
        markets_ = false;
        break;
    case Move::Back: markets_ = false; break;
    default: break;
    }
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
    std::thread([this, alive = alive_, host_installs = host_.InstallsUpdates()] {
        auto update = FindUpdate();
        const bool installable = host_installs ? update.Downloadable() : CanInstallUpdate(update);
        host_.Post([this, alive, update = std::move(update), installable] {
            if (!alive->load()) return;
            checking_updates_ = false;
            std::vector<Row> rows {{3, update.message}};
            if (installable)
                rows.push_back({4, TrFormat("Installer la version {}", {"V" + update.version}), {}, false,
                                [this, update] { StartUpdate(update); }});
            else if (update.available)
                rows.push_back({3, Tr("Télécharge la nouvelle version sur GitHub.")});
            rows.push_back({4, Tr("Versions GitHub"), {}, false, [this] { host_.OpenUrl(ReleasesUrl); }});
            rows.push_back({4, "OK", {}, false, [this] { ClosePanel(); }});
            OpenPanel(Tr("Vérifier les mises à jour"), std::move(rows), [this] { ClosePanel(); });
        });
    }).detach();
}

void LibraryScene::StartUpdate(UpdateInfo update)
{
    if (checking_updates_) return;
    if (host_.InstallsUpdates())
    {
        ClosePanel();
        host_.InstallUpdate(update);
        return;
    }
    checking_updates_ = true;
    // No way back while files are being replaced.
    OpenPanel(Tr("Mise à jour de LunaONE"),
              {{3, Tr("Téléchargement de la mise à jour…")},
               {3, Tr("LunaONE redémarre tout seul une fois la mise à jour installée.")}},
              [] {});
    std::thread([this, alive = alive_, update = std::move(update)] {
        std::string error;
        try { InstallUpdate(update); }
        catch (const std::exception& failure) { error = failure.what(); }
        host_.Post([this, alive, error] {
            if (!alive->load()) return;
            checking_updates_ = false;
            if (error.empty())
            {
                // The new version starts once this one has ended.
                host_.Quit();
                return;
            }
            OpenPanel(Tr("Mise à jour impossible"),
                      {{3, error},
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
            client_.reset();
            catalog_.clear();
            shown_.clear();
            shelves_.clear();
            profile_ = {};
            saved_ = false;
            settings_ = false;
            message_.clear();
            host_.Redraw();
        });
    });
}

void LibraryScene::PlaySelected()
{
    if (busy_ || !client_ || shown_.empty()) return;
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
    host_.PlayGame(*client_, game, [this, alive = alive_, exploring](const std::string& result) {
        if (!alive->load()) return;
        // Buttons still held from the exit chord must not act on the catalog.
        latched_ = true;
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
    });
}

} // namespace lunanx::ui
