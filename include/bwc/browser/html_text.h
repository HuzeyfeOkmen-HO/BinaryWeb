#ifndef BWC_BROWSER_HTML_TEXT_H
#define BWC_BROWSER_HTML_TEXT_H
#include <stddef.h>
char *bwc_html_to_text(const char *html, size_t len, size_t *out_len);
#endif
