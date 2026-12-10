#include "bw_uri.h"
#include "bwc/bw_netaddr.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static bool valid_host_char(unsigned char c){return isalnum(c)||c=='.'||c=='-';}
const char *bw_uri_scheme_name(BwUriScheme s){switch(s){case BW_URI_NATIVE:return "bw";default:return "invalid";}}
bool bw_uri_parse(const char *in,BwUri*out){if(!in||!out)return false;memset(out,0,sizeof(*out));const char*p=in;if(!strncmp(p,"bw://",5)){out->scheme=BW_URI_NATIVE;p+=5;}else return false;size_t h=0;while(p[h]&&p[h]!='/'&&p[h]!='?'&&p[h]!='#'&&p[h]!=':'){if(h+1>=sizeof(out->host)||!valid_host_char((unsigned char)p[h]))return false;out->host[h]=(char)tolower((unsigned char)p[h]);h++;}out->host[h]='\0';if(!h||out->host[0]=='.'||out->host[h-1]=='.'||strstr(out->host,".."))return false;snprintf(out->domain,sizeof(out->domain),"%s",out->host);p+=h;if(*p==':'){p++;char*end=NULL;unsigned long port=strtoul(p,&end,10);if(end==p||port==0||port>65535)return false;out->port=(unsigned)port;out->has_explicit_port=true;p=end;if(*p&&*p!='/'&&*p!='?'&&*p!='#')return false;}if(*p=='?'||*p=='#')return false;if(!*p)strcpy(out->path,"/");else{if(*p!='/')return false;size_t n=strcspn(p,"?#");if(n>=sizeof(out->path))return false;memcpy(out->path,p,n);out->path[n]='\0';p+=n;if(*p=='?'||*p=='#')return false;}if(!out->has_explicit_port)out->port=bw_default_port();return true;}
