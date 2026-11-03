#include <bw/browser.h>
#include <stdio.h>
int main(int argc,char **argv){if(argc!=2){fprintf(stderr,"Usage: bw-site-check FILE.bwsite\n");return 2;}BwSiteInfo i;char e[256];if(!bw_site_validate_file(argv[1],&i,e,sizeof e)){fprintf(stderr,"bw-site-check: %s\n",e);return 1;}printf("BWSITE valid: %s (%u-byte payload, CRC32 %08x)\n",argv[1],i.payload_size,i.checksum);return 0;}
