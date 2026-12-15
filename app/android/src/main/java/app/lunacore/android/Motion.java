// SPDX-License-Identifier: GPL-3.0-only
package app.lunacore.android;

import android.animation.TimeInterpolator;
import android.animation.ValueAnimator;
import android.view.View;
import android.view.animation.DecelerateInterpolator;

/**
 * The dashboard's motion vocabulary. Values are interpolated from wherever a
 * view currently is, so a second tap redirects the animation instead of
 * restarting it; durations and staggers collapse to zero when the system asks
 * for reduced motion.
 */
final class Motion {
    static final long TAP = 90;
    static final long FAST = 180;
    static final long MOVE = 280;
    static final long SPRING = 420;
    private static final long STAGGER = 24;
    private static final int STAGGER_LIMIT = 12;
    private static final TimeInterpolator DECELERATE = new DecelerateInterpolator(1.6f);
    private static final TimeInterpolator BOUNCE = new SpringInterpolator();

    private Motion() {}

    static boolean enabled() {
        return ValueAnimator.areAnimatorsEnabled();
    }

    static TimeInterpolator spring() { return BOUNCE; }

    static TimeInterpolator decelerate() { return DECELERATE; }

    static long stagger(int index) {
        return Math.min(index, STAGGER_LIMIT) * STAGGER;
    }

    /** A quick squash and release for pill buttons and controller hints. */
    static void tap(View view) {
        if (!enabled()) return;
        view.animate().cancel();
        view.animate().scaleX(.9f).scaleY(.9f).setDuration(TAP).start();
        view.postDelayed(() -> {
            if (!view.isAttachedToWindow()) return;
            view.animate().scaleX(1f).scaleY(1f).setDuration(MOVE).setInterpolator(BOUNCE).start();
        }, TAP);
    }

    /** Fade and lift a poster into the wall. */
    static void enter(View view, int index, float risePx) {
        if (!enabled()) return;
        view.animate().cancel();
        view.setAlpha(0f);
        view.setTranslationY(risePx);
        view.animate().alpha(1f).translationY(0f).setStartDelay(stagger(index))
            .setDuration(SPRING).setInterpolator(BOUNCE).start();
    }

    /** Crossfade the selected game line when the highlighted game changes. */
    static void swap(View view, float risePx) {
        if (!enabled()) {
            view.setAlpha(1f);
            view.setTranslationY(0f);
            return;
        }
        view.animate().cancel();
        view.setAlpha(0f);
        view.setTranslationY(risePx);
        view.animate().alpha(1f).translationY(0f).setDuration(MOVE).setInterpolator(DECELERATE).start();
    }

    /** Fill a placeholder with a short sheen while its cover is loading. */
    static void sheen(View view) {
        if (!enabled()) return;
        view.setAlpha(.55f);
        view.animate().alpha(1f).setDuration(700).setInterpolator(DECELERATE).start();
    }

    static void scale(View view, float target) {
        if (!enabled()) {
            view.setScaleX(target);
            view.setScaleY(target);
            return;
        }
        if (view.getScaleX() == target && view.getScaleY() == target) return;
        view.animate().cancel();
        view.animate().scaleX(target).scaleY(target).setDuration(SPRING).setInterpolator(BOUNCE).start();
    }

    static void pulse(View view) {
        if (!enabled()) return;
        view.animate().cancel();
        view.setScaleX(.97f);
        view.setScaleY(.97f);
        view.animate().scaleX(1f).scaleY(1f).setDuration(MOVE).setInterpolator(BOUNCE).start();
    }

    static void alpha(View view, float target) {
        if (!enabled()) {
            view.setAlpha(target);
            return;
        }
        if (view.getAlpha() == target) return;
        view.animate().cancel();
        view.animate().alpha(target).setDuration(FAST).start();
    }

    /**
     * A lightly under-damped spring. It overshoots by a few percent, which
     * gives focus changes their weight without the rubbery feel of a bouncy
     * easing curve.
     */
    private static final class SpringInterpolator implements TimeInterpolator {
        private static final float ZETA = .62f;
        private static final float OMEGA = 10.5f;
        private static final float DAMPED = OMEGA * (float) Math.sqrt(1 - ZETA * ZETA);

        @Override public float getInterpolation(float time) {
            if (time <= 0f) return 0f;
            if (time >= 1f) return 1f;
            float decay = (float) Math.exp(-ZETA * OMEGA * time);
            return 1f - decay * (float) (Math.cos(DAMPED * time) + (ZETA * OMEGA / DAMPED) * Math.sin(DAMPED * time));
        }
    }
}
