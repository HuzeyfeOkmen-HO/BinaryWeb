#define _POSIX_C_SOURCE 200809L
#include "site_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PAGES 256u
#define MAX_BLOCKS 4096u

typedef struct {
    char *path;
    char *title;
    size_t block_start;
    size_t block_count;
} Page;

typedef struct {
    BwBlockKind kind;
    char *text;
    char *extra;
} Block;

struct BwSite {
    char package_path[1024];
    char title[256];
    char route[256];
    uint32_t payload_size;
    BwTheme theme;
    Page pages[MAX_PAGES];
    size_t page_count;
    Block blocks[MAX_BLOCKS];
    size_t block_count;
    size_t current_page;
    char history[BW_HISTORY_MAX][256];
    size_t hist_len;
    size_t hist_index;
};

static void set_err(char *error, size_t error_size, const char *s) {
    if (!error || !error_size) return;
    size_t len = strlen(s);
    if (len >= error_size) len = error_size - 1;
    memcpy(error, s, len);
    error[len] = '\0';
}

static bool read_u8(const uint8_t *p, size_t n, size_t *at, uint8_t *out) {
    if (*at >= n) return false;
    *out = p[(*at)++];
    return true;
}

static bool read_str(const uint8_t *p, size_t n, size_t *at, char **out) {
    if (*at + 2 > n) return false;
    size_t z = ((size_t)p[*at] << 8) | p[*at + 1];
    *at += 2;
    if (z > n - *at) return false;
    for (size_t i = 0; i < z; i++) {
        if (p[*at + i] == 0) return false;
    }
    char *s = malloc(z + 1);
    if (!s) return false;
    memcpy(s, p + *at, z);
    s[z] = 0;
    *at += z;
    *out = s;
    return true;
}

static bool add_block(BwSite *s, BwBlockKind kind, char *text, char *extra) {
    if (s->block_count >= MAX_BLOCKS) {
        free(text);
        free(extra);
        return false;
    }
    s->blocks[s->block_count++] = (Block){.kind = kind, .text = text, .extra = extra};
    return true;
}

static bool apply_theme(BwSite *s, const char *key, const char *val) {
    char *dst = NULL;
    size_t cap = 0;
    if (!strcmp(key, "background")) {
        dst = s->theme.background;
        cap = sizeof s->theme.background;
    } else if (!strcmp(key, "surface")) {
        dst = s->theme.surface;
        cap = sizeof s->theme.surface;
    } else if (!strcmp(key, "foreground")) {
        dst = s->theme.foreground;
        cap = sizeof s->theme.foreground;
    } else if (!strcmp(key, "muted")) {
        dst = s->theme.muted;
        cap = sizeof s->theme.muted;
    } else if (!strcmp(key, "accent")) {
        dst = s->theme.accent;
        cap = sizeof s->theme.accent;
    } else if (!strcmp(key, "font")) {
        dst = s->theme.font;
        cap = sizeof s->theme.font;
    } else {
        return true;
    }
    (void)snprintf(dst, cap, "%s", val);
    return true;
}

static bool parse_container(BwSite *s, const uint8_t *p, size_t n, size_t *at, int depth, Page *page);

static char *join_text(char *acc, const char *add) {
    if (!add || !*add) return acc ? acc : calloc(1, 1);
    if (!acc || !*acc) {
        free(acc);
        char *c = malloc(strlen(add) + 1);
        if (!c) return NULL;
        memcpy(c, add, strlen(add) + 1);
        return c;
    }
    size_t a = strlen(acc), b = strlen(add);
    char *c = realloc(acc, a + b + 2);
    if (!c) {
        free(acc);
        return NULL;
    }
    c[a] = '\n';
    memcpy(c + a + 1, add, b + 1);
    return c;
}

static bool parse_card(BwSite *s, const uint8_t *p, size_t n, size_t *at, char *name) {
    char *body = calloc(1, 1);
    if (!body) {
        free(name);
        return false;
    }
    for (;;) {
        uint8_t op;
        if (!read_u8(p, n, at, &op)) {
            free(name);
            free(body);
            return false;
        }
        if (op == BW_OP_END) break;
        char *a = NULL, *b = NULL;
        if (op == BW_OP_BUTTON) {
            if (!read_str(p, n, at, &a) || !read_str(p, n, at, &b)) {
                free(a);
                free(b);
                free(name);
                free(body);
                return false;
            }
            // Emit button as separate block after card
            if (!add_block(s, BW_BLOCK_BUTTON, a, b)) {
                free(a);
                free(b);
                free(name);
                free(body);
                return false;
            }
            continue;
        }
        if (op == BW_OP_THEME) {
            if (!read_str(p, n, at, &a) || !read_str(p, n, at, &b)) {
                free(a);
                free(b);
                free(name);
                free(body);
                return false;
            }
            free(a);
            free(b);
            continue;
        }
        if (op == BW_OP_ANIM) {
            if (!read_str(p, n, at, &a)) { free(name); free(body); return false; }
            free(a);
            continue;
        }
        if (op == BW_OP_RSS) {
            if (!read_str(p, n, at, &a)) { free(name); free(body); return false; }
            free(a);
            continue;
        }
        if (op == BW_OP_PAGE || op == BW_OP_SECTION || op == BW_OP_CARD) {
            free(name);
            free(body);
            return false;
        }
        if (op == BW_OP_TITLE || op == BW_OP_EYEBROW || op == BW_OP_HEADING || op == BW_OP_TEXT ||
            op == BW_OP_SITE_TITLE) {
            if (!read_str(p, n, at, &a)) {
                free(name);
                free(body);
                return false;
            }
            char *joined = join_text(body, a);
            free(a);
            if (!joined) {
                free(name);
                return false;
            }
            body = joined;
            continue;
        }
        free(name);
        free(body);
        return false;
    }
    return add_block(s, BW_BLOCK_CARD, name, body);
}

static bool parse_container(BwSite *s, const uint8_t *p, size_t n, size_t *at, int depth, Page *page) {
    for (;;) {
        uint8_t op;
        if (!read_u8(p, n, at, &op)) return false;
        if (op == BW_OP_END) return true;
        char *a = NULL, *b = NULL;
        if (op == BW_OP_THEME) {
            if (depth != 0) return false;
            if (!read_str(p, n, at, &a) || !read_str(p, n, at, &b)) {
                free(a);
                free(b);
                return false;
            }
            bool ok = apply_theme(s, a, b);
            free(a);
            free(b);
            if (!ok) return false;
            continue;
        }
        if (op == BW_OP_PAGE) {
            if (depth != 0 || s->page_count >= MAX_PAGES) return false;
            if (!read_str(p, n, at, &a)) return false;
            Page *np = &s->pages[s->page_count++];
            np->path = a;
            np->title = NULL;
            np->block_start = s->block_count;
            np->block_count = 0;
            if (!parse_container(s, p, n, at, 1, np)) return false;
            np->block_count = s->block_count - np->block_start;
            continue;
        }
        if (op == BW_OP_SECTION) {
            if (depth < 1) return false;
            if (!read_str(p, n, at, &a)) return false;
            if (!add_block(s, BW_BLOCK_SECTION, a, NULL)) return false;
            if (!parse_container(s, p, n, at, depth + 1, page)) return false;
            continue;
        }
        if (op == BW_OP_CARD) {
            if (depth < 1) return false;
            if (!read_str(p, n, at, &a)) return false;
            if (!parse_card(s, p, n, at, a)) return false;
            continue;
        }
        if (op == BW_OP_BUTTON) {
            if (depth < 1) return false;
            if (!read_str(p, n, at, &a) || !read_str(p, n, at, &b)) {
                free(a);
                free(b);
                return false;
            }
            if (!add_block(s, BW_BLOCK_BUTTON, a, b)) return false;
            continue;
        }
        if (op == BW_OP_ANIM) {
            if (depth < 1) return false;
            if (!read_str(p, n, at, &a)) return false;
            if (!add_block(s, BW_BLOCK_ANIM, a, NULL)) return false;
            continue;
        }
        if (op == BW_OP_RSS) {
            if (depth < 1) return false;
            if (!read_str(p, n, at, &a)) return false;
            if (!add_block(s, BW_BLOCK_RSS, a, NULL)) return false;
            continue;
        }
        if (op == BW_OP_TITLE || op == BW_OP_EYEBROW || op == BW_OP_HEADING || op == BW_OP_TEXT ||
            op == BW_OP_SITE_TITLE) {
            if (!read_str(p, n, at, &a)) return false;
            if (op == BW_OP_SITE_TITLE) {
                (void)snprintf(s->title, sizeof s->title, "%s", a);
                free(a);
                continue;
            }
            if (depth < 1) {
                free(a);
                return false;
            }
            if (op == BW_OP_TITLE) {
                if (page && !page->title) {
                    page->title = malloc(strlen(a) + 1);
                    if (page->title) memcpy(page->title, a, strlen(a) + 1);
                }
                if (!add_block(s, BW_BLOCK_PAGE_TITLE, a, NULL)) return false;
            } else if (op == BW_OP_EYEBROW) {
                if (!add_block(s, BW_BLOCK_EYEBROW, a, NULL)) return false;
            } else if (op == BW_OP_HEADING) {
                if (!add_block(s, BW_BLOCK_HEADING, a, NULL)) return false;
            } else if (!add_block(s, BW_BLOCK_TEXT, a, NULL)) {
                return false;
            }
            continue;
        }
        (void)b;
        return false;
    }
}

static void free_site_contents(BwSite *s) {
    for (size_t i = 0; i < s->page_count; i++) {
        free(s->pages[i].path);
        free(s->pages[i].title);
    }
    for (size_t i = 0; i < s->block_count; i++) {
        free(s->blocks[i].text);
        free(s->blocks[i].extra);
    }
}

static bool select_route(BwSite *s, const char *route, bool record_history) {
    if (!s || !route || !*route) return false;
    size_t idx = (size_t)-1;
    for (size_t i = 0; i < s->page_count; i++) {
        if (s->pages[i].path && !strcmp(s->pages[i].path, route)) {
            idx = i;
            break;
        }
    }
    if (idx == (size_t)-1) return false;
    s->current_page = idx;
    (void)snprintf(s->route, sizeof s->route, "%s", route);
    if (record_history) {
        if (s->hist_len > 0 && s->hist_index < s->hist_len &&
            !strcmp(s->history[s->hist_index], route))
            return true;
        if (s->hist_len > 0) s->hist_len = s->hist_index + 1;
        if (s->hist_len == BW_HISTORY_MAX) {
            memmove(s->history[0], s->history[1], sizeof s->history[0] * (BW_HISTORY_MAX - 1));
            s->hist_len = BW_HISTORY_MAX - 1;
            if (s->hist_index > 0) s->hist_index--;
        }
        (void)snprintf(s->history[s->hist_len], sizeof s->history[0], "%s", route);
        s->hist_index = s->hist_len;
        s->hist_len++;
    }
    return true;
}

BwSite *bw_site_open(const char *path, char *error, size_t error_size) {
    uint8_t *payload = NULL;
    uint32_t n = 0;
    BwSiteInfo info;
    memset(&info, 0, sizeof info);
    if (!bw_site_load_bytes(path, &payload, &n, &info, error, error_size)) return NULL;
    BwSite *s = calloc(1, sizeof *s);
    if (!s) {
        free(payload);
        set_err(error, error_size, "out of memory");
        return NULL;
    }
    (void)snprintf(s->package_path, sizeof s->package_path, "%s", path);
    (void)snprintf(s->title, sizeof s->title, "%s", info.title);
    s->payload_size = n;
    (void)snprintf(s->theme.background, sizeof s->theme.background, "%s", "#070B14");
    (void)snprintf(s->theme.surface, sizeof s->theme.surface, "%s", "#0C1422");
    (void)snprintf(s->theme.foreground, sizeof s->theme.foreground, "%s", "#F3F7FF");
    (void)snprintf(s->theme.muted, sizeof s->theme.muted, "%s", "#AAB8CC");
    (void)snprintf(s->theme.accent, sizeof s->theme.accent, "%s", "#48B8FF");
    (void)snprintf(s->theme.font, sizeof s->theme.font, "%s", "Sans");
    size_t at = 0;
    bool ok = parse_container(s, payload, n, &at, 0, NULL) && at == n && s->page_count > 0;
    free(payload);
    if (!ok) {
        free_site_contents(s);
        free(s);
        set_err(error, error_size, "malformed BWSITE instruction stream");
        return NULL;
    }
    const char *initial = "/";
    if (!bw_site_has_route(s, initial)) initial = s->pages[0].path;
    if (!select_route(s, initial, true)) {
        free_site_contents(s);
        free(s);
        set_err(error, error_size, "site has no navigable page");
        return NULL;
    }
    set_err(error, error_size, "ok");
    return s;
}

void bw_site_close(BwSite *site) {
    if (!site) return;
    free_site_contents(site);
    free(site);
}

const char *bw_site_title(const BwSite *site) { return site ? site->title : ""; }
const char *bw_site_package_path(const BwSite *site) { return site ? site->package_path : ""; }
const BwTheme *bw_site_theme(const BwSite *site) { return site ? &site->theme : NULL; }
const char *bw_site_route(const BwSite *site) { return site ? site->route : ""; }
uint32_t bw_site_payload_size(const BwSite *site) { return site ? site->payload_size : 0; }

bool bw_site_has_route(const BwSite *site, const char *route) {
    if (!site || !route) return false;
    for (size_t i = 0; i < site->page_count; i++) {
        if (site->pages[i].path && !strcmp(site->pages[i].path, route)) return true;
    }
    return false;
}

bool bw_site_navigate(BwSite *site, const char *route) { return select_route(site, route, true); }
bool bw_site_can_go_back(const BwSite *site) { return site && site->hist_index > 0; }
bool bw_site_can_go_forward(const BwSite *site) {
    return site && site->hist_len > 0 && site->hist_index + 1 < site->hist_len;
}

bool bw_site_go_back(BwSite *site) {
    if (!bw_site_can_go_back(site)) return false;
    site->hist_index--;
    return select_route(site, site->history[site->hist_index], false);
}

bool bw_site_go_forward(BwSite *site) {
    if (!bw_site_can_go_forward(site)) return false;
    site->hist_index++;
    return select_route(site, site->history[site->hist_index], false);
}

size_t bw_site_page_count(const BwSite *site) { return site ? site->page_count : 0; }

const char *bw_site_page_path(const BwSite *site, size_t index) {
    if (!site || index >= site->page_count) return "";
    return site->pages[index].path ? site->pages[index].path : "";
}

const char *bw_site_page_title(const BwSite *site, size_t index) {
    if (!site || index >= site->page_count) return "";
    if (site->pages[index].title && site->pages[index].title[0]) return site->pages[index].title;
    return site->pages[index].path ? site->pages[index].path : "";
}

size_t bw_site_current_block_count(const BwSite *site) {
    if (!site || site->current_page >= site->page_count) return 0;
    return site->pages[site->current_page].block_count;
}

BwBlock bw_site_current_block(const BwSite *site, size_t index) {
    BwBlock empty = {.kind = BW_BLOCK_TEXT, .text = "", .extra = NULL};
    if (!site || site->current_page >= site->page_count) return empty;
    const Page *page = &site->pages[site->current_page];
    if (index >= page->block_count) return empty;
    const Block *b = &site->blocks[page->block_start + index];
    return (BwBlock){.kind = b->kind, .text = b->text ? b->text : "", .extra = b->extra};
}
