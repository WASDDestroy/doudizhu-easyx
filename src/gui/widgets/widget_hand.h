#ifndef DDZ_WIDGETS_HAND_H
#define DDZ_WIDGETS_HAND_H

#include "widget_types.h"
#include "ddz_protocol.h"

typedef struct {
    UiRect area;
    int    cards[DDZ_MAX_HAND];
    int    count;
    int    selected[DDZ_MAX_HAND];
    int    sort_mode; /* 0: 点数降序, 1: 牌型分组 */
    int    is_bomb_selected;
    int    is_rocket_selected;
    float  lift[DDZ_MAX_HAND]; /* 当前上移像素(动画状态), 0 = 平放在手牌区 */
    DWORD  anim_tick;          /* 上一帧动画时间戳(毫秒) */
    int    anim_enabled;       /* 1: 启用牌堆/悬停动画并禁用选中压暗, 0: 立即到位并保留压暗 */
    int    hover_idx;                     /* 当前悬停牌下标, -1 表示无 */
    int    has_mouse_pos;                 /* 是否已记录过鼠标位置 */
    int    last_mouse_x;                  /* 最近一次鼠标 X */
    int    last_mouse_y;                  /* 最近一次鼠标 Y */
    float  hover_alpha[DDZ_MAX_HAND];     /* 悬停高光渐显/渐隐强度 [0, 1] */
    int    hover_x[DDZ_MAX_HAND];         /* 每张牌最近一次悬停高光中心 X */
    int    hover_y[DDZ_MAX_HAND];         /* 每张牌最近一次悬停高光中心 Y */
    int    dragging;                      /* 左键是否处于按下滑动选牌状态 */
    int    drag_toggled[DDZ_MAX_HAND];    /* 本次滑动中已翻转过的牌标记 */
    int    drag_prev_x;                   /* 上一次鼠标采样 X */
    int    drag_prev_y;                   /* 上一次鼠标采样 Y */
} WidgetHand;

void widget_hand_init(WidgetHand* h, UiRect area);
void widget_hand_set_area(WidgetHand* h, UiRect area);
void widget_hand_set_anim_enabled(WidgetHand* h, int enabled);
void widget_hand_set_cards(WidgetHand* h, const int* cards, int count);
void widget_hand_toggle_sort(WidgetHand* h);
void widget_hand_clear_selection(WidgetHand* h);
void widget_hand_select_cards(WidgetHand* h, const int* cards, int count);
int  widget_hand_get_selected(const WidgetHand* h, int* out, int cap);
int  widget_hand_get_card_rect(const WidgetHand* h, int card_id, UiRect* out_rect);
int  widget_hand_get_slot_rect(const WidgetHand* h, int index, UiRect* out_rect);
int  widget_hand_handle(WidgetHand* h, const ExMessage* msg);
void widget_hand_tick(WidgetHand* h); /* 每帧推进选中抬牌与悬停浮起/高光动画 */
void widget_hand_draw_prefix(const WidgetHand* h, int visible_count);
void widget_hand_draw(const WidgetHand* h);

#endif /* DDZ_WIDGETS_HAND_H */
