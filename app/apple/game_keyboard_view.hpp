// SPDX-License-Identifier: GPL-3.0-only
// The on-screen keyboard over a game on the Mac, iPhone and iPad: a
// transparent view drawing ui::PaintGameKeyboard with Core Graphics. A finger
// or a click on a key types it; − and + change its size and opacity; held
// 3 s beside the keys, it moves the keyboard.
#pragma once

#include "ui/game_keyboard.hpp"

#include <TargetConditionals.h>
#include <cstdint>
#include <functional>
#include <optional>

#if TARGET_OS_OSX
#import <AppKit/AppKit.h>
@interface LunaGameKeyboardView : NSView
#else
#import <UIKit/UIKit.h>
@interface LunaGameKeyboardView : UIView
#endif
// Shows the keyboard, or hides the view when there is none.
- (void)showKeyboard:(const std::optional<lunanx::ui::GameKeyboardView>&)keyboard;
// A finger on the keyboard (iPhone, iPad): 0 lands (true when on the
// keyboard), 1 moves, 2 lifts, 3 taken by the system; its place in the view
// and the view's size. Not set, the view lets every touch through. On the
// Mac the player's event monitor gives the clicks to the keyboard.
@property(nonatomic) std::function<bool(int phase, std::uint64_t finger, float x, float y, float width, float height)>
    touch;
#if TARGET_OS_OSX
// The Mac library: the view itself takes the clicks on the keyboard and
// gives them to `touch` (finger 0); elsewhere they go through.
@property(nonatomic) BOOL takesClicks;
#endif
@end
