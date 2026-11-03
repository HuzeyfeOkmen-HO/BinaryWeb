#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void lower_ascii(char *s) { for (; *s; ++s) *s=(char)tolower((unsigned char)*s); }
static void trim(char *s) { size_t n=strlen(s); while(n&&isspace((unsigned char)s[n-1]))s[--n]='\0'; size_t i=0;while(s[i]&&isspace((unsigned char)s[i]))i++;if(i)memmove(s,s+i,strlen(s+i)+1); }
static int safe_host(const char *s) { if(!*s)return 0; for(;*s;s++) if(!(isalnum((unsigned char)*s)||*s=='.'||*s=='-'))return 0; return 1; }
int main(int argc,char **argv){
 if(argc<2||argc>3){fprintf(stderr,"Usage: bwresolve URL [registry.bwreg]\nExample: bwresolve bw://bw.binaryweb.com/ domain/domains.bwreg\n");return 2;}
 const char *input=argv[1],*registry=argc==3?argv[2]:"domain/domains.bwreg";const char *host=input;
 if(!strncmp(host,"bw://",5))host+=5;else if(!strncmp(host,"https://",8))host+=8;else{fprintf(stderr,"bwresolve: only bw:// and https:// inputs are accepted\n");return 2;}
 char hostname[256];size_t n=0;while(host[n]&&host[n]!='/'&&host[n]!='?'&&host[n]!='#'&&host[n]!=':'){if(n+1>=sizeof hostname){fprintf(stderr,"bwresolve: hostname too long\n");return 2;}hostname[n]=host[n];n++;}hostname[n]='\0';lower_ascii(hostname);if(!safe_host(hostname)){fprintf(stderr,"bwresolve: invalid hostname\n");return 2;}
 FILE*f=fopen(registry,"r");if(!f){perror("bwresolve: registry");return 1;}char *line=NULL;size_t cap=0;ssize_t len;unsigned line_no=0;int found=0;
 while((len=getline(&line,&cap,f))!=-1){(void)len;line_no++;trim(line);if(!*line||line[0]=='#')continue;char *a=strchr(line,'|');if(!a)continue;*a++='\0';char *b=strchr(a,'|');if(!b)continue;*b++='\0';trim(line);trim(a);trim(b);lower_ascii(line);if(strcmp(line,hostname))continue;if(!*a||strstr(a,"..")){fprintf(stderr,"bwresolve: unsafe package path in registry line %u\n",line_no);break;}printf("host=%s\ncanonical=https://%s\nnative_uri=bw://%s/\npackage=%s\nrecord_trust=LOCAL_UNVERIFIED\n",hostname,hostname,hostname,a);found=1;break;}
 free(line);fclose(f);if(!found){fprintf(stderr,"bwresolve: '%s' not present in local registry (no public BW resolver implemented)\n",hostname);return 1;}return 0;
}
