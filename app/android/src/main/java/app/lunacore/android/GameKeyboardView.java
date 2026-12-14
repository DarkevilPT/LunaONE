// SPDX-License-Identifier: GPL-3.0-only
package app.lunacore.android;

import android.content.Context;
import android.graphics.Canvas;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.View;

import java.util.function.IntSupplier;

// The on-screen keyboard over the game picture, opened and closed with
// View + Menu: drawn natively (ui/game_keyboard.hpp) and replayed here.
// A finger or a click on a key types it, − and + change its size and its
// opacity, and held 3 s beside the keys it moves the keyboard. Elsewhere,
// touches go on to the on-screen controller below.
final class GameKeyboardView extends View {
    private static native long nativeRevision();
    private static native boolean nativePaint(float width, float height, float maxUnit, int vendor);
    private static native int[] nativeItems();
    private static native String[] nativeTexts();
    private static native boolean nativeTouch(int phase, long finger, float x, float y, float width, float height,
                                              float maxUnit);

    private final IntSupplier vendor;
    private final CanvasReplay replay = new CanvasReplay();
    private long revision = -1;
    private int[] items = new int[0];
    private String[] texts = new String[0];
    private boolean shown;
    // Checks once a frame whether the keyboard changed (and lets a finger
    // held on it pick it up).
    private final Runnable poll = new Runnable() {
        @Override public void run() {
            refresh();
            postOnAnimation(this);
        }
    };

    // The USB vendor id of the controller in hand names its buttons in the hint.
    GameKeyboardView(Context context, IntSupplier vendor) {
        super(context);
        this.vendor = vendor;
        setHapticFeedbackEnabled(true);
    }

    // Keys as large as on other devices: 76 dp at most.
    private float maxUnit() {
        return 76 * getResources().getDisplayMetrics().density;
    }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        postOnAnimation(poll);
    }

    @Override protected void onDetachedFromWindow() {
        removeCallbacks(poll);
        super.onDetachedFromWindow();
    }

    @Override protected void onSizeChanged(int width, int height, int oldWidth, int oldHeight) {
        revision = -1;
    }

    private void refresh() {
        if (getWidth() == 0 || getHeight() == 0) return;
        long current;
        try {
            current = nativeRevision();
        } catch (RuntimeException unavailable) {
            return;
        }
        if (current == revision) return;
        revision = current;
        shown = nativePaint(getWidth(), getHeight(), maxUnit(), vendor.getAsInt());
        items = shown ? nativeItems() : new int[0];
        texts = shown ? nativeTexts() : new String[0];
        invalidate();
    }

    @Override protected void onDraw(Canvas canvas) {
        replay.draw(canvas, items, texts);
    }

    // Shown over the game: a click of the mouse then types, as a finger does.
    boolean keyboardShown() { return shown; }

    private boolean touch(int phase, MotionEvent event, int index) {
        return nativeTouch(phase, event.getPointerId(index), event.getX(index), event.getY(index), getWidth(),
                           getHeight(), maxUnit());
    }

    @Override public boolean onTouchEvent(MotionEvent event) {
        int action = event.getActionMasked();
        int index = event.getActionIndex();
        switch (action) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN: {
                if (!shown) return action != MotionEvent.ACTION_DOWN;
                boolean on = touch(0, event, index);
                if (on) performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP);
                // A first finger elsewhere goes to the views below.
                return on || action != MotionEvent.ACTION_DOWN;
            }
            case MotionEvent.ACTION_MOVE:
                for (int i = 0; i < event.getPointerCount(); i++) touch(1, event, i);
                return true;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP:
                touch(2, event, index);
                return true;
            case MotionEvent.ACTION_CANCEL:
                for (int i = 0; i < event.getPointerCount(); i++) touch(3, event, i);
                return true;
            default:
                return true;
        }
    }
}
