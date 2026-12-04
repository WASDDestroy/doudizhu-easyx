#ifndef DDZ_WIDGETS_GLOW_H
#define DDZ_WIDGETS_GLOW_H

#include "ui_common.h"

#define WIDGET_HOVER_ANIM_MS       120
#define WIDGET_GLOW_ALPHA_DEFAULT  0.26f
#define WIDGET_GLOW_ALPHA_PRIMARY  0.24f
#define WIDGET_GLOW_ALPHA_PRESSED  0.12f
#define WIDGET_GLOW_RAD_W_SCALE    0.42f
#define WIDGET_GLOW_RAD_H_SCALE    1.80f
#define WIDGET_GLOW_RAD_MIN        72.0f
#define WIDGET_GLOW_RAD_MAX        150.0f

typedef struct {
    int   hovered;
    int   hover_x;
    int   hover_y;
    int   has_hover_pos;
    float  start_t;
    double change_ms;
} WidgetHoverState;

typedef struct {
    int      corner_r;
    int      inclusive_end;
    float    glow_alpha;
    float    radius;
    int      match_count;
    COLORREF match_cols[2];
} WidgetGlowParams;

void     widget_anim_set_enabled(int enabled);
int      widget_anim_get_enabled(void);

void     widget_hover_reset(WidgetHoverState* h);
void     widget_hover_set_pos(WidgetHoverState* h, int x, int y);
void     widget_hover_set(WidgetHoverState* h, int hovered);
float    widget_hover_eval(const WidgetHoverState* h, int enabled, double now);

COLORREF widget_color_lerp(COLORREF a, COLORREF b, float t);
void     widget_glow_params_init(WidgetGlowParams* p, float glow_alpha);
float    widget_glow_calc_radius(int w, int h);
void     widget_glow_fill_rect(const UiRect* r, COLORREF base_col,
                               int glow_x, int glow_y, float glow_alpha);
void     widget_glow_apply_rect(const UiRect* r, int glow_x, int glow_y,
                                const WidgetGlowParams* params);
void     widget_glow_set_clip(const UiRect* clip);
void     widget_glow_clear_clip(void);

#endif /* DDZ_WIDGETS_GLOW_H */
