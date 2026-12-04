#include "widget_glow.h"

#include <string.h>

static int g_widget_anim_enabled = 1;
static int g_glow_clip_active = 0;
static UiRect g_glow_clip_rect = { 0, 0, 0, 0 };

void widget_glow_set_clip(const UiRect* clip)
{
    if (!clip || clip->w <= 0 || clip->h <= 0) {
        g_glow_clip_active = 0;
        return;
    }
    g_glow_clip_rect = *clip;
    g_glow_clip_active = 1;
}

void widget_glow_clear_clip(void)
{
    g_glow_clip_active = 0;
}

void widget_anim_set_enabled(int enabled)
{
    g_widget_anim_enabled = enabled ? 1 : 0;
}

int widget_anim_get_enabled(void)
{
    return g_widget_anim_enabled;
}

void widget_hover_reset(WidgetHoverState* h)
{
    if (!h) return;
    h->hovered = 0;
    h->hover_x = 0;
    h->hover_y = 0;
    h->has_hover_pos = 0;
    h->start_t = 0.0f;
    h->change_ms = 0.0;
}

void widget_hover_set_pos(WidgetHoverState* h, int x, int y)
{
    if (!h) return;
    h->hover_x = x;
    h->hover_y = y;
    h->has_hover_pos = 1;
}

float widget_hover_eval(const WidgetHoverState* h, int enabled, double now)
{
    float target;
    double elapsed;
    float u;
    float inv;
    float ease;

    if (!h || !enabled || !g_widget_anim_enabled) return 0.0f;

    target = h->hovered ? 1.0f : 0.0f;
    if (h->change_ms <= 0.0) return target;

    elapsed = now - h->change_ms;
    if (elapsed <= 0.0) return h->start_t;
    if (elapsed >= (double)WIDGET_HOVER_ANIM_MS) return target;

    u = (float)(elapsed / (double)WIDGET_HOVER_ANIM_MS);
    inv = 1.0f - u;
    ease = 1.0f - inv * inv * inv;
    return h->start_t + (target - h->start_t) * ease;
}

void widget_hover_set(WidgetHoverState* h, int hovered)
{
    double now;
    hovered = hovered ? 1 : 0;
    if (!h || h->hovered == hovered) return;

    if (!g_widget_anim_enabled) {
        h->start_t = 0.0f;
        h->change_ms = 0.0;
        h->hovered = hovered;
        return;
    }

    now = ui_time_now_ms();
    h->start_t = widget_hover_eval(h, 1, now);
    h->change_ms = now;
    h->hovered = hovered;
}

COLORREF widget_color_lerp(COLORREF a, COLORREF b, float t)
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

void widget_glow_params_init(WidgetGlowParams* p, float glow_alpha)
{
    if (!p) return;
    memset(p, 0, sizeof(*p));
    p->glow_alpha = glow_alpha;
}

float widget_glow_calc_radius(int w, int h)
{
    float rad_w = (float)w * WIDGET_GLOW_RAD_W_SCALE;
    float rad_h = (float)h * WIDGET_GLOW_RAD_H_SCALE;
    float radius = (rad_w > rad_h) ? rad_w : rad_h;
    float min_r = ui_dp_f(WIDGET_GLOW_RAD_MIN);
    float max_r = ui_dp_f(WIDGET_GLOW_RAD_MAX);

    if (radius < min_r) radius = min_r;
    if (radius > max_r) radius = max_r;
    return radius;
}

static DWORD colorref_to_buf_rgb(COLORREF c)
{
    return ((DWORD)GetRValue(c) << 16) |
           ((DWORD)GetGValue(c) << 8) |
           (DWORD)GetBValue(c);
}

void widget_glow_fill_rect(const UiRect* r, COLORREF base_col,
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
    if (glow_alpha > 1.0f) glow_alpha = 1.0f;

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
    if (g_glow_clip_active) {
        if (x0 < g_glow_clip_rect.x) x0 = g_glow_clip_rect.x;
        if (y0 < g_glow_clip_rect.y) y0 = g_glow_clip_rect.y;
        if (x1 > g_glow_clip_rect.x + g_glow_clip_rect.w) {
            x1 = g_glow_clip_rect.x + g_glow_clip_rect.w;
        }
        if (y1 > g_glow_clip_rect.y + g_glow_clip_rect.h) {
            y1 = g_glow_clip_rect.y + g_glow_clip_rect.h;
        }
    }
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
        float radius = widget_glow_calc_radius(r->w, r->h);
        float r_sq = radius * radius;
        float inv_r_sq = 1.0f / r_sq;
        float dr = (float)(255 - br);
        float dg = (float)(255 - bg);
        float db = (float)(255 - bb);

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

void widget_glow_apply_rect(const UiRect* r, int glow_x, int glow_y,
                            const WidgetGlowParams* params)
{
    DWORD* buf;
    int buf_w;
    int buf_h;
    int ox0, oy0, ox1, oy1;
    int ix0, iy0, ix1, iy1;
    int corner_r;
    int cr_sq;
    float glow_alpha;
    float radius;
    float r_sq;
    float inv_r_sq;
    int match_count;
    DWORD px1 = 0;
    DWORD px2 = 0;
    int px, py;

    if (!r || !params || r->w <= 0 || r->h <= 0) return;
    glow_alpha = params->glow_alpha;
    if (glow_alpha <= 0.001f) return;
    if (glow_alpha > 1.0f) glow_alpha = 1.0f;

    buf = GetImageBuffer(GetWorkingImage());
    buf_w = getwidth();
    buf_h = getheight();
    if (!buf || buf_w <= 0 || buf_h <= 0) return;

    GdiFlush();

    ox0 = r->x;
    oy0 = r->y;
    ox1 = params->inclusive_end ? (r->x + r->w) : (r->x + r->w - 1);
    oy1 = params->inclusive_end ? (r->y + r->h) : (r->y + r->h - 1);

    ix0 = ox0;
    iy0 = oy0;
    ix1 = ox1;
    iy1 = oy1;
    if (ix0 < 0) ix0 = 0;
    if (iy0 < 0) iy0 = 0;
    if (ix1 > buf_w - 1) ix1 = buf_w - 1;
    if (iy1 > buf_h - 1) iy1 = buf_h - 1;
    if (g_glow_clip_active) {
        if (ix0 < g_glow_clip_rect.x) ix0 = g_glow_clip_rect.x;
        if (iy0 < g_glow_clip_rect.y) iy0 = g_glow_clip_rect.y;
        if (ix1 > g_glow_clip_rect.x + g_glow_clip_rect.w - 1) {
            ix1 = g_glow_clip_rect.x + g_glow_clip_rect.w - 1;
        }
        if (iy1 > g_glow_clip_rect.y + g_glow_clip_rect.h - 1) {
            iy1 = g_glow_clip_rect.y + g_glow_clip_rect.h - 1;
        }
    }
    if (ix0 > ix1 || iy0 > iy1) return;

    corner_r = params->corner_r;
    if (corner_r > r->w / 2) corner_r = r->w / 2;
    if (corner_r > r->h / 2) corner_r = r->h / 2;
    if (corner_r < 0) corner_r = 0;
    cr_sq = corner_r * corner_r;

    radius = (params->radius > 0.0f) ? params->radius : widget_glow_calc_radius(r->w, r->h);
    r_sq = radius * radius;
    inv_r_sq = 1.0f / r_sq;

    match_count = params->match_count;
    if (match_count < 0) match_count = 0;
    if (match_count > 2) match_count = 2;
    if (match_count >= 1) px1 = colorref_to_buf_rgb(params->match_cols[0]);
    if (match_count >= 2) px2 = colorref_to_buf_rgb(params->match_cols[1]);

    for (py = iy0; py <= iy1; ++py) {
        DWORD* row = buf + py * buf_w;
        float dy = (float)(py - glow_y);
        float dy_sq = dy * dy;

        if (dy_sq >= r_sq) continue;

        for (px = ix0; px <= ix1; ++px) {
            float dx = (float)(px - glow_x);
            float d_sq = dx * dx + dy_sq;
            DWORD p;
            DWORD rgb;
            float u;
            float a;
            int sr, sg, sb;
            int rr, gg, bl;

            if (d_sq >= r_sq) continue;

            if (corner_r > 0) {
                if (px < ox0 + corner_r && py < oy0 + corner_r) {
                    int cx = (ox0 + corner_r) - px;
                    int cy = (oy0 + corner_r) - py;
                    if (cx * cx + cy * cy > cr_sq) continue;
                } else if (px > ox1 - corner_r && py < oy0 + corner_r) {
                    int cx = px - (ox1 - corner_r);
                    int cy = (oy0 + corner_r) - py;
                    if (cx * cx + cy * cy > cr_sq) continue;
                } else if (px < ox0 + corner_r && py > oy1 - corner_r) {
                    int cx = (ox0 + corner_r) - px;
                    int cy = py - (oy1 - corner_r);
                    if (cx * cx + cy * cy > cr_sq) continue;
                } else if (px > ox1 - corner_r && py > oy1 - corner_r) {
                    int cx = px - (ox1 - corner_r);
                    int cy = py - (oy1 - corner_r);
                    if (cx * cx + cy * cy > cr_sq) continue;
                }
            }

            p = row[px];
            rgb = p & 0x00FFFFFFUL;
            if (match_count > 0 && rgb != px1 && (match_count < 2 || rgb != px2)) {
                continue;
            }

            u = 1.0f - d_sq * inv_r_sq;
            a = glow_alpha * (u * u);

            sr = (int)((rgb >> 16) & 0xFF);
            sg = (int)((rgb >> 8) & 0xFF);
            sb = (int)(rgb & 0xFF);
            rr = sr + (int)((float)(255 - sr) * a + 0.5f);
            gg = sg + (int)((float)(255 - sg) * a + 0.5f);
            bl = sb + (int)((float)(255 - sb) * a + 0.5f);
            if (rr > 255) rr = 255;
            if (gg > 255) gg = 255;
            if (bl > 255) bl = 255;

            row[px] = (p & 0xFF000000UL) |
                      ((DWORD)rr << 16) | ((DWORD)gg << 8) | (DWORD)bl;
        }
    }
}
