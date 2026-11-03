#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>

typedef enum {
    DESKTOP_UNKNOWN,
    DESKTOP_GNOME,
    DESKTOP_KDE,
    DESKTOP_XFCE,
    DESKTOP_MATE,
    DESKTOP_CINNAMON,
    DESKTOP_LXQT,
    DESKTOP_LXDE,
    DESKTOP_I3,
    DESKTOP_SWAY,
    DESKTOP_HYPR
} DesktopEnvironment;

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

DesktopEnvironment detect_desktop(void) {
    const char *xdg_desktop = getenv("XDG_CURRENT_DESKTOP");
    const char *desktop_session = getenv("DESKTOP_SESSION");
    const char *xdg_session_desktop = getenv("XDG_SESSION_DESKTOP");

    if (xdg_desktop) {
        if (strstr(xdg_desktop, "GNOME") || strstr(xdg_desktop, "gnome")) {
            return DESKTOP_GNOME;
        }
        if (strstr(xdg_desktop, "KDE") || strstr(xdg_desktop, "kde")) {
            return DESKTOP_KDE;
        }
        if (strstr(xdg_desktop, "XFCE") || strstr(xdg_desktop, "xfce")) {
            return DESKTOP_XFCE;
        }
        if (strstr(xdg_desktop, "MATE") || strstr(xdg_desktop, "mate")) {
            return DESKTOP_MATE;
        }
        if (strstr(xdg_desktop, "X-Cinnamon") || strstr(xdg_desktop, "cinnamon")) {
            return DESKTOP_CINNAMON;
        }
        if (strstr(xdg_desktop, "LXQt") || strstr(xdg_desktop, "lxqt")) {
            return DESKTOP_LXQT;
        }
        if (strstr(xdg_desktop, "LXDE") || strstr(xdg_desktop, "lxde")) {
            return DESKTOP_LXDE;
        }
    }

    if (desktop_session) {
        if (strstr(desktop_session, "gnome") || strstr(desktop_session, "ubuntu")) {
            return DESKTOP_GNOME;
        }
        if (strstr(desktop_session, "plasma") || strstr(desktop_session, "kde")) {
            return DESKTOP_KDE;
        }
        if (strstr(desktop_session, "xfce")) {
            return DESKTOP_XFCE;
        }
        if (strstr(desktop_session, "mate")) {
            return DESKTOP_MATE;
        }
    }

    /* Check running processes */
    FILE *fp = popen("pgrep -x gnome-shell", "r");
    if (fp) {
        char output[32];
        if (fgets(output, sizeof(output), fp)) {
            pclose(fp);
            return DESKTOP_GNOME;
        }
        pclose(fp);
    }

    fp = popen("pgrep -x plasmashell", "r");
    if (fp) {
        char output[32];
        if (fgets(output, sizeof(output), fp)) {
            pclose(fp);
            return DESKTOP_KDE;
        }
        pclose(fp);
    }

    fp = popen("pgrep -x xfce4-session", "r");
    if (fp) {
        char output[32];
        if (fgets(output, sizeof(output), fp)) {
            pclose(fp);
            return DESKTOP_XFCE;
        }
        pclose(fp);
    }

    fp = popen("pgrep -x i3", "r");
    if (fp) {
        char output[32];
        if (fgets(output, sizeof(output), fp)) {
            pclose(fp);
            return DESKTOP_I3;
        }
        pclose(fp);
    }

    fp = popen("pgrep -x sway", "r");
    if (fp) {
        char output[32];
        if (fgets(output, sizeof(output), fp)) {
            pclose(fp);
            return DESKTOP_SWAY;
        }
        pclose(fp);
    }

    fp = popen("pgrep -x Hyprland", "r");
    if (fp) {
        char output[32];
        if (fgets(output, sizeof(output), fp)) {
            pclose(fp);
            return DESKTOP_HYPR;
        }
        pclose(fp);
    }

    return DESKTOP_UNKNOWN;
}

bool is_dark_theme(void) {
    /* Try GNOME gsettings */
    FILE *fp = popen("gsettings get org.gnome.desktop.interface color-scheme 2>/dev/null", "r");
    if (fp) {
        char output[64];
        if (fgets(output, sizeof(output), fp)) {
            pclose(fp);
            if (strstr(output, "dark") || strstr(output, "prefer-dark")) {
                return true;
            }
            if (strstr(output, "light") || strstr(output, "prefer-light")) {
                return false;
            }
        } else {
            pclose(fp);
        }
    }

    /* Try dconf directly */
    fp = popen("dconf read /org/gnome/desktop/interface/color-scheme 2>/dev/null", "r");
    if (fp) {
        char output[64];
        if (fgets(output, sizeof(output), fp)) {
            pclose(fp);
            if (strstr(output, "'dark'") || strstr(output, "'prefer-dark'")) {
                return true;
            }
            if (strstr(output, "'light'") || strstr(output, "'prefer-light'")) {
                return false;
            }
        } else {
            pclose(fp);
        }
    }

    /* Try KDE */
    fp = popen("kreadconfig5 --group KDE --key LookAndFeelPackage 2>/dev/null", "r");
    if (fp) {
        char output[256];
        if (fgets(output, sizeof(output), fp)) {
            pclose(fp);
            if (strstr(output, "BreezeDark") || strstr(output, "org.kde.breezedark")) {
                return true;
            }
        } else {
            pclose(fp);
        }
    }

    /* Fallback: check if QT_STYLE_OVERRIDE is set to dark */
    const char *qt_style = getenv("QT_STYLE_OVERRIDE");
    if (qt_style && (strstr(qt_style, "dark") || strstr(qt_style, "Dark"))) {
        return true;
    }

    /* Default to dark for modern DEs */
    DesktopEnvironment de = detect_desktop();
    if (de == DESKTOP_KDE || de == DESKTOP_GNOME || de == DESKTOP_HYPR || de == DESKTOP_SWAY) {
        return true;
    }

    return false;
}

void get_theme_colors(ThemeColors *colors, bool dark) {
    if (dark) {
        /* Dark theme colors - more vibrant */
        colors->background = (SDL_Color){ 18, 18, 28, 255 };
        colors->surface = (SDL_Color){ 24, 24, 38, 255 };
        colors->foreground = (SDL_Color){ 240, 240, 250, 255 };
        colors->muted = (SDL_Color){ 160, 160, 180, 255 };
        colors->accent = (SDL_Color){ 100, 180, 255, 255 }; /* Bright blue */
        colors->border = (SDL_Color){ 60, 60, 80, 255 };
        colors->success = (SDL_Color){ 100, 200, 120, 255 };
        colors->warning = (SDL_Color){ 220, 180, 80, 255 };
        colors->error = (SDL_Color){ 220, 80, 80, 255 };
    } else {
        /* Light theme colors */
        colors->background = (SDL_Color){ 250, 250, 255, 255 };
        colors->surface = (SDL_Color){ 240, 240, 250, 255 };
        colors->foreground = (SDL_Color){ 30, 30, 40, 255 };
        colors->muted = (SDL_Color){ 100, 100, 120, 255 };
        colors->accent = (SDL_Color){ 0, 100, 220, 255 }; /* Deep blue */
        colors->border = (SDL_Color){ 200, 200, 220, 255 };
        colors->success = (SDL_Color){ 40, 160, 60, 255 };
        colors->warning = (SDL_Color){ 200, 140, 40, 255 };
        colors->error = (SDL_Color){ 200, 60, 60, 255 };
    }
}

const char* desktop_name(DesktopEnvironment de) {
    switch (de) {
        case DESKTOP_GNOME: return "GNOME";
        case DESKTOP_KDE: return "KDE Plasma";
        case DESKTOP_XFCE: return "XFCE";
        case DESKTOP_MATE: return "MATE";
        case DESKTOP_CINNAMON: return "Cinnamon";
        case DESKTOP_LXQT: return "LXQt";
        case DESKTOP_LXDE: return "LXDE";
        case DESKTOP_I3: return "i3";
        case DESKTOP_SWAY: return "Sway";
        case DESKTOP_HYPR: return "Hyprland";
        default: return "Unknown";
    }
}
