// SPDX-License-Identifier: GPL-3.0-only
package app.lunacore.android;

import android.app.Activity;
import android.graphics.Color;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.function.Function;

/**
 * The settings of every LunaONE client: categories, then rows, then the value
 * of a row. Phones get a strip of category chips and one list; tablets and
 * televisions keep the rail on the left. All sizes are dp, so the text stays
 * readable on a phone and a television alike.
 */
final class SettingsScreen extends FrameLayout {
    interface Actions {
        void apply(int choice, int value);
        void theme(int index);
        void font(int index);
        void checkUpdates();
        void signOut();
        void close();
    }

    interface Source {
        String[] choices();
        String[] notes();
        String[] account();
        String[] about();
        int theme();
        int font();
        boolean signedIn();
    }

    private record Choice(String section, String title, int selected, String[] values) {}
    private record Entry(String title, String value, int kind, int choice, boolean on, Runnable action) {}
    private record Category(String title, String icon, ArrayList<Entry> rows) {}

    private final Function<String, String> translate;
    private final Source source;
    private final Actions actions;
    private final boolean tv;
    private final Runnable rebuild = this::render;
    private int category, column, row, value, editing = -1, first;
    private int motion = 3;
    private boolean phone, large, shortScreen, touched;
    private float widthDp, heightDp, touchX, touchY;
    private int insetLeft, insetTop, insetRight, insetBottom;
    private int systemLeft, systemTop, systemRight, systemBottom;

    SettingsScreen(Activity activity, boolean tv, Function<String, String> translate, Source source, Actions actions) {
        super(activity);
        this.tv = tv;
        this.translate = translate;
        this.source = source;
        this.actions = actions;
        setFocusable(true);
        setFocusableInTouchMode(true);
        setBackgroundColor(0xf2080e20);
        setClickable(true);
        setOnApplyWindowInsetsListener((view, insets) -> {
            systemLeft = insets.getSystemWindowInsetLeft();
            systemTop = insets.getSystemWindowInsetTop();
            systemRight = insets.getSystemWindowInsetRight();
            systemBottom = insets.getSystemWindowInsetBottom();
            removeCallbacks(rebuild);
            post(rebuild);
            return insets;
        });
    }

    private String t(String key) { return translate.apply(key); }

    @Override protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        removeCallbacks(rebuild);
        post(rebuild);
    }

    void refresh() {
        removeCallbacks(rebuild);
        post(rebuild);
    }

    private ArrayList<Category> categories() {
        String[] data;
        try { data = source.choices(); }
        catch (RuntimeException unavailable) { data = new String[0]; }
        if (data == null) data = new String[0];
        ArrayList<Choice> choices = new ArrayList<>();
        for (int i = 0; i < data.length; ) {
            String section = data[i++];
            String title = data[i++];
            int selected = Integer.parseInt(data[i++]);
            int size = Integer.parseInt(data[i++]);
            String[] values = java.util.Arrays.copyOfRange(data, i, i + size);
            i += size;
            choices.add(new Choice(section, title, selected, values));
        }
        ArrayList<Category> result = new ArrayList<>();
        String[] icons = {"settings", "gamepad", "display"};
        for (int index = 0; index < choices.size(); index++) {
            Choice choice = choices.get(index);
            if (result.isEmpty() || !result.get(result.size() - 1).title().equals(choice.section())) {
                if (result.size() == 2)
                    for (String note : source.notes()) result.get(1).rows().add(note(note));
                result.add(new Category(choice.section(), icons[Math.min(result.size(), icons.length - 1)],
                    new ArrayList<>()));
            }
            boolean binary = choice.values().length == 2 &&
                ((choice.values()[0].equals(t("Non")) && choice.values()[1].equals(t("Oui"))) ||
                 (choice.values()[0].equals(t("Désactivé")) && choice.values()[1].equals(t("Activé"))));
            result.get(result.size() - 1).rows().add(new Entry(choice.title(), choice.values()[choice.selected()],
                binary ? 1 : 0, index, choice.selected() == 1, null));
        }
        ArrayList<Entry> look = new ArrayList<>();
        look.add(new Entry(t("Palette"), SpaceTheme.themeName(), 4, SpaceTheme.theme(), false, null));
        look.add(new Entry(t("Police"), SpaceTheme.fontName(), 5, SpaceTheme.font(), false, null));
        result.add(new Category(t("Apparence"), "display", look));
        if (source.signedIn()) {
            ArrayList<Entry> rows = new ArrayList<>();
            String[] account = source.account();
            if (account != null)
                for (String line : account) if (line != null && !line.isEmpty()) rows.add(note(line));
            rows.add(new Entry(t("Se déconnecter"), "", 2, -1, false, actions::signOut));
            result.add(new Category(t("Compte"), "account", rows));
        }
        ArrayList<Entry> about = new ArrayList<>();
        about.add(new Entry(t("Vérifier les mises à jour"), "", 2, -1, false, actions::checkUpdates));
        String[] aboutLines = source.about();
        if (aboutLines != null) for (String line : aboutLines) about.add(note(line));
        result.add(new Category(t("À propos"), "info", about));
        return result;
    }

    private static Entry note(String text) { return new Entry(text, "", 3, -1, false, null); }

    private Choice choice(int index) {
        String[] data = source.choices();
        int current = 0;
        for (int i = 0; i < data.length; ) {
            String section = data[i++];
            String title = data[i++];
            int selected = Integer.parseInt(data[i++]);
            int size = Integer.parseInt(data[i++]);
            String[] values = java.util.Arrays.copyOfRange(data, i, i + size);
            i += size;
            if (current++ == index) return new Choice(section, title, selected, values);
        }
        return null;
    }

    private ArrayList<Integer> targets(Category of) {
        ArrayList<Integer> targets = new ArrayList<>();
        for (int i = 0; i < of.rows().size(); i++) if (of.rows().get(i).kind() != 3) targets.add(i);
        return targets;
    }

    private void activate(Entry entry, int index) {
        column = 1;
        row = index;
        if (entry.kind() == 2) {
            entry.action().run();
            return;
        }
        if (entry.kind() == 1) {
            actions.apply(entry.choice(), entry.on() ? 0 : 1);
            render();
            return;
        }
        if (entry.kind() == 4) {
            actions.theme((entry.choice() + 1) % SpaceTheme.THEMES.length);
            render();
            return;
        }
        if (entry.kind() == 5) {
            actions.font((entry.choice() + 1) % SpaceTheme.FONTS.length);
            render();
            return;
        }
        Choice chosen = choice(entry.choice());
        if (chosen == null) return;
        editing = entry.choice();
        value = chosen.selected();
        column = 2;
        motion = 1;
        render();
    }

    // Remote, controller and keyboard. False for keys left to the system.
    boolean handleKey(KeyEvent event) {
        int key = event.getKeyCode();
        boolean back = key == KeyEvent.KEYCODE_BACK || key == KeyEvent.KEYCODE_ESCAPE ||
            key == KeyEvent.KEYCODE_BUTTON_B;
        boolean enter = key == KeyEvent.KEYCODE_DPAD_CENTER || key == KeyEvent.KEYCODE_ENTER ||
            key == KeyEvent.KEYCODE_NUMPAD_ENTER || key == KeyEvent.KEYCODE_BUTTON_A;
        boolean handled = back || enter || key == KeyEvent.KEYCODE_DPAD_UP || key == KeyEvent.KEYCODE_DPAD_DOWN ||
            key == KeyEvent.KEYCODE_DPAD_LEFT || key == KeyEvent.KEYCODE_DPAD_RIGHT ||
            key == KeyEvent.KEYCODE_BUTTON_L1 || key == KeyEvent.KEYCODE_BUTTON_R1 ||
            key == KeyEvent.KEYCODE_BUTTON_START || key == KeyEvent.KEYCODE_MENU;
        if (!handled) return false;
        if (event.getAction() != KeyEvent.ACTION_DOWN) return true;
        touched = false;
        ArrayList<Category> all = categories();
        category = Math.max(0, Math.min(category, all.size() - 1));
        Category current = all.get(category);
        ArrayList<Integer> targets = targets(current);
        if (key == KeyEvent.KEYCODE_BUTTON_START || key == KeyEvent.KEYCODE_MENU) {
            actions.close();
            return true;
        }
        if (key == KeyEvent.KEYCODE_BUTTON_L1 || key == KeyEvent.KEYCODE_BUTTON_R1) {
            changeCategory(category + (key == KeyEvent.KEYCODE_BUTTON_R1 ? 1 : -1), all.size());
            column = 0;
            render();
            return true;
        }
        if (column == -1) {
            if (enter || back) {
                actions.close();
                return true;
            }
            if (key == KeyEvent.KEYCODE_DPAD_DOWN || key == KeyEvent.KEYCODE_DPAD_LEFT) column = 0;
        } else if (column == 0) {
            if (phone && (key == KeyEvent.KEYCODE_DPAD_LEFT || key == KeyEvent.KEYCODE_DPAD_RIGHT)) {
                changeCategory(category + (key == KeyEvent.KEYCODE_DPAD_RIGHT ? 1 : -1), all.size());
            } else if (key == KeyEvent.KEYCODE_DPAD_UP && category == 0) {
                column = -1;
            } else if (key == KeyEvent.KEYCODE_DPAD_UP) {
                changeCategory(category - 1, all.size());
            } else if (key == KeyEvent.KEYCODE_DPAD_DOWN) {
                changeCategory(category + 1, all.size());
            } else if ((key == KeyEvent.KEYCODE_DPAD_RIGHT || key == KeyEvent.KEYCODE_DPAD_DOWN || enter) &&
                !targets.isEmpty()) {
                column = 1;
                row = targets.get(0);
            } else if (back || key == KeyEvent.KEYCODE_DPAD_LEFT) {
                actions.close();
                return true;
            }
        } else if (column == 1) {
            int at = targets.indexOf(row);
            if (at < 0 && !targets.isEmpty()) row = targets.get(0);
            else if (key == KeyEvent.KEYCODE_DPAD_UP && at > 0) row = targets.get(at - 1);
            else if (key == KeyEvent.KEYCODE_DPAD_DOWN && at + 1 < targets.size()) row = targets.get(at + 1);
            else if (key == KeyEvent.KEYCODE_DPAD_LEFT || back) column = 0;
            else if (enter && row < current.rows().size()) {
                activate(current.rows().get(row), row);
                return true;
            }
        } else {
            Choice chosen = choice(editing);
            int count = chosen == null ? 0 : chosen.values().length;
            if (key == KeyEvent.KEYCODE_DPAD_UP) value = Math.max(0, value - 1);
            else if (key == KeyEvent.KEYCODE_DPAD_DOWN) value = Math.min(count - 1, value + 1);
            else if (key == KeyEvent.KEYCODE_DPAD_LEFT || back) backToRows();
            else if (enter && editing >= 0) {
                int index = editing;
                backToRows();
                actions.apply(index, value);
            }
        }
        render();
        return true;
    }

    // A swipe over the list of values moves it on a phone, where there is no
    // remote and the whole list does not fit.
    @Override public boolean dispatchTouchEvent(MotionEvent event) {
        if (editing < 0 && shortScreen) {
            if (event.getActionMasked() == MotionEvent.ACTION_DOWN) {
                touchX = event.getX();
                touchY = event.getY();
            } else if (event.getActionMasked() == MotionEvent.ACTION_UP) {
                float dy = touchY - event.getY();
                float dx = Math.abs(touchX - event.getX());
                if (Math.abs(dy) > px(30) && dx < px(60)) {
                    column = 1;
                    ArrayList<Category> all = categories();
                    int count = all.get(Math.max(0, Math.min(category, all.size() - 1))).rows().size();
                    first = Math.max(0, Math.min(count - 1, first + (dy > 0 ? 2 : -2)));
                    render();
                    return true;
                }
            }
        }
        if (editing >= 0) {
            if (event.getActionMasked() == MotionEvent.ACTION_DOWN) {
                touchX = event.getX();
                touchY = event.getY();
            } else if (event.getActionMasked() == MotionEvent.ACTION_UP) {
                float dy = touchY - event.getY();
                float dx = Math.abs(touchX - event.getX());
                Choice chosen = choice(editing);
                if (chosen != null && Math.abs(dy) > px(36) && dx < px(60)) {
                    int step = dy > 0 ? 3 : -3;
                    value = Math.max(0, Math.min(chosen.values().length - 1, value + step));
                    render();
                    return true;
                }
            }
        }
        return super.dispatchTouchEvent(event);
    }

    private void changeCategory(int index, int count) {
        index = Math.max(0, Math.min(index, count - 1));
        if (index == category) return;
        category = index;
        editing = -1;
        first = 0;
        motion = 3;
    }

    private void backToRows() {
        column = 1;
        editing = -1;
        motion = 2;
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
        shortScreen = heightDp < 480;
        phone = widthDp < 600 && !shortScreen;
        large = !phone && !shortScreen && widthDp >= 960;
        boolean keys = tv || !touched;

        removeAllViews();
        FrameLayout.LayoutParams chrome = new FrameLayout.LayoutParams(-1, -1);
        chrome.leftMargin = insetLeft;
        chrome.topMargin = insetTop;
        chrome.rightMargin = insetRight;
        chrome.bottomMargin = insetBottom;
        addView(new SpaceTheme.Backdrop(getContext()), chrome);
        ArrayList<Category> all = categories();
        category = Math.max(0, Math.min(category, all.size() - 1));
        Category current = all.get(category);

        float margin = phone ? 18 : shortScreen ? 16 : large ? 40 : 28;
        float header = phone ? 58 : shortScreen ? 46 : large ? 76 : 66;
        View headerGlass = new View(getContext());
        headerGlass.setBackgroundColor(0xe6080e20);
        place(this, headerGlass, 0, 0, widthDp, header);

        TextView title = SpaceTheme.label(getContext(), t("Réglages"), phone ? 21 : shortScreen ? 18 : 25,
            SpaceTheme.TEXT, true);
        place(this, title, margin, (header - 36) / 2, widthDp * .5f, 36);

        float closeWidth = phone ? 76 : shortScreen ? 86 : 120, closeHeight = shortScreen ? 34 : 40;
        boolean closeFocused = keys && column == -1;
        TextView close = SpaceTheme.label(getContext(), t("Fermer"), 13, SpaceTheme.TEXT, true, Gravity.CENTER);
        close.setBackground(SpaceTheme.shape(closeFocused ? SpaceTheme.CYAN_FAINT : SpaceTheme.GLASS,
            px(closeHeight / 2), px(closeFocused ? 2 : 1), closeFocused ? SpaceTheme.CYAN : SpaceTheme.RING));
        close.setFocusable(true);
        close.setOnClickListener(view -> actions.close());
        place(this, close, widthDp - margin - closeWidth, (header - closeHeight) / 2, closeWidth, closeHeight);

        float contentTop = header + (phone ? 12 : shortScreen ? 6 : 10);
        float hintsY = heightDp - (shortScreen ? 14 : 22);
        float paneX, paneWidth, paneTop, paneHeight;
        if (phone) {
            // Category chips: icon and short name, active one lit.
            float stripWidth = widthDp - margin * 2;
            float chipWidth = stripWidth / Math.max(1, all.size());
            for (int i = 0; i < all.size(); i++) {
                boolean chosen = i == category, focused = chosen && keys && column == 0;
                LinearLayout chip = new LinearLayout(getContext());
                chip.setOrientation(LinearLayout.VERTICAL);
                chip.setGravity(Gravity.CENTER_HORIZONTAL);
                chip.setBackground(SpaceTheme.shape(chosen ? SpaceTheme.CYAN_FAINT : 0x66101830, px(14),
                    focused ? px(2.4f) : chosen ? px(1.4f) : px(1), chosen ? SpaceTheme.CYAN : SpaceTheme.RING));
                chip.setFocusable(true);
                LineIcon icon = new LineIcon(getContext(), all.get(i).icon(), chosen ? SpaceTheme.CYAN : SpaceTheme.TEXT);
                chip.addView(icon, new LinearLayout.LayoutParams(px(24), px(24)));
                TextView name = SpaceTheme.label(getContext(), all.get(i).title(), 8.5f,
                    chosen ? SpaceTheme.TEXT : SpaceTheme.SECONDARY, true, Gravity.CENTER);
                name.setSingleLine(false);
                name.setMaxLines(2);
                chip.addView(name, new LinearLayout.LayoutParams(-1, -2));
                int index = i;
                chip.setOnClickListener(view -> {
                    touched = true;
                    if (category != index) motion = 3;
                    category = index;
                    column = 0;
                    editing = -1;
                    first = 0;
                    render();
                });
                place(this, chip, margin + i * chipWidth + 2, contentTop, chipWidth - 4, 62);
            }
            paneX = margin;
            paneWidth = widthDp - margin * 2;
            paneTop = contentTop + 72;
            paneHeight = hintsY - paneTop - 6;
            TextView currentTitle = SpaceTheme.label(getContext(), current.title(), 17, SpaceTheme.TEXT, true);
            place(this, currentTitle, paneX, paneTop, paneWidth, 28);
            paneTop += 34;
            paneHeight -= 34;
        } else {
            float railWidth = shortScreen ? 210 : large ? 280 : 240;
            for (int i = 0; i < all.size(); i++) {
                boolean chosen = i == category, focused = chosen && keys && column == 0;
                FrameLayout item = new FrameLayout(getContext());
                item.setFocusable(true);
                item.setBackground(SpaceTheme.shape(chosen ? SpaceTheme.CYAN_FAINT : Color.TRANSPARENT, px(14),
                    focused ? px(2.4f) : chosen ? px(1.4f) : 0, SpaceTheme.CYAN));
                if (chosen) {
                    View accent = new View(getContext());
                    accent.setBackground(SpaceTheme.shape(SpaceTheme.CYAN, px(2), 0, 0));
                    place(item, accent, 0, 12, 4, 26);
                }
                place(item, new LineIcon(getContext(), all.get(i).icon(), chosen ? SpaceTheme.CYAN : SpaceTheme.TEXT),
                    16, 13, 24, 24);
                place(item, SpaceTheme.label(getContext(), all.get(i).title(), shortScreen ? 13 : 15,
                    chosen ? SpaceTheme.TEXT : SpaceTheme.SECONDARY, chosen, Gravity.START), 48, 0, railWidth - 56, 50);
                int index = i;
                item.setOnClickListener(view -> {
                    touched = true;
                    if (category != index) motion = 3;
                    category = index;
                    column = 0;
                    editing = -1;
                    first = 0;
                    render();
                });
                place(this, item, margin, contentTop + i * (shortScreen ? 50 : 58), railWidth, 50);
            }
            View divider = new View(getContext());
            divider.setBackgroundColor(0x338fd6ff);
            place(this, divider, margin + railWidth + (shortScreen ? 14 : 20), contentTop, 1.2f,
                hintsY - contentTop - 10);
            paneX = margin + railWidth + (shortScreen ? 28 : 40);
            paneWidth = widthDp - paneX - margin;
            paneTop = contentTop;
            paneHeight = hintsY - paneTop - 6;
        }

        FrameLayout pane = new FrameLayout(getContext());
        pane.setClipChildren(true);
        place(this, pane, paneX, paneTop, paneWidth, paneHeight);
        Choice chosen = editing >= 0 ? choice(editing) : null;
        if (chosen != null) {
            TextView back = SpaceTheme.label(getContext(), "‹   " + chosen.title(), 18, SpaceTheme.TEXT, true);
            back.setOnClickListener(view -> {
                touched = true;
                backToRows();
                render();
            });
            place(pane, back, 10, 4, paneWidth - 20, 34);
            int visible = Math.max(2, (int) ((paneHeight - 50) / 50));
            int count = chosen.values().length;
            int top = Math.max(0, Math.min(value - visible + 1, count - visible));
            top = Math.min(top, value);
            for (int v = top; v < Math.min(count, top + visible); v++) {
                boolean selected = v == chosen.selected(), focused = v == value && keys;
                FrameLayout line = new FrameLayout(getContext());
                line.setBackground(SpaceTheme.shape(focused ? SpaceTheme.CYAN_FAINT : 0x14ffffff, px(12),
                    focused ? px(2.4f) : 0, SpaceTheme.CYAN));
                View mark = new View(getContext());
                mark.setBackground(SpaceTheme.shape(selected ? SpaceTheme.CYAN : Color.TRANSPARENT, px(10),
                    px(2), selected ? SpaceTheme.CYAN : SpaceTheme.RING));
                place(line, mark, 14, 15, 20, 20);
                if (selected) {
                    View dot = new View(getContext());
                    dot.setBackground(SpaceTheme.shape(SpaceTheme.INK, px(4), 0, 0));
                    place(line, dot, 20, 21, 8, 8);
                }
                place(line, SpaceTheme.label(getContext(), chosen.values()[v], 14,
                    selected ? SpaceTheme.TEXT : SpaceTheme.SECONDARY, selected), 44, 0, paneWidth - 60, 50);
                int index = v, choiceIndex = editing;
                line.setOnClickListener(view -> {
                    touched = true;
                    value = index;
                    backToRows();
                    actions.apply(choiceIndex, index);
                    render();
                });
                place(pane, line, 0, 46 + (v - top) * 50, paneWidth, 44);
            }
        } else {
            if (!phone)
                place(pane, SpaceTheme.label(getContext(), current.title(), 19, SpaceTheme.TEXT, true),
                    0, 0, paneWidth, 34);
            ArrayList<Entry> rows = current.rows();
            float listTop = phone ? 0 : 42;
            if (column == 1 && row < rows.size()) {
                first = Math.min(first, row);
                while (first < row && height(rows, first, row) > paneHeight - listTop - 12) first++;
            }
            first = Math.max(0, Math.min(first, Math.max(0, rows.size() - 1)));
            float y = listTop;
            int shownUntil = first;
            for (int i = first; i < rows.size() && y + (rows.get(i).kind() == 3 ? 32 : 52) - 6 <= paneHeight; i++) {
                shownUntil = i + 1;
                Entry entry = rows.get(i);
                if (entry.kind() == 3) {
                    place(pane, SpaceTheme.label(getContext(), entry.title(), 11, SpaceTheme.SECONDARY, false,
                        Gravity.START), 10, y, paneWidth - 20, 30);
                    y += 32;
                    continue;
                }
                boolean focused = keys && column == 1 && i == row;
                FrameLayout line = new FrameLayout(getContext());
                line.setBackground(SpaceTheme.shape(focused ? SpaceTheme.CYAN_FAINT : 0x14ffffff, px(12),
                    focused ? px(2.4f) : 0, SpaceTheme.CYAN));
                place(line, SpaceTheme.label(getContext(), entry.title(), shortScreen ? 12 : 13,
                    entry.kind() == 2 ? SpaceTheme.CYAN : SpaceTheme.TEXT, entry.kind() == 2, Gravity.START),
                    16, 0, paneWidth * .5f, 46);
                if (entry.kind() == 1) {
                    View track = new View(getContext());
                    track.setBackground(SpaceTheme.shape(entry.on() ? SpaceTheme.CYAN : 0x33ffffff, px(12), 0, 0));
                    place(line, track, paneWidth - 66, 10, 46, 24);
                    View knob = new View(getContext());
                    knob.setBackground(SpaceTheme.shape(SpaceTheme.TEXT, px(10), 0, 0));
                    place(line, knob, paneWidth - 66 + (entry.on() ? 24 : 3), 12, 20, 20);
                } else if (entry.kind() == 0 || entry.kind() == 4 || entry.kind() == 5) {
                    TextView currentValue = SpaceTheme.label(getContext(), entry.value() + "   ›", 12,
                        SpaceTheme.SECONDARY, false, Gravity.END);
                    place(line, currentValue, paneWidth * .45f, 0, paneWidth * .55f - 14, 46);
                } else {
                    TextView arrow = SpaceTheme.label(getContext(), "›", 16, SpaceTheme.CYAN, true, Gravity.END);
                    place(line, arrow, paneWidth - 44, 0, 28, 46);
                }
                int index = i;
                line.setOnClickListener(view -> {
                    touched = true;
                    activate(entry, index);
                });
                place(pane, line, 0, y, paneWidth, 46);
                y += 52;
            }
            if (first > 0) place(pane, SpaceTheme.label(getContext(), "▲", 10, SpaceTheme.SECONDARY, false),
                paneWidth - 26, 8, 18, 18);
            if (shownUntil < rows.size())
                place(pane, SpaceTheme.label(getContext(), "▼", 10, SpaceTheme.SECONDARY, false),
                    paneWidth / 2 - 9, paneHeight - 20, 18, 18);
        }
        if (motion != 0 && android.animation.ValueAnimator.areAnimatorsEnabled()) {
            pane.setAlpha(0);
            pane.setTranslationX(px(motion == 1 ? 30 : motion == 2 ? -30 : 0));
            pane.setTranslationY(px(motion == 3 ? 8 : 0));
            pane.animate().alpha(1).translationX(0).translationY(0).setDuration(200)
                .setInterpolator(new android.view.animation.DecelerateInterpolator()).start();
        }
        motion = 0;
        if (!phone && !shortScreen) {
            String hint = tv
                ? "OK / A  " + t("Valider") + "    ← / B  " + t("Retour") + "    L1 / R1  " + t("Rubriques")
                : "↑ ↓ ← →  " + t("Naviguer") + "    ↵  " + t("Valider") + "    Esc  " + t("Retour");
            place(this, SpaceTheme.label(getContext(), hint, 11, SpaceTheme.SECONDARY, false),
                margin, hintsY, widthDp - margin * 2, 22);
        }
        requestFocus();
    }

    private float height(ArrayList<Entry> rows, int from, int to) {
        float total = 0;
        for (int i = from; i <= to; i++) total += rows.get(i).kind() == 3 ? 32 : 52;
        return total;
    }

    private int px(float dpValue) { return Math.round(dpValue * getResources().getDisplayMetrics().density); }

    private void place(FrameLayout parent, View view, float xDp, float yDp, float wDp, float hDp) {
        FrameLayout.LayoutParams frame = new FrameLayout.LayoutParams(Math.max(0, px(wDp)), Math.max(0, px(hDp)),
            Gravity.TOP | Gravity.LEFT);
        frame.leftMargin = px(xDp) + (parent == this ? insetLeft : 0);
        frame.topMargin = px(yDp) + (parent == this ? insetTop : 0);
        parent.addView(view, frame);
    }
}
