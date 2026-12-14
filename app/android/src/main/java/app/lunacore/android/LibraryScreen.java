// SPDX-License-Identifier: GPL-3.0-only
package app.lunacore.android;

import android.app.Activity;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.os.Handler;
import android.os.Looper;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.function.Function;
import java.util.function.Supplier;

/**
 * The LunaONE dashboard: the space console, sized in dp for phones, tablets and
 * televisions. It shows the game library when signed in, a sign-in prompt
 * inside the same dashboard when not, and a notification while it reconnects.
 */
final class LibraryScreen extends FrameLayout {
    static final class Content {
        record Game(String title, String cover, String backdrop, String offer, String metadata, String access) {}

        final String plan, name, avatar;
        final ArrayList<Game> games = new ArrayList<>();

        Content(String[] fields) {
            // JNI payload: plan, profile name, avatar, then six fields per game.
            if (fields.length < 3 || (fields.length - 3) % 6 != 0)
                throw new IllegalArgumentException("Invalid LunaONE catalog");
            plan = fields[0];
            name = fields[1];
            avatar = fields[2];
            for (int i = 3; i < fields.length; i += 6)
                games.add(new Game(fields[i], fields[i + 1], fields[i + 2], fields[i + 3], fields[i + 4], fields[i + 5]));
        }

        static Content empty() { return new Content(new String[]{"", "", ""}); }
    }

    interface Actions {
        void selection(int index);
        void play(int index);
        void section(int index);
        void search();
        void login();
        void account();
        void settings();
        void cancel();
    }

    private static final int PAGE_SIZE = 10;

    private final Content content;
    private final Actions actions;
    private final Function<String, String> translate;
    private final Supplier<String> systemStatus;
    private final boolean signedIn, tv, simple;
    private final int section;
    private final String query;
    private final ArrayList<View> controls = new ArrayList<>();
    private final ArrayList<FrameLayout> covers = new ArrayList<>();
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Runnable tick = this::updateSystemStatus;
    private final Runnable rebuild = this::render;
    private final Runnable hide = this::hideBanner;
    private final Runnable backdropLoader = this::loadBackdrop;

    private int selected, first;
    private int insetLeft, insetTop, insetRight, insetBottom;
    private boolean phone, large, busy, cancelling;
    private float widthDp, heightDp;
    private String message = "", banner = "";
    private boolean bannerBusy;
    private ImageView backdrop;
    private TextView title, offer, metadata, status, system;
    private Button play, cancel;
    private FrameLayout activeNav;
    private LinearLayout bannerBox;
    private HorizontalScrollView strip;
    private android.widget.ScrollView listScroll;

    LibraryScreen(Activity activity, Content content, boolean signedIn, int selected, int section, String query,
                  boolean tv, boolean simple, Function<String, String> translate, Supplier<String> systemStatus,
                  Actions actions) {
        super(activity);
        this.content = content;
        this.signedIn = signedIn;
        this.selected = content.games.isEmpty() ? 0 : Math.max(0, Math.min(selected, content.games.size() - 1));
        this.section = section;
        this.query = query;
        this.tv = tv;
        this.simple = simple;
        this.translate = translate;
        this.systemStatus = systemStatus;
        this.actions = actions;
        setBackgroundColor(SpaceTheme.SPACE);
        setOnApplyWindowInsetsListener((view, insets) -> {
            insetLeft = insets.getSystemWindowInsetLeft();
            insetTop = insets.getSystemWindowInsetTop();
            insetRight = insets.getSystemWindowInsetRight();
            insetBottom = insets.getSystemWindowInsetBottom();
            scheduleRender();
            return insets;
        });
    }

    private String t(String key) { return translate.apply(key); }

    @Override protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        scheduleRender();
    }

    @Override protected void onDetachedFromWindow() {
        handler.removeCallbacks(rebuild);
        handler.removeCallbacks(backdropLoader);
        handler.removeCallbacks(tick);
        super.onDetachedFromWindow();
    }

    private void scheduleRender() {
        handler.removeCallbacks(rebuild);
        if (getWidth() > 0 && getHeight() > 0) post(rebuild);
    }

    void setStatus(String value) {
        message = value == null ? "" : value;
        if (status != null) status.setText(message);
    }

    /** A notification inside the dashboard, for reconnecting and for success. */
    void setBanner(String text, boolean working) {
        banner = text == null ? "" : text;
        bannerBusy = working;
        if (bannerBox != null) fillBanner();
        handler.removeCallbacks(hide);
        if (!banner.isEmpty() && !working) handler.postDelayed(hide, 3500);
    }

    private void hideBanner() {
        banner = "";
        bannerBusy = false;
        if (bannerBox != null) fillBanner();
    }

    void setBusy(boolean value, boolean cancelling) {
        busy = value;
        this.cancelling = cancelling;
        for (View control : controls) control.setEnabled(!busy);
        if (cancel == null) return;
        cancel.setVisibility(busy ? VISIBLE : GONE);
        cancel.setEnabled(busy && !cancelling);
        if (tv && cancel.isEnabled()) cancel.requestFocus();
    }

    private void render() {
        float usableWidth = getWidth() - insetLeft - insetRight;
        float usableHeight = getHeight() - insetTop - insetBottom;
        if (usableWidth < 1 || usableHeight < 1) return;
        float density = getResources().getDisplayMetrics().density;
        widthDp = usableWidth / density;
        heightDp = usableHeight / density;
        phone = widthDp < 600;
        large = !phone && widthDp >= 960;

        removeAllViews();
        controls.clear();
        covers.clear();
        activeNav = null;
        system = null;
        bannerBox = null;

        addBackdrop();
        addHeader();
        if (phone) addDock();
        else if (!large) addTabs();
        addBanner();
        if (!signedIn) addWelcome();
        else if (content.games.isEmpty()) addEmptyState();
        else {
            addHeading();
            addCarousel();
            addDetails();
        }
        addFooter();

        refreshSelection(true);
        setBusy(busy, cancelling);
        updateSystemStatus();
    }

    private void addBackdrop() {
        addView(new SpaceTheme.Backdrop(getContext()), fullFrame());
        if (!signedIn || content.games.isEmpty()) return;
        backdrop = new ImageView(getContext());
        backdrop.setScaleType(ImageView.ScaleType.CENTER_CROP);
        addView(backdrop, fullFrame());
        View shade = new View(getContext());
        shade.setBackground(new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
            new int[]{0xbd0b1020, 0x55101830, 0x28101830, 0xd9060a18, 0xff060a18}));
        addView(shade, fullFrame());
    }

    private FrameLayout.LayoutParams fullFrame() {
        FrameLayout.LayoutParams frame = new FrameLayout.LayoutParams(-1, -1);
        frame.leftMargin = insetLeft;
        frame.topMargin = insetTop;
        frame.rightMargin = insetRight;
        frame.bottomMargin = insetBottom;
        return frame;
    }

    private float margin() { return phone ? 18 : large ? 40 : 28; }

    private float headerHeight() { return phone ? 56 : large ? 76 : 64; }

    private float contentTop() {
        if (phone) return headerHeight() + 10;
        if (large) return headerHeight() + 8;
        return headerHeight() + 8 + 54 + 10;
    }

    private float hintsY() {
        if (phone) return heightDp - 76 - 20;
        return heightDp - 26;
    }

    private void addHeader() {
        View glass = new View(getContext());
        glass.setBackgroundColor(0xe6080e20);
        place(this, glass, 0, 0, widthDp, headerHeight());

        float logo = phone ? 36 : large ? 46 : 40;
        float logoX = margin(), logoY = (headerHeight() - logo) / 2;
        ImageView icon = new ImageView(getContext());
        icon.setImageResource(R.drawable.luna_icon);
        icon.setBackground(SpaceTheme.shape(SpaceTheme.GLASS, px(logo * .3f), 0, 0));
        icon.setClipToOutline(true);
        icon.setScaleType(ImageView.ScaleType.CENTER_CROP);
        place(this, icon, logoX, logoY, logo, logo);

        TextView name = SpaceTheme.label(getContext(), "LunaONE", phone ? 20 : large ? 24 : 22,
            SpaceTheme.TEXT, true);
        place(this, name, logoX + logo + (phone ? 8 : 12), logoY, phone ? 110 : 170, logo);

        if (large) addTabsInline();
        else if (phone) addStatus(widthDp - margin(), headerHeight());
        // A tablet adds the account and settings discs with its tab row.
    }

    private void addTabsInline() {
        float x = margin() + 200;
        addTab(x, t("Top 10"), "trophy", section == 0 && query.isEmpty(), 0, false);
        // The tabs are placed with their measured widths, one after another.
        float width = tabWidth(t("Top 10"));
        addTab(x + width + 6, t("Reprendre"), "clock", section == 1 && query.isEmpty(), 1, false);
        x += width + 6 + tabWidth(t("Reprendre")) + 6;
        addTab(x, t("Tous les jeux"), "grid", section >= 2 && query.isEmpty(), 2, false);
        x += tabWidth(t("Tous les jeux")) + 6;
        addTab(x, t("Rechercher"), "search", !query.isEmpty(), 3, false);
        addHeaderActions();
    }

    private float tabWidth(String text) {
        float size = 14;
        return Math.min(180, text.length() * size * .62f + 52);
    }

    private void addTabs() {
        float margin = margin();
        float total = widthDp - margin * 2;
        float item = Math.min(140, total / 4);
        float x = margin + (total - item * 4) / 2;
        float y = headerHeight() + 6;
        View glass = new View(getContext());
        glass.setBackground(SpaceTheme.shape(0xf20c1329, px(20), 0, 0));
        place(this, glass, x - 8, y - 2, item * 4 + 16, 54);
        String[] labels = {t("Top 10"), t("Reprendre"), t("Tous les jeux"), t("Rechercher")};
        String[] icons = {"trophy", "clock", "grid", "search"};
        for (int i = 0; i < 4; i++) addTab(x + i * item, labels[i], icons[i],
            i == 3 ? !query.isEmpty() : (i < 2 ? section == i : section >= 2) && query.isEmpty(), i, true, item);
        addHeaderActions();
    }

    private void addTab(float x, String text, String icon, boolean selected, int index, boolean inline) {
        addTab(x, text, icon, selected, index, inline, 0);
    }

    private void addTab(float x, String text, String icon, boolean selected, int index, boolean inline, float width) {
        FrameLayout box = new FrameLayout(getContext());
        box.setFocusable(true);
        box.setClickable(true);
        box.setContentDescription(text);
        box.setId(View.generateViewId());
        float w = width > 0 ? width : tabWidth(text);
        float h = 42;
        float glyph = 18;
        if (inline) {
            // Tablet row: icon over a caption.
            glyph = 20;
            LineIcon glyphView = new LineIcon(getContext(), icon, selected ? SpaceTheme.CYAN : SpaceTheme.TEXT);
            place(box, glyphView, (w - glyph) / 2, 6, glyph, glyph);
            TextView caption = SpaceTheme.label(getContext(), text, 10, selected ? SpaceTheme.TEXT : SpaceTheme.SECONDARY,
                true, Gravity.CENTER);
            place(box, caption, 0, 28, w, 22);
            box.setBackground(SpaceTheme.shape(selected ? SpaceTheme.CYAN_FAINT : Color.TRANSPARENT, px(14),
                selected ? px(1.4f) : 0, SpaceTheme.CYAN));
        } else {
            LineIcon glyphView = new LineIcon(getContext(), icon, selected ? SpaceTheme.CYAN : SpaceTheme.TEXT);
            place(box, glyphView, 14, (h - glyph) / 2, glyph, glyph);
            TextView caption = SpaceTheme.label(getContext(), text, 14, selected ? SpaceTheme.TEXT : SpaceTheme.SECONDARY,
                true);
            caption.setGravity(Gravity.CENTER_VERTICAL);
            place(box, caption, 14 + glyph + 8, 0, w - glyph - 32, h);
            box.setBackground(SpaceTheme.shape(selected ? SpaceTheme.CYAN_FAINT : Color.TRANSPARENT, px(22),
                selected ? px(1.4f) : 0, SpaceTheme.CYAN));
        }
        box.setOnFocusChangeListener((view, focused) -> box.setBackground(SpaceTheme.shape(
            focused || selected ? SpaceTheme.CYAN_FAINT : Color.TRANSPARENT, px(14),
            focused || selected ? px(1.6f) : 0, SpaceTheme.CYAN)));
        box.setOnClickListener(view -> {
            if (busy) return;
            if (!signedIn || index == 3) actions.search();
            else actions.section(index);
        });
        controls.add(box);
        if (selected) activeNav = box;
        float y;
        if (inline) y = headerHeight() + 6;
        else y = 16;
        place(this, box, x, y, w, inline ? 54 : 42);
    }

    private void addHeaderActions() {
        float size = large ? 64 : 56;
        float x = widthDp - margin() - size;
        accountAction(x, size);
        settingsAction(x - size - 10, size);
    }

    private void accountAction(float x, float size) {
        FrameLayout box = new FrameLayout(getContext());
        box.setFocusable(true);
        box.setClickable(true);
        box.setContentDescription(t("Compte"));
        box.setId(View.generateViewId());
        float disc = size - 14;
        FrameLayout holder = new FrameLayout(getContext());
        holder.setBackground(SpaceTheme.shape(SpaceTheme.GLASS, px(disc / 2), px(1), SpaceTheme.RING));
        holder.setClipToOutline(true);
        place(box, holder, (size - disc) / 2, 1, disc, disc);
        if (!content.avatar.isEmpty()) {
            ImageView photo = new ImageView(getContext());
            photo.setScaleType(ImageView.ScaleType.CENTER_CROP);
            place(holder, photo, 0, 0, disc, disc);
            Artwork.show(photo, content.avatar);
        } else {
            LineIcon icon = new LineIcon(getContext(), "account", SpaceTheme.TEXT);
            place(holder, icon, disc / 4, disc / 4, disc / 2, disc / 2);
        }
        TextView caption = SpaceTheme.label(getContext(), t("Compte"), 10, SpaceTheme.SECONDARY, true, Gravity.CENTER);
        place(box, caption, 0, disc + 2, size, 16);
        box.setOnClickListener(view -> {
            if (busy) return;
            actions.account();
        });
        controls.add(box);
        place(this, box, x, 8, size, size);
    }

    private void settingsAction(float x, float size) {
        FrameLayout box = new FrameLayout(getContext());
        box.setFocusable(true);
        box.setClickable(true);
        box.setContentDescription(t("Réglages"));
        box.setId(View.generateViewId());
        float disc = size - 14;
        FrameLayout holder = new FrameLayout(getContext());
        holder.setBackground(SpaceTheme.shape(SpaceTheme.GLASS, px(disc / 2), px(1), SpaceTheme.RING));
        LineIcon icon = new LineIcon(getContext(), "settings", SpaceTheme.TEXT);
        place(holder, icon, disc / 4, disc / 4, disc / 2, disc / 2);
        place(box, holder, (size - disc) / 2, 1, disc, disc);
        TextView caption = SpaceTheme.label(getContext(), t("Réglages"), 10, SpaceTheme.SECONDARY, true, Gravity.CENTER);
        place(box, caption, 0, disc + 2, size, 16);
        box.setOnClickListener(view -> {
            if (busy) return;
            actions.settings();
        });
        controls.add(box);
        place(this, box, x, 8, size, size);
    }

    private void addStatus(float rightEdge, float height) {
        TextView summary = SpaceTheme.label(getContext(), "", 11, SpaceTheme.SECONDARY, false, Gravity.CENTER);
        summary.setBackground(SpaceTheme.shape(SpaceTheme.GLASS, px(14), px(1), SpaceTheme.RING));
        float w = phone ? 122 : large ? 230 : 160;
        summary.setTextSize(TypedValue.COMPLEX_UNIT_SP, phone ? 10 : 11);
        float x = Math.max(margin(), rightEdge - w - 12);
        place(this, summary, x, (height - 26) / 2, w, 26);
        system = summary;
    }

    private void addDock() {
        float dockH = 76, x = margin(), y = heightDp - dockH - 12;
        View glass = new View(getContext());
        glass.setBackground(SpaceTheme.shape(0xf20c1329, px(26), px(1.2f), SpaceTheme.RING));
        place(this, glass, x, y, widthDp - margin() * 2, dockH);
        float inner = widthDp - margin() * 2 - 12, item = inner / 6;
        String[] labels = {t("Top 10"), t("Reprendre"), t("Tous les jeux"), t("Rechercher"), t("Compte"), t("Réglages")};
        String[] icons = {"trophy", "clock", "grid", "search", "account", "settings"};
        for (int i = 0; i < 6; i++) {
            boolean selected = i < 3 ? (i < 2 ? section == i : section >= 2) && query.isEmpty() :
                i == 3 && !query.isEmpty();
            dockItem(x + 6 + i * item, y + 4, item, dockH - 8, labels[i], icons[i], i, selected);
        }
    }

    private void dockItem(float x, float y, float w, float h, String text, String icon, int index, boolean selected) {
        FrameLayout box = new FrameLayout(getContext());
        box.setFocusable(true);
        box.setClickable(true);
        box.setContentDescription(text);
        box.setId(View.generateViewId());
        float glyph = 22;
        LineIcon view = new LineIcon(getContext(), icon, selected ? SpaceTheme.CYAN : SpaceTheme.TEXT);
        place(box, view, (w - glyph) / 2, 6, glyph, glyph);
        TextView caption = SpaceTheme.label(getContext(), text, 8.5f, selected ? SpaceTheme.TEXT : SpaceTheme.SECONDARY,
            true, Gravity.CENTER);
        caption.setSingleLine(false);
        caption.setMaxLines(2);
        caption.setEllipsize(TextUtils.TruncateAt.END);
        place(box, caption, 2, 30, w - 4, 30);
        Runnable decorate = () -> box.setBackground(SpaceTheme.shape(
            selected ? SpaceTheme.CYAN_FAINT : Color.TRANSPARENT, px(16),
            selected || box.hasFocus() ? px(1.6f) : 0, SpaceTheme.CYAN));
        box.setOnFocusChangeListener((v, focused) -> decorate.run());
        decorate.run();
        box.setOnClickListener(v -> {
            if (busy) return;
            if (index == 3) actions.search();
            else if (index == 4) actions.account();
            else if (index == 5) actions.settings();
            else if (!signedIn) actions.login();
            else actions.section(index);
        });
        controls.add(box);
        if (selected) activeNav = box;
        place(this, box, x, y, w, h);
    }

    private void addBanner() {
        bannerBox = new LinearLayout(getContext());
        bannerBox.setOrientation(LinearLayout.HORIZONTAL);
        bannerBox.setGravity(Gravity.CENTER_VERTICAL);
        bannerBox.setBackground(SpaceTheme.shape(0xf2101830, px(18), px(1.4f), SpaceTheme.CYAN));
        float w = Math.min(widthDp - margin() * 2, 420);
        // Above the phone dock, under the header everywhere else.
        float y = phone ? heightDp - 76 - 12 - 48 : headerHeight() + 8;
        place(this, bannerBox, (widthDp - w) / 2, y, w, 40);
        fillBanner();
    }

    private void fillBanner() {
        if (bannerBox == null) return;
        bannerBox.removeAllViews();
        bannerBox.setVisibility(banner.isEmpty() ? GONE : VISIBLE);
        if (banner.isEmpty()) return;
        if (bannerBusy) {
            ProgressBar spinner = new ProgressBar(getContext());
            spinner.setIndeterminate(true);
            spinner.setIndeterminateTintList(android.content.res.ColorStateList.valueOf(SpaceTheme.CYAN));
            LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(px(20), px(20));
            size.setMarginStart(px(14));
            size.setMarginEnd(px(8));
            bannerBox.addView(spinner, size);
        }
        TextView text = SpaceTheme.label(getContext(), banner, 12, SpaceTheme.TEXT, true);
        text.setSingleLine(false);
        text.setMaxLines(2);
        text.setPadding(px(bannerBusy ? 0 : 14), 0, px(14), 0);
        bannerBox.addView(text, new LinearLayout.LayoutParams(0, -2, 1));
        bannerBox.setAlpha(0f);
        bannerBox.animate().alpha(1f).setDuration(160).start();
    }

    private void addWelcome() {
        float w = Math.min(widthDp - margin() * 2, phone ? 380 : 640);
        float h = Math.min(phone ? 320 : 300, hintsY() - contentTop() - 12);
        float x = (widthDp - w) / 2, y = contentTop() + Math.max(0, (hintsY() - contentTop() - h) / 2);
        LinearLayout card = new LinearLayout(getContext());
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(px(22), px(22), px(22), px(20));
        card.setBackground(SpaceTheme.shape(0xf2101830, px(24), px(1.6f), SpaceTheme.RING));
        TextView eyebrow = SpaceTheme.label(getContext(), t("Connexion Amazon"), 11, SpaceTheme.CYAN, true);
        card.addView(eyebrow);
        TextView title = SpaceTheme.label(getContext(), t("Ton espace de jeu Luna"),
            phone ? 24 : 26, SpaceTheme.TEXT, true);
        title.setSingleLine(false);
        title.setMaxLines(2);
        LinearLayout.LayoutParams titleSize = new LinearLayout.LayoutParams(-1, -2);
        titleSize.topMargin = px(8);
        card.addView(title, titleSize);
        TextView tagline = SpaceTheme.label(getContext(),
            t("Connecte ton compte Amazon pour parcourir le catalogue et lancer une partie."),
            phone ? 13 : 14, SpaceTheme.SECONDARY, false);
        tagline.setSingleLine(false);
        tagline.setMaxLines(3);
        LinearLayout.LayoutParams taglineSize = new LinearLayout.LayoutParams(-1, -2);
        taglineSize.topMargin = px(10);
        card.addView(tagline, taglineSize);
        View spacer = new View(getContext());
        card.addView(spacer, new LinearLayout.LayoutParams(-1, 0, 1));
        Button signIn = SpaceTheme.button(getContext(), t("Se connecter"), true, actions::login);
        LinearLayout.LayoutParams signInSize = new LinearLayout.LayoutParams(-1, px(50));
        signInSize.topMargin = px(12);
        card.addView(signIn, signInSize);
        Button settings = SpaceTheme.button(getContext(), t("Réglages"), false, actions::settings);
        LinearLayout.LayoutParams settingsSize = new LinearLayout.LayoutParams(-1, px(44));
        settingsSize.topMargin = px(8);
        card.addView(settings, settingsSize);
        controls.add(signIn);
        controls.add(settings);
        addView(card, frame(x, y, w, h));
        if (tv) card.post(signIn::requestFocus);
    }

    private void addEmptyState() {
        float w = Math.min(widthDp - margin() * 2, 560);
        float h = Math.min(220, hintsY() - contentTop() - 12);
        float x = (widthDp - w) / 2, y = contentTop() + Math.max(0, (hintsY() - contentTop() - h) / 2);
        LinearLayout card = new LinearLayout(getContext());
        card.setOrientation(LinearLayout.VERTICAL);
        card.setGravity(Gravity.CENTER);
        card.setBackground(SpaceTheme.shape(0x66101830, px(22), px(1), SpaceTheme.RING));
        LineIcon icon = new LineIcon(getContext(), "grid", SpaceTheme.SECONDARY);
        card.addView(icon, new LinearLayout.LayoutParams(px(40), px(40)));
        TextView title = SpaceTheme.label(getContext(), t("Catalogue indisponible"), 18, SpaceTheme.TEXT, true,
            Gravity.CENTER);
        LinearLayout.LayoutParams titleSize = new LinearLayout.LayoutParams(-1, -2);
        titleSize.topMargin = px(12);
        card.addView(title, titleSize);
        TextView detail = SpaceTheme.label(getContext(), message, 12, SpaceTheme.SECONDARY, false, Gravity.CENTER);
        detail.setSingleLine(false);
        detail.setMaxLines(3);
        card.addView(detail);
        addView(card, frame(x, y, w, h));
    }

    private void addHeading() {
        float left = margin();
        float y = contentTop();
        View accent = new View(getContext());
        accent.setBackground(SpaceTheme.shape(SpaceTheme.CYAN, px(2), 0, 0));
        place(this, accent, left, y + 8, 4, 22);
        String heading = query.isEmpty() ? t(SECTIONS[section]) : t("Rechercher");
        TextView titleView = SpaceTheme.label(getContext(), heading, phone ? 20 : 22, SpaceTheme.TEXT, true);
        place(this, titleView, left + 14, y, phone ? widthDp * .5f : widthDp * .4f, 40);
        if (!content.games.isEmpty()) {
            String count = t("{} jeux").replace("{}", Integer.toString(content.games.size()));
            TextView amount = SpaceTheme.label(getContext(), count, 11, SpaceTheme.CYAN, true, Gravity.CENTER);
            amount.setBackground(SpaceTheme.shape(SpaceTheme.CYAN_FAINT, px(12), px(1), SpaceTheme.RING));
            float w = count.length() * 11 * .62f + 22;
            place(this, amount, left + 14 + heading.length() * (phone ? 11.4f : 12.6f) + 10, y + 9, w, 22);
        }
        status = SpaceTheme.label(getContext(), message, 12, SpaceTheme.SECONDARY, false, Gravity.END);
        status.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
        place(this, status, left, y + (phone ? 28 : 0), widthDp - left * 2, phone ? 22 : 40);
    }

    private void addCarousel() {
        float start = margin();
        float y = contentTop() + 44;
        float available = hintsY() - y - 12;
        float detailsHeight = phone ? 210 : large ? 180 : 160;
        float cardHeight = Math.min(phone ? 350 : large ? 300 : 260, available - detailsHeight - 16);
        cardHeight = Math.max(110, cardHeight);
        float cardWidth = cardHeight * .75f;

        LinearLayout track = new LinearLayout(getContext());
        if (simple) {
            cardWidth = Math.min(widthDp - 2 * start - 8, 620);
            cardHeight = 48;
            listScroll = new android.widget.ScrollView(getContext());
            listScroll.setFocusable(false);
            listScroll.setVerticalScrollBarEnabled(false);
            track.setOrientation(LinearLayout.VERTICAL);
            place(this, listScroll, start, y, cardWidth + 8, available);
            listScroll.addView(track, new android.widget.ScrollView.LayoutParams(-1, -2));
        } else {
            strip = new HorizontalScrollView(getContext());
            strip.setClipChildren(false);
            strip.setClipToPadding(false);
            strip.setHorizontalScrollBarEnabled(false);
            strip.setFocusable(false);
            place(this, strip, 0, y, widthDp, cardHeight + 20);
            track.setGravity(Gravity.CENTER_VERTICAL);
            track.setClipChildren(false);
            track.setPadding(px(start), 0, px(start), 0);
            strip.addView(track, new HorizontalScrollView.LayoutParams(-2, -1));
        }
        first = selected / PAGE_SIZE * PAGE_SIZE;
        int last = Math.min(first + PAGE_SIZE, content.games.size());
        for (int i = first; i < last; i++) {
            int index = i;
            Content.Game game = content.games.get(i);
            FrameLayout cover = new FrameLayout(getContext());
            cover.setId(View.generateViewId());
            cover.setContentDescription((section == 0 && query.isEmpty() ? "#" + (i + 1) + " " : "") + game.title());
            cover.setFocusable(true);
            cover.setClickable(true);
            cover.setClipToOutline(true);
            updateCover(cover, i == selected);
            boolean ranked = section == 0 && query.isEmpty();
            String label = simple && ranked ? "#" + (i + 1) + "  " + game.title() : game.title();
            TextView placeholder = SpaceTheme.label(getContext(), label, simple ? 16 : 14, SpaceTheme.SECONDARY, true);
            placeholder.setSingleLine(false);
            placeholder.setMaxLines(3);
            placeholder.setGravity(simple ? Gravity.START | Gravity.CENTER_VERTICAL : Gravity.CENTER);
            placeholder.setPadding(px(8), 0, px(8), 0);
            cover.addView(placeholder, new FrameLayout.LayoutParams(-1, -1));
            if (!simple) {
                ImageView portrait = new ImageView(getContext());
                portrait.setScaleType(ImageView.ScaleType.CENTER_CROP);
                cover.addView(portrait, new FrameLayout.LayoutParams(-1, -1));
                Artwork.show(portrait, game.cover());
                if (ranked) {
                    TextView rank = SpaceTheme.label(getContext(), "#" + (i + 1), 12, Color.WHITE, true, Gravity.CENTER);
                    rank.setBackground(SpaceTheme.shape(0xcc7a5cff, px(12), 0, 0));
                    place(cover, rank, 8, 8, 36, 24);
                }
                if (game.access().equals("locked")) {
                    LineIcon lock = new LineIcon(getContext(), "lock", SpaceTheme.TEXT);
                    lock.setBackground(SpaceTheme.shape(0xdd080e20, px(13), px(1), SpaceTheme.RING));
                    place(cover, lock, cardWidth - 34, 8, 26, 26);
                }
            }
            cover.setOnFocusChangeListener((view, focused) -> updateCover(cover, focused || index == selected));
            cover.setOnClickListener(view -> {
                if (busy) return;
                if (tv || index == selected) actions.play(index);
                else select(index, false);
            });
            LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(px(simple ? cardWidth : cardWidth),
                px(simple ? cardHeight : cardHeight));
            if (simple) size.bottomMargin = px(6);
            else size.rightMargin = px(cardWidth * .12f);
            track.addView(cover, size);
            covers.add(cover);
            controls.add(cover);
        }
        if (covers.isEmpty()) {
            TextView empty = SpaceTheme.label(getContext(), t("Aucun jeu dans cette rubrique."), 18,
                SpaceTheme.SECONDARY, false);
            place(this, empty, start + 10, y + 40, widthDp - start * 2, 40);
        }
    }

    private void addDetails() {
        float left = margin();
        float detailsHeight = phone ? 210 : large ? 180 : 160;
        float y = hintsY() - detailsHeight - 4;
        float w = widthDp - left * 2;
        LinearLayout card = new LinearLayout(getContext());
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(px(18), px(12), px(18), px(12));
        card.setBackground(SpaceTheme.shape(0xcc0c1428, px(20), px(1.2f), SpaceTheme.RING));
        title = SpaceTheme.label(getContext(), "", phone ? 23 : large ? 28 : 24, SpaceTheme.TEXT, true);
        title.setSingleLine(false);
        title.setMaxLines(2);
        card.addView(title);
        LinearLayout line = new LinearLayout(getContext());
        line.setGravity(Gravity.CENTER_VERTICAL);
        offer = SpaceTheme.label(getContext(), "", 11, SpaceTheme.GREEN, true, Gravity.CENTER);
        offer.setBackground(SpaceTheme.shape(0x336ef0c8, px(11), px(1), SpaceTheme.GREEN));
        offer.setPadding(px(10), px(3), px(10), px(3));
        metadata = SpaceTheme.label(getContext(), "", 11, SpaceTheme.SECONDARY, false);
        line.addView(offer);
        LinearLayout.LayoutParams metaSize = new LinearLayout.LayoutParams(0, -2, 1);
        metaSize.setMarginStart(px(8));
        line.addView(metadata, metaSize);
        LinearLayout.LayoutParams lineSize = new LinearLayout.LayoutParams(-1, -2);
        lineSize.topMargin = px(6);
        card.addView(line, lineSize);
        View spacer = new View(getContext());
        card.addView(spacer, new LinearLayout.LayoutParams(-1, 0, 1));
        LinearLayout bar = new LinearLayout(getContext());
        bar.setGravity(Gravity.CENTER_VERTICAL);
        int count = content.games.size();
        if (count > PAGE_SIZE) {
            int pages = (count + PAGE_SIZE - 1) / PAGE_SIZE;
            int page = first / PAGE_SIZE;
            Button before = pageButton("‹", -1);
            before.setVisibility(page > 0 ? VISIBLE : INVISIBLE);
            bar.addView(before, new LinearLayout.LayoutParams(px(34), px(34)));
            TextView index = SpaceTheme.label(getContext(), (page + 1) + " / " + pages, 11,
                SpaceTheme.SECONDARY, true, Gravity.CENTER);
            bar.addView(index, new LinearLayout.LayoutParams(px(58), px(34)));
            Button after = pageButton("›", 1);
            after.setVisibility(page + 1 < pages ? VISIBLE : INVISIBLE);
            bar.addView(after, new LinearLayout.LayoutParams(px(34), px(34)));
        }
        View fill = new View(getContext());
        bar.addView(fill, new LinearLayout.LayoutParams(0, 1, 1));
        play = SpaceTheme.button(getContext(), "▶   " + t("JOUER"), true, () -> actions.play(selected));
        play.setId(View.generateViewId());
        play.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
        LinearLayout.LayoutParams playSize = new LinearLayout.LayoutParams(phone ? -1 : px(210), px(48));
        playSize.setMarginStart(px(8));
        bar.addView(play, playSize);
        cancel = SpaceTheme.button(getContext(), t("Annuler"), false, actions::cancel);
        cancel.setVisibility(GONE);
        LinearLayout.LayoutParams cancelSize = new LinearLayout.LayoutParams(phone ? px(110) : px(120), px(44));
        cancelSize.setMarginStart(px(8));
        bar.addView(cancel, cancelSize);
        controls.remove(cancel);
        LinearLayout.LayoutParams barSize = new LinearLayout.LayoutParams(-1, px(50));
        barSize.topMargin = px(8);
        card.addView(bar, barSize);
        addView(card, frame(left, y, w, detailsHeight));
        for (int i = 0; i < covers.size(); i++) {
            FrameLayout cover = covers.get(i);
            if (!simple && i > 0) cover.setNextFocusLeftId(covers.get(i - 1).getId());
            if (!simple && i + 1 < covers.size()) cover.setNextFocusRightId(covers.get(i + 1).getId());
            if (simple && i > 0) cover.setNextFocusUpId(covers.get(i - 1).getId());
            else if (activeNav != null) cover.setNextFocusUpId(activeNav.getId());
            if (simple && i + 1 < covers.size()) cover.setNextFocusDownId(covers.get(i + 1).getId());
            else cover.setNextFocusDownId(play.getId());
        }
        play.setNextFocusDownId(activeNav == null ? play.getId() : activeNav.getId());
    }

    private Button pageButton(String text, int direction) {
        Button button = SpaceTheme.button(getContext(), text, false, () -> turnPage(direction));
        button.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        button.setContentDescription(direction < 0 ? t("Page précédente") : t("Page suivante"));
        controls.add(button);
        return button;
    }

    private void addFooter() {
        if (phone) return;
        try {
            String version = getContext().getPackageManager().getPackageInfo(getContext().getPackageName(), 0).versionName;
            TextView build = SpaceTheme.label(getContext(), "V" + version, 11, SpaceTheme.SECONDARY, false, Gravity.END);
            place(this, build, widthDp - margin() - 90, hintsY() + 2, 90, 22);
        } catch (PackageManager.NameNotFoundException ignored) {}
        String hint = t("Naviguer") + "   ·   " + t("Valider");
        TextView help = SpaceTheme.label(getContext(), hint, 11, SpaceTheme.SECONDARY, false);
        place(this, help, margin(), hintsY() + 2, widthDp - margin() * 2 - 100, 22);
    }

    private void updateSystemStatus() {
        handler.removeCallbacks(tick);
        if (system == null || !isAttachedToWindow()) return;
        String clock = android.text.format.DateFormat.getTimeFormat(getContext()).format(new java.util.Date());
        String summary = clock + systemStatus.get();
        if (!content.plan.isEmpty()) summary += "  │  " + content.plan;
        system.setText(summary);
        handler.postDelayed(tick, 30_000);
    }

    private void turnPage(int direction) {
        int next = direction > 0 ? first + PAGE_SIZE : first - 1;
        if (next < 0 || next >= content.games.size() || busy) return;
        selected = next;
        actions.selection(selected);
        render();
    }

    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        int key = event.getKeyCode();
        boolean firstCover = !covers.isEmpty() && covers.get(0).hasFocus();
        boolean lastCover = !covers.isEmpty() && covers.get(covers.size() - 1).hasFocus();
        if (!busy && event.getAction() == KeyEvent.ACTION_DOWN && !covers.isEmpty()) {
            if (key == (simple ? KeyEvent.KEYCODE_DPAD_UP : KeyEvent.KEYCODE_DPAD_LEFT) && firstCover && first > 0) {
                turnPage(-1);
                return true;
            }
            if (key == (simple ? KeyEvent.KEYCODE_DPAD_DOWN : KeyEvent.KEYCODE_DPAD_RIGHT) && lastCover &&
                first + covers.size() < content.games.size()) {
                turnPage(1);
                return true;
            }
        }
        return super.dispatchKeyEvent(event);
    }

    private void select(int index, boolean scrollImmediately) {
        if (index == selected && !scrollImmediately) return;
        selected = index;
        actions.selection(index);
        refreshSelection(scrollImmediately);
    }

    private void refreshSelection(boolean immediate) {
        if (play == null || covers.isEmpty()) {
            if (play != null) play.setVisibility(GONE);
            return;
        }
        if (selected >= content.games.size()) selected = 0;
        if (selected < first) first = selected / PAGE_SIZE * PAGE_SIZE;
        Content.Game game = content.games.get(selected);
        title.setText(game.title());
        offer.setText(game.offer());
        offer.setTextColor(game.access().equals("included") ? SpaceTheme.GREEN : SpaceTheme.VIOLET);
        offer.setBackground(SpaceTheme.shape(game.access().equals("included") ? 0x336ef0c8 : 0x33a98cff,
            px(11), px(1), game.access().equals("included") ? SpaceTheme.GREEN : SpaceTheme.VIOLET));
        offer.setVisibility(game.offer().isEmpty() ? GONE : VISIBLE);
        metadata.setText(game.metadata());
        play.setText((game.access().equals("locked") ? "" : "▶   ") + t("JOUER"));
        play.setContentDescription(game.access().equals("locked") ? t("Nécessite Luna Premium") : t("Jouer"));
        for (int i = 0; i < covers.size(); i++) updateCover(covers.get(i), first + i == selected);
        int selection = selected;
        FrameLayout current = covers.get(Math.max(0, selected - first));
        if (simple && listScroll != null) listScroll.post(() -> {
            if (selection == selected && current.isAttachedToWindow())
                current.requestRectangleOnScreen(new android.graphics.Rect(0, 0, current.getWidth(),
                    current.getHeight()), immediate);
        });
        else if (strip != null) strip.post(() -> {
            if (selection != selected || !current.isAttachedToWindow()) return;
            int target = Math.max(0, current.getLeft() - px(margin() + 16));
            if (immediate) strip.scrollTo(target, 0);
            else strip.smoothScrollTo(target, 0);
        });
        play.setNextFocusUpId(current.getId());
        if (activeNav != null) activeNav.setNextFocusDownId(current.getId());
        if (immediate && tv && !busy) current.requestFocus();
        handler.removeCallbacks(backdropLoader);
        handler.postDelayed(backdropLoader, immediate ? 0 : 130);
    }

    private void loadBackdrop() {
        if (backdrop != null && !content.games.isEmpty())
            Artwork.showBackdrop(backdrop, content.games.get(selected).backdrop());
    }

    private void updateCover(FrameLayout cover, boolean selected) {
        cover.setBackground(SpaceTheme.shape(SpaceTheme.CARD, px(16), 0, 0));
        cover.setForeground(SpaceTheme.shape(Color.TRANSPARENT, px(16), px(selected ? 2.5f : 1),
            selected ? SpaceTheme.CYAN : SpaceTheme.RING));
        cover.setScaleX(selected && !simple ? 1.045f : 1);
        cover.setScaleY(selected && !simple ? 1.045f : 1);
        cover.setTranslationZ(px(selected ? 8 : 2));
    }

    private static final String[] SECTIONS = {"Top 10", "Reprendre", "Tous les jeux", "Luna Premium"};

    private int px(float dpValue) { return Math.round(dpValue * getResources().getDisplayMetrics().density); }

    private FrameLayout.LayoutParams frame(float xDp, float yDp, float wDp, float hDp) {
        FrameLayout.LayoutParams frame = new FrameLayout.LayoutParams(px(wDp), px(hDp));
        frame.leftMargin = insetLeft + px(xDp);
        frame.topMargin = insetTop + px(yDp);
        return frame;
    }

    private void place(FrameLayout parent, View view, float xDp, float yDp, float wDp, float hDp) {
        FrameLayout.LayoutParams frame = new FrameLayout.LayoutParams(Math.max(0, px(wDp)), Math.max(0, px(hDp)),
            Gravity.TOP | Gravity.LEFT);
        frame.leftMargin = px(xDp) + (parent == this ? insetLeft : 0);
        frame.topMargin = px(yDp) + (parent == this ? insetTop : 0);
        parent.addView(view, frame);
    }
}
