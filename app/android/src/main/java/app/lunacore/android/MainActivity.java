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

    // The activity on screen.
    private static volatile MainActivity current;

    // Called by the old catalog's exploration thread, which the library screen no longer starts.
    private static void catalogGrown() {}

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

    private enum Screen { SCENE, PLAYER }

    // A game being opened: the player's status, rates and end.
    private final class Job {
        volatile boolean cancelled;
        private final Screen screen;

        Job(Screen screen) { this.screen = screen; }

        public void onStatus(String message) {
            runOnUiThread(() -> {
                if (active != this || cancelled || destroyed) return;
                setStatus(message);
            });
        }

        public void onMetrics(String rates) {
            runOnUiThread(() -> {
                if (active != this || cancelled || destroyed || hud == null ||
                    (loadingScreen != null && loadingScreen.getVisibility() == View.VISIBLE)) return;
                hud.setText(rates.isEmpty() ? "" : rates + connectionAndBattery());
                hud.setVisibility(rates.isEmpty() ? View.GONE : View.VISIBLE);
            });
        }

        // The sign-in code: the library screen shows it itself.
        public void onCode(String code, String url) {}
    }

    private Screen screen = Screen.SCENE;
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
    private int controllerVendor;
    private boolean tv;
    private int gamepadId = -1, buttons, hatButtons, left, right, lx, ly, rx, ry;
    private TextView status, hud;
    // The library screen shared with the iPhone, the Mac, Windows, Linux and KNULLI.
    private SceneView scene;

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
        } catch (RuntimeException error) {
            // The library screen says what fails when it signs in.
        }
        scene = new SceneView(this, new SceneView.Owner() {
            @Override public void play(String title, String cover) { startPlayer(title, cover); }
            @Override public void installUpdate() { MainActivity.this.installUpdate(); }
            @Override public void openUrl(String address) { openAddress(address); }
            @Override public void quit() { finish(); }
            @Override public String status() {
                String clock = new java.text.SimpleDateFormat("HH:mm", java.util.Locale.getDefault())
                    .format(new java.util.Date());
                try { return clock + connectionAndBattery(); }
                catch (RuntimeException unavailable) { return clock; }
            }
        });
        showScene();
        // A phone's text 20 % larger, as on the iPhone; a tablet or a TV is large enough.
        boolean phone = !tv && getResources().getConfiguration().smallestScreenWidthDp < 600;
        SceneView.nativeCreate(touchScreen(), tv, phone ? 1.2f : 1f, Build.VERSION.SDK_INT >= 29);
    }

    private void showScene() {
        screen = Screen.SCENE;
        setContentView(scene);
        scene.requestFocus();
    }

    private void openAddress(String address) {
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(address)));
        } catch (ActivityNotFoundException ignored) {
            // No browser, as on some TVs.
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
        if (scene != null) scene.stopTicking();
        // Turned or resized, the activity comes back with the same library.
        if (isFinishing()) SceneView.nativeDestroy();
        super.onDestroy();
    }

    @Override public void onBackPressed() {
        if (screen == Screen.PLAYER) stopPlayer();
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

    private void reportDisplay() {
        try {
            android.view.Display.Mode mode = getWindowManager().getDefaultDisplay().getMode();
            nativeSetDisplay(mode.getPhysicalHeight(), Math.round(mode.getRefreshRate()));
        } catch (RuntimeException unavailable) {
            // The automatic mode then assumes a 1080p, 60 Hz screen.
        }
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

    private void setStatus(String value) {
        if (screen != Screen.PLAYER || loadingScreen == null || status == null) return;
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

    private FrameLayout launchScreen(String title, String coverAddress) {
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
        cover.setContentDescription(title);
        cover.setBackground(TvUi.shape(0xff251939, dp(12), 0, 0));
        cover.setClipToOutline(true);
        content.addView(cover, new LinearLayout.LayoutParams(dp(tv ? 144 : 105), dp(tv ? 192 : 140)));
        if (coverAddress != null && !coverAddress.isEmpty()) Artwork.show(cover, coverAddress);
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

    // The game the library screen opened; SceneView.nativeEnded once it is over.
    private void startPlayer(String title, String cover) {
        if (active != null || destroyed) {
            if (scene != null) scene.post(() -> SceneView.nativeEnded(""));
            return;
        }
        if (scene != null) scene.stopTicking();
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
        loadingScreen = launchScreen(title, cover);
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
                        if (!job.cancelled) nativePlay(-1, surface, job, Build.VERSION.SDK_INT >= 29);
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
        hud = null;
        status = null;
        showScene();
        SceneView.nativeEnded(error);
    }

    // On the launch screen, the button marked A confirms and B goes back,
    // whatever their place: a Nintendo controller's A is on the right. The
    // « Intervertir A/B » setting swaps them too.
    private KeyEvent swapFaceButtons(KeyEvent event) {
        int key = event.getKeyCode();
        if (key != KeyEvent.KEYCODE_BUTTON_A && key != KeyEvent.KEYCODE_BUTTON_B) return event;
        int options;
        try { options = nativeControllerOptions(); }
        catch (RuntimeException unavailable) { options = 0; }
        InputDevice device = event.getDevice();
        boolean nintendo = device != null && device.getVendorId() == 0x057e;
        if (!nintendo && (options & 1) == 0) return event;
        int swapped = key == KeyEvent.KEYCODE_BUTTON_A ? KeyEvent.KEYCODE_BUTTON_B : KeyEvent.KEYCODE_BUTTON_A;
        return new KeyEvent(event.getDownTime(), event.getEventTime(), event.getAction(), swapped, event.getRepeatCount(),
            event.getMetaState(), event.getDeviceId(), event.getScanCode(), event.getFlags(), event.getSource());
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
                // A controller, with gamepad buttons: a TV remote declaring a
                // joystick (the TCL's BT_RC833A) keeps its Back.
                InputDevice device = event.getDevice();
                int sources = device == null ? 0 : device.getSources();
                boolean pad = (sources & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK &&
                    (sources & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD;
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

    // The library screen: a controller as a whole (its buttons, sticks and
    // triggers, read about 60 times a second), a remote or a keyboard key by key.
    private boolean sceneKey(KeyEvent event) {
        int code = event.getKeyCode();
        InputDevice device = event.getDevice();
        if (isGamepad(event) && (KeyEvent.isGamepadButton(code) || isController(device))) {
            boolean down = event.getAction() == KeyEvent.ACTION_DOWN;
            int vendor = device == null ? 0 : device.getVendorId();
            if (vendor != 0) controllerVendor = vendor;
            if (event.getAction() != KeyEvent.ACTION_DOWN && event.getAction() != KeyEvent.ACTION_UP) return true;
            if (code == KeyEvent.KEYCODE_BUTTON_L2 || code == KeyEvent.KEYCODE_BUTTON_R2) {
                scene.padTrigger(code == KeyEvent.KEYCODE_BUTTON_L2, down, vendor);
                return true;
            }
            int mask = buttonMask(code);
            if (mask != 0) {
                scene.padKey(mask, down, vendor);
                return true;
            }
            if (KeyEvent.isGamepadButton(code)) return true;
        }
        // Back closes what is open, then leaves LunaONE.
        if (code == KeyEvent.KEYCODE_BACK) {
            if (event.getAction() == KeyEvent.ACTION_UP && !event.isCanceled()) {
                boolean closed;
                try { closed = SceneView.nativeEscape(); }
                catch (RuntimeException unavailable) { closed = false; }
                if (!closed) finish();
            }
            return true;
        }
        if (scene.key(event)) return true;
        return super.dispatchKeyEvent(event);
    }

    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        event = standardPadKey(event);
        // While the game loads: an arrow selects « Annuler le lancement du
        // jeu », OK or A presses the selected button. B or Back asks
        // « Êtes-vous sûr ? », and in that question means Non.
        if (screen == Screen.PLAYER && loadingScreen != null && loadingScreen.getVisibility() == View.VISIBLE) {
            event = swapFaceButtons(event);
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
        if (screen == Screen.SCENE) return sceneKey(event);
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
        if (screen == Screen.SCENE && event.getActionMasked() == MotionEvent.ACTION_MOVE &&
            (event.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK) {
            // A remote declaring a joystick moves nothing.
            InputDevice device = event.getDevice();
            if (!isController(device)) return true;
            controllerVendor = device.getVendorId();
            float hatX = event.getAxisValue(MotionEvent.AXIS_HAT_X), hatY = event.getAxisValue(MotionEvent.AXIS_HAT_Y);
            int hat = (hatY < -0.5f ? 1 : 0) | (hatY > 0.5f ? 2 : 0) | (hatX < -0.5f ? 4 : 0) | (hatX > 0.5f ? 8 : 0);
            scene.padMotion(hat, trigger(event, MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_BRAKE),
                trigger(event, MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_GAS), axis(event, MotionEvent.AXIS_X),
                -axis(event, MotionEvent.AXIS_Y), axis(event, MotionEvent.AXIS_Z), -axis(event, MotionEvent.AXIS_RZ),
                controllerVendor);
            return true;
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

    static boolean controllerConnected() {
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

    static int buttonMask(int key) {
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
