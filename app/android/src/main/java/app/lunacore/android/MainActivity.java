// SPDX-License-Identifier: GPL-3.0-only

package app.lunacore.android;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.PackageManager;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Bitmap;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.LayerDrawable;
import android.net.Uri;
import android.net.ConnectivityManager;
import android.net.NetworkCapabilities;
import android.net.wifi.WifiManager;
import android.os.BatteryManager;
import android.telephony.TelephonyManager;
import android.os.Bundle;
import android.os.Build;
import android.media.MediaCodecInfo;
import android.media.MediaCodecList;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ImageView;
import android.widget.ScrollView;
import android.widget.Spinner;
import android.widget.TextView;

import java.io.File;
import java.util.ArrayList;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class MainActivity extends Activity {
    // The sign-in screen in the library's night colours, as on the Mac: white
    // text, lavender details, violet accents on frosted cards.
    private static final int INK = 0xfffaf8ff;
    private static final int MUTED = 0xffc7bdd4;
    private static final int ACCENT = 0xffaa88ff;
    // The library's colours: panels like its header, its rank violet.
    private static final int BACKGROUND = 0xff100d1d;
    private static final int CARD = 0xe818142b;
    private static final int CARD_EDGE = 0x668e80a6;
    private static final int BADGE = 0xff6f42ea;
    private static final ExecutorService ENGINE = Executors.newSingleThreadExecutor();

    static { System.loadLibrary("lunaone_android"); }

    private static native void nativeConfigure(String path);
    private static native String[] nativeMarkets();
    private static native boolean nativeHasRegistration();
    private static native String[] nativeRestore();
    private static native String[] nativeConnect(String market, Job job);
    private static native String[] nativeSearch(String query, Job job);
    private static native String[] nativeCatalog(Job job, int section, boolean explore);
    private static native void nativeSignOut();
    private static native void nativePlay(int index, Surface surface, Job job, boolean canChooseDecoder);
    private static native void nativeInput(int buttons, int left, int right, int lx, int ly, int rx, int ry);
    private static native void nativeKey(String key, int location, boolean down);
    private static native void nativeMouse(int kind, int a, int b, float xPercent, float yPercent);
    private static native boolean nativeMouseCaptured();
    private static native long nativeCursorRevision();
    private static native int[] nativeCursor();
    private static native void nativeReleaseKeyboardMouse();

    private static native String nativeText(String key);
    private static native byte[] nativeQr(String url);
    private static native String[] nativePlaybackChoices(boolean canChooseDecoder);
    private static native boolean nativeSelectPlaybackChoice(int row, int choice, boolean canChooseDecoder);
    private static native boolean nativeSimpleLibrary();
    private static native String nativePreferredMarket();
    private static native String nativeCheckUpdates(String installed);
    private static native String nativeUpdateVersion();
    private static native String nativeDownloadUpdate(String path);
    private static native void nativeSetDisplay(int height, int refresh);
    private static native boolean nativeVirtualKeyboard();
    // The library's search with the purple keyboard of the games.
    private static native void nativeSearchKeyboard(boolean open, String text);
    private static native boolean nativeSearchPad(int buttons, int left, int right, int lx, int ly);
    private static native void nativeSearchType(String key);
    private static native String[] nativeSearchPoll();
    private static native int nativeTextSize();
    private static native String[] nativeShortcutNotes(int vendor);
    private static native int nativeControllerOptions();
    private static native void nativeLog(String event, String detail);
    private static native String[] nativeExploredCatalog(int section);

    // The activity on screen, for the native exploration thread.
    private static volatile MainActivity current;
    private long lastExplored;
    // A refresh is scheduled; games were found that the screen does not show yet.
    private boolean exploredPending, exploredWaiting;

    // Called by the native exploration thread when Luna's linked pages added games.
    private static void catalogGrown() {
        MainActivity activity = current;
        if (activity != null) activity.runOnUiThread(() -> {
            activity.exploredWaiting = true;
            activity.scheduleExplored();
        });
    }

    // « Tous les jeux » grows at most every 8 s, so that focus does not jump while browsing.
    private void scheduleExplored() {
        if (exploredPending || destroyed) return;
        exploredPending = true;
        long wait = Math.max(0, lastExplored + 8000 - System.currentTimeMillis());
        getWindow().getDecorView().postDelayed(this::refreshExplored, wait);
    }

    private boolean showingAllGames() {
        return screen == Screen.CATALOG && active == null && section == ALL_GAMES && searchText.isEmpty() &&
            settingsScreen == null && catalog != null;
    }

    private void refreshExplored() {
        exploredPending = false;
        lastExplored = System.currentTimeMillis();
        // Found during a game or another section: shown on the next return to « Tous les jeux ».
        if (!showingAllGames()) return;
        exploredWaiting = false;
        ENGINE.execute(() -> {
            String[] items;
            try { items = nativeExploredCatalog(ALL_GAMES); }
            catch (RuntimeException failure) { items = null; }
            String[] result = items;
            runOnUiThread(() -> {
                if (result == null || !showingAllGames()) return;
                String title = selectedGame < catalog.games.size() ? catalog.games.get(selectedGame).title() : "";
                LibraryScreen.Content grown = new LibraryScreen.Content(result);
                if (grown.games.size() <= catalog.games.size()) return;
                catalog = grown;
                for (int i = 0; i < catalog.games.size(); i++)
                    if (catalog.games.get(i).title().equals(title)) selectedGame = i;
                showCatalog("");
            });
        });
    }

    private static final int ALL_GAMES = 2;

    // Called by JNI for explicit decoder choices on Android 10 and later.
    private static String findAvcDecoder(int preference, int width, int height) {
        if (Build.VERSION.SDK_INT < 29) return null;
        for (MediaCodecInfo info : new MediaCodecList(MediaCodecList.REGULAR_CODECS).getCodecInfos()) {
            if (info.isEncoder() || info.isAlias()) continue;
            if (preference == 1 ? !info.isHardwareAccelerated() : !info.isSoftwareOnly()) continue;
            try {
                MediaCodecInfo.CodecCapabilities caps = info.getCapabilitiesForType("video/avc");
                if (caps.getVideoCapabilities().isSizeSupported(width, height)) return info.getName();
            } catch (IllegalArgumentException ignored) {
                // This decoder does not advertise AVC.
            }
        }
        return null;
    }

    private enum Screen { LOGIN, CATALOG, PLAYER }
    private interface Operation { String[] run(Job job); }

    private final class Job {
        volatile boolean cancelled;
        private final Screen screen;

        Job(Screen screen) { this.screen = screen; }

        public void onStatus(String message) {
            runOnUiThread(() -> {
                if (active != this || cancelled || destroyed) return;
                if (screen == Screen.LOGIN && codePanel != null) showCodePanel(false);
                setStatus(message);
            });
        }

        public void onMetrics(String rates) {
            runOnUiThread(() -> {
                if (active != this || cancelled || destroyed ||
                    (loadingScreen != null && loadingScreen.getVisibility() == View.VISIBLE)) return;
                hud.setText(rates.isEmpty() ? "" : rates + connectionAndBattery());
                hud.setVisibility(rates.isEmpty() ? View.GONE : View.VISIBLE);
            });
        }

        public void onCode(String code, String url) {
            runOnUiThread(() -> {
                if (active != this || cancelled || destroyed) return;
                deviceCode = code;
                verificationUrl = url;
                codeValue.setText(code);
                showQr(url);
                if (verificationAddress != null) verificationAddress.setText(url);
                showCodePanel(true);
                setStatus("Confirme ce code sur Amazon, puis reviens dans LunaONE.");
            });
        }
    }

    private final ArrayList<View> actions = new ArrayList<>();
    private Screen screen = Screen.LOGIN;
    private Job active;
    private boolean destroyed;
    private WifiManager.WifiLock wifiLock;
    private boolean surfaceStarted;
    private FrameLayout loadingScreen;
    // The on-screen controller of phones and tablets, if the settings allow it,
    // and whether it should show when no controller is in hand.
    private TouchGamepadView touchPad;
    // A mouse during the game: the player view (it captures the mouse when the
    // game asks), the picture (the pointer's place is sent in percent of it),
    // the buttons held and the pointer's last place.
    private FrameLayout playerView;
    private SurfaceView gamePicture;
    private GameKeyboardView gameKeyboard;
    private int mouseButtons;
    private float mouseX = Float.NaN, mouseY = Float.NaN, mousePercentX = 50, mousePercentY = 50;
    private float mouseRestX, mouseRestY;
    private boolean mouseSeen;
    // Every 100 ms of a game: captures the mouse while the game wants its
    // movements only (a shooter's camera, or the mouse as the right stick
    // after a click), frees it otherwise.
    private final Runnable pointerCheck = new Runnable() {
        @Override public void run() {
            FrameLayout view = playerView;
            if (view == null || screen != Screen.PLAYER) return;
            boolean wanted = false;
            try { wanted = mouseSeen && hasWindowFocus() && mouseInGame() && nativeMouseCaptured(); }
            catch (RuntimeException unavailable) { }
            if (wanted != view.hasPointerCapture()) {
                if (wanted) {
                    if (!view.hasFocus()) view.requestFocus();
                    view.requestPointerCapture();
                } else {
                    view.releasePointerCapture();
                }
            }
            try { updatePointerIcon(view); }
            catch (RuntimeException unavailable) { }
            view.postDelayed(this, 100);
        }
    };
    // The game's pointer, as Luna sends it: the revision read, its icon (null
    // for the arrow, until the game sends one) and what the player shows:
    // 0 the arrow, 1 no pointer, 2 the game's.
    private long cursorRevision = -1;
    private android.view.PointerIcon gameCursor;
    private boolean gameCursorSent;
    private int cursorShown = -1;

    // No pointer while a controller is in hand or the on-screen controller
    // shows; the mouse works either way.
    private void updatePointerIcon(FrameLayout view) {
        boolean changed = false;
        long revision = nativeCursorRevision();
        if (revision != cursorRevision) {
            cursorRevision = revision;
            changed = true;
            int[] cursor = nativeCursor();
            gameCursorSent = cursor != null && cursor.length > 0 && cursor[0] != 0;
            gameCursor = null;
            if (cursor != null && cursor.length >= 5 && cursor[0] == 2) {
                int width = cursor[1], height = cursor[2];
                if (width > 0 && height > 0 && cursor.length == 5 + width * height) {
                    Bitmap bitmap = Bitmap.createBitmap(java.util.Arrays.copyOfRange(cursor, 5, cursor.length), width,
                        height, Bitmap.Config.ARGB_8888);
                    // The size Luna's web client gives it: one pixel of the
                    // image per density-independent pixel.
                    float scale = Math.max(1f, getResources().getDisplayMetrics().density);
                    if (scale > 1f) bitmap = Bitmap.createScaledBitmap(bitmap, Math.round(width * scale),
                        Math.round(height * scale), false);
                    gameCursor = android.view.PointerIcon.create(bitmap, cursor[3] * scale, cursor[4] * scale);
                }
            }
        }
        boolean playing = loadingScreen == null || loadingScreen.getVisibility() == View.GONE;
        boolean hidden = controllerConnected() ||
            (touchPad != null && touchPad.getVisibility() == View.VISIBLE && touchPad.controlsVisible());
        int shown = !playing ? 0 : hidden ? 1 : !gameCursorSent ? 0 : gameCursor != null ? 2 : 1;
        if (!changed && shown == cursorShown) return;
        cursorShown = shown;
        view.setPointerIcon(shown == 2 ? gameCursor : shown == 1 ?
            android.view.PointerIcon.getSystemIcon(this, android.view.PointerIcon.TYPE_NULL) : null);
    }
    private boolean touchWanted;
    // « Annuler le lancement du jeu » and its Oui / Non confirmation.
    private Button launchCancel;
    private FrameLayout launchConfirm;
    private final View[] loadingSteps = new View[3];
    private android.animation.ValueAnimator loadingPulse;
    private int loadingStage;
    private boolean leftTriggerKey, rightTriggerKey;
    // View + Menu in the catalog: both held, then let go.
    private boolean chordView, chordMenu, chordHeld;
    // The search over the catalog: a card at the top, the purple keyboard
    // below, and the controller as the keyboard reads it.
    private FrameLayout searchOverlay;
    private TextView searchLine;
    private String searchShown;
    private int searchButtons, searchHat, searchLeft, searchRight, searchX, searchY;
    private final Runnable searchFrame = new Runnable() {
        @Override public void run() {
            if (searchOverlay == null) return;
            searchTick();
            if (searchOverlay != null) searchOverlay.postOnAnimation(this);
        }
    };
    private int controllerVendor;
    // Bit 1: A and B swapped, also in LunaONE's own screens.
    private int controllerOptions = -1;
    private SettingsScreen settingsScreen;
    private boolean savedDevice;
    private boolean tv;
    private String[] markets = new String[0];
    private LibraryScreen.Content catalog;
    private LibraryScreen library;
    private String deviceCode = "", verificationUrl = "", searchText = "";
    private int marketIndex;
    private int selectedGame;
    private int section = ALL_GAMES;
    private int gamepadId = -1, buttons, hatButtons, left, right, lx, ly, rx, ry;
    private TextView status, codeValue, verificationAddress, hud;
    private ImageView codeQr;
    private LinearLayout body, codePanel, stepsPanel;
    private Button cancel;
    private View preferredFocus;

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        current = this;
        tv = TvUi.enabled(this);
        if (tv) setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE);
        hideSystemBars();
        try {
            nativeConfigure(new File(getFilesDir(), "engine").getAbsolutePath());
            TvUi.textScale = nativeTextSize() / 100f;
            TouchGamepadView.nativeSetTouchScreen(touchScreen());
            reportDisplay();
            markets = nativeMarkets();
            for (int i = 0; i < markets.length; i += 2)
                if (markets[i].equals("fr")) marketIndex = i / 2;
            savedDevice = nativeHasRegistration();
            showLogin("");
            if (savedDevice) begin("Chargement du catalogue Luna…", job -> nativeRestore());
        } catch (RuntimeException error) {
            showLogin(error.getMessage());
        }
    }

    // The phone's own bar (Back, Home, recent apps) and the status bar stay
    // hidden on every screen, not only in game: a swipe from the edge brings
    // them back for a moment, over the screen.
    @SuppressWarnings("deprecation")
    private void hideSystemBars() {
        try {
            // The window's view first: before setContentView, Android 14's
            // getInsetsController() fails without it (V1.1 closed at launch).
            View decor = getWindow().getDecorView();
            if (Build.VERSION.SDK_INT >= 30) {
                WindowInsetsController bars = getWindow().getInsetsController();
                if (bars != null) {
                    bars.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                    bars.hide(WindowInsets.Type.systemBars());
                }
            } else {
                decor.setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN |
                    View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
            }
        } catch (RuntimeException unavailable) {
            // The bars stay: never a reason to close LunaONE.
        }
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        // A dialog or the keyboard may have brought them back.
        if (focused) hideSystemBars();
        // Another window in front: no key or button stays held in the game,
        // and the mouse is freed.
        if (!focused && screen == Screen.PLAYER) {
            mouseButtons = 0;
            mouseX = mouseY = Float.NaN;
            try { nativeReleaseKeyboardMouse(); }
            catch (RuntimeException unavailable) { }
        }
    }

    @Override protected void onPause() {
        if (screen == Screen.PLAYER) stopPlayer();
        super.onPause();
    }

    @Override protected void onDestroy() {
        destroyed = true;
        if (current == this) current = null;
        holdWifi(false);
        stopLoadingPulse();
        if (active != null) active.cancelled = true;
        super.onDestroy();
    }

    @Override public void onBackPressed() {
        if (screen == Screen.PLAYER) stopPlayer();
        else if (active != null) cancelJob();
        else if (screen == Screen.CATALOG && !searchText.isEmpty()) openCatalog(section, false);
        else super.onBackPressed();
    }

    private int dp(int value) { return Math.round(value * getResources().getDisplayMetrics().density); }

    private String t(String french) { return nativeText(french); }

    private TextView text(String label, int size, int color) {
        TextView view = new TextView(this);
        view.setText(label);
        view.setTextSize(size * TvUi.textScale);
        view.setTextColor(color);
        return view;
    }

    private Button button(String label, boolean primary, Runnable action) {
        Button view = new Button(this);
        view.setText(t(label));
        view.setAllCaps(false);
        if (tv) TvUi.focusable(view);
        TvUi.button(view, primary, getResources().getDisplayMetrics().density);
        view.setTextSize((tv ? 17 : 15) * TvUi.textScale);
        view.setOnClickListener(v -> action.run());
        return view;
    }

    private Button action(String label, boolean primary, Runnable operation) {
        Button view = button(label, primary, operation);
        actions.add(view);
        return view;
    }

    private void base(String subtitle) {
        actions.clear();
        codePanel = null;
        stepsPanel = null;
        verificationAddress = null;
        preferredFocus = null;
        body = new LinearLayout(this);
        body.setOrientation(LinearLayout.VERTICAL);
        body.setBackground(backdrop());
        if (tv) {
            // A 960 × 540 dp page, scaled to fit inside the TV's safe area:
            // it never leaves the picture, even on a TV that crops its edges.
            body.setPadding(dp(28), dp(22), dp(28), dp(18));
            FitFrame frame = new FitFrame(this, dp(960), dp(540));
            frame.setBackgroundColor(BACKGROUND);
            frame.addView(body);
            setContentView(frame);
        } else {
            body.setOnApplyWindowInsetsListener((view, insets) -> {
                int horizontal = dp(20);
                int[] safe = TvUi.safeInsets(insets);
                view.setPadding(horizontal + safe[0], dp(16) + safe[1], horizontal + safe[2], dp(10) + safe[3]);
                return insets;
            });
            // Status/navigation bar insets are routed into catalog margins on Android 15+.
            // The page scrolls when it is taller than the screen: a small phone,
            // a phone on its side, or a car screen.
            ScrollView scroll = new ScrollView(this);
            scroll.setFillViewport(true);
            scroll.setBackgroundColor(BACKGROUND);
            scroll.addView(body, new FrameLayout.LayoutParams(-1, -2));
            setContentView(scroll);
            body.requestApplyInsets();
        }
        // The library's header: logo and name, the clock and connection, the
        // settings, then the menu with the sign-in selected, as on Google TV.
        LinearLayout header = new LinearLayout(this);
        header.setOrientation(LinearLayout.HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);
        ImageView logo = new ImageView(this);
        logo.setImageResource(R.drawable.luna_icon);
        logo.setBackground(TvUi.shape(CARD, dp(12), 0, 0));
        logo.setClipToOutline(true);
        int logoSize = dp(tv ? 40 : 38);
        LinearLayout.LayoutParams logoLayout = new LinearLayout.LayoutParams(logoSize, logoSize);
        logoLayout.rightMargin = dp(10);
        header.addView(logo, logoLayout);
        TextView title = text("LunaONE", tv ? 22 : 20, INK);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        header.addView(title, new LinearLayout.LayoutParams(0, -2, 1));
        String clock = new java.text.SimpleDateFormat("HH:mm", java.util.Locale.ROOT).format(new java.util.Date());
        TextView system = text(clock + connectionAndBattery(), tv ? 14 : 13, INK);
        system.setGravity(Gravity.CENTER);
        system.setPadding(dp(18), dp(8), dp(18), dp(8));
        system.setBackground(TvUi.shape(CARD, dp(20), Math.max(1, dp(1)), CARD_EDGE));
        LinearLayout.LayoutParams systemLayout = new LinearLayout.LayoutParams(-2, -2);
        systemLayout.rightMargin = dp(18);
        header.addView(system, systemLayout);
        header.addView(menuItem("settings", t("Réglages"), false, this::videoSettings));
        body.addView(header);
        LinearLayout menu = new LinearLayout(this);
        menu.addView(menuItem("account", t("Connexion"), true, null));
        LinearLayout.LayoutParams menuLayout = new LinearLayout.LayoutParams(-2, -2);
        menuLayout.topMargin = dp(4);
        body.addView(menu, menuLayout);

        // The section heading: a violet accent, the section, then what LunaONE is.
        LinearLayout heading = new LinearLayout(this);
        heading.setGravity(Gravity.CENTER_VERTICAL);
        View accent = new View(this);
        accent.setBackground(TvUi.shape(ACCENT, dp(2), 0, 0));
        LinearLayout.LayoutParams accentLayout = new LinearLayout.LayoutParams(dp(4), dp(18));
        accentLayout.rightMargin = dp(12);
        heading.addView(accent, accentLayout);
        TextView section = text(t(subtitle), tv ? 18 : 17, INK);
        section.setTypeface(Typeface.DEFAULT_BOLD);
        heading.addView(section);
        TextView tagline = text(t("Tes jeux Amazon Luna, sans navigateur, sur tous tes écrans."), tv ? 14 : 13, MUTED);
        tagline.setPadding(dp(12), 0, 0, 0);
        heading.addView(tagline, new LinearLayout.LayoutParams(0, -2, 1));
        LinearLayout.LayoutParams headingLayout = new LinearLayout.LayoutParams(-1, -2);
        headingLayout.topMargin = dp(10);
        headingLayout.bottomMargin = dp(tv ? 14 : 12);
        body.addView(heading, headingLayout);
    }

    // A disc with its icon and caption, as in the library's menu. The sign-in
    // is selected; the settings open on a tap (a controller reaches them
    // through the form's Réglages button).
    private View menuItem(String icon, String caption, boolean selected, Runnable action) {
        LinearLayout item = new LinearLayout(this);
        item.setOrientation(LinearLayout.VERTICAL);
        item.setGravity(Gravity.CENTER_HORIZONTAL);
        item.setPadding(dp(6), 0, dp(6), 0);
        int diameter = dp(tv ? 40 : 38);
        FrameLayout disc = new FrameLayout(this);
        disc.setBackground(TvUi.shape(CARD, diameter / 2, dp(selected ? 2 : 1), selected ? ACCENT : 0x867d718e));
        LineIcon glyph = new LineIcon(this, icon, INK);
        FrameLayout.LayoutParams glyphLayout = new FrameLayout.LayoutParams(diameter / 2, diameter / 2, Gravity.CENTER);
        disc.addView(glyph, glyphLayout);
        item.addView(disc, new LinearLayout.LayoutParams(diameter, diameter));
        TextView label = text(caption, tv ? 12 : 12, selected ? ACCENT : INK);
        label.setTypeface(Typeface.DEFAULT_BOLD);
        label.setGravity(Gravity.CENTER);
        LinearLayout.LayoutParams labelLayout = new LinearLayout.LayoutParams(-2, -2);
        labelLayout.topMargin = dp(3);
        item.addView(label, labelLayout);
        if (action != null) {
            item.setClickable(true);
            item.setFocusable(false);
            item.setContentDescription(caption);
            item.setOnClickListener(view -> action.run());
        }
        return item;
    }

    // The library's background: night colours under its shade.
    private Drawable backdrop() {
        GradientDrawable base = new GradientDrawable();
        base.setColor(BACKGROUND);
        GradientDrawable shade = new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
            new int[]{0xbd110f1d, 0x55100d1c, 0x28100c17, 0xd8090612, 0xff090611});
        return new LayerDrawable(new Drawable[]{base, shade});
    }

    private GradientDrawable card() {
        return TvUi.shape(CARD, dp(20), Math.max(1, dp(1)), CARD_EDGE);
    }

    // The steps panel stands where the code appears once there is one.
    private void showCodePanel(boolean visible) {
        if (codePanel != null) codePanel.setVisibility(visible ? View.VISIBLE : View.GONE);
        if (stepsPanel != null) stepsPanel.setVisibility(visible ? View.GONE : View.VISIBLE);
        if (visible && !tv && codePanel != null) {
            // On a phone, scroll the new code into view.
            LinearLayout panel = codePanel;
            panel.post(() -> panel.requestRectangleOnScreen(new Rect(0, 0, panel.getWidth(), panel.getHeight())));
        }
    }

    private void footer(String message) {
        status = text(t(message), tv ? 17 : 14, MUTED);
        status.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        status.setPadding(0, dp(8), 0, 0);
        body.addView(status);
        cancel = button("Annuler", false, this::cancelJob);
        cancel.setVisibility(View.GONE);
        body.addView(cancel, new LinearLayout.LayoutParams(tv ? -2 : -1, -2));
    }

    private void showLogin(String message) {
        screen = Screen.LOGIN;
        base("Connexion Amazon");
        // The form, on a frosted card: on the left on a TV, first on a phone.
        LinearLayout form = new LinearLayout(this);
        form.setOrientation(LinearLayout.VERTICAL);
        form.setBackground(card());
        form.setPadding(dp(tv ? 22 : 16), dp(tv ? 16 : 12), dp(tv ? 22 : 16), dp(tv ? 18 : 14));
        LinearLayout panels = null;
        if (tv) {
            panels = new LinearLayout(this);
            body.addView(panels, new LinearLayout.LayoutParams(-1, 0, 1));
            LinearLayout column = new LinearLayout(this);
            column.setOrientation(LinearLayout.VERTICAL);
            column.setPadding(0, 0, dp(28), 0);
            column.addView(form, new LinearLayout.LayoutParams(-1, -2));
            panels.addView(column, new LinearLayout.LayoutParams(0, -1, 1));
        } else {
            body.addView(form, new LinearLayout.LayoutParams(-1, -2));
        }
        if (savedDevice) {
            preferredFocus = action("Réessayer le chargement", true, () -> begin("Chargement du catalogue Luna…",
                                                                                 job -> nativeRestore()));
            spaced(form, preferredFocus);
            spaced(form, action("Se déconnecter", false, this::confirmSignOut));
        } else if (markets.length > 0) {
            form.addView(text(t("Pays du compte"), tv ? 16 : 14, MUTED));
            Spinner spinner = new Spinner(this);
            String[] labels = new String[markets.length / 2];
            for (int i = 0; i < labels.length; i++) labels[i] = markets[2 * i + 1];
            // White text on the dark card; the open list keeps the system colours.
            ArrayAdapter<String> regions = new ArrayAdapter<>(this, android.R.layout.simple_spinner_item, labels) {
                @Override public View getView(int position, View convertView, ViewGroup parent) {
                    View view = super.getView(position, convertView, parent);
                    if (view instanceof TextView label) {
                        label.setTextColor(INK);
                        label.setTextSize((tv ? 18 : 16) * TvUi.textScale);
                    }
                    return view;
                }
            };
            regions.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
            spinner.setAdapter(regions);
            String preferredMarket = nativePreferredMarket();
            for (int i = 0; i < labels.length; ++i)
                if (markets[2 * i].equals(preferredMarket)) marketIndex = i;
            spinner.setSelection(marketIndex);
            actions.add(spinner);
            spinner.setBackgroundTintList(ColorStateList.valueOf(MUTED));
            if (tv) {
                TvUi.focusable(spinner);
                spinner.setOnFocusChangeListener((view, focused) -> view.setBackgroundTintList(
                    ColorStateList.valueOf(focused ? ACCENT : MUTED)));
            }
            form.addView(spinner, new LinearLayout.LayoutParams(-1, dp(tv ? 58 : 48)));
            preferredFocus = action("Créer un code", true, () -> {
                marketIndex = spinner.getSelectedItemPosition();
                begin("Création du code Amazon…", job -> nativeConnect(markets[2 * marketIndex], job));
            });
            spaced(form, preferredFocus);
        }
        spaced(form, action("Réglages", false, this::videoSettings));

        // The code: the QR on a white plate, which phone cameras read best,
        // then the address and the code itself.
        codePanel = new LinearLayout(this);
        codePanel.setOrientation(LinearLayout.VERTICAL);
        codePanel.setBackground(card());
        codePanel.setPadding(dp(tv ? 22 : 16), dp(tv ? 18 : 12), dp(tv ? 22 : 16), dp(tv ? 18 : 12));
        codeValue = text("", tv ? 40 : 30, INK);
        codeValue.setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
        codeValue.setGravity(Gravity.CENTER_HORIZONTAL);
        codeQr = new ImageView(this);
        codeQr.setContentDescription("QR");
        codeQr.setScaleType(ImageView.ScaleType.FIT_CENTER);
        FrameLayout plate = new FrameLayout(this);
        plate.setBackground(TvUi.shape(Color.WHITE, dp(14), 0, 0));
        plate.setPadding(dp(10), dp(10), dp(10), dp(10));
        int qrSize = dp(tv ? 150 : 125);
        plate.addView(codeQr, new FrameLayout.LayoutParams(qrSize, qrSize));
        LinearLayout.LayoutParams plateLayout = new LinearLayout.LayoutParams(-2, -2);
        plateLayout.gravity = Gravity.CENTER_HORIZONTAL;
        plateLayout.topMargin = dp(tv ? 12 : 4);
        if (tv) {
            // The QR beside the address and the code, so the card stays low
            // enough for the Cancel button under it.
            TextView heading = text(t("Scanne le QR code et saisis le code Amazon."), 17, INK);
            heading.setTypeface(Typeface.DEFAULT_BOLD);
            codePanel.addView(heading, new LinearLayout.LayoutParams(-1, -2));
            LinearLayout row = new LinearLayout(this);
            row.setGravity(Gravity.CENTER_VERTICAL);
            plateLayout.gravity = Gravity.CENTER_VERTICAL;
            row.addView(plate, plateLayout);
            LinearLayout where = new LinearLayout(this);
            where.setOrientation(LinearLayout.VERTICAL);
            verificationAddress = text("", 17, ACCENT);
            where.addView(verificationAddress, new LinearLayout.LayoutParams(-1, -2));
            codeValue.setGravity(Gravity.START);
            LinearLayout.LayoutParams codeLayout = new LinearLayout.LayoutParams(-1, -2);
            codeLayout.topMargin = dp(8);
            where.addView(codeValue, codeLayout);
            LinearLayout.LayoutParams whereLayout = new LinearLayout.LayoutParams(0, -2, 1);
            whereLayout.leftMargin = dp(20);
            whereLayout.topMargin = dp(12);
            row.addView(where, whereLayout);
            codePanel.addView(row, new LinearLayout.LayoutParams(-1, -2));
            panels.addView(codePanel, new LinearLayout.LayoutParams(0, -2, 1.2f));
            // The steps explain a new sign-in, not a saved account that failed to load.
            if (!savedDevice) {
                stepsPanel = steps();
                panels.addView(stepsPanel, new LinearLayout.LayoutParams(0, -2, 1.2f));
            }
        } else {
            codeValue.setTextIsSelectable(true);
            codePanel.addView(plate, plateLayout);
            codePanel.addView(codeValue, new LinearLayout.LayoutParams(-1, -2));
            spaced(codePanel, button("Copier le code", false, () -> {
                ClipboardManager clipboard = getSystemService(ClipboardManager.class);
                clipboard.setPrimaryClip(ClipData.newPlainText("Code Amazon", deviceCode));
            }));
            spaced(codePanel, button("Ouvrir Amazon", true, () -> {
                try {
                    startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(verificationUrl)));
                } catch (ActivityNotFoundException error) {
                    setStatus(t("Ouvre cette page sur un autre appareil.") + " " + verificationUrl);
                }
            }));
            LinearLayout.LayoutParams panelLayout = new LinearLayout.LayoutParams(-1, -2);
            panelLayout.topMargin = dp(12);
            body.addView(codePanel, panelLayout);
        }
        showCodePanel(false);
        footer(message);
        refreshActions();
    }

    // Adds a control under the previous one, with a gap.
    private void spaced(LinearLayout parent, View view) {
        LinearLayout.LayoutParams layout = new LinearLayout.LayoutParams(-1, -2);
        if (parent.getChildCount() > 0) layout.topMargin = dp(10);
        parent.addView(view, layout);
    }

    // On a TV, before a code: the three steps of the sign-in, as on the Mac.
    private LinearLayout steps() {
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setBackground(card());
        panel.setPadding(dp(24), dp(20), dp(24), dp(20));
        TextView heading = text(t("Comment se connecter"), 20, INK);
        heading.setTypeface(Typeface.DEFAULT_BOLD);
        panel.addView(heading);
        String[] lines = {"Choisis le pays de ton compte Amazon, puis crée un code.",
                          "Scanne le QR code avec ton téléphone ou ouvre la page Amazon.",
                          "Saisis le code et confirme : ta bibliothèque Luna s’ouvre ici."};
        for (int i = 0; i < lines.length; i++) {
            LinearLayout row = new LinearLayout(this);
            row.setGravity(Gravity.CENTER_VERTICAL);
            TextView badge = text(String.valueOf(i + 1), 17, INK);
            badge.setTypeface(Typeface.DEFAULT_BOLD);
            badge.setGravity(Gravity.CENTER);
            badge.setBackground(TvUi.shape(BADGE, dp(18), 0, 0));
            row.addView(badge, new LinearLayout.LayoutParams(dp(36), dp(36)));
            LinearLayout.LayoutParams lineLayout = new LinearLayout.LayoutParams(0, -2, 1);
            lineLayout.leftMargin = dp(14);
            row.addView(text(t(lines[i]), 15, MUTED), lineLayout);
            LinearLayout.LayoutParams rowLayout = new LinearLayout.LayoutParams(-1, -2);
            rowLayout.topMargin = dp(16);
            panel.addView(row, rowLayout);
        }
        TextView note = text(t("Aucun mot de passe n’est saisi dans LunaONE."), 14, ACCENT);
        LinearLayout.LayoutParams noteLayout = new LinearLayout.LayoutParams(-1, -2);
        noteLayout.topMargin = dp(18);
        panel.addView(note, noteLayout);
        return panel;
    }

    private void showCatalog(String message) {
        screen = Screen.CATALOG;
        codePanel = null;
        actions.clear();
        library = new LibraryScreen(this, catalog, selectedGame, section, searchText, tv, nativeSimpleLibrary(),
            this::t, this::connectionAndBattery, new LibraryScreen.Actions() {
                @Override public void selection(int index) { selectedGame = index; }
                @Override public void play(int index) { startPlayer(index); }
                @Override public void section(int index) { openCatalog(index, false); }
                @Override public void search() { showSearch(); }
                @Override public void account() { showAccount(); }
                @Override public void settings() { videoSettings(); }
                @Override public void cancel() { cancelJob(); }
            });
        library.setStatus(t(message));
        setContentView(library);
        library.requestApplyInsets();
        refreshActions();
        if (exploredWaiting) scheduleExplored();
    }

    private void showAccount() {
        if (active != null) return;
        String detail = catalog.name;
        if (!catalog.plan.isEmpty()) detail += (detail.isEmpty() ? "" : "\n") + catalog.plan;
        new AlertDialog.Builder(this).setTitle(t("Compte")).setMessage(detail)
            .setNegativeButton(t("Annuler"), null)
            .setPositiveButton(t("Se déconnecter"), (dialog, choice) -> confirmSignOut()).show();
    }

    private void showSearch() {
        if (active != null || searchOverlay != null) return;
        boolean purple;
        try { purple = nativeVirtualKeyboard(); }
        catch (RuntimeException unavailable) { purple = false; }
        if (purple) showKeyboardSearch();
        else showSystemSearch();
    }

    // The purple keyboard of the games over the catalog: the controller, the
    // remote, a finger or a real keyboard type the search; Menu or OK on the
    // keyboard searches, and the games found are chosen with the controller.
    private void showKeyboardSearch() {
        searchButtons = searchHat = searchLeft = searchRight = searchX = searchY = 0;
        searchShown = null;
        nativeSearchKeyboard(true, searchText);
        FrameLayout overlay = new FrameLayout(this);
        overlay.setBackgroundColor(0x94000000);
        overlay.setClickable(true);
        overlay.setOnClickListener(view -> closeSearch());
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(24), dp(16), dp(24), dp(16));
        card.setClickable(true);
        android.graphics.drawable.GradientDrawable shape = new android.graphics.drawable.GradientDrawable();
        shape.setColor(0xff1a1530);
        shape.setCornerRadius(dp(20));
        shape.setStroke(Math.max(1, dp(1)), CARD_EDGE);
        card.setBackground(shape);
        TextView title = text(t("Rechercher un jeu"), 20, INK);
        title.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        card.addView(title);
        searchLine = text("", 18, INK);
        searchLine.setSingleLine(true);
        searchLine.setEllipsize(android.text.TextUtils.TruncateAt.START);
        android.graphics.drawable.GradientDrawable field = new android.graphics.drawable.GradientDrawable();
        field.setColor(0xff0b0916);
        field.setCornerRadius(dp(10));
        field.setStroke(Math.max(1, dp(2)), ACCENT);
        searchLine.setBackground(field);
        searchLine.setPadding(dp(14), dp(8), dp(14), dp(8));
        LinearLayout.LayoutParams lineLayout = new LinearLayout.LayoutParams(-1, -2);
        lineLayout.topMargin = dp(10);
        card.addView(searchLine, lineLayout);
        LinearLayout row = new LinearLayout(this);
        row.setGravity(android.view.Gravity.END);
        Button cancelButton = button("Annuler", false, this::closeSearch);
        Button searchButton = button("Rechercher", true, () -> submitSearch(searchShown == null ? "" : searchShown));
        // The controller types on the keyboard: these buttons are for a finger or the mouse.
        cancelButton.setFocusable(false);
        searchButton.setFocusable(false);
        row.addView(cancelButton);
        LinearLayout.LayoutParams searchLayout = new LinearLayout.LayoutParams(-2, -2);
        searchLayout.leftMargin = dp(12);
        row.addView(searchButton, searchLayout);
        LinearLayout.LayoutParams rowLayout = new LinearLayout.LayoutParams(-1, -2);
        rowLayout.topMargin = dp(12);
        card.addView(row, rowLayout);
        FrameLayout.LayoutParams cardLayout = new FrameLayout.LayoutParams(dp(520), -2,
            android.view.Gravity.TOP | android.view.Gravity.CENTER_HORIZONTAL);
        cardLayout.topMargin = dp(12);
        overlay.addView(card, cardLayout);
        GameKeyboardView keys = new GameKeyboardView(this, () -> controllerVendor);
        overlay.addView(keys, new FrameLayout.LayoutParams(-1, -1));
        searchOverlay = overlay;
        addContentView(overlay, new FrameLayout.LayoutParams(-1, -1));
        searchTick();
        overlay.postOnAnimation(searchFrame);
    }

    private void closeSearch() {
        if (searchOverlay == null) return;
        FrameLayout overlay = searchOverlay;
        searchOverlay = null;
        overlay.removeCallbacks(searchFrame);
        if (overlay.getParent() instanceof android.view.ViewGroup parent) parent.removeView(overlay);
        try { nativeSearchKeyboard(false, null); }
        catch (RuntimeException unavailable) { }
        if (library != null) library.requestFocus();
    }

    private void submitSearch(String typed) {
        String query = typed.trim();
        closeSearch();
        if (query.isEmpty() || active != null) return;
        begin("Recherche dans le catalogue Luna…", job -> nativeSearch(query, job), () -> searchText = query);
    }

    // Each frame and with each button: the keyboard reads the controller; the
    // card shows the search; Enter searches; closed, the search goes away once
    // the buttons are let go.
    private void searchTick() {
        if (searchOverlay == null) return;
        boolean capture;
        String[] state;
        try {
            capture = nativeSearchPad(searchButtons | searchHat, searchLeft, searchRight, searchX, searchY);
            state = nativeSearchPoll();
        } catch (RuntimeException unavailable) {
            closeSearch();
            return;
        }
        String typed = state[0];
        if (!typed.equals(searchShown)) {
            searchShown = typed;
            searchLine.setText(typed.isEmpty() ? t("Titre du jeu") : typed);
            searchLine.setTextColor(typed.isEmpty() ? MUTED : INK);
        }
        if ("1".equals(state[2])) submitSearch(typed);
        else if ("0".equals(state[1]) && !capture) closeSearch();
    }

    // A button of the controller or the remote, or a key of a real keyboard,
    // while the search is open: all of them go to the keyboard.
    private boolean searchKey(KeyEvent event) {
        int key = event.getKeyCode();
        boolean down = event.getAction() == KeyEvent.ACTION_DOWN, up = event.getAction() == KeyEvent.ACTION_UP;
        if (isAlphabeticKeyboard(event)) {
            if (key == KeyEvent.KEYCODE_ESCAPE) {
                if (up) closeSearch();
                return true;
            }
            String typed = null;
            if (key == KeyEvent.KEYCODE_DEL) typed = "Backspace";
            else if (key == KeyEvent.KEYCODE_ENTER || key == KeyEvent.KEYCODE_NUMPAD_ENTER) typed = "Enter";
            else if (buttonMask(key) == 0) {
                int character = event.getUnicodeChar();
                if (character > 0) typed = new String(Character.toChars(character));
            }
            if (typed != null) {
                if (down) {
                    try { nativeSearchType(typed); }
                    catch (RuntimeException unavailable) { }
                    searchTick();
                }
                return true;
            }
        }
        if (event.getDevice() != null && isGamepad(event)) controllerVendor = event.getDevice().getVendorId();
        int mask = buttonMask(key);
        // The remote: OK types the key, Back deletes (and closes once empty).
        if (key == KeyEvent.KEYCODE_DPAD_CENTER || key == KeyEvent.KEYCODE_ENTER ||
            key == KeyEvent.KEYCODE_NUMPAD_ENTER) mask = 0x1000;
        else if (key == KeyEvent.KEYCODE_BACK) mask = 0x2000;
        else if (key == KeyEvent.KEYCODE_MENU) mask = 0x0010;
        if (key == KeyEvent.KEYCODE_BUTTON_L2) searchLeft = down ? 255 : 0;
        else if (key == KeyEvent.KEYCODE_BUTTON_R2) searchRight = down ? 255 : 0;
        else if (mask == 0) return true;
        else if (down) searchButtons |= mask;
        else if (up) searchButtons &= ~mask;
        searchTick();
        return true;
    }

    // The system's keyboard, with the purple one turned off in the settings.
    private void showSystemSearch() {
        EditText input = new EditText(this);
        input.setSingleLine(true);
        input.setImeOptions(EditorInfo.IME_ACTION_SEARCH);
        input.setHint(t("Titre du jeu"));
        input.setText(searchText);
        input.setSelectAllOnFocus(true);
        FrameLayout holder = new FrameLayout(this);
        holder.setPadding(dp(24), 0, dp(24), 0);
        holder.addView(input, new FrameLayout.LayoutParams(-1, -2));
        AlertDialog dialog = new AlertDialog.Builder(this).setTitle(t("Rechercher un jeu"))
            .setView(holder).setNegativeButton(t("Annuler"), null)
            .setPositiveButton(t("Rechercher"), null).create();
        Runnable submit = () -> {
            String query = input.getText().toString().trim();
            if (query.isEmpty()) {
                input.setError(t("Saisis le titre d’un jeu."));
                return;
            }
            getSystemService(InputMethodManager.class).hideSoftInputFromWindow(input.getWindowToken(), 0);
            dialog.dismiss();
            begin("Recherche dans le catalogue Luna…", job -> nativeSearch(query, job), () -> searchText = query);
        };
        input.setOnEditorActionListener((view, id, event) -> {
            if (id != EditorInfo.IME_ACTION_SEARCH) return false;
            submit.run();
            return true;
        });
        dialog.setOnShowListener(ignored -> {
            dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(view -> submit.run());
            input.requestFocus();
        });
        dialog.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE);
        dialog.show();
    }

    private void showQr(String url) {
        byte[] cells = nativeQr(url);
        if (cells == null || cells.length == 0) return;
        int side = (int) Math.sqrt(cells.length);
        int scale = 5;
        int[] pixels = new int[side * side * scale * scale];
        for (int y = 0; y < side * scale; y++)
            for (int x = 0; x < side * scale; x++)
                pixels[y * side * scale + x] = cells[y / scale * side + x / scale] == 0 ? Color.WHITE : Color.BLACK;
        codeQr.setImageBitmap(Bitmap.createBitmap(pixels, side * scale, side * scale, Bitmap.Config.ARGB_8888));
    }

    private record Setting(String title, int selected, String[] values) {}

    // The screen's physical size and refresh rate, for the automatic video mode.
    private void reportDisplay() {
        try {
            android.view.Display.Mode mode = getWindowManager().getDefaultDisplay().getMode();
            nativeSetDisplay(mode.getPhysicalHeight(), Math.round(mode.getRefreshRate()));
        } catch (RuntimeException unavailable) {
            // The automatic mode then assumes a 1080p, 60 Hz screen.
        }
    }

    // The settings screen shared by every LunaONE client, over the current screen.
    private void videoSettings() {
        if (settingsScreen != null && settingsScreen.getParent() != null) return;
        settingsScreen = newSettingsScreen();
        addContentView(settingsScreen, new ViewGroup.LayoutParams(-1, -1));
        settingsScreen.requestFocus();
    }

    private SettingsScreen newSettingsScreen() {
        return new SettingsScreen(this, tv, this::t, new SettingsScreen.Source() {
            @Override public String[] choices() { return nativePlaybackChoices(Build.VERSION.SDK_INT >= 29); }
            @Override public String[] notes() { return nativeShortcutNotes(controllerVendor); }
            @Override public String[] account() {
                return catalog == null ? new String[0] : new String[]{catalog.name, catalog.plan};
            }
            @Override public String[] about() {
                String version = "";
                try { version = getPackageManager().getPackageInfo(getPackageName(), 0).versionName; }
                catch (android.content.pm.PackageManager.NameNotFoundException ignored) {}
                return new String[]{"LunaONE  V" + version, t("Crédit") + "  KazaR-RooT",
                    t("Projet non affilié à Amazon ni à Amazon Luna.")};
            }
            @Override public boolean signedIn() { return savedDevice; }
        }, new SettingsScreen.Actions() {
            @Override public void apply(int choice, int value) {
                try {
                    if (!nativeSelectPlaybackChoice(choice, value, Build.VERSION.SDK_INT >= 29))
                        setStatus("Impossible d’enregistrer les réglages vidéo.");
                    TvUi.textScale = nativeTextSize() / 100f;
                } catch (RuntimeException failure) {
                    setStatus(failure.getMessage());
                }
                controllerOptions = -1;
            }
            @Override public void checkUpdates() { checkForUpdates(); }
            @Override public void signOut() {
                closeSettings();
                confirmSignOut();
            }
            @Override public void close() { closeSettings(); }
        });
    }

    private void closeSettings() {
        if (settingsScreen == null) return;
        if (settingsScreen.getParent() instanceof ViewGroup parent) parent.removeView(settingsScreen);
        settingsScreen = null;
        // Language and library view may have changed.
        if (screen == Screen.CATALOG && active == null) showCatalog("");
        else if (screen == Screen.LOGIN && active == null) showLogin("");
    }

    private void checkForUpdates() {
        AlertDialog progress = new AlertDialog.Builder(this).setTitle(t("Vérifier les mises à jour"))
            .setMessage(t("Vérification des mises à jour…")).setNegativeButton(t("Annuler"), null).show();
        new Thread(() -> {
            String result;
            try {
                String version = getPackageManager().getPackageInfo(getPackageName(), 0).versionName;
                result = nativeCheckUpdates(version);
            } catch (Exception failure) {
                result = t("Impossible de vérifier les mises à jour sur GitHub.");
            }
            String message = result;
            String update = nativeUpdateVersion();
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed() || !progress.isShowing()) return;
                progress.dismiss();
                AlertDialog.Builder dialog = new AlertDialog.Builder(this).setTitle(t("Vérifier les mises à jour"))
                    .setMessage(message).setNegativeButton("OK", null);
                if (!update.isEmpty())
                    dialog.setPositiveButton(t("Installer la version {}").replace("{}", update), (shown, which) -> installUpdate());
                dialog.show();
            });
        }, "lunaone-updates").start();
    }

    // Downloads the APK checked against the release's SHA-256 list, then opens
    // Android's installer on it. Android asks to confirm, and to allow LunaONE
    // to install apps the first time; its last screen offers to open LunaONE.
    private void installUpdate() {
        AlertDialog progress = new AlertDialog.Builder(this).setTitle(t("Mise à jour de LunaONE"))
            .setMessage(t("Téléchargement de la mise à jour…") + "\n" + t("Android va te demander de confirmer la mise à jour."))
            .setCancelable(false).show();
        new Thread(() -> {
            java.io.File apk = UpdateProvider.file(this);
            java.io.File folder = apk.getParentFile();
            String error;
            if (folder == null || (!folder.isDirectory() && !folder.mkdirs())) {
                error = t("Impossible de télécharger la mise à jour.");
            } else {
                java.io.File[] old = folder.listFiles();
                if (old != null) for (java.io.File file : old) file.delete();
                error = nativeDownloadUpdate(apk.getPath());
            }
            String failure = error;
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed()) return;
                progress.dismiss();
                if (failure.isEmpty() && openInstaller()) return;
                new AlertDialog.Builder(this).setTitle(t("Mise à jour impossible"))
                    .setMessage(failure.isEmpty() ? t("Télécharge la nouvelle version sur GitHub.") : failure)
                    .setNegativeButton("OK", null)
                    .setPositiveButton(t("Versions GitHub"), (shown, which) -> openReleases()).show();
            });
        }, "lunaone-update-download").start();
    }

    @SuppressWarnings("deprecation")
    private boolean openInstaller() {
        Intent install = new Intent(Intent.ACTION_INSTALL_PACKAGE).setDataAndType(UpdateProvider.uri(), UpdateProvider.TYPE)
            .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_ACTIVITY_NEW_TASK);
        try {
            startActivity(install);
            return true;
        } catch (ActivityNotFoundException missing) {
            try {
                startActivity(new Intent(Intent.ACTION_VIEW).setDataAndType(UpdateProvider.uri(), UpdateProvider.TYPE)
                    .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_ACTIVITY_NEW_TASK));
                return true;
            } catch (ActivityNotFoundException alsoMissing) {
                return false;
            }
        }
    }

    private void openReleases() {
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse("https://github.com/kazar-root/LunaONE/releases")));
        } catch (ActivityNotFoundException ignored) {
            // No browser, as on some TVs: the dialog already said where to look.
        }
    }

    @SuppressWarnings("deprecation")
    private String connectionAndBattery() {
        StringBuilder details = new StringBuilder();
        var manager = getSystemService(ConnectivityManager.class);
        var activeNetwork = manager.getActiveNetwork();
        var capabilities = activeNetwork == null ? null : manager.getNetworkCapabilities(activeNetwork);
        if (capabilities != null) {
            if (capabilities.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)) details.append(" · LAN");
            else if (capabilities.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) details.append(" · Wi-Fi");
            else if (capabilities.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR)) {
                var line = manager.getActiveNetworkInfo();
                details.append(line != null && line.getSubtype() == TelephonyManager.NETWORK_TYPE_NR ? " · 5G" : " · Mobile");
            }
        }
        if (!tv) {
            int battery = getSystemService(BatteryManager.class).getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY);
            if (battery >= 0 && battery <= 100) details.append(" · ").append(battery).append('%');
        }
        return details.toString();
    }

    private void openCatalog(int category, boolean explore) {
        if (active != null) return;
        begin(explore ? "Exploration du catalogue Luna…" : "Chargement du catalogue…",
            job -> nativeCatalog(job, category, explore), () -> {
                section = category;
                searchText = "";
            });
    }

    private void confirmSignOut() {
        if (active != null) return;
        new AlertDialog.Builder(this).setMessage(t("Déconnecter ce compte de LunaONE ?"))
            .setNegativeButton(t("Annuler"), null)
            .setPositiveButton(t("Se déconnecter"), (dialog, which) -> begin("Déconnexion…", job -> {
                nativeSignOut();
                return null;
            })).show();
    }

    private void begin(String message, Operation operation) {
        begin(message, operation, () -> {});
    }

    private void begin(String message, Operation operation, Runnable applySelection) {
        if (active != null) return;
        Job job = new Job(screen);
        active = job;
        setStatus(message);
        refreshActions();
        ENGINE.execute(() -> {
            String[] result = null;
            String error = "";
            boolean registered = savedDevice;
            try {
                result = operation.run(job);
            } catch (RuntimeException failure) {
                if (!job.cancelled) error = failure.getMessage();
            }
            try {
                registered = nativeHasRegistration();
            } catch (RuntimeException failure) {
                if (error.isEmpty()) error = failure.getMessage();
            }
            String[] items = result;
            String detail = error;
            boolean persisted = registered;
            runOnUiThread(() -> {
                if (active != job || destroyed) return;
                active = null;
                savedDevice = persisted;
                deviceCode = "";
                verificationUrl = "";
                if (items != null) {
                    catalog = new LibraryScreen.Content(items);
                    applySelection.run();
                    selectedGame = 0;
                    showCatalog(detail);
                } else if (screen == Screen.CATALOG && savedDevice) {
                    setStatus(job.cancelled ? "Opération annulée." : detail);
                    refreshActions();
                } else {
                    catalog = null;
                    library = null;
                    section = ALL_GAMES;
                    searchText = "";
                    showLogin(job.cancelled ? "Opération annulée." : detail);
                }
            });
        });
    }

    private void cancelJob() {
        if (active == null) return;
        active.cancelled = true;
        if (codePanel != null) showCodePanel(false);
        setStatus("Annulation…");
        refreshActions();
    }

    private void refreshActions() {
        if (screen == Screen.CATALOG) {
            library.setBusy(active != null, active != null && active.cancelled);
            return;
        }
        boolean available = active == null;
        for (View action : actions) action.setEnabled(available);
        cancel.setVisibility(available ? View.GONE : View.VISIBLE);
        cancel.setEnabled(!available && !active.cancelled);
        if (tv) {
            View focus = available ? preferredFocus : cancel;
            if (focus != null && focus.isEnabled()) {
                focus.requestFocus();
            }
        }
    }

    private void setStatus(String value) {
        if (screen == Screen.CATALOG) {
            library.setStatus(t(value));
            return;
        }
        if (screen == Screen.PLAYER && loadingScreen != null) {
            if (value.isEmpty()) {
                stopLoadingPulse();
                loadingScreen.setVisibility(View.GONE);
                launchConfirm = null;
                if (touchPad != null) touchPad.setVisibility(View.VISIBLE);
                return;
            }
            if (loadingScreen.getVisibility() == View.GONE) return;
            int stage = value.equals("WebRTC completed") ? 3 :
                value.startsWith("Requesting a Luna") || value.startsWith("Luna queue") ||
                value.startsWith("Connecting to Luna") || value.startsWith("WebRTC ") ? 2 : 1;
            loadingStage = Math.max(loadingStage, stage);
            if (value.startsWith("Luna queue position ")) {
                status.setText(t("Position dans la file") + "  " + value.substring("Luna queue position ".length()));
            } else {
                String[] states = {"Préparation du flux…", "Connexion au serveur Luna…", "Synchronisation de l’image…"};
                status.setText(t(states[loadingStage - 1]));
            }
            return;
        }
        status.setText(t(value));
    }

    private void startLoadingPulse() {
        for (int i = 0; i < loadingSteps.length; ++i)
            loadingSteps[i].setAlpha(i == 0 ? 1f : 0.23f);
        if (!android.animation.ValueAnimator.areAnimatorsEnabled()) return;

        loadingPulse = android.animation.ValueAnimator.ofFloat(0f, 3f);
        loadingPulse.setDuration(600);
        loadingPulse.setInterpolator(new android.view.animation.LinearInterpolator());
        loadingPulse.setRepeatCount(android.animation.ValueAnimator.INFINITE);
        loadingPulse.addUpdateListener(animation -> {
            int active = (int) (float) animation.getAnimatedValue() % loadingSteps.length;
            for (int i = 0; i < loadingSteps.length; ++i)
                loadingSteps[i].setAlpha(i == active ? 1f : 0.23f);
        });
        loadingPulse.start();
    }

    private void stopLoadingPulse() {
        if (loadingPulse == null) return;
        loadingPulse.cancel();
        loadingPulse = null;
    }

    private FrameLayout launchScreen(LibraryScreen.Content.Game game) {
        FrameLayout screen = new FrameLayout(this);
        screen.setBackgroundColor(0xff100d1d);
        ImageView logo = new ImageView(this);
        logo.setImageResource(R.drawable.luna_icon);
        FrameLayout.LayoutParams logoSize = new FrameLayout.LayoutParams(dp(48), dp(48), Gravity.TOP | Gravity.START);
        logoSize.setMarginStart(dp(tv ? 40 : 16));
        logoSize.topMargin = dp(tv ? 20 : 12);
        screen.addView(logo, logoSize);

        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setGravity(Gravity.CENTER_HORIZONTAL);
        ImageView cover = new ImageView(this);
        cover.setScaleType(ImageView.ScaleType.CENTER_CROP);
        cover.setContentDescription(game.title());
        cover.setBackground(TvUi.shape(0xff251939, dp(12), 0, 0));
        cover.setClipToOutline(true);
        content.addView(cover, new LinearLayout.LayoutParams(dp(tv ? 144 : 105), dp(tv ? 192 : 140)));
        Artwork.show(cover, game.cover());
        status = text(t("Préparation du flux…"), tv ? 22 : 16, Color.WHITE);
        status.setGravity(Gravity.CENTER);
        status.setPadding(dp(12), dp(15), dp(12), dp(12));
        content.addView(status);
        LinearLayout squares = new LinearLayout(this);
        for (int i = 0; i < loadingSteps.length; ++i) {
            View square = new View(this);
            square.setBackground(TvUi.shape(Color.WHITE, dp(2), 0, 0));
            LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(dp(11), dp(11));
            size.setMargins(dp(5), 0, dp(5), 0);
            squares.addView(square, size);
            loadingSteps[i] = square;
        }
        content.addView(squares, new LinearLayout.LayoutParams(-2, -2));
        screen.addView(content, new FrameLayout.LayoutParams(-1, -2, Gravity.CENTER));
        // Bottom right: back to the catalog before the game starts, after a
        // confirmation. Not selected at first: an arrow selects it.
        launchCancel = launchButton(t("Annuler le lancement du jeu"), this::showLaunchConfirm);
        launchConfirm = null;
        FrameLayout.LayoutParams position = new FrameLayout.LayoutParams(-2, dp(48), Gravity.BOTTOM | Gravity.END);
        position.setMarginEnd(dp(tv ? 44 : 16));
        position.bottomMargin = dp(tv ? 32 : 16);
        screen.addView(launchCancel, position);
        loadingStage = 1;
        return screen;
    }

    private Button launchButton(String label, Runnable action) {
        Button view = new Button(this);
        view.setText(label);
        view.setAllCaps(false);
        view.setTextColor(Color.WHITE);
        view.setTextSize((tv ? 17 : 15) * TvUi.textScale);
        view.setTypeface(Typeface.DEFAULT_BOLD);
        view.setStateListAnimator(null);
        view.setPadding(dp(22), 0, dp(22), 0);
        view.setFocusable(true);
        android.graphics.drawable.StateListDrawable look = new android.graphics.drawable.StateListDrawable();
        look.addState(new int[]{android.R.attr.state_focused}, TvUi.shape(0x55aa88ff, dp(24), dp(3), 0xffaa88ff));
        look.addState(new int[]{android.R.attr.state_pressed}, TvUi.shape(0x55aa88ff, dp(24), dp(3), 0xffaa88ff));
        look.addState(new int[]{}, TvUi.shape(0xe818142b, dp(24), dp(1), 0x867d718e));
        view.setBackground(look);
        view.setOnClickListener(clicked -> action.run());
        return view;
    }

    // « Annuler le lancement du jeu — Êtes-vous sûr ? » Non (selected) / Oui
    // over the loading screen.
    private void showLaunchConfirm() {
        if (loadingScreen == null || launchConfirm != null || active == null || active.cancelled) return;
        FrameLayout shade = new FrameLayout(this);
        shade.setBackgroundColor(0xa6000000);
        shade.setClickable(true);
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setGravity(Gravity.CENTER_HORIZONTAL);
        panel.setPadding(dp(36), dp(28), dp(36), dp(26));
        panel.setBackground(TvUi.shape(0xf218142b, dp(22), dp(1), 0x867d718e));
        TextView title = text(t("Annuler le lancement du jeu"), tv ? 22 : 18, Color.WHITE);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setGravity(Gravity.CENTER);
        panel.addView(title, new LinearLayout.LayoutParams(-2, -2));
        TextView question = text(t("Êtes-vous sûr ?"), tv ? 18 : 15, 0xffc7bdd4);
        question.setGravity(Gravity.CENTER);
        LinearLayout.LayoutParams below = new LinearLayout.LayoutParams(-2, -2);
        below.topMargin = dp(8);
        panel.addView(question, below);
        LinearLayout choices = new LinearLayout(this);
        choices.setGravity(Gravity.CENTER);
        Button no = launchButton(t("Non"), this::hideLaunchConfirm);
        Button yes = launchButton(t("Oui"), this::stopPlayer);
        LinearLayout.LayoutParams left = new LinearLayout.LayoutParams(dp(150), dp(48));
        left.setMarginEnd(dp(18));
        choices.addView(no, left);
        choices.addView(yes, new LinearLayout.LayoutParams(dp(150), dp(48)));
        LinearLayout.LayoutParams row = new LinearLayout.LayoutParams(-2, -2);
        row.topMargin = dp(22);
        panel.addView(choices, row);
        shade.addView(panel, new FrameLayout.LayoutParams(-2, -2, Gravity.CENTER));
        loadingScreen.addView(shade, new FrameLayout.LayoutParams(-1, -1));
        launchConfirm = shade;
        if (launchCancel != null) launchCancel.setFocusable(false);
        no.requestFocus();
    }

    private void hideLaunchConfirm() {
        if (launchConfirm == null) return;
        if (launchConfirm.getParent() instanceof ViewGroup parent) parent.removeView(launchConfirm);
        launchConfirm = null;
        if (launchCancel != null) {
            launchCancel.setFocusable(true);
            launchCancel.requestFocus();
        }
    }

    private void startPlayer(int index) {
        if (active != null || index < 0 || index >= catalog.games.size()) return;
        selectedGame = index;
        screen = Screen.PLAYER;
        surfaceStarted = false;
        Job job = new Job(Screen.PLAYER);
        active = job;
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        hideSystemBars();
        if (!tv) setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
        // Ask the TV for its game mode (ALLM over HDMI): its picture processing
        // otherwise adds several frames between a button press and the screen.
        if (Build.VERSION.SDK_INT >= 30) getWindow().setPreferMinimalPostProcessing(true);
        holdWifi(true);
        gamepadId = -1;
        getSystemService(android.hardware.input.InputManager.class).registerInputDeviceListener(controllers, null);
        FrameLayout player = new FrameLayout(this);
        player.setBackgroundColor(Color.BLACK);
        SurfaceView picture = new SurfaceView(this);
        player.addView(picture, new FrameLayout.LayoutParams(-1, -1));
        player.addOnLayoutChangeListener((view, l, t, r, b, oldL, oldT, oldR, oldB) -> {
            if (r <= l || b <= t) return;
            int width = Math.min(r - l, (b - t) * 16 / 9);
            int height = width * 9 / 16;
            ViewGroup.LayoutParams current = picture.getLayoutParams();
            if (current.width != width || current.height != height)
                picture.setLayoutParams(new FrameLayout.LayoutParams(width, height, Gravity.CENTER));
        });
        loadingScreen = launchScreen(catalog.games.get(index));
        player.addView(loadingScreen, new FrameLayout.LayoutParams(-1, -1));
        hud = text("", tv ? 19 : 15, Color.WHITE);
        hud.setSingleLine(true);
        hud.setPadding(dp(10), dp(6), dp(10), dp(6));
        hud.setBackground(TvUi.shape(0xc421183f, dp(8), 0, 0));
        hud.setVisibility(View.GONE);
        FrameLayout.LayoutParams hudPosition = new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.END);
        hudPosition.setMarginEnd(dp(tv ? 44 : 12));
        hudPosition.topMargin = dp(tv ? 24 : 10);
        player.addView(hud, hudPosition);
        int[] touch = touchScreen() ? TouchGamepadView.nativePreferences() : new int[]{0, 0};
        // Turned off in the settings, nothing of the on-screen controller shows,
        // not even its show/hide button, which holds for this game only.
        if (touch[0] != 0) {
            touchWanted = true;
            TouchGamepadView.nativeConfigure();
            touchPad = new TouchGamepadView(this, new TouchGamepadView.Listener() {
                @Override public void toggled(boolean visible) { touchWanted = visible; }
                // Done in the editor shows the controller again, unless a controller is in hand.
                @Override public void edited() {
                    touchWanted = true;
                    if (touchPad != null) touchPad.setControlsVisible(!controllerConnected());
                }
            });
            touchPad.setOpacity(touch[1] / 100f);
            touchPad.setControlsVisible(!controllerConnected());
            // Shown with the picture, so that it leaves the launch screen's buttons free.
            touchPad.setVisibility(View.GONE);
            player.addView(touchPad, new FrameLayout.LayoutParams(-1, -1));
        }
        // The on-screen keyboard (View + Menu) over everything else.
        gameKeyboard = new GameKeyboardView(this, () -> controllerVendor);
        player.addView(gameKeyboard, new FrameLayout.LayoutParams(-1, -1));
        picture.getHolder().addCallback(new SurfaceHolder.Callback() {
            @Override public void surfaceCreated(SurfaceHolder holder) {
                if (active != job || job.cancelled || surfaceStarted) return;
                surfaceStarted = true;
                Surface surface = holder.getSurface();
                ENGINE.execute(() -> {
                    String error = "";
                    try {
                        if (!job.cancelled) nativePlay(index, surface, job, Build.VERSION.SDK_INT >= 29);
                    } catch (RuntimeException failure) {
                        if (!job.cancelled) error = failure.getMessage();
                    }
                    String detail = error;
                    runOnUiThread(() -> finishPlayer(job, detail));
                });
            }
            @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {}
            @Override public void surfaceDestroyed(SurfaceHolder holder) {
                if (active == job) stopPlayer();
            }
        });
        setContentView(player);
        player.setFocusableInTouchMode(true);
        player.requestFocus();
        // A mouse: its movements, buttons and wheel go to the game, captured
        // when the game asks for movements only.
        playerView = player;
        gamePicture = picture;
        mouseButtons = 0;
        mouseX = mouseY = Float.NaN;
        mouseRestX = mouseRestY = 0;
        player.setOnCapturedPointerListener((view, event) -> capturedMouse(event));
        cursorRevision = -1;
        cursorShown = -1;
        gameCursor = null;
        gameCursorSent = false;
        player.postDelayed(pointerCheck, 100);
        // Android batches stick movements until the next display refresh.
        // Deliver them as they arrive while the focused player is shown.
        if (Build.VERSION.SDK_INT >= 30)
            player.requestUnbufferedDispatch(InputDevice.SOURCE_CLASS_JOYSTICK);
        startLoadingPulse();
    }

    // Wi-Fi power saving holds packets for tens of milliseconds and loses some:
    // on the TV this showed as ~35 repaired packets a second and audio gaps.
    // Low-latency mode turns it off while the game is in the foreground.
    @SuppressWarnings("deprecation")
    private void holdWifi(boolean hold) {
        try {
            if (hold && wifiLock == null) {
                WifiManager wifi = (WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE);
                if (wifi == null) return;
                wifiLock = wifi.createWifiLock(Build.VERSION.SDK_INT >= 29 ?
                    WifiManager.WIFI_MODE_FULL_LOW_LATENCY : WifiManager.WIFI_MODE_FULL_HIGH_PERF, "LunaONE:stream");
                wifiLock.setReferenceCounted(false);
                wifiLock.acquire();
            } else if (!hold && wifiLock != null) {
                if (wifiLock.isHeld()) wifiLock.release();
                wifiLock = null;
            }
        } catch (RuntimeException unavailable) {
            wifiLock = null;
        }
    }

    private void stopPlayer() {
        Job job = active;
        if (job == null || job.screen != Screen.PLAYER || job.cancelled) return;
        job.cancelled = true;
        setStatus("Fermeture de la partie…");
        if (!surfaceStarted) finishPlayer(job, "");
    }

    private void finishPlayer(Job job, String error) {
        if (active != job || destroyed) return;
        active = null;
        stopLoadingPulse();
        loadingScreen = null;
        launchCancel = null;
        launchConfirm = null;
        gamepadId = -1;
        leftTriggerKey = rightTriggerKey = false;
        buttons = hatButtons = left = right = lx = ly = rx = ry = 0;
        if (touchPad != null) {
            TouchGamepadView.nativeReset();
            touchPad = null;
        }
        nativeInput(0, 0, 0, 0, 0, 0, 0);
        if (playerView != null) {
            playerView.removeCallbacks(pointerCheck);
            if (playerView.hasPointerCapture()) playerView.releasePointerCapture();
        }
        playerView = null;
        gamePicture = null;
        gameKeyboard = null;
        mouseButtons = 0;
        getSystemService(android.hardware.input.InputManager.class).unregisterInputDeviceListener(controllers);
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (Build.VERSION.SDK_INT >= 30) getWindow().setPreferMinimalPostProcessing(false);
        holdWifi(false);
        hideSystemBars();
        if (!tv) setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED);
        showCatalog(error.isEmpty() ? "Partie fermée." : error);
    }

    // « Intervertir A/B » also applies to LunaONE's screens: A confirms and B
    // goes back unless the option swaps them.
    private KeyEvent swapFaceButtons(KeyEvent event) {
        int key = event.getKeyCode();
        if (key != KeyEvent.KEYCODE_BUTTON_A && key != KeyEvent.KEYCODE_BUTTON_B) return event;
        if (controllerOptions < 0) {
            try { controllerOptions = nativeControllerOptions(); }
            catch (RuntimeException unavailable) { controllerOptions = 0; }
        }
        if ((controllerOptions & 1) == 0) return event;
        int swapped = key == KeyEvent.KEYCODE_BUTTON_A ? KeyEvent.KEYCODE_BUTTON_B : KeyEvent.KEYCODE_BUTTON_A;
        return new KeyEvent(event.getDownTime(), event.getEventTime(), event.getAction(), swapped, event.getRepeatCount(),
            event.getMetaState(), event.getDeviceId(), event.getScanCode(), event.getFlags(), event.getSource());
    }

    // View + Menu in the catalog, once both are let go, opens the search with
    // the purple keyboard.
    private void catalogChord() {
        if (chordView && chordMenu) {
            chordHeld = true;
        } else if (chordHeld && !chordView && !chordMenu) {
            chordHeld = false;
            if (screen == Screen.CATALOG && active == null && searchOverlay == null && nativeVirtualKeyboard()) showSearch();
        }
    }

    // A pad Android has no layout for (a cheap USB retro pad) sends BUTTON_1 to
    // BUTTON_12, numbered as on a PC: 1 top, 2 right, 3 bottom, 4 left, 5 / 6
    // L1 / R1, 7 / 8 L2 / R2, 9 Select, 10 Start, 11 / 12 L3 / R3. A pad whose
    // Select is a Back key: it is Select (View), as on the other pads, and not
    // the remote's Back. The Back that Android adds for an unused B (a
    // fallback) stays Back.
    private static KeyEvent standardPadKey(KeyEvent event) {
        if (!isGamepad(event)) return event;
        int mapped;
        switch (event.getKeyCode()) {
            case KeyEvent.KEYCODE_BUTTON_1: mapped = KeyEvent.KEYCODE_BUTTON_Y; break;
            case KeyEvent.KEYCODE_BUTTON_2: mapped = KeyEvent.KEYCODE_BUTTON_B; break;
            case KeyEvent.KEYCODE_BUTTON_3: mapped = KeyEvent.KEYCODE_BUTTON_A; break;
            case KeyEvent.KEYCODE_BUTTON_4: mapped = KeyEvent.KEYCODE_BUTTON_X; break;
            case KeyEvent.KEYCODE_BUTTON_5: mapped = KeyEvent.KEYCODE_BUTTON_L1; break;
            case KeyEvent.KEYCODE_BUTTON_6: mapped = KeyEvent.KEYCODE_BUTTON_R1; break;
            case KeyEvent.KEYCODE_BUTTON_7: mapped = KeyEvent.KEYCODE_BUTTON_L2; break;
            case KeyEvent.KEYCODE_BUTTON_8: mapped = KeyEvent.KEYCODE_BUTTON_R2; break;
            case KeyEvent.KEYCODE_BUTTON_9: mapped = KeyEvent.KEYCODE_BUTTON_SELECT; break;
            case KeyEvent.KEYCODE_BUTTON_10: mapped = KeyEvent.KEYCODE_BUTTON_START; break;
            case KeyEvent.KEYCODE_BUTTON_11: mapped = KeyEvent.KEYCODE_BUTTON_THUMBL; break;
            case KeyEvent.KEYCODE_BUTTON_12: mapped = KeyEvent.KEYCODE_BUTTON_THUMBR; break;
            case KeyEvent.KEYCODE_BACK: {
                InputDevice device = event.getDevice();
                boolean pad = device != null &&
                    (device.getSources() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
                mapped = pad && (event.getFlags() & KeyEvent.FLAG_FALLBACK) == 0 ? KeyEvent.KEYCODE_BUTTON_SELECT : 0;
                break;
            }
            default: mapped = 0;
        }
        if (mapped == 0) return event;
        return new KeyEvent(event.getDownTime(), event.getEventTime(), event.getAction(), mapped,
            event.getRepeatCount(), event.getMetaState(), event.getDeviceId(), event.getScanCode(),
            event.getFlags(), event.getSource());
    }

    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        event = standardPadKey(event);
        // While the game loads: an arrow selects « Annuler le lancement du
        // jeu », OK or A presses the selected button. B or Back asks
        // « Êtes-vous sûr ? », and in that question means Non.
        if (screen == Screen.PLAYER && loadingScreen != null && loadingScreen.getVisibility() == View.VISIBLE) {
            int key = event.getKeyCode();
            boolean down = event.getAction() == KeyEvent.ACTION_DOWN, up = event.getAction() == KeyEvent.ACTION_UP;
            View focused = getCurrentFocus() instanceof Button button && button.isFocusable() ? button : null;
            if (key == KeyEvent.KEYCODE_DPAD_CENTER || key == KeyEvent.KEYCODE_ENTER || key == KeyEvent.KEYCODE_BUTTON_A ||
                key == KeyEvent.KEYCODE_NUMPAD_ENTER) {
                if (focused == null) {
                    if (up && launchCancel != null) launchCancel.requestFocus();
                } else if (down) {
                    focused.setPressed(true);
                } else if (up) {
                    focused.setPressed(false);
                    focused.performClick();
                }
                return true;
            }
            if (key == KeyEvent.KEYCODE_BUTTON_B || key == KeyEvent.KEYCODE_BACK || key == KeyEvent.KEYCODE_ESCAPE) {
                if (up) {
                    if (launchConfirm != null) hideLaunchConfirm();
                    else showLaunchConfirm();
                }
                return true;
            }
            if (key == KeyEvent.KEYCODE_DPAD_UP || key == KeyEvent.KEYCODE_DPAD_DOWN ||
                key == KeyEvent.KEYCODE_DPAD_LEFT || key == KeyEvent.KEYCODE_DPAD_RIGHT) {
                if (down) launchArrow(key);
                return true;
            }
        }
        // The mouse's back button, or a right click Android turned into Back:
        // in the game it is the mouse's, never « leave the game ».
        if (event.getKeyCode() == KeyEvent.KEYCODE_BACK && mouseInGame() &&
            (event.getSource() & InputDevice.SOURCE_MOUSE) == InputDevice.SOURCE_MOUSE) return true;
        // A keyboard during a game: its keys go to the session, which makes
        // it a controller (arrows, ZQSD, Space…) or sends them as keys.
        if (screen == Screen.PLAYER && isAlphabeticKeyboard(event) &&
            (loadingScreen == null || loadingScreen.getVisibility() != View.VISIBLE)) {
            String name = keyName(event);
            if (name != null && event.getRepeatCount() == 0 &&
                (event.getAction() == KeyEvent.ACTION_DOWN || event.getAction() == KeyEvent.ACTION_UP)) {
                try { nativeKey(name, keyLocation(event), event.getAction() == KeyEvent.ACTION_DOWN); }
                catch (RuntimeException unavailable) { }
            }
            if (name != null) return true;
        }
        if (screen != Screen.PLAYER) event = swapFaceButtons(event);
        if (searchOverlay != null) {
            if (screen == Screen.CATALOG && active == null) return searchKey(event);
            closeSearch();
        }
        if (settingsScreen != null) {
            if (settingsScreen.getParent() == null) settingsScreen = null;
            else if (settingsScreen.handleKey(event)) return true;
        }
        if (screen == Screen.CATALOG && event.getDevice() != null && isGamepad(event)) {
            controllerVendor = event.getDevice().getVendorId();
            boolean down = event.getAction() == KeyEvent.ACTION_DOWN;
            switch (event.getKeyCode()) {
                case KeyEvent.KEYCODE_BUTTON_SELECT -> chordView = down;
                case KeyEvent.KEYCODE_BUTTON_START -> chordMenu = down;
                default -> { return super.dispatchKeyEvent(event); }
            }
            catalogChord();
            return true;
        }
        if (screen == Screen.PLAYER && tv && (event.getKeyCode() == KeyEvent.KEYCODE_BACK ||
            event.getKeyCode() == KeyEvent.KEYCODE_ESCAPE)) {
            if (event.getAction() == KeyEvent.ACTION_UP) stopPlayer();
            return true;
        }
        if (screen == Screen.PLAYER && (tv ? isGamepad(event) :
            (event.getSource() & (InputDevice.SOURCE_GAMEPAD | InputDevice.SOURCE_DPAD)) != 0)) {
            int key = event.getKeyCode();
            if (key == KeyEvent.KEYCODE_BUTTON_L2 || key == KeyEvent.KEYCODE_BUTTON_R2) {
                if (!acceptController(event.getDevice(), event.getAction() == KeyEvent.ACTION_DOWN)) return true;
                boolean down = event.getAction() == KeyEvent.ACTION_DOWN;
                if (key == KeyEvent.KEYCODE_BUTTON_L2) leftTriggerKey = down;
                else rightTriggerKey = down;
                sendInput();
                return true;
            }
            int mapped = buttonMask(key);
            if (mapped != 0) {
                if (!acceptController(event.getDevice(), event.getAction() == KeyEvent.ACTION_DOWN)) return true;
                if (event.getAction() == KeyEvent.ACTION_DOWN) buttons |= mapped;
                else if (event.getAction() == KeyEvent.ACTION_UP) buttons &= ~mapped;
                sendInput();
                return true;
            }
        }
        return super.dispatchKeyEvent(event);
    }

    // On the launch screen, an arrow selects « Annuler le lancement du jeu »,
    // then moves between Non and Oui: from a remote, a keyboard, or a
    // controller's D-pad and left stick (dispatchGenericMotionEvent).
    private void launchArrow(int key) {
        View focused = getCurrentFocus() instanceof Button button && button.isFocusable() ? button : null;
        if (focused == null) {
            if (launchCancel != null && launchConfirm == null) launchCancel.requestFocus();
            else if (launchConfirm != null) launchConfirm.requestFocus();
        } else if (launchConfirm != null && (key == KeyEvent.KEYCODE_DPAD_LEFT || key == KeyEvent.KEYCODE_DPAD_RIGHT)) {
            View next = focused.focusSearch(key == KeyEvent.KEYCODE_DPAD_LEFT ? View.FOCUS_LEFT : View.FOCUS_RIGHT);
            if (next instanceof Button) next.requestFocus();
        }
    }

    private int launchDirection;

    private static boolean isAlphabeticKeyboard(KeyEvent event) {
        InputDevice device = event.getDevice();
        return device != null && !device.isVirtual() && device.getKeyboardType() == InputDevice.KEYBOARD_TYPE_ALPHABETIC &&
               !isGamepad(event);
    }

    // The key as a browser's KeyboardEvent.key. The letters of the W A S D, Q
    // and E places and the number row go by place, as on a US keyboard, as
    // games expect; X and Y by their label.
    private static String keyName(KeyEvent event) {
        int code = event.getKeyCode();
        if (code >= KeyEvent.KEYCODE_F1 && code <= KeyEvent.KEYCODE_F12) return "F" + (code - KeyEvent.KEYCODE_F1 + 1);
        if (code >= KeyEvent.KEYCODE_NUMPAD_0 && code <= KeyEvent.KEYCODE_NUMPAD_9)
            return String.valueOf(code - KeyEvent.KEYCODE_NUMPAD_0);
        switch (code) {
            case KeyEvent.KEYCODE_DPAD_UP: return "ArrowUp";
            case KeyEvent.KEYCODE_DPAD_DOWN: return "ArrowDown";
            case KeyEvent.KEYCODE_DPAD_LEFT: return "ArrowLeft";
            case KeyEvent.KEYCODE_DPAD_RIGHT: return "ArrowRight";
            case KeyEvent.KEYCODE_SPACE: return " ";
            case KeyEvent.KEYCODE_ENTER: case KeyEvent.KEYCODE_NUMPAD_ENTER: return "Enter";
            case KeyEvent.KEYCODE_ESCAPE: return "Escape";
            case KeyEvent.KEYCODE_DEL: return "Backspace";
            case KeyEvent.KEYCODE_TAB: return "Tab";
            // What a PC game also uses: modifiers, editing and paging keys.
            case KeyEvent.KEYCODE_SHIFT_LEFT: case KeyEvent.KEYCODE_SHIFT_RIGHT: return "Shift";
            case KeyEvent.KEYCODE_CTRL_LEFT: case KeyEvent.KEYCODE_CTRL_RIGHT: return "Control";
            case KeyEvent.KEYCODE_ALT_LEFT: case KeyEvent.KEYCODE_ALT_RIGHT: return "Alt";
            case KeyEvent.KEYCODE_META_LEFT: case KeyEvent.KEYCODE_META_RIGHT: return "Meta";
            case KeyEvent.KEYCODE_CAPS_LOCK: return "CapsLock";
            case KeyEvent.KEYCODE_FORWARD_DEL: return "Delete";
            case KeyEvent.KEYCODE_INSERT: return "Insert";
            case KeyEvent.KEYCODE_MOVE_HOME: return "Home";
            case KeyEvent.KEYCODE_MOVE_END: return "End";
            case KeyEvent.KEYCODE_PAGE_UP: return "PageUp";
            case KeyEvent.KEYCODE_PAGE_DOWN: return "PageDown";
            case KeyEvent.KEYCODE_NUMPAD_DOT: return ".";
            case KeyEvent.KEYCODE_NUMPAD_ADD: return "+";
            case KeyEvent.KEYCODE_NUMPAD_SUBTRACT: return "-";
            case KeyEvent.KEYCODE_NUMPAD_MULTIPLY: return "*";
            case KeyEvent.KEYCODE_NUMPAD_DIVIDE: return "/";
            case KeyEvent.KEYCODE_NUMPAD_EQUALS: return "=";
            default: break;
        }
        switch (event.getScanCode()) {
            case 2: return "1";
            case 3: return "2";
            case 4: return "3";
            case 16: return "q";
            case 17: return "w";
            case 18: return "e";
            case 30: return "a";
            case 31: return "s";
            case 32: return "d";
            default: break;
        }
        int character = event.getUnicodeChar(0);
        if (character >= 0x20 && character != 0x7f && Character.isBmpCodePoint(character))
            return String.valueOf((char) Character.toLowerCase(character));
        return null;
    }

    // Where the key sits, as KeyboardEvent.location: left or right of a pair
    // of modifiers, or on the keypad.
    private static int keyLocation(KeyEvent event) {
        switch (event.getKeyCode()) {
            case KeyEvent.KEYCODE_SHIFT_LEFT: case KeyEvent.KEYCODE_CTRL_LEFT:
            case KeyEvent.KEYCODE_ALT_LEFT: case KeyEvent.KEYCODE_META_LEFT: return 1;
            case KeyEvent.KEYCODE_SHIFT_RIGHT: case KeyEvent.KEYCODE_CTRL_RIGHT:
            case KeyEvent.KEYCODE_ALT_RIGHT: case KeyEvent.KEYCODE_META_RIGHT: return 2;
            case KeyEvent.KEYCODE_NUMPAD_ENTER: case KeyEvent.KEYCODE_NUMPAD_DOT: case KeyEvent.KEYCODE_NUMPAD_ADD:
            case KeyEvent.KEYCODE_NUMPAD_SUBTRACT: case KeyEvent.KEYCODE_NUMPAD_MULTIPLY:
            case KeyEvent.KEYCODE_NUMPAD_DIVIDE: case KeyEvent.KEYCODE_NUMPAD_EQUALS: return 3;
            default:
                int code = event.getKeyCode();
                return code >= KeyEvent.KEYCODE_NUMPAD_0 && code <= KeyEvent.KEYCODE_NUMPAD_9 ? 3 : 0;
        }
    }

    // The game is on screen and takes the mouse: not while it loads, and not
    // while the on-screen keyboard is open, which a click then types on.
    private boolean mouseInGame() {
        return screen == Screen.PLAYER && active != null && playerView != null &&
               (loadingScreen == null || loadingScreen.getVisibility() != View.VISIBLE) &&
               (gameKeyboard == null || !gameKeyboard.keyboardShown());
    }

    private static boolean fromMouse(MotionEvent event) {
        return (event.getSource() & InputDevice.SOURCE_MOUSE) == InputDevice.SOURCE_MOUSE;
    }

    // Android's mouse buttons as the web client numbers them: 1 left,
    // 2 middle, 3 right, 4 back, 5 forward.
    private static final int[][] MOUSE_BUTTONS = {
        {MotionEvent.BUTTON_PRIMARY, 1}, {MotionEvent.BUTTON_TERTIARY, 2}, {MotionEvent.BUTTON_SECONDARY, 3},
        {MotionEvent.BUTTON_BACK, 4}, {MotionEvent.BUTTON_FORWARD, 5},
    };

    private void sendMouseButtons(int state) {
        int changed = state ^ mouseButtons;
        mouseButtons = state;
        if (changed == 0) return;
        for (int[] button : MOUSE_BUTTONS)
            if ((changed & button[0]) != 0) nativeMouse(1, button[1], (state & button[0]) != 0 ? 1 : 0, 0, 0);
    }

    private void sendMouseWheel(MotionEvent event) {
        // Android counts up away from the user; the game 120 a notch, down positive.
        int dx = Math.round(event.getAxisValue(MotionEvent.AXIS_HSCROLL) * 120);
        int dy = Math.round(-event.getAxisValue(MotionEvent.AXIS_VSCROLL) * 120);
        if (dx != 0 || dy != 0) nativeMouse(2, dx, dy, 0, 0);
    }

    // A mouse over the game, with its pointer: the place in percent of the
    // picture and the movement since the last event.
    private boolean gameMouse(MotionEvent event) {
        if (!fromMouse(event) || !mouseInGame()) return false;
        mouseSeen = true;
        try {
            int action = event.getActionMasked();
            if (action == MotionEvent.ACTION_SCROLL) {
                sendMouseWheel(event);
                return true;
            }
            if (action == MotionEvent.ACTION_HOVER_EXIT) {
                mouseX = mouseY = Float.NaN;
                return true;
            }
            float x = event.getX(), y = event.getY();
            if (gamePicture != null && gamePicture.getWidth() > 0 && gamePicture.getHeight() > 0) {
                int[] place = new int[2];
                gamePicture.getLocationInWindow(place);
                mousePercentX = Math.max(0, Math.min(100, (x - place[0]) * 100f / gamePicture.getWidth()));
                mousePercentY = Math.max(0, Math.min(100, (y - place[1]) * 100f / gamePicture.getHeight()));
            }
            int dx = Float.isNaN(mouseX) ? 0 : Math.round(x - mouseX);
            int dy = Float.isNaN(mouseY) ? 0 : Math.round(y - mouseY);
            mouseX = x;
            mouseY = y;
            if (dx != 0 || dy != 0 || action == MotionEvent.ACTION_HOVER_ENTER || action == MotionEvent.ACTION_DOWN)
                nativeMouse(0, dx, dy, mousePercentX, mousePercentY);
            sendMouseButtons(action == MotionEvent.ACTION_CANCEL ? 0 : event.getButtonState());
        } catch (RuntimeException unavailable) { }
        return true;
    }

    // A captured mouse: movements only, no pointer. Several moves may come
    // in one event; their fractions of a pixel add up.
    private boolean capturedMouse(MotionEvent event) {
        if (!mouseInGame()) return false;
        if ((event.getSource() & InputDevice.SOURCE_MOUSE_RELATIVE) != InputDevice.SOURCE_MOUSE_RELATIVE) return true;
        mouseSeen = true;
        try {
            if (event.getActionMasked() == MotionEvent.ACTION_SCROLL) {
                sendMouseWheel(event);
                return true;
            }
            float moveX = event.getX(), moveY = event.getY();
            for (int i = 0; i < event.getHistorySize(); ++i) {
                moveX += event.getHistoricalX(i);
                moveY += event.getHistoricalY(i);
            }
            mouseRestX += moveX;
            mouseRestY += moveY;
            int dx = (int) mouseRestX, dy = (int) mouseRestY;
            mouseRestX -= dx;
            mouseRestY -= dy;
            if (dx != 0 || dy != 0) nativeMouse(0, dx, dy, mousePercentX, mousePercentY);
            sendMouseButtons(event.getButtonState());
        } catch (RuntimeException unavailable) { }
        return true;
    }

    // A mouse's clicks over the game go to it, never to the on-screen
    // controller nor, for the right button, to Android's Back.
    @Override public boolean dispatchTouchEvent(MotionEvent event) {
        if (gameMouse(event)) return true;
        return super.dispatchTouchEvent(event);
    }

    private static boolean isGamepad(KeyEvent event) {
        InputDevice device = event.getDevice();
        int sources = device == null ? event.getSource() : device.getSources();
        return (sources & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
               (sources & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
    }

    @Override public boolean dispatchGenericMotionEvent(MotionEvent event) {
        // A mouse's movements, buttons and wheel over the game.
        if (gameMouse(event)) return true;
        if (screen == Screen.PLAYER && loadingScreen != null && loadingScreen.getVisibility() == View.VISIBLE &&
            event.getActionMasked() == MotionEvent.ACTION_MOVE &&
            (event.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK) {
            float x = event.getAxisValue(MotionEvent.AXIS_HAT_X), y = event.getAxisValue(MotionEvent.AXIS_HAT_Y);
            if (x == 0 && y == 0) {
                x = event.getAxisValue(MotionEvent.AXIS_X);
                y = event.getAxisValue(MotionEvent.AXIS_Y);
            }
            int direction = x < -0.5f ? KeyEvent.KEYCODE_DPAD_LEFT : x > 0.5f ? KeyEvent.KEYCODE_DPAD_RIGHT :
                            y < -0.5f ? KeyEvent.KEYCODE_DPAD_UP : y > 0.5f ? KeyEvent.KEYCODE_DPAD_DOWN : 0;
            // Once per push: the stick must come back before the next move.
            if (direction != launchDirection) {
                launchDirection = direction;
                if (direction != 0) launchArrow(direction);
            }
            return true;
        }
        if (screen == Screen.CATALOG && searchOverlay != null && event.getActionMasked() == MotionEvent.ACTION_MOVE &&
            (event.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK) {
            // The search's keyboard: the left stick and the D-pad move, the
            // triggers change its size.
            if (event.getDevice() != null) controllerVendor = event.getDevice().getVendorId();
            searchX = axis(event, MotionEvent.AXIS_X);
            searchY = -axis(event, MotionEvent.AXIS_Y);
            searchLeft = trigger(event, MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_BRAKE);
            searchRight = trigger(event, MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_GAS);
            float hatX = event.getAxisValue(MotionEvent.AXIS_HAT_X), hatY = event.getAxisValue(MotionEvent.AXIS_HAT_Y);
            searchHat = (hatY < -0.5f ? 0x0001 : 0) | (hatY > 0.5f ? 0x0002 : 0) | (hatX < -0.5f ? 0x0004 : 0) |
                        (hatX > 0.5f ? 0x0008 : 0);
            searchTick();
            return true;
        }
        if (screen == Screen.CATALOG && event.getActionMasked() == MotionEvent.ACTION_MOVE &&
            (event.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK) {
            if (event.getDevice() != null) controllerVendor = event.getDevice().getVendorId();
        }
        if (screen == Screen.PLAYER && event.getActionMasked() == MotionEvent.ACTION_MOVE &&
            (event.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK) {
            // Sticks and triggers of another device, such as a remote declaring
            // a joystick, never take over the controller in use.
            if (!acceptController(event.getDevice(), false)) return true;
            lx = axis(event, MotionEvent.AXIS_X);
            ly = -axis(event, MotionEvent.AXIS_Y);
            rx = axis(event, MotionEvent.AXIS_Z);
            ry = -axis(event, MotionEvent.AXIS_RZ);
            left = trigger(event, MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_BRAKE);
            right = trigger(event, MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_GAS);
            float hatX = event.getAxisValue(MotionEvent.AXIS_HAT_X);
            float hatY = event.getAxisValue(MotionEvent.AXIS_HAT_Y);
            hatButtons = (hatY < -0.5f ? 1 : 0) | (hatY > 0.5f ? 2 : 0) |
                         (hatX < -0.5f ? 4 : 0) | (hatX > 0.5f ? 8 : 0);
            sendInput();
            return true;
        }
        return super.dispatchGenericMotionEvent(event);
    }

    // A real controller: buttons and sticks. TV remotes may declare a joystick
    // or a gamepad source, but not both with stick axes.
    private static boolean isController(InputDevice device) {
        if (device == null || device.isVirtual()) return false;
        int sources = device.getSources();
        return (sources & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD &&
            (sources & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK &&
            device.getMotionRange(MotionEvent.AXIS_X) != null && device.getMotionRange(MotionEvent.AXIS_Y) != null;
    }

    // The controller in use stays selected while it is connected. Another
    // controller takes over only when one of its buttons is pressed; other
    // devices are ignored. Each change goes to the runtime journal.
    private boolean acceptController(InputDevice device, boolean press) {
        int id = device == null ? -1 : device.getId();
        if (id == gamepadId && id != -1) return true;
        boolean current = gamepadId != -1 && InputDevice.getDevice(gamepadId) != null;
        if (!isController(device) || (current && !press)) return false;
        gamepadId = id;
        leftTriggerKey = rightTriggerKey = false;
        buttons = hatButtons = left = right = lx = ly = rx = ry = 0;
        controllerVendor = device.getVendorId();
        // A controller in hand takes over from the on-screen one.
        if (touchPad != null) touchPad.setControlsVisible(false);
        nativeLog("controller_selected", "name=" + device.getName() + " vendor=" +
            Integer.toHexString(device.getVendorId()) + " product=" + Integer.toHexString(device.getProductId()) +
            " id=" + id);
        return true;
    }

    private final android.hardware.input.InputManager.InputDeviceListener controllers =
        new android.hardware.input.InputManager.InputDeviceListener() {
            @Override public void onInputDeviceAdded(int id) {
                InputDevice device = InputDevice.getDevice(id);
                if (device != null && isController(device)) nativeLog("controller_added", "name=" + device.getName() + " id=" + id);
            }
            @Override public void onInputDeviceRemoved(int id) {
                // With no controller left, the on-screen one comes back, unless it was hidden on purpose.
                if (touchPad != null && !controllerConnected()) touchPad.setControlsVisible(touchWanted);
                if (id != gamepadId) return;
                // Release everything the controller held when it goes away.
                nativeLog("controller_removed", "id=" + id);
                gamepadId = -1;
                leftTriggerKey = rightTriggerKey = false;
                buttons = hatButtons = left = right = lx = ly = rx = ry = 0;
                sendInput();
            }
            @Override public void onInputDeviceChanged(int id) {
                if (id == gamepadId) nativeLog("controller_changed", "id=" + id);
            }
        };

    private boolean touchScreen() {
        return !tv && getPackageManager().hasSystemFeature(PackageManager.FEATURE_TOUCHSCREEN);
    }

    private static boolean controllerConnected() {
        for (int id : InputDevice.getDeviceIds())
            if (isController(InputDevice.getDevice(id))) return true;
        return false;
    }

    private void sendInput() {
        nativeInput(buttons | hatButtons, leftTriggerKey ? 255 : left, rightTriggerKey ? 255 : right, lx, ly, rx, ry);
    }

    private static int axis(MotionEvent event, int axis) {
        float value = event.getAxisValue(axis);
        InputDevice device = event.getDevice();
        InputDevice.MotionRange range = device == null ? null : device.getMotionRange(axis, event.getSource());
        if (Math.abs(value) <= (range == null ? 0.05f : range.getFlat())) return 0;
        return Math.round(Math.max(-1, Math.min(1, value)) * 32767);
    }

    private static int trigger(MotionEvent event, int primary, int fallback) {
        float value = Math.max(event.getAxisValue(primary), event.getAxisValue(fallback));
        return Math.round(Math.max(0, Math.min(1, value)) * 255);
    }

    private static int buttonMask(int key) {
        switch (key) {
            case KeyEvent.KEYCODE_DPAD_UP: return 0x0001;
            case KeyEvent.KEYCODE_DPAD_DOWN: return 0x0002;
            case KeyEvent.KEYCODE_DPAD_LEFT: return 0x0004;
            case KeyEvent.KEYCODE_DPAD_RIGHT: return 0x0008;
            case KeyEvent.KEYCODE_BUTTON_START: return 0x0010;
            case KeyEvent.KEYCODE_BUTTON_SELECT: return 0x0020;
            case KeyEvent.KEYCODE_BUTTON_THUMBL: return 0x0040;
            case KeyEvent.KEYCODE_BUTTON_THUMBR: return 0x0080;
            case KeyEvent.KEYCODE_BUTTON_L1: return 0x0100;
            case KeyEvent.KEYCODE_BUTTON_R1: return 0x0200;
            case KeyEvent.KEYCODE_BUTTON_MODE: return 0x0400;
            case KeyEvent.KEYCODE_BUTTON_A: return 0x1000;
            case KeyEvent.KEYCODE_BUTTON_B: return 0x2000;
            case KeyEvent.KEYCODE_BUTTON_X: return 0x4000;
            case KeyEvent.KEYCODE_BUTTON_Y: return 0x8000;
            default: return 0;
        }
    }
}
