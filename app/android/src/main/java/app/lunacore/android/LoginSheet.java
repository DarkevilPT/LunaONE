// SPDX-License-Identifier: GPL-3.0-only
package app.lunacore.android;

import android.app.Activity;
import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Typeface;
import android.view.Gravity;
import android.view.View;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.Spinner;
import android.widget.TextView;

import java.util.function.Function;

/**
 * The Amazon sign-in, inside the dashboard: a sheet that opens over the game
 * library, shows the country, the device code and its QR, and copies or opens
 * the Amazon page from the same place on a phone, a tablet or a television.
 */
final class LoginSheet extends FrameLayout {
    interface Actions {
        byte[] qr(String url);
        void create(int marketIndex);
        void retry();
        void signOut();
        void settings();
        void cancel();
        void copy(String code);
        void open(String url);
        void close();
    }

    private final Actions actions;
    private final Function<String, String> translate;
    private final String[] markets;
    private final boolean saved;

    private LinearLayout card;
    private LinearLayout guestRows;
    private LinearLayout savedRows;
    private LinearLayout codeRows;
    private TextView statusView;
    private TextView codeView;
    private TextView addressView;
    private ImageView qrView;
    private ScrollView scroll;
    private ProgressBar progress;
    private Button create, retry, copy, openPage, cancel;
    private Spinner marketsSpinner;
    private String code = "", url = "";
    private boolean busy;

    LoginSheet(Activity activity, String[] markets, int preferredMarket, boolean saved,
               Function<String, String> translate, Actions actions) {
        super(activity);
        this.markets = markets;
        this.saved = saved;
        this.translate = translate;
        this.actions = actions;
        setBackgroundColor(SpaceTheme.SCRIM);
        setClickable(true);
        setOnApplyWindowInsetsListener((view, insets) -> {
            view.setPadding(0, insets.getSystemWindowInsetTop(), 0, insets.getSystemWindowInsetBottom());
            return insets;
        });
        setOnClickListener(view -> {
            if (!busy) actions.close();
        });
        setFocusable(true);
        build(preferredMarket);
        requestApplyInsets();
        SpaceTheme.fadeIn(this, 160);
    }

    private String t(String key) { return translate.apply(key); }

    private void build(int preferredMarket) {
        Context context = getContext();
        int margin = SpaceTheme.dp(context, SpaceTheme.phone(context) ? 12 : 32);
        scroll = new ScrollView(context);
        scroll.setFillViewport(false);
        scroll.setVerticalScrollBarEnabled(false);
        scroll.setBackground(SpaceTheme.shape(SpaceTheme.GLASS_HIGH, SpaceTheme.dp(context, 24),
            SpaceTheme.dp(context, 2), SpaceTheme.CYAN));
        card = new LinearLayout(context);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(SpaceTheme.dp(context, 20), SpaceTheme.dp(context, 18),
            SpaceTheme.dp(context, 20), SpaceTheme.dp(context, 18));
        scroll.addView(card, new ScrollView.LayoutParams(-1, -2));

        int maxWidth = Math.min(SpaceTheme.dp(context, 480), getResources().getDisplayMetrics().widthPixels - margin * 2);
        boolean bottomSheet = SpaceTheme.phone(context) &&
            context.getResources().getConfiguration().screenHeightDp >= 480;
        FrameLayout.LayoutParams frame = new FrameLayout.LayoutParams(maxWidth, -2,
            bottomSheet ? Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL : Gravity.CENTER);
        frame.bottomMargin = bottomSheet ? margin : 0;
        addView(scroll, frame);

        // Title and close.
        LinearLayout header = new LinearLayout(context);
        header.setGravity(Gravity.CENTER_VERTICAL);
        TextView title = SpaceTheme.label(context, t("Connexion Amazon"), 20, SpaceTheme.TEXT, true);
        header.addView(title, new LinearLayout.LayoutParams(0, -2, 1));
        TextView close = SpaceTheme.label(context, "✕", 20, SpaceTheme.SECONDARY, true, Gravity.CENTER);
        close.setBackground(SpaceTheme.shape(SpaceTheme.GLASS, SpaceTheme.dp(context, 18),
            SpaceTheme.dp(context, 1), SpaceTheme.RING));
        close.setFocusable(true);
        close.setOnClickListener(view -> {
            if (!busy) actions.close();
        });
        header.addView(close, new LinearLayout.LayoutParams(SpaceTheme.dp(context, 36), SpaceTheme.dp(context, 36)));
        card.addView(header);

        // The country and the buttons of a first sign-in.
        guestRows = new LinearLayout(context);
        guestRows.setOrientation(LinearLayout.VERTICAL);
        guestRows.setPadding(0, SpaceTheme.dp(context, 14), 0, 0);
        guestRows.addView(SpaceTheme.label(context, t("Pays du compte"), 11, SpaceTheme.SECONDARY, false));
        marketsSpinner = new Spinner(context);
        ArrayAdapter<String> regions = new ArrayAdapter<String>(context, android.R.layout.simple_spinner_item,
            marketLabels()) {
            @Override public View getView(int position, View convert, android.view.ViewGroup parent) {
                TextView line = SpaceTheme.label(context, getItem(position), 15, SpaceTheme.TEXT, true);
                line.setPadding(SpaceTheme.dp(context, 14), SpaceTheme.dp(context, 10),
                    SpaceTheme.dp(context, 14), SpaceTheme.dp(context, 10));
                return line;
            }

            @Override public View getDropDownView(int position, View convert, android.view.ViewGroup parent) {
                TextView line = SpaceTheme.label(context, getItem(position), 15, SpaceTheme.TEXT, false);
                line.setPadding(SpaceTheme.dp(context, 18), SpaceTheme.dp(context, 12),
                    SpaceTheme.dp(context, 18), SpaceTheme.dp(context, 12));
                line.setBackgroundColor(Color.TRANSPARENT);
                return line;
            }
        };
        regions.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        marketsSpinner.setAdapter(regions);
        marketsSpinner.setBackground(SpaceTheme.shape(SpaceTheme.GLASS, SpaceTheme.dp(context, 23),
            SpaceTheme.dp(context, 1), SpaceTheme.RING));
        marketsSpinner.setPopupBackgroundDrawable(SpaceTheme.shape(SpaceTheme.GLASS_HIGH,
            SpaceTheme.dp(context, 18), SpaceTheme.dp(context, 1), SpaceTheme.RING));
        marketsSpinner.setFocusable(true);
        marketsSpinner.setPadding(SpaceTheme.dp(context, 8), 0, SpaceTheme.dp(context, 8), 0);
        int selected = Math.max(0, Math.min(preferredMarket, marketLabels().length - 1));
        marketsSpinner.setSelection(selected);
        LinearLayout.LayoutParams spinnerSize = new LinearLayout.LayoutParams(-1, SpaceTheme.dp(context, 48));
        spinnerSize.topMargin = SpaceTheme.dp(context, 6);
        guestRows.addView(marketsSpinner, spinnerSize);
        create = SpaceTheme.button(context, t("Créer un code"), true, () -> {
            if (!busy) actions.create(marketsSpinner.getSelectedItemPosition());
        });
        LinearLayout.LayoutParams primarySize = new LinearLayout.LayoutParams(-1, SpaceTheme.dp(context, 50));
        primarySize.topMargin = SpaceTheme.dp(context, 12);
        guestRows.addView(create, primarySize);
        Button settings = SpaceTheme.button(context, t("Réglages"), false, actions::settings);
        LinearLayout.LayoutParams settingsSize = new LinearLayout.LayoutParams(-1, SpaceTheme.dp(context, 44));
        settingsSize.topMargin = SpaceTheme.dp(context, 8);
        guestRows.addView(settings, settingsSize);
        card.addView(guestRows);

        // A saved account that cannot load: the same sheet retries or signs out.
        savedRows = new LinearLayout(context);
        savedRows.setOrientation(LinearLayout.VERTICAL);
        savedRows.setPadding(0, SpaceTheme.dp(context, 14), 0, 0);
        retry = SpaceTheme.button(context, t("Réessayer le chargement"), true, () -> {
            if (!busy) actions.retry();
        });
        savedRows.addView(retry, new LinearLayout.LayoutParams(-1, SpaceTheme.dp(context, 50)));
        Button signOut = SpaceTheme.button(context, t("Se déconnecter"), false, actions::signOut);
        LinearLayout.LayoutParams signOutSize = new LinearLayout.LayoutParams(-1, SpaceTheme.dp(context, 44));
        signOutSize.topMargin = SpaceTheme.dp(context, 8);
        savedRows.addView(signOut, signOutSize);
        Button settingsSaved = SpaceTheme.button(context, t("Réglages"), false, actions::settings);
        savedRows.addView(settingsSaved, signOutSize);
        savedRows.setVisibility(saved ? View.VISIBLE : View.GONE);
        card.addView(savedRows);
        guestRows.setVisibility(saved ? View.GONE : View.VISIBLE);

        // The device code: QR, code, address, copy and open.
        codeRows = new LinearLayout(context);
        codeRows.setOrientation(LinearLayout.VERTICAL);
        codeRows.setPadding(0, SpaceTheme.dp(context, 16), 0, 0);
        codeRows.setVisibility(View.GONE);
        qrView = new ImageView(context);
        qrView.setScaleType(ImageView.ScaleType.FIT_CENTER);
        qrView.setBackground(SpaceTheme.shape(Color.WHITE, SpaceTheme.dp(context, 12), 0, 0));
        qrView.setPadding(SpaceTheme.dp(context, 8), SpaceTheme.dp(context, 8),
            SpaceTheme.dp(context, 8), SpaceTheme.dp(context, 8));
        int qrSide = SpaceTheme.dp(context, 150);
        LinearLayout.LayoutParams qrSize = new LinearLayout.LayoutParams(qrSide, qrSide);
        qrSize.gravity = Gravity.CENTER_HORIZONTAL;
        codeRows.addView(qrView, qrSize);
        TextView scan = SpaceTheme.label(context, t("Scanne le QR code et saisis le code Amazon."),
            12, SpaceTheme.SECONDARY, false, Gravity.CENTER);
        scan.setSingleLine(false);
        scan.setMaxLines(2);
        LinearLayout.LayoutParams scanSize = new LinearLayout.LayoutParams(-1, -2);
        scanSize.topMargin = SpaceTheme.dp(context, 10);
        codeRows.addView(scan, scanSize);
        codeView = SpaceTheme.label(context, "", 30, SpaceTheme.TEXT, true, Gravity.CENTER);
        codeView.setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
        codeView.setLetterSpacing(.12f);
        codeView.setTextIsSelectable(true);
        codeRows.addView(codeView, scanSize);
        addressView = SpaceTheme.label(context, "", 11, SpaceTheme.CYAN, false, Gravity.CENTER);
        addressView.setSingleLine(false);
        addressView.setMaxLines(2);
        codeRows.addView(addressView, scanSize);
        LinearLayout codeActions = new LinearLayout(context);
        codeActions.setOrientation(LinearLayout.HORIZONTAL);
        copy = SpaceTheme.button(context, t("Copier le code"), false, () -> actions.copy(code));
        openPage = SpaceTheme.button(context, t("Ouvrir Amazon"), true, () -> actions.open(url));
        LinearLayout.LayoutParams half = new LinearLayout.LayoutParams(0, SpaceTheme.dp(context, 46), 1);
        half.topMargin = SpaceTheme.dp(context, 12);
        codeActions.addView(copy, half);
        LinearLayout.LayoutParams openSize = new LinearLayout.LayoutParams(0, SpaceTheme.dp(context, 46), 1);
        openSize.topMargin = SpaceTheme.dp(context, 12);
        openSize.setMarginStart(SpaceTheme.dp(context, 10));
        codeActions.addView(openPage, openSize);
        codeRows.addView(codeActions);
        card.addView(codeRows);

        // Live status and the cancel button while a job runs.
        statusView = SpaceTheme.label(context, "", 12, SpaceTheme.SECONDARY, false);
        statusView.setSingleLine(false);
        statusView.setMaxLines(3);
        statusView.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
        LinearLayout.LayoutParams statusSize = new LinearLayout.LayoutParams(-1, -2);
        statusSize.topMargin = SpaceTheme.dp(context, 12);
        card.addView(statusView, statusSize);
        progress = new ProgressBar(context);
        progress.setIndeterminate(true);
        progress.setIndeterminateTintList(ColorStateList.valueOf(SpaceTheme.CYAN));
        progress.setVisibility(View.GONE);
        LinearLayout.LayoutParams progressSize = new LinearLayout.LayoutParams(SpaceTheme.dp(context, 26),
            SpaceTheme.dp(context, 26));
        progressSize.gravity = Gravity.CENTER_HORIZONTAL;
        progressSize.topMargin = SpaceTheme.dp(context, 8);
        card.addView(progress, progressSize);
        cancel = SpaceTheme.button(context, t("Annuler"), false, actions::cancel);
        cancel.setVisibility(View.GONE);
        LinearLayout.LayoutParams cancelSize = new LinearLayout.LayoutParams(-1, SpaceTheme.dp(context, 44));
        cancelSize.topMargin = SpaceTheme.dp(context, 8);
        card.addView(cancel, cancelSize);

        scroll.post(() -> {
            int maxHeight = getResources().getDisplayMetrics().heightPixels - margin * 2;
            if (scroll.getHeight() > maxHeight) {
                FrameLayout.LayoutParams capped = (FrameLayout.LayoutParams) scroll.getLayoutParams();
                capped.height = maxHeight;
                scroll.setLayoutParams(capped);
            }
        });
        if (saved && retry != null) retry.requestFocus();
        else if (create != null) create.requestFocus();
        else close.requestFocus();
    }

    private String[] marketLabels() {
        String[] labels = new String[Math.max(1, markets.length / 2)];
        for (int i = 0; i < labels.length && 2 * i + 1 < markets.length; i++) labels[i] = markets[2 * i + 1];
        return labels;
    }

    void setBusy(boolean value, boolean cancellable) {
        busy = value;
        if (create != null) create.setEnabled(!value);
        if (retry != null) retry.setEnabled(!value);
        if (marketsSpinner != null) marketsSpinner.setEnabled(!value);
        // The code and its copy/open buttons stay usable while LunaONE waits
        // for Amazon to confirm the sign-in.
        if (guestRows != null) for (int i = 0; i < guestRows.getChildCount(); i++) guestRows.getChildAt(i).setEnabled(!value);
        if (savedRows != null) for (int i = 0; i < savedRows.getChildCount(); i++) savedRows.getChildAt(i).setEnabled(!value);
        if (progress != null) progress.setVisibility(value ? View.VISIBLE : View.GONE);
        if (cancel != null) cancel.setVisibility(value && cancellable ? View.VISIBLE : View.GONE);
        if (value && cancellable && cancel != null && !showsCode()) cancel.requestFocus();
    }

    void setStatus(String message) {
        if (statusView != null) statusView.setText(message == null ? "" : message);
    }

    void showCode(String code, String url) {
        this.code = code == null ? "" : code;
        this.url = url == null ? "" : url;
        guestRows.setVisibility(View.GONE);
        savedRows.setVisibility(View.GONE);
        codeRows.setVisibility(View.VISIBLE);
        codeView.setText(this.code);
        addressView.setText(this.url);
        byte[] cells = actions.qr(this.url);
        if (cells != null && cells.length > 0) {
            int side = (int) Math.sqrt(cells.length);
            int scale = 6;
            int[] pixels = new int[side * side * scale * scale];
            for (int py = 0; py < side * scale; py++)
                for (int px = 0; px < side * scale; px++)
                    pixels[py * side * scale + px] = cells[py / scale * side + px / scale] == 0 ? Color.WHITE : 0xff06101f;
            qrView.setImageBitmap(Bitmap.createBitmap(pixels, side * scale, side * scale, Bitmap.Config.ARGB_8888));
        }
        if (scroll != null) scroll.post(() -> scroll.fullScroll(View.FOCUS_DOWN));
        if (openPage != null) openPage.requestFocus();
        else requestFocus();
    }

    void reset() {
        code = "";
        url = "";
        if (codeRows != null) codeRows.setVisibility(View.GONE);
        if (guestRows != null) guestRows.setVisibility(saved ? View.GONE : View.VISIBLE);
        if (savedRows != null) savedRows.setVisibility(saved ? View.VISIBLE : View.GONE);
        setStatus("");
        setBusy(false, true);
        if (saved && retry != null) retry.requestFocus();
        else if (create != null) create.requestFocus();
    }

    boolean showsCode() { return codeRows != null && codeRows.getVisibility() == View.VISIBLE; }
}
