// SPDX-License-Identifier: GPL-3.0-only
package app.lunacore.android;

import android.animation.ObjectAnimator;
import android.app.Activity;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.os.Handler;
import android.os.Looper;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.Locale;
import java.util.Random;
import java.util.function.Function;
import java.util.function.Supplier;

/**
 * The LunaONE dashboard, modelled on the GameDeck console launcher: a centred
 * pill of category tabs, a full-width wall of poster art with titles below, and
 * a controller hint bar along the bottom. The same layout folds down to a
 * phone in portrait and opens up to a television.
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

    private static final String[] SECTIONS = {"Top 10", "Reprendre", "Tous les jeux"};

    private final Content content;
    private final Actions actions;
    private final Function<String, String> translate;
    private final Supplier<String> systemStatus;
    private final boolean signedIn, tv, simple;
    private final int section;
    private final String query;
    private final ArrayList<View> controls = new ArrayList<>();
    private final ArrayList<FrameLayout> covers = new ArrayList<>();
    private final ArrayList<TextView> coverTitles = new ArrayList<>();
    private final ArrayList<FrameLayout> tabViews = new ArrayList<>();
    private final ArrayList<TextView> tabLabels = new ArrayList<>();
    private final ArrayList<Float> tabCenters = new ArrayList<>();
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Runnable tick = this::updateSystemStatus;
    private final Runnable rebuild = this::render;
    private final Runnable hide = this::hideBanner;
    private final Random random = new Random();

    private int selected, columns, rows;
    private int activeTab;
    private int lastDetail = -1;
    private long touchAt;
    private int insetLeft, insetTop, insetRight, insetBottom;
    private int systemLeft, systemTop, systemRight, systemBottom;
    private int scrollPosition;
    private boolean phone, large, shortScreen;
    private boolean busy, cancelling, entrancePlayed;
    private float widthDp, heightDp;
    private float gridX, gridY, gridW, gridH, cardW, cardH, cellH, gap, gridUsed;
    private String message = "", banner = "";
    private boolean bannerBusy;
    private TextView title, offer, metadata, status, system;
    private Button play, cancel;
    private LinearLayout bannerBox;
    private ScrollView gridScroll;
    private View tabIndicator, detailsCopy;
    private SpaceTheme.Backdrop atmosphere;
    private float tabIndicatorWidth;

    LibraryScreen(Activity activity, Content content, boolean signedIn, int selected, int section, String query,
                  boolean tv, boolean simple, Function<String, String> translate, Supplier<String> systemStatus,
                  Actions actions) {
        super(activity);
        this.content = content;
        this.signedIn = signedIn;
        this.selected = content.games.isEmpty() ? 0 : Math.max(0, Math.min(selected, content.games.size() - 1));
        this.section = section;
        this.activeTab = Math.max(0, Math.min(section, SECTIONS.length - 1));
        this.query = query;
        this.tv = tv;
        this.simple = simple;
        this.translate = translate;
        this.systemStatus = systemStatus;
        this.actions = actions;
        setBackgroundColor(SpaceTheme.SPACE);
        setOnApplyWindowInsetsListener((view, insets) -> {
            systemLeft = insets.getSystemWindowInsetLeft();
            systemTop = insets.getSystemWindowInsetTop();
            systemRight = insets.getSystemWindowInsetRight();
            systemBottom = insets.getSystemWindowInsetBottom();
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
        handler.removeCallbacks(tick);
        handler.removeCallbacks(hide);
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

    // The visible window: status bar, navigation bar and a cutout are left out
    // of the content. Some devices report them only through this frame.
    private void windowBounds() {
        android.graphics.Rect visible = new android.graphics.Rect();
        getWindowVisibleDisplayFrame(visible);
        int[] origin = new int[2];
        getLocationOnScreen(origin);
        int left = Math.max(0, visible.left - origin[0]);
        int top = Math.max(0, visible.top - origin[1]);
        int right = Math.min(getWidth(), visible.right - origin[0]);
        int bottom = Math.min(getHeight(), visible.bottom - origin[1]);
        boolean constrained = right > left && bottom > top &&
            (left > 0 || top > 0 || right < getWidth() || bottom < getHeight());
        if (constrained) {
            insetLeft = left;
            insetTop = top;
            insetRight = Math.max(0, getWidth() - right);
            insetBottom = Math.max(0, getHeight() - bottom);
        } else {
            insetLeft = systemLeft;
            insetTop = systemTop;
            insetRight = systemRight;
            insetBottom = systemBottom;
        }
    }

    private void render() {
        windowBounds();
        float usableWidth = getWidth() - insetLeft - insetRight;
        float usableHeight = getHeight() - insetTop - insetBottom;
        if (usableWidth < 1 || usableHeight < 1) return;
        float density = getResources().getDisplayMetrics().density;
        widthDp = usableWidth / density;
        heightDp = usableHeight / density;

        phone = widthDp < 600;
        shortScreen = heightDp < 480;
        large = !phone && widthDp >= 960;

        removeAllViews();
        controls.clear();
        covers.clear();
        coverTitles.clear();
        tabViews.clear();
        tabLabels.clear();
        tabCenters.clear();
        system = null;
        bannerBox = null;
        gridScroll = null;
        tabIndicator = null;
        detailsCopy = null;
        atmosphere = null;

        addBackdrop();
        if (signedIn) addHeader();
        else addSimpleHeader();
        addBanner();
        if (!signedIn) addWelcome();
        else if (content.games.isEmpty()) addEmptyState();
        else {
            layoutContent();
            addGrid();
            if (!shortScreen) addDetails();
        }
        addFooter();
        if (bannerBox != null) bannerBox.bringToFront();

        refreshSelection(true);
        setBusy(busy, cancelling);
        updateSystemStatus();
        playEntrance();
    }

    private float margin() { return phone ? 14 : shortScreen ? 18 : large ? 34 : 24; }

    // Landscape phones and wide screens keep their controls clear of the
    // navigation bar on the right edge.
    private float rightGutter() { return shortScreen || large ? 32 : 0; }

    private float headerHeight() { return phone ? 64 : shortScreen ? 54 : large ? 74 : 62; }

    private float footerHeight() { return phone ? 58 : shortScreen ? 46 : 56; }

    private float detailsHeight() { return phone ? 86 : shortScreen ? 54 : large ? 78 : 72; }

    private float contentTop() { return headerHeight() + 4; }

    private float hintsY() { return heightDp - footerHeight() - 6; }

    private void layoutContent() {
        float top = contentTop();
        gridX = margin();
        gridY = top;
        gridW = widthDp - margin() * 2 - rightGutter();
        float bottom = heightDp - footerHeight() - (shortScreen ? 0 : detailsHeight()) - 2;
        gridH = Math.max(90, bottom - gridY);

        gap = shortScreen ? 12 : phone ? 12 : 16;
        if (simple) columns = 1;
        else if (phone) columns = 3;
        else if (shortScreen) columns = Math.max(4, Math.min(8, Math.round(gridW / 103f)));
        else columns = Math.max(4, Math.min(7, Math.round(gridW / 156f)));
        cardW = (gridW - gap * (columns - 1)) / columns;
        cardH = simple ? 46 : cardW * 1.48f;
        cellH = cardH + (simple ? 0 : (phone ? 25 : 27));
        rows = Math.max(1, (content.games.size() + columns - 1) / columns);
        gridUsed = rows * cellH + (rows - 1) * gap;
    }

    private void addBackdrop() {
        atmosphere = new SpaceTheme.Backdrop(getContext());
        addView(atmosphere, fullFrame());
        View wash = new View(getContext());
        wash.setBackground(new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
            new int[]{0x6603102e, 0x22040b20, 0x44060a1e, 0xcc04030f}));
        addView(wash, fullFrame());
    }

    private FrameLayout.LayoutParams fullFrame() {
        FrameLayout.LayoutParams frame = new FrameLayout.LayoutParams(-1, -1);
        frame.leftMargin = insetLeft;
        frame.topMargin = insetTop;
        frame.rightMargin = insetRight;
        frame.bottomMargin = insetBottom;
        return frame;
    }

    // A small brand mark for the signed-out screen.
    private void addSimpleHeader() {
        float logo = phone ? 28 : 32;
        float y = (headerHeight() - logo) / 2;
        ImageView icon = new ImageView(getContext());
        icon.setImageResource(R.drawable.luna_icon);
        icon.setBackground(SpaceTheme.shape(SpaceTheme.GLASS, px(logo * .28f), 0, 0));
        icon.setClipToOutline(true);
        icon.setScaleType(ImageView.ScaleType.CENTER_CROP);
        place(this, icon, margin(), y, logo, logo);
        TextView name = SpaceTheme.label(getContext(), "LunaONE", phone ? 17 : 19, SpaceTheme.TEXT, true);
        place(this, name, margin() + logo + 8, y, 120, logo);
        float size = phone ? 34 : 40;
        settingsAction(widthDp - margin() - size, (headerHeight() - size) / 2, size);
    }

    private void addHeader() {
        float actionSize = phone ? 34 : shortScreen ? 36 : 42;
        float pillH = shortScreen ? 40 : phone ? 44 : 48;
        float available = widthDp - margin() * 2 - (actionSize * 2 + 16);
        float pillW = Math.min(large ? 620 : 500, Math.max(196, available));
        float pillX = (widthDp - pillW) / 2;
        float pillY = (headerHeight() - pillH) / 2;

        View pill = new View(getContext());
        pill.setBackground(SpaceTheme.shape(0xd90b1226, px(pillH / 2), px(1.1f), 0x665b7fbf));
        place(this, pill, pillX, pillY, pillW, pillH);

        float bumper = shortScreen ? 24 : phone ? 26 : 30;
        bumper(pillX + 5, pillY + (pillH - bumper) / 2, bumper, "L1", false);
        bumper(pillX + pillW - bumper - 5, pillY + (pillH - bumper) / 2, bumper, "R1", true);

        float tabsX = pillX + bumper + 8;
        float tabsW = pillW - bumper * 2 - 16;
        float tabW = tabsW / SECTIONS.length;
        for (int i = 0; i < SECTIONS.length; i++) addSectionTab(tabsX + i * tabW, pillY, tabW, pillH, i);
        addTabIndicator(tabsX, tabW, pillY, pillH);
        addHeaderActions(actionSize, (headerHeight() - actionSize) / 2);
    }

    private void bumper(float x, float y, float size, String label, boolean right) {
        FrameLayout box = new FrameLayout(getContext());
        box.setFocusable(true);
        box.setClickable(true);
        box.setContentDescription(label);
        box.setId(View.generateViewId());
        box.setBackground(SpaceTheme.shape(0x33ffffff, px(size / 2), px(1), 0x664d6699));
        TextView glyph = SpaceTheme.label(getContext(), label, size < 27 ? 7.5f : 8.5f, SpaceTheme.SECONDARY, true,
            Gravity.CENTER);
        place(box, glyph, 0, 0, size, size);
        box.setOnFocusChangeListener((view, focused) -> box.setBackground(SpaceTheme.shape(
            focused ? SpaceTheme.CYAN_FAINT : 0x33ffffff, px(size / 2), px(1),
            focused ? SpaceTheme.CYAN : 0x664d6699)));
        box.setOnClickListener(view -> {
            if (busy) return;
            int step = right ? 1 : -1;
            int next = (activeTab + step + SECTIONS.length) % SECTIONS.length;
            selectTab(next, true);
            Motion.tap(box);
            actions.section(next);
        });
        controls.add(box);
        place(this, box, x, y, size, size);
    }

    private String sectionLabel(int index) {
        return index == 1 ? t("Continuer") : t(SECTIONS[index]);
    }

    private void addTabIndicator(float tabsX, float tabW, float pillY, float pillH) {
        tabIndicatorWidth = Math.min(px(52), px(tabW - 18));
        tabIndicator = new View(getContext());
        tabIndicator.setBackground(SpaceTheme.gradient(SpaceTheme.CYAN, SpaceTheme.CYAN, px(1.4f), 0, 0));
        float center = px(tabsX + activeTab * tabW + tabW / 2);
        FrameLayout.LayoutParams line = new FrameLayout.LayoutParams(Math.round(tabIndicatorWidth), px(2.6f));
        line.leftMargin = insetLeft + Math.round(center - tabIndicatorWidth / 2);
        line.topMargin = insetTop + px(pillY + pillH - 9);
        addView(tabIndicator, line);
    }

    private void selectTab(int index, boolean animate) {
        if (index < 0 || index >= SECTIONS.length) return;
        activeTab = index;
        paintTabs();
        if (tabIndicator == null || index >= tabCenters.size()) return;
        float target = tabCenters.get(index) - tabIndicatorWidth / 2;
        if (!Motion.enabled() || !animate) {
            tabIndicator.setX(target);
            return;
        }
        ObjectAnimator slide = ObjectAnimator.ofFloat(tabIndicator, "x", tabIndicator.getX(), target);
        slide.setDuration(Motion.MOVE + 40);
        slide.setInterpolator(Motion.spring());
        slide.start();
    }

    private void paintTabs() {
        for (int i = 0; i < tabLabels.size(); i++) {
            TextView label = tabLabels.get(i);
            label.setTextColor(i == activeTab ? SpaceTheme.TEXT : SpaceTheme.SECONDARY);
            label.setTypeface(SpaceTheme.typeface(getContext(), i == activeTab));
        }
    }

    private void addSectionTab(float x, float y, float w, float h, int index) {
        boolean active = activeTab == index;
        FrameLayout tab = new FrameLayout(getContext());
        tab.setFocusable(true);
        tab.setClickable(true);
        tab.setContentDescription(t(SECTIONS[index]));
        tab.setId(View.generateViewId());
        TextView label = SpaceTheme.label(getContext(), sectionLabel(index).toUpperCase(Locale.ROOT),
            phone ? 9.5f : shortScreen ? 10 : 11.5f, active ? SpaceTheme.TEXT : SpaceTheme.SECONDARY, active,
            Gravity.CENTER);
        label.setLetterSpacing(.045f);
        label.setSingleLine(true);
        label.setEllipsize(TextUtils.TruncateAt.END);
        place(tab, label, 2, 0, w - 4, h - 7);
        tab.setOnFocusChangeListener((view, focused) -> label.setTextColor(
            focused || index == activeTab ? SpaceTheme.TEXT : SpaceTheme.SECONDARY));
        tab.setOnClickListener(view -> {
            if (busy) return;
            selectTab(index, true);
            Motion.tap(tab);
            actions.section(index);
        });
        controls.add(tab);
        tabViews.add(tab);
        tabLabels.add(label);
        tabCenters.add((float) px(x + w / 2) + insetLeft);
        place(this, tab, x, y, w, h);
    }

    private void addHeaderActions(float size, float y) {
        accountAction(margin(), y, size);
        searchAction(widthDp - margin() - size, y, size);
    }

    private void searchAction(float x, float y, float size) {
        FrameLayout box = new FrameLayout(getContext());
        box.setFocusable(true);
        box.setClickable(true);
        box.setContentDescription(t("Rechercher"));
        box.setId(View.generateViewId());
        box.setBackground(SpaceTheme.shape(0x99101830, px(size / 2), px(1), 0x665b7fbf));
        float glyph = size * .46f;
        LineIcon icon = new LineIcon(getContext(), "search", SpaceTheme.TEXT);
        place(box, icon, (size - glyph) / 2, (size - glyph) / 2, glyph, glyph);
        box.setOnFocusChangeListener((view, focused) -> box.setBackground(SpaceTheme.shape(
            focused ? SpaceTheme.CYAN_FAINT : 0x99101830, px(size / 2), px(1.4f),
            focused ? SpaceTheme.CYAN : 0x665b7fbf)));
        box.setOnClickListener(view -> {
            if (busy) return;
            Motion.tap(box);
            actions.search();
        });
        controls.add(box);
        place(this, box, x, y, size, size);
    }

    private void accountAction(float x, float y, float size) {
        FrameLayout box = new FrameLayout(getContext());
        box.setFocusable(true);
        box.setClickable(true);
        box.setContentDescription(t("Compte"));
        box.setId(View.generateViewId());
        float disc = size - 4;
        FrameLayout holder = new FrameLayout(getContext());
        holder.setBackground(SpaceTheme.shape(SpaceTheme.GLASS, px(disc / 2), px(1.2f), 0x665b7fbf));
        holder.setClipToOutline(true);
        place(box, holder, 2, 2, disc, disc);
        if (!content.avatar.isEmpty()) {
            ImageView photo = new ImageView(getContext());
            photo.setScaleType(ImageView.ScaleType.CENTER_CROP);
            place(holder, photo, 0, 0, disc, disc);
            Artwork.showAvatar(photo, content.avatar);
        } else {
            LineIcon icon = new LineIcon(getContext(), "account", SpaceTheme.TEXT);
            place(holder, icon, disc / 4, disc / 4, disc / 2, disc / 2);
        }
        box.setOnFocusChangeListener((view, focused) -> holder.setBackground(SpaceTheme.shape(
            focused ? SpaceTheme.CYAN_FAINT : SpaceTheme.GLASS, px(disc / 2), px(1.4f),
            focused ? SpaceTheme.CYAN : 0x665b7fbf)));
        box.setOnClickListener(view -> {
            if (busy) return;
            Motion.tap(box);
            actions.account();
        });
        controls.add(box);
        place(this, box, x, y, size, size);
    }

    private void settingsAction(float x, float y, float size) {
        FrameLayout box = new FrameLayout(getContext());
        box.setFocusable(true);
        box.setClickable(true);
        box.setContentDescription(t("Réglages"));
        box.setId(View.generateViewId());
        box.setBackground(SpaceTheme.shape(0x99101830, px(size / 2), px(1), 0x665b7fbf));
        float glyph = size * .46f;
        LineIcon icon = new LineIcon(getContext(), "settings", SpaceTheme.TEXT);
        place(box, icon, (size - glyph) / 2, (size - glyph) / 2, glyph, glyph);
        box.setOnFocusChangeListener((view, focused) -> box.setBackground(SpaceTheme.shape(
            focused ? SpaceTheme.CYAN_FAINT : 0x99101830, px(size / 2), px(1.4f),
            focused ? SpaceTheme.CYAN : 0x665b7fbf)));
        box.setOnClickListener(view -> {
            if (busy) return;
            Motion.tap(box);
            actions.settings();
        });
        controls.add(box);
        place(this, box, x, y, size, size);
    }

    private void addBanner() {
        bannerBox = new LinearLayout(getContext());
        bannerBox.setOrientation(LinearLayout.HORIZONTAL);
        bannerBox.setGravity(Gravity.CENTER_VERTICAL);
        bannerBox.setBackground(SpaceTheme.shape(0xf2101830, px(18), px(1.3f), SpaceTheme.CYAN));
        float w = Math.min(widthDp - margin() * 2 - rightGutter(), 420);
        float y = (signedIn ? headerHeight() : headerHeight()) + 4;
        place(this, bannerBox, (widthDp - w) / 2, y, w, 36);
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
            LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(px(16), px(16));
            size.setMarginStart(px(12));
            size.setMarginEnd(px(6));
            bannerBox.addView(spinner, size);
        }
        TextView text = SpaceTheme.label(getContext(), banner, 11, SpaceTheme.TEXT, true);
        text.setSingleLine(false);
        text.setMaxLines(1);
        text.setPadding(px(bannerBusy ? 0 : 12), 0, px(12), 0);
        bannerBox.addView(text, new LinearLayout.LayoutParams(0, -2, 1));
        bannerBox.setAlpha(0f);
        if (Motion.enabled()) {
            bannerBox.setTranslationY(-px(8));
            bannerBox.animate().alpha(1f).translationY(0f).setDuration(Motion.FAST)
                .setInterpolator(Motion.decelerate()).start();
        } else {
            bannerBox.setAlpha(1f);
        }
    }

    private void addWelcome() {
        float w = Math.min(widthDp - margin() * 2, shortScreen ? 470 : phone ? 360 : 540);
        float available = hintsY() - contentTop() - 10;
        float h = Math.min(shortScreen ? 200 : phone ? 290 : 280, available);
        float x = (widthDp - w) / 2, y = contentTop() + Math.max(0, (available - h) / 2);
        LinearLayout card = new LinearLayout(getContext());
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(px(20), px(shortScreen ? 14 : 20), px(20), px(shortScreen ? 14 : 18));
        card.setBackground(SpaceTheme.shape(0xf2101830, px(22), px(1.6f), SpaceTheme.RING));
        TextView eyebrow = SpaceTheme.label(getContext(), t("Connexion Amazon"), 10, SpaceTheme.CYAN, true);
        card.addView(eyebrow);
        TextView title = SpaceTheme.label(getContext(), t("Ton espace de jeu Luna"),
            shortScreen ? 20 : phone ? 23 : 26, SpaceTheme.TEXT, true);
        title.setSingleLine(false);
        title.setMaxLines(2);
        LinearLayout.LayoutParams titleSize = new LinearLayout.LayoutParams(-1, -2);
        titleSize.topMargin = px(6);
        card.addView(title, titleSize);
        TextView tagline = SpaceTheme.label(getContext(),
            t("Connecte ton compte Amazon pour parcourir le catalogue et lancer une partie."),
            shortScreen ? 12 : 13, SpaceTheme.SECONDARY, false);
        tagline.setSingleLine(false);
        tagline.setMaxLines(3);
        LinearLayout.LayoutParams taglineSize = new LinearLayout.LayoutParams(-1, -2);
        taglineSize.topMargin = px(8);
        card.addView(tagline, taglineSize);
        View spacer = new View(getContext());
        card.addView(spacer, new LinearLayout.LayoutParams(-1, 0, 1));
        Button signIn = SpaceTheme.button(getContext(), t("Se connecter"), true, actions::login);
        LinearLayout.LayoutParams signInSize = new LinearLayout.LayoutParams(-1, px(shortScreen ? 40 : 46));
        signInSize.topMargin = px(10);
        card.addView(signIn, signInSize);
        Button settings = SpaceTheme.button(getContext(), t("Réglages"), false, actions::settings);
        LinearLayout.LayoutParams settingsSize = new LinearLayout.LayoutParams(-1, px(shortScreen ? 36 : 42));
        settingsSize.topMargin = px(8);
        card.addView(settings, settingsSize);
        controls.add(signIn);
        controls.add(settings);
        addView(card, frame(x, y, w, h));
        Motion.enter(card, 0, px(12));
        if (tv) card.post(signIn::requestFocus);
    }

    private void addEmptyState() {
        float w = Math.min(widthDp - margin() * 2, 520);
        float h = Math.min(190, hintsY() - contentTop() - 12);
        float x = (widthDp - w) / 2, y = contentTop() + Math.max(0, (hintsY() - contentTop() - h) / 2);
        LinearLayout card = new LinearLayout(getContext());
        card.setOrientation(LinearLayout.VERTICAL);
        card.setGravity(Gravity.CENTER);
        card.setBackground(SpaceTheme.shape(0x66101830, px(20), px(1), SpaceTheme.RING));
        LineIcon icon = new LineIcon(getContext(), "grid", SpaceTheme.SECONDARY);
        card.addView(icon, new LinearLayout.LayoutParams(px(34), px(34)));
        TextView title = SpaceTheme.label(getContext(), t("Catalogue indisponible"), 17, SpaceTheme.TEXT, true,
            Gravity.CENTER);
        LinearLayout.LayoutParams titleSize = new LinearLayout.LayoutParams(-1, -2);
        titleSize.topMargin = px(10);
        card.addView(title, titleSize);
        TextView detail = SpaceTheme.label(getContext(), message, 11, SpaceTheme.SECONDARY, false, Gravity.CENTER);
        detail.setSingleLine(false);
        detail.setMaxLines(3);
        card.addView(detail);
        addView(card, frame(x, y, w, h));
        Motion.enter(card, 0, px(10));
    }

    private void addGrid() {
        if (content.games.isEmpty()) return;
        ScrollView scroll = new ScrollView(getContext());
        scroll.setFillViewport(false);
        scroll.setVerticalScrollBarEnabled(false);
        scroll.setClipChildren(false);
        scroll.setFocusable(false);
        scroll.setOnScrollChangeListener((view, sx, sy, oldX, oldY) -> {
            scrollPosition = sy;
            if (atmosphere != null && Motion.enabled())
                atmosphere.setParallax(Math.min(.04f, sy / (float) Math.max(1, px(gridUsed)) * .05f));
        });
        gridScroll = scroll;
        FrameLayout gridContent = new FrameLayout(getContext());
        gridContent.setClipChildren(false);
        scroll.addView(gridContent, new ScrollView.LayoutParams(px(gridW), px(gridUsed)));
        place(this, scroll, gridX, gridY, gridW, gridH);

        for (int index = 0; index < this.content.games.size(); index++) {
            final int item = index;
            int column = index % columns, row = index / columns;
            float x = column * (cardW + gap);
            float y = row * (cellH + gap);
            Content.Game game = this.content.games.get(index);
            FrameLayout cell = new FrameLayout(getContext());
            cell.setId(View.generateViewId());
            cell.setFocusable(true);
            cell.setClickable(true);
            cell.setClipChildren(false);
            cell.setContentDescription((section == 0 && query.isEmpty() ? "#" + (index + 1) + " " : "") + game.title());
            if (simple) {
                TextView line = SpaceTheme.label(getContext(), game.title(), 14, SpaceTheme.TEXT, true, Gravity.START);
                place(cell, line, 8, 0, cardW - 70, cardH);
                TextView access = SpaceTheme.label(getContext(), game.offer(), 10, SpaceTheme.GREEN, false, Gravity.END);
                place(cell, access, cardW - 70, 0, 62, cardH);
            } else {
                FrameLayout tile = new FrameLayout(getContext());
                tile.setClipChildren(false);
                View placeholder = new View(getContext());
                placeholder.setBackground(tilePlaceholder(index));
                place(tile, placeholder, 0, 0, cardW, cardH);
                Motion.sheen(placeholder);

                ImageView art = new ImageView(getContext());
                art.setTag("art");
                art.setScaleType(ImageView.ScaleType.CENTER_CROP);
                art.setBackground(SpaceTheme.shape(SpaceTheme.CARD, px(11), 0, 0));
                art.setClipToOutline(true);
                place(tile, art, 2, 2, cardW - 4, cardH - 4);
                Artwork.show(art, game.cover());

                View border = new View(getContext());
                border.setTag("border");
                border.setBackground(SpaceTheme.shape(Color.TRANSPARENT, px(11), px(1), 0x335b7fbf));
                place(tile, border, 0, 0, cardW, cardH);

                View glow = new View(getContext());
                glow.setTag("glow");
                glow.setAlpha(0f);
                glow.setBackground(SpaceTheme.shape(Color.TRANSPARENT, px(11), px(2.4f), SpaceTheme.CYAN));
                place(tile, glow, 0, 0, cardW, cardH);

                if (game.access().equals("locked")) {
                    LineIcon lock = new LineIcon(getContext(), "lock", SpaceTheme.TEXT);
                    lock.setBackground(SpaceTheme.shape(0xdd080e20, px(11), px(1), SpaceTheme.RING));
                    place(tile, lock, cardW - 30, 6, 24, 24);
                }
                place(cell, tile, 0, 0, cardW, cardH);
                TextView name = SpaceTheme.label(getContext(), game.title().toUpperCase(Locale.ROOT), 9.5f,
                    SpaceTheme.TEXT, true, Gravity.CENTER);
                name.setLetterSpacing(.05f);
                name.setSingleLine(true);
                name.setEllipsize(TextUtils.TruncateAt.END);
                place(cell, name, 0, cardH + 4, cardW, cellH - cardH - 4);
                coverTitles.add(name);
            }
            cell.setOnTouchListener((view, event) -> {
                touchAt = android.os.SystemClock.uptimeMillis();
                return false;
            });
            cell.setOnFocusChangeListener((view, focused) -> {
                updateCover(cell, focused || item == selected);
                if (focused && android.os.SystemClock.uptimeMillis() - touchAt > 600) select(item, true);
            });
            cell.setOnClickListener(view -> {
                if (busy) return;
                if (tv || item == selected) actions.play(item);
                else select(item, false);
            });
            place(gridContent, cell, x, y, cardW, cellH);
            covers.add(cell);
            controls.add(cell);
        }
        scroll.post(() -> {
            if (gridScroll == scroll && gridUsed > gridH)
                scroll.scrollTo(0, Math.min(scrollPosition, Math.max(0, Math.round(px(gridUsed - gridH)))));
        });
    }

    private void playEntrance() {
        if (entrancePlayed || !Motion.enabled() || covers.isEmpty()) return;
        entrancePlayed = true;
        int limit = Math.min(covers.size(), Math.min(14, columns * 2 + 2));
        for (int i = 0; i < limit; i++) Motion.enter(covers.get(i), i, px(16));
    }

    private GradientDrawable tilePlaceholder(int index) {
        int[][] tones = {
            {0xff1d2450, 0xff3a1f63}, {0xff0d2f46, 0xff27325f}, {0xff2a173f, 0xff0e2a52},
            {0xff301a2e, 0xff1a3155}, {0xff132b45, 0xff3a2450},
        };
        int[] tone = tones[index % tones.length];
        GradientDrawable background = new GradientDrawable(
            GradientDrawable.Orientation.TL_BR, new int[]{tone[0], tone[1]});
        background.setCornerRadius(px(11));
        return background;
    }

    private void addDetails() {
        float y = heightDp - footerHeight() - detailsHeight();
        View scrim = new View(getContext());
        scrim.setBackground(new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
            new int[]{0x0004030f, 0xcc04030f, 0xf204030f}));
        place(this, scrim, 0, y - 20, widthDp, detailsHeight() + 20);

        LinearLayout card = new LinearLayout(getContext());
        card.setOrientation(LinearLayout.HORIZONTAL);
        card.setGravity(Gravity.CENTER_VERTICAL);
        card.setPadding(0, 0, 0, 0);

        LinearLayout copy = new LinearLayout(getContext());
        copy.setOrientation(LinearLayout.VERTICAL);
        copy.setGravity(Gravity.CENTER_VERTICAL);
        title = SpaceTheme.label(getContext(), "", phone ? 20 : shortScreen ? 18 : large ? 26 : 23,
            SpaceTheme.TEXT, true);
        title.setLetterSpacing(.01f);
        title.setSingleLine(true);
        title.setEllipsize(TextUtils.TruncateAt.END);
        copy.addView(title);
        LinearLayout line = new LinearLayout(getContext());
        line.setGravity(Gravity.CENTER_VERTICAL);
        offer = SpaceTheme.label(getContext(), "", 9.5f, SpaceTheme.GREEN, true, Gravity.CENTER);
        offer.setBackground(SpaceTheme.shape(0x336ef0c8, px(9), px(1), SpaceTheme.GREEN));
        offer.setPadding(px(7), px(1), px(7), px(1));
        metadata = SpaceTheme.label(getContext(), "", 9.5f, SpaceTheme.SECONDARY, false);
        line.addView(offer);
        LinearLayout.LayoutParams metaSize = new LinearLayout.LayoutParams(0, -2, 1);
        metaSize.setMarginStart(px(8));
        line.addView(metadata, metaSize);
        LinearLayout.LayoutParams lineSize = new LinearLayout.LayoutParams(-1, -2);
        lineSize.topMargin = px(4);
        copy.addView(line, lineSize);
        detailsCopy = copy;
        card.addView(copy, new LinearLayout.LayoutParams(0, -2, 1));

        cancel = SpaceTheme.button(getContext(), t("Annuler"), false, actions::cancel);
        cancel.setVisibility(GONE);
        LinearLayout.LayoutParams cancelSize = new LinearLayout.LayoutParams(px(84), px(38));
        cancelSize.setMarginEnd(px(8));
        card.addView(cancel, cancelSize);

        play = SpaceTheme.button(getContext(), "\u25B6   " + t("JOUER"), true, () -> actions.play(selected));
        play.setId(View.generateViewId());
        play.setGravity(Gravity.CENTER);
        play.setIncludeFontPadding(false);
        play.setTextSize(TypedValue.COMPLEX_UNIT_SP, phone ? 14 : 15);
        play.setPadding(0, 0, 0, 0);
        controls.add(play);
        card.addView(play, new LinearLayout.LayoutParams(phone ? px(132) : px(172), px(44)));
        controls.add(cancel);

        place(this, card, margin(), y, widthDp - margin() * 2 - rightGutter(), detailsHeight());
    }

    private void addFooter() {
        View bar = new View(getContext());
        bar.setBackground(new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
            new int[]{0x00101830, 0xee070a1c}));
        place(this, bar, 0, heightDp - footerHeight(), widthDp, footerHeight());

        TextView brand = SpaceTheme.label(getContext(), "LUNAONE", phone ? 11 : shortScreen ? 11 : 13,
            SpaceTheme.TEXT, true);
        brand.setLetterSpacing(.18f);
        float brandY = heightDp - footerHeight() + (signedIn && !content.games.isEmpty() ? 8 : 12);
        place(this, brand, margin(), brandY, 160, 18);

        system = SpaceTheme.label(getContext(), "", 8.5f, SpaceTheme.SECONDARY, false);
        place(this, system, margin(), brandY + 16, 190, 13);

        if (!signedIn) {
            float chip = phone ? 86 : 108;
            float right = widthDp - margin();
            hint(right - chip, heightDp - footerHeight(), "A", t("Se connecter"), true, actions::login);
            hint(right - chip * 2, heightDp - footerHeight(), "X", t("Réglages"), false, actions::settings);
            return;
        }
        if (content.games.isEmpty()) {
            hint(widthDp - margin() - 130, heightDp - footerHeight(), "X", t("Réglages"), false, actions::settings);
            return;
        }

        float right = widthDp - margin() - rightGutter();
        float chip = phone ? 94 : 116;
        float x = right - chip;
        hint(x, heightDp - footerHeight(), "A", t("Jouer"), true, () -> actions.play(selected));
        x -= chip;
        if (!phone) {
            hint(x, heightDp - footerHeight(), "Y", t("Aléatoire"), false, this::playRandom);
            x -= chip;
            hint(x, heightDp - footerHeight(), "X", t("Réglages"), false, actions::settings);
            x -= chip;
            if (!shortScreen && widthDp >= 840)
                hint(x, heightDp - footerHeight(), "D", t("Naviguer"), false, this::focusSelected);
        } else {
            hint(x, heightDp - footerHeight(), "X", t("Réglages"), false, actions::settings);
        }
    }

    private void playRandom() {
        if (content.games.isEmpty()) return;
        int index = random.nextInt(content.games.size());
        if (index == selected) index = (index + 1) % content.games.size();
        selected = index;
        actions.selection(index);
        actions.play(index);
    }

    private void focusSelected() {
        if (selected >= 0 && selected < covers.size()) covers.get(selected).requestFocus();
    }

    private void hint(float x, float y, String glyph, String label, boolean primary, Runnable action) {
        float h = footerHeight();
        float circle = phone ? 24 : 26;
        LinearLayout box = new LinearLayout(getContext());
        box.setOrientation(LinearLayout.HORIZONTAL);
        box.setGravity(Gravity.CENTER_VERTICAL);
        box.setFocusable(true);
        box.setClickable(true);
        box.setContentDescription(label);
        box.setId(View.generateViewId());
        box.setBackground(SpaceTheme.shape(Color.TRANSPARENT, px(18), 0, 0));
        FrameLayout badge = new FrameLayout(getContext());
        badge.setBackground(primary
            ? SpaceTheme.gradient(SpaceTheme.CYAN, SpaceTheme.VIOLET, px(circle / 2), 0, 0)
            : SpaceTheme.shape(0x66101830, px(circle / 2), px(1), 0x665b7fbf));
        if (glyph.equals("D")) {
            float iconSize = circle * .58f;
            LineIcon icon = new LineIcon(getContext(), "gamepad", SpaceTheme.TEXT);
            place(badge, icon, (circle - iconSize) / 2, (circle - iconSize) / 2, iconSize, iconSize);
        } else {
            TextView mark = SpaceTheme.label(getContext(), glyph, 11,
                primary ? SpaceTheme.INK : SpaceTheme.TEXT, true, Gravity.CENTER);
            place(badge, mark, 0, 0, circle, circle);
        }
        box.addView(badge, new LinearLayout.LayoutParams(px(circle), px(circle)));
        TextView caption = SpaceTheme.label(getContext(), label.toUpperCase(Locale.ROOT), phone ? 8.5f : 9.5f,
            primary ? SpaceTheme.TEXT : SpaceTheme.SECONDARY, true, Gravity.START);
        caption.setLetterSpacing(.05f);
        LinearLayout.LayoutParams captionSize = new LinearLayout.LayoutParams(0, -2, 1);
        captionSize.setMarginStart(px(6));
        box.addView(caption, captionSize);
        box.setOnFocusChangeListener((view, focused) -> box.setBackground(SpaceTheme.shape(
            focused ? SpaceTheme.CYAN_FAINT : Color.TRANSPARENT, px(18), focused ? px(1) : 0, SpaceTheme.CYAN)));
        box.setOnClickListener(view -> {
            if (busy) return;
            Motion.tap(box);
            action.run();
        });
        controls.add(box);
        place(this, box, x, y + (h - circle) / 2 - 2, phone ? 86 : 108, circle + 8);
    }

    private void updateSystemStatus() {
        handler.removeCallbacks(tick);
        if (system == null || !isAttachedToWindow()) return;
        String clock = android.text.format.DateFormat.getTimeFormat(getContext()).format(new java.util.Date());
        system.setText(clock + systemStatus.get());
        handler.postDelayed(tick, 30_000);
    }

    private void select(int index, boolean immediate) {
        if (index < 0 || index >= content.games.size()) return;
        selected = index;
        actions.selection(index);
        refreshSelection(immediate);
    }

    private void refreshSelection(boolean immediate) {
        if (content.games.isEmpty()) return;
        if (selected >= content.games.size()) selected = 0;
        Content.Game game = content.games.get(selected);
        boolean changed = lastDetail != selected;
        lastDetail = selected;
        if (title != null) title.setText(game.title().toUpperCase(Locale.ROOT));
        if (offer != null) {
            offer.setText(game.offer());
            offer.setTextColor(game.access().equals("included") ? SpaceTheme.GREEN : SpaceTheme.VIOLET);
            offer.setBackground(SpaceTheme.shape(game.access().equals("included") ? 0x336ef0c8 : 0x33a98cff,
                px(9), px(1), game.access().equals("included") ? SpaceTheme.GREEN : SpaceTheme.VIOLET));
            offer.setVisibility(game.offer().isEmpty() ? GONE : VISIBLE);
        }
        if (metadata != null) metadata.setText(game.metadata());
        if (play != null) {
            play.setText((game.access().equals("locked") ? "" : "\u25B6   ") + t("JOUER"));
            play.setContentDescription(game.access().equals("locked") ? t("Nécessite Luna Premium") : t("Jouer"));
        }
        if (changed) {
            if (detailsCopy != null) Motion.swap(detailsCopy, px(6));
            if (play != null) Motion.pulse(play);
        }
        for (int i = 0; i < covers.size(); i++) {
            updateCover(covers.get(i), i == selected);
            if (i < coverTitles.size())
                coverTitles.get(i).setTextColor(i == selected ? SpaceTheme.TEXT : 0xccf7f3ff);
        }
        if (immediate && tv && !busy && selected < covers.size()) covers.get(selected).requestFocus();
        if (immediate && selected < covers.size()) {
            FrameLayout current = covers.get(selected);
            current.post(() -> {
                if (current.isAttachedToWindow())
                    current.requestRectangleOnScreen(new android.graphics.Rect(0, 0,
                        current.getWidth(), current.getHeight()), true);
            });
        }
    }

    private void updateCover(FrameLayout cover, boolean selected) {
        View tile = cover.getChildCount() > 0 ? cover.getChildAt(0) : cover;
        boolean active = selected && !simple;
        tile.setTranslationZ(px(active ? 8 : 0));
        Motion.scale(tile, active ? 1.035f : 1f);
        if (simple) return;
        FrameLayout frame = (FrameLayout) tile;
        for (int i = 0; i < frame.getChildCount(); i++) {
            View child = frame.getChildAt(i);
            if ("glow".equals(child.getTag())) Motion.alpha(child, selected ? 1f : 0f);
            if ("art".equals(child.getTag())) Motion.scale(child, selected ? 1.06f : 1f);
        }
    }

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
