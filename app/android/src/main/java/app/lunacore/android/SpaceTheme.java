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
    static int SPACE = 0xff05030f;
    static int SPACE_LOW = 0xff030208;
    static int INK = 0xff05010f;
    static int TEXT = 0xfff7f3ff;
    static int SECONDARY = 0xff9aa2c8;
    static int CYAN = 0xff3ff5ff;
    static int CYAN_FAINT = 0x553ff5ff;
    static int VIOLET = 0xffff4fd8;
    static int GREEN = 0xffb6ff3d;
    static int AMBER = 0xffffc36b;
    static int GLASS = 0xe6110a24;
    static int GLASS_HIGH = 0xf2150b2e;
    static int CARD = 0xff1b0f3a;
    static int RING = 0x66ff4fd8;
    static int SCRIM = 0xb303020b;

    static final String[] THEMES = {"Néon", "Aurore", "Solaire", "Glace"};
    static final String[] FONTS = {"Sans Black", "Condensé", "Mono", "Serif"};
    private static final String[] FONT_FAMILIES = {"sans-serif-black", "sans-serif-condensed", "monospace", "serif"};

    private static final int[][] PALETTES = {
        // space, low, ink, text, secondary, accent, accent faint, second accent, green, amber,
        // glass, glass high, card, ring, scrim
        {0xff05030f, 0xff030208, 0xff05010f, 0xfff7f3ff, 0xff9aa2c8, 0xff3ff5ff, 0x553ff5ff, 0xffff4fd8,
         0xffb6ff3d, 0xffffc36b, 0xe6110a24, 0xf2150b2e, 0xff1b0f3a, 0x66ff4fd8, 0xb303020b},
        {0xff03100e, 0xff020807, 0xff01100c, 0xffeafff4, 0xff8fbfae, 0xff5dffb0, 0x555dffb0, 0xff8f7bff,
         0xffd4ff6b, 0xffffd27a, 0xe60a201a, 0xf20c2a22, 0xff12352b, 0x665dffb0, 0xb3020d0a},
        {0xff120704, 0xff0a0402, 0xff160603, 0xfffff3ea, 0xffc8a293, 0xffffb03a, 0x55ffb03a, 0xffff5f6d,
         0xffb9ff6b, 0xffffd9a0, 0xe6220f0a, 0xf22c130b, 0xff3a1a10, 0x66ffb03a, 0xb30d0402},
        {0xff040a14, 0xff02060d, 0xff030b18, 0xfff2fbff, 0xff9db8d0, 0xff8fe8ff, 0x558fe8ff, 0xffb9c6ff,
         0xff7dffcf, 0xffffd9a0, 0xe60a1626, 0xf20c1c30, 0xff152a44, 0x668fe8ff, 0xb3020812},
    };

    private static int theme;
    private static int font;

    private static final float PHONE_DP = 600f;
    private static final float LARGE_DP = 960f;

    private SpaceTheme() {}

    static void load(Context context) {
        android.content.SharedPreferences prefs = context.getSharedPreferences("lunaone_ui", 0);
        theme = Math.max(0, Math.min(prefs.getInt("theme", 0), THEMES.length - 1));
        font = Math.max(0, Math.min(prefs.getInt("font", 0), FONTS.length - 1));
        apply();
    }

    static void setTheme(Context context, int index) {
        theme = Math.max(0, Math.min(index, THEMES.length - 1));
        context.getSharedPreferences("lunaone_ui", 0).edit().putInt("theme", theme).apply();
        apply();
    }

    static void setFont(Context context, int index) {
        font = Math.max(0, Math.min(index, FONTS.length - 1));
        context.getSharedPreferences("lunaone_ui", 0).edit().putInt("font", font).apply();
        apply();
    }

    static int theme() { return theme; }
    static int font() { return font; }
    static String themeName() { return THEMES[theme]; }
    static String fontName() { return FONTS[font]; }

    static void apply() {
        int[] p = PALETTES[theme];
        SPACE = p[0];
        SPACE_LOW = p[1];
        INK = p[2];
        TEXT = p[3];
        SECONDARY = p[4];
        CYAN = p[5];
        CYAN_FAINT = p[6];
        VIOLET = p[7];
        GREEN = p[8];
        AMBER = p[9];
        GLASS = p[10];
        GLASS_HIGH = p[11];
        CARD = p[12];
        RING = p[13];
        SCRIM = p[14];
    }

    static Typeface typeface(Context context, boolean bold) {
        return Typeface.create(FONT_FAMILIES[font], bold ? Typeface.BOLD : Typeface.NORMAL);
    }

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

    static GradientDrawable gradient(int from, int to, int radius, int stroke, int strokeColor) {
        GradientDrawable background = new GradientDrawable(
            GradientDrawable.Orientation.LEFT_RIGHT, new int[]{from, to});
        background.setCornerRadius(radius);
        if (stroke > 0) background.setStroke(stroke, strokeColor);
        return background;
    }

    static TextView label(Context context, String value, float sizeSp, int color, boolean bold) {
        TextView view = new TextView(context);
        view.setText(value);
        view.setTextSize(TypedValue.COMPLEX_UNIT_SP, sizeSp);
        view.setTextColor(color);
        view.setIncludeFontPadding(false);
        view.setSingleLine(true);
        view.setEllipsize(android.text.TextUtils.TruncateAt.END);
        view.setTypeface(typeface(context, bold));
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
        view.setTypeface(typeface(context, true));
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
            primary ? gradient(0xff9efbff, 0xffffa8ef, radius, dp(context, 2), TEXT)
                    : shape(CYAN_FAINT, radius, dp(context, 2), CYAN));
        look.addState(new int[]{android.R.attr.state_pressed},
            primary ? gradient(0xff9efbff, 0xffffa8ef, radius, dp(context, 2), TEXT)
                    : shape(CYAN_FAINT, radius, dp(context, 2), CYAN));
        look.addState(new int[]{},
            primary ? gradient(CYAN, VIOLET, radius, 0, 0)
                    : shape(GLASS, radius, dp(context, 1), RING));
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
        private float parallax;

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

        void setParallax(float value) {
            float next = Math.max(-.05f, Math.min(.05f, value));
            if (Math.abs(next - parallax) < .0005f) return;
            parallax = next;
            if (running) invalidate();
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
            float lift = parallax * h;

            // Soft nebula clouds, breathing slowly and drifting with the wall.
            float[] cloudX = {.06f, .82f, .35f}, cloudY = {.10f, .18f, .78f};
            int[] cloudColor = {0x2a6f5cff, 0x241e5cff, 0x1c2ec8ff};
            float[] cloudSize = {.85f, .65f, .75f};
            for (int i = 0; i < 3; i++) {
                float radius = Math.min(w, h) * cloudSize[i] * (0.92f + 0.08f * (float) Math.sin(t * .2f + i));
                float cx = cloudX[i] * w, cy = cloudY[i] * h - lift;
                nebula.setShader(new RadialGradient(cx, cy, radius, cloudColor[i], 0x00060a18, Shader.TileMode.CLAMP));
                canvas.drawCircle(cx, cy, radius, nebula);
            }
            nebula.setShader(null);

            // Two orbits around the upper right corner.
            canvas.save();
            float orbitY = h * .24f - lift * .45f;
            canvas.rotate(-18, w * .8f, orbitY);
            for (int i = 0; i < 2; i++) {
                float radius = Math.min(w, h) * (.24f + i * .13f);
                canvas.drawOval(new RectF(w * .8f - radius, orbitY - radius * .62f,
                    w * .8f + radius, orbitY + radius * .62f), orbit);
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
            if (running && Motion.enabled()) postInvalidateDelayed(110);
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
