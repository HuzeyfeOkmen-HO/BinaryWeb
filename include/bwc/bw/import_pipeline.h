#ifndef BWC_BW_IMPORT_PIPELINE_H
#define BWC_BW_IMPORT_PIPELINE_H
#include <stdbool.h>
#include <stddef.h>
typedef enum { BWC_IMPORT_HTML, BWC_IMPORT_CSS, BWC_IMPORT_JS } BwcImportKind;
typedef struct { bool supported; char message[256]; } BwcImportResult;
/* Honest scaffold: validation only. No full HTML/CSS/JS compiler exists yet. */
BwcImportResult bwc_import_source(BwcImportKind kind, const char *source, size_t length);
#endif
