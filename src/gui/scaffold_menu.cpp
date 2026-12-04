#include "scaffold_menu.h"

#include <string.h>
#include <wchar.h>

static int add_item(MenuScaffold* sc, int id, WidgetKind kind, void* ptr, int height, int gap)
{
    MenuScaffoldItem* it;
    if (!sc || !ptr || sc->item_count >= MENU_SCAFFOLD_MAX_ITEMS) return -1;
    it = &sc->items[sc->item_count++];
    it->kind = kind;
    it->ptr = ptr;
    it->id = id;
    it->height = (height > 0) ? height : 44;
    it->gap_after = (gap >= 0) ? gap : 12;
    return 0;
}

static void set_item_rect(MenuScaffoldItem* it, UiRect r)
{
    switch (it->kind) {
    case WIDGET_BUTTON:   ((WidgetButton*)it->ptr)->rect = r; break;
    case WIDGET_SLIDER:   ((WidgetSlider*)it->ptr)->rect = r; break;
    case WIDGET_CHECKBOX: ((WidgetCheckbox*)it->ptr)->rect = r; break;
    case WIDGET_TEXTVIEW: ((WidgetTextView*)it->ptr)->rect = r; break;
    case WIDGET_DROPDOWN: ((WidgetDropdown*)it->ptr)->rect = r; break;
    }
}

void menu_scaffold_init(MenuScaffold* sc, const wchar_t* title, const wchar_t* subtitle)
{
    if (!sc) return;
    memset(sc, 0, sizeof(*sc));
    if (title) {
        wcsncpy(sc->title, title, 63);
        sc->title[63] = L'\0';
    }
    if (subtitle) {
        wcsncpy(sc->subtitle, subtitle, 95);
        sc->subtitle[95] = L'\0';
    }
}

void menu_scaffold_set_right(MenuScaffold* sc, MenuRightDrawFn draw_fn,
                             MenuRightEventFn event_fn, void* user)
{
    if (!sc) return;
    sc->right_draw = draw_fn;
    sc->right_event = event_fn;
    sc->right_user = user;
}

int menu_scaffold_add_button(MenuScaffold* sc, int id, WidgetButton* b, int height, int gap)
{
    return add_item(sc, id, WIDGET_BUTTON, b, height, gap);
}

int menu_scaffold_add_slider(MenuScaffold* sc, int id, WidgetSlider* s, int height, int gap)
{
    return add_item(sc, id, WIDGET_SLIDER, s, height, gap);
}

int menu_scaffold_add_checkbox(MenuScaffold* sc, int id, WidgetCheckbox* c, int height, int gap)
{
    return add_item(sc, id, WIDGET_CHECKBOX, c, height, gap);
}

int menu_scaffold_add_textview(MenuScaffold* sc, int id, WidgetTextView* tv, int height, int gap)
{
    return add_item(sc, id, WIDGET_TEXTVIEW, tv, height, gap);
}

int menu_scaffold_add_dropdown(MenuScaffold* sc, int id, WidgetDropdown* d, int height, int gap)
{
    return add_item(sc, id, WIDGET_DROPDOWN, d, height, gap);
}

int menu_scaffold_remove_item(MenuScaffold* sc, int id)
{
    int i, j;
    if (!sc) return 0;
    for (i = 0; i < sc->item_count; ++i) {
        if (sc->items[i].id == id) {
            for (j = i + 1; j < sc->item_count; ++j) {
                sc->items[j - 1] = sc->items[j];
            }
            sc->item_count--;
            return 1;
        }
    }
    return 0;
}

void menu_scaffold_layout(MenuScaffold* sc, int win_w, int win_h)
{
    int margin = 24;
    int gap = 20;
    int left_w;
    int cur_y;
    int i;

    if (!sc) return;

    left_w = (win_w * 30) / 100;
    if (left_w < 320) left_w = 320;
    if (left_w > 420) left_w = 420;

    sc->left_panel = ui_rect_make(margin, margin, left_w, win_h - margin * 2);
    sc->right_panel = ui_rect_make(margin + left_w + gap, margin,
                                   win_w - (margin * 2 + left_w + gap),
                                   win_h - margin * 2);

    cur_y = sc->left_panel.y + 98;
    for (i = 0; i < sc->item_count; ++i) {
        UiRect r = ui_rect_make(sc->left_panel.x + 24, cur_y,
                                sc->left_panel.w - 48, sc->items[i].height);
        set_item_rect(&sc->items[i], r);
        cur_y += sc->items[i].height + sc->items[i].gap_after;
    }
}

void menu_scaffold_collapse_dropdowns(MenuScaffold* sc)
{
    int i;
    if (!sc) return;
    for (i = 0; i < sc->item_count; ++i) {
        if (sc->items[i].kind == WIDGET_DROPDOWN) {
            WidgetDropdown* d = (WidgetDropdown*)sc->items[i].ptr;
            d->expanded = 0;
            d->hover_idx = -1;
        }
    }
}

int menu_scaffold_handle(MenuScaffold* sc, const ExMessage* msg, int* out_id)
{
    int i;
    if (out_id) *out_id = 0;
    if (!sc || !msg) return 0;

    /* 1. Handle any currently expanded dropdown first for proper popup z-order */
    for (i = 0; i < sc->item_count; ++i) {
        if (sc->items[i].kind == WIDGET_DROPDOWN) {
            WidgetDropdown* d = (WidgetDropdown*)sc->items[i].ptr;
            if (d->expanded) {
                int rc = widget_dropdown_handle(d, msg);
                if (rc == 1) {
                    if (out_id) *out_id = sc->items[i].id;
                    return 1;
                }
                if (rc == 2) {
                    return 0;
                }
            }
        }
    }

    /* 2. Route to all left-pane widgets */
    for (i = 0; i < sc->item_count; ++i) {
        MenuScaffoldItem* it = &sc->items[i];
        switch (it->kind) {
        case WIDGET_BUTTON:
            if (widget_button_handle((WidgetButton*)it->ptr, msg)) {
                if (out_id) *out_id = it->id;
                return 1;
            }
            break;
        case WIDGET_SLIDER:
            if (widget_slider_handle((WidgetSlider*)it->ptr, msg)) {
                if (out_id) *out_id = it->id;
                return 1;
            }
            break;
        case WIDGET_CHECKBOX:
            if (widget_checkbox_handle((WidgetCheckbox*)it->ptr, msg)) {
                if (out_id) *out_id = it->id;
                return 1;
            }
            break;
        case WIDGET_DROPDOWN: {
            WidgetDropdown* d = (WidgetDropdown*)it->ptr;
            int rc = widget_dropdown_handle(d, msg);
            if (rc == 1) {
                if (out_id) *out_id = it->id;
                return 1;
            }
            if (rc == 2) {
                return 0;
            }
            break;
        }
        case WIDGET_TEXTVIEW:
            break;
        }
    }

    /* 3. Route to right custom pane */
    if (sc->right_event) {
        sc->right_event(&sc->right_panel, msg, sc->right_user);
    }

    return 0;
}

void menu_scaffold_draw(const MenuScaffold* sc)
{
    UiRect title_r;
    UiRect sub_r;
    int i;

    if (!sc) return;

    setbkcolor(UI_COL_BG);
    cleardevice();

    /* Left and right containers */
    ui_draw_panel_box(&sc->left_panel, UI_COL_PANEL, UI_COL_BORDER, 14);
    ui_draw_panel_box(&sc->right_panel, UI_COL_PANEL, UI_COL_BORDER, 14);

    /* Left header */
    title_r = ui_rect_make(sc->left_panel.x + 24, sc->left_panel.y + 16,
                           sc->left_panel.w - 48, 36);
    sub_r = ui_rect_make(sc->left_panel.x + 24, sc->left_panel.y + 52,
                         sc->left_panel.w - 48, 24);
    ui_draw_text_rect(&title_r, sc->title, UI_COL_ACCENT, 28, 1,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    ui_draw_text_rect(&sub_r, sc->subtitle, UI_COL_TEXT_MUTED, 15, 0,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    setlinecolor(UI_COL_BORDER);
    setlinestyle(PS_SOLID, 1);
    line(sc->left_panel.x + 22, sc->left_panel.y + 84,
         sc->left_panel.x + sc->left_panel.w - 22, sc->left_panel.y + 84);

    /* Right custom page */
    if (sc->right_draw) {
        sc->right_draw(&sc->right_panel, sc->right_user);
    }

    /* Left widgets */
    for (i = 0; i < sc->item_count; ++i) {
        const MenuScaffoldItem* it = &sc->items[i];
        switch (it->kind) {
        case WIDGET_BUTTON:   widget_button_draw((const WidgetButton*)it->ptr); break;
        case WIDGET_SLIDER:   widget_slider_draw((const WidgetSlider*)it->ptr); break;
        case WIDGET_CHECKBOX: widget_checkbox_draw((const WidgetCheckbox*)it->ptr); break;
        case WIDGET_TEXTVIEW: widget_textview_draw((const WidgetTextView*)it->ptr); break;
        case WIDGET_DROPDOWN: widget_dropdown_draw_base((const WidgetDropdown*)it->ptr); break;
        }
    }

    /* Draw expanded dropdown popups on top of all other widgets */
    for (i = 0; i < sc->item_count; ++i) {
        if (sc->items[i].kind == WIDGET_DROPDOWN) {
            widget_dropdown_draw_popup((const WidgetDropdown*)sc->items[i].ptr);
        }
    }
}
