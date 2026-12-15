# Dashboard motion

The Android dashboard borrows its motion language from the libraries the
design was studied against, but runs it natively so the launcher stays light on
televisions and phones. The rule is that motion only explains a change: a
category moved, a poster took focus, a new game line arrived, or the wall
scrolled.

## Tokens

| Token | Duration | Use |
| --- | --- | --- |
| `Motion.TAP` | 90 ms | Squash before a button action |
| `Motion.FAST` | 180 ms | Glow, banner and colour changes |
| `Motion.MOVE` | 280 ms | Tab slide, detail crossfade, button release |
| `Motion.SPRING` | 420 ms | Poster and focus springs |
| `Motion.stagger()` | 24 ms per item, capped at 12 | First visible wall |

The spring is a lightly under-damped spring (`ζ 0.62`, `ω 10.5`). It reads as
weight without the rubbery overshoot of a bounce curve. All helpers start from
the view's current value, so a second focus or tab tap redirects in mid-flight
instead of restarting.

## Where each reference landed

- **Motion** (`motiondivision/motion`): spring transitions, layout movement and
  interruption. The tab indicator and poster focus scale use the shared spring;
  the indicator keeps its current x when a new tab is selected.
- **anime.js** (`juliangarnier`): timelines and stagger. The first two rows of
  posters enter with a 24 ms stagger, capped so a television does not wait a
  second for the wall.
- **Manim**: staged reveals. Only the first viewport animates; off-screen covers
  are already there when the wall is scrolled, so navigation never feels gated
  by choreography.
- **Motion Canvas**: signal-driven scenes. Scroll position feeds the nebula and
  orbit parallax through `SpaceTheme.Backdrop.setParallax()`, giving the wall
  depth without moving any touch target.
- **Konva**: separate layers and a stable hit graph. Each tile keeps placeholder,
  artwork, border and glow as independent layers; only artwork and glow move, so
  the focus ring never shifts the tap area.
- **Two.js**: a vector scene. The nebula, orbit rings and starfield stay vector
  drawn and animate at 8 fps in the background.
- **gifenc**: palette GIFs are used for reviewing motion in pull requests and
  messages; the app itself ships no animated image assets.
- **Ola**: interruptible interpolation. `Motion.scale`, `Motion.alpha` and the
  tab indicator all animate from the current value, with no requirement to tick
  or reset before the next input.

## Reduced motion

`Motion.enabled()` follows `ValueAnimator.areAnimatorsEnabled()`. When animators
are off, springs, staggers, taps and parallax become immediate assignments; the
starfield stops repainting. Placeholder, focus and navigation states remain
correct.

## Files

- `app/android/src/main/java/app/lunacore/android/Motion.java` — tokens and
  spring helpers.
- `LibraryScreen.java` — tab indicator, entrance, focus, detail swap and
  scroll-linked parallax.
- `SpaceTheme.java` — the animated backdrop and its parallax offset.
