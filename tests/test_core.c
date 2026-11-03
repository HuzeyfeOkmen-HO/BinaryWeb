#include "bwc/browser/url.h"
#include "bwc/browser/search.h"
#include "bwc/browser/tabs.h"
#include "bwc/browser/html_text.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(void){char err[128];BwcUrl u;CHECK(bwc_url_parse_https("https://example.com/path?q=1",&u,err,sizeof(err)));CHECK(strcmp(u.host,"example.com")==0);CHECK(strcmp(u.path,"/path?q=1")==0);CHECK(!bwc_url_parse_https("http://example.com",&u,err,sizeof(err)));char out[4096];bool search=false;CHECK(bwc_search_or_url("https://example.com",out,sizeof(out),&search));CHECK(!search);CHECK(bwc_search_or_url("binary web browser",out,sizeof(out),&search));CHECK(search&&strstr(out,"duckduckgo.com")!=NULL);size_t n=0;char *text=bwc_html_to_text("<h1>Hello</h1><p>BW &amp; BWC</p>",strlen("<h1>Hello</h1><p>BW &amp; BWC</p>"),&n);CHECK(text&&strstr(text,"Hello")&&strstr(text,"BW & BWC"));free(text);BwcTabs tabs;bwc_tabs_init(&tabs);CHECK(tabs.count==1);CHECK(bwc_tabs_add(&tabs)&&tabs.count==2);bwc_tabs_close_active(&tabs);CHECK(tabs.count==1);bwc_tabs_destroy(&tabs);puts("BWC core tests passed");return 0;}
