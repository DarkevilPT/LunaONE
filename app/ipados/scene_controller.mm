// SPDX-License-Identifier: GPL-3.0-only
// The shared library screen drawn with Core Graphics, sized to the window like
// on every other platform, and driven by touch, a keyboard or a controller.

#import "scene_controller.hpp"
#import "player_controller.hpp"

#include "playback_support.hpp"
#include "core/i18n.hpp"
#include "core/runtime_journal.hpp"
#include "luna/cookie_jar.hpp"
#include "ui/image_cache.hpp"
#include "ui/library_scene.hpp"

#import <GameController/GameController.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

@class LunaSceneController;

namespace
{
using lunanx::ui::Align;
using lunanx::ui::Font;
using lunanx::ui::Paint;

UIColor* Colour(std::uint32_t argb, float opacity = 1)
{
    return [UIColor colorWithRed:((argb >> 16) & 255) / 255.0 green:((argb >> 8) & 255) / 255.0
                            blue:(argb & 255) / 255.0 alpha:(argb >> 24) / 255.0 * opacity];
}

UIFont* FontOf(float size, Font font)
{
    size = std::max(1.0f, size);
    if (font == Font::Mono)
        return [UIFont monospacedSystemFontOfSize:size weight:UIFontWeightSemibold];
    return [UIFont systemFontOfSize:size weight:font == Font::Bold ? UIFontWeightBold : UIFontWeightRegular];
}

NSString* Text(const std::string& text)
{
    return [NSString stringWithUTF8String:text.c_str()] ?: @"";
}

NSDictionary* Attributes(float size, Font font, UIColor* colour, Align align, bool wrap)
{
    auto paragraph = [NSMutableParagraphStyle new];
    paragraph.alignment = align == Align::Center ? NSTextAlignmentCenter :
                          align == Align::Right  ? NSTextAlignmentRight : NSTextAlignmentLeft;
    paragraph.lineBreakMode = wrap ? NSLineBreakByWordWrapping : NSLineBreakByTruncatingTail;
    return @{NSFontAttributeName : FontOf(size, font), NSForegroundColorAttributeName : colour ?: UIColor.whiteColor,
             NSParagraphStyleAttributeName : paragraph};
}

CGSize Measure(const std::string& text, float size, Font font, float width, bool wrap)
{
    const auto bounds = [Text(text) boundingRectWithSize:CGSizeMake(width > 0 ? width : CGFLOAT_MAX, CGFLOAT_MAX)
        options:wrap ? NSStringDrawingUsesLineFragmentOrigin : 0
        attributes:Attributes(size, font, nil, Align::Left, wrap) context:nil];
    return CGSizeMake(std::ceil(bounds.size.width), std::ceil(bounds.size.height));
}

UIBezierPath* Rounded(CGRect box, CGFloat radius)
{
    radius = std::clamp<CGFloat>(radius, 0, std::min(box.size.width, box.size.height) / 2);
    return radius > 0 ? [UIBezierPath bezierPathWithRoundedRect:box cornerRadius:radius] : [UIBezierPath bezierPathWithRect:box];
}

// Artwork comes only from Amazon's image hosts.
bool Allowed(const std::string& address)
{
    if (!address.starts_with("https://")) return false;
    const auto host = address.substr(8, address.find('/', 8) - 8);
    return host.ends_with(".media-amazon.com") || host.ends_with(".images-amazon.com");
}
} // namespace

@interface LunaSceneView : UIView
@property(nonatomic, assign) lunanx::ui::LibraryScene* scene;
@property(nonatomic, weak) LunaSceneController* controller;
- (UIEdgeInsets)sceneInsets;
@end

@interface LunaSceneController ()
- (void)playGame:(const lunanx::luna::LunaClient&)client game:(const lunanx::luna::Game&)game
           ended:(std::function<void(const std::string&)>)ended;
- (BOOL)imageReady:(const std::string&)address;
- (UIImage*)image:(NSString*)address size:(CGSize)size radius:(CGFloat)radius fit:(BOOL)fit;
- (void)drew:(double)milliseconds;
@property(nonatomic, readonly) LunaSceneView* sceneView;
@end

namespace
{
class Host final : public lunanx::ui::SceneHost
{
  public:
    explicit Host(LunaSceneController* controller) : controller_(controller) {}

    void Post(std::function<void()> task) override
    {
        dispatch_async(dispatch_get_main_queue(), ^{
            try { task(); }
            catch (const std::exception& error) { NSLog(@"LunaONE: %s", error.what()); }
        });
    }
    void Redraw() override { [controller_.sceneView setNeedsDisplay]; }
    float TextWidth(const std::string& text, float size, Font font) override
    {
        return static_cast<float>(Measure(text, size, font, -1, false).width);
    }
    float TextHeight(const std::string& text, float size, Font font, float width) override
    {
        return static_cast<float>(Measure(text, size, font, width, true).height);
    }
    bool ImageReady(const std::string& address) override { return [controller_ imageReady:address]; }
    void Play(const lunanx::luna::LunaClient&, const lunanx::luna::Game&) override
    {
        throw std::logic_error("PlayGame opens the game on iOS");
    }
    void PlayGame(const lunanx::luna::LunaClient& client, const lunanx::luna::Game& game,
                  std::function<void(const std::string&)> ended) override
    {
        [controller_ playGame:client game:game ended:std::move(ended)];
    }
    bool Fullscreen() override { return true; }
    void SetFullscreen(bool) override {}
    void OpenUrl(const std::string& address) override
    {
        if (NSURL* url = [NSURL URLWithString:Text(address)])
            [UIApplication.sharedApplication openURL:url options:@{} completionHandler:nil];
    }
    // « Quitter LunaONE » in the settings: the settings are already saved,
    // so end once the tap has been handled.
    void Quit() override
    {
        dispatch_async(dispatch_get_main_queue(), ^{ std::exit(0); });
    }
    // The region set on the device chooses the account's country at first.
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
    bool TouchScreen() override { return true; }
    // A keyboard plays in the game; a mouse does not.
    bool MouseInGame() override { return false; }
    // The deblocking filter as a GPU pass after the hardware decoder.
    bool DeblockingChoice() override { return true; }
    // The iPhone's text 20 % larger; an iPad's screen is large enough.
    float InterfaceScale() override
    {
        return UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPhone ? 1.2f : 1.f;
    }

  private:
    __weak LunaSceneController* controller_;
    lunaone::apple::NetworkStatus network_;
};
} // namespace

@implementation LunaSceneView
{
    // The space behind the screens, at the view's size.
    UIImage* _space;
}

- (instancetype)initWithFrame:(CGRect)frame
{
    if ((self = [super initWithFrame:frame]))
    {
        self.opaque = YES;
        self.backgroundColor = UIColor.blackColor;
        self.contentMode = UIViewContentModeRedraw;
        self.multipleTouchEnabled = NO;
    }
    return self;
}

- (void)safeAreaInsetsDidChange
{
    [super safeAreaInsetsDidChange];
    [self setNeedsDisplay];
}

// What the scene keeps clear of: the notch on the sides in landscape; held
// upright, the camera at the top and the home bar at the bottom too.
- (UIEdgeInsets)sceneInsets
{
    UIEdgeInsets insets = self.safeAreaInsets;
    if (self.bounds.size.height <= self.bounds.size.width * 1.15) insets.top = insets.bottom = 0;
    return insets;
}

// The starfield behind every screen: violet-black and ninety small white
// stars, still, so that it costs nothing once made.
- (UIImage*)spaceOfSize:(CGSize)size
{
    if (_space && CGSizeEqualToSize(_space.size, size)) return _space;
    UIGraphicsImageRendererFormat* format = [UIGraphicsImageRendererFormat preferredFormat];
    format.opaque = YES;
    auto renderer = [[UIGraphicsImageRenderer alloc] initWithSize:size format:format];
    _space = [renderer imageWithActions:^(UIGraphicsImageRendererContext*) {
        const CGFloat w = size.width, h = size.height;
        [Colour(0xff0b0716) setFill];
        UIRectFill(CGRectMake(0, 0, w, h));
        std::uint32_t seed = 0x1A5EC;
        const auto next = [&seed] {
            seed = seed * 1664525u + 1013904223u;
            return static_cast<CGFloat>(seed >> 8) / 16777216.0;
        };
        for (int i = 0; i < 90; ++i)
        {
            const CGFloat x = next() * w, y = next() * h;
            const CGFloat radius = (.7 + next() * 1.5) * .5 * (i % 6 == 0 ? 1.6 : 1);
            const CGFloat alpha = (.35 + .65 * next()) * (i % 7 == 0 ? 220 : 150) / 255;
            [[UIColor colorWithRed:(i % 5 == 0 ? 225 : 245) / 255.0 green:(i % 5 == 0 ? 215 : 240) / 255.0 blue:1
                              alpha:alpha] setFill];
            [[UIBezierPath bezierPathWithOvalInRect:CGRectMake(x - radius, y - radius, 2 * radius, 2 * radius)] fill];
        }
    }];
    return _space;
}

- (void)drawRect:(CGRect)rect
{
    if (!_scene) return;
    auto context = UIGraphicsGetCurrentContext();
    const auto size = self.bounds.size;
    const auto started = std::chrono::steady_clock::now();
    const auto insets = [self sceneInsets];
    const auto paints = _scene->Draw(static_cast<float>(size.width - insets.left - insets.right),
                                     static_cast<float>(size.height - insets.top - insets.bottom));
    LunaSceneController* controller = _controller;
    // The scene fills the safe area, clear of an iPhone's notch; what spans
    // its whole width (backgrounds, artwork, the dimming under a panel) still
    // reaches the edges of the screen, and upright what touches its top or
    // bottom reaches them too.
    const CGFloat left = insets.left, right = insets.right, top = insets.top, bottom = insets.bottom;
    const CGFloat sceneWidth = size.width - left - right, sceneHeight = size.height - top - bottom;
    CGContextTranslateCTM(context, left, top);
    for (const auto& paint : paints)
    {
        CGRect box = CGRectMake(paint.box.x, paint.box.y, paint.box.w, paint.box.h);
        if (box.origin.x <= 0.5 && box.size.width >= sceneWidth - 1)
        {
            box.origin.x -= left;
            box.size.width += left + right;
            if (box.origin.y <= 0.5)
            {
                box.origin.y -= top;
                box.size.height += top;
            }
            if (box.origin.y + box.size.height >= sceneHeight - 0.5) box.size.height += bottom;
        }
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
                auto path = Rounded(CGRectInset(box, inset, inset), std::max<CGFloat>(0, paint.radius - inset));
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
                                              : FontOf(paint.size, paint.font).lineHeight;
            const CGFloat top = paint.middle ? box.origin.y + (box.size.height - height) / 2 : box.origin.y;
            CGContextSaveGState(context);
            CGContextClipToRect(context, CGRectInset(box, -2, -2));
            [Text(paint.text) drawWithRect:CGRectMake(box.origin.x, top, box.size.width, paint.wrap ? height + 2 : height)
                                   options:NSStringDrawingUsesLineFragmentOrigin | NSStringDrawingTruncatesLastVisibleLine
                                attributes:attributes context:nil];
            CGContextRestoreGState(context);
            break;
        }
        case Paint::Kind::Image:
        {
            // Already at the size drawn and rounded: copied, not resampled.
            UIImage* image = [controller imageReady:paint.text]
                ? [controller image:Text(paint.text) size:box.size radius:paint.radius fit:paint.fit] : nil;
            if (!image) break;
            const CGFloat pixel = self.window.screen.scale ?: UIScreen.mainScreen.scale;
            const CGPoint at = CGPointMake(std::round((box.origin.x + left) * pixel) / pixel - left,
                                           std::round((box.origin.y + top) * pixel) / pixel - top);
            [image drawAtPoint:at blendMode:kCGBlendModeNormal alpha:paint.opacity];
            break;
        }
        case Paint::Kind::Space:
        {
            // Made once for this size, then copied: only its part inside the box shows.
            UIImage* backdrop = [self spaceOfSize:size];
            CGContextSaveGState(context);
            CGContextClipToRect(context, box);
            [backdrop drawAtPoint:CGPointMake(-left, -top)];
            CGContextRestoreGState(context);
            break;
        }
        case Paint::Kind::Path:
        {
            if (paint.points.size() < 2) break;
            auto path = [UIBezierPath bezierPath];
            for (std::size_t i = 0; i < paint.points.size(); ++i)
            {
                const CGPoint point = CGPointMake(paint.points[i].x, paint.points[i].y);
                if (i) [path addLineToPoint:point];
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
                path.lineCapStyle = kCGLineCapRound;
                path.lineJoinStyle = kCGLineJoinRound;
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
                auto path = [UIBezierPath bezierPath];
                path.lineWidth = 1.85 * unit;
                path.lineCapStyle = kCGLineCapRound;
                path.lineJoinStyle = kCGLineJoinRound;
                for (std::size_t i = 0; i < stroke.size(); ++i)
                {
                    const CGPoint point = CGPointMake(left + stroke[i].x * unit, top + stroke[i].y * unit);
                    if (i) [path addLineToPoint:point];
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
            auto space = CGColorSpaceCreateDeviceRGB();
            auto gradient = CGGradientCreateWithColors(space, (__bridge CFArrayRef)colours, locations);
            CGContextSaveGState(context);
            CGContextClipToRect(context, box);
            CGContextDrawLinearGradient(context, gradient, CGPointMake(0, CGRectGetMinY(box)),
                                        CGPointMake(0, CGRectGetMaxY(box)), 0);
            CGContextRestoreGState(context);
            CGGradientRelease(gradient);
            CGColorSpaceRelease(space);
            break;
        }
        case Paint::Kind::Backdrop:
        {
            // The sign-in screen: the logo's violet deepening to night blue, with two glows.
            auto space = CGColorSpaceCreateDeviceRGB();
            const CGFloat locations[] = {0, .55, 1};
            NSArray* colours = @[(__bridge id)Colour(0xff3a1f9a).CGColor, (__bridge id)Colour(0xff1b1150).CGColor,
                                 (__bridge id)Colour(0xff0c0820).CGColor];
            auto gradient = CGGradientCreateWithColors(space, (__bridge CFArrayRef)colours, locations);
            CGContextSaveGState(context);
            CGContextClipToRect(context, box);
            CGContextDrawLinearGradient(context, gradient, box.origin, CGPointMake(CGRectGetMaxX(box), CGRectGetMaxY(box)), 0);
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
    [controller drew:std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count()];
}
@end

@implementation LunaSceneController
{
    NSString* _storageError;
    std::unique_ptr<Host> _host;
    std::unique_ptr<lunanx::ui::LibraryScene> _scene;
    LunaSceneView* _view;
    CADisplayLink* _ticker;
    // Pictures decoded, those at the size drawn, those on their way and
    // those that failed. The caches give memory back on their own: a wall
    // of hundreds of covers keeps only what was seen lately.
    NSCache<NSString*, UIImage*>* _images;
    NSCache<NSString*, UIImage*>* _sized;
    NSMutableSet<NSString*>* _pending;
    NSMutableSet<NSString*>* _failed;
    NSOperationQueue* _artworkQueue;
    // How long frames take to draw, written to the journal now and then.
    int _frames;
    double _frameTotal, _frameLongest;
    int _frameSlow;
    CGPoint _lastPan;
    CGFloat _panRows;
    BOOL _playing;
    std::chrono::steady_clock::time_point _nextClock;
}

- (instancetype)initWithStorageError:(NSString*)error
{
    if ((self = [super initWithNibName:nil bundle:nil]))
    {
        _storageError = [error copy];
        _images = [NSCache new];
        _images.totalCostLimit = 96 << 20;
        _sized = [NSCache new];
        _sized.totalCostLimit = 64 << 20;
        _pending = [NSMutableSet set];
        _failed = [NSMutableSet set];
        // Four pictures at once, off the interface thread.
        _artworkQueue = [NSOperationQueue new];
        _artworkQueue.maxConcurrentOperationCount = 4;
        _artworkQueue.qualityOfService = NSQualityOfServiceUserInitiated;
    }
    return self;
}

- (void)dealloc
{
    [_ticker invalidate];
    _scene.reset();
}

- (LunaSceneView*)sceneView { return _view; }

- (void)loadView
{
    _view = [[LunaSceneView alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.view = _view;
}

- (void)viewDidLoad
{
    [super viewDidLoad];
    _host = std::make_unique<Host>(self);
    _scene = std::make_unique<lunanx::ui::LibraryScene>(*_host);
    _view.scene = _scene.get();
    _view.controller = self;

    auto tap = [[UITapGestureRecognizer alloc] initWithTarget:self action:@selector(tapped:)];
    [_view addGestureRecognizer:tap];
    auto pan = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(panned:)];
    pan.maximumNumberOfTouches = 1;
    [_view addGestureRecognizer:pan];

    _ticker = [CADisplayLink displayLinkWithTarget:self selector:@selector(tick)];
    _ticker.preferredFrameRateRange = CAFrameRateRangeMake(30, 60, 60);
    [_ticker addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];

    // Development aid: LUNAONE_SNAPSHOT_DEMO=1 shows a few public covers
    // without an account, to check the layout in the simulator.
    if (NSProcessInfo.processInfo.environment[@"LUNAONE_SNAPSHOT_DEMO"])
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
    // LUNAONE_SNAPSHOT_KEYS=menu,down,enter…: moves made before the first frame.
    if (NSString* keys = NSProcessInfo.processInfo.environment[@"LUNAONE_SNAPSHOT_KEYS"])
    {
        using lunanx::ui::Move;
        const std::map<std::string, Move> names {{"up", Move::Up}, {"down", Move::Down}, {"left", Move::Left},
            {"right", Move::Right}, {"enter", Move::Activate}, {"back", Move::Back}, {"menu", Move::Menu},
            {"search", Move::Search}};
        for (NSString* key in [keys componentsSeparatedByString:@","])
            if (const auto found = names.find(key.UTF8String ?: ""); found != names.end())
                _scene->Navigate(found->second, lunanx::ui::InputDevice::Gamepad);
    }
}

- (void)viewDidAppear:(BOOL)animated
{
    [super viewDidAppear:animated];
    if (!_storageError) return;
    auto alert = [UIAlertController alertControllerWithTitle:Text(lunanx::Tr("Stockage indisponible"))
                                                     message:_storageError preferredStyle:UIAlertControllerStyleAlert];
    [alert addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
    _storageError = nil;
    [self presentViewController:alert animated:YES completion:nil];
}

- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }

// The library turns with the device: upright too (games stay on their side).
- (UIInterfaceOrientationMask)supportedInterfaceOrientations
{
    return UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPhone ? UIInterfaceOrientationMaskAllButUpsideDown
                                                                                  : UIInterfaceOrientationMaskAll;
}

- (void)viewWillTransitionToSize:(CGSize)size withTransitionCoordinator:(id<UIViewControllerTransitionCoordinator>)coordinator
{
    [super viewWillTransitionToSize:size withTransitionCoordinator:coordinator];
    [coordinator animateAlongsideTransition:nil completion:^(id<UIViewControllerTransitionCoordinatorContext>) {
        [self->_view setNeedsDisplay];
    }];
}

- (void)tapped:(UITapGestureRecognizer*)tap
{
    if (_playing || tap.state != UIGestureRecognizerStateEnded) return;
    const auto point = [tap locationInView:_view];
    const auto insets = [_view sceneInsets];
    _scene->Click(static_cast<float>(point.x - insets.left), static_cast<float>(point.y - insets.top), 1);
}

// The wall of covers follows the finger up and down and, let go, carries
// on; lists and settings move a row for each step.
- (void)panned:(UIPanGestureRecognizer*)pan
{
    if (_playing) return;
    const auto translation = [pan translationInView:_view];
    const bool lists = _scene->PanelOpen() || _scene->SettingsOpen();
    if (pan.state == UIGestureRecognizerStateBegan)
    {
        _lastPan = CGPointZero;
        _panRows = 0;
        // A finger put down stops a wall still moving.
        if (!lists) _scene->Wheel(0, 0);
    }
    if (pan.state != UIGestureRecognizerStateChanged && pan.state != UIGestureRecognizerStateEnded) return;
    const CGFloat dy = translation.y - _lastPan.y;
    _lastPan = translation;
    if (lists)
    {
        constexpr CGFloat step = 36;
        _panRows += dy;
        while (std::abs(_panRows) >= step)
        {
            const CGFloat direction = _panRows > 0 ? 1 : -1;
            _scene->Wheel(0, static_cast<float>(direction * 40));
            _panRows -= direction * step;
        }
        return;
    }
    if (std::abs(dy) > 0) _scene->Wheel(0, static_cast<float>(dy));
    if (pan.state == UIGestureRecognizerStateEnded)
        _scene->Fling(0, static_cast<float>([pan velocityInView:_view].y));
}

// A hardware keyboard: arrows, Enter, Esc, Delete and typed text.
- (void)pressesBegan:(NSSet<UIPress*>*)presses withEvent:(UIPressesEvent*)event
{
    using lunanx::ui::InputDevice;
    using lunanx::ui::Move;
    bool handled = false;
    for (UIPress* press in presses)
    {
        UIKey* key = press.key;
        if (!key || _playing) continue;
        handled = true;
        switch (key.keyCode)
        {
        case UIKeyboardHIDUsageKeyboardLeftArrow: _scene->Navigate(Move::Left, InputDevice::Keyboard); break;
        case UIKeyboardHIDUsageKeyboardRightArrow: _scene->Navigate(Move::Right, InputDevice::Keyboard); break;
        case UIKeyboardHIDUsageKeyboardUpArrow: _scene->Navigate(Move::Up, InputDevice::Keyboard); break;
        case UIKeyboardHIDUsageKeyboardDownArrow: _scene->Navigate(Move::Down, InputDevice::Keyboard); break;
        case UIKeyboardHIDUsageKeyboardReturnOrEnter:
        case UIKeyboardHIDUsageKeypadEnter: _scene->Navigate(Move::Activate, InputDevice::Keyboard); break;
        case UIKeyboardHIDUsageKeyboardEscape: _scene->Escape(); break;
        case UIKeyboardHIDUsageKeyboardDeleteOrBackspace: _scene->Backspace(); break;
        default:
            if (_scene->Typing() && key.characters.length && !(key.modifierFlags & UIKeyModifierCommand))
                _scene->TypeText(key.characters.UTF8String ?: "");
            else if (key.keyCode == UIKeyboardHIDUsageKeyboardSpacebar)
                _scene->Navigate(Move::Activate, InputDevice::Keyboard);
            else
                handled = false;
        }
    }
    if (!handled) [super pressesBegan:presses withEvent:event];
}

- (BOOL)canBecomeFirstResponder { return YES; }

// The controller drives the library while it is in front; the clock and the
// animations redraw it.
- (void)tick
{
    if (_playing || !_scene) return;
    GCController* controller = lunaone::apple::ActiveGamepad();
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
        [_view setNeedsDisplay];
    }
}

- (void)playGame:(const lunanx::luna::LunaClient&)client game:(const lunanx::luna::Game&)game
           ended:(std::function<void(const std::string&)>)ended
{
    // The scene keeps its client until `ended` has run.
    std::shared_ptr<const lunanx::luna::LunaClient> borrowed(&client, [](const lunanx::luna::LunaClient*) {});
    auto player = [[LunaPlayerController alloc] initWithClient:borrowed game:game];
    player.modalPresentationStyle = UIModalPresentationFullScreen;
    __weak LunaSceneController* weakSelf = self;
    auto finished = std::make_shared<std::function<void(const std::string&)>>(std::move(ended));
    player.onClose = ^{
        LunaSceneController* strongSelf = weakSelf;
        if (!strongSelf) return;
        strongSelf->_playing = NO;
        strongSelf->_artworkQueue.suspended = NO;
        strongSelf->_ticker.paused = NO;
        [strongSelf becomeFirstResponder];
        (*finished)(std::string());
        [strongSelf->_view setNeedsDisplay];
    };
    _playing = YES;
    // While a game plays, no cover is fetched or decoded and the library
    // draws nothing: the stream has the device to itself.
    _artworkQueue.suspended = YES;
    _ticker.paused = YES;
    [self presentViewController:player animated:YES completion:nil];
}

- (BOOL)imageReady:(const std::string&)address
{
    NSString* key = Text(address);
    if ([_images objectForKey:key]) return YES;
    if (address == "lunaone:logo" || address == "lunaone:mark")
    {
        // The app's icon, or the white logo alone (loading, sign-in).
        UIImage* logo = [UIImage imageNamed:address == "lunaone:mark" ? @"LunaONEMark" : @"LunaONE"];
        if (logo) [_images setObject:logo forKey:key];
        return logo != nil;
    }
    if ([_pending containsObject:key] || [_failed containsObject:key]) return NO;
    NSURL* url = Allowed(address) ? [NSURL URLWithString:key] : nil;
    if (!url)
    {
        [_failed addObject:key];
        return NO;
    }
    [_pending addObject:key];
    __weak LunaSceneController* weakSelf = self;
    const std::string source = address;
    [_artworkQueue addOperationWithBlock:^{
        // From the disk cache, or downloaded and kept there; decoded here, off
        // the interface thread, so that scrolling stays smooth.
        const std::string bytes = lunanx::ui::ImageBytes(source);
        NSData* data = bytes.empty() ? nil : [NSData dataWithBytes:bytes.data() length:bytes.size()];
        UIImage* image = data ? [UIImage imageWithData:data] : nil;
        if (data && !image) lunanx::ui::ForgetImage(source);
        UIImage* ready = image.imageByPreparingForDisplay ?: image;
        dispatch_async(dispatch_get_main_queue(), ^{
            LunaSceneController* strongSelf = weakSelf;
            if (!strongSelf) return;
            [strongSelf->_pending removeObject:key];
            if (ready)
            {
                const CGSize pixels = CGSizeMake(ready.size.width * ready.scale, ready.size.height * ready.scale);
                [strongSelf->_images setObject:ready forKey:key cost:static_cast<NSUInteger>(pixels.width * pixels.height * 4)];
            }
            else
                [strongSelf->_failed addObject:key];
            [strongSelf->_view setNeedsDisplay];
        });
    }];
    return NO;
}

// A picture at the size it is drawn, its corners cut, made once: the wall
// then copies pixels instead of resampling every cover on every frame.
- (UIImage*)image:(NSString*)address size:(CGSize)size radius:(CGFloat)radius fit:(BOOL)fit
{
    UIImage* image = [_images objectForKey:address];
    const CGSize box = CGSizeMake(std::round(size.width), std::round(size.height));
    if (!image || box.width < 1 || box.height < 1 || image.size.width <= 0 || image.size.height <= 0) return nil;
    NSString* key = [NSString stringWithFormat:@"%@|%.0f|%.0f|%.1f|%d", address, box.width, box.height, radius, fit];
    if (UIImage* ready = [_sized objectForKey:key]) return ready;
    UIGraphicsImageRendererFormat* format = [UIGraphicsImageRendererFormat preferredFormat];
    format.opaque = NO;
    auto renderer = [[UIGraphicsImageRenderer alloc] initWithSize:box format:format];
    UIImage* ready = [renderer imageWithActions:^(UIGraphicsImageRendererContext* drawing) {
        const CGFloat iw = image.size.width, ih = image.size.height;
        const CGFloat scale = fit ? std::min(box.width / iw, box.height / ih) : std::max(box.width / iw, box.height / ih);
        const CGRect drawn = CGRectMake((box.width - iw * scale) / 2, (box.height - ih * scale) / 2, iw * scale, ih * scale);
        CGContextSetInterpolationQuality(drawing.CGContext, kCGInterpolationHigh);
        [Rounded(CGRectMake(0, 0, box.width, box.height), radius) addClip];
        [image drawInRect:drawn];
    }];
    const CGFloat pixel = format.scale;
    [_sized setObject:ready forKey:key cost:static_cast<NSUInteger>(box.width * box.height * pixel * pixel * 4)];
    return ready;
}

- (void)drew:(double)milliseconds
{
    ++_frames;
    _frameTotal += milliseconds;
    _frameLongest = std::max(_frameLongest, milliseconds);
    if (milliseconds > 16.7) ++_frameSlow;
    if (_frames < 600) return;
    char detail[128];
    std::snprintf(detail, sizeof(detail), "frames=%d;average_ms=%.1f;longest_ms=%.1f;over_16ms=%d", _frames,
                  _frameTotal / _frames, _frameLongest, _frameSlow);
    lunanx::LogRuntimeEvent("ui", "library_frames", detail);
    _frames = _frameSlow = 0;
    _frameTotal = _frameLongest = 0;
}

@end
