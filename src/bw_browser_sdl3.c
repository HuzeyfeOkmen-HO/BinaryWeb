#include <SDL3/SDL.h>
#include <bw/browser.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#ifdef HAVE_SDL3_TTF
#include <SDL3_ttf/SDL_ttf.h>
static TTF_Font *g_font = NULL, *g_font_small = NULL, *g_font_big = NULL;
#endif

static SDL_Color hexcolor(const char *hex, SDL_Color fb) {
    if (!hex || hex[0] != '#' || strlen(hex) < 7) return fb;
    char buf[8]; memcpy(buf, hex+1, 6); buf[6] = 0;
    long v = strtol(buf, NULL, 16);
    return (SDL_Color){ (Uint8)(v>>16), (Uint8)(v>>8), (Uint8)v, 255 };
}

static void fill_circle(SDL_Renderer *r, float cx, float cy, float rad) {
    for (float dy = -rad; dy <= rad; dy += 1.0f) {
        float dx = sqrtf(rad*rad - dy*dy);
        if (dx > 0) SDL_RenderLine(r, cx - dx, cy + dy, cx + dx, cy + dy);
    }
}

/* Render an anti-aliased rounded rectangle into a cached texture (4x supersampled). */
static SDL_Texture *make_rounded_tex(SDL_Renderer *r, int w, int h, float rad, SDL_Color c) {
    const int SS = 8;
    int W = w * SS, H = h * SS;
    SDL_Surface *sf = SDL_CreateSurface(W, H, SDL_PIXELFORMAT_RGBA32);
    if (!sf) return NULL;
    SDL_memset(sf->pixels, 0, (size_t)sf->pitch * H);
    Uint8 *px = sf->pixels;
    int stride = sf->pitch;
    float r2 = rad * SS;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            /* signed distance to rounded-rect */
            float qx = fabsf(x + 0.5f - W/2.0f) - (W/2.0f - r2);
            float qy = fabsf(y + 0.5f - H/2.0f) - (H/2.0f - r2);
            float ax = qx > 0 ? qx : 0, ay = qy > 0 ? qy : 0;
            float dist = sqrtf(ax*ax + ay*ay) + fminf(fmaxf(qx, qy), 0) - r2;
            float alpha = fmaxf(fminf(0.5f - dist, 1.0f), 0.0f);
            Uint8 *p = px + y * stride + x * 4;
            p[0] = c.r; p[1] = c.g; p[2] = c.b; p[3] = (Uint8)(c.a * alpha);
        }
    }
    SDL_Texture *tex = SDL_CreateTextureFromSurface(r, sf);
    SDL_SetTextureScaleMode(tex, SDL_SCALEMODE_LINEAR);
    SDL_DestroySurface(sf);
    return tex;
}

/* ---- rounded-rect texture cache (render once, reuse) ---- */
#define CACHE_MAX 128
typedef struct { int w, h, rad; SDL_Color c; SDL_Texture *tex; } CacheEnt;
static CacheEnt g_cache[CACHE_MAX];
static int g_cache_n = 0;

static SDL_Texture *cached_rounded(SDL_Renderer *r, int w, int h, float rad, SDL_Color c) {
    for (int i = 0; i < g_cache_n; i++) {
        if (g_cache[i].w==w && g_cache[i].h==h && g_cache[i].rad==(int)rad &&
            g_cache[i].c.r==c.r && g_cache[i].c.g==c.g && g_cache[i].c.b==c.b && g_cache[i].c.a==c.a)
            return g_cache[i].tex;
    }
    SDL_Texture *t = make_rounded_tex(r, w, h, rad, c);
    if (t && g_cache_n < CACHE_MAX) {
        g_cache[g_cache_n++] = (CacheEnt){ w, h, (int)rad, c, t };
    }
    return t;
}

static void rounded_rect(SDL_Renderer *r, SDL_FRect rc, float rad, SDL_Color c) {
    SDL_Texture *tex = cached_rounded(r, (int)rc.w, (int)rc.h, rad, c);
    if (tex) SDL_RenderTexture(r, tex, NULL, &rc);
}

/* vertical gradient background */
static void gradient_bg(SDL_Renderer *r, SDL_Color top, SDL_Color bot) {
    for (float y = 0; y < 720; y += 1.0f) {
        float t = y / 720.0f;
        SDL_Color c = { (Uint8)(top.r+(bot.r-top.r)*t), (Uint8)(top.g+(bot.g-top.g)*t), (Uint8)(top.b+(bot.b-top.b)*t), 255 };
        SDL_SetRenderDrawColor(r, c.r, c.g, c.b, 255);
        SDL_RenderLine(r, 0, y, 1280, y);
    }
}

/* soft drop shadow behind a rounded rect */
static void shadow(SDL_Renderer *r, SDL_FRect rc, float rad) {
    for (int i = 4; i >= 1; i--) {
        SDL_Color sc = {0,0,0,(Uint8)(30 - i*5)};
        rounded_rect(r, (SDL_FRect){rc.x - i, rc.y - i + 4, rc.w + 2*i, rc.h + 2*i}, rad + i, sc);
    }
}

static void draw_text(SDL_Renderer *r, const char *s, float x, float y, int size, SDL_Color c) {
#ifdef HAVE_SDL3_TTF
    TTF_Font *f = (size >= 28) ? g_font_big : (size <= 18 ? g_font_small : g_font);
    if (f && s && *s) {
        SDL_Surface *surf = TTF_RenderText_Blended(f, s, (size_t)strlen(s), c);
        if (surf) {
            SDL_Texture *tex = SDL_CreateTextureFromSurface(r, surf);
            if (tex) {
                float w, h; SDL_GetTextureSize(tex, &w, &h);
                SDL_RenderTexture(r, tex, NULL, &(SDL_FRect){ x, y, w, h });
                SDL_DestroyTexture(tex);
            }
            SDL_DestroySurface(surf);
            return;
        }
    }
#else
    (void)r; (void)s; (void)x; (void)y; (void)size; (void)c;
#endif
}

typedef struct { SDL_FRect rect; char route[256]; int is_button; } Hit;

#define MAX_TABS 16
typedef struct { BwSite *site; char title[256]; } Tab;

int main(int argc, char **argv) {
    char err[256];
    Tab tabs[MAX_TABS];
    int tab_count = 0, active = 0;
    memset(tabs, 0, sizeof tabs);
    char pending[512] = "";
    if (argc >= 2) snprintf(pending, sizeof pending, "%s", argv[1]);
    bool bench = argc >= 2 && strcmp(argv[1], "--bench") == 0;
    if (bench) { pending[0] = 0; }

    if (!SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "SDL_Init: %s\n", SDL_GetError()); return 1; }
    SDL_Window *w = SDL_CreateWindow("BinaryWeb Browser", 1280, 720, SDL_WINDOW_RESIZABLE);
    SDL_Renderer *r = SDL_CreateRenderer(w, NULL);
    SDL_SetRenderVSync(r, 1);

#ifdef HAVE_SDL3_TTF
    if (!TTF_Init()) { fprintf(stderr, "TTF_Init failed\n"); }
    else {
        g_font = TTF_OpenFont("/usr/share/fonts/liberation-sans-fonts/LiberationSans-Regular.ttf", 24);
        if (!g_font) g_font = TTF_OpenFont("/usr/share/fonts/gnu-free/FreeSans.ttf", 24);
        g_font_small = TTF_OpenFont("/usr/share/fonts/liberation-sans-fonts/LiberationSans-Regular.ttf", 15);
        g_font_big = TTF_OpenFont("/usr/share/fonts/liberation-sans-fonts/LiberationSans-Regular.ttf", 32);
    }
#endif

    SDL_Color bg = {18,18,24,255}, surface = {32,33,42,255}, fg = {235,238,245,255}, accent = {0,150,255,255};

    bool running = true;
    double slide = 0.0; int slide_dir = 1;
    Hit hits[128]; int hit_count = 0;
    const float TABBAR = 40.0f, TOOLBAR = 52.0f;
    char address[512] = ""; bool address_focus = false;
    float mx = 0, my = 0;
    Uint64 bench_start = 0; int bench_frames = 0;

    while (running) {
        if (bench && bench_frames == 0) bench_start = SDL_GetTicks();
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT) running = false;
            if (e.type == SDL_EVENT_KEY_DOWN) {
                if (e.key.key == SDLK_ESCAPE) running = false;
                if (address_focus && e.key.key == SDLK_BACKSPACE) { size_t l = strlen(address); if (l) address[l-1] = 0; }
                if (address_focus && e.key.key == SDLK_RETURN) {
                    if (active < tab_count && tabs[active].site && bw_site_navigate(tabs[active].site, address)) { slide = 0; slide_dir = 1; }
                    address_focus = false;
                }
            }
            if (e.type == SDL_EVENT_TEXT_INPUT && address_focus) {
                size_t l = strlen(address);
                if (l + strlen(e.text.text) < sizeof address) strcat(address, e.text.text);
            }
            if (e.type == SDL_EVENT_MOUSE_MOTION) { mx = e.motion.x; my = e.motion.y; }
            if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT) {
                for (int i = 0; i < hit_count; i++) {
                    if (e.button.x >= hits[i].rect.x && e.button.x <= hits[i].rect.x+hits[i].rect.w &&
                        e.button.y >= hits[i].rect.y && e.button.y <= hits[i].rect.y+hits[i].rect.h) {
                        char c = hits[i].route[0];
                        if (hits[i].is_button && active < tab_count) {
                            if (bw_site_navigate(tabs[active].site, hits[i].route)) { slide = 0; slide_dir = 1; }
                        } else if (c == 'B' && active < tab_count) {
                            if (bw_site_go_back(tabs[active].site)) { slide = 0; slide_dir = -1; }
                        } else if (c == 'F' && active < tab_count) {
                            if (bw_site_go_forward(tabs[active].site)) { slide = 0; slide_dir = 1; }
                        } else if (c == 'A') {
                            address_focus = true;
                        } else if (c == 'T') {
                            active = atoi(hits[i].route + 1);
                            slide = 0; slide_dir = 1;
                        } else if (c == 'N' || c == 'O') {
                            char cmd[1024];
                            snprintf(cmd, sizeof cmd, "zenity --file-selection --file-filter='*.bwsite' 2>/dev/null");
                            FILE *fp = popen(cmd, "r");
                            if (fp) {
                                if (fgets(pending, sizeof pending, fp)) {
                                    size_t l = strlen(pending);
                                    if (l && pending[l-1] == '\n') pending[l-1] = 0;
                                    if (pending[0] && tab_count < MAX_TABS) {
                                        BwSite *ns = bw_site_open(pending, err, sizeof err);
                                        if (ns) {
                                            tabs[tab_count].site = ns;
                                            snprintf(tabs[tab_count].title, sizeof tabs[tab_count].title, "%s", bw_site_title(ns));
                                            active = tab_count++;
                                            slide = 0; slide_dir = 1;
                                        } else { fprintf(stderr, "bw-browser: %s\n", err); }
                                    }
                                }
                                pclose(fp);
                            }
                        }
                        break;
                    }
                }
            }
        }

        if (slide < 1.0) { slide += 0.08; if (slide > 1.0) slide = 1.0; }
        double offset = (1.0 - slide) * 120.0 * slide_dir;

        SDL_SetRenderDrawColor(r, bg.r, bg.g, bg.b, 255);
        SDL_RenderClear(r);
        gradient_bg(r, bg, (SDL_Color){ (Uint8)(bg.r+8), (Uint8)(bg.g+8), (Uint8)(bg.b+12), 255 });

        /* ---- tab bar (shrinks as tabs grow) ---- */
        hit_count = 0;
        SDL_SetRenderDrawColor(r, surface.r, surface.g, surface.b, 255);
        SDL_RenderFillRect(r, &(SDL_FRect){0,0,9999,TABBAR});
        float tabw = (tab_count > 0) ? (1100.0f / (tab_count + 1)) : 200.0f;
        if (tabw < 60) tabw = 60;
        for (int t = 0; t < tab_count; t++) {
            float tx = 10 + t * tabw;
            SDL_Color tc = (t == active) ? bg : surface;
            SDL_SetRenderDrawColor(r, tc.r, tc.g, tc.b, 255);
            rounded_rect(r, (SDL_FRect){tx,6,tabw-6,28}, 8, tc);
            draw_text(r, tabs[t].title, tx+12, 11, 15, fg);
            char route[16]; snprintf(route, sizeof route, "T%d", t);
            strcpy(hits[hit_count].route, route); hits[hit_count].rect = (SDL_FRect){tx,6,tabw-6,28}; hits[hit_count].is_button = 0; hit_count++;
        }
        /* + button */
        float px = 10 + tab_count * tabw;
        SDL_SetRenderDrawColor(r, accent.r, accent.g, accent.b, 255);
        rounded_rect(r, (SDL_FRect){px,6,28,28}, 8, accent);
        draw_text(r, "+", px+9, 10, 16, (SDL_Color){255,255,255,255});
        hits[hit_count++] = (Hit){{px,6,28,28}, "N", 0};

        /* ---- toolbar ---- */
        SDL_SetRenderDrawColor(r, surface.r, surface.g, surface.b, 255);
        SDL_RenderFillRect(r, &(SDL_FRect){0,TABBAR,9999,TOOLBAR});
        float ty = TABBAR + 9;
        SDL_SetRenderDrawColor(r, accent.r, accent.g, accent.b, 255);
        rounded_rect(r, (SDL_FRect){10,ty,34,34}, 10, accent);
        draw_text(r, "<", 20, ty+7, 18, (SDL_Color){255,255,255,255});
        hits[hit_count++] = (Hit){{10,ty,34,34}, "B", 0};
        rounded_rect(r, (SDL_FRect){50,ty,34,34}, 10, accent);
        draw_text(r, ">", 60, ty+7, 18, (SDL_Color){255,255,255,255});
        hits[hit_count++] = (Hit){{50,ty,34,34}, "F", 0};
        SDL_SetRenderDrawColor(r, bg.r, bg.g, bg.b, 255);
        rounded_rect(r, (SDL_FRect){92,ty,1000,34}, 10, bg);
        if (address_focus) { SDL_SetRenderDrawColor(r, accent.r, accent.g, accent.b, 255); SDL_RenderRect(r, &(SDL_FRect){92,ty,1000,34}); }
        const char *route_str = (active < tab_count && tabs[active].site) ? bw_site_route(tabs[active].site) : "";
        draw_text(r, address[0] ? address : (route_str[0] ? route_str : "Search or enter address"), 104, ty+8, 16, fg);
        hits[hit_count++] = (Hit){{92,ty,1000,34}, "A", 0};

        float content_top = TABBAR + TOOLBAR;
        BwSite *cur = (active < tab_count) ? tabs[active].site : NULL;

        if (!cur) {
            draw_text(r, "BinaryWeb Browser", 60, content_top + 60, 32, fg);
            draw_text(r, "A native, binary web browser.", 60, content_top + 110, 18, fg);
            SDL_SetRenderDrawColor(r, accent.r, accent.g, accent.b, 255);
            rounded_rect(r, (SDL_FRect){60,content_top+160,180,46}, 12, accent);
            draw_text(r, "Open File...", 84, content_top+172, 16, (SDL_Color){255,255,255,255});
            hits[hit_count++] = (Hit){{60,content_top+160,180,46}, "O", 0};
        } else {
            size_t bc = bw_site_current_block_count(cur);
            float y = content_top + 30.0f + (float)offset;
            for (size_t i = 0; i < bc; i++) {
                BwBlock b = bw_site_current_block(cur, i);
                switch (b.kind) {
                    case BW_BLOCK_SECTION: y += 10; break;
                    case BW_BLOCK_HEADING:
                    case BW_BLOCK_PAGE_TITLE: draw_text(r, b.text?b.text:"", 40, y, 30, fg); y += 50; break;
                    case BW_BLOCK_TEXT:
                    case BW_BLOCK_EYEBROW: draw_text(r, b.text?b.text:"", 60, y, 18, fg); y += 28; break;
                    case BW_BLOCK_ANIM: break;
                    case BW_BLOCK_BUTTON:
                        { SDL_FRect btn = {60, y, 180, 40};
                          bool hover = mx>=btn.x&&mx<=btn.x+btn.w&&my>=btn.y&&my<=btn.y+btn.h;
                          shadow(r, btn, 10);
                          SDL_Color bc = hover ? (SDL_Color){ (Uint8)(accent.r+40>255?255:accent.r+40), (Uint8)(accent.g+40>255?255:accent.g+40), (Uint8)(accent.b+40>255?255:accent.b+40), 255 } : accent;
                          rounded_rect(r, btn, 10, bc);
                          draw_text(r, b.text?b.text:"", 76, y+9, 16, (SDL_Color){255,255,255,255});
                          if (hit_count < 128) { hits[hit_count].rect = btn; snprintf(hits[hit_count].route, sizeof hits[hit_count].route, "%s", b.extra?b.extra:"/"); hits[hit_count].is_button = 1; hit_count++; }
                          y += 50; }
                        break;
                    case BW_BLOCK_CARD:
                        { SDL_FRect card = {60, y, 500, 80};
                          bool hover = mx>=card.x&&mx<=card.x+card.w&&my>=card.y&&my<=card.y+card.h;
                          shadow(r, card, 12);
                          SDL_Color cc = hover ? (SDL_Color){ (Uint8)(surface.r+18), (Uint8)(surface.g+18), (Uint8)(surface.b+22), 255 } : surface;
                          rounded_rect(r, card, 12, cc);
                          /* accent left bar */
                          SDL_SetRenderDrawColor(r, accent.r, accent.g, accent.b, 255);
                          rounded_rect(r, (SDL_FRect){card.x, card.y+10, 6, card.h-20}, 3, accent);
                          draw_text(r, b.text?b.text:"", 80, y+14, 18, fg); y += 90; }
                        break;
                    case BW_BLOCK_RSS: draw_text(r, b.text?b.text:"[RSS]", 60, y, 16, accent); y += 26; break;
                }
            }
        }

        SDL_RenderPresent(r);
        if (bench) {
            bench_frames++;
            if (bench_frames >= 600) {
                double secs = (SDL_GetTicks() - bench_start) / 1000.0;
                printf("BENCH: %d frames in %.2fs = %.1f FPS\n", bench_frames, secs, bench_frames/secs);
                running = false;
            }
        }
    }

    for (int t = 0; t < tab_count; t++) if (tabs[t].site) bw_site_close(tabs[t].site);
    SDL_DestroyRenderer(r);
    SDL_DestroyWindow(w);
    SDL_Quit();
    return 0;
}