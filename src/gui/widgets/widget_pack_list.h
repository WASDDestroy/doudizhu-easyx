#ifndef DDZ_WIDGETS_PACK_LIST_H
#define DDZ_WIDGETS_PACK_LIST_H

#include "widget_button.h"
#include "widget_glow.h"
#include "widget_types.h"

#define WIDGET_PACK_LIST_MAX 16

typedef enum {
    WIDGET_PACK_ACT_NONE   = 0,
    WIDGET_PACK_ACT_ADD    = 1,
    WIDGET_PACK_ACT_REMOVE = 2,
    WIDGET_PACK_ACT_MOVE   = 3,
    WIDGET_PACK_ACT_CLEAR  = 4
} WidgetPackAction;

typedef struct {
    wchar_t name[96];
    wchar_t path[512];
    wchar_t meta[64];
    int     valid;
} WidgetPackItem;

typedef struct {
    UiRect           rect;
    UiRect           list_rect;
    WidgetPackItem   items[WIDGET_PACK_LIST_MAX];
    int              count;
    int              selected;
    int              hovered;
    int              hover_sub; /* 0=row, 1=up, 2=down, 3=del */
    int              scroll_y;
    int              max_scroll_y;
    int              enabled;
    int              dragging;
    int              drag_src;
    int              drag_dst;
    int              drag_start_y;
    int              drag_cur_y;
    int              drag_moved;
    WidgetButton     btn_add;
    WidgetButton     btn_up;
    WidgetButton     btn_down;
    WidgetButton     btn_remove;
    WidgetButton     btn_clear;
    WidgetHoverState row_hover[WIDGET_PACK_LIST_MAX];
    wchar_t          status_msg[128];
    int              status_is_err;
} WidgetPackList;

void widget_pack_list_init(WidgetPackList* pl, UiRect rect);
void widget_pack_list_layout(WidgetPackList* pl, UiRect rect);
void widget_pack_list_set_items(WidgetPackList* pl, const WidgetPackItem* items, int count);
void widget_pack_list_set_status(WidgetPackList* pl, const wchar_t* msg, int is_err);
void widget_pack_list_set_enabled(WidgetPackList* pl, int enabled);

/* Handles input for toolbar, row selection/drag-reorder, inline up/down/delete,
   and wheel scroll. When action != WIDGET_PACK_ACT_NONE:
   - REMOVE: *out_idx_a = removed index
   - MOVE:   *out_idx_a = source index, *out_idx_b = destination index */
WidgetPackAction widget_pack_list_handle(WidgetPackList* pl,
                                         const ExMessage* msg,
                                         int* out_idx_a,
                                         int* out_idx_b);

void widget_pack_list_draw(const WidgetPackList* pl);

#endif /* DDZ_WIDGETS_PACK_LIST_H */
