// SPDX-License-Identifier: GPL-3.0-only
#include "canvas.hpp"
#include "ui/space_stars.hpp"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

namespace lunaone::knulli
{
namespace
{
using lunanx::ui::Box;
using lunanx::ui::Font;
using lunanx::ui::Paint;

std::vector<char32_t> Decode(const std::string& text)
{
    std::vector<char32_t> result;
    for (std::size_t i = 0; i < text.size();)
    {
        const auto byte = static_cast<unsigned char>(text[i]);
        char32_t code = byte;
        std::size_t length = 1;
        if (byte >= 0xf0) { code = byte & 0x07; length = 4; }
        else if (byte >= 0xe0) { code = byte & 0x0f; length = 3; }
        else if (byte >= 0xc0) { code = byte & 0x1f; length = 2; }
        else if (byte >= 0x80) { code = 0xfffd; }
        for (std::size_t j = 1; j < length; ++j)
            code = i + j < text.size() ? (code << 6) | (static_cast<unsigned char>(text[i + j]) & 0x3f) : 0xfffd;
        result.push_back(code);
        i += length;
    }
    return result;
}

std::string Encode(const std::vector<char32_t>& characters, std::size_t begin, std::size_t end)
{
    std::string text;
    for (std::size_t i = begin; i < end && i < characters.size(); ++i)
    {
        const char32_t c = characters[i];
        if (c < 0x80) text += static_cast<char>(c);
        else if (c < 0x800)
        {
            text += static_cast<char>(0xc0 | (c >> 6));
            text += static_cast<char>(0x80 | (c & 0x3f));
        }
        else if (c < 0x10000)
        {
            text += static_cast<char>(0xe0 | (c >> 12));
            text += static_cast<char>(0x80 | ((c >> 6) & 0x3f));
            text += static_cast<char>(0x80 | (c & 0x3f));
        }
        else
        {
            text += static_cast<char>(0xf0 | (c >> 18));
            text += static_cast<char>(0x80 | ((c >> 12) & 0x3f));
            text += static_cast<char>(0x80 | ((c >> 6) & 0x3f));
            text += static_cast<char>(0x80 | (c & 0x3f));
        }
    }
    return text;
}

// How much of the pixel centred on (px, py) a rounded rectangle covers.
float Coverage(float px, float py, float cx, float cy, float half_w, float half_h, float radius)
{
    if (half_w <= 0 || half_h <= 0) return 0;
    radius = std::clamp(radius, 0.0f, std::min(half_w, half_h));
    const float qx = std::abs(px - cx) - (half_w - radius), qy = std::abs(py - cy) - (half_h - radius);
    const float distance = qx > 0 && qy > 0 ? std::sqrt(qx * qx + qy * qy) - radius : std::max(qx, qy) - radius;
    return std::clamp(0.5f - distance, 0.0f, 1.0f);
}

std::uint32_t Mix(std::uint32_t a, std::uint32_t b, float t)
{
    const int weight = static_cast<int>(std::clamp(t, 0.0f, 1.0f) * 256);
    std::uint32_t result = 0;
    for (int shift = 0; shift < 32; shift += 8)
    {
        const int x = static_cast<int>((a >> shift) & 255), y = static_cast<int>((b >> shift) & 255);
        result |= static_cast<std::uint32_t>(std::clamp(x + (((y - x) * weight) >> 8), 0, 255)) << shift;
    }
    return result;
}

std::string ReadFile(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), {});
}

// A system font with the characters DejaVu lacks, mostly Chinese.
std::vector<std::filesystem::path> FallbackFonts()
{
    std::vector<std::filesystem::path> found;
    const char* const names[] = {"DroidSansFallback", "NotoSansCJK", "NotoSansSC", "SourceHanSans", "wqy-microhei",
                                 "wqy-zenhei", "WenQuanYi"};
    for (const char* root : {"/usr/share/fonts", "/userdata/system/.local/share/fonts", "/usr/share/emulationstation"})
    {
        std::error_code error;
        for (auto it = std::filesystem::recursive_directory_iterator(root, error);
             !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error))
        {
            const auto name = it->path().filename().string();
            for (const char* wanted : names)
                if (name.find(wanted) != std::string::npos &&
                    (name.ends_with(".ttf") || name.ends_with(".ttc") || name.ends_with(".otf")))
                    found.push_back(it->path());
            if (found.size() >= 2) return found;
        }
    }
    return found;
}
} // namespace

Bitmap DecodeImage(const std::string& bytes)
{
    Bitmap bitmap;
    int width = 0, height = 0, channels = 0;
    auto* data = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()), static_cast<int>(bytes.size()),
                                       &width, &height, &channels, 4);
    if (!data) return bitmap;
    bitmap.width = width;
    bitmap.height = height;
    bitmap.pixels.resize(static_cast<std::size_t>(width) * height);
    for (std::size_t i = 0; i < bitmap.pixels.size(); ++i)
    {
        const auto* p = data + i * 4;
        bitmap.pixels[i] = (static_cast<std::uint32_t>(p[3]) << 24) | (static_cast<std::uint32_t>(p[0]) << 16) |
                           (static_cast<std::uint32_t>(p[1]) << 8) | p[2];
    }
    stbi_image_free(data);
    return bitmap;
}

Bitmap LoadImageFile(const std::string& path)
{
    return DecodeImage(ReadFile(path));
}

Bitmap Resize(const Bitmap& image, int width, int height)
{
    Bitmap result;
    if (image.width <= 0 || image.height <= 0 || width <= 0 || height <= 0) return result;
    result.width = width;
    result.height = height;
    result.pixels.resize(static_cast<std::size_t>(width) * height);
    const float sx = static_cast<float>(image.width) / width, sy = static_cast<float>(image.height) / height;
    for (int y = 0; y < height; ++y)
    {
        const int y0 = static_cast<int>(y * sy), y1 = std::max(y0 + 1, std::min(image.height, static_cast<int>((y + 1) * sy)));
        for (int x = 0; x < width; ++x)
        {
            const int x0 = static_cast<int>(x * sx), x1 = std::max(x0 + 1, std::min(image.width, static_cast<int>((x + 1) * sx)));
            std::uint64_t sum[4] = {};
            int count = 0;
            for (int yy = y0; yy < y1 && yy < image.height; ++yy)
                for (int xx = x0; xx < x1 && xx < image.width; ++xx)
                {
                    const auto pixel = image.pixels[static_cast<std::size_t>(yy) * image.width + xx];
                    for (int c = 0; c < 4; ++c) sum[c] += (pixel >> (c * 8)) & 255;
                    ++count;
                }
            std::uint32_t pixel = 0;
            for (int c = 0; c < 4; ++c)
                pixel |= static_cast<std::uint32_t>(count ? sum[c] / count : 0) << (c * 8);
            result.pixels[static_cast<std::size_t>(y) * width + x] = pixel;
        }
    }
    return result;
}

Canvas::Canvas(int width, int height)
    : width_(std::max(1, width)), height_(std::max(1, height)),
      pixels_(static_cast<std::size_t>(width_) * height_, 0xff000000)
{
    ResetClip();
}

void Canvas::Clear(std::uint32_t argb)
{
    std::fill(pixels_.begin(), pixels_.end(), argb | 0xff000000);
}

void Canvas::SetClip(Box box)
{
    clip_left_ = std::clamp(static_cast<int>(std::floor(box.x)), 0, width_);
    clip_top_ = std::clamp(static_cast<int>(std::floor(box.y)), 0, height_);
    clip_right_ = std::clamp(static_cast<int>(std::ceil(box.x + box.w)), 0, width_);
    clip_bottom_ = std::clamp(static_cast<int>(std::ceil(box.y + box.h)), 0, height_);
}

void Canvas::ResetClip()
{
    clip_left_ = clip_top_ = 0;
    clip_right_ = width_;
    clip_bottom_ = height_;
}

void Canvas::Blend(std::uint32_t& pixel, std::uint32_t argb, float coverage)
{
    const int alpha = static_cast<int>(((argb >> 24) & 255) * std::clamp(coverage, 0.0f, 1.0f) + 0.5f);
    if (alpha <= 0) return;
    if (alpha >= 255)
    {
        pixel = argb | 0xff000000;
        return;
    }
    std::uint32_t result = 0xff000000;
    for (int shift = 0; shift < 24; shift += 8)
    {
        const int d = static_cast<int>((pixel >> shift) & 255), s = static_cast<int>((argb >> shift) & 255);
        result |= static_cast<std::uint32_t>(d + (s - d) * alpha / 255) << shift;
    }
    pixel = result;
}

void Canvas::FillRoundRect(Box box, float radius, std::uint32_t argb, float opacity)
{
    if ((argb >> 24) == 0 || opacity <= 0 || box.w <= 0 || box.h <= 0) return;
    const int left = std::max(clip_left_, static_cast<int>(std::floor(box.x)));
    const int top = std::max(clip_top_, static_cast<int>(std::floor(box.y)));
    const int right = std::min(clip_right_, static_cast<int>(std::ceil(box.x + box.w)));
    const int bottom = std::min(clip_bottom_, static_cast<int>(std::ceil(box.y + box.h)));
    const float cx = box.x + box.w / 2, cy = box.y + box.h / 2;
    for (int y = top; y < bottom; ++y)
        for (int x = left; x < right; ++x)
        {
            const float coverage = Coverage(x + 0.5f, y + 0.5f, cx, cy, box.w / 2, box.h / 2, radius);
            if (coverage > 0) Blend(pixels_[static_cast<std::size_t>(y) * width_ + x], argb, coverage * opacity);
        }
}

void Canvas::StrokeRoundRect(Box box, float radius, float width, std::uint32_t argb, float opacity)
{
    if ((argb >> 24) == 0 || opacity <= 0 || width <= 0 || box.w <= 0 || box.h <= 0) return;
    const int left = std::max(clip_left_, static_cast<int>(std::floor(box.x)));
    const int top = std::max(clip_top_, static_cast<int>(std::floor(box.y)));
    const int right = std::min(clip_right_, static_cast<int>(std::ceil(box.x + box.w)));
    const int bottom = std::min(clip_bottom_, static_cast<int>(std::ceil(box.y + box.h)));
    const float cx = box.x + box.w / 2, cy = box.y + box.h / 2;
    for (int y = top; y < bottom; ++y)
        for (int x = left; x < right; ++x)
        {
            const float outer = Coverage(x + 0.5f, y + 0.5f, cx, cy, box.w / 2, box.h / 2, radius);
            if (outer <= 0) continue;
            const float inner = Coverage(x + 0.5f, y + 0.5f, cx, cy, box.w / 2 - width, box.h / 2 - width,
                                         std::max(0.0f, radius - width));
            const float coverage = outer - inner;
            if (coverage > 0) Blend(pixels_[static_cast<std::size_t>(y) * width_ + x], argb, coverage * opacity);
        }
}

void Canvas::Line(float x1, float y1, float x2, float y2, float width, std::uint32_t argb, float opacity)
{
    if ((argb >> 24) == 0 || opacity <= 0 || width <= 0) return;
    const float half = width / 2;
    const int left = std::max(clip_left_, static_cast<int>(std::floor(std::min(x1, x2) - half - 1)));
    const int top = std::max(clip_top_, static_cast<int>(std::floor(std::min(y1, y2) - half - 1)));
    const int right = std::min(clip_right_, static_cast<int>(std::ceil(std::max(x1, x2) + half + 1)));
    const int bottom = std::min(clip_bottom_, static_cast<int>(std::ceil(std::max(y1, y2) + half + 1)));
    const float dx = x2 - x1, dy = y2 - y1, length = dx * dx + dy * dy;
    for (int y = top; y < bottom; ++y)
        for (int x = left; x < right; ++x)
        {
            const float px = x + 0.5f - x1, py = y + 0.5f - y1;
            const float t = length > 0 ? std::clamp((px * dx + py * dy) / length, 0.0f, 1.0f) : 0;
            const float distance = std::hypot(px - t * dx, py - t * dy) - half;
            const float coverage = std::clamp(0.5f - distance, 0.0f, 1.0f);
            if (coverage > 0) Blend(pixels_[static_cast<std::size_t>(y) * width_ + x], argb, coverage * opacity);
        }
}

void Canvas::FillPolygon(const std::vector<float>& points, std::uint32_t argb, float opacity)
{
    const std::size_t corners = points.size() / 2;
    if ((argb >> 24) == 0 || opacity <= 0 || corners < 3) return;
    float min_x = points[0], max_x = points[0], min_y = points[1], max_y = points[1];
    for (std::size_t i = 1; i < corners; ++i)
    {
        min_x = std::min(min_x, points[i * 2]);
        max_x = std::max(max_x, points[i * 2]);
        min_y = std::min(min_y, points[i * 2 + 1]);
        max_y = std::max(max_y, points[i * 2 + 1]);
    }
    const int left = std::max(clip_left_, static_cast<int>(std::floor(min_x)));
    const int top = std::max(clip_top_, static_cast<int>(std::floor(min_y)));
    const int right = std::min(clip_right_, static_cast<int>(std::ceil(max_x)));
    const int bottom = std::min(clip_bottom_, static_cast<int>(std::ceil(max_y)));
    // Even-odd: a point is inside when a ray from it crosses an odd number of edges.
    const auto inside = [&](float px, float py) {
        bool in = false;
        for (std::size_t i = 0, j = corners - 1; i < corners; j = i++)
        {
            const float xi = points[i * 2], yi = points[i * 2 + 1], xj = points[j * 2], yj = points[j * 2 + 1];
            if ((yi > py) != (yj > py) && px < (xj - xi) * (py - yi) / (yj - yi) + xi) in = !in;
        }
        return in;
    };
    for (int y = top; y < bottom; ++y)
        for (int x = left; x < right; ++x)
        {
            int hits = 0;
            for (int sy = 0; sy < 4; ++sy)
                for (int sx = 0; sx < 4; ++sx)
                    hits += inside(x + (sx + 0.5f) / 4, y + (sy + 0.5f) / 4) ? 1 : 0;
            if (hits > 0) Blend(pixels_[static_cast<std::size_t>(y) * width_ + x], argb, hits / 16.0f * opacity);
        }
}

void Canvas::Image(const Bitmap& image, Box box, float radius, float opacity, bool fit)
{
    if (image.width <= 0 || image.height <= 0 || opacity <= 0 || box.w <= 0 || box.h <= 0) return;
    const float iw = static_cast<float>(image.width), ih = static_cast<float>(image.height);
    const float scale = fit ? std::min(box.w / iw, box.h / ih) : std::max(box.w / iw, box.h / ih);
    const float shown_x = box.x + (box.w - iw * scale) / 2, shown_y = box.y + (box.h - ih * scale) / 2;
    const int left = std::max({clip_left_, static_cast<int>(std::floor(box.x)), static_cast<int>(std::floor(shown_x))});
    const int top = std::max({clip_top_, static_cast<int>(std::floor(box.y)), static_cast<int>(std::floor(shown_y))});
    const int right = std::min({clip_right_, static_cast<int>(std::ceil(box.x + box.w)),
                                static_cast<int>(std::ceil(shown_x + iw * scale))});
    const int bottom = std::min({clip_bottom_, static_cast<int>(std::ceil(box.y + box.h)),
                                 static_cast<int>(std::ceil(shown_y + ih * scale))});
    const float cx = box.x + box.w / 2, cy = box.y + box.h / 2;
    // Drawn at its own size: pixel for pixel.
    const bool exact = std::abs(scale - 1) < 0.02f;
    const auto at = [&](int x, int y) {
        return image.pixels[static_cast<std::size_t>(std::clamp(y, 0, image.height - 1)) * image.width +
                            std::clamp(x, 0, image.width - 1)];
    };
    for (int y = top; y < bottom; ++y)
    {
        const float sy = (y + 0.5f - shown_y) / scale - 0.5f;
        const int y0 = static_cast<int>(std::floor(sy));
        const float fy = sy - y0;
        for (int x = left; x < right; ++x)
        {
            const float mask = radius > 0 ? Coverage(x + 0.5f, y + 0.5f, cx, cy, box.w / 2, box.h / 2, radius) : 1;
            if (mask <= 0) continue;
            if (exact)
            {
                const auto color = at(static_cast<int>(x + 0.5f - shown_x), static_cast<int>(y + 0.5f - shown_y));
                Blend(pixels_[static_cast<std::size_t>(y) * width_ + x], color, mask * opacity);
                continue;
            }
            const float sx = (x + 0.5f - shown_x) / scale - 0.5f;
            const int x0 = static_cast<int>(std::floor(sx));
            const float fx = sx - x0;
            const auto top_color = Mix(at(x0, y0), at(x0 + 1, y0), fx);
            const auto bottom_color = Mix(at(x0, y0 + 1), at(x0 + 1, y0 + 1), fx);
            const auto color = Mix(top_color, bottom_color, fy);
            Blend(pixels_[static_cast<std::size_t>(y) * width_ + x], color, mask * opacity);
        }
    }
}

void Canvas::VerticalGradient(Box box, const std::vector<std::uint32_t>& stops)
{
    if (stops.empty() || box.h <= 0) return;
    const int left = std::max(clip_left_, static_cast<int>(std::floor(box.x)));
    const int top = std::max(clip_top_, static_cast<int>(std::floor(box.y)));
    const int right = std::min(clip_right_, static_cast<int>(std::ceil(box.x + box.w)));
    const int bottom = std::min(clip_bottom_, static_cast<int>(std::ceil(box.y + box.h)));
    for (int y = top; y < bottom; ++y)
    {
        const float t = std::clamp((y + 0.5f - box.y) / box.h, 0.0f, 1.0f) * static_cast<float>(stops.size() - 1);
        const auto index = std::min(static_cast<std::size_t>(t), stops.size() - 1);
        const auto color = index + 1 < stops.size() ? Mix(stops[index], stops[index + 1], t - index) : stops[index];
        for (int x = left; x < right; ++x)
            Blend(pixels_[static_cast<std::size_t>(y) * width_ + x], color, 1);
    }
}

void Canvas::Backdrop(Box box)
{
    const int left = std::max(clip_left_, static_cast<int>(std::floor(box.x)));
    const int top = std::max(clip_top_, static_cast<int>(std::floor(box.y)));
    const int right = std::min(clip_right_, static_cast<int>(std::ceil(box.x + box.w)));
    const int bottom = std::min(clip_bottom_, static_cast<int>(std::ceil(box.y + box.h)));
    const float diagonal = box.w * box.w + box.h * box.h;
    struct Glow
    {
        float x, y, radius;
        std::uint32_t color;
    };
    const Glow glows[] = {{.82f, .18f, .45f, 0x707c4dff}, {.08f, .92f, .4f, 0x40b06bff}};
    for (int y = top; y < bottom; ++y)
        for (int x = left; x < right; ++x)
        {
            auto& pixel = pixels_[static_cast<std::size_t>(y) * width_ + x];
            // The logo's violet deepening to night blue, from the top left.
            const float t = diagonal > 0 ? std::clamp(((x + 0.5f - box.x) * box.w + (y + 0.5f - box.y) * box.h) / diagonal, 0.0f, 1.0f) : 0;
            pixel = t < .55f ? Mix(0xff3a1f9a, 0xff1b1150, t / .55f) : Mix(0xff1b1150, 0xff0c0820, (t - .55f) / .45f);
            for (const auto& glow : glows)
            {
                const float distance = std::hypot(x + 0.5f - (box.x + glow.x * box.w), y + 0.5f - (box.y + glow.y * box.h));
                const float strength = 1 - distance / (glow.radius * box.w);
                if (strength > 0) Blend(pixel, glow.color, strength);
            }
        }
}

void Canvas::Mask(int x, int y, int width, int height, const std::uint8_t* alpha, int stride, std::uint32_t argb,
                  float opacity)
{
    for (int row = std::max(0, clip_top_ - y); row < height && y + row < clip_bottom_; ++row)
        for (int column = std::max(0, clip_left_ - x); column < width && x + column < clip_right_; ++column)
        {
            const std::uint8_t value = alpha[static_cast<std::size_t>(row) * stride + column];
            if (value)
                Blend(pixels_[static_cast<std::size_t>(y + row) * width_ + x + column], argb, value / 255.0f * opacity);
        }
}

struct Fonts::Face
{
    std::string data;
    stbtt_fontinfo info {};
    float ascent = 0, descent = 0, gap = 0;
    bool ready = false;

    bool Load(const std::filesystem::path& path)
    {
        data = ReadFile(path);
        if (data.empty()) return false;
        const auto* bytes = reinterpret_cast<const unsigned char*>(data.data());
        const int offset = stbtt_GetFontOffsetForIndex(bytes, 0);
        if (offset < 0 || !stbtt_InitFont(&info, bytes, offset)) return false;
        int a = 0, d = 0, g = 0;
        stbtt_GetFontVMetrics(&info, &a, &d, &g);
        ascent = static_cast<float>(a);
        descent = static_cast<float>(d);
        gap = static_cast<float>(g);
        ready = true;
        return true;
    }
};

Fonts::Fonts(const std::string& folder)
{
    // Regular, bold and monospace from the package, or from the system.
    const char* const files[] = {"DejaVuSans.ttf", "DejaVuSans-Bold.ttf", "DejaVuSansMono.ttf"};
    for (const char* file : files)
    {
        auto face = std::make_unique<Face>();
        for (const auto& path : {std::filesystem::path(folder) / "fonts" / file,
                                 std::filesystem::path("/usr/share/fonts/truetype/dejavu") / file,
                                 std::filesystem::path("/usr/share/fonts/dejavu") / file})
            if (face->Load(path)) break;
        faces_.push_back(std::move(face));
    }
    for (const auto& path : FallbackFonts())
    {
        auto face = std::make_unique<Face>();
        if (face->Load(path)) faces_.push_back(std::move(face));
    }
}

Fonts::~Fonts() = default;

bool Fonts::Ready() const
{
    return !faces_.empty() && faces_[0]->ready;
}

float Fonts::Scale(Face& face, float size) const
{
    return stbtt_ScaleForMappingEmToPixels(&face.info, size);
}

Fonts::Face* Fonts::FaceFor(char32_t character, Font font, int& glyph)
{
    const std::size_t preferred = font == Font::Bold ? 1 : font == Font::Mono ? 2 : 0;
    for (std::size_t pass = 0; pass < faces_.size() + 1; ++pass)
    {
        const std::size_t index = pass == 0 ? preferred : pass - 1;
        if (index >= faces_.size() || !faces_[index]->ready) continue;
        glyph = stbtt_FindGlyphIndex(&faces_[index]->info, static_cast<int>(character));
        if (glyph) return faces_[index].get();
    }
    glyph = 0;
    return faces_[preferred]->ready ? faces_[preferred].get() : (faces_[0]->ready ? faces_[0].get() : nullptr);
}

const Fonts::Glyph& Fonts::GlyphOf(char32_t character, float size, Font font)
{
    const auto key = static_cast<std::uint64_t>(character) | (static_cast<std::uint64_t>(std::lround(size * 4)) << 21) |
                     (static_cast<std::uint64_t>(font) << 40);
    if (const auto found = glyphs_.find(key); found != glyphs_.end()) return found->second;
    Glyph glyph;
    int index = 0;
    if (auto* face = FaceFor(character, font, index))
    {
        const float scale = Scale(*face, size);
        int advance = 0, bearing = 0;
        stbtt_GetGlyphHMetrics(&face->info, index, &advance, &bearing);
        glyph.advance = advance * scale;
        int width = 0, height = 0, left = 0, top = 0;
        if (unsigned char* bitmap = stbtt_GetGlyphBitmap(&face->info, scale, scale, index, &width, &height, &left, &top))
        {
            glyph.width = width;
            glyph.height = height;
            glyph.left = left;
            // From the line's top: the primary face's ascent, then the glyph's offset.
            glyph.top = static_cast<int>(std::lround(faces_[0]->ascent * Scale(*faces_[0], size))) + top;
            glyph.alpha.assign(bitmap, bitmap + static_cast<std::size_t>(width) * height);
            stbtt_FreeBitmap(bitmap, nullptr);
        }
    }
    if (glyphs_.size() > 6000) glyphs_.clear();
    return glyphs_.emplace(key, std::move(glyph)).first->second;
}

float Fonts::Width(const std::string& text, float size, Font font)
{
    if (!Ready()) return 0;
    float width = 0;
    for (const char32_t character : Decode(text))
        width += GlyphOf(character, size, font).advance;
    return width;
}

float Fonts::LineHeight(float size, Font)
{
    if (!Ready()) return size;
    auto& face = *faces_[0];
    return (face.ascent - face.descent + face.gap) * Scale(face, size);
}

std::vector<std::string> Fonts::Wrap(const std::string& text, float size, Font font, float width)
{
    std::vector<std::string> lines;
    const auto characters = Decode(text);
    std::size_t start = 0;
    while (start <= characters.size())
    {
        // One paragraph at a time.
        std::size_t end = start;
        while (end < characters.size() && characters[end] != U'\n') ++end;
        std::size_t line_start = start;
        while (line_start < end)
        {
            float used = 0;
            std::size_t cut = line_start, last_space = std::string::npos;
            while (cut < end)
            {
                const float advance = GlyphOf(characters[cut], size, font).advance;
                if (used + advance > width && cut > line_start) break;
                if (characters[cut] == U' ') last_space = cut;
                used += advance;
                ++cut;
            }
            std::size_t next = cut;
            if (cut < end && last_space != std::string::npos && last_space > line_start)
            {
                cut = last_space;
                next = last_space + 1;
            }
            lines.push_back(Encode(characters, line_start, cut));
            line_start = next;
            while (line_start < end && characters[line_start] == U' ' && line_start != start) ++line_start;
        }
        if (start == end) lines.emplace_back();
        start = end + 1;
    }
    if (lines.empty()) lines.emplace_back();
    return lines;
}

std::string Fonts::Ellipsize(const std::string& text, float size, Font font, float width)
{
    if (Width(text, size, font) <= width) return text;
    const auto characters = Decode(text);
    const float dots = GlyphOf(U'…', size, font).advance;
    float used = 0;
    std::size_t end = 0;
    while (end < characters.size())
    {
        const float advance = GlyphOf(characters[end], size, font).advance;
        if (used + advance + dots > width) break;
        used += advance;
        ++end;
    }
    while (end > 0 && characters[end - 1] == U' ') --end;
    return Encode(characters, 0, end) + "…";
}

void Fonts::Draw(Canvas& canvas, const std::string& line, float x, float top, float size, Font font,
                 std::uint32_t argb, float opacity)
{
    if (!Ready()) return;
    float pen = x;
    for (const char32_t character : Decode(line))
    {
        const auto& glyph = GlyphOf(character, size, font);
        if (glyph.width > 0 && glyph.height > 0)
            canvas.Mask(static_cast<int>(std::lround(pen)) + glyph.left, static_cast<int>(std::lround(top)) + glyph.top,
                        glyph.width, glyph.height, glyph.alpha.data(), glyph.width, argb, opacity);
        pen += glyph.advance;
    }
}

void Render(Canvas& canvas, Fonts& fonts, const std::vector<Paint>& paints,
            const std::function<const Bitmap*(const std::string&, int, int)>& image)
{
    static const std::vector<std::uint32_t> shade = {0xbd110f1d, 0x55100d1c, 0x28100c17, 0xd8090612, 0xff090611};
    for (const auto& paint : paints)
    {
        const auto& box = paint.box;
        switch (paint.kind)
        {
        case Paint::Kind::Rect:
            canvas.FillRoundRect(box, paint.radius, paint.color, paint.opacity);
            if (paint.stroke > 0)
                canvas.StrokeRoundRect(box, paint.radius, paint.stroke, paint.stroke_color, paint.opacity);
            break;
        case Paint::Kind::Text:
        {
            if (paint.text.empty()) break;
            std::vector<std::string> lines;
            if (paint.wrap && box.w > 0) lines = fonts.Wrap(paint.text, paint.size, paint.font, box.w);
            else lines.push_back(box.w > 0 ? fonts.Ellipsize(paint.text, paint.size, paint.font, box.w) : paint.text);
            const float line_height = fonts.LineHeight(paint.size, paint.font);
            const float height = line_height * static_cast<float>(lines.size());
            float top = paint.middle ? box.y + (box.h - height) / 2 : box.y;
            canvas.SetClip({box.x - 2, box.y - 2, box.w + 4, box.h + 4});
            for (const auto& line : lines)
            {
                const float width = fonts.Width(line, paint.size, paint.font);
                const float x = paint.align == lunanx::ui::Align::Center ? box.x + (box.w - width) / 2 :
                                paint.align == lunanx::ui::Align::Right  ? box.x + box.w - width
                                                                         : box.x;
                fonts.Draw(canvas, line, x, top, paint.size, paint.font, paint.color, paint.opacity);
                top += line_height;
            }
            canvas.ResetClip();
            break;
        }
        case Paint::Kind::Image:
        {
            // First the picture as decoded, to learn its proportions; then at
            // the size it is drawn.
            const Bitmap* picture = image(paint.text, 0, 0);
            if (!picture || picture->width <= 0 || picture->height <= 0) break;
            const float iw = static_cast<float>(picture->width), ih = static_cast<float>(picture->height);
            const float scale = paint.fit ? std::min(box.w / iw, box.h / ih) : std::max(box.w / iw, box.h / ih);
            const int width = std::max(1, static_cast<int>(std::lround(iw * scale)));
            const int height = std::max(1, static_cast<int>(std::lround(ih * scale)));
            if (const Bitmap* sized = image(paint.text, width, height))
                picture = sized;
            canvas.Image(*picture, box, paint.radius, paint.opacity, paint.fit);
            break;
        }
        case Paint::Kind::Icon:
        {
            const float side = std::min(box.w, box.h), unit = side / 24;
            const float left = box.x + (box.w - side) / 2, top = box.y + (box.h - side) / 2;
            for (const auto& stroke : lunanx::ui::IconStrokes(paint.text))
                for (std::size_t i = 0; i < stroke.size(); ++i)
                {
                    const auto& from = stroke[i == 0 ? 0 : i - 1];
                    const auto& to = stroke[i];
                    if (i == 0 && stroke.size() > 1) continue;
                    canvas.Line(left + from.x * unit, top + from.y * unit, left + to.x * unit, top + to.y * unit,
                                1.85f * unit, paint.color, paint.opacity);
                }
            break;
        }
        case Paint::Kind::Path:
        {
            const std::size_t count = paint.points.size();
            if (count < 2) break;
            if (paint.closed && count >= 3 && (paint.color >> 24) != 0)
            {
                std::vector<float> corners;
                for (const auto& point : paint.points)
                {
                    corners.push_back(point.x);
                    corners.push_back(point.y);
                }
                canvas.FillPolygon(corners, paint.color, paint.opacity);
            }
            if (paint.stroke > 0 && (paint.stroke_color >> 24) != 0)
                for (std::size_t i = 0; i + 1 < count + (paint.closed && count > 2 ? 1 : 0); ++i)
                {
                    const auto& from = paint.points[i];
                    const auto& to = paint.points[(i + 1) % count];
                    canvas.Line(from.x, from.y, to.x, to.y, paint.stroke, paint.stroke_color, paint.opacity);
                }
            break;
        }
        case Paint::Kind::Shade:
            canvas.VerticalGradient(box, shade);
            break;
        case Paint::Kind::Backdrop:
            canvas.Backdrop(box);
            break;
        case Paint::Kind::Space:
        {
            // The starfield, shown only inside the box.
            static std::vector<lunanx::ui::Star> stars;
            static int stars_width = 0, stars_height = 0;
            if (canvas.Width() != stars_width || canvas.Height() != stars_height)
            {
                stars = lunanx::ui::SpaceStars(static_cast<float>(canvas.Width()), static_cast<float>(canvas.Height()));
                stars_width = canvas.Width();
                stars_height = canvas.Height();
            }
            canvas.FillRoundRect(box, 0, lunanx::ui::kSpaceSky);
            for (const auto& star : stars)
                if (star.x >= box.x && star.x < box.x + box.w && star.y >= box.y && star.y < box.y + box.h)
                    canvas.FillRoundRect({star.x - star.radius, star.y - star.radius, 2 * star.radius, 2 * star.radius},
                                         star.radius, star.color);
            break;
        }
        }
    }
}
} // namespace lunaone::knulli
