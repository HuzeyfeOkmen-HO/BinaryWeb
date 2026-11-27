#ifndef BW_SITE_INTERNAL_H
#define BW_SITE_INTERNAL_H
#include <bw/browser.h>
#include <stdint.h>

enum {
    BW_OP_THEME = 1,
    BW_OP_PAGE = 2,
    BW_OP_SECTION = 3,
    BW_OP_TITLE = 4,
    BW_OP_EYEBROW = 5,
    BW_OP_HEADING = 6,
    BW_OP_TEXT = 7,
    BW_OP_BUTTON = 8,
    BW_OP_CARD = 9,
    BW_OP_SITE_TITLE = 10,
    BW_OP_ANIM = 11,
    BW_OP_RSS = 12,
    BW_OP_END = 255
};

#endif
