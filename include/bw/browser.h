#ifndef BW_BROWSER_H
#define BW_BROWSER_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

#define BW_SITE_MAX_SIZE (64u * 1024u * 1024u)
#define BW_HISTORY_MAX 64

typedef struct {
    char title[256];
    uint32_t payload_size;
    uint32_t checksum;
} BwSiteInfo;

typedef struct {
    char background[32];
    char surface[32];
    char foreground[32];
    char muted[32];
    char accent[32];
    char font[64];
} BwTheme;

typedef enum {
    BW_BLOCK_PAGE_TITLE = 1,
    BW_BLOCK_SECTION,
    BW_BLOCK_EYEBROW,
    BW_BLOCK_HEADING,
    BW_BLOCK_TEXT,
    BW_BLOCK_BUTTON,
    BW_BLOCK_CARD,
    BW_BLOCK_ANIM,
    BW_BLOCK_RSS
} BwBlockKind;

typedef struct {
    BwBlockKind kind;
    const char *text;
    const char *extra;
} BwBlock;

typedef struct BwSite BwSite;

bool bw_site_validate_file(const char *path, BwSiteInfo *info, char *error, size_t error_size);
bool bw_site_load_bytes(const char *path, uint8_t **payload, uint32_t *payload_size,
                        BwSiteInfo *info, char *error, size_t error_size);

BwSite *bw_site_open(const char *path, char *error, size_t error_size);
void bw_site_close(BwSite *site);

const char *bw_site_title(const BwSite *site);
const char *bw_site_package_path(const BwSite *site);
const BwTheme *bw_site_theme(const BwSite *site);
const char *bw_site_route(const BwSite *site);
uint32_t bw_site_payload_size(const BwSite *site);

bool bw_site_has_route(const BwSite *site, const char *route);
bool bw_site_navigate(BwSite *site, const char *route);
bool bw_site_can_go_back(const BwSite *site);
bool bw_site_can_go_forward(const BwSite *site);
bool bw_site_go_back(BwSite *site);
bool bw_site_go_forward(BwSite *site);

size_t bw_site_page_count(const BwSite *site);
const char *bw_site_page_path(const BwSite *site, size_t index);
const char *bw_site_page_title(const BwSite *site, size_t index);

size_t bw_site_current_block_count(const BwSite *site);
BwBlock bw_site_current_block(const BwSite *site, size_t index);

const char *bw_browser_version(void);

#ifdef __cplusplus
}
#endif
#endif
