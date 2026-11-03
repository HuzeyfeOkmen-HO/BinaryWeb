#define _POSIX_C_SOURCE 200809L
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define SOURCE_CAP 65536u
#define MAX_ITEMS 2048u
#define MAX_BUTTONS 64u
#define HEADER_SIZE 16u

typedef struct { uint8_t op; char *a; char *b; } Item;
typedef struct { Item items[MAX_ITEMS]; size_t count; char site_name[256]; char route[256]; char background[32]; char surface[32]; char foreground[32]; char muted[32]; char accent[32]; } Site;
typedef struct { SDL_FRect rect; char route[256]; } Hit;
static Hit hits[MAX_BUTTONS]; static size_t hit_count;
static SDL_Window *window; static SDL_Renderer *renderer; static TTF_Font *font; static TTF_Font *small_font;
static SDL_Color color(unsigned r,unsigned g,unsigned b){return (SDL_Color){(Uint8)r,(Uint8)g,(Uint8)b,255};}
static SDL_Color hex_color(const char *s, SDL_Color fallback){unsigned r,g,b;if(!s||s[0]!='#'||strlen(s)!=7||sscanf(s+1,"%2x%2x%2x",&r,&g,&b)!=3)return fallback;return color(r,g,b);}
static void fill(float x,float y,float w,float h,SDL_Color c){SDL_SetRenderDrawColor(renderer,c.r,c.g,c.b,c.a);SDL_FRect r={x,y,w,h};SDL_RenderFillRect(renderer,&r);}
static void outline(float x,float y,float w,float h,SDL_Color c){SDL_SetRenderDrawColor(renderer,c.r,c.g,c.b,c.a);SDL_FRect r={x,y,w,h};SDL_RenderRect(renderer,&r);}
static void text_at(TTF_Font *f,const char *s,float x,float y,SDL_Color c){if(!s||!*s)return;SDL_Surface *surf=TTF_RenderText_Blended(f,s,0,c);if(!surf)return;SDL_Texture *tex=SDL_CreateTextureFromSurface(renderer,surf);if(tex){SDL_FRect d={x,y,(float)surf->w,(float)surf->h};SDL_RenderTexture(renderer,tex,NULL,&d);SDL_DestroyTexture(tex);}SDL_DestroySurface(surf);}
static int measure(TTF_Font *f,const char*s){int w=0,h=0;if(s)TTF_GetStringSize(f,s,0,&w,&h);return w;}
static void free_site(Site *s){for(size_t i=0;i<s->count;i++){free(s->items[i].a);free(s->items[i].b);}memset(s,0,sizeof(*s));}
static uint32_t crc32_simple(const uint8_t*p,size_t n){uint32_t c=0xffffffffu;for(size_t i=0;i<n;i++){c^=p[i];for(int j=0;j<8;j++)c=(c>>1)^(0xedb88320u&((uint32_t)-(int32_t)(c&1)));}return ~c;}
static uint32_t read_u32(const uint8_t*p){return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];}
static int read_str(const uint8_t*p,size_t n,size_t*at,char**out){if(*at+2>n)return 0;size_t z=((size_t)p[*at]<<8)|p[*at+1];*at+=2;if(z>n-*at)return 0;char*q=malloc(z+1);if(!q)return 0;memcpy(q,p+*at,z);q[z]=0;*at+=z;*out=q;return 1;}
static int load_site(const char*path,Site*s){FILE*f=fopen(path,"rb");if(!f){fprintf(stderr,"BW: cannot open package '%s': %s\n",path,strerror(errno));return 0;}if(fseek(f,0,SEEK_END)!=0){fclose(f);return 0;}long z=ftell(f);if(z<16||z>16*1024*1024){fclose(f);fprintf(stderr,"BW: invalid package size\n");return 0;}rewind(f);uint8_t*data=malloc((size_t)z);if(!data){fclose(f);return 0;}int ok=fread(data,1,(size_t)z,f)==(size_t)z;fclose(f);if(!ok){free(data);return 0;}if(memcmp(data,"BWSITE\0\1",8)!=0||read_u32(data+8)!=(uint32_t)((size_t)z-16)||read_u32(data+12)!=crc32_simple(data+16,(size_t)z-16)){fprintf(stderr,"BW: package header, length or CRC is invalid\n");free(data);return 0;}size_t at=16,n=(size_t)z;memset(s,0,sizeof(*s));strcpy(s->background,"#070B14");strcpy(s->surface,"#0C1422");strcpy(s->foreground,"#F3F7FF");strcpy(s->muted,"#AAB8CC");strcpy(s->accent,"#48B8FF");strcpy(s->route,"/");while(at<n){uint8_t op=data[at++];if(op==255)continue;if(s->count>=MAX_ITEMS){ok=0;break;}Item it={.op=op,.a=NULL,.b=NULL};if(op==1){if(!read_str(data,n,&at,&it.a)||!read_str(data,n,&at,&it.b)){free(it.a);free(it.b);ok=0;break;}if(!strcmp(it.a,"background"))snprintf(s->background,sizeof s->background,"%s",it.b);else if(!strcmp(it.a,"surface"))snprintf(s->surface,sizeof s->surface,"%s",it.b);else if(!strcmp(it.a,"foreground"))snprintf(s->foreground,sizeof s->foreground,"%s",it.b);else if(!strcmp(it.a,"muted"))snprintf(s->muted,sizeof s->muted,"%s",it.b);else if(!strcmp(it.a,"accent"))snprintf(s->accent,sizeof s->accent,"%s",it.b);}else if(op==8){if(!read_str(data,n,&at,&it.a)||!read_str(data,n,&at,&it.b)){free(it.a);free(it.b);ok=0;break;}}else if(op==2||op==3||op==4||op==5||op==6||op==7||op==9||op==10){if(!read_str(data,n,&at,&it.a)){free(it.a);ok=0;break;}if(op==10)snprintf(s->site_name,sizeof s->site_name,"%s",it.a);}else{fprintf(stderr,"BW: unknown opcode %u\n",op);ok=0;break;}s->items[s->count++]=it;}free(data);if(!ok){free_site(s);fprintf(stderr,"BW: malformed site bytecode\n");return 0;}return 1;}
static int route_exists(const Site*s,const char*route){for(size_t i=0;i<s->count;i++)if(s->items[i].op==2&&s->items[i].a&&!strcmp(s->items[i].a,route))return 1;return 0;}
static void add_hit(float x,float y,float w,float h,const char*route){if(hit_count>=MAX_BUTTONS)return;hits[hit_count].rect=(SDL_FRect){x,y,w,h};snprintf(hits[hit_count].route,sizeof hits[hit_count].route,"%s",route);hit_count++;}
static void draw_site(Site*s,SDL_FRect viewport){SDL_Color bg=hex_color(s->background,color(7,11,20)),panel=hex_color(s->surface,color(12,20,34)),fg=hex_color(s->foreground,color(243,247,255)),muted=hex_color(s->muted,color(170,184,204)),accent=hex_color(s->accent,color(72,184,255));fill(viewport.x,viewport.y,viewport.w,viewport.h,bg);float pad=28, x=viewport.x+pad, y=viewport.y+pad;float maxw=viewport.w-2*pad;
 fill(x,y,maxw,54,panel);fill(x+14,y+13,28,28,accent);text_at(font,"BW",x+17,y+18,color(7,11,20));text_at(font,s->site_name[0]?s->site_name:"BINARY WEB",x+54,y+17,fg);text_at(small_font,"LANGUAGE  /  COMPILER  /  BROWSER",x+54,y+37,muted);y+=72;
 int page_start=-1;for(size_t i=0;i<s->count;i++)if(s->items[i].op==2&&s->items[i].a&&!strcmp(s->items[i].a,s->route)){page_start=(int)i;break;}if(page_start<0){snprintf(s->route,sizeof s->route,"/");for(size_t i=0;i<s->count;i++)if(s->items[i].op==2&&s->items[i].a&&!strcmp(s->items[i].a,"/")){page_start=(int)i;break;}}
 if(page_start<0){text_at(font,"No page for this route",x,y,fg);return;}bool in_section=false;float section_y=y,section_h=0;for(size_t i=(size_t)page_start+1;i<s->count;i++){Item*it=&s->items[i];if(it->op==2)break;if(it->op==3){if(in_section&&section_h>0){fill(x,section_y,maxw,section_h,panel);outline(x,section_y,maxw,section_h,color(28,53,84));}in_section=true;section_y=y;section_h=0;y+=8;continue;}if(it->op==10||it->op==1||it->op==255)continue;if(it->op==4){text_at(font,it->a,x,y,fg);y+=32;section_h+=32;}else if(it->op==5){text_at(small_font,it->a,x,y,accent);y+=22;section_h+=22;}else if(it->op==6){text_at(font,it->a,x,y,accent);y+=38;section_h+=38;}else if(it->op==7){text_at(small_font,it->a,x,y,muted);y+=25;section_h+=25;}else if(it->op==9){float cardw=(maxw-20)/2;fill(x,y,cardw,66,color(13,27,45));outline(x,y,cardw,66,color(29,53,84));text_at(small_font,it->a,x+12,y+12,fg);y+=76;section_h+=76;}else if(it->op==8){int bw=measure(small_font,it->a)+34;if(bw<110)bw=110;fill(x,y,bw,36,accent);text_at(small_font,it->a,x+16,y+10,color(7,11,20));if(route_exists(s,it->b))add_hit(x,y,(float)bw,36,it->b);x+=(float)bw+10;if(x>viewport.x+viewport.w-pad-130){x=viewport.x+pad;y+=46;section_h+=46;}}if(y>viewport.y+viewport.h-70)break;}(void)in_section;(void)section_y;(void)section_h; }
static char source[SOURCE_CAP];static size_t source_len,source_cursor;static char source_path[1024]="examples/binary-web.bw";static char package_path[1024]="build/studio-preview.bwsite";static Site site;static bool site_loaded;static char status[512]="Ready — Ctrl+S save · F5 compile";static int scroll_line;static int scroll_col;static char compiler_path[1024]="./build/bwcc";static char abs_source_path[PATH_MAX]="";static char abs_package_path[PATH_MAX]="";static char abs_compiler_path[PATH_MAX]="";

static void to_absolute(const char *rel, char *abs, size_t size){
    if(!rel||!abs||size==0)return;
    if(rel[0]=='/'){
        snprintf(abs,size,"%s",rel);
    }else{
        char cwd[PATH_MAX];
        if(getcwd(cwd,sizeof(cwd))!=NULL){
            size_t cwd_len=strlen(cwd);
            size_t rel_len=strlen(rel);
            if(cwd_len+1+rel_len<size){
                snprintf(abs,size,"%s/%s",cwd,rel);
            }else{
                snprintf(abs,size,"%s",rel);
            }
        }else{
            snprintf(abs,size,"%s",rel);
        }
    }
}
static int load_source(const char*path){FILE*f=fopen(path,"rb");if(!f){snprintf(status,sizeof status,"Cannot open source: %s",strerror(errno));return 0;}size_t n=fread(source,1,sizeof(source)-1,f);int extra=fgetc(f);fclose(f);if(extra!=EOF){snprintf(status,sizeof status,"Source exceeds 64 KiB limit");return 0;}source[n]=0;source_len=n;source_cursor=n;return 1;}
static int save_source(void){FILE*f=fopen(abs_source_path,"wb");if(!f){snprintf(status,sizeof status,"Save failed: %s",strerror(errno));return 0;}int ok=fwrite(source,1,source_len,f)==source_len&&fclose(f)==0;if(!ok){snprintf(status,sizeof status,"Save failed");return 0;}snprintf(status,sizeof status,"Saved %.350s",abs_source_path);return 1;}
static int compile_source(void){if(!save_source())return 0;
 if(access(abs_compiler_path,X_OK)!=0){snprintf(status,sizeof status,"Compiler not found: %.350s",abs_compiler_path);return 0;}
 int stderr_pipe[2],stdout_pipe[2];
 if(pipe(stderr_pipe)!=0||pipe(stdout_pipe)!=0){snprintf(status,sizeof status,"Cannot capture compiler output: %s",strerror(errno));return 0;}
 pid_t pid=fork();
 if(pid==0){
  close(stderr_pipe[0]);close(stdout_pipe[0]);
  dup2(stderr_pipe[1],STDERR_FILENO);dup2(stdout_pipe[1],STDOUT_FILENO);
  close(stderr_pipe[1]);close(stdout_pipe[1]);
  execl(abs_compiler_path,abs_compiler_path,abs_source_path,"-o",abs_package_path,(char*)NULL);
  _exit(127);
 }
 close(stderr_pipe[1]);close(stdout_pipe[1]);
 if(pid<0){close(stderr_pipe[0]);close(stdout_pipe[0]);snprintf(status,sizeof status,"Cannot start compiler: %s",strerror(errno));return 0;}
 char diagnostics[512]={0};
 ssize_t got=read(stderr_pipe[0],diagnostics,sizeof diagnostics-1);
 close(stderr_pipe[0]);close(stdout_pipe[0]);
 int st=0;waitpid(pid,&st,0);
 if(!WIFEXITED(st)||WEXITSTATUS(st)!=0){
  if(got>0){while(got>0&&(diagnostics[got-1]=='\n'||diagnostics[got-1]=='\r'))diagnostics[--got]=0;snprintf(status,sizeof status,"Build failed: %.400s",diagnostics);}
  else snprintf(status,sizeof status,"Build failed (exit status %d)",WIFEXITED(st)?WEXITSTATUS(st):-1);
  return 0;
 }
 free_site(&site);site_loaded=load_site(abs_package_path,&site)!=0;
 if(site_loaded)snprintf(status,sizeof status,"Build successful · %.350s",abs_package_path);
 else snprintf(status,sizeof status,"Preview load failed: %.350s",abs_package_path);
 return site_loaded;
}
static void insert_text(const char*s){size_t n=strlen(s);if(n>SOURCE_CAP-1-source_len)return;memmove(source+source_cursor+n,source+source_cursor,source_len-source_cursor+1);memcpy(source+source_cursor,s,n);source_cursor+=n;source_len+=n;}
static void delete_previous(void){if(!source_cursor)return;size_t p=source_cursor-1;while(p>0&&((unsigned char)source[p]&0xC0)==0x80)p--;memmove(source+p,source+source_cursor,source_len-source_cursor+1);source_len-=source_cursor-p;source_cursor=p;}
static void update_caret_follow(void){
 int col=0;for(size_t i=0;i<source_cursor;i++){if(source[i]=='\n')col=0;else col++;}
 if(col-scroll_col>80)scroll_col=col-80;
 if(col<scroll_col)scroll_col=col;
}
static void draw_editor(float x,float y,float w,float h){
 fill(x,y,w,h,color(9,14,24));outline(x,y,w,h,color(29,53,84));fill(x,y,w,34,color(15,25,40));
 text_at(small_font,abs_source_path[0]?abs_source_path:"SOURCE",x+12,y+10,color(72,184,255));
 float lineh=19;size_t start=0;int line=0;int max_cols=(int)(w-72)/8;
 for(size_t i=0;i<source_len;i++)if(source[i]=='\n'||i+1==source_len){
  if(line>=scroll_line){
   char buf[2048];size_t len=i-start;if(len>sizeof(buf)-1)len=sizeof(buf)-1;memcpy(buf,source+start,len);buf[len]=0;
   char num[16];snprintf(num,sizeof num,"%03d",line+1);
   text_at(small_font,num,x+10,y+44+(line-scroll_line)*lineh,color(78,102,130));
   int disp_start=scroll_col;size_t disp_len=strlen(buf);
   if(disp_start>=(int)disp_len)disp_start=(int)disp_len;
   char*draw_buf=buf+disp_start;size_t draw_len=disp_len-(size_t)disp_start;
   if((int)draw_len>max_cols)draw_len=(size_t)max_cols;
   char clip_buf[256];if(draw_len>sizeof(clip_buf)-1)draw_len=sizeof(clip_buf)-1;memcpy(clip_buf,draw_buf,draw_len);clip_buf[draw_len]=0;
   text_at(small_font,clip_buf,x+52,y+44+(line-scroll_line)*lineh,color(207,220,237));
  }
  line++;start=i+1;if(y+44+(line-scroll_line)*lineh>y+h-20)break;
 }
 (void)start;
}
static const char*font_paths[]={"/usr/share/fonts/TTF/Inter-Regular.ttf","/usr/share/fonts/TTF/DejaVuSans.ttf","/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf","/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf",NULL};
static TTF_Font*open_font(int pts){for(size_t i=0;font_paths[i];i++){TTF_Font*f=TTF_OpenFont(font_paths[i],(float)pts);if(f)return f;}return NULL;}
int main(int argc,char**argv){
#ifdef BW_STUDIO
 if(argc>1)snprintf(source_path,sizeof source_path,"%s",argv[1]);
 if(argc>2)snprintf(compiler_path,sizeof compiler_path,"%s",argv[2]);
 to_absolute(source_path,abs_source_path,sizeof abs_source_path);
 to_absolute(package_path,abs_package_path,sizeof abs_package_path);
 to_absolute(compiler_path,abs_compiler_path,sizeof abs_compiler_path);
 if(!load_source(abs_source_path)){fprintf(stderr,"BW Studio: %s\n",status);return 1;}
 snprintf(status,sizeof status,"SOURCE: %.450s",abs_source_path);
#else
 if(argc<2||argc>3){fprintf(stderr,"Usage: bw-browser site.bwsite [route]\n");return 2;}if(!load_site(argv[1],&site))return 1;site_loaded=true;if(argc==3)snprintf(site.route,sizeof site.route,"%s",argv[2]);
#endif
 if(!SDL_Init(SDL_INIT_VIDEO)){fprintf(stderr,"SDL init: %s\n",SDL_GetError());return 1;}if(!TTF_Init()){fprintf(stderr,"SDL_ttf init: %s\n",SDL_GetError());SDL_Quit();return 1;}font=open_font(20);small_font=open_font(14);if(!font||!small_font){fprintf(stderr,"No usable TTF font found. Install DejaVu Sans or Inter.\n");return 1;}if(!SDL_CreateWindowAndRenderer(
#ifdef BW_STUDIO
 "Binary Web Studio — Native C",
#else
 "Binary Web Browser — Native C",
#endif
#ifdef BW_STUDIO
 1440,900,SDL_WINDOW_RESIZABLE,
#else
 1280,820,SDL_WINDOW_RESIZABLE,
#endif
 &window,&renderer)){fprintf(stderr,"SDL window: %s\n",SDL_GetError());return 1;}SDL_StartTextInput(window);bool running=true;while(running){SDL_Event e;while(SDL_PollEvent(&e)){if(e.type==SDL_EVENT_QUIT)running=false;
#ifdef BW_STUDIO
 if(e.type==SDL_EVENT_TEXT_INPUT){insert_text(e.text.text);update_caret_follow();}
#endif
 if(e.type==SDL_EVENT_KEY_DOWN){SDL_Keymod mod=SDL_GetModState();if(e.key.key==SDLK_ESCAPE)running=false;
#ifdef BW_STUDIO
 if((mod&SDL_KMOD_CTRL)&&e.key.key==SDLK_S){save_source();}else if(e.key.key==SDLK_F5)compile_source();else if(e.key.key==SDLK_BACKSPACE){delete_previous();update_caret_follow();}else if(e.key.key==SDLK_RETURN){insert_text("\n");update_caret_follow();}else if(e.key.key==SDLK_LEFT&&source_cursor)source_cursor--;else if(e.key.key==SDLK_RIGHT&&source_cursor<source_len)source_cursor++;else if(e.key.key==SDLK_UP)scroll_line=scroll_line>0?scroll_line-1:0;else if(e.key.key==SDLK_DOWN)scroll_line++;
#else
 if(e.key.key==SDLK_BACKSPACE){snprintf(site.route,sizeof site.route,"/");}
#endif
 }if(e.type==SDL_EVENT_MOUSE_BUTTON_DOWN&&e.button.button==SDL_BUTTON_LEFT){for(size_t i=0;i<hit_count;i++)if(e.button.x>=hits[i].rect.x&&e.button.x<=hits[i].rect.x+hits[i].rect.w&&e.button.y>=hits[i].rect.y&&e.button.y<=hits[i].rect.y+hits[i].rect.h)snprintf(site.route,sizeof site.route,"%s",hits[i].route);}}
 int ww=0,hh=0;SDL_GetWindowSize(window,&ww,&hh);SDL_SetRenderDrawColor(renderer,7,11,20,255);SDL_RenderClear(renderer);hit_count=0;
#ifdef BW_STUDIO
 fill(0,0,(float)ww,58,color(10,17,29));text_at(font,"BINARY WEB STUDIO",22,16,color(243,247,255));text_at(small_font,"C23 TOOLCHAIN  ·  NATIVE PREVIEW",240,23,color(72,184,255));fill((float)ww-310,12,130,34,color(20,48,74));text_at(small_font,"F5  BUILD",(float)ww-284,22,color(72,184,255));fill((float)ww-166,12,144,34,color(20,48,74));text_at(small_font,"CTRL+S  SAVE",(float)ww-150,22,color(72,184,255));float leftw=(float)ww*0.48f;draw_editor(16,74,leftw-24,(float)hh-116);text_at(small_font,status,18,(float)hh-30,color(140,164,192));if(site_loaded)draw_site(&site,(SDL_FRect){leftw+8,74,(float)ww-leftw-24,(float)hh-116});else{fill(leftw+8,74,(float)ww-leftw-24,(float)hh-116,color(9,14,24));text_at(font,"Compile to preview your BW site",leftw+36,110,color(170,184,204));}
#else
 fill(0,0,(float)ww,64,color(10,17,29));fill(18,12,(float)ww-36,40,color(17,28,44));outline(18,12,(float)ww-36,40,color(34,59,89));text_at(small_font,"bw://",32,24,color(72,184,255));char url[512];snprintf(url,sizeof url,"%s%s",site.site_name[0]?"bw://bw.binaryweb.com":"bw://local",site.route);text_at(small_font,url,78,24,color(227,237,249));draw_site(&site,(SDL_FRect){0,72,(float)ww,(float)hh-72});
#endif
 SDL_RenderPresent(renderer);SDL_Delay(12);}SDL_StopTextInput(window);free_site(&site);TTF_CloseFont(font);TTF_CloseFont(small_font);TTF_Quit();SDL_DestroyRenderer(renderer);SDL_DestroyWindow(window);SDL_Quit();return 0;}
