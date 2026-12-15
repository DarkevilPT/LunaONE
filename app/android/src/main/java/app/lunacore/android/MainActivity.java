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
import android.media.MediaCodecInfo;
import android.media.MediaCodecList;
import android.net.ConnectivityManager;
import android.net.NetworkCapabilities;
import android.net.Uri;
import android.net.wifi.WifiManager;
import android.os.BatteryManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.telephony.TelephonyManager;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.Button;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.io.File;
import java.util.ArrayList;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class MainActivity extends Activity {
    private static final ExecutorService ENGINE = Executors.newSingleThreadExecutor();
    // Playback gets its own thread so a game that is closing never blocks the library.
    private static final ExecutorService PLAYER = Executors.newCachedThreadPool();
    private static final int ALL_GAMES = 2;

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

    private static native String nativeText(String key);
    private static native byte[] nativeQr(String url);
    private static native String[] nativePlaybackChoices(boolean canChooseDecoder);
    private static native boolean nativeSelectPlaybackChoice(int row, int choice, boolean canChooseDecoder);
    private static native boolean nativeSimpleLibrary();
    private static native String nativeCheckUpdates(String installed);
    private static native void nativeSetDisplay(int height, int refresh);
    private static native boolean nativeVirtualKeyboard();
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
        return screen == Screen.DASHBOARD && active == null && section == ALL_GAMES && searchText.isEmpty() &&
            settingsScreen == null && loginSheet == null && catalog != null;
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
                showDashboard("");
            });
        });
    }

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

    private enum Screen { DASHBOARD, PLAYER }
    private interface Operation { String[] run(Job job); }

    private final class Job {
        volatile boolean cancelled;
        private final Screen screen;
        // Part of the Amazon sign-in: the sheet shows the code and live status.
        private final boolean login;
        // False while the native call cannot watch the flag (restore, sign out).
        private final boolean cancellable;

        Job(Screen screen, boolean login, boolean cancellable) {
            this.screen = screen;
            this.login = login;
            this.cancellable = cancellable;
        }

        public void onStatus(String message) {
            runOnUiThread(() -> {
                if (active != this || cancelled || destroyed) return;
                if (login && catalogLoading(message)) {
                    // The Amazon sign-in is confirmed: the catalogue loads inside
                    // the dashboard, with its progress at the top.
                    closeLogin();
                    MainActivity.this.notify(message, true);
                }
                setStatus(message);
            });
        }

        public void onMetrics(String rates) {
            runOnUiThread(() -> {
                if (active != this || cancelled || destroyed ||
                    (loadingScreen != null && loadingScreen.getVisibility() == View.VISIBLE)) return;
                if (hud == null) return;
                hud.setText(rates.isEmpty() ? "" : rates + connectionAndBattery());
                hud.setVisibility(rates.isEmpty() ? View.GONE : View.VISIBLE);
            });
        }

        public void onCode(String code, String url) {
            runOnUiThread(() -> {
                if (active != this || cancelled || destroyed) return;
                deviceCode = code == null ? "" : code;
                verificationUrl = url == null ? "" : url;
                awaitingConfirmation = true;
                if (loginSheet == null) openLogin("");
                if (loginSheet != null) {
                    loginSheet.showCode(deviceCode, verificationUrl);
                    loginSheet.setStatus(t("Confirme ce code sur Amazon, puis reviens dans LunaONE."));
                }
                setStatus("Confirme ce code sur Amazon, puis reviens dans LunaONE.");
            });
        }
    }

    private static boolean catalogLoading(String message) {
        String text = message == null ? "" : message.toLowerCase(java.util.Locale.ROOT);
        return text.contains("catalog") || text.contains("katalog") || text.contains("каталог") ||
            text.contains("目录");
    }

    private final Handler ui = new Handler(Looper.getMainLooper());
    private final Runnable clearBanner = () -> {
        bannerText = "";
        bannerBusy = false;
    };

    private FrameLayout host;
    private Screen screen = Screen.DASHBOARD;
    private Job active;
    private boolean destroyed;
    private WifiManager.WifiLock wifiLock;
    private boolean surfaceStarted;
    private FrameLayout loadingScreen;
    // « Annuler le lancement du jeu » and its Oui / Non confirmation.
    private Button launchCancel;
    private FrameLayout launchConfirm;
    private final View[] loadingSteps = new View[3];
    private android.animation.ValueAnimator loadingPulse;
    private int loadingStage;
    private boolean leftTriggerKey, rightTriggerKey;
    // L1 + L2 + R1 + R2 in the catalog: shoulder keys and trigger axes.
    private boolean chordL1, chordR1, chordL2, chordR2, chordHeld;
    private int controllerVendor;
    // Bit 1: A and B swapped, also in LunaONE's own screens.
    private int controllerOptions = -1;
    private SettingsScreen settingsScreen;
    private LoginSheet loginSheet;
    private LibraryScreen library;
    private boolean savedDevice;
    private boolean tv;
    private String[] markets = new String[0];
    private LibraryScreen.Content catalog = LibraryScreen.Content.empty();
    private String deviceCode = "", verificationUrl = "", searchText = "";
    private String bannerText = "";
    private boolean bannerBusy;
    // Amazon asked for confirmation: a return from the browser retries the load.
    private boolean awaitingConfirmation;
    private int marketIndex;
    private int selectedGame;
    private int section = ALL_GAMES;
    private int gamepadId = -1, buttons, hatButtons, left, right, lx, ly, rx, ry;
    private TextView status, hud;

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        current = this;
        SpaceTheme.load(this);
        tv = TvUi.enabled(this);
        if (tv) setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE);
        host = new FrameLayout(this);
        host.setBackgroundColor(SpaceTheme.SPACE);
        setContentView(host);
        host.requestApplyInsets();
        try {
            nativeConfigure(new File(getFilesDir(), "engine").getAbsolutePath());
            reportDisplay();
            markets = nativeMarkets();
            if (markets == null) markets = new String[0];
            for (int i = 0; i + 1 < markets.length; i += 2)
                if (markets[i].equals("fr")) marketIndex = i / 2;
            savedDevice = nativeHasRegistration();
        } catch (RuntimeException error) {
            showDashboard(error.getMessage());
            return;
        }
        showDashboard("");
        if (savedDevice) restore();
    }

    @Override protected void onResume() {
        super.onResume();
        // Back from the Amazon page: the sign-in did not reach the dashboard yet.
        if (screen == Screen.DASHBOARD && active == null && savedDevice && awaitingConfirmation &&
            (catalog == null || catalog.games.isEmpty())) restore();
    }

    @Override protected void onPause() {
        if (screen == Screen.PLAYER) stopPlayer();
        super.onPause();
    }

    @Override protected void onDestroy() {
        destroyed = true;
        if (current == this) current = null;
        ui.removeCallbacksAndMessages(null);
        holdWifi(false);
        stopLoadingPulse();
        if (active != null) active.cancelled = true;
        super.onDestroy();
    }

    @Override public void onBackPressed() {
        if (screen == Screen.PLAYER) stopPlayer();
        else if (settingsScreen != null) closeSettings();
        else if (loginSheet != null) {
            if (active == null) {
                closeLogin();
                showDashboard("");
            }
        }
        else if (active != null) cancelJob();
        else if (!searchText.isEmpty()) openCatalog(section, false);
        else super.onBackPressed();
    }

    private int dp(int value) { return Math.round(value * getResources().getDisplayMetrics().density); }

    private String t(String french) { return nativeText(french); }

    private TextView text(String label, int size, int color) {
        TextView view = new TextView(this);
        view.setText(label);
        view.setTextSize(size);
        view.setTextColor(color);
        return view;
    }

    // The dashboard, with the library when signed in and the sign-in prompt when not.
    private void showDashboard(String message) {
        if (destroyed) return;
        screen = Screen.DASHBOARD;
        if (host.getParent() == null) setContentView(host);
        LibraryScreen.Content content = catalog == null ? LibraryScreen.Content.empty() : catalog;
        boolean simple;
        try { simple = nativeSimpleLibrary(); }
        catch (RuntimeException unavailable) { simple = false; }
        LibraryScreen dashboard = new LibraryScreen(this, content, savedDevice, selectedGame, section, searchText, tv,
            simple, this::t, this::connectionAndBattery, new LibraryScreen.Actions() {
                @Override public void selection(int index) { selectedGame = index; }
                @Override public void play(int index) { startPlayer(index); }
                @Override public void section(int index) { openCatalog(index, false); }
                @Override public void search() { showSearch(); }
                @Override public void login() { openLogin(""); }
                @Override public void account() { showAccount(); }
                @Override public void settings() { videoSettings(); }
                @Override public void cancel() { cancelJob(); }
            });
        dashboard.setStatus(t(message));
        if (library != null && library.getParent() == host) host.removeView(library);
        host.addView(dashboard, 0, new FrameLayout.LayoutParams(-1, -1));
        library = dashboard;
        dashboard.requestApplyInsets();
        if (bannerBusy || !bannerText.isEmpty()) dashboard.setBanner(t(bannerText), bannerBusy);
        if (loginSheet != null) loginSheet.bringToFront();
        if (settingsScreen != null) settingsScreen.bringToFront();
        refreshActions();
        if (exploredWaiting) scheduleExplored();
    }

    private void restore() {
        if (active != null) return;
        if (catalog == null || catalog.games.isEmpty()) notify("Reconnexion à Luna…", true);
        begin("Chargement du catalogue Luna…", job -> nativeRestore(), () -> {}, true, false);
    }

    private void openLogin(String message) {
        if (loginSheet != null) {
            if (active == null && loginSheet.showsCode()) loginSheet.reset();
            loginSheet.setStatus(t(message));
            return;
        }
        if (screen == Screen.PLAYER || destroyed) return;
        loginSheet = new LoginSheet(this, markets, marketIndex, savedDevice, this::t, new LoginSheet.Actions() {
            @Override public byte[] qr(String url) {
                try { return nativeQr(url); }
                catch (RuntimeException unavailable) { return null; }
            }

            @Override public void create(int index) {
                if (markets.length < 2) {
                    loginSheet.setStatus(t("Le compte Amazon est indisponible."));
                    return;
                }
                marketIndex = Math.max(0, Math.min(index, markets.length / 2 - 1));
                begin("Création du code Amazon…", job -> nativeConnect(markets[2 * marketIndex], job),
                    () -> {}, true, true);
            }

            @Override public void retry() { restore(); }

            @Override public void signOut() { confirmSignOut(); }

            @Override public void settings() { videoSettings(); }

            @Override public void cancel() { cancelJob(); }

            @Override public void copy(String code) {
                ClipboardManager clipboard = getSystemService(ClipboardManager.class);
                clipboard.setPrimaryClip(ClipData.newPlainText("Code Amazon", code));
                if (loginSheet != null) loginSheet.setStatus(t("Code copié."));
            }

            @Override public void open(String url) {
                String page = url == null ? "" : url.trim();
                if (!page.startsWith("http://") && !page.startsWith("https://")) page = "https://" + page;
                try {
                    startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(page)));
                } catch (ActivityNotFoundException | SecurityException failure) {
                    ClipboardManager clipboard = getSystemService(ClipboardManager.class);
                    clipboard.setPrimaryClip(ClipData.newPlainText("Page Amazon", page));
                    if (loginSheet != null) loginSheet.setStatus(t("Impossible d’ouvrir la page Amazon."));
                }
            }

            @Override public void close() {
                if (active != null) return;
                closeLogin();
                showDashboard("");
            }
        });
        host.addView(loginSheet, new FrameLayout.LayoutParams(-1, -1));
        loginSheet.requestApplyInsets();
        loginSheet.bringToFront();
        loginSheet.setStatus(t(message));
        refreshActions();
    }

    private void closeLogin() {
        if (loginSheet == null) return;
        if (loginSheet.getParent() instanceof ViewGroup parent) parent.removeView(loginSheet);
        loginSheet = null;
    }

    private void showAccount() {
        if (active != null) return;
        if (catalog == null || (catalog.name.isEmpty() && catalog.plan.isEmpty())) {
            openLogin("");
            return;
        }
        String detail = catalog.name;
        if (!catalog.plan.isEmpty()) detail += (detail.isEmpty() ? "" : "\n") + catalog.plan;
        new AlertDialog.Builder(this).setTitle(t("Compte")).setMessage(detail)
            .setNegativeButton(t("Annuler"), null)
            .setPositiveButton(t("Se déconnecter"), (dialog, choice) -> confirmSignOut()).show();
    }

    private void showSearch() {
        if (active != null || loginSheet != null) return;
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

    // The screen's physical size and refresh rate, for the automatic video mode.
    private void reportDisplay() {
        try {
            android.view.Display.Mode mode = getWindowManager().getDefaultDisplay().getMode();
            nativeSetDisplay(mode.getPhysicalHeight(), Math.round(mode.getRefreshRate()));
        } catch (RuntimeException unavailable) {
            // The automatic mode then assumes a 1080p, 60 Hz screen.
        }
    }

    // The settings screen shared by every LunaONE client, over the dashboard.
    private void videoSettings() {
        if (screen == Screen.PLAYER) return;
        if (settingsScreen != null && settingsScreen.getParent() != null) return;
        settingsScreen = newSettingsScreen();
        host.addView(settingsScreen, new ViewGroup.LayoutParams(-1, -1));
        settingsScreen.requestApplyInsets();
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
            @Override public int theme() { return SpaceTheme.theme(); }
            @Override public int font() { return SpaceTheme.font(); }
            @Override public boolean signedIn() { return savedDevice; }
        }, new SettingsScreen.Actions() {
            @Override public void apply(int choice, int value) {
                try {
                    if (!nativeSelectPlaybackChoice(choice, value, Build.VERSION.SDK_INT >= 29))
                        setStatus("Impossible d’enregistrer les réglages vidéo.");
                } catch (RuntimeException failure) {
                    setStatus(failure.getMessage());
                }
                controllerOptions = -1;
            }
            @Override public void theme(int index) {
                SpaceTheme.setTheme(MainActivity.this, index);
            }
            @Override public void font(int index) {
                SpaceTheme.setFont(MainActivity.this, index);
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
        // Language, library view and the account may have changed.
        if (screen == Screen.DASHBOARD) showDashboard("");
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
            runOnUiThread(() -> {
                if (isFinishing() || isDestroyed() || !progress.isShowing()) return;
                progress.dismiss();
                new AlertDialog.Builder(this).setTitle(t("Vérifier les mises à jour")).setMessage(message)
                    .setPositiveButton("OK", null).show();
            });
        }, "lunaone-updates").start();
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
        closeLogin();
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
            }, () -> {}, true, false)).show();
    }

    private void begin(String message, Operation operation) {
        begin(message, operation, () -> {}, false, true);
    }

    private void begin(String message, Operation operation, Runnable applySelection) {
        begin(message, operation, applySelection, false, true);
    }

    private void begin(String message, Operation operation, Runnable applySelection, boolean login,
                       boolean cancellable) {
        if (active != null) return;
        Job job = new Job(screen, login, cancellable);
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
                    awaitingConfirmation = false;
                    closeLogin();
                    showDashboard("");
                    if (login) notify("Connexion réussie.", false);
                    else refreshActions();
                    return;
                }
                String note = job.cancelled ? "Opération annulée." : detail;
                if (!persisted) {
                    catalog = LibraryScreen.Content.empty();
                    section = ALL_GAMES;
                    searchText = "";
                    awaitingConfirmation = false;
                    if (login) closeLogin();
                    showDashboard(note);
                    return;
                }
                if (catalog == null || catalog.games.isEmpty()) catalog = LibraryScreen.Content.empty();
                showDashboard(note);
                if (login) {
                    openLogin(note);
                    if (!note.isEmpty()) notify(note, false);
                }
            });
        });
    }

    private void cancelJob() {
        if (active == null || !active.cancellable) return;
        active.cancelled = true;
        setStatus("Annulation…");
        refreshActions();
    }

    private void refreshActions() {
        Job job = active;
        boolean busy = job != null;
        if (library != null) library.setBusy(busy, busy && job.cancelled);
        if (loginSheet != null) loginSheet.setBusy(busy, busy && job.cancellable);
    }

    private void setStatus(String value) {
        if (screen == Screen.PLAYER) {
            if (loadingScreen == null) return;
            if (value.isEmpty()) {
                stopLoadingPulse();
                loadingScreen.setVisibility(View.GONE);
                launchConfirm = null;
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
        String text = t(value);
        if (library != null) library.setStatus(text);
        if (loginSheet != null) loginSheet.setStatus(text);
    }

    // A notification inside the dashboard: reconnecting, then signed in, or an error.
    private void notify(String message, boolean working) {
        bannerText = message == null ? "" : message;
        bannerBusy = working;
        if (library != null) library.setBanner(t(bannerText), bannerBusy);
        ui.removeCallbacks(clearBanner);
        if (!working && !bannerText.isEmpty()) ui.postDelayed(clearBanner, 3800);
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
        screen.setBackgroundColor(SpaceTheme.SPACE);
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
        cover.setBackground(SpaceTheme.shape(SpaceTheme.CARD, dp(12), dp(1), SpaceTheme.RING));
        cover.setClipToOutline(true);
        content.addView(cover, new LinearLayout.LayoutParams(dp(tv ? 144 : 105), dp(tv ? 192 : 140)));
        Artwork.show(cover, game.cover());
        status = text(t("Préparation du flux…"), tv ? 22 : 16, SpaceTheme.TEXT);
        status.setGravity(Gravity.CENTER);
        status.setPadding(dp(12), dp(15), dp(12), dp(12));
        content.addView(status);
        LinearLayout squares = new LinearLayout(this);
        for (int i = 0; i < loadingSteps.length; ++i) {
            View square = new View(this);
            square.setBackground(SpaceTheme.shape(SpaceTheme.CYAN, dp(2), 0, 0));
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
        view.setTextColor(SpaceTheme.TEXT);
        view.setTextSize(tv ? 17 : 15);
        view.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        view.setStateListAnimator(null);
        view.setPadding(dp(22), 0, dp(22), 0);
        view.setFocusable(true);
        android.graphics.drawable.StateListDrawable look = new android.graphics.drawable.StateListDrawable();
        look.addState(new int[]{android.R.attr.state_focused},
            SpaceTheme.shape(SpaceTheme.CYAN_FAINT, dp(24), dp(3), SpaceTheme.CYAN));
        look.addState(new int[]{android.R.attr.state_pressed},
            SpaceTheme.shape(SpaceTheme.CYAN_FAINT, dp(24), dp(3), SpaceTheme.CYAN));
        look.addState(new int[]{}, SpaceTheme.shape(SpaceTheme.GLASS, dp(24), dp(1), SpaceTheme.RING));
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
        panel.setBackground(SpaceTheme.shape(SpaceTheme.GLASS_HIGH, dp(22), dp(1), SpaceTheme.RING));
        TextView title = text(t("Annuler le lancement du jeu"), tv ? 22 : 18, SpaceTheme.TEXT);
        title.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
        title.setGravity(Gravity.CENTER);
        panel.addView(title, new LinearLayout.LayoutParams(-2, -2));
        TextView question = text(t("Êtes-vous sûr ?"), tv ? 18 : 15, SpaceTheme.SECONDARY);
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
        if (active != null || catalog == null || index < 0 || index >= catalog.games.size()) return;
        closeLogin();
        if (settingsScreen != null && settingsScreen.getParent() instanceof ViewGroup parent)
            parent.removeView(settingsScreen);
        settingsScreen = null;
        selectedGame = index;
        screen = Screen.PLAYER;
        surfaceStarted = false;
        Job job = new Job(Screen.PLAYER, false, true);
        active = job;
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN |
            View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
        if (!tv) setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE);
        // Ask the TV for its game mode (ALLM over HDMI): its picture processing
        // otherwise adds several frames between a button press and the screen.
        if (Build.VERSION.SDK_INT >= 30) getWindow().setPreferMinimalPostProcessing(true);
        holdWifi(true);
        gamepadId = -1;
        getSystemService(android.hardware.input.InputManager.class).registerInputDeviceListener(controllers, null);
        FrameLayout player = new FrameLayout(this);
        player.setBackgroundColor(android.graphics.Color.BLACK);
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
        hud = text("", tv ? 19 : 15, android.graphics.Color.WHITE);
        hud.setSingleLine(true);
        hud.setPadding(dp(10), dp(6), dp(10), dp(6));
        hud.setBackground(SpaceTheme.shape(0xc421183f, dp(8), 0, 0));
        hud.setVisibility(View.GONE);
        FrameLayout.LayoutParams hudPosition = new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.END);
        hudPosition.setMarginEnd(dp(tv ? 44 : 12));
        hudPosition.topMargin = dp(tv ? 24 : 10);
        player.addView(hud, hudPosition);
        picture.getHolder().addCallback(new SurfaceHolder.Callback() {
            @Override public void surfaceCreated(SurfaceHolder holder) {
                if (active != job || job.cancelled || surfaceStarted) return;
                surfaceStarted = true;
                Surface surface = holder.getSurface();
                PLAYER.execute(() -> {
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
        // The dashboard comes back at once; the native session sees the flag and
        // releases the surface on its own thread.
        finishPlayer(job, "");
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
        nativeInput(0, 0, 0, 0, 0, 0, 0);
        getSystemService(android.hardware.input.InputManager.class).unregisterInputDeviceListener(controllers);
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (Build.VERSION.SDK_INT >= 30) getWindow().setPreferMinimalPostProcessing(false);
        holdWifi(false);
        getWindow().getDecorView().setSystemUiVisibility(0);
        if (!tv) setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED);
        showDashboard(error.isEmpty() ? "Partie fermée." : error);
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

    // L1 + L2 + R1 + R2 in the catalog opens the search with the system keyboard.
    private void catalogChord() {
        boolean all = chordL1 && chordR1 && chordL2 && chordR2;
        if (all && !chordHeld && screen == Screen.DASHBOARD && active == null && loginSheet == null &&
            nativeVirtualKeyboard()) showSearch();
        chordHeld = all || (chordHeld && (chordL1 || chordR1 || chordL2 || chordR2));
    }

    @Override public boolean dispatchKeyEvent(KeyEvent event) {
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
                if (!down) return true;
                if (focused == null) {
                    if (launchCancel != null && launchConfirm == null) launchCancel.requestFocus();
                } else if (launchConfirm != null && (key == KeyEvent.KEYCODE_DPAD_LEFT || key == KeyEvent.KEYCODE_DPAD_RIGHT)) {
                    View next = focused.focusSearch(key == KeyEvent.KEYCODE_DPAD_LEFT ? View.FOCUS_LEFT : View.FOCUS_RIGHT);
                    if (next instanceof Button) next.requestFocus();
                }
                return true;
            }
        }
        // A controller confirms or closes the sign-in sheet.
        if (loginSheet != null) {
            int key = event.getKeyCode();
            if (event.getAction() == KeyEvent.ACTION_UP && key == KeyEvent.KEYCODE_BUTTON_A) {
                View focused = getCurrentFocus();
                if (focused != null && focused.performClick()) return true;
            }
            if (event.getAction() == KeyEvent.ACTION_UP && key == KeyEvent.KEYCODE_BUTTON_B) {
                if (active == null) {
                    closeLogin();
                    showDashboard("");
                }
                return true;
            }
        }
        if (screen != Screen.PLAYER) event = swapFaceButtons(event);
        if (settingsScreen != null) {
            if (settingsScreen.getParent() == null) settingsScreen = null;
            else if (settingsScreen.handleKey(event)) return true;
        }
        if (screen == Screen.DASHBOARD && event.getDevice() != null && isGamepad(event)) {
            controllerVendor = event.getDevice().getVendorId();
            boolean down = event.getAction() == KeyEvent.ACTION_DOWN;
            switch (event.getKeyCode()) {
                case KeyEvent.KEYCODE_BUTTON_L1 -> chordL1 = down;
                case KeyEvent.KEYCODE_BUTTON_R1 -> chordR1 = down;
                case KeyEvent.KEYCODE_BUTTON_L2 -> chordL2 = down;
                case KeyEvent.KEYCODE_BUTTON_R2 -> chordR2 = down;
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

    private static boolean isGamepad(KeyEvent event) {
        InputDevice device = event.getDevice();
        int sources = device == null ? event.getSource() : device.getSources();
        return (sources & InputDevice.SOURCE_GAMEPAD) == InputDevice.SOURCE_GAMEPAD ||
               (sources & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK;
    }

    @Override public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (screen == Screen.DASHBOARD && event.getActionMasked() == MotionEvent.ACTION_MOVE &&
            (event.getSource() & InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK) {
            if (event.getDevice() != null) controllerVendor = event.getDevice().getVendorId();
            chordL2 = trigger(event, MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_BRAKE) >= 128;
            chordR2 = trigger(event, MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_GAS) >= 128;
            catalogChord();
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
