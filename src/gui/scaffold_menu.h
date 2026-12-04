#ifndef DDZ_GUI_SCAFFOLD_MENU_H
#define DDZ_GUI_SCAFFOLD_MENU_H

#include "ui_common.h"
#include "widgets/widget_types.h"
#include "widgets/widget_button.h"
#include "widgets/widget_slider.h"
#include "widgets/widget_checkbox.h"
#include "widgets/widget_textview.h"
#include "widgets/widget_dropdown.h"

#define MENU_SCAFFOLD_MAX_ITEMS 24

typedef void (*MenuRightDrawFn)(const UiRect* right_rect, void* user);
typedef void (*MenuRightEventFn)(const UiRect* right_rect, const ExMessage* msg, void* user);

typedef struct {
    WidgetKind kind;
    void*      ptr;
    int        id;
    int        height;    /* DP */
    int        gap_after; /* DP */
} MenuScaffoldItem;

typedef struct {
    wchar_t          title[64];
    wchar_t          subtitle[96];
    UiRect           left_panel;
    UiRect           left_clip_rect;
    UiRect           right_panel;
    int              scroll_y;
    int              max_scroll_y;
    MenuScaffoldItem items[MENU_SCAFFOLD_MAX_ITEMS];
    int              item_count;
    MenuRightDrawFn  right_draw;
    MenuRightEventFn right_event;
    void*            right_user;
} MenuScaffold;

void menu_scaffold_init(MenuScaffold* sc, const wchar_t* title, const wchar_t* subtitle);
void menu_scaffold_set_right(MenuScaffold* sc, MenuRightDrawFn draw_fn,
                             MenuRightEventFn event_fn, void* user);

int  menu_scaffold_add_button(MenuScaffold* sc, int id, WidgetButton* b, int height, int gap);
int  menu_scaffold_add_slider(MenuScaffold* sc, int id, WidgetSlider* s, int height, int gap);
int  menu_scaffold_add_checkbox(MenuScaffold* sc, int id, WidgetCheckbox* c, int height, int gap);
int  menu_scaffold_add_textview(MenuScaffold* sc, int id, WidgetTextView* tv, int height, int gap);
int  menu_scaffold_add_dropdown(MenuScaffold* sc, int id, WidgetDropdown* d, int height, int gap);
int  menu_scaffold_remove_item(MenuScaffold* sc, int id);

void menu_scaffold_layout(MenuScaffold* sc, int win_w, int win_h);
void menu_scaffold_collapse_dropdowns(MenuScaffold* sc);

/* Returns 1 if an item triggered an action and writes item id to *out_id */
int  menu_scaffold_handle(MenuScaffold* sc, const ExMessage* msg, int* out_id);
void menu_scaffold_draw(const MenuScaffold* sc);

#endif /* DDZ_GUI_SCAFFOLD_MENU_H */
