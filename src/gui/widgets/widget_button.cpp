#include "widget_button.h"

#include <wchar.h>

#define BTN_HOVER_ANIM_MS 120

static int g_button_anim_enabled = 1;

void widget_button_set_anim_enabled(int enabled)
{
    g_button_anim_enabled = enabled ? 1 : 0;
}

int widget_button_get_anim_enabled(void)
{
    return g_button_anim_enabled;
}

static float button_eval_hover_t(const WidgetButton* b, DWORD now)
{
    float target;
    DWORD elapsed;
    float u;
    float inv;
    float ease;

    if (!b || !b->enabled || !b->visible) return 0.0f;

    target = b->hovered ? 1.0f : 0.0f;
    if (b->hover_change_tick == 0) return target;

    elapsed = now - b->hover_change_tick;
    if (elapsed >= BTN_HOVER_ANIM_MS) return target;

    u = (float)elapsed / (float)BTN_HOVER_ANIM_MS;
    inv = 1.0f - u;
    ease = 1.0f - inv * inv * inv;
    return b->hover_start_t + (target - b->hover_start_t) * ease;
}

static void button_set_hovered(WidgetButton* b, int new_hovered)
{
    DWORD now;
    new_hovered = new_hovered ? 1 : 0;
    if (!b || b->hovered == new_hovered) return;

    if (!g_button_anim_enabled) {
        b->hover_start_t = new_hovered ? 1.0f : 0.0f;
        b->hover_change_tick = 0;
        b->hovered = new_hovered;
        return;
    }

    now = GetTickCount();
    b->hover_start_t = button_eval_hover_t(b, now);
    b->hover_change_tick = (now != 0) ? now : 1;
    b->hovered = new_hovered;
}

static COLORREF button_lerp_color(COLORREF a, COLORREF b, float t)
{
    int ar, ag, ab;
    int br, bg, bb;
    int r, g, bl;

    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;

    ar = (int)GetRValue(a);
    ag = (int)GetGValue(a);
    ab = (int)GetBValue(a);
    br = (int)GetRValue(b);
    bg = (int)GetGValue(b);
    bb = (int)GetBValue(b);

    r = ar + (int)((float)(br - ar) * t + 0.5f);
    g = ag + (int)((float)(bg - ag) * t + 0.5f);
    bl = ab + (int)((float)(bb - ab) * t + 0.5f);
    return RGB(r, g, bl);
}

static void button_draw_surface(const UiRect* r, COLORREF base_col,
                                int glow_x, int glow_y, float glow_alpha)
{
    DWORD* buf;
    int buf_w;
    int buf_h;
    int x0, y0, x1, y1;
    int br, bg, bb;
    DWORD base_px;
    int x, y;

    if (!r || r->w <= 0 || r->h <= 0) return;

    buf = GetImageBuffer(GetWorkingImage());
    buf_w = getwidth();
    buf_h = getheight();

    if (!buf || buf_w <= 0 || buf_h <= 0) {
        setfillcolor(base_col);
        solidrectangle(r->x, r->y, r->x + r->w - 1, r->y + r->h - 1);
        return;
    }

    GdiFlush();

    x0 = r->x;
    y0 = r->y;
    x1 = r->x + r->w;
    y1 = r->y + r->h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > buf_w) x1 = buf_w;
    if (y1 > buf_h) y1 = buf_h;
    if (x0 >= x1 || y0 >= y1) return;

    br = (int)GetRValue(base_col);
    bg = (int)GetGValue(base_col);
    bb = (int)GetBValue(base_col);
    base_px = ((DWORD)br << 16) | ((DWORD)bg << 8) | (DWORD)bb;

    if (glow_alpha <= 0.001f) {
        for (y = y0; y < y1; ++y) {
            DWORD* row = buf + y * buf_w;
            for (x = x0; x < x1; ++x) {
                row[x] = base_px;
            }
        }
        return;
    }

    {
        float rad_w = (float)r->w * 0.42f;
        float rad_h = (float)r->h * 1.80f;
        float radius = (rad_w > rad_h) ? rad_w : rad_h;
        float r_sq;
        float inv_r_sq;
        float dr = (float)(255 - br);
        float dg = (float)(255 - bg);
        float db = (float)(255 - bb);

        if (radius < 72.0f) radius = 72.0f;
        if (radius > 150.0f) radius = 150.0f;
        r_sq = radius * radius;
        inv_r_sq = 1.0f / r_sq;

        for (y = y0; y < y1; ++y) {
            DWORD* row = buf + y * buf_w;
            float dy = (float)(y - glow_y);
            float dy_sq = dy * dy;

            if (dy_sq >= r_sq) {
                for (x = x0; x < x1; ++x) {
                    row[x] = base_px;
                }
                continue;
            }

            for (x = x0; x < x1; ++x) {
                float dx = (float)(x - glow_x);
                float d_sq = dx * dx + dy_sq;
                if (d_sq >= r_sq) {
                    row[x] = base_px;
                } else {
                    float u = 1.0f - d_sq * inv_r_sq;
                    float a = glow_alpha * (u * u);
                    int rr = br + (int)(dr * a + 0.5f);
                    int gg = bg + (int)(dg * a + 0.5f);
                    int bl = bb + (int)(db * a + 0.5f);
                    if (rr > 255) rr = 255;
                    if (gg > 255) gg = 255;
                    if (bl > 255) bl = 255;
                    row[x] = ((DWORD)rr << 16) | ((DWORD)gg << 8) | (DWORD)bl;
                }
            }
        }
    }
}

void widget_button_init(WidgetButton* b, UiRect rect, const wchar_t* label, int primary)
{
    if (!b) return;
    b->rect = rect;
    b->enabled = 1;
    b->visible = 1;
    b->hovered = 0;
    b->pressed = 0;
    b->primary = primary;
    b->hover_x = 0;
    b->hover_y = 0;
    b->has_hover_pos = 0;
    b->hover_start_t = 0.0f;
    b->hover_change_tick = 0;
    widget_button_set_label(b, label);
}

void widget_button_set_label(WidgetButton* b, const wchar_t* label)
{
    if (!b) return;
    if (label) {
        wcsncpy(b->label, label, 63);
        b->label[63] = L'\0';
    } else {
        b->label[0] = L'\0';
    }
}

int widget_button_handle(WidgetButton* b, const ExMessage* msg)
{
    int inside;
    if (!b || !msg || !b->visible || !b->enabled) {
        if (b) {
            b->hovered = 0;
            b->pressed = 0;
            b->has_hover_pos = 0;
            b->hover_start_t = 0.0f;
            b->hover_change_tick = 0;
        }
        return 0;
    }

    inside = ui_rect_contains(&b->rect, msg->x, msg->y);

    if (msg->message == WM_MOUSEMOVE) {
        if (inside) {
            b->hover_x = msg->x;
            b->hover_y = msg->y;
            b->has_hover_pos = 1;
        }
        button_set_hovered(b, inside);
        if (!inside && !msg->lbutton) b->pressed = 0;
    } else if (msg->message == WM_LBUTTONDOWN) {
        if (inside) {
            b->pressed = 1;
            b->hover_x = msg->x;
            b->hover_y = msg->y;
            b->has_hover_pos = 1;
            button_set_hovered(b, 1);
        }
    } else if (msg->message == WM_LBUTTONUP) {
        int was_pressed = b->pressed;
        b->pressed = 0;
        if (inside) {
            b->hover_x = msg->x;
            b->hover_y = msg->y;
            b->has_hover_pos = 1;
        }
        button_set_hovered(b, inside);
        if (was_pressed && inside) {
            return 1;
        }
    }
    return 0;
}

void widget_button_draw(const WidgetButton* b)
{
    COLORREF fill;
    COLORREF text_col;
    UiRect draw_r;
    float glow_alpha;
    int font_h;

    if (!b || !b->visible) return;

    if (!g_button_anim_enabled) {
        draw_r = b->rect;
        glow_alpha = 0.0f;
        font_h = (b->rect.h >= 44) ? 20 : 17;

        if (!b->enabled) {
            fill = UI_COL_BTN_DISABLED;
            text_col = RGB(112, 122, 138);
        } else if (b->primary) {
            if (b->pressed) fill = UI_COL_PRIMARY_PRESS;
            else if (b->hovered) fill = UI_COL_PRIMARY_HOVER;
            else fill = UI_COL_PRIMARY_BTN;
            text_col = UI_COL_TEXT;
        } else {
            if (b->pressed) fill = UI_COL_BTN_PRESS;
            else if (b->hovered) fill = UI_COL_BTN_HOVER;
            else fill = UI_COL_BTN;
            text_col = UI_COL_TEXT;
        }

        button_draw_surface(&draw_r, fill, 0, 0, glow_alpha);
        ui_draw_text_rect(&draw_r, b->label, text_col, font_h, 1,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }

    {
        float hover_t;
        float scale_t;
        float max_gx, max_gy;
        int gx, gy;

        hover_t = button_eval_hover_t(b, GetTickCount());
        scale_t = (b->enabled && b->pressed) ? (hover_t * 0.35f) : hover_t;

        max_gx = (float)b->rect.w * 0.020f;
        if (max_gx < 3.0f) max_gx = 3.0f;
        if (max_gx > 6.0f) max_gx = 6.0f;

        max_gy = (float)b->rect.h * 0.060f;
        if (max_gy < 2.0f) max_gy = 2.0f;
        if (max_gy > 3.0f) max_gy = 3.0f;

        gx = (int)(max_gx * scale_t + 0.5f);
        gy = (int)(max_gy * scale_t + 0.5f);
        draw_r = ui_rect_make(b->rect.x - gx, b->rect.y - gy,
                              b->rect.w + gx * 2, b->rect.h + gy * 2);

        if (!b->enabled) {
            fill = UI_COL_BTN_DISABLED;
            text_col = RGB(112, 122, 138);
        } else if (b->primary) {
            fill = b->pressed ? UI_COL_PRIMARY_PRESS
                              : button_lerp_color(UI_COL_PRIMARY_BTN, UI_COL_PRIMARY_HOVER, hover_t);
            text_col = UI_COL_TEXT;
        } else {
            fill = b->pressed ? UI_COL_BTN_PRESS
                              : button_lerp_color(UI_COL_BTN, UI_COL_BTN_HOVER, hover_t);
            text_col = UI_COL_TEXT;
        }

        if (b->enabled && b->has_hover_pos && hover_t > 0.001f) {
            float peak = b->pressed ? 0.12f : (b->primary ? 0.24f : 0.26f);
            glow_alpha = peak * hover_t;
        } else {
            glow_alpha = 0.0f;
        }

        button_draw_surface(&draw_r, fill, b->hover_x, b->hover_y, glow_alpha);

        font_h = ((b->rect.h >= 44) ? 20 : 17) + ((scale_t > 0.5f) ? 1 : 0);
        ui_draw_text_rect(&draw_r, b->label, text_col, font_h, 1,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}
