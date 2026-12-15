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
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.function.Function;
import java.util.function.Supplier;

/**
 * The LunaONE dashboard: a grid of games on a space console. The header, the
 * navigation and the grid adapt to phones in portrait and landscape, tablets
 * and televisions; all sizes are dp so text stays readable everywhere.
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

    private int selected, first, columns, rows, pageSize = 1;
    private long touchAt;
    private int insetLeft, insetTop, insetRight, insetBottom;
    private int systemLeft, systemTop, systemRight, systemBottom;
    private boolean phone, large, shortScreen, inlineNav, tabRow, dock, showTitles, landscapeTiles;
    private boolean busy, cancelling;
    private float widthDp, heightDp, logoSize, navStart;
    private float gridX, gridY, gridW, gridH, cardW, cardH, cellH, gap, detailsW, detailsH, gridUsed;
    private String message = "", banner = "";
    private boolean bannerBusy;
    private ImageView backdrop;
    private TextView title, offer, metadata, status, system, pageLabel;
    private Button play, cancel;
    private FrameLayout activeNav;
    private LinearLayout bannerBox;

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
        handler.removeCallbacks(backdropLoader);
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
        inlineNav = large || shortScreen;
        tabRow = !phone && !large && !shortScreen;
        dock = phone && !shortScreen;

        removeAllViews();
        controls.clear();
        covers.clear();
        activeNav = null;
        system = null;
        bannerBox = null;

        addBackdrop();
        addHeader();
        if (dock) addDock();
        else if (tabRow) addTabs();
        addBanner();
        if (!signedIn) addWelcome();
        else if (content.games.isEmpty()) addEmptyState();
        else {
            layoutContent();
            addHeading();
            addGrid();
            addDetails();
        }
        addFooter();

        refreshSelection(true);
        setBusy(busy, cancelling);
        updateSystemStatus();
    }

    private float margin() { return phone ? 16 : shortScreen ? 18 : large ? 36 : 24; }

    // Landscape phones and wide screens keep their controls clear of the
    // navigation bar on the right edge.
    private float rightGutter() { return shortScreen || large ? 40 : 0; }

    private float headerHeight() { return phone ? 52 : shortScreen ? 48 : large ? 72 : 60; }

    private float contentTop() {
        if (inlineNav) return headerHeight() + 8;
        if (tabRow) return headerHeight() + 6 + 50 + 8;
        return headerHeight() + 8;
    }

    private float hintsY() {
        if (dock) return heightDp - 68 - 10;
        return heightDp - (shortScreen ? 18 : 24);
    }

    private float headingHeight() { return shortScreen ? 26 : 34; }

    private void layoutContent() {
        float top = contentTop();
        float gridTop = top + headingHeight() + (shortScreen ? 2 : 6);
        detailsW = 0;
        detailsH = 0;
        if (shortScreen) detailsW = Math.min(300, widthDp * .38f);
        else detailsH = phone ? 118 : large ? 120 : 128;
        gridX = margin();
        gridW = widthDp - margin() * 2 - rightGutter() - (detailsW > 0 ? detailsW + 14 : 0);
        gridY = gridTop;
        float bottom = shortScreen ? hintsY() - 2 : hintsY() - detailsH - 8;
        gridH = Math.max(50, bottom - gridY);

        landscapeTiles = tv || shortScreen || (widthDp >= 1200 && heightDp < 760);
        gap = shortScreen ? 10 : phone ? 10 : 14;
        columns = simple ? 1 : shortScreen ? (gridW >= 370 ? 4 : 3) : phone ? 3 : large ? 6 : (widthDp < 760 ? 4 : 5);
        cardW = (gridW - gap * (columns - 1)) / columns;
        cardH = simple ? 44 : cardW * (landscapeTiles ? 9f / 16f : 4f / 3f);
        showTitles = !simple;
        cellH = cardH + (showTitles ? 28 : 0);
        rows = Math.max(1, (int) ((gridH + gap) / (cellH + gap)));
        if (!simple && rows < 2) {
            // A short phone fits another row when the cards drop their captions.
            float bare = cardH;
            int more = Math.max(1, (int) ((gridH + gap) / (bare + gap)));
            if (more > rows) {
                showTitles = false;
                cellH = bare;
                rows = more;
            }
        }
        pageSize = Math.max(1, columns * rows);
        first = selected / pageSize * pageSize;
        gridUsed = rows * cellH + (rows - 1) * gap;
        if (shortScreen) gridH = Math.min(gridH, gridUsed);
        if (!shortScreen) {
            float used = rows * cellH + (rows - 1) * gap;
            gridY += Math.max(0, (gridH - used) / 2);
            gridH -= Math.max(0, (gridH - used) / 2);
        }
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

    private void addHeader() {
        View glass = new View(getContext());
        glass.setBackgroundColor(0xe6080e20);
        place(this, glass, 0, 0, widthDp, headerHeight());

        logoSize = phone ? 32 : shortScreen ? 28 : large ? 44 : 36;
        float logoX = margin(), logoY = (headerHeight() - logoSize) / 2;
        ImageView icon = new ImageView(getContext());
        icon.setImageResource(R.drawable.luna_icon);
        icon.setBackground(SpaceTheme.shape(SpaceTheme.GLASS, px(logoSize * .3f), 0, 0));
        icon.setClipToOutline(true);
        icon.setScaleType(ImageView.ScaleType.CENTER_CROP);
        place(this, icon, logoX, logoY, logoSize, logoSize);

        float nameSize = phone ? 18 : shortScreen ? 16 : large ? 22 : 20;
        TextView name = SpaceTheme.label(getContext(), "LunaONE", nameSize, SpaceTheme.TEXT, true);
        float nameWidth = phone ? 96 : shortScreen ? 78 : large ? 140 : 120;
        place(this, name, logoX + logoSize + 8, logoY, nameWidth, logoSize);
        navStart = logoX + logoSize + 8 + nameWidth + (shortScreen ? 4 : 14);

        if (inlineNav) addInlineNav();
        else if (phone) addStatus(widthDp - margin(), headerHeight());
    }

    private void addInlineNav() {
        float size = shortScreen ? 38 : large ? 58 : 50;
        float x = widthDp - margin() - rightGutter() - size;
        accountAction(x, size);
        settingsAction(x - size - 8, size);
        float limit = x - size - 8 - 8;

        String[] labels = {t("Top 10"), t("Reprendre"), t("Tous les jeux"), t("Rechercher")};
        String[] icons = {"trophy", "clock", "grid", "search"};
        float tabH = shortScreen ? 36 : 40;
        float y = (headerHeight() - tabH) / 2;
        float xPos = navStart;
        for (int i = 0; i < 4; i++) {
            float w = Math.min(shortScreen ? 126 : 132, labels[i].length() * (shortScreen ? 7.4f : 8.6f) + 42);
            if (xPos + w > limit) break;
            addTab(xPos, labels[i], icons[i],
                i == 3 ? !query.isEmpty() : (i < 2 ? section == i : section >= 2) && query.isEmpty(), i, false, w, tabH);
            xPos += w + 6;
        }
    }

    private void addTabs() {
        float margin = margin();
        float total = widthDp - margin * 2;
        float item = Math.min(150, total / 4);
        float x = margin + (total - item * 4) / 2;
        float y = headerHeight() + 6;
        View glass = new View(getContext());
        glass.setBackground(SpaceTheme.shape(0xf20c1329, px(20), 0, 0));
        place(this, glass, x - 8, y - 2, item * 4 + 16, 50);
        String[] labels = {t("Top 10"), t("Reprendre"), t("Tous les jeux"), t("Rechercher")};
        String[] icons = {"trophy", "clock", "grid", "search"};
        for (int i = 0; i < 4; i++) addTab(x + i * item, labels[i], icons[i],
            i == 3 ? !query.isEmpty() : (i < 2 ? section == i : section >= 2) && query.isEmpty(), i, true, item, 50);
        addHeaderActions();
    }

    private void addHeaderActions() {
        float size = large ? 62 : 54;
        float x = widthDp - margin() - size;
        accountAction(x, size);
        settingsAction(x - size - 8, size);
    }

    private void addTab(float x, String text, String icon, boolean selected, int index, boolean inline, float w,
                        float h) {
        FrameLayout box = new FrameLayout(getContext());
        box.setFocusable(true);
        box.setClickable(true);
        box.setContentDescription(text);
        box.setId(View.generateViewId());
        float glyph = inline ? 20 : 16;
        if (inline) {
            LineIcon glyphView = new LineIcon(getContext(), icon, selected ? SpaceTheme.CYAN : SpaceTheme.TEXT);
            place(box, glyphView, (w - glyph) / 2, 5, glyph, glyph);
            TextView caption = SpaceTheme.label(getContext(), text, 9.5f,
                selected ? SpaceTheme.TEXT : SpaceTheme.SECONDARY, true, Gravity.CENTER);
            place(box, caption, 0, 27, w, 20);
        } else {
            LineIcon glyphView = new LineIcon(getContext(), icon, selected ? SpaceTheme.CYAN : SpaceTheme.TEXT);
            place(box, glyphView, 8, (h - glyph) / 2, glyph, glyph);
            TextView caption = SpaceTheme.label(getContext(), text, shortScreen ? 10.5f : 12,
                selected ? SpaceTheme.TEXT : SpaceTheme.SECONDARY, true, Gravity.START);
            place(box, caption, 8 + glyph + 6, 0, w - glyph - 20, h);
        }
        box.setBackground(SpaceTheme.shape(selected ? SpaceTheme.CYAN_FAINT : Color.TRANSPARENT, px(13),
            selected ? px(1.4f) : 0, SpaceTheme.CYAN));
        box.setOnFocusChangeListener((view, focused) -> box.setBackground(SpaceTheme.shape(
            focused || selected ? SpaceTheme.CYAN_FAINT : Color.TRANSPARENT, px(13),
            focused || selected ? px(1.6f) : 0, SpaceTheme.CYAN)));
        box.setOnClickListener(view -> {
            if (busy) return;
            if (!signedIn || index == 3) actions.search();
            else actions.section(index);
        });
        controls.add(box);
        if (selected) activeNav = box;
        place(this, box, x, inline ? headerHeight() + 6 : (headerHeight() - h) / 2, w, h);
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
        TextView caption = SpaceTheme.label(getContext(), t("Compte"), 9, SpaceTheme.SECONDARY, true, Gravity.CENTER);
        place(box, caption, 0, disc + 2, size, 14);
        box.setOnClickListener(view -> {
            if (busy) return;
            actions.account();
        });
        controls.add(box);
        place(this, box, x, 6, size, size);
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
        TextView caption = SpaceTheme.label(getContext(), t("Réglages"), 9, SpaceTheme.SECONDARY, true, Gravity.CENTER);
        place(box, caption, 0, disc + 2, size, 14);
        box.setOnClickListener(view -> {
            if (busy) return;
            actions.settings();
        });
        controls.add(box);
        place(this, box, x, 6, size, size);
    }

    private void addStatus(float rightEdge, float height) {
        TextView summary = SpaceTheme.label(getContext(), "", 10, SpaceTheme.SECONDARY, false, Gravity.CENTER);
        summary.setBackground(SpaceTheme.shape(SpaceTheme.GLASS, px(13), px(1), SpaceTheme.RING));
        float w = Math.min(150, widthDp * .42f);
        float x = Math.max(margin(), rightEdge - w);
        place(this, summary, x, (height - 24) / 2, w, 24);
        system = summary;
    }

    private void addDock() {
        float dockH = 68, x = margin(), y = heightDp - dockH - 10;
        View glass = new View(getContext());
        glass.setBackground(SpaceTheme.shape(0xf20c1329, px(24), px(1.2f), SpaceTheme.RING));
        place(this, glass, x, y, widthDp - margin() * 2, dockH);
        float inner = widthDp - margin() * 2 - 10, item = inner / 6;
        String[] labels = {t("Top 10"), t("Reprendre"), t("Tous les jeux"), t("Rechercher"), t("Compte"), t("Réglages")};
        String[] icons = {"trophy", "clock", "grid", "search", "account", "settings"};
        for (int i = 0; i < 6; i++) {
            boolean selected = i < 3 ? (i < 2 ? section == i : section >= 2) && query.isEmpty() :
                i == 3 && !query.isEmpty();
            dockItem(x + 5 + i * item, y + 4, item, dockH - 8, labels[i], icons[i], i, selected);
        }
    }

    private void dockItem(float x, float y, float w, float h, String text, String icon, int index, boolean selected) {
        FrameLayout box = new FrameLayout(getContext());
        box.setFocusable(true);
        box.setClickable(true);
        box.setContentDescription(text);
        box.setId(View.generateViewId());
        float glyph = 20;
        LineIcon view = new LineIcon(getContext(), icon, selected ? SpaceTheme.CYAN : SpaceTheme.TEXT);
        place(box, view, (w - glyph) / 2, 5, glyph, glyph);
        TextView caption = SpaceTheme.label(getContext(), text, 8, selected ? SpaceTheme.TEXT : SpaceTheme.SECONDARY,
            true, Gravity.CENTER);
        caption.setSingleLine(false);
        caption.setMaxLines(2);
        caption.setEllipsize(TextUtils.TruncateAt.END);
        place(box, caption, 2, 27, w - 4, 26);
        Runnable decorate = () -> box.setBackground(SpaceTheme.shape(
            selected ? SpaceTheme.CYAN_FAINT : Color.TRANSPARENT, px(15),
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
        bannerBox.setBackground(SpaceTheme.shape(0xf2101830, px(17), px(1.4f), SpaceTheme.CYAN));
        float w = Math.min(widthDp - margin() * 2 - rightGutter(), 400);
        float y = dock ? heightDp - 68 - 10 - 46 : headerHeight() + 8;
        place(this, bannerBox, (widthDp - w) / 2, y, w, 38);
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
            LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(px(18), px(18));
            size.setMarginStart(px(12));
            size.setMarginEnd(px(6));
            bannerBox.addView(spinner, size);
        }
        TextView text = SpaceTheme.label(getContext(), banner, 11, SpaceTheme.TEXT, true);
        text.setSingleLine(false);
        text.setMaxLines(2);
        text.setPadding(px(bannerBusy ? 0 : 12), 0, px(12), 0);
        bannerBox.addView(text, new LinearLayout.LayoutParams(0, -2, 1));
        bannerBox.setAlpha(0f);
        bannerBox.animate().alpha(1f).setDuration(160).start();
    }

    private void addWelcome() {
        float w = Math.min(widthDp - margin() * 2, shortScreen ? 470 : phone ? 360 : 560);
        float available = hintsY() - contentTop() - 12;
        float h = Math.min(shortScreen ? 200 : phone ? 300 : 280, available);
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
    }

    private void addHeading() {
        float left = margin();
        float y = contentTop();
        View accent = new View(getContext());
        accent.setBackground(SpaceTheme.shape(SpaceTheme.CYAN, px(2), 0, 0));
        place(this, accent, left, y + 6, 4, 20);
        String heading = query.isEmpty() ? t(SECTIONS[section]) : t("Rechercher");
        TextView titleView = SpaceTheme.label(getContext(), heading, phone ? 19 : 21, SpaceTheme.TEXT, true);
        float titleWidth = Math.min(widthDp * .5f, heading.length() * (phone ? 11 : 12) + 8);
        place(this, titleView, left + 12, y, titleWidth, headingHeight());
        if (!content.games.isEmpty()) {
            String count = t("{} jeux").replace("{}", Integer.toString(content.games.size()));
            TextView amount = SpaceTheme.label(getContext(), count, 10, SpaceTheme.CYAN, true, Gravity.CENTER);
            amount.setBackground(SpaceTheme.shape(SpaceTheme.CYAN_FAINT, px(11), px(1), SpaceTheme.RING));
            float w = count.length() * 10 * .62f + 20;
            place(this, amount, left + 12 + titleWidth + 8, y + 7, w, 20);
        }
        status = SpaceTheme.label(getContext(), message, 10, SpaceTheme.SECONDARY, false, Gravity.END);
        status.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
        place(this, status, left + widthDp * .55f, y + 7,
            Math.max(60, widthDp - left * 2 - rightGutter() - widthDp * .55f), 20);
    }

    private void addGrid() {
        if (content.games.isEmpty()) return;
        int count = Math.min(pageSize, content.games.size() - first);
        for (int i = 0; i < count; i++) {
            int index = first + i;
            int column = i % columns, row = i / columns;
            float x = gridX + column * (cardW + gap);
            float y = gridY + row * (cellH + gap);
            Content.Game game = content.games.get(index);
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
                ImageView art = new ImageView(getContext());
                art.setScaleType(ImageView.ScaleType.CENTER_CROP);
                art.setBackground(SpaceTheme.shape(SpaceTheme.CARD, px(13), 0, 0));
                art.setClipToOutline(true);
                place(cell, art, 0, 0, cardW, cardH);
                Artwork.show(art, game.cover());
                if (section == 0 && query.isEmpty()) {
                    TextView rank = SpaceTheme.label(getContext(), "#" + (index + 1), 10, Color.WHITE, true,
                        Gravity.CENTER);
                    rank.setBackground(SpaceTheme.shape(0xcc7a5cff, px(10), 0, 0));
                    place(cell, rank, 6, 6, 30, 20);
                }
                if (game.access().equals("locked")) {
                    LineIcon lock = new LineIcon(getContext(), "lock", SpaceTheme.TEXT);
                    lock.setBackground(SpaceTheme.shape(0xdd080e20, px(11), px(1), SpaceTheme.RING));
                    place(cell, lock, cardW - 30, 6, 24, 24);
                }
                if (showTitles) {
                    TextView name = SpaceTheme.label(getContext(), game.title(), 9.5f, SpaceTheme.SECONDARY, false,
                        Gravity.START);
                    name.setSingleLine(false);
                    name.setMaxLines(2);
                    name.setEllipsize(TextUtils.TruncateAt.END);
                    place(cell, name, 2, cardH + 3, cardW - 4, 24);
                }
            }
            cell.setOnTouchListener((view, event) -> {
                touchAt = android.os.SystemClock.uptimeMillis();
                return false;
            });
            cell.setOnFocusChangeListener((view, focused) -> {
                updateCover(cell, focused || index == selected);
                if (focused && android.os.SystemClock.uptimeMillis() - touchAt > 600) select(index, true);
            });
            cell.setOnClickListener(view -> {
                if (busy) return;
                if (tv || index == selected) actions.play(index);
                else select(index, false);
            });
            addView(cell, frame(x, y, cardW, cellH));
            covers.add(cell);
            controls.add(cell);
        }
        if (covers.isEmpty()) {
            TextView empty = SpaceTheme.label(getContext(), t("Aucun jeu dans cette rubrique."), 16,
                SpaceTheme.SECONDARY, false);
            place(this, empty, gridX + 8, gridY + 20, gridW, 40);
        }
    }

    private void addDetails() {
        float x = shortScreen ? widthDp - margin() - rightGutter() - detailsW : margin();
        float y = shortScreen ? gridY : hintsY() - detailsH;
        float w = shortScreen ? detailsW : widthDp - margin() * 2;
        float h = shortScreen ? Math.min(gridH, Math.max(172, gridUsed)) : detailsH;

        LinearLayout card = new LinearLayout(getContext());
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(px(shortScreen ? 14 : 16), px(10), px(shortScreen ? 14 : 16), px(10));
        card.setBackground(SpaceTheme.shape(0xcc0c1428, px(18), px(1.2f), SpaceTheme.RING));

        title = SpaceTheme.label(getContext(), "", shortScreen ? 18 : phone ? 21 : large ? 25 : 22,
            SpaceTheme.TEXT, true);
        title.setSingleLine(false);
        title.setMaxLines(2);
        card.addView(title);
        LinearLayout line = new LinearLayout(getContext());
        line.setGravity(Gravity.CENTER_VERTICAL);
        offer = SpaceTheme.label(getContext(), "", 10, SpaceTheme.GREEN, true, Gravity.CENTER);
        offer.setBackground(SpaceTheme.shape(0x336ef0c8, px(10), px(1), SpaceTheme.GREEN));
        offer.setPadding(px(8), px(2), px(8), px(2));
        metadata = SpaceTheme.label(getContext(), "", 10, SpaceTheme.SECONDARY, false);
        line.addView(offer);
        LinearLayout.LayoutParams metaSize = new LinearLayout.LayoutParams(0, -2, 1);
        metaSize.setMarginStart(px(8));
        line.addView(metadata, metaSize);
        LinearLayout.LayoutParams lineSize = new LinearLayout.LayoutParams(-1, -2);
        lineSize.topMargin = px(3);
        card.addView(line, lineSize);
        if (!shortScreen) {
            View spacer = new View(getContext());
            card.addView(spacer, new LinearLayout.LayoutParams(-1, 0, 1));
        }

        LinearLayout bar = new LinearLayout(getContext());
        bar.setGravity(Gravity.CENTER_VERTICAL);
        int count = content.games.size();
        if (count > pageSize) {
            int pages = (count + pageSize - 1) / pageSize;
            int page = first / pageSize;
            Button before = pageButton("‹", -1);
            before.setVisibility(page > 0 ? VISIBLE : INVISIBLE);
            bar.addView(before, new LinearLayout.LayoutParams(px(30), px(32)));
            pageLabel = SpaceTheme.label(getContext(), (page + 1) + " / " + pages, 10,
                SpaceTheme.SECONDARY, true, Gravity.CENTER);
            bar.addView(pageLabel, new LinearLayout.LayoutParams(px(46), px(32)));
            Button after = pageButton("›", 1);
            after.setVisibility(page + 1 < pages ? VISIBLE : INVISIBLE);
            bar.addView(after, new LinearLayout.LayoutParams(px(30), px(32)));
        }
        View fill = new View(getContext());
        bar.addView(fill, new LinearLayout.LayoutParams(0, 1, 1));
        play = SpaceTheme.button(getContext(), "▶   " + t("JOUER"), true, () -> actions.play(selected));
        play.setId(View.generateViewId());
        play.setGravity(Gravity.CENTER);
        play.setIncludeFontPadding(false);
        play.setTextSize(TypedValue.COMPLEX_UNIT_SP, shortScreen ? 14 : 15);
        play.setPadding(0, 0, 0, 0);
        bar.addView(play, phone ? new LinearLayout.LayoutParams(0, px(44), 1)
            : new LinearLayout.LayoutParams(px(210), px(44)));
        cancel = SpaceTheme.button(getContext(), t("Annuler"), false, actions::cancel);
        cancel.setVisibility(GONE);
        bar.addView(cancel, new LinearLayout.LayoutParams(px(92), px(40)));
        controls.remove(cancel);
        LinearLayout.LayoutParams barSize = new LinearLayout.LayoutParams(-1, px(44));
        barSize.topMargin = px(shortScreen ? 12 : 6);
        card.addView(bar, barSize);
        addView(card, frame(x, y, w, h));
    }

    private Button pageButton(String text, int direction) {
        Button button = SpaceTheme.button(getContext(), text, false, () -> turnPage(direction));
        button.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
        button.setPadding(0, 0, 0, 0);
        button.setContentDescription(direction < 0 ? t("Page précédente") : t("Page suivante"));
        controls.add(button);
        return button;
    }

    private void addFooter() {
        if (phone || shortScreen) return;
        try {
            String version = getContext().getPackageManager().getPackageInfo(getContext().getPackageName(), 0).versionName;
            TextView build = SpaceTheme.label(getContext(), "V" + version, 10, SpaceTheme.SECONDARY, false, Gravity.END);
            place(this, build, widthDp - margin() - rightGutter() - 80, hintsY() + 2, 80, 20);
        } catch (PackageManager.NameNotFoundException ignored) {}
        String hint = t("Naviguer") + "   ·   " + t("Valider");
        TextView help = SpaceTheme.label(getContext(), hint, 10, SpaceTheme.SECONDARY, false);
        place(this, help, margin(), hintsY() + 2, widthDp - margin() * 2 - 90, 20);
    }

    private void updateSystemStatus() {
        handler.removeCallbacks(tick);
        if (system == null || !isAttachedToWindow()) return;
        String clock = android.text.format.DateFormat.getTimeFormat(getContext()).format(new java.util.Date());
        system.setText(clock + systemStatus.get());
        handler.postDelayed(tick, 30_000);
    }

    private void turnPage(int direction) {
        int page = first / pageSize;
        int target = (page + direction) * pageSize;
        if (target < 0 || target >= content.games.size() || busy) return;
        first = target;
        selected = target;
        actions.selection(selected);
        render();
    }

    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        int key = event.getKeyCode();
        if (!busy && event.getAction() == KeyEvent.ACTION_DOWN && !covers.isEmpty()) {
            int focused = -1;
            for (int i = 0; i < covers.size(); i++) if (covers.get(i).hasFocus()) focused = i;
            if (focused >= 0) {
                boolean lastColumn = (focused + 1) % columns == 0 || focused == covers.size() - 1;
                boolean bottomRow = focused / columns == rows - 1 || focused == covers.size() - 1;
                if ((key == KeyEvent.KEYCODE_DPAD_RIGHT || key == KeyEvent.KEYCODE_DPAD_DOWN) && lastColumn &&
                    bottomRow && first + pageSize < content.games.size()) {
                    turnPage(1);
                    return true;
                }
                if ((key == KeyEvent.KEYCODE_DPAD_LEFT || key == KeyEvent.KEYCODE_DPAD_UP) && focused == 0 &&
                    first > 0) {
                    turnPage(-1);
                    return true;
                }
            }
        }
        return super.dispatchKeyEvent(event);
    }

    private void select(int index, boolean immediate) {
        if (index < 0 || index >= content.games.size()) return;
        boolean pageChange = index < first || index >= first + pageSize;
        selected = index;
        actions.selection(index);
        if (pageChange) {
            first = index / pageSize * pageSize;
            render();
        } else {
            refreshSelection(immediate);
        }
    }

    private void refreshSelection(boolean immediate) {
        if (content.games.isEmpty()) return;
        if (selected >= content.games.size()) selected = 0;
        if (first > selected) first = selected / pageSize * pageSize;
        Content.Game game = content.games.get(selected);
        if (title != null) title.setText(game.title());
        if (offer != null) {
            offer.setText(game.offer());
            offer.setTextColor(game.access().equals("included") ? SpaceTheme.GREEN : SpaceTheme.VIOLET);
            offer.setBackground(SpaceTheme.shape(game.access().equals("included") ? 0x336ef0c8 : 0x33a98cff,
                px(10), px(1), game.access().equals("included") ? SpaceTheme.GREEN : SpaceTheme.VIOLET));
            offer.setVisibility(game.offer().isEmpty() ? GONE : VISIBLE);
        }
        if (metadata != null) metadata.setText(game.metadata());
        if (play != null) {
            play.setText((game.access().equals("locked") ? "" : "▶   ") + t("JOUER"));
            play.setContentDescription(game.access().equals("locked") ? t("Nécessite Luna Premium") : t("Jouer"));
        }
        for (int i = 0; i < covers.size(); i++) updateCover(covers.get(i), first + i == selected);
        if (pageLabel != null) {
            int pages = Math.max(1, (content.games.size() + pageSize - 1) / pageSize);
            pageLabel.setText((first / pageSize + 1) + " / " + pages);
        }
        if (immediate && tv && !busy && !covers.isEmpty()) {
            int index = selected - first;
            if (index >= 0 && index < covers.size()) covers.get(index).requestFocus();
        }
        handler.removeCallbacks(backdropLoader);
        handler.postDelayed(backdropLoader, immediate ? 0 : 120);
    }

    private void loadBackdrop() {
        if (backdrop != null && !content.games.isEmpty())
            Artwork.showBackdrop(backdrop, content.games.get(selected).backdrop());
    }

    private void updateCover(FrameLayout cover, boolean selected) {
        cover.setBackground(SpaceTheme.shape(Color.TRANSPARENT, px(14), px(selected ? 2.4f : 1),
            selected ? SpaceTheme.CYAN : SpaceTheme.RING));
        cover.setScaleX(selected && !simple ? 1.02f : 1);
        cover.setScaleY(selected && !simple ? 1.02f : 1);
        cover.setTranslationZ(px(selected ? 6 : 0));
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
