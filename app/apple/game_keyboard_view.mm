// SPDX-License-Identifier: GPL-3.0-only
#include "game_keyboard_view.hpp"

#include "core_graphics_canvas.hpp"

#include <string>

@implementation LunaGameKeyboardView
{
    std::optional<lunanx::ui::GameKeyboardView> _keyboard;
}

// Whether a point lies on the keyboard, at its size and place.
- (BOOL)onKeyboard:(CGPoint)point
{
    if (!_keyboard || !self.touch) return NO;
    const auto size = self.bounds.size;
    const auto layout = lunanx::ui::LayoutGameKeyboard(_keyboard->rows, size.width, size.height, 76, _keyboard->scale,
                                                       _keyboard->place);
    return point.x >= layout.left && point.x <= layout.left + layout.width && point.y >= layout.top &&
           point.y <= layout.top + layout.height;
}

#if TARGET_OS_OSX
- (BOOL)isFlipped
{
    return YES;
}

// The player's event monitor gives clicks to the keyboard (TouchKeyboard):
// the view itself lets every click through, unless it takes them (the library).
- (NSView*)hitTest:(NSPoint)point
{
    if (!self.takesClicks || self.hidden) return nil;
    return [self onKeyboard:[self convertPoint:point fromView:self.superview]] ? self : nil;
}

- (void)click:(NSEvent*)event phase:(int)phase
{
    if (!self.touch) return;
    const NSPoint point = [self convertPoint:event.locationInWindow fromView:nil];
    self.touch(phase, 0, point.x, point.y, self.bounds.size.width, self.bounds.size.height);
}

- (void)mouseDown:(NSEvent*)event
{
    [self click:event phase:0];
}

- (void)mouseDragged:(NSEvent*)event
{
    [self click:event phase:1];
}

- (void)mouseUp:(NSEvent*)event
{
    [self click:event phase:2];
}
#else
- (instancetype)initWithFrame:(CGRect)frame
{
    if ((self = [super initWithFrame:frame]))
    {
        self.opaque = NO;
        self.backgroundColor = UIColor.clearColor;
        self.contentMode = UIViewContentModeRedraw;
        self.multipleTouchEnabled = YES;
    }
    return self;
}

// Only the keyboard itself takes touches; the on-screen controller beside it
// keeps its own.
- (BOOL)pointInside:(CGPoint)point withEvent:(UIEvent*)event
{
    return [self onKeyboard:point];
}

static std::uint64_t FingerOf(UITouch* touch)
{
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>((__bridge void*)touch));
}

- (void)touches:(NSSet<UITouch*>*)touches phase:(int)phase
{
    if (!self.touch) return;
    for (UITouch* touch in touches)
    {
        const CGPoint point = [touch locationInView:self];
        self.touch(phase, FingerOf(touch), point.x, point.y, self.bounds.size.width, self.bounds.size.height);
    }
}

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    [self touches:touches phase:0];
}

- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    [self touches:touches phase:1];
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    [self touches:touches phase:2];
}

- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event
{
    [self touches:touches phase:3];
}
#endif

- (void)showKeyboard:(const std::optional<lunanx::ui::GameKeyboardView>&)keyboard
{
    _keyboard = keyboard;
    self.hidden = !_keyboard;
#if TARGET_OS_OSX
    self.needsDisplay = YES;
#else
    [self setNeedsDisplay];
#endif
}

- (void)drawRect:(CGRect)dirty
{
    if (!_keyboard) return;
#if TARGET_OS_OSX
    CGContextRef context = NSGraphicsContext.currentContext.CGContext;
#else
    CGContextRef context = UIGraphicsGetCurrentContext();
#endif
    if (!context) return;
    lunaone::apple::CoreGraphicsCanvas canvas(context);
    lunanx::ui::PaintGameKeyboard(canvas, *_keyboard, self.bounds.size.width, self.bounds.size.height);
}
@end
