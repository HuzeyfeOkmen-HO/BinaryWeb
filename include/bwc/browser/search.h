#ifndef BWC_BROWSER_SEARCH_H
#define BWC_BROWSER_SEARCH_H
#include <stdbool.h>
#include <stddef.h>
#include "bwc/browser/url.h"
bool bwc_search_or_url(const char *input, char *out, size_t out_cap, bool *is_search);
#endif
