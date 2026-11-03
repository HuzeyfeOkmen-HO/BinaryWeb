#include <bw/browser.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "Usage: test_site_load site.bwsite\n");
        return 2;
    }
    char error[256];
    BwSiteInfo info;
    if (!bw_site_validate_file(argv[1], &info, error, sizeof error)) {
        fprintf(stderr, "validate failed: %s\n", error);
        return 1;
    }
    if (strcmp(info.title, "Binary Web") != 0) {
        fprintf(stderr, "unexpected package title: %s\n", info.title);
        return 1;
    }
    BwSite *site = bw_site_open(argv[1], error, sizeof error);
    if (!site) {
        fprintf(stderr, "open failed: %s\n", error);
        return 1;
    }
    int rc = 1;
    if (strcmp(bw_site_title(site), "Binary Web") != 0) {
        fprintf(stderr, "site title mismatch\n");
        goto done;
    }
    if (!bw_site_has_route(site, "/") || !bw_site_has_route(site, "/architecture") ||
        !bw_site_has_route(site, "/developer") || !bw_site_has_route(site, "/downloads")) {
        fprintf(stderr, "missing expected routes\n");
        goto done;
    }
    if (strcmp(bw_site_route(site), "/") != 0) {
        fprintf(stderr, "initial route is not /\n");
        goto done;
    }
    if (bw_site_current_block_count(site) == 0) {
        fprintf(stderr, "home page has no content blocks\n");
        goto done;
    }
    if (!bw_site_navigate(site, "/developer")) {
        fprintf(stderr, "navigate /developer failed\n");
        goto done;
    }
    if (strcmp(bw_site_route(site), "/developer") != 0) {
        fprintf(stderr, "route not updated\n");
        goto done;
    }
    if (!bw_site_go_back(site) || strcmp(bw_site_route(site), "/") != 0) {
        fprintf(stderr, "history back failed\n");
        goto done;
    }
    if (!bw_site_go_forward(site) || strcmp(bw_site_route(site), "/developer") != 0) {
        fprintf(stderr, "history forward failed\n");
        goto done;
    }
    int saw_heading = 0;
    for (size_t i = 0; i < bw_site_current_block_count(site); i++) {
        BwBlock block = bw_site_current_block(site, i);
        if (block.kind == BW_BLOCK_HEADING && block.text && strstr(block.text, "Your source"))
            saw_heading = 1;
    }
    if (!saw_heading) {
        fprintf(stderr, "developer page heading missing\n");
        goto done;
    }
    puts("site document load test passed");
    rc = 0;
done:
    bw_site_close(site);
    return rc;
}
