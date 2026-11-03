#include <bw/browser.h>
#include <stdio.h>
int main(void){char e[128];BwSiteInfo i;if(bw_site_validate_file("",&i,e,sizeof e))return 1;puts("package validator rejects missing path");return 0;}
