#ifndef DDZ_GUI_PAGE_CREDITS_H
#define DDZ_GUI_PAGE_CREDITS_H

#include "app_state.h"
#include "scaffold_menu.h"
#include "widgets/widget_textview.h"
#include "widgets/widget_button.h"

typedef enum {
    CREDITS_ACT_NONE = 0,
    CREDITS_ACT_BACK = 1
} CreditsAction;

typedef struct {
    MenuScaffold   sc;
    WidgetTextView tv_summary;
    WidgetButton   btn_back;
} PageCredits;

void          page_credits_init(PageCredits* pc, int win_w, int win_h);
void          page_credits_layout(PageCredits* pc, int win_w, int win_h);
CreditsAction page_credits_handle(PageCredits* pc, const ExMessage* msg);
void          page_credits_draw(const PageCredits* pc);

#endif /* DDZ_GUI_PAGE_CREDITS_H */
