#include "bwc/browser/url.h"
#include <ctype.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
static void errset(char *const e,const size_t n,const char *const s){if(e&&n){snprintf(e,n,"%s",s);}}
bool bwc_url_looks_like_url(const char *const s){if(!s)return false;return strstr(s,"://")!=NULL || strchr(s,'.')!=NULL || strcmp(s,"localhost")==0;}
bool bwc_url_parse_https(const char *const in,BwcUrl *const o,char *const e,const size_t en){
 if(!in||!o){errset(e,en,"Missing URL");return false;} size_t len=strlen(in); if(!len||len>=BWC_URL_MAX){errset(e,en,"URL is empty or too long");return false;}
 memset(o,0,sizeof(*o)); if(strncmp(in,"https://",8)!=0){errset(e,en,"Only HTTPS URLs are allowed in this prototype");return false;}
 const char *authority=in+8; const char *end=strpbrk(authority,"/?#"); if(!end)end=in+len; size_t alen=(size_t)(end-authority); if(!alen||alen>BWC_HOST_MAX+6){errset(e,en,"Invalid host");return false;}
 char auth[BWC_HOST_MAX+8]; memcpy(auth,authority,alen); auth[alen]='\0'; if(strchr(auth,'@')){errset(e,en,"Credentials in URLs are not allowed");return false;}
 char *colon=strrchr(auth,':'); unsigned long port=443; if(colon){if(strchr(auth,']')==NULL){*colon='\0'; char *p=colon+1; if(!*p){errset(e,en,"Invalid port");return false;} port=0; for(;*p;p++){if(!isdigit((unsigned char)*p)){errset(e,en,"Invalid port");return false;}port=port*10U+(unsigned long)(*p-'0');if(port>65535U)break;} if(port==0||port>65535U){errset(e,en,"Port out of range");return false;}}}
 if(!*auth||strlen(auth)>BWC_HOST_MAX){errset(e,en,"Invalid host");return false;} for(const unsigned char *p=(const unsigned char*)auth;*p;p++){if(isspace(*p)){errset(e,en,"Whitespace in host");return false;}}
 strcpy(o->scheme,"https"); strcpy(o->host,auth); o->port=(unsigned short)port;
 if(*end=='#'){strcpy(o->path,"/");} else if(*end=='?'){snprintf(o->path,sizeof(o->path),"/%s",end);} else if(*end=='/'){snprintf(o->path,sizeof(o->path),"%s",end);} else strcpy(o->path,"/");
 char *hash=strchr(o->path,'#');if(hash)*hash='\0'; if(!o->path[0])strcpy(o->path,"/"); snprintf(o->original,sizeof(o->original),"https://%s%s%s",o->host,(o->port==443?"":""),o->path);
 if(e&&en) e[0]='\0';
 return true;
}
