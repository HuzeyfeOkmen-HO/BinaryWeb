#ifndef BWC_BROWSER_TABS_H
#define BWC_BROWSER_TABS_H
#include <stdbool.h>
#include <stddef.h>
#define BWC_MAX_TABS 16
#define BWC_TITLE_MAX 128
typedef struct { char url[4096]; char title[BWC_TITLE_MAX]; char *text; size_t text_len; bool loading; bool failed; } BwcTab;
typedef struct { BwcTab tabs[BWC_MAX_TABS]; size_t count; size_t active; } BwcTabs;
void bwc_tabs_init(BwcTabs *tabs);
bool bwc_tabs_add(BwcTabs *tabs);
void bwc_tabs_close_active(BwcTabs *tabs);
BwcTab *bwc_tabs_current(BwcTabs *tabs);
void bwc_tabs_destroy(BwcTabs *tabs);
#endif
