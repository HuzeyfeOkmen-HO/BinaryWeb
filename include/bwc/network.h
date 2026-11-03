#ifndef BWC_NETWORK_H
#define BWC_NETWORK_H

#include <stdbool.h>
#include <stddef.h>

/* Download a URL to output_path. HTTPS is verified against system CA roots.
 * Plain HTTP is disabled unless allow_http is true. Maximum body: 64 MiB.
 * Returns true only after a complete response has been written successfully.
 */
bool bwc_download_package(const char *url, const char *output_path, bool allow_http);

#endif
