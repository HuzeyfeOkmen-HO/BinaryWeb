#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

/*
 * BW Browser - Modern SDL3 UI with Desktop Theme Integration
 */

#include <bw/backend.h>
#include <bw/browser.h>
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/types.h>

/* Desktop theme detection */
typedef enum {
    THEME_AUTO,
    THEME_DARK,
    THEME_LIGHT
} ThemePreference;

typedef struct {
    SDL_Color background;
    SDL_Color surface;
    SDL_Color foreground;
    SDL_Color muted;
    SDL_Color accent;
    SDL_Color border;
    SDL_Color success;
    SDL_Color warning;
    SDL_Color error;
} ThemeColors;

static bool detect_dark_theme(void) {
    FILE *fp = popen("gsettings get org.gnome.desktop.interface color-scheme 2>/dev/null", "r");
    if (fp) {
        char output[64];
        if (fgets(output, sizeof(output), fp)) {
            pclose(fp);
            if (strstr(output, "dark") || strstr(output, "prefer-dark")) return true;
            if (strstr(output, "light") || strstr(output, "prefer-light")) return false;
        } else {
            pclose(fp);
        }
    }
    return true; /* Default to dark */
}

static void get_theme_colors(ThemeColors *colors, bool dark) {
    if (dark) {
        colors->background = (SDL_Color){ 18, 18, 28, 255 };
        colors->surface = (SDL_Color){ 24, 24, 38, 255 };
        colors->foreground = (SDL_Color){ 240, 240, 250, 255 };
        colors->muted = (SDL_Color){ 160, 160, 180, 255 };
        colors->accent = (SDL_Color){ 100, 180, 255, 255 };
        colors->border = (SDL_Color){ 60, 60, 80, 255 };
        colors->success = (SDL_Color){ 100, 200, 120, 255 };
        colors->warning = (SDL_Color){ 220, 180, 80, 255 };
        colors->error = (SDL_Color){ 220, 80, 80, 255 };
    } else {
        colors->background = (SDL_Color){ 250, 250, 255, 255 };
        colors->surface = (SDL_Color){ 240, 240, 250, 255 };
        colors->foreground = (SDL_Color){ 30, 30, 40, 255 };
        colors->muted = (SDL_Color){ 100, 100, 120, 255 };
        colors->accent = (SDL_Color){ 0, 100, 220, 255 };
        colors->border = (SDL_Color){ 200, 200, 220, 255 };
        colors->success = (SDL_Color){ 40, 160, 60, 255 };
        colors->warning = (SDL_Color){ 200, 140, 40, 255 };
        colors->error = (SDL_Color){ 200, 60, 60, 255 };
    }
}

#define MAX_URL_LENGTH 512
#define MAX_STATUS_LENGTH 256

typedef struct {
    SDL_Window *window;
    SDL_Renderer *renderer;
    TTF_Font *font_regular;
    TTF_Font *font_large;

    BwSite *site;
    char current_url[MAX_URL_LENGTH];
    char status[MAX_STATUS_LENGTH];
    bool is_loading;

    /* URL Input */
    char url_input[MAX_URL_LENGTH];
    bool url_input_active;
    int url_input_cursor;

    /* Theme */
    ThemeColors theme;
    ThemePreference theme_preference;
    bool use_dark_theme;
} BrowserApp;

static SDL_Color color_rgb(uint8_t r, uint8_t g, uint8_t b) {
    return (SDL_Color){ r, g, b, 255 };
}

static void fill_rect(SDL_Renderer *r, float x, float y, float w, float h, SDL_Color c) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    SDL_FRect rect = { x, y, w, h };
    SDL_RenderFillRect(r, &rect);
}

static void draw_rect(SDL_Renderer *r, float x, float y, float w, float h, SDL_Color c) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
    SDL_FRect rect = { x, y, w, h };
    SDL_RenderRect(r, &rect);
}

static void draw_text(SDL_Renderer *r, TTF_Font *font, const char *text,
                      float x, float y, SDL_Color c) {
    if (!text || !*text) return;
    SDL_Surface *surf = TTF_RenderText_Blended(font, text, 0, c);
    if (!surf) return;
    SDL_Texture *tex = SDL_CreateTextureFromSurface(r, surf);
    if (tex) {
        SDL_FRect dst = { x, y, (float)surf->w, (float)surf->h };
        SDL_RenderTexture(r, tex, NULL, &dst);
        SDL_DestroyTexture(tex);
    }
    SDL_DestroySurface(surf);
}

static int text_width(TTF_Font *font, const char *text) {
    int w = 0, h = 0;
    if (text) TTF_GetStringSize(font, text, 0, &w, &h);
    return w;
}

static const char* font_paths[] = {
    "/usr/share/fonts/TTF/Inter-Regular.ttf",
    "/usr/share/fonts/TTF/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    NULL
};

static TTF_Font* load_font(int size) {
    for (size_t i = 0; font_paths[i]; i++) {
        TTF_Font *f = TTF_OpenFont(font_paths[i], (float)size);
        if (f) return f;
    }
    return NULL;
}

static void load_site_from_file(BrowserApp *app, const char *path) {
    char error[256];
    BwSite *new_site = bw_site_open(path, error, sizeof(error));

    if (!new_site) {
        snprintf(app->status, sizeof(app->status), "Error: %s", error);
        return;
    }

    if (app->site) {
        bw_site_close(app->site);
    }

    app->site = new_site;
    snprintf(app->current_url, sizeof(app->current_url), "file://%s", path);
    snprintf(app->status, sizeof(app->status), "Loaded: %s", path);
    app->is_loading = false;
}

static void load_site_from_bw_protocol(BrowserApp *app, const char *url) {
    app->is_loading = true;
    snprintf(app->status, sizeof(app->status), "Fetching %s via BW Protocol...", url);

    /* Use a better temp path that doesn't get cleaned up */
    char temp_path[512];
    const char *cache_dir = getenv("XDG_CACHE_HOME");
    if (!cache_dir) {
        cache_dir = getenv("HOME");
        if (cache_dir) {
            snprintf(temp_path, sizeof(temp_path), "%s/.cache/bw-browser", cache_dir);
            mkdir(temp_path, 0755);
            snprintf(temp_path, sizeof(temp_path), "%s/.cache/bw-browser/site-%lu.bwsite",
                     cache_dir, (unsigned long)time(NULL));
        } else {
            snprintf(temp_path, sizeof(temp_path), "/tmp/bw-browser-%lu.bwsite",
                     (unsigned long)time(NULL));
        }
    } else {
        snprintf(temp_path, sizeof(temp_path), "%s/bw-browser", cache_dir);
        mkdir(temp_path, 0755);
        snprintf(temp_path, sizeof(temp_path), "%s/bw-browser/site-%lu.bwsite",
                 cache_dir, (unsigned long)time(NULL));
    }

    char error[256];
    if (!bw_backend_fetch_bw(url, temp_path, error, sizeof(error))) {
        snprintf(app->status, sizeof(app->status), "Failed: %s", error);
        app->is_loading = false;
        return;
    }

    load_site_from_file(app, temp_path);
    snprintf(app->current_url, sizeof(app->current_url), "%s", url);
}

static void handle_url(BrowserApp *app, const char *input) {
    if (!input || !*input) return;

    if (strncmp(input, "bw://", 5) == 0) {
        load_site_from_bw_protocol(app, input);
    } else if (strstr(input, ".bwsite")) {
        load_site_from_file(app, input);
    } else {
        char path[512];
        snprintf(path, sizeof(path), "%s.bwsite", input);
        FILE *test = fopen(path, "rb");
        if (test) {
            fclose(test);
            load_site_from_file(app, path);
        } else {
            snprintf(app->status, sizeof(app->status), "Not found: %s", path);
        }
    }
}

static void render_site(BrowserApp *app, SDL_FRect viewport) {
    if (!app->site) {
        fill_rect(app->renderer, viewport.x, viewport.y, viewport.w, viewport.h, app->theme.background);
        draw_text(app->renderer, app->font_large, "BW Browser", viewport.x + 40, viewport.y + 40, app->theme.accent);
        draw_text(app->renderer, app->font_regular, "Enter a URL (bw://domain or filename)", viewport.x + 40, viewport.y + 80, app->theme.foreground);
        draw_text(app->renderer, app->font_regular, "Press Enter to navigate", viewport.x + 40, viewport.y + 110, app->theme.muted);
        return;
    }

    fill_rect(app->renderer, viewport.x, viewport.y, viewport.w, viewport.h, app->theme.background);

    float x = viewport.x + 32;
    float y = viewport.y + 32;

    /* Title */
    const char *title = bw_site_title(app->site);
    draw_text(app->renderer, app->font_large, title ? title : "Site", x, y, app->theme.accent);
    y += 50;

    /* Content */
    size_t block_count = bw_site_current_block_count(app->site);
    for (size_t i = 0; i < block_count; i++) {
        BwBlock block = bw_site_current_block(app->site, i);

        if (block.kind == BW_BLOCK_PAGE_TITLE) {
            draw_text(app->renderer, app->font_large, block.text, x, y, app->theme.accent);
            y += 40;
        } else if (block.kind == BW_BLOCK_HEADING) {
            draw_text(app->renderer, app->font_large, block.text, x, y, app->theme.foreground);
            y += 36;
        } else if (block.kind == BW_BLOCK_TEXT) {
            draw_text(app->renderer, app->font_regular, block.text, x, y, app->theme.foreground);
            y += 24;
        } else if (block.kind == BW_BLOCK_CARD) {
            fill_rect(app->renderer, x, y, 300, 60, app->theme.surface);
            draw_rect(app->renderer, x, y, 300, 60, app->theme.border);
            draw_text(app->renderer, app->font_regular, block.text, x + 16, y + 16, app->theme.foreground);
            if (block.extra && block.extra[0]) {
                draw_text(app->renderer, app->font_regular, block.extra, x + 16, y + 40, app->theme.muted);
            }
            y += 72;
        } else if (block.kind == BW_BLOCK_BUTTON) {
            int btn_w = text_width(app->font_regular, block.text) + 40;
            fill_rect(app->renderer, x, y, (float)btn_w, 36, app->theme.accent);
            draw_text(app->renderer, app->font_regular, block.text, x + 20, y + 8, app->theme.background);
            y += 48;
        }

        if (y > viewport.y + viewport.h - 50) break;
    }
}

static void render_ui(BrowserApp *app, int ww, int wh) {
    /* Clear */
    SDL_SetRenderDrawColor(app->renderer, app->theme.background.r, app->theme.background.g,
                          app->theme.background.b, app->theme.background.a);
    SDL_RenderClear(app->renderer);

    /* URL Bar */
    float bar_y = 16;
    float bar_h = 48;
    fill_rect(app->renderer, 16, bar_y, (float)ww - 32, bar_h, app->theme.surface);
    draw_rect(app->renderer, 16, bar_y, (float)ww - 32, bar_h,
              app->url_input_active ? app->theme.accent : app->theme.border);

    const char *url_display = app->url_input[0] ? app->url_input :
                              (app->current_url[0] ? app->current_url : "bw://");
    draw_text(app->renderer, app->font_regular, url_display, 32, bar_y + 14, app->theme.foreground);

    /* Cursor */
    if (app->url_input_active) {
        int cursor_x = 32 + text_width(app->font_regular, url_display);
        fill_rect(app->renderer, (float)cursor_x, bar_y + 14, 2, 20, app->theme.accent);
    }

    /* Site content */
    render_site(app, (SDL_FRect){ 0, 72, (float)ww, (float)wh - 96 });

    /* Status bar */
    fill_rect(app->renderer, 0, (float)wh - 24, (float)ww, 24, app->theme.surface);
    draw_text(app->renderer, app->font_regular, app->status, 16, (float)wh - 18, app->theme.muted);

    SDL_RenderPresent(app->renderer);
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    BrowserApp app = {0};
    app.theme_preference = THEME_AUTO;
    app.use_dark_theme = detect_dark_theme();
    get_theme_colors(&app.theme, app.use_dark_theme);
    snprintf(app.status, sizeof(app.status), "BW Browser - %s Theme",
             app.use_dark_theme ? "Dark" : "Light");
    app.url_input_active = true; /* Start with input active */

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL init failed: %s\n", SDL_GetError());
        return 1;
    }

    if (!TTF_Init()) {
        fprintf(stderr, "SDL_ttf init failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    app.font_regular = load_font(16);
    app.font_large = load_font(24);

    if (!app.font_regular || !app.font_large) {
        fprintf(stderr, "Failed to load fonts\n");
        TTF_Quit();
        SDL_Quit();
        return 1;
    }

    app.window = SDL_CreateWindow("BW Browser", 1280, 800, SDL_WINDOW_RESIZABLE);
    if (!app.window) {
        fprintf(stderr, "SDL window failed: %s\n", SDL_GetError());
        TTF_Quit();
        SDL_Quit();
        return 1;
    }

    app.renderer = SDL_CreateRenderer(app.window, NULL);
    if (!app.renderer) {
        fprintf(stderr, "SDL renderer failed: %s\n", SDL_GetError());
        SDL_DestroyWindow(app.window);
        TTF_Quit();
        SDL_Quit();
        return 1;
    }

    SDL_StartTextInput(app.window);

    bool running = true;
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) {
                running = false;
            } else if (event.type == SDL_EVENT_KEY_DOWN) {
                if (event.key.key == SDLK_ESCAPE) {
                    running = false;
                } else if (event.key.key == SDLK_RETURN) {
                    if (app.url_input[0]) {
                        handle_url(&app, app.url_input);
                        app.url_input[0] = '\0';
                        app.url_input_cursor = 0;
                    }
                } else if (event.key.key == SDLK_BACKSPACE) {
                    if (app.url_input_cursor > 0) {
                        app.url_input[--app.url_input_cursor] = '\0';
                    }
                } else if (event.key.key == SDLK_TAB) {
                    app.url_input_active = !app.url_input_active;
                }
            } else if (event.type == SDL_EVENT_TEXT_INPUT && app.url_input_active) {
                size_t len = strlen(event.text.text);
                if (app.url_input_cursor + len < MAX_URL_LENGTH - 1) {
                    strcat(app.url_input, event.text.text);
                    app.url_input_cursor += len;
                }
            } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                if (event.button.button == SDL_BUTTON_LEFT) {
                    int ww, wh;
                    SDL_GetWindowSize(app.window, &ww, &wh);

                    float my = (float)event.button.y;
                    /* Click on URL bar activates input */
                    if (my >= 16 && my <= 64) {
                        app.url_input_active = true;
                    } else {
                        app.url_input_active = false;
                    }
                }
            }
        }

        int ww, wh;
        SDL_GetWindowSize(app.window, &ww, &wh);
        render_ui(&app, ww, wh);
        SDL_Delay(16);
    }

    SDL_StopTextInput(app.window);

    if (app.site) {
        bw_site_close(app.site);
    }

    TTF_CloseFont(app.font_regular);
    TTF_CloseFont(app.font_large);
    TTF_Quit();

    SDL_DestroyRenderer(app.renderer);
    SDL_DestroyWindow(app.window);
    SDL_Quit();

    return 0;
}
