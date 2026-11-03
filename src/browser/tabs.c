#include "bwc/browser/tabs.h"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
static void tab_clear(BwcTab *const t){free(t->text);memset(t,0,sizeof(*t));strcpy(t->title,"New Tab");}
void bwc_tabs_init(BwcTabs *const t){if(!t)return;memset(t,0,sizeof(*t));t->count=1;tab_clear(&t->tabs[0]);}
bool bwc_tabs_add(BwcTabs *const t){if(!t||t->count>=BWC_MAX_TABS)return false;tab_clear(&t->tabs[t->count]);t->active=t->count++;return true;}
void bwc_tabs_close_active(BwcTabs *const t){if(!t||!t->count)return;if(t->count==1){tab_clear(&t->tabs[0]);return;}size_t idx=t->active;tab_clear(&t->tabs[idx]);for(size_t i=idx;i+1<t->count;i++)t->tabs[i]=t->tabs[i+1];memset(&t->tabs[t->count-1],0,sizeof(BwcTab));t->count--;if(t->active>=t->count)t->active=t->count-1;}
BwcTab *bwc_tabs_current(BwcTabs *const t){if(!t||!t->count||t->active>=t->count)return NULL;return &t->tabs[t->active];}
void bwc_tabs_destroy(BwcTabs *const t){if(!t)return;for(size_t i=0;i<t->count;i++)free(t->tabs[i].text);memset(t,0,sizeof(*t));}
