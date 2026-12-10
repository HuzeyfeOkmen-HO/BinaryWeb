#include "../browser/bw_uri.h"
#undef NDEBUG /* keep asserts live even in Release/RelWithDebInfo builds */
#include <assert.h>
#include <string.h>
int main(void){BwUri u;assert(bw_uri_parse("bw://BW.BinaryWeb.com/architecture",&u));assert(u.scheme==BW_URI_NATIVE);assert(!strcmp(u.host,"bw.binaryweb.com"));assert(!strcmp(u.path,"/architecture"));assert(u.port==8443);assert(!bw_uri_parse("https://bw.binaryweb.com",&u));assert(!bw_uri_parse("javascript:alert(1)",&u));assert(!bw_uri_parse("bw://bad..host/",&u));assert(!bw_uri_parse("bw://host/?query=1",&u));return 0;}
