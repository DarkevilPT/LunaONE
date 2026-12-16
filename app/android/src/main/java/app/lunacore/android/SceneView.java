// SPDX-License-Identifier: GPL-3.0-only
package app.lunacore.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.BitmapShader;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RadialGradient;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.Drawable;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.text.TextUtils;
import android.util.LruCache;
import android.view.Choreographer;
import android.view.DisplayCutout;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.VelocityTracker;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.WindowInsets;

import java.util.HashSet;
import java.util.Locale;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

// The library screen of the iPhone, the Mac, Windows, Linux and KNULLI
// (cpp/scene_bridge.cpp): its paints drawn here, touch, a remote, a keyboard
// and a controller sent to it.
final class SceneView extends View {
    static native void nativeCreate(boolean touch, boolean tv, float scale, boolean decoder);
    static native void nativeDestroy();
    static native Object[] nativeDraw(float width, float height);
    static native boolean nativeAnimating();
    static native void nativeClick(float x, float y, int clicks);
    static native void nativePointerMoved();
    static native void nativeWheel(float dx, float dy);
    static native void nativeFling(float dx, float dy);
    static native void nativeNavigate(int move, int device);
    static native boolean nativeEscape();
    static native boolean nativeTyping();
    static native boolean nativeLists();
    static native void nativeType(String text);
    static native void nativeBackspace();
    static native void nativeGamepad(boolean present, int buttons, int left, int right, int lx, int ly, int rx, int ry,
                                     int vendor);
    static native void nativeEnded(String error);
    static native byte[] nativeImageBytes(String address);
    static native void nativeForgetImage(String address);

    // What the screen asks of the activity.
    interface Owner {
        void play(String title, String cover);
        void installUpdate();
        void openUrl(String address);
        void quit();
        String status();
    }

    private static final int SKY = 0xff0b0716;
    private static final int RECT = 0, TEXT = 1, IMAGE = 2, SHADE = 4, BACKDROP = 5, PATH = 6, SPACE = 7;
    private static final int[] SHADE_STOPS = {0xbd110f1d, 0x55100d1c, 0x28100c17, 0xd8090612, 0xff090611};
    private static final float[] SHADE_PLACES = {0, .25f, .5f, .75f, 1};
    private static final Typeface MONO = Typeface.create(Typeface.MONOSPACE, Typeface.BOLD);
    private static final TextPaint MEASURE = new TextPaint(Paint.ANTI_ALIAS_FLAG);
    private static final ExecutorService LOADER = Executors.newFixedThreadPool(4);

    // The view on screen: the native scene calls it on the interface thread.
    private static SceneView current;

    private final Owner owner;
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint line = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint picture = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final TextPaint text = new TextPaint(Paint.ANTI_ALIAS_FLAG);
    private final RectF box = new RectF();
    private final Path path = new Path();
    private final Matrix matrix = new Matrix();
    // Pictures decoded, those on their way and those that failed.
    private final LruCache<String, Bitmap> images = new LruCache<>(64 * 1024 * 1024) {
        @Override protected int sizeOf(String address, Bitmap image) { return image.getAllocationByteCount(); }
    };
    private final Set<String> pending = new HashSet<>(), failed = new HashSet<>();
    // The stars of the space behind every screen, for this size.
    private float[] stars = new float[0];
    private int[] starColours = new int[0];
    private int starsWidth = -1, starsHeight = -1;
    // Upright, the camera's notch and the gesture bar stay clear.
    private int insetLeft, insetTop, insetRight, insetBottom;
    // A finger on the screen: where it went down, the last place, and whether it moved.
    private float downX, downY, lastY, rows;
    private boolean moved;
    private VelocityTracker velocity;
    private final int slop;
    // The controller in hand, as the activity reads it.
    private int padButtons, padHat, padLeft, padRight, padLx, padLy, padRx, padRy, padVendor;
    private boolean leftTriggerKey, rightTriggerKey;
    // Whether a controller is connected, checked about once a second.
    private boolean padConnected;
    private int padCheck;
    private boolean ticking;
    private long nextClock;

    SceneView(Context context, Owner owner) {
        super(context);
        this.owner = owner;
        slop = ViewConfiguration.get(context).getScaledTouchSlop();
        line.setStyle(Paint.Style.STROKE);
        line.setStrokeCap(Paint.Cap.ROUND);
        line.setStrokeJoin(Paint.Join.ROUND);
        setFocusable(true);
        setFocusableInTouchMode(true);
        setBackgroundColor(SKY);
        current = this;
    }

    // ---- Called by the native scene ----

    private static void redraw() {
        if (current != null) current.invalidate();
    }

    private static Typeface typeface(int font) {
        return font == 2 ? MONO : font == 1 ? Typeface.DEFAULT_BOLD : Typeface.DEFAULT;
    }

    private static float textWidth(String value, float size, int font) {
        synchronized (MEASURE) {
            MEASURE.setTypeface(typeface(font));
            MEASURE.setTextSize(Math.max(1, size));
            return MEASURE.measureText(value);
        }
    }

    private static StaticLayout wrapped(String value, TextPaint paint, float width, Layout.Alignment alignment) {
        return StaticLayout.Builder.obtain(value, 0, value.length(), paint, Math.max(1, (int) Math.ceil(width)))
            .setAlignment(alignment).setIncludePad(false).build();
    }

    private static float textHeight(String value, float size, int font, float width) {
        synchronized (MEASURE) {
            MEASURE.setTypeface(typeface(font));
            MEASURE.setTextSize(Math.max(1, size));
            return wrapped(value, MEASURE, width, Layout.Alignment.ALIGN_NORMAL).getHeight();
        }
    }

    private static boolean imageReady(String address) {
        return current != null && current.ready(address);
    }

    private static void play(String title, String cover) {
        if (current != null) current.owner.play(title, cover);
    }

    private static void openUrl(String address) {
        if (current != null) current.owner.openUrl(address);
    }

    private static void quit() {
        if (current != null) current.owner.quit();
    }

    private static String status() {
        return current != null ? current.owner.status() : "";
    }

    private static String country() {
        return Locale.getDefault().getCountry();
    }

    private static void installUpdate() {
        if (current != null) current.owner.installUpdate();
    }

    // ---- Pictures ----

    private boolean ready(String address) {
        if (images.get(address) != null) return true;
        if (address.equals("lunaone:logo")) {
            Drawable icon = getContext().getDrawable(R.drawable.luna_icon);
            if (icon instanceof BitmapDrawable bitmap) images.put(address, bitmap.getBitmap());
            return images.get(address) != null;
        }
        if (pending.contains(address) || failed.contains(address)) return false;
        pending.add(address);
        LOADER.execute(() -> {
            Bitmap decoded = null;
            byte[] bytes = null;
            try { bytes = nativeImageBytes(address); }
            catch (RuntimeException unavailable) { }
            if (bytes != null && bytes.length > 0) {
                BitmapFactory.Options options = new BitmapFactory.Options();
                options.inJustDecodeBounds = true;
                BitmapFactory.decodeByteArray(bytes, 0, bytes.length, options);
                options.inJustDecodeBounds = false;
                options.inSampleSize = 1;
                // Covers stay at most 1024 pixels on their long side.
                while (Math.max(options.outWidth, options.outHeight) / options.inSampleSize > 1024)
                    options.inSampleSize *= 2;
                decoded = BitmapFactory.decodeByteArray(bytes, 0, bytes.length, options);
                if (decoded == null) nativeForgetImage(address);
            }
            Bitmap result = decoded;
            post(() -> {
                pending.remove(address);
                if (result != null) images.put(address, result);
                else failed.add(address);
                invalidate();
            });
        });
        return false;
    }

    // ---- Drawing ----

    private static int faded(int argb, float opacity) {
        int alpha = Math.round(((argb >>> 24) & 255) * Math.max(0, Math.min(1, opacity)));
        return (alpha << 24) | (argb & 0x00ffffff);
    }

    private void makeStars(int width, int height) {
        if (width == starsWidth && height == starsHeight) return;
        starsWidth = width;
        starsHeight = height;
        // The recipe of ui/space_stars.hpp: the same ninety stars everywhere.
        stars = new float[90 * 3];
        starColours = new int[90];
        int seed = 0x1A5EC;
        float unit = Math.max(1f, Math.min(width, height) / 400f);
        for (int i = 0; i < 90; ++i) {
            seed = seed * 1664525 + 1013904223;
            float x = (seed >>> 8) / 16777216f * width;
            seed = seed * 1664525 + 1013904223;
            float y = (seed >>> 8) / 16777216f * height;
            seed = seed * 1664525 + 1013904223;
            float radius = (.7f + (seed >>> 8) / 16777216f * 1.5f) * .5f * (i % 6 == 0 ? 1.6f : 1) * unit;
            seed = seed * 1664525 + 1013904223;
            float alpha = (.35f + .65f * ((seed >>> 8) / 16777216f)) * (i % 7 == 0 ? 220f : 150f);
            stars[i * 3] = x;
            stars[i * 3 + 1] = y;
            stars[i * 3 + 2] = radius;
            starColours[i] = ((int) alpha << 24) | (i % 5 == 0 ? 0xe1d7ff : 0xf5f0ff);
        }
    }

    @Override public WindowInsets onApplyWindowInsets(WindowInsets insets) {
        DisplayCutout cutout = insets.getDisplayCutout();
        insetLeft = cutout == null ? 0 : cutout.getSafeInsetLeft();
        insetRight = cutout == null ? 0 : cutout.getSafeInsetRight();
        insetTop = cutout == null ? 0 : cutout.getSafeInsetTop();
        insetBottom = cutout == null ? 0 : cutout.getSafeInsetBottom();
        invalidate();
        return super.onApplyWindowInsets(insets);
    }

    // Held upright, the notch and the bar at the bottom; on its side, only the notch.
    private boolean upright() { return getHeight() > getWidth() * 1.15f; }
    private int left() { return insetLeft; }
    private int top() { return upright() ? insetTop : 0; }
    private int right() { return insetRight; }
    private int bottom() { return upright() ? insetBottom : 0; }

    @Override protected void onDraw(Canvas canvas) {
        int width = getWidth(), height = getHeight();
        canvas.drawColor(SKY);
        if (width <= 0 || height <= 0) return;
        float sceneWidth = width - left() - right(), sceneHeight = height - top() - bottom();
        Object[] frame;
        try { frame = nativeDraw(sceneWidth, sceneHeight); }
        catch (RuntimeException unavailable) { return; }
        if (frame == null) return;
        int[] ints = (int[]) frame[0];
        float[] floats = (float[]) frame[1], points = (float[]) frame[2];
        String[] texts = (String[]) frame[3];
        canvas.save();
        canvas.translate(left(), top());
        for (int p = 0, count = ints.length / 9; p < count; ++p) {
            int i = p * 9, f = p * 8;
            int kind = ints[i], colour = ints[i + 1], strokeColour = ints[i + 2], font = ints[i + 3],
                align = ints[i + 4], flags = ints[i + 5], textIndex = ints[i + 6], first = ints[i + 7],
                corners = ints[i + 8];
            float x = floats[f], y = floats[f + 1], w = floats[f + 2], h = floats[f + 3], radius = floats[f + 4],
                stroke = floats[f + 5], size = floats[f + 6], opacity = floats[f + 7];
            // What spans the scene's whole width reaches the screen's edges,
            // and upright what touches its top or bottom reaches them too.
            if (x <= .5f && w >= sceneWidth - 1) {
                x -= left();
                w += left() + right();
                if (y <= .5f) {
                    y -= top();
                    h += top();
                }
                if (y + h >= sceneHeight - .5f) h += bottom();
            }
            String value = textIndex >= 0 && textIndex < texts.length ? texts[textIndex] : null;
            switch (kind) {
                case RECT: drawRect(canvas, x, y, w, h, radius, stroke, colour, strokeColour, opacity); break;
                case TEXT:
                    if (value != null && !value.isEmpty())
                        drawText(canvas, value, x, y, w, h, size, font, align, (flags & 1) != 0, (flags & 2) != 0,
                                 faded(colour, opacity));
                    break;
                case IMAGE:
                    if (value != null) drawImage(canvas, value, x, y, w, h, radius, (flags & 4) != 0, opacity);
                    break;
                case SHADE: {
                    canvas.save();
                    canvas.clipRect(x, y, x + w, y + h);
                    fill.setShader(new LinearGradient(0, y, 0, y + h, SHADE_STOPS, SHADE_PLACES, Shader.TileMode.CLAMP));
                    canvas.drawRect(x, y, x + w, y + h, fill);
                    fill.setShader(null);
                    canvas.restore();
                    break;
                }
                case BACKDROP: drawBackdrop(canvas, x, y, w, h); break;
                case PATH: drawPath(canvas, points, first, corners, (flags & 8) != 0, colour, stroke, strokeColour, opacity); break;
                case SPACE: {
                    makeStars(width, height);
                    canvas.save();
                    canvas.clipRect(x, y, x + w, y + h);
                    // Over the whole screen, whatever the box: only its part inside shows.
                    canvas.translate(-left(), -top());
                    fill.setColor(SKY);
                    canvas.drawRect(0, 0, width, height, fill);
                    for (int s = 0; s < starColours.length; ++s) {
                        fill.setColor(starColours[s]);
                        canvas.drawCircle(stars[s * 3], stars[s * 3 + 1], stars[s * 3 + 2], fill);
                    }
                    canvas.restore();
                    break;
                }
                default: break;
            }
        }
        canvas.restore();
        tick();
    }

    private void drawRect(Canvas canvas, float x, float y, float w, float h, float radius, float stroke, int colour,
                          int strokeColour, float opacity) {
        float corner = Math.max(0, Math.min(radius, Math.min(w, h) / 2));
        if ((colour >>> 24) != 0) {
            // Square cells (the QR code) without smoothing: no seam between them.
            boolean square = radius <= 0 && stroke <= 0;
            fill.setAntiAlias(!square);
            fill.setColor(faded(colour, opacity));
            box.set(x, y, x + w, y + h);
            if (corner > 0) canvas.drawRoundRect(box, corner, corner, fill);
            else canvas.drawRect(box, fill);
            fill.setAntiAlias(true);
        }
        if (stroke > 0) {
            float inset = stroke / 2;
            line.setStrokeWidth(stroke);
            line.setColor(faded(strokeColour, opacity));
            box.set(x + inset, y + inset, x + w - inset, y + h - inset);
            float inner = Math.max(0, corner - inset);
            canvas.drawRoundRect(box, inner, inner, line);
        }
    }

    private void drawText(Canvas canvas, String value, float x, float y, float w, float h, float size, int font,
                          int align, boolean wrap, boolean middle, int colour) {
        text.setTypeface(typeface(font));
        text.setTextSize(Math.max(1, size));
        text.setColor(colour);
        canvas.save();
        canvas.clipRect(x - 2, y - 2, x + w + 2, y + h + 2);
        if (wrap) {
            Layout.Alignment alignment = align == 1 ? Layout.Alignment.ALIGN_CENTER :
                align == 2 ? Layout.Alignment.ALIGN_OPPOSITE : Layout.Alignment.ALIGN_NORMAL;
            StaticLayout layout = wrapped(value, text, w, alignment);
            float top = middle ? y + (h - layout.getHeight()) / 2 : y;
            canvas.translate(x, top);
            layout.draw(canvas);
        } else {
            CharSequence shown = TextUtils.ellipsize(value, text, Math.max(1, w), TextUtils.TruncateAt.END);
            Paint.FontMetrics metrics = text.getFontMetrics();
            float lineHeight = metrics.descent - metrics.ascent;
            float top = middle ? y + (h - lineHeight) / 2 : y;
            float shownWidth = text.measureText(shown, 0, shown.length());
            float left = align == 1 ? x + (w - shownWidth) / 2 : align == 2 ? x + w - shownWidth : x;
            canvas.drawText(shown, 0, shown.length(), left, top - metrics.ascent, text);
        }
        canvas.restore();
    }

    private void drawImage(Canvas canvas, String address, float x, float y, float w, float h, float radius,
                           boolean fit, float opacity) {
        Bitmap bitmap = images.get(address);
        if (bitmap == null || w < 1 || h < 1) return;
        float iw = bitmap.getWidth(), ih = bitmap.getHeight();
        float scale = fit ? Math.min(w / iw, h / ih) : Math.max(w / iw, h / ih);
        float left = x + (w - iw * scale) / 2, top = y + (h - ih * scale) / 2;
        matrix.setScale(scale, scale);
        matrix.postTranslate(left, top);
        BitmapShader shader = new BitmapShader(bitmap, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP);
        shader.setLocalMatrix(matrix);
        picture.setShader(shader);
        picture.setAlpha(Math.round(255 * Math.max(0, Math.min(1, opacity))));
        // Filled, the box; fitted, the picture inside it.
        if (fit) box.set(left, top, left + iw * scale, top + ih * scale);
        else box.set(x, y, x + w, y + h);
        float corner = Math.max(0, Math.min(radius, Math.min(box.width(), box.height()) / 2));
        canvas.drawRoundRect(box, corner, corner, picture);
        picture.setShader(null);
    }

    private void drawBackdrop(Canvas canvas, float x, float y, float w, float h) {
        // The sign-in screen: the logo's violet deepening to night blue, with two glows.
        canvas.save();
        canvas.clipRect(x, y, x + w, y + h);
        fill.setShader(new LinearGradient(x, y, x + w, y + h, new int[]{0xff3a1f9a, 0xff1b1150, 0xff0c0820},
            new float[]{0, .55f, 1}, Shader.TileMode.CLAMP));
        canvas.drawRect(x, y, x + w, y + h, fill);
        float[][] glows = {{.82f, .18f, .45f}, {.08f, .92f, .4f}};
        int[] colours = {0x707c4dff, 0x40b06bff};
        for (int g = 0; g < 2; ++g) {
            float cx = x + glows[g][0] * w, cy = y + glows[g][1] * h, r = Math.max(1, glows[g][2] * w);
            fill.setShader(new RadialGradient(cx, cy, r, colours[g], colours[g] & 0x00ffffff, Shader.TileMode.CLAMP));
            canvas.drawRect(x, y, x + w, y + h, fill);
        }
        fill.setShader(null);
        canvas.restore();
    }

    private void drawPath(Canvas canvas, float[] points, int first, int corners, boolean closed, int colour,
                          float stroke, int strokeColour, float opacity) {
        if (corners < 2 || (first + corners) * 2 > points.length) return;
        path.reset();
        for (int c = 0; c < corners; ++c) {
            float px = points[(first + c) * 2], py = points[(first + c) * 2 + 1];
            if (c == 0) path.moveTo(px, py);
            else path.lineTo(px, py);
        }
        if (closed) {
            path.close();
            if ((colour >>> 24) != 0) {
                fill.setColor(faded(colour, opacity));
                canvas.drawPath(path, fill);
            }
        }
        if (stroke > 0 && (strokeColour >>> 24) != 0) {
            line.setStrokeWidth(stroke);
            line.setColor(faded(strokeColour, opacity));
            canvas.drawPath(path, line);
        }
    }

    // ---- The clock, the animations and the controller, about 60 times a second ----

    private final Choreographer.FrameCallback frame = new Choreographer.FrameCallback() {
        @Override public void doFrame(long nanos) {
            if (!ticking) return;
            try {
                if (padCheck-- <= 0) {
                    padConnected = MainActivity.controllerConnected();
                    padCheck = 60;
                }
                boolean held = (padButtons | padHat) != 0 || leftTriggerKey || rightTriggerKey;
                nativeGamepad(padConnected || held, padButtons | padHat, leftTriggerKey ? 255 : padLeft,
                              rightTriggerKey ? 255 : padRight, padLx, padLy, padRx, padRy, padVendor);
                long now = System.currentTimeMillis();
                if (nativeAnimating() || now >= nextClock) {
                    if (now >= nextClock) nextClock = now + 30000;
                    invalidate();
                }
            } catch (RuntimeException unavailable) { }
            Choreographer.getInstance().postFrameCallback(this);
        }
    };

    private void tick() {
        if (ticking || !isAttachedToWindow() || getVisibility() != VISIBLE) return;
        ticking = true;
        Choreographer.getInstance().postFrameCallback(frame);
    }

    void stopTicking() {
        ticking = false;
        Choreographer.getInstance().removeFrameCallback(frame);
        padButtons = padHat = padLeft = padRight = padLx = padLy = padRx = padRy = 0;
        leftTriggerKey = rightTriggerKey = false;
        padCheck = 0;
    }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        current = this;
        invalidate();
    }

    @Override protected void onDetachedFromWindow() {
        stopTicking();
        super.onDetachedFromWindow();
    }

    // A controller's button (MainActivity.buttonMask) pressed or let go.
    void padKey(int mask, boolean down, int vendor) {
        padVendor = vendor;
        if (down) padButtons |= mask;
        else padButtons &= ~mask;
    }

    // L2 or R2 as a button, on a controller without trigger axes.
    void padTrigger(boolean left, boolean down, int vendor) {
        padVendor = vendor;
        if (left) leftTriggerKey = down;
        else rightTriggerKey = down;
    }

    void padMotion(int hat, int left, int right, int lx, int ly, int rx, int ry, int vendor) {
        padVendor = vendor;
        padHat = hat;
        padLeft = left;
        padRight = right;
        padLx = lx;
        padLy = ly;
        padRx = rx;
        padRy = ry;
    }

    // ---- A remote or a keyboard ----

    // True when the key was used; Back with nothing left to close is not.
    boolean key(KeyEvent event) {
        boolean down = event.getAction() == KeyEvent.ACTION_DOWN;
        int code = event.getKeyCode();
        int move = switch (code) {
            case KeyEvent.KEYCODE_DPAD_LEFT -> 0;
            case KeyEvent.KEYCODE_DPAD_RIGHT -> 1;
            case KeyEvent.KEYCODE_DPAD_UP -> 2;
            case KeyEvent.KEYCODE_DPAD_DOWN -> 3;
            case KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> 4;
            case KeyEvent.KEYCODE_MENU, KeyEvent.KEYCODE_SETTINGS -> 6;
            case KeyEvent.KEYCODE_SEARCH -> 7;
            default -> -1;
        };
        if (move >= 0) {
            if (down) nativeNavigate(move, 0);
            return true;
        }
        if (code == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_ESCAPE) {
            // Acts once let go, so that what opens under it does not get the key.
            if (down) return true;
            return nativeEscape();
        }
        if (code == KeyEvent.KEYCODE_DEL) {
            if (down) nativeBackspace();
            return true;
        }
        if (!down) return nativeTyping() && event.getUnicodeChar() != 0;
        int character = event.getUnicodeChar();
        if (nativeTyping() && character != 0 && !Character.isISOControl(character)) {
            nativeType(new String(Character.toChars(character)));
            return true;
        }
        if (code == KeyEvent.KEYCODE_SPACE) {
            nativeNavigate(4, 0);
            return true;
        }
        return false;
    }

    // ---- Touch and the mouse ----

    @Override public boolean onTouchEvent(MotionEvent event) {
        float x = event.getX() - left(), y = event.getY() - top();
        boolean mouse = (event.getSource() & InputDevice.SOURCE_MOUSE) == InputDevice.SOURCE_MOUSE;
        boolean lists;
        try { lists = nativeLists(); }
        catch (RuntimeException unavailable) { lists = false; }
        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN -> {
                downX = event.getX();
                downY = lastY = event.getY();
                rows = 0;
                moved = false;
                if (velocity != null) velocity.recycle();
                velocity = VelocityTracker.obtain();
                velocity.addMovement(event);
                // A finger put down stops a wall still moving.
                if (!lists && !mouse) nativeWheel(0, 0);
            }
            case MotionEvent.ACTION_MOVE -> {
                if (velocity != null) velocity.addMovement(event);
                if (!moved && Math.hypot(event.getX() - downX, event.getY() - downY) > slop) moved = true;
                if (!moved || mouse) return true;
                float dy = event.getY() - lastY;
                lastY = event.getY();
                if (lists) {
                    // A row for every 36 density-independent pixels the finger travels.
                    float step = 36 * getResources().getDisplayMetrics().density;
                    rows += dy;
                    while (Math.abs(rows) >= step) {
                        float direction = rows > 0 ? 1 : -1;
                        nativeWheel(0, direction * 40);
                        rows -= direction * step;
                    }
                } else if (dy != 0) {
                    nativeWheel(0, dy);
                }
            }
            case MotionEvent.ACTION_UP -> {
                if (!moved) {
                    nativeClick(x, y, 1);
                } else if (!lists && velocity != null) {
                    velocity.addMovement(event);
                    velocity.computeCurrentVelocity(1000);
                    nativeFling(0, velocity.getYVelocity());
                }
                if (velocity != null) {
                    velocity.recycle();
                    velocity = null;
                }
            }
            case MotionEvent.ACTION_CANCEL -> {
                if (velocity != null) {
                    velocity.recycle();
                    velocity = null;
                }
            }
            default -> { }
        }
        return true;
    }

    @Override public boolean onGenericMotionEvent(MotionEvent event) {
        if ((event.getSource() & InputDevice.SOURCE_CLASS_POINTER) != 0) {
            if (event.getActionMasked() == MotionEvent.ACTION_SCROLL) {
                nativeWheel(event.getAxisValue(MotionEvent.AXIS_HSCROLL) * -40,
                            event.getAxisValue(MotionEvent.AXIS_VSCROLL) * 40);
                return true;
            }
            if (event.getActionMasked() == MotionEvent.ACTION_HOVER_MOVE) {
                nativePointerMoved();
                return true;
            }
        }
        return super.onGenericMotionEvent(event);
    }
}
