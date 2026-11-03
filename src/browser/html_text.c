#include "bwc/browser/html_text.h"
#include <ctype.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
static void emit(char *const o,const size_t cap,size_t *const n,const char c){if(*n+1<cap)o[(*n)++]=c;}
char *bwc_html_to_text(const char *const h,const size_t len,size_t *const outlen){if(!h)return NULL;size_t cap=len+2;char *o=calloc(cap,1);if(!o)return NULL;size_t n=0;bool tag=false,space=false;for(size_t i=0;i<len;i++){char c=h[i];if(c=='<'){tag=true;space=true;continue;}if(c=='>'){tag=false;continue;}if(tag)continue;if(c=='&'){const char *entities[]={"&amp;","&lt;","&gt;","&quot;","&#39;"};const char values[]={'&','<','>','"','\''};bool found=false;for(size_t j=0;j<5;j++){size_t el=strlen(entities[j]);if(i+el<=len&&memcmp(h+i,entities[j],el)==0){if(space&&n)emit(o,cap,&n,' ');emit(o,cap,&n,values[j]);space=false;i+=el-1;found=true;break;}}if(found)continue;}if(isspace((unsigned char)c)){space=true;continue;}if(space&&n)emit(o,cap,&n,' ');space=false;emit(o,cap,&n,c);}while(n&&o[n-1]==' ')n--;o[n]='\0';if(outlen)*outlen=n;return o;}
