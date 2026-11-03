#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

/*
 * Copyright (C) 2026 Binary Web Compiler contributors
 *
 * This file is part of Binary Web Compiler (BWC).
 *
 * BWC is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version.
 *
 * BWC is distributed in the hope that it will be useful, but WITHOUT ANY
 * WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE. See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along
 * with BWC. If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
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
#include <unistd.h>

#define MAX_URL_LENGTH 512
#define MAX_STATUS_LENGTH 256
#define MAX_PATH_LENGTH 1024

typedef struct {
    SDL_Window *window;
    SDL_Renderer *renderer;
    TTF_Font *font_regular;
    TTF_Font *font_small;
    TTF_Font *font_large;

    BwSite *site;
    char current_url[MAX_URL_LENGTH];
    char current_route[MAX_URL_LENGTH];
    char status[MAX_STATUS_LENGTH];

    SDL_Texture *icon_back;
    SDL_Texture *icon_forward;
    SDL_Texture *icon_refresh;
    SDL_Texture *icon_go;

    bool can_go_back;
    bool can_go_forward;
    bool is_loading;
} BrowserApp;

typedef struct {
    SDL_FRect rect;
    char route[256];
} ClickableArea;

#define MAX_CLICKABLES 64
static ClickableArea clickables[MAX_CLICKABLES];
static size_t clickable_count = 0;

static SDL_Color color_from_hex(const char *hex, SDL_Color fallback) {
    unsigned r, g, b;
    if (!hex || hex[0] != '#' || strlen(hex) != 7 ||
        sscanf(hex + 1, "%2x%2x%2x", &r, &g, &b) != 3) {
        return fallback;
    }
    return (SDL_Color){ (Uint8)r, (Uint8)g, (Uint8)b, 255 };
}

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

static void clear_clickables(void) {
    clickable_count = 0;
}

static void add_clickable(float x, float y, float w, float h, const char *route) {
    if (clickable_count >= MAX_CLICKABLES) return;
    clickables[clickable_count].rect = (SDL_FRect){ x, y, w, h };
    snprintf(clickables[clickable_count].route, sizeof(clickables[clickable_count].route),
             "%s", route);
    clickable_count++;
}

static const char* font_paths[] = {
    "/usr/share/fonts/TTF/Inter-Regular.ttf",
    "/usr/share/fonts/TTF/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf",
    NULL
};

static TTF_Font* load_font(int size) {
    for (size_t i = 0; font_paths[i]; i++) {
        TTF_Font *f = TTF_OpenFont(font_paths[i], (float)size);
        if (f) return f;
    }
    return NULL;
}

static void render_site(BrowserApp *app, SDL_FRect viewport) {
    if (!app->site) {
        SDL_Color bg = color_rgb(7, 11, 20);
        SDL_Color fg = color_rgb(243, 247, 255);
        SDL_Color accent = color_rgb(72, 184, 255);

        fill_rect(app->renderer, viewport.x, viewport.y, viewport.w, viewport.h, bg);
        draw_text(app->renderer, app->font_large,
                  "No site loaded",
                  viewport.x + 40, viewport.y + 40, fg);
        draw_text(app->renderer, app->font_regular,
                  "Enter a bw:// URL or open a .bwsite file",
                  viewport.x + 40, viewport.y + 80, accent);
        return;
    }

    const BwTheme *theme = bw_site_theme(app->site);
    SDL_Color bg = color_from_hex(theme ? theme->background : NULL, color_rgb(7, 11, 20));
    SDL_Color surface = color_from_hex(theme ? theme->surface : NULL, color_rgb(12, 20, 34));
    SDL_Color fg = color_from_hex(theme ? theme->foreground : NULL, color_rgb(243, 247, 255));
    SDL_Color muted = color_from_hex(theme ? theme->muted : NULL, color_rgb(170, 184, 204));
    SDL_Color accent = color_from_hex(theme ? theme->accent : NULL, color_rgb(72, 184, 255));

    fill_rect(app->renderer, viewport.x, viewport.y, viewport.w, viewport.h, bg);

    float padding = 32;
    float x = viewport.x + padding;
    float y = viewport.y + padding;
    float max_width = viewport.w - 2 * padding;

    /* Header */
    fill_rect(app->renderer, x, y, max_width, 60, surface);
    draw_rect(app->renderer, x, y, max_width, 60, color_rgb(28, 53, 84));

    fill_rect(app->renderer, x + 12, y + 12, 36, 36, accent);
    draw_text(app->renderer, app->font_regular, "BW", x + 18, y + 18, color_rgb(7, 11, 20));

    const char *title = bw_site_title(app->site);
    draw_text(app->renderer, app->font_large,
              title ? title : "Binary Web",
              x + 60, y + 16, fg);

    draw_text(app->renderer, app->font_small,
              "PROTOCOL · BROWSER",
              x + 60, y + 42, muted);

    y += 80;

    /* Page content */
    size_t block_count = bw_site_current_block_count(app->site);
    for (size_t i = 0; i < block_count; i++) {
        BwBlock block = bw_site_current_block(app->site, i);

        if (block.kind == BW_BLOCK_PAGE_TITLE) {
            draw_text(app->renderer, app->font_large, block.text, x, y, accent);
            y += 44;
        } else if (block.kind == BW_BLOCK_SECTION) {
            y += 12;
        } else if (block.kind == BW_BLOCK_EYEBROW) {
            draw_text(app->renderer, app->font_small, block.text, x, y, accent);
            y += 28;
        } else if (block.kind == BW_BLOCK_HEADING) {
            draw_text(app->renderer, app->font_large, block.text, x, y, fg);
            y += 38;
        } else if (block.kind == BW_BLOCK_TEXT) {
            draw_text(app->renderer, app->font_regular, block.text, x, y, fg);
            y += 26;
        } else if (block.kind == BW_BLOCK_CARD) {
            float card_width = (max_width - 20) / 2;
            fill_rect(app->renderer, x, y, card_width, 80, surface);
            draw_rect(app->renderer, x, y, card_width, 80, color_rgb(29, 53, 84));
            draw_text(app->renderer, app->font_regular, block.text, x + 16, y + 16, fg);
            if (block.extra && block.extra[0]) {
                draw_text(app->renderer, app->font_small, block.extra, x + 16, y + 48, muted);
            }
            y += 96;
        } else if (block.kind == BW_BLOCK_BUTTON) {
            int btn_width = text_width(app->font_small, block.text) + 40;
            if (btn_width < 120) btn_width = 120;

            fill_rect(app->renderer, x, y, (float)btn_width, 40, accent);
            draw_text(app->renderer, app->font_small, block.text,
                      x + 20, y + 12, color_rgb(7, 11, 20));

            if (block.extra && block.extra[0]) {
                add_clickable(x, y, (float)btn_width, 40, block.extra);
            }

            x += (float)btn_width + 12;
            if (x > viewport.x + viewport.w - padding - 120) {
                x = viewport.x + padding;
                y += 52;
            }
        }

        if (y > viewport.y + viewport.h - 80) break;
    }
}

static void render_url_bar(BrowserApp *app, float x, float y, float w, float h,
                            bool input_active, const char *input_buffer) {
    SDL_Color bg = color_rgb(17, 28, 44);
    SDL_Color border = color_rgb(34, 59, 89);
    SDL_Color fg = color_rgb(227, 237, 249);
    SDL_Color accent = color_rgb(72, 184, 255);
    SDL_Color active_border = color_rgb(72, 184, 255);

    fill_rect(app->renderer, x, y, w, h, bg);
    draw_rect(app->renderer, x, y, w, h, border);

    /* Back button */
    float btn_w = 40;
    float btn_h = 32;
    float btn_y = y + (h - btn_h) / 2;
    fill_rect(app->renderer, x + 8, btn_y, btn_w, btn_h,
              app->can_go_back ? color_rgb(20, 48, 74) : color_rgb(15, 25, 40));
    draw_rect(app->renderer, x + 8, btn_y, btn_w, btn_h,
              app->can_go_back ? border : color_rgb(25, 45, 70));
    draw_text(app->renderer, app->font_small, "←", x + 20, btn_y + 8,
              app->can_go_back ? accent : color_rgb(78, 102, 130));

    /* Forward button */
    fill_rect(app->renderer, x + 56, btn_y, btn_w, btn_h,
              app->can_go_forward ? color_rgb(20, 48, 74) : color_rgb(15, 25, 40));
    draw_rect(app->renderer, x + 56, btn_y, btn_w, btn_h,
              app->can_go_forward ? border : color_rgb(25, 45, 70));
    draw_text(app->renderer, app->font_small, "→", x + 68, btn_y + 8,
              app->can_go_forward ? accent : color_rgb(78, 102, 130));

    /* URL input */
    float url_x = x + 104;
    float url_w = w - 160;

    fill_rect(app->renderer, url_x, btn_y, url_w, btn_h, color_rgb(12, 20, 34));
    draw_rect(app->renderer, url_x, btn_y, url_w, btn_h,
              input_active ? active_border : border);

    const char *url_display = input_buffer[0] ? input_buffer :
                              (app->current_url[0] ? app->current_url : "bw://");
    draw_text(app->renderer, app->font_small, url_display, url_x + 12, btn_y + 8, fg);

    /* Cursor when active */
    if (input_active) {
        int cursor_x = url_x + 12 + text_width(app->font_small, url_display);
        fill_rect(app->renderer, (float)cursor_x, btn_y + 8, 2, 16, accent);
    }

    /* Go button */
    fill_rect(app->renderer, x + w - 48, btn_y, 40, btn_h, accent);
    draw_text(app->renderer, app->font_small, "Go", x + w - 36, btn_y + 8,
              color_rgb(7, 11, 20));
}

static void render_status_bar(BrowserApp *app, float x, float y, float w, float h) {
    SDL_Color bg = color_rgb(10, 17, 29);
    SDL_Color fg = color_rgb(140, 164, 192);

    fill_rect(app->renderer, x, y, w, h, bg);
    draw_text(app->renderer, app->font_small, app->status, x + 16, y + 8, fg);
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
    snprintf(app->current_route, sizeof(app->current_route), "/");
    snprintf(app->status, sizeof(app->status), "Loaded: %s", path);

    app->can_go_back = bw_site_can_go_back(app->site);
    app->can_go_forward = bw_site_can_go_forward(app->site);
    app->is_loading = false;
}

static void load_site_from_bw_protocol(BrowserApp *app, const char *url) {
    app->is_loading = true;
    snprintf(app->status, sizeof(app->status), "Fetching %s via BW Protocol...", url);

    char temp_path[MAX_PATH_LENGTH];
    snprintf(temp_path, sizeof(temp_path), "/tmp/bw-browser-%lu.bwsite",
             (unsigned long)time(NULL));

    char error[256];
    if (!bw_backend_fetch_bw(url, temp_path, error, sizeof(error))) {
        snprintf(app->status, sizeof(app->status), "Failed: %s", error);
        app->is_loading = false;
        return;
    }

    load_site_from_file(app, temp_path);
    snprintf(app->current_url, sizeof(app->current_url), "%s", url);
}

static void navigate_to_route(BrowserApp *app, const char *route) {
    if (!app->site) return;

    if (!bw_site_navigate(app->site, route)) {
        snprintf(app->status, sizeof(app->status), "Route not found: %s", route);
        return;
    }

    snprintf(app->current_route, sizeof(app->current_route), "%s", route);
    snprintf(app->status, sizeof(app->status), "Navigated to: %s", route);

    app->can_go_back = bw_site_can_go_back(app->site);
    app->can_go_forward = bw_site_can_go_forward(app->site);
}

static void handle_url_input(BrowserApp *app, const char *input) {
    if (!input || !*input) return;

    clear_clickables();

    /* Check if it's a bw:// URI */
    if (strncmp(input, "bw://", 5) == 0) {
        load_site_from_bw_protocol(app, input);
        return;
    }

    /* Check if it's a local file path */
    if (strstr(input, ".bwsite")) {
        load_site_from_file(app, input);
        return;
    }

    /* Treat as domain name - append .bwsite */
    char domain_path[MAX_PATH_LENGTH];
    snprintf(domain_path, sizeof(domain_path), "%s.bwsite", input);

    FILE *test = fopen(domain_path, "rb");
    if (test) {
        fclose(test);
        load_site_from_file(app, domain_path);
        return;
    }

    /* If site is loaded, treat as route */
    if (app->site) {
        navigate_to_route(app, input);
        return;
    }

    snprintf(app->status, sizeof(app->status), "Cannot resolve: %s", input);
}

static char url_input_buffer[MAX_URL_LENGTH] = {0};
static size_t url_input_cursor = 0;
static bool url_input_active = false;

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    BrowserApp app = {0};
    snprintf(app.status, sizeof(app.status), "Ready - Enter bw:// URL or file path");

    /* Start with URL input active */
    url_input_active = true;
    url_input_buffer[0] = '\0';
    url_input_cursor = 0;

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
    app.font_small = load_font(14);
    app.font_large = load_font(24);

    if (!app.font_regular || !app.font_small || !app.font_large) {
        fprintf(stderr, "Failed to load fonts. Install DejaVu Sans or Inter.\n");
        TTF_Quit();
        SDL_Quit();
        return 1;
    }

    if (!SDL_CreateWindowAndRenderer("BW Browser - SDL3", 1280, 800,
                                      SDL_WINDOW_RESIZABLE,
                                      &app.window, &app.renderer)) {
        fprintf(stderr, "SDL window creation failed: %s\n", SDL_GetError());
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
                    if (url_input_active) {
                        handle_url_input(&app, url_input_buffer);
                        url_input_buffer[0] = '\0';
                        url_input_cursor = 0;
                        url_input_active = false;
                    }
                } else if (event.key.key == SDLK_BACKSPACE) {
                    if (url_input_active && url_input_cursor > 0) {
                        url_input_buffer[--url_input_cursor] = '\0';
                    }
                } else if (event.key.key == SDLK_TAB) {
                    url_input_active = !url_input_active;
                }
            } else if (event.type == SDL_EVENT_TEXT_INPUT && url_input_active) {
                size_t len = strlen(event.text.text);
                if (url_input_cursor + len < MAX_URL_LENGTH - 1) {
                    strcat(url_input_buffer, event.text.text);
                    url_input_cursor += len;
                }
            } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                if (event.button.button == SDL_BUTTON_LEFT) {
                    int ww, wh;
                    SDL_GetWindowSize(app.window, &ww, &wh);

                    float mx = (float)event.button.x;
                    float my = (float)event.button.y;

                    /* Check URL input click */
                    float url_x = 16 + 104;
                    float url_w = (float)ww - 32 - 160;
                    float url_y = 16 + (48 - 32) / 2;
                    if (mx >= url_x && mx <= url_x + url_w &&
                        my >= url_y && my <= url_y + 32) {
                        url_input_active = true;
                        url_input_buffer[0] = '\0';
                        url_input_cursor = 0;
                        continue;
                    }

                    /* Click outside URL bar deactivates input */
                    if (url_input_active) {
                        url_input_active = false;
                    }

                    /* Check clickable areas */
                    for (size_t i = 0; i < clickable_count; i++) {
                        SDL_FRect *r = &clickables[i].rect;
                        if (mx >= r->x && mx <= r->x + r->w &&
                            my >= r->y && my <= r->y + r->h) {
                            navigate_to_route(&app, clickables[i].route);
                            break;
                        }
                    }
                }
            }
        }

        int ww, wh;
        SDL_GetWindowSize(app.window, &ww, &wh);

        /* Clear */
        SDL_SetRenderDrawColor(app.renderer, 7, 11, 20, 255);
        SDL_RenderClear(app.renderer);

        clear_clickables();

        /* URL bar */
        render_url_bar(&app, 16, 16, (float)ww - 32, 48, url_input_active, url_input_buffer);

        /* Site content */
        render_site(&app, (SDL_FRect){ 0, 72, (float)ww, (float)wh - 96 });

        /* Status bar */
        render_status_bar(&app, 0, (float)wh - 24, (float)ww, 24);

        SDL_RenderPresent(app.renderer);
        SDL_Delay(16);
    }

    SDL_StopTextInput(app.window);

    if (app.site) {
        bw_site_close(app.site);
    }

    TTF_CloseFont(app.font_regular);
    TTF_CloseFont(app.font_small);
    TTF_CloseFont(app.font_large);
    TTF_Quit();

    SDL_DestroyRenderer(app.renderer);
    SDL_DestroyWindow(app.window);
    SDL_Quit();

    return 0;
}
