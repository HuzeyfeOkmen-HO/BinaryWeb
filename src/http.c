#include "net_internal.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <limits.h>

static bool write_all(bwc_connection *c, const char *p, size_t n) {
    while (n) { ssize_t w=bwc_connection_write(c,p,n); if(w<=0)return false; p+=w; n-=(size_t)w; } return true;
}
static ssize_t read_line(bwc_connection *c, char *buf, size_t cap) {
    size_t n=0; while(n+1<cap) { char ch; ssize_t r=bwc_connection_read(c,&ch,1); if(r<=0)return -1; buf[n++]=ch; if(ch=='\n')break; }
    buf[n]='\0'; return (ssize_t)n;
}
static bool parse_length(const char *s, long long *out) {
    if (!s || !*s) return false;
    long long n=0;
    for (;*s && *s!='\r' && *s!='\n';++s) { if(!isdigit((unsigned char)*s))return false; if(n>(LLONG_MAX-9)/10)return false; n=n*10+(*s-'0'); }
    *out=n; return true;
}
static bool read_exact_to_file(bwc_connection *c, FILE *f, unsigned long long count) {
    char buf[16384]; while(count) { size_t want=count<sizeof(buf)?(size_t)count:sizeof(buf); ssize_t n=bwc_connection_read(c,buf,want); if(n<=0)return false; if(fwrite(buf,1,(size_t)n,f)!=(size_t)n)return false; count-=(unsigned long long)n; } return true;
}
static bool read_to_eof(bwc_connection *c, FILE *f, unsigned long long *total) {
    char buf[16384]; for(;;) { ssize_t n=bwc_connection_read(c,buf,sizeof(buf)); if(n==0)return true; if(n<0)return false; if(*total+(unsigned long long)n>BWC_NET_MAX_BODY)return false; if(fwrite(buf,1,(size_t)n,f)!=(size_t)n)return false; *total+=(unsigned long long)n; }
}
static bool read_chunked(bwc_connection *c, FILE *f, unsigned long long *total) {
    char line[256], *end; for (;;) {
        if(read_line(c,line,sizeof(line))<0)return false;
        errno=0; unsigned long long size=strtoull(line,&end,16); if(errno || end==line)return false;
        if(size==0) { do { if(read_line(c,line,sizeof(line))<0)return false; } while(strcmp(line,"\r\n") && strcmp(line,"\n")); return true; }
        if(size>BWC_NET_MAX_BODY-*total)return false;
        if (!read_exact_to_file(c, f, size)) return false;
        *total += size;
        if(read_line(c,line,sizeof(line))<0 || strcmp(line,"\r\n")!=0)return false;
    }
}

bool bwc_http_fetch_once(const bwc_url *url, const char *path, bwc_response_headers *h) {
    bwc_connection c = { .fd = -1, .ctx = NULL, .ssl = NULL };
    c.fd=bwc_net_connect(url); if(c.fd<0)return false;
    if(url->https && !bwc_tls_start(&c,url)) { bwc_connection_close(&c); return false; }
    char request[8192];
    const char *host_fmt = strchr(url->host, ':') ? "[%s]" : "%s";
    char host[512]; if(snprintf(host,sizeof(host),host_fmt,url->host)>=(int)sizeof(host)){bwc_connection_close(&c);return false;}
    int hn=(strcmp(url->port,url->https?"443":"80")==0)?snprintf(request,sizeof(request),"GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: BWC/0.1\r\nAccept: application/octet-stream\r\nConnection: close\r\n\r\n",url->target,host):snprintf(request,sizeof(request),"GET %s HTTP/1.1\r\nHost: %s:%s\r\nUser-Agent: BWC/0.1\r\nAccept: application/octet-stream\r\nConnection: close\r\n\r\n",url->target,host,url->port);
    if(hn<0 || hn>=(int)sizeof(request) || !write_all(&c,request,(size_t)hn)){bwc_connection_close(&c);return false;}
    char line[8192]; if(read_line(&c,line,sizeof(line))<0){bwc_connection_close(&c);return false;}
    memset(h,0,sizeof(*h)); h->content_length=-1;
    if(sscanf(line,"HTTP/%*u.%*u %d",&h->status)!=1){bwc_connection_close(&c);return false;}
    size_t header_bytes=0;
    for(;;) {
        ssize_t n=read_line(&c,line,sizeof(line)); if(n<0){bwc_connection_close(&c);return false;} header_bytes+=(size_t)n; if(header_bytes>65536){bwc_connection_close(&c);return false;}
        if(!strcmp(line,"\r\n") || !strcmp(line,"\n"))break;
        char *colon=strchr(line,':'); if(!colon)continue; *colon++='\0'; while(*colon==' '||*colon=='\t')colon++;
        if(!strcasecmp(line,"Location")) { size_t n2=strcspn(colon,"\r\n"); if(n2>=sizeof(h->location)){bwc_connection_close(&c);return false;} memcpy(h->location,colon,n2);h->location[n2]='\0'; }
        else if(!strcasecmp(line,"Content-Length")) { if(!parse_length(colon,&h->content_length)||h->content_length<0){bwc_connection_close(&c);return false;} h->has_content_length=true; }
        else if(!strcasecmp(line,"Transfer-Encoding")) { size_t n2=strcspn(colon,"\r\n"); if(n2>=sizeof(h->transfer_encoding)){bwc_connection_close(&c);return false;} for(size_t i=0;i<n2;i++)h->transfer_encoding[i]=(char)tolower((unsigned char)colon[i]); h->transfer_encoding[n2]='\0'; }
    }
    if(h->status<200 || h->status>=300) { bwc_connection_close(&c); return true; }
    if(h->has_content_length && (unsigned long long)h->content_length>BWC_NET_MAX_BODY){bwc_connection_close(&c);return false;}
    FILE *f=fopen(path,"wb"); if(!f){bwc_connection_close(&c);return false;}
    unsigned long long total=0; bool ok;
    if(strstr(h->transfer_encoding,"chunked")) ok=read_chunked(&c,f,&total);
    else if(h->has_content_length) { ok=read_exact_to_file(&c,f,(unsigned long long)h->content_length); total=(unsigned long long)h->content_length; }
    else ok=read_to_eof(&c,f,&total);
    if (fclose(f) != 0) ok = false;
    bwc_connection_close(&c);
    if (!ok) remove(path);
    return ok;
}
