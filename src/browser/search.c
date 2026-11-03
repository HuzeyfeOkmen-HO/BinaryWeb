#include "bwc/browser/search.h"
#include <ctype.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
static bool append(char *const o,const size_t cap,size_t *const n,const char c){if(*n+1>=cap)return false;o[(*n)++]=c;o[*n]='\0';return true;}
bool bwc_search_or_url(const char *const in,char *const out,const size_t cap,bool *const search){if(!in||!out||cap<2)return false;while(isspace((unsigned char)*in))in++;size_t len=strlen(in);while(len&&isspace((unsigned char)in[len-1]))len--;if(!len||len>=BWC_URL_MAX)return false;char tmp[BWC_URL_MAX];memcpy(tmp,in,len);tmp[len]='\0';if(search)*search=false;
 if(strncmp(tmp,"https://",8)==0){if(strlen(tmp)>=cap)return false;strcpy(out,tmp);return true;}
 if(strncmp(tmp,"http://",7)==0){if(strlen(tmp)>=cap)return false;strcpy(out,tmp);return true;}
 bool likely=bwc_url_looks_like_url(tmp);if(likely&&strchr(tmp,' ')==NULL){int n=snprintf(out,cap,"https://%s",tmp);return n>0&&(size_t)n<cap;}
 const char *prefix="https://html.duckduckgo.com/html/?q=";size_t n=0;out[0]='\0';for(const char *p=prefix;*p;p++)if(!append(out,cap,&n,*p))return false;
 static const char hex[]="0123456789ABCDEF";for(size_t i=0;i<len;i++){unsigned char c=(unsigned char)tmp[i];if(isalnum(c)||c=='-'||c=='_'||c=='.'||c=='~'){if(!append(out,cap,&n,(char)c))return false;}else if(c==' '){if(!append(out,cap,&n,'+'))return false;}else{if(!append(out,cap,&n,'%')||!append(out,cap,&n,hex[c>>4])||!append(out,cap,&n,hex[c&15]))return false;}}
 if(search) *search=true;
 return true;}
