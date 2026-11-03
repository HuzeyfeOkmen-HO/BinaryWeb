#ifndef BW_BACKEND_H
#define BW_BACKEND_H
#include <stdbool.h>
#include <stddef.h>
/* BW Protocol-only bounded download. Uses the decentralized BW Protocol instead of HTTPS. */
bool bw_backend_fetch_bw(const char *url, const char *output_path, char *error, size_t error_size);
#endif
