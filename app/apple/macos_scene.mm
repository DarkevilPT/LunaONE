// SPDX-License-Identifier: GPL-3.0-only
// LunaONE on the Mac: the library screen shared with the iPhone, Windows,
// Linux and KNULLI, drawn with Core Graphics in a window and driven by the
// mouse, the trackpad, the keyboard or a controller.

#import <AppKit/AppKit.h>
#import <GameController/GameController.h>
#import <ImageIO/ImageIO.h>

#include "macos_player.hpp"
#include "macos_window.hpp"
#include "playback_support.hpp"
#include "../desktop/runtime.hpp"
#include "core/i18n.hpp"
#include "core/playback_preferences.hpp"
#include "luna/cookie_jar.hpp"
#include "ui/image_cache.hpp"
#include "ui/library_scene.hpp"
#include "ui/space_stars.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <ctime>
#include <map>
#include <memory>
#include <string>
#include <vector>

@class LunaScene;

namespace
{
using lunanx::ui::Align;
using lunanx::ui::Font;
using lunanx::ui::Paint;

NSColor* Colour(std::uint32_t argb, float opacity = 1)
{
    return [NSColor colorWithSRGBRed:((argb >> 16) & 255) / 255.0 green:((argb >> 8) & 255) / 255.0
                                blue:(argb & 255) / 255.0 alpha:(argb >> 24) / 255.0 * opacity];
}

NSFont* FontOf(float size, Font font)
{
    size = std::max(1.0f, size);
    if (font == Font::Mono) return [NSFont monospacedSystemFontOfSize:size weight:NSFontWeightSemibold];
    return [NSFont systemFontOfSize:size weight:font == Font::Bold ? NSFontWeightBold : NSFontWeightRegular];
}

CGFloat LineHeight(NSFont* font) { return std::ceil(font.ascender - font.descender + font.leading); }

NSString* Text(const std::string& text) { return [NSString stringWithUTF8String:text.c_str()] ?: @""; }
NSString* Label(const char* french) { return Text(lunanx::Tr(french)); }

NSDictionary* Attributes(float size, Font font, NSColor* colour, Align align, bool wrap)
{
    auto paragraph = [NSMutableParagraphStyle new];
    paragraph.alignment = align == Align::Center ? NSTextAlignmentCenter :
                          align == Align::Right  ? NSTextAlignmentRight : NSTextAlignmentLeft;
    paragraph.lineBreakMode = wrap ? NSLineBreakByWordWrapping : NSLineBreakByTruncatingTail;
    return @{NSFontAttributeName : FontOf(size, font), NSForegroundColorAttributeName : colour ?: NSColor.whiteColor,
             NSParagraphStyleAttributeName : paragraph};
}

CGSize Measure(const std::string& text, float size, Font font, float width, bool wrap)
{
    const auto bounds = [Text(text) boundingRectWithSize:NSMakeSize(width > 0 ? width : CGFLOAT_MAX, CGFLOAT_MAX)
        options:wrap ? NSStringDrawingUsesLineFragmentOrigin : 0
        attributes:Attributes(size, font, nil, Align::Left, wrap) context:nil];
    return CGSizeMake(std::ceil(bounds.size.width), std::ceil(bounds.size.height));
}

NSBezierPath* Rounded(NSRect box, CGFloat radius)
{
    radius = std::clamp<CGFloat>(radius, 0, std::min(box.size.width, box.size.height) / 2);
    return radius > 0 ? [NSBezierPath bezierPathWithRoundedRect:box xRadius:radius yRadius:radius]
                      : [NSBezierPath bezierPathWithRect:box];
}

// Artwork comes only from Amazon's image hosts; the white logo is built in.
bool Allowed(const std::string& address)
{
    if (address == "lunaone:mark") return true;
    if (!address.starts_with("https://")) return false;
    const auto host = address.substr(8, address.find('/', 8) - 8);
    return host.ends_with(".media-amazon.com") || host.ends_with(".images-amazon.com");
}

// The Mac's key codes (Carbon's kVK_ values).
enum Key : unsigned short
{
    kReturn = 36, kTab = 48, kSpace = 49, kDelete = 51, kEscape = 53, kKeypadEnter = 76,
    kLeft = 123, kRight = 124, kDown = 125, kUp = 126
};
} // namespace

@interface LunaSceneView : NSView
@property(nonatomic, assign) lunanx::ui::LibraryScene* scene;
@property(nonatomic, weak) LunaScene* controller;
@end

@interface LunaScene : NSObject <NSApplicationDelegate, NSWindowDelegate>
@property(nonatomic, readonly) LunaWindow* window;
@property(nonatomic, readonly) LunaSceneView* sceneView;
- (BOOL)imageReady:(const std::string&)address;
- (NSImage*)image:(NSString*)address size:(NSSize)size radius:(CGFloat)radius fit:(BOOL)fit;
- (void)play:(const lunanx::luna::LunaClient&)client game:(const lunanx::luna::Game&)game;
- (void)toggleFullscreen:(id)sender;
@end

namespace
{
class Host final : public lunanx::ui::SceneHost
{
  public:
    explicit Host(LunaScene* controller) : controller_(controller) {}

    void Post(std::function<void()> task) override
    {
        dispatch_async(dispatch_get_main_queue(), ^{
            try { task(); }
            catch (const std::exception& error) { NSLog(@"LunaONE: %s", error.what()); }
        });
    }
    void Redraw() override { controller_.sceneView.needsDisplay = YES; }
    float TextWidth(const std::string& text, float size, Font font) override
    {
        return static_cast<float>(Measure(text, size, font, -1, false).width);
    }
    float TextHeight(const std::string& text, float size, Font font, float width) override
    {
        return static_cast<float>(Measure(text, size, font, width, true).height);
    }
    bool ImageReady(const std::string& address) override { return [controller_ imageReady:address]; }
    // The game in its own window; the library waits behind it.
    void Play(const lunanx::luna::LunaClient& client, const lunanx::luna::Game& game) override
    {
        [controller_ play:client game:game];
    }
    bool Fullscreen() override { return lunaone::apple::IsBorderlessFullscreen(controller_.window); }
    std::string FullscreenKey() override { return "⌃⌘F"; }
    void SetFullscreen(bool fullscreen) override
    {
        lunaone::apple::SetBorderlessFullscreen(controller_.window, fullscreen);
        Redraw();
    }
    void OpenUrl(const std::string& address) override
    {
        if (NSURL* url = [NSURL URLWithString:Text(address)]) [NSWorkspace.sharedWorkspace openURL:url];
    }
    // « Quitter LunaONE » in the settings, or the end of an update.
    void Quit() override
    {
        dispatch_async(dispatch_get_main_queue(), ^{ [NSApp terminate:nil]; });
    }
    std::string DeviceCountry() override
    {
        NSString* country = [NSLocale.currentLocale objectForKey:NSLocaleCountryCode];
        return country.length ? std::string(country.uppercaseString.UTF8String) : std::string();
    }
    std::string SystemStatus() override
    {
        const std::time_t now = std::time(nullptr);
        std::tm local {};
        localtime_r(&now, &local);
        char clock[16] = {};
        std::strftime(clock, sizeof(clock), "%H:%M", &local);
        std::string status = clock;
        if (const auto network = network_.Label(); !network.empty()) status += " · " + network;
        if (const int battery = lunaone::apple::SystemBatteryPercent(); battery >= 0)
            status += " · " + std::to_string(battery) + "%";
        return status;
    }
    // The Mac's player decodes in hardware or in software, filters the
    // picture and deblocks it on the GPU.
    bool DecoderChoice() override { return true; }
    bool FilterChoice() override { return true; }
    bool DeblockingChoice() override { return true; }

  private:
    __weak LunaScene* controller_;
    lunaone::apple::NetworkStatus network_;
};
} // namespace

@implementation LunaSceneView
{
    std::vector<lunanx::ui::Star> _stars;
    NSSize _starsSize;
    NSTrackingArea* _tracking;
    CGFloat _wheelRows;
}

- (BOOL)isFlipped { return YES; }
- (BOOL)isOpaque { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)event { return YES; }

- (void)setFrameSize:(NSSize)size
{
    [super setFrameSize:size];
    self.needsDisplay = YES;
}

- (void)updateTrackingAreas
{
    [super updateTrackingAreas];
    if (_tracking) [self removeTrackingArea:_tracking];
    _tracking = [[NSTrackingArea alloc] initWithRect:NSZeroRect
        options:NSTrackingMouseMoved | NSTrackingActiveInKeyWindow | NSTrackingInVisibleRect owner:self userInfo:nil];
    [self addTrackingArea:_tracking];
}

- (void)drawRect:(NSRect)dirty
{
    auto context = NSGraphicsContext.currentContext.CGContext;
    const NSSize size = self.bounds.size;
    [Colour(lunanx::ui::kSpaceSky) setFill];
    NSRectFill(self.bounds);
    if (!_scene) return;
    LunaScene* controller = _controller;
    const auto paints = _scene->Draw(static_cast<float>(size.width), static_cast<float>(size.height));
    const CGFloat pixel = self.window.backingScaleFactor ?: 1;
    for (const auto& paint : paints)
    {
        const NSRect box = NSMakeRect(paint.box.x, paint.box.y, paint.box.w, paint.box.h);
        switch (paint.kind)
        {
        case Paint::Kind::Rect:
            if ((paint.color >> 24) != 0)
            {
                // Square cells (the QR code) without smoothing, so that no
                // faint seam shows between them.
                const bool square = paint.radius <= 0 && paint.stroke <= 0;
                if (square) CGContextSetShouldAntialias(context, false);
                [Colour(paint.color, paint.opacity) setFill];
                [Rounded(box, paint.radius) fill];
                if (square) CGContextSetShouldAntialias(context, true);
            }
            if (paint.stroke > 0)
            {
                const CGFloat inset = paint.stroke / 2;
                auto path = Rounded(NSInsetRect(box, inset, inset), std::max<CGFloat>(0, paint.radius - inset));
                path.lineWidth = paint.stroke;
                [Colour(paint.stroke_color, paint.opacity) setStroke];
                [path stroke];
            }
            break;
        case Paint::Kind::Text:
        {
            if (paint.text.empty()) break;
            auto attributes = Attributes(paint.size, paint.font, Colour(paint.color, paint.opacity), paint.align, paint.wrap);
            // Only wrapped text needs measuring; a line is a font's height.
            const CGFloat height = paint.wrap ? Measure(paint.text, paint.size, paint.font, paint.box.w, true).height
                                              : LineHeight(FontOf(paint.size, paint.font));
            const CGFloat top = paint.middle ? box.origin.y + (box.size.height - height) / 2 : box.origin.y;
            CGContextSaveGState(context);
            CGContextClipToRect(context, NSInsetRect(box, -2, -2));
            [Text(paint.text) drawWithRect:NSMakeRect(box.origin.x, top, box.size.width, paint.wrap ? height + 2 : height)
                                   options:NSStringDrawingUsesLineFragmentOrigin | NSStringDrawingTruncatesLastVisibleLine
                                attributes:attributes context:nil];
            CGContextRestoreGState(context);
            break;
        }
        case Paint::Kind::Image:
        {
            // Already at the size drawn and rounded: copied, not resampled.
            NSImage* image = [controller imageReady:paint.text]
                ? [controller image:Text(paint.text) size:box.size radius:paint.radius fit:paint.fit] : nil;
            if (!image) break;
            const NSRect at = NSMakeRect(std::round(box.origin.x * pixel) / pixel, std::round(box.origin.y * pixel) / pixel,
                                         image.size.width, image.size.height);
            [image drawInRect:at fromRect:NSZeroRect operation:NSCompositingOperationSourceOver fraction:paint.opacity
               respectFlipped:YES hints:nil];
            break;
        }
        case Paint::Kind::Space:
        {
            // Ninety still stars over the whole window: only those inside the box show.
            if (!NSEqualSizes(_starsSize, size))
            {
                _stars = lunanx::ui::SpaceStars(static_cast<float>(size.width), static_cast<float>(size.height));
                _starsSize = size;
            }
            CGContextSaveGState(context);
            CGContextClipToRect(context, box);
            [Colour(lunanx::ui::kSpaceSky) setFill];
            NSRectFill(box);
            for (const auto& star : _stars)
            {
                [Colour(star.color) setFill];
                [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(star.x - star.radius, star.y - star.radius,
                                                                   2 * star.radius, 2 * star.radius)] fill];
            }
            CGContextRestoreGState(context);
            break;
        }
        case Paint::Kind::Path:
        {
            if (paint.points.size() < 2) break;
            auto path = [NSBezierPath bezierPath];
            for (std::size_t i = 0; i < paint.points.size(); ++i)
            {
                const NSPoint point = NSMakePoint(paint.points[i].x, paint.points[i].y);
                if (i) [path lineToPoint:point];
                else [path moveToPoint:point];
            }
            if (paint.closed)
            {
                [path closePath];
                if ((paint.color >> 24) != 0)
                {
                    [Colour(paint.color, paint.opacity) setFill];
                    [path fill];
                }
            }
            if (paint.stroke > 0 && (paint.stroke_color >> 24) != 0)
            {
                path.lineWidth = paint.stroke;
                path.lineCapStyle = NSLineCapStyleRound;
                path.lineJoinStyle = NSLineJoinStyleRound;
                [Colour(paint.stroke_color, paint.opacity) setStroke];
                [path stroke];
            }
            break;
        }
        case Paint::Kind::Icon:
        {
            const CGFloat side = std::min(box.size.width, box.size.height), unit = side / 24;
            const CGFloat left = box.origin.x + (box.size.width - side) / 2, top = box.origin.y + (box.size.height - side) / 2;
            [Colour(paint.color, paint.opacity) setStroke];
            for (const auto& stroke : lunanx::ui::IconStrokes(paint.text))
            {
                auto path = [NSBezierPath bezierPath];
                path.lineWidth = 1.85 * unit;
                path.lineCapStyle = NSLineCapStyleRound;
                path.lineJoinStyle = NSLineJoinStyleRound;
                for (std::size_t i = 0; i < stroke.size(); ++i)
                {
                    const NSPoint point = NSMakePoint(left + stroke[i].x * unit, top + stroke[i].y * unit);
                    if (i) [path lineToPoint:point];
                    else [path moveToPoint:point];
                }
                [path stroke];
            }
            break;
        }
        case Paint::Kind::Shade:
        {
            // LibraryScreen's shade, top to bottom.
            const std::uint32_t stops[] = {0xbd110f1d, 0x55100d1c, 0x28100c17, 0xd8090612, 0xff090611};
            NSMutableArray* colours = [NSMutableArray array];
            CGFloat locations[5];
            for (int i = 0; i < 5; ++i)
            {
                [colours addObject:(__bridge id)Colour(stops[i]).CGColor];
                locations[i] = i / 4.0;
            }
            auto space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            auto gradient = CGGradientCreateWithColors(space, (__bridge CFArrayRef)colours, locations);
            CGContextSaveGState(context);
            CGContextClipToRect(context, box);
            CGContextDrawLinearGradient(context, gradient, CGPointMake(0, NSMinY(box)), CGPointMake(0, NSMaxY(box)), 0);
            CGContextRestoreGState(context);
            CGGradientRelease(gradient);
            CGColorSpaceRelease(space);
            break;
        }
        case Paint::Kind::Backdrop:
        {
            // The sign-in screen: the logo's violet deepening to night blue, with two glows.
            auto space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            const CGFloat locations[] = {0, .55, 1};
            NSArray* colours = @[(__bridge id)Colour(0xff3a1f9a).CGColor, (__bridge id)Colour(0xff1b1150).CGColor,
                                 (__bridge id)Colour(0xff0c0820).CGColor];
            auto gradient = CGGradientCreateWithColors(space, (__bridge CFArrayRef)colours, locations);
            CGContextSaveGState(context);
            CGContextClipToRect(context, box);
            CGContextDrawLinearGradient(context, gradient, box.origin, CGPointMake(NSMaxX(box), NSMaxY(box)), 0);
            CGGradientRelease(gradient);
            const struct { CGFloat x, y, radius; std::uint32_t colour; } glows[] = {
                {.82, .18, .45, 0x707c4dff}, {.08, .92, .4, 0x40b06bff}};
            for (const auto& glow : glows)
            {
                const CGPoint centre = CGPointMake(box.origin.x + glow.x * box.size.width, box.origin.y + glow.y * box.size.height);
                const CGFloat edge[] = {0, 1};
                NSArray* light = @[(__bridge id)Colour(glow.colour).CGColor, (__bridge id)Colour(glow.colour & 0x00ffffff).CGColor];
                auto radial = CGGradientCreateWithColors(space, (__bridge CFArrayRef)light, edge);
                CGContextDrawRadialGradient(context, radial, centre, 0, centre, glow.radius * box.size.width, 0);
                CGGradientRelease(radial);
            }
            CGContextRestoreGState(context);
            CGColorSpaceRelease(space);
            break;
        }
        }
    }
}

- (NSPoint)pointOf:(NSEvent*)event { return [self convertPoint:event.locationInWindow fromView:nil]; }

- (void)mouseDown:(NSEvent*)event
{
    if (!_scene) return;
    const NSPoint point = [self pointOf:event];
    _scene->Click(static_cast<float>(point.x), static_cast<float>(point.y), event.clickCount >= 2 ? 2 : 1);
}

- (void)mouseMoved:(NSEvent*)event
{
    if (_scene) _scene->PointerMoved();
}

// A mouse's back button closes what is open, like Esc.
- (void)otherMouseDown:(NSEvent*)event
{
    if (_scene && event.buttonNumber == 3) _scene->Escape();
}

// The wall of covers follows the trackpad or the wheel; lists move a row a
// notch, or a row for every 36 points a trackpad travels.
- (void)scrollWheel:(NSEvent*)event
{
    if (!_scene) return;
    const bool lists = _scene->PanelOpen() || _scene->SettingsOpen();
    if (!event.hasPreciseScrollingDeltas)
    {
        _scene->Wheel(static_cast<float>(event.scrollingDeltaX * 40), static_cast<float>(event.scrollingDeltaY * 40));
        return;
    }
    if (event.phase == NSEventPhaseBegan) _wheelRows = 0;
    if (lists)
    {
        // The momentum after a swipe does not keep scrolling a list.
        if (event.momentumPhase != NSEventPhaseNone) return;
        constexpr CGFloat step = 36;
        _wheelRows += event.scrollingDeltaY;
        while (std::abs(_wheelRows) >= step)
        {
            const CGFloat direction = _wheelRows > 0 ? 1 : -1;
            _scene->Wheel(0, static_cast<float>(direction * 40));
            _wheelRows -= direction * step;
        }
        return;
    }
    _scene->Wheel(static_cast<float>(event.scrollingDeltaX), static_cast<float>(event.scrollingDeltaY));
}

- (void)keyDown:(NSEvent*)event
{
    using lunanx::ui::InputDevice;
    using lunanx::ui::Move;
    if (!_scene) return;
    if (lunaone::apple::IsFullscreenShortcut(event))
    {
        _scene->ToggleFullscreen();
        return;
    }
    if (event.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagControl))
    {
        [super keyDown:event];
        return;
    }
    switch (event.keyCode)
    {
    case kLeft: _scene->Navigate(Move::Left, InputDevice::Keyboard); return;
    case kRight: _scene->Navigate(Move::Right, InputDevice::Keyboard); return;
    case kUp: _scene->Navigate(Move::Up, InputDevice::Keyboard); return;
    case kDown: _scene->Navigate(Move::Down, InputDevice::Keyboard); return;
    case kReturn:
    case kKeypadEnter: _scene->Navigate(Move::Activate, InputDevice::Keyboard); return;
    case kDelete: _scene->Backspace(); return;
    case kEscape:
        // Esc closes a panel, otherwise leaves full screen for the window.
        if (!_scene->Escape() && lunaone::apple::IsBorderlessFullscreen(self.window)) _scene->ToggleFullscreen();
        return;
    case kTab: return;
    default: break;
    }
    NSString* characters = event.characters;
    bool printable = characters.length > 0;
    for (NSUInteger i = 0; i < characters.length; ++i)
    {
        const unichar character = [characters characterAtIndex:i];
        if (character < 0x20 || character == 0x7f || (character >= 0xf700 && character <= 0xf8ff)) printable = false;
    }
    if (_scene->Typing() && printable) _scene->TypeText(characters.UTF8String ?: "");
    else if (event.keyCode == kSpace) _scene->Navigate(Move::Activate, InputDevice::Keyboard);
    else [super keyDown:event];
}

// ⌘V in the search field.
- (void)paste:(id)sender
{
    NSString* text = [NSPasteboard.generalPasteboard stringForType:NSPasteboardTypeString];
    if (!_scene || !_scene->Typing() || !text.length) return;
    text = [[text componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet] componentsJoinedByString:@" "];
    _scene->TypeText(text.UTF8String ?: "");
}

- (BOOL)validateMenuItem:(NSMenuItem*)item
{
    if (item.action == @selector(paste:)) return _scene && _scene->Typing();
    return YES;
}
@end

@implementation LunaScene
{
    std::unique_ptr<Host> _host;
    std::unique_ptr<lunanx::ui::LibraryScene> _scene;
    NSTimer* _ticker;
    // Pictures decoded, those at the size drawn, those on their way and
    // those that failed.
    NSCache<NSString*, id>* _images;
    NSCache<NSString*, NSImage*>* _sized;
    NSMutableSet<NSString*>* _pending;
    NSMutableSet<NSString*>* _failed;
    NSOperationQueue* _artworkQueue;
    BOOL _playing;
    BOOL _snapshots;
    std::string _menuLanguage;
    std::chrono::steady_clock::time_point _nextClock;
}

- (void)applicationDidFinishLaunching:(NSNotification*)notification
{
    NSDictionary<NSString*, NSString*>* environment = NSProcessInfo.processInfo.environment;
    _snapshots = environment[@"LUNAONE_SNAPSHOT"] != nil;
    _images = [NSCache new];
    _images.totalCostLimit = 128 << 20;
    _sized = [NSCache new];
    _sized.totalCostLimit = 96 << 20;
    _pending = [NSMutableSet set];
    _failed = [NSMutableSet set];
    _artworkQueue = [NSOperationQueue new];
    _artworkQueue.maxConcurrentOperationCount = 4;
    _artworkQueue.qualityOfService = NSQualityOfServiceUserInitiated;

    NSSize size = NSMakeSize(1280, 720);
    // LUNAONE_SNAPSHOT_SIZE=900x1300 opens another shape of window.
    if (NSString* asked = environment[@"LUNAONE_SNAPSHOT_SIZE"])
        if (NSArray<NSString*>* parts = [asked componentsSeparatedByString:@"x"]; parts.count == 2)
            size = NSMakeSize(std::max(400, parts[0].intValue), std::max(300, parts[1].intValue));
    _window = [[LunaWindow alloc] initWithContentRect:NSMakeRect(0, 0, size.width, size.height)
        styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable |
                  NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
    _window.title = @"LunaONE";
    _window.contentMinSize = NSMakeSize(640, 480);
    _window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    _window.backgroundColor = Colour(lunanx::ui::kSpaceSky);
    _window.delegate = self;
    _window.releasedWhenClosed = NO;
    // The green button: the borderless full screen, remembered.
    __weak LunaScene* weakSelf = self;
    _window.fullscreenChanged = ^(BOOL fullscreen) {
        auto preferences = lunanx::LoadPlaybackPreferences();
        preferences.fullscreen = fullscreen;
        lunanx::SavePlaybackPreferences(preferences);
        weakSelf.sceneView.needsDisplay = YES;
    };
    _sceneView = [[LunaSceneView alloc] initWithFrame:NSMakeRect(0, 0, size.width, size.height)];
    _sceneView.wantsLayer = YES;
    _sceneView.layerContentsRedrawPolicy = NSViewLayerContentsRedrawOnSetNeedsDisplay;
    _window.contentView = _sceneView;

    _host = std::make_unique<Host>(self);
    _scene = std::make_unique<lunanx::ui::LibraryScene>(*_host);
    _sceneView.scene = _scene.get();
    _sceneView.controller = self;
    // Development aid: LUNAONE_SNAPSHOT_DEMO=1 shows a few public covers
    // without an account, to check the layout.
    if (environment[@"LUNAONE_SNAPSHOT_DEMO"])
    {
        std::vector<lunanx::luna::Game> games;
        const char* const covers[] = {"B1aAZe7VMLL", "91vEktb7H7L", "B18bK8qu3vL", "A1B8RfQ6+-L", "B1zPBo+nagL",
                                      "C1jur-SHZhL", "91KENrzYk8L", "91xr3LEUJQL", "81wxZcCl3dL", "81RPs7YObdL"};
        for (int i = 0; i < 24; ++i)
        {
            lunanx::luna::Game game;
            game.title = "Demo " + std::to_string(i + 1);
            game.asin = "D" + std::to_string(i);
            game.image_portrait = std::string("https://m.media-amazon.com/images/I/") + covers[i % 10] + ".png";
            game.image_landscape = "https://m.media-amazon.com/images/I/D1p70L4uifL.png";
            game.publisher = "Publisher";
            game.genres = {"Action", "Aventure"};
            games.push_back(std::move(game));
        }
        _scene->ShowGames(std::make_shared<lunanx::luna::LunaClient>(lunanx::luna::CookieJar {}), std::move(games));
    }
    else
        _scene->Start();
    [self buildMenu];

    [_window center];
    if (_snapshots) [_window orderBack:nil];
    else [_window makeKeyAndOrderFront:nil];
    lunaone::apple::ReportDeviceDisplay(_window.screen);
    if (lunanx::LoadPlaybackPreferences().fullscreen && !_snapshots)
        lunaone::apple::SetBorderlessFullscreen(_window, true);
    if (!_snapshots) [NSApp activateIgnoringOtherApps:YES];
    [_window makeFirstResponder:_sceneView];

    // The controller about 60 times a second; the clock and the animations redraw.
    _ticker = [NSTimer timerWithTimeInterval:1.0 / 60 target:self selector:@selector(tick) userInfo:nil repeats:YES];
    [NSRunLoop.mainRunLoop addTimer:_ticker forMode:NSDefaultRunLoopMode];

    // Development aid: LUNAONE_SNAPSHOT=<file.png> writes the window to that
    // file every second, without screen recording rights;
    // LUNAONE_SNAPSHOT_KEYS=menu,down,enter… moves first, as a controller would.
    if (_snapshots)
    {
        if (NSString* keys = environment[@"LUNAONE_SNAPSHOT_KEYS"])
        {
            using lunanx::ui::Move;
            const std::map<std::string, Move> names {{"up", Move::Up}, {"down", Move::Down}, {"left", Move::Left},
                {"right", Move::Right}, {"enter", Move::Activate}, {"back", Move::Back}, {"menu", Move::Menu},
                {"search", Move::Search}, {"space", Move::Space}};
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
                for (NSString* key in [keys componentsSeparatedByString:@","])
                    if (const auto found = names.find(key.UTF8String ?: ""); found != names.end())
                        self->_scene->Navigate(found->second, lunanx::ui::InputDevice::Gamepad);
                self.sceneView.needsDisplay = YES;
            });
        }
        [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(snapshot) userInfo:nil repeats:YES];
    }
}

- (void)snapshot
{
    NSString* path = NSProcessInfo.processInfo.environment[@"LUNAONE_SNAPSHOT"];
    NSBitmapImageRep* bitmap = [_sceneView bitmapImageRepForCachingDisplayInRect:_sceneView.bounds];
    if (!bitmap) return;
    [_sceneView cacheDisplayInRect:_sceneView.bounds toBitmapImageRep:bitmap];
    [[bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:path atomically:YES];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication*)sender { return YES; }

- (void)applicationWillTerminate:(NSNotification*)notification
{
    [_ticker invalidate];
    [_artworkQueue cancelAllOperations];
    _sceneView.scene = nullptr;
    _scene.reset();
}

- (void)windowDidChangeScreen:(NSNotification*)notification
{
    lunaone::apple::ReportDeviceDisplay(_window.screen);
}

- (void)windowDidResize:(NSNotification*)notification { _sceneView.needsDisplay = YES; }

- (void)buildMenu
{
    _menuLanguage = lunanx::UiLanguage();
    auto menu = [NSMenu new];
    const auto submenu = [&](NSString* title) {
        auto item = [NSMenuItem new];
        item.submenu = [[NSMenu alloc] initWithTitle:title];
        [menu addItem:item];
        return item.submenu;
    };
    auto application = submenu(@"LunaONE");
    [application addItemWithTitle:Label("Quitter LunaONE") action:@selector(terminate:) keyEquivalent:@"q"];
    // Copy and paste in the search field.
    auto edit = submenu(Label("Édition"));
    [edit addItemWithTitle:Label("Couper") action:@selector(cut:) keyEquivalent:@"x"];
    [edit addItemWithTitle:Label("Copier") action:@selector(copy:) keyEquivalent:@"c"];
    [edit addItemWithTitle:Label("Coller") action:@selector(paste:) keyEquivalent:@"v"];
    [edit addItemWithTitle:Label("Tout sélectionner") action:@selector(selectAll:) keyEquivalent:@"a"];
    auto view = submenu(Label("Affichage"));
    auto full = [view addItemWithTitle:Label("Plein écran") action:@selector(toggleFullscreen:) keyEquivalent:@"f"];
    full.keyEquivalentModifierMask = NSEventModifierFlagControl | NSEventModifierFlagCommand;
    full.target = self;
    auto window = submenu(Label("Fenêtre"));
    [window addItemWithTitle:Label("Réduire") action:@selector(performMiniaturize:) keyEquivalent:@"m"];
    [window addItemWithTitle:Label("Fermer") action:@selector(performClose:) keyEquivalent:@"w"];
    NSApp.mainMenu = menu;
}

- (void)toggleFullscreen:(id)sender
{
    if (_scene && !_playing) _scene->ToggleFullscreen();
}

// The controller drives the library while LunaONE is in front; the clock and
// the animations redraw it.
- (void)tick
{
    if (_playing || !_scene) return;
    // The menus follow the language chosen in the settings.
    if (lunanx::UiLanguage() != _menuLanguage) [self buildMenu];
    GCController* controller = NSApp.isActive && !_snapshots ? lunaone::apple::ActiveGamepad() : nil;
    if (controller.extendedGamepad)
    {
        const auto state = lunaone::apple::ReadGamepad(controller.extendedGamepad);
        _scene->Gamepad(&state, lunaone::apple::ControllerFamilyOf(controller));
    }
    else
        _scene->Gamepad(nullptr, lunanx::input::ControllerFamily::Xbox);
    const auto now = std::chrono::steady_clock::now();
    if (_scene->Animating() || now >= _nextClock)
    {
        if (now >= _nextClock) _nextClock = now + std::chrono::seconds(30);
        _sceneView.needsDisplay = YES;
    }
}

// The game in its own window, until it ends; the library then comes back as
// it was, in full screen if chosen.
- (void)play:(const lunanx::luna::LunaClient&)client game:(const lunanx::luna::Game&)game
{
    _playing = YES;
    // While a game plays no cover is fetched: the stream has the connection.
    _artworkQueue.suspended = YES;
    try { lunaone::apple::Play(client, game, {}, [] { return false; }, true); }
    catch (...)
    {
        [self playEnded];
        throw;
    }
    [self playEnded];
}

- (void)playEnded
{
    _playing = NO;
    _artworkQueue.suspended = NO;
    lunaone::apple::SetBorderlessFullscreen(_window, lunanx::LoadPlaybackPreferences().fullscreen);
    lunaone::apple::UpdatePresentation();
    [_window makeKeyAndOrderFront:nil];
    [_window makeFirstResponder:_sceneView];
    _sceneView.needsDisplay = YES;
}

- (BOOL)imageReady:(const std::string&)address
{
    NSString* key = Text(address);
    if ([_images objectForKey:key]) return YES;
    if (address == "lunaone:logo")
    {
        NSURL* logoUrl = [NSBundle.mainBundle URLForResource:@"LunaONE" withExtension:@"png"];
        NSImage* logo = logoUrl ? [[NSImage alloc] initWithContentsOfURL:logoUrl] : nil;
        CGImageRef icon = [logo CGImageForProposedRect:nullptr context:nil hints:nil];
        if (icon) [_images setObject:(__bridge id)icon forKey:key];
        return icon != nullptr;
    }
    if ([_pending containsObject:key] || [_failed containsObject:key]) return NO;
    if (!Allowed(address))
    {
        [_failed addObject:key];
        return NO;
    }
    [_pending addObject:key];
    __weak LunaScene* weakSelf = self;
    const std::string source = address;
    [_artworkQueue addOperationWithBlock:^{
        // From the disk cache, or downloaded and kept there; decoded here, off
        // the interface thread, so that scrolling stays smooth.
        const std::string bytes = lunanx::ui::ImageBytes(source);
        CGImageRef image = nullptr;
        if (!bytes.empty())
        {
            NSData* data = [NSData dataWithBytes:bytes.data() length:bytes.size()];
            if (CGImageSourceRef decoder = CGImageSourceCreateWithData((__bridge CFDataRef)data, nullptr))
            {
                NSDictionary* options = @{(__bridge id)kCGImageSourceShouldCacheImmediately : @YES};
                image = CGImageSourceCreateImageAtIndex(decoder, 0, (__bridge CFDictionaryRef)options);
                CFRelease(decoder);
            }
            if (!image) lunanx::ui::ForgetImage(source);
        }
        id ready = image ? CFBridgingRelease(image) : nil;
        dispatch_async(dispatch_get_main_queue(), ^{
            LunaScene* strongSelf = weakSelf;
            if (!strongSelf) return;
            [strongSelf->_pending removeObject:key];
            if (ready)
            {
                CGImageRef decoded = (__bridge CGImageRef)ready;
                const auto cost = CGImageGetWidth(decoded) * CGImageGetHeight(decoded) * 4;
                [strongSelf->_images setObject:ready forKey:key cost:cost];
            }
            else
                [strongSelf->_failed addObject:key];
            strongSelf->_sceneView.needsDisplay = YES;
        });
    }];
    return NO;
}

// A picture at the size it is drawn, its corners cut, made once: the wall
// then copies pixels instead of resampling every cover on every frame.
- (NSImage*)image:(NSString*)address size:(NSSize)size radius:(CGFloat)radius fit:(BOOL)fit
{
    id stored = [_images objectForKey:address];
    if (!stored) return nil;
    CGImageRef image = (__bridge CGImageRef)stored;
    const CGFloat pixel = _window.backingScaleFactor ?: 1;
    const NSSize box = NSMakeSize(std::round(size.width), std::round(size.height));
    const CGFloat iw = CGImageGetWidth(image), ih = CGImageGetHeight(image);
    if (box.width < 1 || box.height < 1 || iw <= 0 || ih <= 0) return nil;
    NSString* key = [NSString stringWithFormat:@"%@|%.0f|%.0f|%.1f|%d|%.0f", address, box.width, box.height, radius, fit, pixel];
    if (NSImage* ready = [_sized objectForKey:key]) return ready;
    const size_t width = static_cast<size_t>(box.width * pixel), height = static_cast<size_t>(box.height * pixel);
    auto space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef context = CGBitmapContextCreate(nullptr, width, height, 8, 0, space,
                                                 kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Host);
    CGColorSpaceRelease(space);
    if (!context) return nil;
    const CGRect frame = CGRectMake(0, 0, width, height);
    const CGFloat corner = std::clamp<CGFloat>(radius * pixel, 0, std::min(frame.size.width, frame.size.height) / 2 - .01);
    if (corner > 0)
    {
        CGPathRef clip = CGPathCreateWithRoundedRect(frame, corner, corner, nullptr);
        CGContextAddPath(context, clip);
        CGContextClip(context);
        CGPathRelease(clip);
    }
    const CGFloat scale = fit ? std::min(width / iw, height / ih) : std::max(width / iw, height / ih);
    CGContextSetInterpolationQuality(context, kCGInterpolationHigh);
    CGContextDrawImage(context, CGRectMake((width - iw * scale) / 2, (height - ih * scale) / 2, iw * scale, ih * scale), image);
    CGImageRef drawn = CGBitmapContextCreateImage(context);
    CGContextRelease(context);
    if (!drawn) return nil;
    NSImage* ready = [[NSImage alloc] initWithCGImage:drawn size:box];
    CGImageRelease(drawn);
    [_sized setObject:ready forKey:key cost:width * height * 4];
    return ready;
}
@end

int main()
{
    @autoreleasepool
    {
        try
        {
            const lunaone::desktop::AccountLock lock;
            const lunaone::desktop::CurlRuntime curl;
            [NSApplication sharedApplication];
            [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
            auto delegate = [LunaScene new];
            NSApp.delegate = delegate;
            [NSApp run];
            return 0;
        }
        catch (const std::exception& error)
        {
            auto alert = [NSAlert new];
            alert.messageText = @"LunaONE";
            alert.informativeText = Text(error.what());
            [alert runModal];
            return 1;
        }
    }
}
