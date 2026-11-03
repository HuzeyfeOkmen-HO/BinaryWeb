#ifndef BWC_RENDER_SDL_UI_H
#define BWC_RENDER_SDL_UI_H
#include <stdbool.h>
#include <stddef.h>
#include "bwc/browser/tabs.h"
typedef enum { BWC_UI_NONE, BWC_UI_NAVIGATE, BWC_UI_RELOAD, BWC_UI_NEW_TAB, BWC_UI_CLOSE_TAB, BWC_UI_SWITCH_TAB } BwcUiActionKind;
typedef struct { BwcUiActionKind kind; char text[4096]; size_t tab_index; } BwcUiAction;
typedef struct { void *window; void *renderer; char address[4096]; char page_title[256]; char *page_text; bool address_focus; bool running; int width,height; } BwcUi;
bool bwc_ui_init(BwcUi *ui,const char *title);
BwcUiAction bwc_ui_step(BwcUi *ui,BwcTabs *tabs,bool *running);
void bwc_ui_set_page(BwcUi *ui,const char *title,const char *text);
void bwc_ui_destroy(BwcUi *ui);
#endif
