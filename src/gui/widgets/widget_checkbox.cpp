#include "widget_checkbox.h"

#include <wchar.h>

#define CHECKBOX_HOVER_ANIM_MS 120

static float checkbox_eval_hover_t(const WidgetCheckbox* c, DWORD now)
{
    float target;
    DWORD elapsed;
    float u;
    float inv;
    float ease;

    if (!c || !c->enabled) return 0.0f;

    target = c->hovered ? 1.0f : 0.0f;
    if (c->hover_change_tick == 0) return target;

    elapsed = now - c->hover_change_tick;
    if (elapsed >= CHECKBOX_HOVER_ANIM_MS) return target;

    u = (float)elapsed / (float)CHECKBOX_HOVER_ANIM_MS;
    inv = 1.0f - u;
    ease = 1.0f - inv * inv * inv;
    return c->hover_start_t + (target - c->hover_start_t) * ease;
}

static void checkbox_set_hovered(WidgetCheckbox* c, int new_hovered)
{
    DWORD now;
    new_hovered = new_hovered ? 1 : 0;
    if (!c || c->hovered == new_hovered) return;

    now = GetTickCount();
    c->hover_start_t = checkbox_eval_hover_t(c, now);
    c->hover_change_tick = (now != 0) ? now : 1;
    c->hovered = new_hovered;
}

static void checkbox_apply_radial_brightness(const UiRect* r, int corner_r,
                                             int glow_x, int glow_y, float max_boost)
{
    DWORD* buf;
    int buf_w;
    int buf_h;
    int ix0, iy0, ix1, iy1;
    float rad_w, rad_h, radius;
    float r_sq, inv_r_sq;
    int cr_sq;
    int px, py;

    if (!r || r->w <= 0 || r->h <= 0 || max_boost <= 0.1f) return;

    buf = GetImageBuffer(GetWorkingImage());
    buf_w = getwidth();
    buf_h = getheight();
    if (!buf || buf_w <= 0 || buf_h <= 0) return;

    GdiFlush();

    ix0 = r->x;
    iy0 = r->y;
    ix1 = r->x + r->w - 1;
    iy1 = r->y + r->h - 1;
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 > buf_w - 1) ix1 = buf_w - 1;
    if (iy1 > buf_h - 1) iy1 = buf_h - 1;
    if (ix0 > ix1 || iy0 > iy1) return;

    if (corner_r > r->w / 2) corner_r = r->w / 2;
    if (corner_r > r->h / 2) corner_r = r->h / 2;
    if (corner_r < 0) corner_r = 0;
    cr_sq = corner_r * corner_r;

    rad_w = (float)r->w * 0.40f;
    rad_h = (float)r->h * 2.40f;
    radius = (rad_w > rad_h) ? rad_w : rad_h;
    if (radius < 72.0f) radius = 72.0f;
    if (radius > 144.0f) radius = 144.0f;
    r_sq = radius * radius;
    inv_r_sq = 1.0f / r_sq;

    for (py = iy0; py <= iy1; ++py) {
        DWORD* row = buf + py * buf_w;
        float dy = (float)(py - glow_y);
        float dy_sq = dy * dy;

        if (dy_sq >= r_sq) continue;

        for (px = ix0; px <= ix1; ++px) {
            float dx = (float)(px - glow_x);
            float d_sq = dx * dx + dy_sq;
            DWORD p;
            float u;
            int delta;
            int rr, gg, bl;

            if (d_sq >= r_sq) continue;

            if (corner_r > 0) {
                if (px < ix0 + corner_r && py < iy0 + corner_r) {
                    int cx = (ix0 + corner_r) - px;
                    int cy = (iy0 + corner_r) - py;
                    if (cx * cx + cy * cy > cr_sq) continue;
                } else if (px > ix1 - corner_r && py < iy0 + corner_r) {
                    int cx = px - (ix1 - corner_r);
                    int cy = (iy0 + corner_r) - py;
                    if (cx * cx + cy * cy > cr_sq) continue;
                } else if (px < ix0 + corner_r && py > iy1 - corner_r) {
                    int cx = (ix0 + corner_r) - px;
                    int cy = py - (iy1 - corner_r);
                    if (cx * cx + cy * cy > cr_sq) continue;
                } else if (px > ix1 - corner_r && py > iy1 - corner_r) {
                    int cx = px - (ix1 - corner_r);
                    int cy = py - (iy1 - corner_r);
                    if (cx * cx + cy * cy > cr_sq) continue;
                }
            }

            u = 1.0f - d_sq * inv_r_sq;
            delta = (int)(max_boost * (u * u) + 0.5f);
            if (delta <= 0) continue;

            p = row[px];
            rr = (int)((p >> 16) & 0xFF) + delta;
            gg = (int)((p >> 8) & 0xFF) + delta;
            bl = (int)(p & 0xFF) + delta;
            if (rr > 255) rr = 255;
            if (gg > 255) gg = 255;
            if (bl > 255) bl = 255;

            row[px] = (p & 0xFF000000UL) |
                      ((DWORD)rr << 16) | ((DWORD)gg << 8) | (DWORD)bl;
        }
    }
}

void widget_checkbox_init(WidgetCheckbox* c, UiRect rect, const wchar_t* label, int checked)
{
    if (!c) return;
    c->rect = rect;
    if (label) {
        wcsncpy(c->label, label, 63);
        c->label[63] = L'\0';
    } else {
        c->label[0] = L'\0';
    }
    c->checked = checked ? 1 : 0;
    c->hovered = 0;
    c->enabled = 1;
    c->hover_x = 0;
    c->hover_y = 0;
    c->has_hover_pos = 0;
    c->hover_start_t = 0.0f;
    c->hover_change_tick = 0;
}

int widget_checkbox_handle(WidgetCheckbox* c, const ExMessage* msg)
{
    int inside;
    if (!c || !msg || !c->enabled) {
        if (c) {
            c->hovered = 0;
            c->has_hover_pos = 0;
            c->hover_start_t = 0.0f;
            c->hover_change_tick = 0;
        }
        return 0;
    }

    inside = ui_rect_contains(&c->rect, msg->x, msg->y);
    if (msg->message == WM_MOUSEMOVE) {
        if (inside) {
            c->hover_x = msg->x;
            c->hover_y = msg->y;
            c->has_hover_pos = 1;
        }
        checkbox_set_hovered(c, inside);
    } else if (msg->message == WM_LBUTTONDOWN) {
        if (inside) {
            c->hover_x = msg->x;
            c->hover_y = msg->y;
            c->has_hover_pos = 1;
            checkbox_set_hovered(c, 1);
            c->checked = !c->checked;
            return 1;
        }
    }
    return 0;
}

void widget_checkbox_draw(const WidgetCheckbox* c)
{
    int box_sz = 22;
    int bx, by;
    UiRect box_r, text_r;
    COLORREF fill, border;
    float glow_t;

    if (!c) return;

    bx = c->rect.x + 4;
    by = c->rect.y + (c->rect.h - box_sz) / 2;
    box_r = ui_rect_make(bx, by, box_sz, box_sz);

    if (c->checked) {
        fill = UI_COL_PRIMARY_BTN;
        border = RGB(76, 188, 144);
    } else {
        fill = RGB(40, 50, 68);
        border = UI_COL_BORDER;
    }
    ui_draw_panel_box(&box_r, fill, border, 5);

    glow_t = checkbox_eval_hover_t(c, GetTickCount());
    if (c->enabled && c->has_hover_pos && glow_t > 0.001f) {
        checkbox_apply_radial_brightness(&c->rect, 6,
                                         c->hover_x, c->hover_y,
                                         glow_t * 42.0f);
    }

    if (c->checked) {
        setlinecolor(UI_COL_TEXT);
        setlinestyle(PS_SOLID, 3);
        line(bx + 5, by + 11, bx + 9, by + 16);
        line(bx + 9, by + 16, bx + 17, by + 6);
    }

    text_r = ui_rect_make(bx + box_sz + 12, c->rect.y,
                          c->rect.w - (box_sz + 16), c->rect.h);
    ui_draw_text_rect(&text_r, c->label,
                      c->enabled ? UI_COL_TEXT : UI_COL_TEXT_MUTED,
                      18, 0, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
}
