#include <bw/backend.h>
#include <bw/browser.h>
#include <gtk/gtk.h>
#include <string.h>
#include <time.h>

typedef struct {
    GtkApplication *app;
    GtkWidget *window;
    GtkWidget *back;
    GtkWidget *forward;
    GtkWidget *address;
    GtkWidget *status;
    GtkWidget *page_list;
    GtkWidget *content;
    GtkCssProvider *css;
    BwSite *site;
} Browser;

static int valid_color(const char *s) {
    if (!s || s[0] != '#' || strlen(s) != 7) return 0;
    for (int i = 1; i < 7; i++) {
        char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return 0;
    }
    return 1;
}

static void apply_theme(Browser *b) {
    const BwTheme *t = b->site ? bw_site_theme(b->site) : NULL;
    const char *bg = t && valid_color(t->background) ? t->background : "#070B14";
    const char *surface = t && valid_color(t->surface) ? t->surface : "#0C1422";
    const char *fg = t && valid_color(t->foreground) ? t->foreground : "#F3F7FF";
    const char *muted = t && valid_color(t->muted) ? t->muted : "#AAB8CC";
    const char *accent = t && valid_color(t->accent) ? t->accent : "#48B8FF";
    char css[2048];
    (void)g_snprintf(css, sizeof css,
                     "window.bw-root { background: %s; color: %s; }\n"
                     ".bw-chrome { background: %s; padding: 10px; }\n"
                     ".bw-page { background: %s; color: %s; }\n"
                     ".bw-card { background: %s; color: %s; border-radius: 12px; padding: 16px; }\n"
                     ".bw-eyebrow { color: %s; letter-spacing: 1.4px; font-size: 12px; font-weight: 700; }\n"
                     ".bw-heading { color: %s; font-size: 28px; font-weight: 700; }\n"
                     ".bw-title { color: %s; font-size: 22px; font-weight: 700; }\n"
                     ".bw-text { color: %s; font-size: 15px; }\n"
                     "button.bw-button { background: %s; color: %s; padding: 8px 16px; border-radius: 8px; font-weight: 600; }\n"
                     "button.bw-nav { color: %s; }\n",
                     bg, fg, surface, bg, fg, surface, fg, accent, accent, fg, muted, accent, bg, muted);
    gtk_css_provider_load_from_string(b->css, css);
}

static GtkWidget *make_label(const char *text, const char *css_class, gboolean wrap) {
    GtkWidget *l = gtk_label_new(text ? text : "");
    gtk_label_set_wrap(GTK_LABEL(l), wrap);
    gtk_label_set_wrap_mode(GTK_LABEL(l), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    gtk_widget_add_css_class(l, css_class);
    gtk_widget_set_hexpand(l, TRUE);
    return l;
}

static void render_page(Browser *b);

static void on_route_clicked(GtkButton *button, gpointer data) {
    Browser *b = data;
    const char *route = g_object_get_data(G_OBJECT(button), "bw-route");
    if (!b->site || !route) return;
    if (!bw_site_navigate(b->site, route)) {
        gtk_label_set_text(GTK_LABEL(b->status), "No page for that route");
        return;
    }
    render_page(b);
}

static void clear_box(GtkWidget *box) {
    GtkWidget *child = gtk_widget_get_first_child(box);
    while (child) {
        GtkWidget *next = gtk_widget_get_next_sibling(child);
        gtk_box_remove(GTK_BOX(box), child);
        child = next;
    }
}

static void render_page(Browser *b) {
    apply_theme(b);
    gtk_widget_set_sensitive(b->back, b->site && bw_site_can_go_back(b->site));
    gtk_widget_set_sensitive(b->forward, b->site && bw_site_can_go_forward(b->site));
    clear_box(b->page_list);
    clear_box(b->content);

    if (!b->site) {
        gtk_editable_set_text(GTK_EDITABLE(b->address), "");
        gtk_box_append(GTK_BOX(b->content),
                       make_label("Open a compiled .bwsite package to view it.", "bw-text", TRUE));
        gtk_label_set_text(GTK_LABEL(b->status), "No package loaded");
        gtk_window_set_title(GTK_WINDOW(b->window), "Binary Web Browser");
        return;
    }

    gtk_editable_set_text(GTK_EDITABLE(b->address), bw_site_route(b->site));
    char title[512];
    (void)g_snprintf(title, sizeof title, "%s — Binary Web", bw_site_title(b->site));
    gtk_window_set_title(GTK_WINDOW(b->window), title);

    for (size_t i = 0; i < bw_site_page_count(b->site); i++) {
        const char *path = bw_site_page_path(b->site, i);
        GtkWidget *row = gtk_button_new_with_label(path);
        gtk_widget_add_css_class(row, "bw-nav");
        gtk_widget_set_halign(row, GTK_ALIGN_FILL);
        g_object_set_data_full(G_OBJECT(row), "bw-route", g_strdup(path), g_free);
        g_signal_connect(row, "clicked", G_CALLBACK(on_route_clicked), b);
        gtk_box_append(GTK_BOX(b->page_list), row);
    }

    GtkWidget *buttons = NULL;
    size_t n = bw_site_current_block_count(b->site);
    for (size_t i = 0; i < n; i++) {
        BwBlock block = bw_site_current_block(b->site, i);
        if (block.kind != BW_BLOCK_BUTTON && buttons) {
            gtk_box_append(GTK_BOX(b->content), buttons);
            buttons = NULL;
        }
        if (block.kind == BW_BLOCK_PAGE_TITLE) {
            gtk_box_append(GTK_BOX(b->content), make_label(block.text, "bw-title", TRUE));
        } else if (block.kind == BW_BLOCK_SECTION) {
            GtkWidget *gap = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
            gtk_widget_set_margin_top(gap, 8);
            gtk_box_append(GTK_BOX(b->content), gap);
        } else if (block.kind == BW_BLOCK_EYEBROW) {
            gtk_box_append(GTK_BOX(b->content), make_label(block.text, "bw-eyebrow", TRUE));
        } else if (block.kind == BW_BLOCK_HEADING) {
            gtk_box_append(GTK_BOX(b->content), make_label(block.text, "bw-heading", TRUE));
        } else if (block.kind == BW_BLOCK_TEXT) {
            gtk_box_append(GTK_BOX(b->content), make_label(block.text, "bw-text", TRUE));
        } else if (block.kind == BW_BLOCK_CARD) {
            GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
            gtk_widget_add_css_class(card, "bw-card");
            gtk_box_append(GTK_BOX(card), make_label(block.text, "bw-title", TRUE));
            if (block.extra && block.extra[0])
                gtk_box_append(GTK_BOX(card), make_label(block.extra, "bw-text", TRUE));
            gtk_box_append(GTK_BOX(b->content), card);
        } else if (block.kind == BW_BLOCK_BUTTON) {
            if (!buttons) {
                buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
                gtk_widget_set_margin_top(buttons, 8);
                gtk_widget_set_margin_bottom(buttons, 8);
            }
            GtkWidget *btn = gtk_button_new_with_label(block.text);
            gtk_widget_add_css_class(btn, "bw-button");
            g_object_set_data_full(G_OBJECT(btn), "bw-route", g_strdup(block.extra ? block.extra : ""), g_free);
            g_signal_connect(btn, "clicked", G_CALLBACK(on_route_clicked), b);
            gtk_box_append(GTK_BOX(buttons), btn);
        }
    }
    if (buttons) gtk_box_append(GTK_BOX(b->content), buttons);

    char status[768];
    (void)g_snprintf(status, sizeof status, "%s  ·  %s  ·  %u bytes", bw_site_package_path(b->site),
                     bw_site_route(b->site), bw_site_payload_size(b->site));
    gtk_label_set_text(GTK_LABEL(b->status), status);
}

static void load_package(Browser *b, const char *path) {
    char error[256];
    BwSite *site = bw_site_open(path, error, sizeof error);
    if (!site) {
        gtk_label_set_text(GTK_LABEL(b->status), error);
        GtkAlertDialog *dialog = gtk_alert_dialog_new("%s", error);
        gtk_alert_dialog_show(dialog, GTK_WINDOW(b->window));
        g_object_unref(dialog);
        return;
    }
    bw_site_close(b->site);
    b->site = site;
    render_page(b);
}

static void on_open_response(GObject *source, GAsyncResult *result, gpointer data) {
    Browser *b = data;
    GError *error = NULL;
    GFile *file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(source), result, &error);
    if (!file) {
        g_clear_error(&error);
        return;
    }
    char *path = g_file_get_path(file);
    if (path) load_package(b, path);
    g_free(path);
    g_object_unref(file);
}

static void on_open(GtkButton *button, gpointer data) {
    (void)button;
    Browser *b = data;
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Open Binary Web site");
    GtkFileFilter *filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "Binary Web site (*.bwsite)");
    gtk_file_filter_add_pattern(filter, "*.bwsite");
    GListStore *filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
    g_list_store_append(filters, filter);
    gtk_file_dialog_set_filters(dialog, G_LIST_MODEL(filters));
    gtk_file_dialog_open(dialog, GTK_WINDOW(b->window), NULL, on_open_response, b);
    g_object_unref(filters);
    g_object_unref(filter);
    g_object_unref(dialog);
}

static void on_back(GtkButton *button, gpointer data) {
    (void)button;
    Browser *b = data;
    if (b->site && bw_site_go_back(b->site)) render_page(b);
}

static void on_forward(GtkButton *button, gpointer data) {
    (void)button;
    Browser *b = data;
    if (b->site && bw_site_go_forward(b->site)) render_page(b);
}

static void on_go(GtkEntry *entry, gpointer data) {
    Browser *b = data;
    const char *text = gtk_editable_get_text(GTK_EDITABLE(entry));
    if (!text || !*text) return;
    if (g_str_has_suffix(text, ".bwsite") || g_file_test(text, G_FILE_TEST_IS_REGULAR)) {
        load_package(b, text);
        return;
    }
    if (g_str_has_prefix(text, "bw://")) {
        /* BW Protocol mode: fetch the package via BW Protocol */
        gtk_label_set_text(GTK_LABEL(b->status), "Fetching via BW Protocol...");

        char temp_path[512];
        g_snprintf(temp_path, sizeof(temp_path), "/tmp/bw-download-%lu.bwsite", (unsigned long)time(NULL));

        char error[256];
        if (!bw_backend_fetch_bw(text, temp_path, error, sizeof(error))) {
            gtk_label_set_text(GTK_LABEL(b->status), error);
            GtkAlertDialog *dialog = gtk_alert_dialog_new("BW Protocol Error: %s", error);
            gtk_alert_dialog_show(dialog, GTK_WINDOW(b->window));
            g_object_unref(dialog);
            return;
        }

        load_package(b, temp_path);
        return;
    }
    if (!b->site) {
        gtk_label_set_text(GTK_LABEL(b->status), "Open a .bwsite package first");
        return;
    }
    if (!bw_site_navigate(b->site, text)) {
        gtk_label_set_text(GTK_LABEL(b->status), "No page for that route");
        return;
    }
    render_page(b);
}

static gboolean on_drop(GtkDropTarget *target, const GValue *value, double x, double y, gpointer data) {
    (void)target;
    (void)x;
    (void)y;
    Browser *b = data;
    if (!G_VALUE_HOLDS(value, G_TYPE_FILE)) return FALSE;
    GFile *file = g_value_get_object(value);
    char *path = g_file_get_path(file);
    if (path) load_package(b, path);
    g_free(path);
    return TRUE;
}

static Browser *browser_from_app(GtkApplication *app) {
    return g_object_get_data(G_OBJECT(app), "bw-browser");
}

static void build_window(Browser *b) {
    if (b->window) return;
    b->window = gtk_application_window_new(b->app);
    gtk_widget_add_css_class(b->window, "bw-root");
    gtk_window_set_title(GTK_WINDOW(b->window), "Binary Web Browser");
    gtk_window_set_default_size(GTK_WINDOW(b->window), 1180, 780);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(b->css),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *chrome = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(chrome, "bw-chrome");
    gtk_widget_set_margin_start(chrome, 10);
    gtk_widget_set_margin_end(chrome, 10);
    gtk_widget_set_margin_top(chrome, 10);
    gtk_widget_set_margin_bottom(chrome, 10);

    GtkWidget *open = gtk_button_new_with_label("Open");
    b->back = gtk_button_new_with_label("Back");
    b->forward = gtk_button_new_with_label("Forward");
    b->address = gtk_entry_new();
    gtk_widget_set_hexpand(b->address, TRUE);
    gtk_entry_set_placeholder_text(GTK_ENTRY(b->address), "/route  or  /path/site.bwsite");
    GtkWidget *go = gtk_button_new_with_label("Go");
    g_signal_connect(open, "clicked", G_CALLBACK(on_open), b);
    g_signal_connect(b->back, "clicked", G_CALLBACK(on_back), b);
    g_signal_connect(b->forward, "clicked", G_CALLBACK(on_forward), b);
    g_signal_connect(go, "clicked", G_CALLBACK(on_go), b);
    g_signal_connect(b->address, "activate", G_CALLBACK(on_go), b);
    gtk_widget_set_sensitive(b->back, FALSE);
    gtk_widget_set_sensitive(b->forward, FALSE);
    gtk_box_append(GTK_BOX(chrome), open);
    gtk_box_append(GTK_BOX(chrome), b->back);
    gtk_box_append(GTK_BOX(chrome), b->forward);
    gtk_box_append(GTK_BOX(chrome), b->address);
    gtk_box_append(GTK_BOX(chrome), go);

    GtkWidget *body = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_vexpand(body, TRUE);
    GtkWidget *sidebar = gtk_scrolled_window_new();
    gtk_widget_set_size_request(sidebar, 220, -1);
    b->page_list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_start(b->page_list, 12);
    gtk_widget_set_margin_end(b->page_list, 12);
    gtk_widget_set_margin_top(b->page_list, 12);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sidebar), b->page_list);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_hexpand(scroll, TRUE);
    gtk_widget_set_vexpand(scroll, TRUE);
    b->content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_add_css_class(b->content, "bw-page");
    gtk_widget_set_margin_start(b->content, 28);
    gtk_widget_set_margin_end(b->content, 28);
    gtk_widget_set_margin_top(b->content, 24);
    gtk_widget_set_margin_bottom(b->content, 24);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), b->content);
    gtk_box_append(GTK_BOX(body), sidebar);
    gtk_box_append(GTK_BOX(body), scroll);

    b->status = make_label("", "bw-text", TRUE);
    gtk_widget_set_margin_start(b->status, 16);
    gtk_widget_set_margin_end(b->status, 16);
    gtk_widget_set_margin_bottom(b->status, 10);

    gtk_box_append(GTK_BOX(root), chrome);
    gtk_box_append(GTK_BOX(root), body);
    gtk_box_append(GTK_BOX(root), b->status);
    gtk_window_set_child(GTK_WINDOW(b->window), root);

    GtkDropTarget *drop = gtk_drop_target_new(G_TYPE_FILE, GDK_ACTION_COPY);
    g_signal_connect(drop, "drop", G_CALLBACK(on_drop), b);
    gtk_widget_add_controller(b->window, GTK_EVENT_CONTROLLER(drop));

    apply_theme(b);
    render_page(b);
    gtk_window_present(GTK_WINDOW(b->window));
}

static void on_activate(GtkApplication *app, gpointer data) {
    (void)data;
    Browser *b = browser_from_app(app);
    build_window(b);
}

static void on_app_open(GtkApplication *app, GFile **files, gint n_files, gchar *hint, gpointer data) {
    (void)hint;
    (void)data;
    Browser *b = browser_from_app(app);
    build_window(b);
    if (n_files > 0 && files[0]) {
        char *path = g_file_get_path(files[0]);
        if (path) load_package(b, path);
        g_free(path);
    }
}

static void browser_free(gpointer data) {
    Browser *b = data;
    bw_site_close(b->site);
    g_clear_object(&b->css);
    g_free(b);
}

int main(int argc, char **argv) {
    GtkApplication *app = gtk_application_new("org.binaryweb.Browser", G_APPLICATION_HANDLES_OPEN);
    Browser *b = g_new0(Browser, 1);
    b->app = app;
    b->css = gtk_css_provider_new();
    g_object_set_data_full(G_OBJECT(app), "bw-browser", b, browser_free);
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), NULL);
    g_signal_connect(app, "open", G_CALLBACK(on_app_open), NULL);
    int status = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    return status;
}
