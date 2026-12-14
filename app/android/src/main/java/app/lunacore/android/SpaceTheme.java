// SPDX-License-Identifier: GPL-3.0-only
package app.lunacore.android;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.RadialGradient;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.TextView;

import java.util.Random;

/**
 * The LunaONE space console: colours, dp-based type and buttons, and the live
 * starfield behind every screen. All the Android screens share these sizes so
 * that a phone, a tablet and a television show the same design at readable
 * proportions.
 */
final class SpaceTheme {
    static final int SPACE = 0xff060a18;
    static final int SPACE_LOW = 0xff04070f;
    static final int INK = 0xff04101f;
    static final int TEXT = 0xfff2f6ff;
    static final int SECONDARY = 0xff9db0d8;
    static final int CYAN = 0xff6fe3ff;
    static final int CYAN_FAINT = 0x3d6fe3ff;
    static final int VIOLET = 0xffa98cff;
    static final int GREEN = 0xff6ef0c8;
    static final int AMBER = 0xffffc98a;
    static final int GLASS = 0xe0141c38;
    static final int GLASS_HIGH = 0xf2101830;
    static final int CARD = 0xff1a2244;
    static final int RING = 0x59a9c8ff;
    static final int SCRIM = 0x99030610;

    private static final float PHONE_DP = 600f;
    private static final float LARGE_DP = 960f;

    private SpaceTheme() {}

    // Screen classes, chosen from the window's shortest side in dp.
    static boolean phone(Context context) {
        return context.getResources().getConfiguration().smallestScreenWidthDp < PHONE_DP;
    }

    static boolean large(Context context) {
        return context.getResources().getConfiguration().smallestScreenWidthDp >= LARGE_DP;
    }

    static int dp(Context context, float value) {
        return Math.round(value * context.getResources().getDisplayMetrics().density);
    }

    static GradientDrawable shape(int color, int radius, int stroke, int strokeColor) {
        return TvUi.shape(color, radius, stroke, strokeColor);
    }

    static TextView label(Context context, String value, float sizeSp, int color, boolean bold) {
        TextView view = new TextView(context);
        view.setText(value);
        view.setTextSize(TypedValue.COMPLEX_UNIT_SP, sizeSp);
        view.setTextColor(color);
        view.setIncludeFontPadding(false);
        view.setSingleLine(true);
        view.setEllipsize(android.text.TextUtils.TruncateAt.END);
        if (bold) view.setTypeface(Typeface.DEFAULT_BOLD);
        return view;
    }

    static TextView label(Context context, String value, float sizeSp, int color, boolean bold, int gravity) {
        TextView view = label(context, value, sizeSp, color, bold);
        view.setGravity(gravity | Gravity.CENTER_VERTICAL);
        return view;
    }

    /**
     * A pill button with a focus ring, used on every screen and by the remote.
     * Primary buttons are ion cyan with dark ink; secondary ones are glass.
     */
    static Button button(Context context, String text, boolean primary, Runnable action) {
        Button view = new Button(context);
        view.setText(text);
        view.setAllCaps(false);
        view.setTypeface(Typeface.DEFAULT_BOLD);
        view.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        view.setTextColor(primary ? INK : TEXT);
        view.setStateListAnimator(null);
        view.setMinWidth(0);
        view.setMinimumWidth(0);
        view.setMinHeight(0);
        view.setMinimumHeight(0);
        view.setPadding(dp(context, 18), dp(context, 6), dp(context, 18), dp(context, 6));
        int radius = dp(context, 26);
        StateListDrawable look = new StateListDrawable();
        look.addState(new int[]{-android.R.attr.state_enabled},
            shape(primary ? 0x334c6570 : 0x33ffffff, radius, dp(context, 1), RING));
        look.addState(new int[]{android.R.attr.state_focused},
            shape(primary ? 0xff7ee8ff : CYAN_FAINT, radius, dp(context, 2), CYAN));
        look.addState(new int[]{android.R.attr.state_pressed},
            shape(primary ? 0xff7ee8ff : CYAN_FAINT, radius, dp(context, 2), CYAN));
        look.addState(new int[]{}, shape(primary ? CYAN : GLASS, radius, primary ? 0 : dp(context, 1), RING));
        view.setBackground(look);
        view.setFocusable(true);
        view.setOnClickListener(clicked -> action.run());
        return view;
    }

    /**
     * The live wallpaper: a nebula, two orbits and a twinkling starfield.
     * Drawn at 8 frames a second, which is enough for a slow drift and costs
     * almost nothing on a phone.
     */
    static final class Backdrop extends View {
        private static final int STARS = 90;
        private final Paint star = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint orbit = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint nebula = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final float[] x = new float[STARS], y = new float[STARS], size = new float[STARS], phase = new float[STARS];
        private final long start = System.currentTimeMillis();
        private boolean running;

        Backdrop(Context context) {
            super(context);
            Random random = new Random(0x1A5EC);
            for (int i = 0; i < STARS; i++) {
                x[i] = random.nextFloat();
                y[i] = random.nextFloat();
                size[i] = .7f + random.nextFloat() * 1.5f;
                phase[i] = random.nextFloat() * 6.283f;
            }
            star.setStyle(Paint.Style.FILL);
            orbit.setStyle(Paint.Style.STROKE);
            orbit.setStrokeWidth(Math.max(1, dp(context, 1)));
            orbit.setColor(0x336fe3ff);
            setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
            setBackgroundColor(SPACE);
        }

        @Override protected void onAttachedToWindow() {
            super.onAttachedToWindow();
            running = true;
            postInvalidateDelayed(80);
        }

        @Override protected void onDetachedFromWindow() {
            running = false;
            super.onDetachedFromWindow();
        }

        @Override protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            float w = getWidth(), h = getHeight();
            if (w < 1 || h < 1) return;
            float t = (System.currentTimeMillis() - start) / 1000f;

            // Soft nebula clouds, breathing slowly.
            float[] cloudX = {.06f, .82f, .35f}, cloudY = {.10f, .18f, .78f};
            int[] cloudColor = {0x2a6f5cff, 0x241e5cff, 0x1c2ec8ff};
            float[] cloudSize = {.85f, .65f, .75f};
            for (int i = 0; i < 3; i++) {
                float radius = Math.min(w, h) * cloudSize[i] * (0.92f + 0.08f * (float) Math.sin(t * .2f + i));
                float cx = cloudX[i] * w, cy = cloudY[i] * h;
                nebula.setShader(new RadialGradient(cx, cy, radius, cloudColor[i], 0x00060a18, Shader.TileMode.CLAMP));
                canvas.drawCircle(cx, cy, radius, nebula);
            }
            nebula.setShader(null);

            // Two orbits around the upper right corner.
            canvas.save();
            canvas.rotate(-18, w * .8f, h * .24f);
            for (int i = 0; i < 2; i++) {
                float radius = Math.min(w, h) * (.24f + i * .13f);
                canvas.drawOval(new RectF(w * .8f - radius, h * .24f - radius * .62f,
                    w * .8f + radius, h * .24f + radius * .62f), orbit);
            }
            canvas.restore();

            // Stars, with a slow drift and a twinkle.
            for (int i = 0; i < STARS; i++) {
                float sx = (x[i] * w + t * (1.6f + (i % 3) * 1.8f)) % (w + 8) - 4;
                float sy = (y[i] * h + t * (.35f + (i % 4) * .4f)) % h;
                float twinkle = .35f + .65f * (.5f + .5f * (float) Math.sin(t * (.8f + (i % 5) * .3f) + phase[i]));
                int alpha = Math.round(twinkle * (i % 7 == 0 ? 220 : 150));
                star.setColor(Color.argb(alpha, (i % 5 == 0 ? 200 : 235), (i % 5 == 0 ? 240 : 240), 255));
                canvas.drawCircle(sx, sy, size[i] * (i % 6 == 0 ? 1.6f : 1f), star);
            }
            if (running) postInvalidateDelayed(110);
        }
    }

    static void fadeIn(View view, long millis) {
        view.setAlpha(0f);
        view.animate().alpha(1f).setDuration(millis).start();
    }

    static View divider(Context context) {
        View line = new View(context);
        line.setBackgroundColor(0x338fd6ff);
        return line;
    }
}
