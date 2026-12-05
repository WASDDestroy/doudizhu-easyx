#include "scaffold_menu.h"
#include "widgets/widget_pack_list.h"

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
    case WIDGET_TEXTVIEW:  ((WidgetTextView*)it->ptr)->rect = r; break;
    case WIDGET_DROPDOWN:  ((WidgetDropdown*)it->ptr)->rect = r; break;
    case WIDGET_PACK_LIST: widget_pack_list_layout((WidgetPackList*)it->ptr, r); break;
    }
}

static UiRect get_item_rect(const MenuScaffoldItem* it)
{
    switch (it->kind) {
    case WIDGET_BUTTON:    return ((const WidgetButton*)it->ptr)->rect;
    case WIDGET_SLIDER:    return ((const WidgetSlider*)it->ptr)->rect;
    case WIDGET_CHECKBOX:  return ((const WidgetCheckbox*)it->ptr)->rect;
    case WIDGET_TEXTVIEW:  return ((const WidgetTextView*)it->ptr)->rect;
    case WIDGET_DROPDOWN:  return ((const WidgetDropdown*)it->ptr)->rect;
    case WIDGET_PACK_LIST: return ((const WidgetPackList*)it->ptr)->rect;
    default:               return ui_rect_make(0, 0, 0, 0);
    }
}

static int rects_intersect(const UiRect* a, const UiRect* b)
{
    if (!a || !b) return 0;
    if (a->x + a->w <= b->x || b->x + b->w <= a->x) return 0;
    if (a->y + a->h <= b->y || b->y + b->h <= a->y) return 0;
    return 1;
}

static void menu_scaffold_update_item_rects(MenuScaffold* sc)
{
    int pad_x = ui_dp(24);
    int top_pad = ui_dp(6);
    int sb_reserve = (sc->max_scroll_y > 0) ? ui_dp(12) : 0;
    int item_w;
    int cur_y;
    int i;

    if (!sc) return;
    if (sc->scroll_y < 0) sc->scroll_y = 0;
    if (sc->scroll_y > sc->max_scroll_y) sc->scroll_y = sc->max_scroll_y;

    item_w = sc->left_panel.w - pad_x * 2 - sb_reserve;
    if (item_w < ui_dp(80)) item_w = ui_dp(80);
    cur_y = sc->left_clip_rect.y + top_pad - sc->scroll_y;

    for (i = 0; i < sc->item_count; ++i) {
        int ih = ui_dp(sc->items[i].height);
        int ig = ui_dp(sc->items[i].gap_after);
        UiRect r = ui_rect_make(sc->left_panel.x + pad_x, cur_y, item_w, ih);
        set_item_rect(&sc->items[i], r);
        cur_y += ih + ig;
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
    int margin = ui_dp(24);
    int gap = ui_dp(20);
    int min_lw = ui_dp(300);
    int max_lw = ui_dp(420);
    int cap_lw = (win_w * 42) / 100;
    int left_w;
    int clip_y;
    int clip_bottom;
    int content_h;
    int top_pad = ui_dp(6);
    int bot_pad = ui_dp(6);
    int i;

    if (!sc) return;

    left_w = (win_w * 30) / 100;
    if (left_w < min_lw) left_w = min_lw;
    if (left_w > max_lw) left_w = max_lw;
    if (cap_lw > 0 && left_w > cap_lw) left_w = cap_lw;

    sc->left_panel = ui_rect_make(margin, margin, left_w, win_h - margin * 2);
    sc->right_panel = ui_rect_make(margin + left_w + gap, margin,
                                   win_w - (margin * 2 + left_w + gap),
                                   win_h - margin * 2);

    clip_y = sc->left_panel.y + ui_dp(92);
    clip_bottom = sc->left_panel.y + sc->left_panel.h - ui_dp(14);
    if (clip_bottom < clip_y + ui_dp(40)) clip_bottom = clip_y + ui_dp(40);
    sc->left_clip_rect = ui_rect_make(sc->left_panel.x + ui_dp(4), clip_y,
                                      sc->left_panel.w - ui_dp(8), clip_bottom - clip_y);

    content_h = top_pad + bot_pad;
    for (i = 0; i < sc->item_count; ++i) {
        content_h += ui_dp(sc->items[i].height) + ui_dp(sc->items[i].gap_after);
    }
    sc->max_scroll_y = content_h - sc->left_clip_rect.h;
    if (sc->max_scroll_y < 0) sc->max_scroll_y = 0;
    if (sc->scroll_y > sc->max_scroll_y) sc->scroll_y = sc->max_scroll_y;
    if (sc->scroll_y < 0) sc->scroll_y = 0;

    menu_scaffold_update_item_rects(sc);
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

    /* 1b. Handle wheel scroll on left panel when scrollable */
    if (sc->max_scroll_y > 0 && msg->message == WM_MOUSEWHEEL &&
        ui_rect_contains(&sc->left_panel, msg->x, msg->y)) {
        int step = ui_dp(36);
        if (step < 16) step = 16;
        if (msg->wheel > 0) sc->scroll_y -= step;
        else if (msg->wheel < 0) sc->scroll_y += step;
        if (sc->scroll_y < 0) sc->scroll_y = 0;
        if (sc->scroll_y > sc->max_scroll_y) sc->scroll_y = sc->max_scroll_y;
        menu_scaffold_update_item_rects(sc);
        return 0;
    }

    /* 2. Route to all left-pane widgets */
    {
        int is_mouse = (msg->message >= WM_MOUSEFIRST && msg->message <= WM_MOUSELAST) ? 1 : 0;
        int in_clip = is_mouse ? ui_rect_contains(&sc->left_clip_rect, msg->x, msg->y) : 1;
        ExMessage off_msg = *msg;
        if (is_mouse) {
            off_msg.x = -10000;
            off_msg.y = -10000;
        }

        for (i = 0; i < sc->item_count; ++i) {
            MenuScaffoldItem* it = &sc->items[i];
            UiRect ir = get_item_rect(it);
            int visible = rects_intersect(&ir, &sc->left_clip_rect);
            int slider_dragging = (it->kind == WIDGET_SLIDER && ((WidgetSlider*)it->ptr)->dragging);
            const ExMessage* fwd = msg;

            if (is_mouse && !slider_dragging) {
                if (!visible || !in_clip) {
                    if (msg->message == WM_MOUSEMOVE || msg->message == WM_LBUTTONUP) {
                        fwd = &off_msg;
                    } else {
                        continue;
                    }
                }
            }

            switch (it->kind) {
            case WIDGET_BUTTON:
                if (widget_button_handle((WidgetButton*)it->ptr, fwd)) {
                    if (out_id) *out_id = it->id;
                    return 1;
                }
                break;
            case WIDGET_SLIDER:
                if (widget_slider_handle((WidgetSlider*)it->ptr, fwd)) {
                    if (out_id) *out_id = it->id;
                    return 1;
                }
                break;
            case WIDGET_CHECKBOX:
                if (widget_checkbox_handle((WidgetCheckbox*)it->ptr, fwd)) {
                    if (out_id) *out_id = it->id;
                    return 1;
                }
                break;
            case WIDGET_DROPDOWN: {
                WidgetDropdown* d = (WidgetDropdown*)it->ptr;
                int rc = widget_dropdown_handle(d, fwd);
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
            case WIDGET_PACK_LIST:
                break;
            }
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
    {
        int pad24 = ui_dp(24);
        int pad22 = ui_dp(22);
        int div_y = sc->left_panel.y + ui_dp(84);
        title_r = ui_rect_make(sc->left_panel.x + pad24, sc->left_panel.y + ui_dp(16),
                               sc->left_panel.w - pad24 * 2, ui_dp(36));
        sub_r = ui_rect_make(sc->left_panel.x + pad24, sc->left_panel.y + ui_dp(52),
                             sc->left_panel.w - pad24 * 2, ui_dp(24));
        ui_draw_text_rect(&title_r, sc->title, UI_COL_ACCENT, 28, 1,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        ui_draw_text_rect(&sub_r, sc->subtitle, UI_COL_TEXT_MUTED, 15, 0,
                          DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        setlinecolor(UI_COL_BORDER);
        setlinestyle(PS_SOLID, ui_dp_min1(1));
        line(sc->left_panel.x + pad22, div_y,
             sc->left_panel.x + sc->left_panel.w - pad22, div_y);
    }

    /* Right custom page */
    if (sc->right_draw) {
        sc->right_draw(&sc->right_panel, sc->right_user);
    }

    /* Left widgets (clipped to scrollable area) */
    {
        HDC hdc = GetImageHDC(GetWorkingImage());
        HRGN hrgn = NULL;
        if (hdc && sc->left_clip_rect.w > 0 && sc->left_clip_rect.h > 0) {
            hrgn = CreateRectRgn(sc->left_clip_rect.x,
                                 sc->left_clip_rect.y,
                                 sc->left_clip_rect.x + sc->left_clip_rect.w,
                                 sc->left_clip_rect.y + sc->left_clip_rect.h);
            if (hrgn) {
                SelectClipRgn(hdc, hrgn);
            }
        }
        widget_glow_set_clip(&sc->left_clip_rect);

        for (i = 0; i < sc->item_count; ++i) {
            const MenuScaffoldItem* it = &sc->items[i];
            UiRect ir = get_item_rect(it);
            if (!rects_intersect(&ir, &sc->left_clip_rect)) {
                continue;
            }
            switch (it->kind) {
            case WIDGET_BUTTON:   widget_button_draw((const WidgetButton*)it->ptr); break;
            case WIDGET_SLIDER:   widget_slider_draw((const WidgetSlider*)it->ptr); break;
            case WIDGET_CHECKBOX: widget_checkbox_draw((const WidgetCheckbox*)it->ptr); break;
            case WIDGET_TEXTVIEW:  widget_textview_draw((const WidgetTextView*)it->ptr); break;
            case WIDGET_DROPDOWN:  widget_dropdown_draw_base((const WidgetDropdown*)it->ptr); break;
            case WIDGET_PACK_LIST: widget_pack_list_draw((const WidgetPackList*)it->ptr); break;
            }
        }

        widget_glow_clear_clip();
        if (hdc && hrgn) {
            SelectClipRgn(hdc, NULL);
            DeleteObject(hrgn);
        }
    }

    /* Left-pane scrollbar when content overflows */
    if (sc->max_scroll_y > 0 && sc->left_clip_rect.h > ui_dp(20)) {
        int sb_w = ui_dp_min1(6);
        int sb_x = sc->left_panel.x + sc->left_panel.w - ui_dp(14);
        int sb_y = sc->left_clip_rect.y + ui_dp(4);
        int sb_h = sc->left_clip_rect.h - ui_dp(8);
        int total_h = sc->left_clip_rect.h + sc->max_scroll_y;
        int thumb_h = (sb_h * sc->left_clip_rect.h) / ((total_h > 0) ? total_h : 1);
        int min_th = ui_dp(24);
        int thumb_y;
        int r3 = ui_dp_min1(3);

        if (thumb_h < min_th) thumb_h = min_th;
        if (thumb_h > sb_h) thumb_h = sb_h;
        thumb_y = sb_y + ((sc->max_scroll_y > 0)
                          ? ((sb_h - thumb_h) * sc->scroll_y) / sc->max_scroll_y
                          : 0);

        setfillcolor(RGB(22, 30, 44));
        solidroundrect(sb_x, sb_y, sb_x + sb_w, sb_y + sb_h, r3, r3);
        setfillcolor(UI_COL_BORDER);
        solidroundrect(sb_x, thumb_y, sb_x + sb_w, thumb_y + thumb_h, r3, r3);
    }

    /* Draw expanded dropdown popups on top of all other widgets */
    for (i = 0; i < sc->item_count; ++i) {
        if (sc->items[i].kind == WIDGET_DROPDOWN) {
            widget_dropdown_draw_popup((const WidgetDropdown*)sc->items[i].ptr);
        }
    }
}
