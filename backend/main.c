#include <bw/backend.h>
#include <bw/browser.h>
#include <stdio.h>
#include <string.h>
int main(int argc,char **argv){if(argc==2&&!strcmp(argv[1],"--version")){puts(bw_browser_version());return 0;}if(argc==4&&!strcmp(argv[1],"fetch")){char e[256];if(!bw_backend_fetch_bw(argv[2],argv[3],e,sizeof e)){fprintf(stderr,"bw-backend: %s\n",e);return 1;}printf("bw-backend: %s\n",e);return 0;}fprintf(stderr,"Usage: bw-backend fetch bw://node-id/path OUTPUT.bwsite\n       bw-backend --version\n");return 2;}
