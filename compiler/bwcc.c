#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TOKENS 8192
#define MAX_TEXT 4096

typedef enum {
    T_EOF, T_WORD, T_STRING,
    T_LBRACE, T_RBRACE, T_LPAREN, T_RPAREN,
    T_SEMI, T_COMMA, T_ARROW
} TokenKind;

typedef struct { TokenKind kind; char text[MAX_TEXT]; unsigned line; } Token;
typedef struct { Token *v; size_t n, i; const char *path; } Parser;
typedef struct { uint8_t *p; size_t n, cap; } Buffer;

enum {
    OP_THEME=1, OP_PAGE=2, OP_SECTION=3, OP_TITLE=4, OP_EYEBROW=5,
    OP_HEADING=6, OP_TEXT=7, OP_BUTTON=8, OP_CARD=9, OP_SITE_TITLE=10,
    OP_ANIM=11, OP_RSS=12, OP_END=255
};

static int fail(Parser *p, const char *msg) {
    Token *t = &p->v[p->i < p->n ? p->i : p->n-1];
    fprintf(stderr, "%s:%u: %s near '%s'\n", p->path, t->line, msg, t->text);
    return 0;
}

static int push(Buffer *b, const void *p, size_t n) {
    if (n > SIZE_MAX-b->n) return 0;
    if (b->n+n > b->cap) {
        size_t c = b->cap ? b->cap : 256;
        while (c < b->n+n) { if (c > SIZE_MAX/2) { c = b->n+n; break; } c *= 2; }
        void *q = realloc(b->p, c);
        if (!q) return 0;
        b->p = q; b->cap = c;
    }
    memcpy(b->p+b->n, p, n);
    b->n += n;
    return 1;
}
static int u8(Buffer *b, uint8_t x) { return push(b, &x, 1); }
static int u16(Buffer *b, uint16_t x) { uint8_t q[2]={(uint8_t)(x>>8),(uint8_t)x}; return push(b,q,2); }
static int str(Buffer *b, const char *s) { size_t n=strlen(s); return n<=65535 && u16(b,(uint16_t)n)&&push(b,s,n); }
static int emit1(Buffer *b, uint8_t op, const char *s) { return u8(b,op)&&str(b,s); }

static Token *cur(Parser *p) { static Token empty={.kind=T_EOF,.line=1}; if(p->n==0)return &empty; return &p->v[p->i<p->n?p->i:p->n-1]; }
static int word(Parser *p, const char *s) { return cur(p)->kind==T_WORD && !strcmp(cur(p)->text,s); }
static int take(Parser *p, TokenKind k) { if(cur(p)->kind!=k)return 0; p->i++; return 1; }
static int expect(Parser *p, TokenKind k, const char *m) { if(!take(p,k))return fail(p,m); return 1; }

static int lex(const char *src, Token **out, size_t *count) {
    Token *v = calloc(MAX_TOKENS, sizeof(*v));
    if (!v) return 0;
    size_t n=0, i=0; unsigned line=1;
    while (src[i]) {
        if (n+2 >= MAX_TOKENS) { free(v); return 0; }
        unsigned char c = (unsigned char)src[i];
        if (c==' '||c=='\t'||c=='\r') { i++; continue; }
        if (c=='\n') { line++; i++; continue; }
        if (c=='/'&&src[i+1]=='/') { while(src[i]&&src[i]!='\n')i++; continue; }
        Token *t = &v[n]; t->line = line;
        if (c=='{') { t->kind=T_LBRACE; t->text[0]='{'; t->text[1]=0; i++; n++; continue; }
        if (c=='}') { t->kind=T_RBRACE; t->text[0]='}'; t->text[1]=0; i++; n++; continue; }
        if (c=='(') { t->kind=T_LPAREN; t->text[0]='('; t->text[1]=0; i++; n++; continue; }
        if (c==')') { t->kind=T_RPAREN; t->text[0]=')'; t->text[1]=0; i++; n++; continue; }
        if (c==';') { t->kind=T_SEMI; t->text[0]=';'; t->text[1]=0; i++; n++; continue; }
        if (c==',') { t->kind=T_COMMA; t->text[0]=','; t->text[1]=0; i++; n++; continue; }
        if (c=='-'&&src[i+1]=='>') { t->kind=T_ARROW; strcpy(t->text,"->"); i+=2; n++; continue; }
        if (c=='"') {
            t->kind=T_STRING; i++; size_t z=0;
            while (src[i]&&src[i]!='"') {
                char x=src[i++];
                if (x=='\n') line++;
                if (x=='\\') {
                    char e=src[i++]; if(!e){free(v);return 0;}
                    switch(e){case 'n':x='\n';break;case 't':x='\t';break;case '"':x='"';break;case '\\':x='\\';break;default:free(v);return 0;}
                }
                if (z+1>=MAX_TEXT){free(v);return 0;}
                t->text[z++]=x;
            }
            if (src[i]!='"'){free(v);return 0;}
            i++; t->text[z]=0; n++; continue;
        }
        if ((c>='A'&&c<='Z')||(c>='a'&&c<='z')||c=='_') {
            t->kind=T_WORD; size_t z=0;
            while ((src[i]>='A'&&src[i]<='Z')||(src[i]>='a'&&src[i]<='z')||(src[i]>='0'&&src[i]<='9')||src[i]=='_'||src[i]=='-') {
                if(z+1>=MAX_TEXT){free(v);return 0;}
                t->text[z++]=src[i++];
            }
            t->text[z]=0; n++; continue;
        }
        free(v); return 0;
    }
    v[n].kind=T_EOF; v[n].line=line; *out=v; *count=n+1; return 1;
}

static int parse_block(Parser *p, Buffer *b);

/* element(...) with a single string arg -> opcode */
static int parse_simple(Parser *p, Buffer *b, const char *name, uint8_t op) {
    p->i++; /* consume name */
    if (!expect(p, T_LPAREN, "expected '('")) return 0;
    if (cur(p)->kind != T_STRING) return fail(p, "expected quoted string argument");
    char s[MAX_TEXT]; strcpy(s, cur(p)->text); p->i++;
    if (!expect(p, T_RPAREN, "expected ')'")) return 0;
    if (!expect(p, T_SEMI, "expected ';'")) return 0;
    (void)name;
    return emit1(b, op, s);
}

/* theme("key", "value"); */
static int parse_theme(Parser *p, Buffer *b) {
    p->i++;
    if (!expect(p, T_LPAREN, "expected '(' after theme")) return 0;
    if (cur(p)->kind != T_STRING) return fail(p, "expected quoted theme key");
    char key[MAX_TEXT]; strcpy(key, cur(p)->text); p->i++;
    if (!expect(p, T_COMMA, "expected ',' between theme key and value")) return 0;
    if (cur(p)->kind != T_STRING) return fail(p, "expected quoted theme value");
    char val[MAX_TEXT]; strcpy(val, cur(p)->text); p->i++;
    if (!expect(p, T_RPAREN, "expected ')'")) return 0;
    if (!expect(p, T_SEMI, "expected ';'")) return 0;
    return u8(b,OP_THEME) && str(b,key) && str(b,val);
}

/* page/section/card("name", { ... }); */
static int parse_container(Parser *p, Buffer *b, uint8_t op) {
    p->i++;
    if (!expect(p, T_LPAREN, "expected '(' after container keyword")) return 0;
    TokenKind nameKind = (op==OP_SECTION) ? T_WORD : T_STRING;
    if (cur(p)->kind != nameKind) return fail(p, (op==OP_SECTION)?"expected section identifier":"expected quoted name");
    char name[MAX_TEXT]; strcpy(name, cur(p)->text); p->i++;
    if (!expect(p, T_COMMA, "expected ',' before block")) return 0;
    if (!emit1(b, op, name)) return 0;
    if (!expect(p, T_LBRACE, "expected '{'")) return 0;
    if (!parse_block(p, b)) return 0;
    if (!u8(b, OP_END)) return 0;
    if (!expect(p, T_RPAREN, "expected ')'")) return 0;
    if (!expect(p, T_SEMI, "expected ';'")) return 0;
    return 1;
}

/* button("label", "route"); */
static int parse_button(Parser *p, Buffer *b) {
    p->i++;
    if (!expect(p, T_LPAREN, "expected '(' after button")) return 0;
    if (cur(p)->kind != T_STRING) return fail(p, "expected button label");
    char label[MAX_TEXT]; strcpy(label, cur(p)->text); p->i++;
    if (!expect(p, T_COMMA, "expected ',' before route")) return 0;
    if (cur(p)->kind != T_STRING) return fail(p, "expected quoted route");
    char route[MAX_TEXT]; strcpy(route, cur(p)->text); p->i++;
    bool is_file = strncmp(route,"file://",7)==0;
    bool is_video = strncmp(route,"video://",8)==0;
    if (!is_file && !is_video && route[0]!='/') return fail(p,"route must be absolute or file:///video:// URL");
    if (!is_file && !is_video && strstr(route,"..")) return fail(p,"route must not contain '..'");
    if (!expect(p, T_RPAREN, "expected ')'")) return 0;
    if (!expect(p, T_SEMI, "expected ';'")) return 0;
    return u8(b,OP_BUTTON) && str(b,label) && str(b,route);
}

static int parse_block(Parser *p, Buffer *b) {
    while (cur(p)->kind != T_RBRACE && cur(p)->kind != T_EOF) {
        if (word(p,"theme")) { if(!parse_theme(p,b))return 0; continue; }
        if (word(p,"page")||word(p,"section")||word(p,"card")) {
            uint8_t op = word(p,"page")?OP_PAGE:word(p,"section")?OP_SECTION:OP_CARD;
            if (!parse_container(p,b,op)) return 0;
            continue;
        }
        if (word(p,"title")||word(p,"eyebrow")||word(p,"heading")||word(p,"text")||word(p,"anim")) {
            uint8_t op = word(p,"title")?OP_TITLE:word(p,"eyebrow")?OP_EYEBROW:word(p,"heading")?OP_HEADING:word(p,"anim")?OP_ANIM:OP_TEXT;
            if (!parse_simple(p,b,NULL,op)) return 0;
            continue;
        }
        if (word(p,"button")) { if(!parse_button(p,b))return 0; continue; }
        if (word(p,"rss")) {
            p->i++;
            if(!expect(p,T_LPAREN,"expected '(' after rss"))return 0;
            if(cur(p)->kind!=T_STRING)return fail(p,"expected quoted feed URL");
            char url[MAX_TEXT]; strcpy(url,cur(p)->text); p->i++;
            if(!expect(p,T_RPAREN,"expected ')'"))return 0;
            if(!expect(p,T_SEMI,"expected ';'"))return 0;
            if (!emit1(b,OP_RSS,url)) return 0;
            continue;
        }
        return fail(p,"unknown BW statement (not silently ignored)");
    }
    if (cur(p)->kind == T_EOF) return fail(p,"missing closing '}'");
    p->i++;
    return 1;
}

static int compile_source(const char *src, const char *path, Buffer *out) {
    Token *v=NULL; size_t n=0;
    if (!lex(src,&v,&n)) { fprintf(stderr,"%s: lexical error\n",path); return 0; }
    Parser p = {v,n,0,path};
    int ok = 1;
    if (!word(&p,"site")) ok = fail(&p,"source must start with 'site'");
    else p.i++;
    if (ok && cur(&p)->kind != T_WORD && cur(&p)->kind != T_STRING) ok = fail(&p,"expected site name identifier or quoted name");
    char name[MAX_TEXT]="";
    if (ok) { strcpy(name,cur(&p)->text); p.i++; }
    if (ok && cur(&p)->kind == T_LPAREN) {
        p.i++;
        if (!word(&p,"void")) ok = fail(&p,"expected 'void' in site declaration");
        else p.i++;
        if (ok && !expect(&p,T_RPAREN,"expected ')' after void")) ok = 0;
    }
    if (ok && !expect(&p,T_LBRACE,"expected '{'")) ok = 0;
    if (ok) ok = emit1(out,OP_SITE_TITLE,name);
    if (ok) ok = parse_block(&p,out);
    if (ok && cur(&p)->kind != T_EOF) ok = fail(&p,"unexpected content after site");
    if (ok) ok = u8(out,OP_END);
    free(v);
    return ok;
}

static int readfile(const char *path, char **out) {
    FILE *f=fopen(path,"rb");
    if(!f){fprintf(stderr,"bwcc: %s: %s\n",path,strerror(errno));return 0;}
    if(fseek(f,0,SEEK_END)||ftell(f)<0){fclose(f);return 0;}
    long z=ftell(f);
    if(z>4*1024*1024){fprintf(stderr,"bwcc: source exceeds 4 MiB limit\n");fclose(f);return 0;}
    rewind(f);
    char *p=malloc((size_t)z+1);
    if(!p){fclose(f);return 0;}
    size_t n=fread(p,1,(size_t)z,f);
    fclose(f);
    if(n!=(size_t)z){free(p);return 0;}
    p[n]=0; *out=p; return 1;
}

static uint32_t crc32simple(const uint8_t *p, size_t n) {
    uint32_t c=0xffffffffu;
    for(size_t i=0;i<n;i++){c^=p[i];for(int j=0;j<8;j++)c=(c>>1)^(0x82f63b78u&((uint32_t)-(int32_t)(c&1)));}
    return ~c;
}

static int writepkg(const char *path, const Buffer *b) {
    FILE *f=fopen(path,"wb");
    if(!f){fprintf(stderr,"bwcc: cannot write %s: %s\n",path,strerror(errno));return 0;}
    uint8_t h[16]={'B','W','S','I','T','E',0,1,0,0,0,0,0,0,0,0};
    uint32_t n=(uint32_t)b->n, c=crc32simple(b->p,b->n);
    h[8]=(uint8_t)(n>>24);h[9]=(uint8_t)(n>>16);h[10]=(uint8_t)(n>>8);h[11]=(uint8_t)n;
    h[12]=(uint8_t)(c>>24);h[13]=(uint8_t)(c>>16);h[14]=(uint8_t)(c>>8);h[15]=(uint8_t)c;
    int ok=fwrite(h,1,sizeof h,f)==sizeof h && fwrite(b->p,1,b->n,f)==b->n && fflush(f)==0;
    if(fclose(f)!=0)ok=0;
    if(!ok)fprintf(stderr,"bwcc: failed writing package\n");
    return ok;
}

int main(int argc, char **argv) {
    if(argc==2 && (!strcmp(argv[1],"--version")||!strcmp(argv[1],"-V"))){puts("BW Site Compiler 0.2.0 (C-style syntax)");return 0;}
    if(argc!=4 || strcmp(argv[2],"-o")){fprintf(stderr,"Usage: bwcc source.bw -o site.bwsite\n       bwcc --version\n");return 2;}
    char *src=NULL;
    if(!readfile(argv[1],&src))return 1;
    Buffer ir={0};
    int ok=compile_source(src,argv[1],&ir);
    free(src);
    if(ok)ok=writepkg(argv[3],&ir);
    if(ok)printf("BWCC: compiled %s -> %s (%zu-byte BW site package)\n",argv[1],argv[3],ir.n+16);
    free(ir.p);
    return ok?0:1;
}