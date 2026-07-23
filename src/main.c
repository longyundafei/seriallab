#include "serial/serial_session.h"
#include "serial/virtual_port_pair.h"

#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <limits.h>
#elif defined(_WIN32)
#include <windows.h>
#else
#include <limits.h>
#include <unistd.h>
#endif

typedef enum {
    VIEW_ASCII,
    VIEW_HEX,
    VIEW_MIXED
} ViewMode;

typedef struct AppController AppController;

typedef struct {
    AppController *controller;
    GtkApplication *application;
    GtkWidget *window;
    GtkWidget *page;
    GtkWidget *tab_widget;
    GtkLabel *tab_title_label;
    GtkLabel *tab_subtitle_label;
    GtkLabel *tab_status_label;
    GtkLabel *tab_badge_label;
    GtkButton *tab_close_button;
    GtkPopover *tab_rename_popover;
    GtkEntry *tab_rename_entry;
    guint session_id;
    guint unread_count;
    guint close_arm_source_id;
    gboolean close_armed;
    gboolean shutting_down;
    gboolean session_initialized;
    char *display_name;
    GtkWidget *connection_shell;
    GtkWidget *connection_hotspot;
    GtkRevealer *connection_revealer;
    guint connection_hide_source_id;
    gboolean connection_hovered;
    GtkDropDown *port_dropdown;
    GtkStringList *port_model;
    GtkDropDown *baud_dropdown;
    GtkDropDown *data_bits_dropdown;
    GtkDropDown *parity_dropdown;
    GtkDropDown *stop_bits_dropdown;
    GtkDropDown *flow_control_dropdown;
    GtkButton *connect_button;
    GtkLabel *connection_label;
    GtkTextView *log_view;
    GtkTextBuffer *log_buffer;
    GtkTextMark *log_end_mark;
    GtkTextTag *timestamp_tag;
    GtkTextTag *direction_tag;
    GtkTextTag *rx_content_tag;
    GtkTextTag *tx_content_tag;
    GtkTextTag *status_content_tag;
    GtkTextTag *error_content_tag;
    GtkLabel *rx_stat_label;
    GtkLabel *tx_stat_label;
    GtkLabel *line_stat_label;
    guint64 rx_bytes;
    guint64 tx_bytes;
    GtkToggleButton *auto_scroll;
    GtkToggleButton *show_timestamp;
    GtkToggleButton *show_direction;
    GtkEntry *send_entry;
    GtkButton *send_button;
    GtkToggleButton *hex_send;
    GtkDropDown *line_ending_dropdown;
    GtkSpinButton *auto_interval;
    GtkSpinButton *auto_count;
    GtkToggleButton *auto_forever;
    GtkButton *auto_send_button;
    GtkToggleButton *send_settings_toggle;
    GtkRevealer *send_settings_revealer;
    guint auto_send_source_id;
    guint auto_send_sent;
    guint auto_send_target;
    GtkToggleButton *ascii_button;
    GtkToggleButton *hex_button;
    GtkToggleButton *mixed_button;
    GtkToggleButton *quick_panel_toggle;
    GtkRevealer *quick_panel_revealer;
    GtkBox *quick_list;
    GtkLabel *quick_count_label;
    GtkButton *quick_add_button;
    GtkButton *quick_loop_button;
    GtkWidget *quick_close_button;
    GtkToggleButton *logging_button;
    GtkButton *log_directory_button;
    GtkWidget *virtual_pair_window;
    GtkBox *virtual_pair_list;
    GtkLabel *virtual_pair_status_label;
    GPtrArray *virtual_pairs;
    gboolean virtual_pair_busy;
    char *connected_port;
    FILE *log_file;
    char *log_directory;
    char *log_file_path;
    char *log_session_stamp;
    char *settings_path;
    gsize log_file_size;
    guint log_file_sequence;
    gboolean logging_toggle_updating;
    GPtrArray *quick_rows;
    GPtrArray *quick_sequence;
    char *quick_config_path;
    guint quick_save_source_id;
    guint quick_loop_source_id;
    guint quick_loop_position;
    SlSerialSession session;
    ViewMode view_mode;
} AppState;

struct AppController {
    GtkApplication *application;
    GtkWidget *window;
    GtkNotebook *notebook;
    GtkLabel *session_count_label;
    GPtrArray *sessions;
    guint next_session_id;
};

typedef struct {
    AppState *state;
    GtkWidget *container;
    GtkLabel *index_label;
    GtkEntry *payload_entry;
    GtkToggleButton *hex_toggle;
    GtkDropDown *ending_dropdown;
    GtkEntry *order_entry;
    GtkEntry *delay_entry;
    GtkButton *send_button;
    char *button_text;
    char *payload;
    char *ending;
    gboolean is_hex;
    guint order;
    guint delay_ms;
    guint row_index;
} QuickRow;

static void stop_auto_send(AppState *state);
static void stop_quick_loop(AppState *state, gboolean add_log);
static void update_session_tab(AppState *state);
static AppState *active_session(AppController *controller);
static void app_state_free(gpointer data);
static void on_virtual_pair_delete(GtkButton *button, gpointer user_data);
static void update_virtual_pair_list(AppState *state);
static void virtual_pair_create_worker(GTask *task, gpointer source_object,
                                       gpointer task_data,
                                       GCancellable *cancellable);
static void virtual_pair_delete_worker(GTask *task, gpointer source_object,
                                       gpointer task_data,
                                       GCancellable *cancellable);
static void on_virtual_pair_create_finished(GObject *source,
                                            GAsyncResult *result,
                                            gpointer user_data);
static void on_virtual_pair_delete_finished(GObject *source,
                                            GAsyncResult *result,
                                            gpointer user_data);

enum {
    DISPLAY_MAX_LINES = 20000,
    LOG_FILE_MAX_BYTES = 10 * 1024 * 1024
};

#ifdef __APPLE__
static void configure_macos_bundle(void) {
    char executable_path[PATH_MAX];
    uint32_t path_size = sizeof(executable_path);
    if (_NSGetExecutablePath(executable_path, &path_size) != 0) {
        return;
    }

    char *macos_dir = g_path_get_dirname(executable_path);
    char *contents_dir = g_path_get_dirname(macos_dir);
    char *resources_dir = g_build_filename(contents_dir, "Resources", NULL);
    char *share_dir = g_build_filename(resources_dir, "share", NULL);
    char *schema_dir = g_build_filename(share_dir, "glib-2.0", "schemas", NULL);
    char *module_dir = g_build_filename(resources_dir, "lib", "gdk-pixbuf-2.0",
                                        "2.10.0", "loaders", NULL);
    char *font_config = g_build_filename(resources_dir, "etc", "fonts", "fonts.conf", NULL);
    char *query_loaders = g_build_filename(macos_dir, "gdk-pixbuf-query-loaders", NULL);
    char *cache_dir = g_build_filename(g_get_user_cache_dir(), "seriallab", NULL);
    char *module_cache = g_build_filename(cache_dir, "loaders.cache", NULL);

    if (g_file_test(resources_dir, G_FILE_TEST_IS_DIR)) {
        g_setenv("XDG_DATA_DIRS", share_dir, TRUE);
        g_setenv("GSETTINGS_SCHEMA_DIR", schema_dir, TRUE);
        g_setenv("GDK_PIXBUF_MODULEDIR", module_dir, TRUE);
        g_setenv("GDK_PIXBUF_MODULE_FILE", module_cache, TRUE);
        g_setenv("FONTCONFIG_FILE", font_config, TRUE);

        char *output = NULL;
        char *arguments[] = {query_loaders, NULL};
        if (g_spawn_sync(NULL, arguments, NULL, 0, NULL, NULL,
                         &output, NULL, NULL, NULL) && output != NULL) {
            g_mkdir_with_parents(cache_dir, 0700);
            g_file_set_contents(module_cache, output, -1, NULL);
        }
        g_free(output);
    }

    g_free(module_cache);
    g_free(cache_dir);
    g_free(query_loaders);
    g_free(font_config);
    g_free(module_dir);
    g_free(schema_dir);
    g_free(share_dir);
    g_free(resources_dir);
    g_free(contents_dir);
    g_free(macos_dir);
}
#endif

static const char *APP_CSS_BASE =
    "* { font-family: 'SF Pro Text', 'PingFang SC', 'Segoe UI Variable Text', 'Microsoft YaHei UI', 'Noto Sans CJK SC', sans-serif; font-size: 10px; color: #c8d1dc; }"
    "window, window.background { background: #08131f; color: #c8d1dc; }"
    "button, entry, dropdown > button, spinbutton { min-height: 27px; border-radius: 5px; border: 1px solid #273848; background: #111f2c; color: #d5dde6; box-shadow: none; }"
    "button { padding: 0 8px; font-weight: 600; }"
    "button:hover { background: #172b3c; border-color: #385269; }"
    "button:disabled { opacity: 0.42; }"
    "entry { padding: 0 8px; caret-color: #50a7ff; }"
    "entry:focus, dropdown > button:focus { border-color: #3b82d0; box-shadow: 0 0 0 1px #3b82d0; }"
    "dropdown > button { padding: 0 7px; }"
    "popover { background: transparent; color: #d5dde6; }"
    "popover > contents, popover contents { background: #132331; color: #d5dde6; border: 1px solid #31485d; border-radius: 6px; }"
    "popover listview, popover list, popover .view { background: #132331; color: #d5dde6; }"
    "popover listview row, popover list row { min-height: 27px; padding: 1px 7px; background: #132331; color: #d5dde6; }"
    "popover listview row label, popover list row label { color: #d5dde6; }"
    "popover listview row:hover, popover list row:hover { background: #1a3244; }"
    "popover listview row:selected, popover list row:selected { background: #20537b; color: #f4f8fc; }"
    "popover listview row:selected label, popover list row:selected label { color: #f4f8fc; }"
    "scrollbar slider { background: #33495d; min-width: 5px; min-height: 5px; border-radius: 3px; }"
    ".app-header { min-height: 42px; background: #0a1622; border-bottom: 1px solid #233342; padding: 5px 12px; }"
    ".brand { color: #f3f7fb; font-weight: 700; font-size: 14px; letter-spacing: 0.2px; }"
    ".brand-icon { color: #42a5ff; }"
    ".topbar { background: #0d1a26; border-bottom: 1px solid #263847; padding: 7px 12px; }"
    ".connection-hotspot { min-width: 360px; min-height: 29px; padding: 0 12px; background: #0d1b28; border-color: #263949; border-radius: 7px; }"
    ".connected-shell .connection-hotspot { color: #7fda67; border-color: #31523c; }"
    ".virtual-pair-row { background: #101e2a; border: 1px solid #293d4e; border-radius: 6px; padding: 8px; }"
    ".port-path { font-family: 'SF Mono', 'JetBrains Mono', 'Cascadia Mono', 'Noto Sans Mono', monospace; font-size: 9px; color: #8fa6ba; }"
    ".sidebar { min-width: 68px; background: #0a1622; border-right: 1px solid #233342; padding: 8px 6px; }"
    ".nav-button { min-width: 56px; min-height: 54px; padding: 5px 3px; border-color: transparent; background: transparent; border-radius: 7px; font-weight: 500; }"
    ".nav-button:hover { background: #112332; }"
    ".nav-button:checked, .nav-selected { color: #57adff; background: #11283a; border-left: 2px solid #4da5ff; }"
    ".nav-label { font-size: 9px; }"
    ".section-title { color: #8395a5; font-size: 9px; font-weight: 700; letter-spacing: 0.25px; }";

static const char *APP_CSS_WINDOW_CONTROLS =
    ".window-control { min-width: 34px; min-height: 27px; padding: 0; background: #101f2c; color: #aebdca; border: 1px solid #2a3e4e; border-radius: 6px; box-shadow: none; }"
    ".window-control image { color: #aebdca; -gtk-icon-shadow: none; }"
    ".window-control:hover { color: #ffffff; box-shadow: inset 0 0 0 1px currentColor; }"
    ".window-control:hover image { color: #ffffff; -gtk-icon-shadow: 0 1px #142433; }"
    ".window-close:hover { background: #c94852; border-color: #f07a82; }"
    ".window-minimize:hover { background: #b88027; border-color: #efbd5d; }"
    ".window-maximize:hover { background: #27875a; border-color: #63c993; }"
    ".window-control:active { background: #1d4a6d; border-color: #98cff8; }"
    "headerbar windowcontrols button.titlebutton { min-width: 34px; min-height: 27px; padding: 0; background-color: #101f2c; color: #9fb1c1; border: 1px solid #2a3e4e; border-radius: 6px; box-shadow: none; }"
    "windowcontrols button.titlebutton image { color: #9fb1c1; -gtk-icon-shadow: none; }"
    "headerbar windowcontrols button.titlebutton:hover { background-color: #285f8c; color: #ffffff; border-color: #74bdf5; box-shadow: inset 0 0 0 1px #74bdf5; }"
    "headerbar windowcontrols button.titlebutton:hover image { color: #ffffff; -gtk-icon-shadow: 0 1px #173149; }"
    "headerbar windowcontrols button.titlebutton.close:hover { background-color: #c94852; border-color: #f07a82; box-shadow: inset 0 0 0 1px #f07a82; }"
    "headerbar windowcontrols button.titlebutton.minimize:hover { background-color: #b88027; border-color: #efbd5d; box-shadow: inset 0 0 0 1px #efbd5d; }"
    "headerbar windowcontrols button.titlebutton.maximize:hover { background-color: #27875a; border-color: #63c993; box-shadow: inset 0 0 0 1px #63c993; }"
    "headerbar windowcontrols button.titlebutton:active { background-color: #1d4a6d; border-color: #98cff8; box-shadow: inset 0 0 0 1px #98cff8; }";

static const char *APP_CSS_TABS =
    ".session-notebook { background: #08131f; }"
    ".session-notebook > header { min-height: 52px; padding: 0 10px; background: #0a1622; border-bottom: 1px solid #263847; }"
    ".session-notebook > header tabs { margin: 0; }"
    ".session-notebook > header tab { min-width: 210px; min-height: 48px; padding: 0; margin: 0 2px 0 0; background: #0d1a26; border: 1px solid #203444; border-bottom: 0; border-radius: 7px 7px 0 0; }"
    ".session-notebook > header tab:checked { background: #112332; border-color: #2d526e; box-shadow: inset 0 2px #39a8f6; }"
    ".session-tab { min-width: 200px; padding: 4px 6px 3px 8px; }"
    ".session-tab-title { color: #d9e2ea; font-size: 10px; font-weight: 700; }"
    ".session-tab-subtitle { color: #8296a7; font-family: 'SF Mono', 'JetBrains Mono', 'Cascadia Mono', monospace; font-size: 8px; }"
    ".session-tab-status { color: #718394; font-size: 11px; }"
    ".tab-connected { color: #79d764; }"
    ".tab-disconnected { color: #718394; }"
    ".session-tab-badge { min-width: 18px; min-height: 18px; padding: 0 4px; color: #fff3d5; background: #9b681d; border-radius: 5px; font-size: 8px; font-weight: 700; }"
    ".session-tab-close { min-width: 24px; min-height: 24px; padding: 0; border-color: transparent; background: transparent; }"
    ".session-tab-close:hover { color: #ffffff; background: #4c2730; border-color: #8d4653; }"
    ".session-tab-close.close-armed { color: #ffffff; background: #c94852; border-color: #f07a82; }"
    ".new-session-button { min-width: 36px; min-height: 32px; padding: 0; margin: 7px 3px; color: #69b8ff; border-color: #2c4b63; background: #102231; }"
    ".session-count { color: #8296a7; font-size: 9px; }";

static const char *APP_CSS_WORKSPACE =
    ".monitor-toolbar { min-height: 36px; background: #0b1824; border-bottom: 1px solid #263847; padding: 4px 12px; }"
    ".stat-label { color: #b7c4d0; font-family: 'SF Mono', 'JetBrains Mono', 'Cascadia Mono', monospace; font-size: 10px; }"
    ".rx-stat { color: #83dc69; }"
    ".tx-stat { color: #5ca6ff; }"
    ".column-header { background: #101e2a; border-bottom: 1px solid #213545; padding: 5px 14px; color: #90a1b1; }"
    ".settings-strip { background: #0e1c28; border-bottom: 1px solid #273a49; padding: 5px 10px; }"
    ".monitor-frame { margin: 0; border: 1px solid #273b4c; border-radius: 6px; background: #07131e; }"
    ".monitor { background: #07131e; color: #c8d4df; font-family: 'SF Mono', 'JetBrains Mono', 'Cascadia Mono', 'Noto Sans Mono CJK SC', monospace; font-size: 10px; padding: 10px 14px; }"
    ".composer { background: #0b1824; border-top: 1px solid #273a49; padding: 6px 10px; }"
    ".composer-title { color: #e1e7ed; font-size: 11px; font-weight: 700; }"
    ".send-entry { min-height: 30px; font-family: 'SF Mono', 'JetBrains Mono', 'Cascadia Mono', monospace; background: #0d1b28; }"
    ".send-action { min-width: 78px; min-height: 30px; }"
    ".send-panel { background: #101e2a; border: 1px solid #2a4051; border-radius: 6px; padding: 7px 9px; }"
    ".panel-title { font-size: 9px; font-weight: 700; color: #8295a6; }"
    ".primary-button { background: #2e7dd7; color: #f7fbff; border-color: #438fdc; }"
    ".primary-button:hover { background: #388ce9; }"
    ".chip { min-height: 24px; border-radius: 5px; padding: 0 7px; background: #101f2c; }"
    ".chip:checked { background: #163a57; color: #68b7ff; border-color: #2e78b4; }"
    ".statusbar { min-height: 24px; background: #0a1622; border-top: 1px solid #233342; padding: 3px 10px; color: #8192a1; }"
    ".quick-panel { min-height: 208px; background: #0c1925; border-top: 1px solid #2a3d4d; padding: 7px 10px; }"
    ".quick-header { padding-bottom: 3px; }"
    ".quick-row { background: transparent; padding: 1px 0; }"
    ".quick-index { min-width: 24px; color: #8698a8; font-weight: 700; }"
    ".quick-payload { font-family: 'SF Mono', 'JetBrains Mono', 'Cascadia Mono', monospace; }"
    ".icon-button { min-width: 28px; padding: 0; }"
    ".connected { color: #83dc69; font-weight: 700; }"
    ".danger { color: #ff7f86; }";

static GtkWidget *make_label(const char *text, const char *css_class, float alignment) {
    GtkWidget *label = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(label), alignment);
    if (css_class != NULL) {
        gtk_widget_add_css_class(label, css_class);
    }
    return label;
}

static GtkWidget *make_dropdown(const char *const *items) {
    GtkStringList *model = gtk_string_list_new(items);
    return gtk_drop_down_new(G_LIST_MODEL(model), NULL);
}

static GtkWidget *make_field(const char *label_text, GtkWidget *control) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    gtk_widget_add_css_class(box, "field");
    gtk_box_append(GTK_BOX(box), make_label(label_text, "section-title", 0.0f));
    gtk_box_append(GTK_BOX(box), control);
    return box;
}

static GtkWidget *make_nav_content(const char *icon_name, const char *text) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    gtk_widget_set_halign(box, GTK_ALIGN_CENTER);
    GtkWidget *icon = gtk_image_new_from_icon_name(icon_name);
    gtk_image_set_pixel_size(GTK_IMAGE(icon), 17);
    gtk_box_append(GTK_BOX(box), icon);
    GtkWidget *label = make_label(text, "nav-label", 0.5f);
    gtk_box_append(GTK_BOX(box), label);
    return box;
}

static GtkWidget *make_nav_button(const char *icon_name, const char *text) {
    GtkWidget *button = gtk_button_new();
    gtk_widget_add_css_class(button, "nav-button");
    gtk_button_set_child(GTK_BUTTON(button), make_nav_content(icon_name, text));
    return button;
}

static char *application_directory(void) {
#ifdef _WIN32
    gunichar2 path_utf16[32768];
    const DWORD length = GetModuleFileNameW(NULL, path_utf16, G_N_ELEMENTS(path_utf16));
    if (length > 0 && length < G_N_ELEMENTS(path_utf16)) {
        char *path_utf8 = g_utf16_to_utf8(path_utf16, (glong)length, NULL, NULL, NULL);
        if (path_utf8 != NULL) {
            char *directory = g_path_get_dirname(path_utf8);
            g_free(path_utf8);
            return directory;
        }
    }
#elif defined(__APPLE__)
    char executable_path[PATH_MAX];
    uint32_t path_size = sizeof(executable_path);
    if (_NSGetExecutablePath(executable_path, &path_size) == 0) {
        char *canonical = g_canonicalize_filename(executable_path, NULL);
        char *macos_dir = g_path_get_dirname(canonical);
        char *macos_name = g_path_get_basename(macos_dir);
        if (g_strcmp0(macos_name, "MacOS") == 0) {
            char *contents_dir = g_path_get_dirname(macos_dir);
            char *contents_name = g_path_get_basename(contents_dir);
            if (g_strcmp0(contents_name, "Contents") == 0) {
                char *app_path = g_path_get_dirname(contents_dir);
                char *app_parent = g_path_get_dirname(app_path);
                g_free(app_path);
                g_free(contents_name);
                g_free(contents_dir);
                g_free(macos_name);
                g_free(macos_dir);
                g_free(canonical);
                return app_parent;
            }
            g_free(contents_name);
            g_free(contents_dir);
        }
        g_free(macos_name);
        g_free(canonical);
        return macos_dir;
    }
#else
    char executable_path[PATH_MAX];
    const ssize_t length = readlink("/proc/self/exe", executable_path,
                                    sizeof(executable_path) - 1);
    if (length > 0) {
        executable_path[length] = '\0';
        return g_path_get_dirname(executable_path);
    }
#endif
    return g_get_current_dir();
}

static char *effective_log_directory(const AppState *state) {
    if (state->log_directory != NULL && *state->log_directory != '\0') {
        return g_strdup(state->log_directory);
    }
    return application_directory();
}

static void update_log_directory_tooltip(AppState *state) {
    if (state->log_directory_button == NULL) {
        return;
    }
    char *directory = effective_log_directory(state);
    char *tooltip = g_strdup_printf("日志保存目录：%s", directory);
    gtk_widget_set_tooltip_text(GTK_WIDGET(state->log_directory_button), tooltip);
    g_free(tooltip);
    g_free(directory);
}

static void load_log_settings(AppState *state) {
    GKeyFile *key_file = g_key_file_new();
    if (g_key_file_load_from_file(key_file, state->settings_path,
                                  G_KEY_FILE_NONE, NULL)) {
        state->log_directory = g_key_file_get_string(key_file, "logging",
                                                     "directory", NULL);
        if (state->log_directory != NULL &&
            !g_file_test(state->log_directory, G_FILE_TEST_IS_DIR)) {
            g_clear_pointer(&state->log_directory, g_free);
        }
    }
    g_key_file_unref(key_file);
}

static void save_log_settings(AppState *state) {
    GKeyFile *key_file = g_key_file_new();
    if (state->log_directory != NULL && *state->log_directory != '\0') {
        g_key_file_set_string(key_file, "logging", "directory", state->log_directory);
    }
    gsize length = 0;
    char *contents = g_key_file_to_data(key_file, &length, NULL);
    char *directory = g_path_get_dirname(state->settings_path);
    g_mkdir_with_parents(directory, 0700);
    g_file_set_contents(state->settings_path, contents, (gssize)length, NULL);
    g_free(directory);
    g_free(contents);
    g_key_file_unref(key_file);
}

static void close_offline_log(AppState *state) {
    if (state->log_file != NULL) {
        fflush(state->log_file);
        fclose(state->log_file);
        state->log_file = NULL;
    }
    g_clear_pointer(&state->log_file_path, g_free);
    state->log_file_size = 0;
}

static gboolean open_next_offline_log(AppState *state) {
    char *directory = effective_log_directory(state);
    if (g_mkdir_with_parents(directory, 0755) != 0) {
        g_free(directory);
        return FALSE;
    }

    char *path = NULL;
    do {
        g_free(path);
        char *filename = state->log_file_sequence == 0
            ? g_strdup_printf("SerialLab_%s.log", state->log_session_stamp)
            : g_strdup_printf("SerialLab_%s_%03u.log", state->log_session_stamp,
                              state->log_file_sequence);
        path = g_build_filename(directory, filename, NULL);
        g_free(filename);
        if (g_file_test(path, G_FILE_TEST_EXISTS)) {
            state->log_file_sequence++;
        } else {
            break;
        }
    } while (TRUE);

    FILE *file = g_fopen(path, "wb");
    g_free(directory);
    if (file == NULL) {
        g_free(path);
        return FALSE;
    }
    state->log_file = file;
    state->log_file_path = path;
    state->log_file_size = 0;
    return TRUE;
}

static gboolean write_offline_log(AppState *state, const char *data, gsize length) {
    gsize offset = 0;
    while (offset < length) {
        if (state->log_file == NULL && !open_next_offline_log(state)) {
            return FALSE;
        }
        if (state->log_file_size >= LOG_FILE_MAX_BYTES) {
            close_offline_log(state);
            state->log_file_sequence++;
            continue;
        }
        const gsize available = LOG_FILE_MAX_BYTES - state->log_file_size;
        const gsize chunk = MIN(length - offset, available);
        const size_t written = fwrite(data + offset, 1, chunk, state->log_file);
        state->log_file_size += written;
        offset += written;
        if (written != chunk) {
            close_offline_log(state);
            return FALSE;
        }
        fflush(state->log_file);
    }
    return TRUE;
}

static void trim_display_lines(AppState *state) {
    const int line_count = gtk_text_buffer_get_line_count(state->log_buffer);
    const int excess = line_count - (DISPLAY_MAX_LINES + 1);
    if (excess <= 0) {
        return;
    }
    GtkTextIter start;
    GtkTextIter end;
    gtk_text_buffer_get_start_iter(state->log_buffer, &start);
    gtk_text_buffer_get_iter_at_line(state->log_buffer, &end, excess);
    gtk_text_buffer_delete(state->log_buffer, &start, &end);
}

static void update_monitor_stats(AppState *state) {
    if (state->rx_stat_label == NULL || state->tx_stat_label == NULL ||
        state->line_stat_label == NULL || state->log_buffer == NULL) {
        return;
    }
    char rx_text[64];
    char tx_text[64];
    char line_text[64];
    snprintf(rx_text, sizeof(rx_text), "RX  %" G_GUINT64_FORMAT "  (%.2f MB)",
             state->rx_bytes, (double)state->rx_bytes / (1024.0 * 1024.0));
    snprintf(tx_text, sizeof(tx_text), "TX  %" G_GUINT64_FORMAT "  (%.2f MB)",
             state->tx_bytes, (double)state->tx_bytes / (1024.0 * 1024.0));
    snprintf(line_text, sizeof(line_text), "行数  %d / %d",
             MAX(gtk_text_buffer_get_line_count(state->log_buffer) - 1, 0),
             DISPLAY_MAX_LINES);
    gtk_label_set_text(state->rx_stat_label, rx_text);
    gtk_label_set_text(state->tx_stat_label, tx_text);
    gtk_label_set_text(state->line_stat_label, line_text);
}

static void append_log(AppState *state, const char *direction, const char *content) {
    GtkTextIter end;
    char timestamp[24];
    char direction_field[8];
    const gint64 now_us = g_get_real_time();
    const time_t now = (time_t)(now_us / G_USEC_PER_SEC);
    const int milliseconds = (int)((now_us % G_USEC_PER_SEC) / 1000);
    struct tm local_time;

#ifdef _WIN32
    localtime_s(&local_time, &now);
#else
    localtime_r(&now, &local_time);
#endif
    snprintf(timestamp, sizeof(timestamp), "%02d:%02d:%02d.%03d  ",
             local_time.tm_hour, local_time.tm_min, local_time.tm_sec, milliseconds);
    snprintf(direction_field, sizeof(direction_field), "%-2s  ", direction);

    if (state->log_file != NULL) {
        GString *offline_line = g_string_new(NULL);
        if (state->show_timestamp == NULL ||
            gtk_toggle_button_get_active(state->show_timestamp)) {
            g_string_append(offline_line, timestamp);
        }
        if (state->show_direction == NULL ||
            gtk_toggle_button_get_active(state->show_direction)) {
            g_string_append(offline_line, direction_field);
        }
        g_string_append(offline_line, content);
        g_string_append_c(offline_line, '\n');
        if (!write_offline_log(state, offline_line->str, offline_line->len) &&
            state->logging_button != NULL) {
            state->logging_toggle_updating = TRUE;
            gtk_toggle_button_set_active(state->logging_button, FALSE);
            gtk_button_set_label(GTK_BUTTON(state->logging_button), "日志写入失败");
            gtk_widget_set_sensitive(GTK_WIDGET(state->log_directory_button), TRUE);
            state->logging_toggle_updating = FALSE;
        }
        g_string_free(offline_line, TRUE);
    }

    gtk_text_buffer_get_end_iter(state->log_buffer, &end);
    gtk_text_buffer_insert_with_tags(state->log_buffer, &end, timestamp, -1,
                                     state->timestamp_tag, NULL);
    gtk_text_buffer_insert_with_tags(state->log_buffer, &end, direction_field, -1,
                                     state->direction_tag, NULL);
    GtkTextTag *content_tag = state->status_content_tag;
    if (g_strcmp0(direction, "RX") == 0) {
        content_tag = state->rx_content_tag;
    } else if (g_strcmp0(direction, "TX") == 0) {
        content_tag = state->tx_content_tag;
    } else if (g_strcmp0(direction, "!!") == 0) {
        content_tag = state->error_content_tag;
    }
    gtk_text_buffer_insert_with_tags(state->log_buffer, &end, content, -1,
                                     content_tag, NULL);
    gtk_text_buffer_insert(state->log_buffer, &end, "\n", 1);
    trim_display_lines(state);
    update_monitor_stats(state);
    if (state->auto_scroll != NULL &&
        gtk_toggle_button_get_active(state->auto_scroll)) {
        gtk_text_view_scroll_mark_onscreen(state->log_view, state->log_end_mark);
    }
}

static char *format_received(const uint8_t *data, size_t length, ViewMode mode) {
    const size_t capacity = mode == VIEW_MIXED ? length * 5 + 16 : length * 3 + 16;
    char *result = g_malloc0(capacity);
    size_t offset = 0;

    if (mode == VIEW_ASCII || mode == VIEW_MIXED) {
        for (size_t i = 0; i < length && offset + 5 < capacity; ++i) {
            const unsigned char byte = data[i];
            if (byte == '\r') {
                result[offset++] = '\\'; result[offset++] = 'r';
            } else if (byte == '\n') {
                result[offset++] = '\\'; result[offset++] = 'n';
            } else if (isprint(byte)) {
                result[offset++] = (char)byte;
            } else {
                offset += (size_t)snprintf(result + offset, capacity - offset, "\\x%02X", byte);
            }
        }
    }

    if (mode == VIEW_MIXED && offset + 4 < capacity) {
        memcpy(result + offset, "  ·  ", strlen("  ·  "));
        offset += strlen("  ·  ");
    }
    if (mode == VIEW_HEX || mode == VIEW_MIXED) {
        for (size_t i = 0; i < length && offset + 4 < capacity; ++i) {
            offset += (size_t)snprintf(result + offset, capacity - offset,
                                       i + 1 == length ? "%02X" : "%02X ", data[i]);
        }
    }
    return result;
}

static gboolean drain_receive_buffer(gpointer user_data) {
    AppState *state = user_data;
    uint8_t data[4096];
    size_t count;
    gboolean received = FALSE;

    if (state->window == NULL || state->shutting_down) {
        sl_serial_session_ack_notification(&state->session);
        return G_SOURCE_REMOVE;
    }

    while ((count = sl_serial_session_read(&state->session, data, sizeof(data))) > 0) {
        received = TRUE;
        state->rx_bytes += count;
        char *formatted = format_received(data, count, state->view_mode);
        append_log(state, "RX", formatted);
        g_free(formatted);
    }
    if (received && state->controller != NULL &&
        active_session(state->controller) != state) {
        state->unread_count++;
        update_session_tab(state);
    }
    sl_serial_session_ack_notification(&state->session);
    return G_SOURCE_REMOVE;
}

static void on_serial_data_ready(void *user_data) {
    g_main_context_invoke(NULL, drain_receive_buffer, user_data);
}

static const char *selected_string(GtkDropDown *dropdown) {
    GListModel *model = gtk_drop_down_get_model(dropdown);
    const guint selected = gtk_drop_down_get_selected(dropdown);
    if (!GTK_IS_STRING_LIST(model) || selected == GTK_INVALID_LIST_POSITION ||
        selected >= g_list_model_get_n_items(model)) {
        return NULL;
    }
    return gtk_string_list_get_string(GTK_STRING_LIST(model), selected);
}

static void refresh_ports(AppState *state) {
    const char *selected = selected_string(state->port_dropdown);
    char *preferred = g_strdup(state->connected_port != NULL
                               ? state->connected_port : selected);
    GPtrArray *ports = sl_serial_list_ports();
    guint preferred_index = 0;
    gboolean preferred_found = FALSE;

    const guint item_count = ports->len > 0 ? ports->len : 1;
    const char **items = g_new0(const char *, item_count + 1);

    for (guint i = 0; i < ports->len; ++i) {
        const char *port = g_ptr_array_index(ports, i);
        items[i] = port;
        if (preferred != NULL && strcmp(preferred, port) == 0) {
            preferred_index = i;
            preferred_found = TRUE;
        }
    }
    if (ports->len == 0) {
        items[0] = "未发现串口";
    }
    gtk_string_list_splice(state->port_model, 0,
                           g_list_model_get_n_items(G_LIST_MODEL(state->port_model)),
                           items);
    gtk_drop_down_set_selected(state->port_dropdown,
                               preferred_found ? preferred_index : 0);
    g_free(items);
    g_ptr_array_unref(ports);
    g_free(preferred);
}

static void refresh_all_session_ports(AppController *controller) {
    if (controller == NULL || controller->sessions == NULL) {
        return;
    }
    for (guint i = 0; i < controller->sessions->len; ++i) {
        AppState *session_state = g_ptr_array_index(controller->sessions, i);
        if (session_state == NULL || session_state->shutting_down ||
            session_state->port_dropdown == NULL) {
            continue;
        }
        refresh_ports(session_state);
        update_session_tab(session_state);
    }
}

static gboolean hide_connection_bar(gpointer user_data) {
    AppState *state = user_data;
    state->connection_hide_source_id = 0;
    if (sl_serial_session_is_open(&state->session) && !state->connection_hovered) {
        gtk_revealer_set_reveal_child(state->connection_revealer, FALSE);
    }
    return G_SOURCE_REMOVE;
}

static void cancel_connection_hide(AppState *state) {
    if (state->connection_hide_source_id != 0) {
        g_source_remove(state->connection_hide_source_id);
        state->connection_hide_source_id = 0;
    }
}

static void schedule_connection_hide(AppState *state) {
    cancel_connection_hide(state);
    if (sl_serial_session_is_open(&state->session)) {
        state->connection_hide_source_id = g_timeout_add(450, hide_connection_bar, state);
    }
}

static void on_connection_enter(GtkEventControllerMotion *controller,
                                double x, double y, gpointer user_data) {
    (void)controller;
    (void)x;
    (void)y;
    AppState *state = user_data;
    state->connection_hovered = TRUE;
    cancel_connection_hide(state);
    if (sl_serial_session_is_open(&state->session)) {
        gtk_revealer_set_reveal_child(state->connection_revealer, TRUE);
    }
}

static void on_connection_leave(GtkEventControllerMotion *controller, gpointer user_data) {
    (void)controller;
    AppState *state = user_data;
    state->connection_hovered = FALSE;
    schedule_connection_hide(state);
}

static void on_connection_hotspot_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    AppState *state = user_data;
    cancel_connection_hide(state);
    gtk_revealer_set_reveal_child(state->connection_revealer, TRUE);
}

static void set_connection_ui(AppState *state, gboolean connected) {
    gtk_button_set_label(state->connect_button, connected ? "断开" : "连接");
    gtk_label_set_text(state->connection_label, connected ? "● 已连接" : "○ 未连接");
    if (state->connection_hotspot != NULL) {
        gtk_button_set_label(GTK_BUTTON(state->connection_hotspot),
                             connected ? "● 已连接  ·  移入显示连接设置 ⌄"
                                       : "○ 未连接  ·  配置串口 ⌄");
        gtk_widget_set_visible(state->connection_hotspot, connected);
    }
    if (connected) {
        gtk_widget_add_css_class(GTK_WIDGET(state->connection_label), "connected");
    } else {
        gtk_widget_remove_css_class(GTK_WIDGET(state->connection_label), "connected");
    }
    gtk_widget_set_sensitive(GTK_WIDGET(state->port_dropdown), !connected);
    gtk_widget_set_sensitive(GTK_WIDGET(state->baud_dropdown), !connected);
    gtk_widget_set_sensitive(GTK_WIDGET(state->data_bits_dropdown), !connected);
    gtk_widget_set_sensitive(GTK_WIDGET(state->parity_dropdown), !connected);
    gtk_widget_set_sensitive(GTK_WIDGET(state->stop_bits_dropdown), !connected);
    gtk_widget_set_sensitive(GTK_WIDGET(state->flow_control_dropdown), !connected);
    if (connected) {
        gtk_widget_add_css_class(state->connection_shell, "connected-shell");
        schedule_connection_hide(state);
    } else {
        cancel_connection_hide(state);
        gtk_widget_remove_css_class(state->connection_shell, "connected-shell");
        gtk_revealer_set_reveal_child(state->connection_revealer, TRUE);
    }
    update_session_tab(state);
}

static void on_connect_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    AppState *state = user_data;

    if (sl_serial_session_is_open(&state->session)) {
        stop_auto_send(state);
        stop_quick_loop(state, FALSE);
        sl_serial_session_close(&state->session);
        g_clear_pointer(&state->connected_port, g_free);
        set_connection_ui(state, FALSE);
        append_log(state, "--", "串口已断开");
        return;
    }

    const char *port_name = selected_string(state->port_dropdown);
    const char *baud_text = selected_string(state->baud_dropdown);
    const char *data_bits_text = selected_string(state->data_bits_dropdown);
    const char *stop_bits_text = selected_string(state->stop_bits_dropdown);
    if (port_name == NULL || strcmp(port_name, "未发现串口") == 0) {
        append_log(state, "!!", "未发现可用串口");
        return;
    }

    SlSerialConfig config = sl_serial_config_default();
    config.baud_rate = atoi(baud_text);
    config.data_bits = atoi(data_bits_text);
    config.stop_bits = atoi(stop_bits_text);
    switch (gtk_drop_down_get_selected(state->parity_dropdown)) {
        case 1: config.parity = SL_PARITY_EVEN; break;
        case 2: config.parity = SL_PARITY_ODD; break;
        default: config.parity = SL_PARITY_NONE; break;
    }
    switch (gtk_drop_down_get_selected(state->flow_control_dropdown)) {
        case 1: config.flow_control = SL_FLOW_CONTROL_RTS_CTS; break;
        case 2: config.flow_control = SL_FLOW_CONTROL_XON_XOFF; break;
        default: config.flow_control = SL_FLOW_CONTROL_NONE; break;
    }

    if (sl_serial_session_open(&state->session, port_name, &config) == 0) {
        g_free(state->connected_port);
        state->connected_port = g_strdup(port_name);
        set_connection_ui(state, TRUE);
        char summary[320];
        static const char parity_summary_codes[] = {'N', 'E', 'O'};
        snprintf(summary, sizeof(summary), "● 已连接    %s    %s    %d%c%d    ⌄",
                 port_name, baud_text, config.data_bits,
                 parity_summary_codes[config.parity], config.stop_bits);
        gtk_button_set_label(GTK_BUTTON(state->connection_hotspot), summary);
        update_session_tab(state);
        char message[256];
        static const char parity_codes[] = {'N', 'E', 'O'};
        const char *flow_text = selected_string(state->flow_control_dropdown);
        snprintf(message, sizeof(message), "已连接 %s @ %s %d%c%d，流控 %s",
                 port_name, baud_text, config.data_bits, parity_codes[config.parity],
                 config.stop_bits, flow_text);
        append_log(state, "--", message);
    } else {
        append_log(state, "!!", "打开串口失败，请检查占用与权限");
    }
}

static int hex_to_bytes(const char *text, uint8_t **output, size_t *output_length) {
    GByteArray *bytes = g_byte_array_new();
    int high_nibble = -1;

    for (const char *cursor = text; *cursor != '\0'; ++cursor) {
        if (isspace((unsigned char)*cursor)) {
            continue;
        }
        const int value = g_ascii_xdigit_value(*cursor);
        if (value < 0) {
            g_byte_array_unref(bytes);
            return -1;
        }
        if (high_nibble < 0) {
            high_nibble = value;
        } else {
            const uint8_t byte = (uint8_t)((high_nibble << 4) | value);
            g_byte_array_append(bytes, &byte, 1);
            high_nibble = -1;
        }
    }
    if (high_nibble >= 0) {
        g_byte_array_unref(bytes);
        return -1;
    }

    *output_length = bytes->len;
    *output = g_byte_array_free(bytes, FALSE);
    return 0;
}

static void append_line_ending(const char *ending, uint8_t **bytes, size_t *length) {
    static const uint8_t cr[] = {'\r'};
    static const uint8_t lf[] = {'\n'};
    static const uint8_t crlf[] = {'\r', '\n'};
    const uint8_t *suffix = NULL;
    size_t suffix_length = 0;

    if (g_strcmp0(ending, "CR") == 0) {
        suffix = cr;
        suffix_length = sizeof(cr);
    } else if (g_strcmp0(ending, "LF") == 0) {
        suffix = lf;
        suffix_length = sizeof(lf);
    } else if (g_strcmp0(ending, "CRLF") == 0) {
        suffix = crlf;
        suffix_length = sizeof(crlf);
    }

    if (suffix_length > 0) {
        *bytes = g_realloc(*bytes, *length + suffix_length);
        memcpy(*bytes + *length, suffix, suffix_length);
        *length += suffix_length;
    }
}

static int build_send_payload(AppState *state, uint8_t **output, size_t *output_length) {
    const char *text = gtk_editable_get_text(GTK_EDITABLE(state->send_entry));
    uint8_t *bytes = NULL;
    size_t length = 0;

    if (gtk_toggle_button_get_active(state->hex_send)) {
        if (hex_to_bytes(text, &bytes, &length) != 0) {
            append_log(state, "!!", "HEX 输入必须由成对的十六进制数字组成");
            return -1;
        }
    } else {
        length = strlen(text);
        bytes = g_memdup2(text, length);
    }

    append_line_ending(selected_string(state->line_ending_dropdown), &bytes, &length);
    *output = bytes;
    *output_length = length;
    return 0;
}

static gboolean send_payload_bytes(AppState *state, const uint8_t *bytes, size_t length) {
    if (!sl_serial_session_is_open(&state->session)) {
        append_log(state, "!!", "请先连接串口");
        return FALSE;
    }
    if (length == 0) {
        append_log(state, "!!", "发送内容为空");
        return FALSE;
    }

    gboolean succeeded = FALSE;
    if (length > 0 && sl_serial_session_write(&state->session, bytes, length) >= 0) {
        state->tx_bytes += length;
        char *formatted = format_received(bytes, length, state->view_mode);
        append_log(state, "TX", formatted);
        g_free(formatted);
        succeeded = TRUE;
    } else {
        append_log(state, "!!", "发送失败");
    }
    return succeeded;
}

static gboolean send_current_payload(AppState *state) {
    uint8_t *bytes = NULL;
    size_t length = 0;

    if (build_send_payload(state, &bytes, &length) != 0) {
        return FALSE;
    }
    const gboolean succeeded = send_payload_bytes(state, bytes, length);
    g_free(bytes);
    return succeeded;
}

static void on_send_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    send_current_payload(user_data);
}

static void on_send_entry_activate(GtkEntry *entry, gpointer user_data) {
    (void)entry;
    on_send_clicked(NULL, user_data);
}

static void set_auto_send_controls(AppState *state, gboolean running) {
    gtk_button_set_label(state->auto_send_button, running ? "停止自动发送" : "开始自动发送");
    gtk_widget_set_sensitive(GTK_WIDGET(state->send_entry), !running);
    gtk_widget_set_sensitive(GTK_WIDGET(state->send_button), !running);
    gtk_widget_set_sensitive(GTK_WIDGET(state->hex_send), !running);
    gtk_widget_set_sensitive(GTK_WIDGET(state->line_ending_dropdown), !running);
    gtk_widget_set_sensitive(GTK_WIDGET(state->auto_interval), !running);
    gtk_widget_set_sensitive(GTK_WIDGET(state->auto_forever), !running);
    gtk_widget_set_sensitive(GTK_WIDGET(state->auto_count),
                             !running && !gtk_toggle_button_get_active(state->auto_forever));
    gtk_widget_set_sensitive(GTK_WIDGET(state->send_settings_toggle), !running);
    if (running) {
        gtk_toggle_button_set_active(state->send_settings_toggle, TRUE);
        gtk_revealer_set_reveal_child(state->send_settings_revealer, TRUE);
    }
}

static void stop_auto_send(AppState *state) {
    if (state->auto_send_source_id != 0) {
        g_source_remove(state->auto_send_source_id);
        state->auto_send_source_id = 0;
    }
    state->auto_send_sent = 0;
    state->auto_send_target = 0;
    if (state->auto_send_button != NULL) {
        set_auto_send_controls(state, FALSE);
    }
}

static gboolean auto_send_tick(gpointer user_data) {
    AppState *state = user_data;
    if (state->window == NULL || !send_current_payload(state)) {
        state->auto_send_source_id = 0;
        stop_auto_send(state);
        return G_SOURCE_REMOVE;
    }

    ++state->auto_send_sent;
    if (state->auto_send_target > 0 &&
        state->auto_send_sent >= state->auto_send_target) {
        state->auto_send_source_id = 0;
        set_auto_send_controls(state, FALSE);
        append_log(state, "--", "自动发送已完成");
        state->auto_send_sent = 0;
        state->auto_send_target = 0;
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static void on_auto_send_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    AppState *state = user_data;
    if (state->auto_send_source_id != 0) {
        stop_auto_send(state);
        append_log(state, "--", "自动发送已停止");
        return;
    }
    if (!sl_serial_session_is_open(&state->session)) {
        append_log(state, "!!", "请先连接串口");
        return;
    }

    state->auto_send_sent = 0;
    state->auto_send_target = gtk_toggle_button_get_active(state->auto_forever)
        ? 0u : (guint)gtk_spin_button_get_value_as_int(state->auto_count);
    set_auto_send_controls(state, TRUE);

    if (!send_current_payload(state)) {
        stop_auto_send(state);
        return;
    }
    ++state->auto_send_sent;
    if (state->auto_send_target == 1) {
        set_auto_send_controls(state, FALSE);
        append_log(state, "--", "自动发送已完成");
        state->auto_send_sent = 0;
        state->auto_send_target = 0;
        return;
    }

    const guint interval = (guint)gtk_spin_button_get_value_as_int(state->auto_interval);
    state->auto_send_source_id = g_timeout_add_full(G_PRIORITY_DEFAULT, interval,
                                                     auto_send_tick, state, NULL);
}

static void on_auto_forever_toggled(GtkToggleButton *button, gpointer user_data) {
    AppState *state = user_data;
    gtk_widget_set_sensitive(GTK_WIDGET(state->auto_count),
                             !gtk_toggle_button_get_active(button));
}

static void on_mode_toggled(GtkToggleButton *button, gpointer user_data) {
    if (!gtk_toggle_button_get_active(button)) {
        return;
    }
    AppState *state = user_data;
    if (button == state->hex_button) {
        state->view_mode = VIEW_HEX;
    } else if (button == state->mixed_button) {
        state->view_mode = VIEW_MIXED;
    } else {
        state->view_mode = VIEW_ASCII;
    }
}

static void on_clear_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    AppState *state = user_data;
    gtk_text_buffer_set_text(state->log_buffer, "", -1);
    update_monitor_stats(state);
}

static void on_metadata_toggled(GtkToggleButton *button, gpointer user_data) {
    (void)button;
    AppState *state = user_data;
    g_object_set(state->timestamp_tag, "invisible",
                 !gtk_toggle_button_get_active(state->show_timestamp), NULL);
    g_object_set(state->direction_tag, "invisible",
                 !gtk_toggle_button_get_active(state->show_direction), NULL);
}

static void on_settings_toggled(GtkToggleButton *button, gpointer user_data) {
    GtkRevealer *revealer = GTK_REVEALER(user_data);
    const gboolean expanded = gtk_toggle_button_get_active(button);
    const char *name = g_object_get_data(G_OBJECT(button), "settings-name");
    char *label = g_strdup_printf(expanded ? "收起%s" : "%s", name);
    gtk_button_set_label(GTK_BUTTON(button), label);
    g_free(label);
    gtk_revealer_set_reveal_child(revealer, expanded);
}

static void quick_row_free(gpointer data) {
    QuickRow *row = data;
    g_free(row->button_text);
    g_free(row->payload);
    g_free(row->ending);
    g_free(row);
}

static void quick_update_indices(AppState *state) {
    for (guint i = 0; i < state->quick_rows->len; ++i) {
        QuickRow *row = g_ptr_array_index(state->quick_rows, i);
        row->row_index = i;
        char index[16];
        snprintf(index, sizeof(index), "%02u", i + 1);
        gtk_label_set_text(row->index_label, index);
        gtk_button_set_label(row->send_button,
                             row->button_text != NULL && *row->button_text != '\0'
                                 ? row->button_text : index);
        const char *visible_text = row->button_text != NULL && *row->button_text != '\0'
            ? row->button_text : index;
        char *tooltip = g_strdup_printf("左键发送；右键编辑按钮文字（当前：%s）", visible_text);
        gtk_widget_set_tooltip_text(GTK_WIDGET(row->send_button), tooltip);
        g_free(tooltip);
    }
    char count[48];
    const gboolean running = state->quick_loop_source_id != 0 ||
                             (state->quick_sequence != NULL &&
                              state->quick_sequence->len > 0);
    snprintf(count, sizeof(count), "%s  ·  %u / 99",
             running ? "发送中" : "已停止", state->quick_rows->len);
    gtk_label_set_text(state->quick_count_label, count);
    gtk_widget_set_sensitive(GTK_WIDGET(state->quick_add_button),
                             state->quick_rows->len < 99);
}

static gboolean quick_save_now(gpointer user_data) {
    AppState *state = user_data;
    state->quick_save_source_id = 0;
    if (state->quick_rows == NULL || state->quick_config_path == NULL) {
        return G_SOURCE_REMOVE;
    }

    GKeyFile *config = g_key_file_new();
    g_key_file_set_integer(config, "meta", "count", (gint)state->quick_rows->len);
    for (guint i = 0; i < state->quick_rows->len; ++i) {
        QuickRow *row = g_ptr_array_index(state->quick_rows, i);
        char group[32];
        snprintf(group, sizeof(group), "command-%u", i + 1);
        g_key_file_set_string(config, group, "button_text",
                              row->button_text != NULL ? row->button_text : "");
        g_key_file_set_string(config, group, "payload",
                              row->payload != NULL ? row->payload : "");
        g_key_file_set_boolean(config, group, "hex", row->is_hex);
        g_key_file_set_string(config, group, "ending",
                              row->ending != NULL ? row->ending : "无");
        g_key_file_set_integer(config, group, "order", (gint)row->order);
        g_key_file_set_integer(config, group, "delay_ms", (gint)row->delay_ms);
    }

    gsize length = 0;
    char *contents = g_key_file_to_data(config, &length, NULL);
    char *directory = g_path_get_dirname(state->quick_config_path);
    GError *error = NULL;
    g_mkdir_with_parents(directory, 0700);
    if (!g_file_set_contents(state->quick_config_path, contents, (gssize)length, &error)) {
        append_log(state, "!!", error->message);
        g_clear_error(&error);
    } else {
        g_chmod(state->quick_config_path, 0600);
    }
    g_free(directory);
    g_free(contents);
    g_key_file_unref(config);
    return G_SOURCE_REMOVE;
}

static void quick_schedule_save(AppState *state) {
    if (state->quick_save_source_id != 0) {
        g_source_remove(state->quick_save_source_id);
    }
    state->quick_save_source_id = g_timeout_add(450, quick_save_now, state);
}

static void on_quick_value_changed(GtkEditable *editable, gpointer user_data) {
    QuickRow *row = user_data;
    g_free(row->payload);
    row->payload = g_strdup(gtk_editable_get_text(editable));
    quick_schedule_save(row->state);
}

static void on_quick_toggle_changed(GtkToggleButton *button, gpointer user_data) {
    QuickRow *row = user_data;
    row->is_hex = gtk_toggle_button_get_active(button);
    quick_schedule_save(row->state);
}

static void on_quick_ending_changed(GObject *object, GParamSpec *spec, gpointer user_data) {
    (void)object;
    (void)spec;
    QuickRow *row = user_data;
    g_free(row->ending);
    row->ending = g_strdup(selected_string(row->ending_dropdown));
    quick_schedule_save(row->state);
}

static gboolean parse_quick_number(GtkEntry *entry, guint maximum, guint *value) {
    const char *text = gtk_editable_get_text(GTK_EDITABLE(entry));
    if (*text == '\0') {
        *value = 0;
        gtk_widget_remove_css_class(GTK_WIDGET(entry), "error");
        return TRUE;
    }
    for (const char *cursor = text; *cursor != '\0'; ++cursor) {
        if (!g_ascii_isdigit(*cursor)) {
            gtk_widget_add_css_class(GTK_WIDGET(entry), "error");
            return FALSE;
        }
    }
    const guint64 parsed = g_ascii_strtoull(text, NULL, 10);
    if (parsed > maximum) {
        gtk_widget_add_css_class(GTK_WIDGET(entry), "error");
        return FALSE;
    }
    *value = (guint)parsed;
    gtk_widget_remove_css_class(GTK_WIDGET(entry), "error");
    return TRUE;
}

static void on_quick_order_changed(GtkEditable *editable, gpointer user_data) {
    QuickRow *row = user_data;
    guint value;
    if (parse_quick_number(GTK_ENTRY(editable), 99, &value)) {
        row->order = value;
        quick_schedule_save(row->state);
    }
}

static void on_quick_delay_changed(GtkEditable *editable, gpointer user_data) {
    QuickRow *row = user_data;
    guint value;
    if (parse_quick_number(GTK_ENTRY(editable), 99999, &value)) {
        row->delay_ms = value;
        quick_schedule_save(row->state);
    }
}

static gboolean quick_send_row(QuickRow *row) {
    uint8_t *bytes = NULL;
    size_t length = 0;

    if (row->is_hex) {
        if (hex_to_bytes(row->payload, &bytes, &length) != 0) {
            append_log(row->state, "!!", "多条发送中的 HEX 内容格式错误");
            return FALSE;
        }
    } else {
        length = strlen(row->payload);
        bytes = g_memdup2(row->payload, length);
    }
    append_line_ending(row->ending, &bytes, &length);
    const gboolean succeeded = send_payload_bytes(row->state, bytes, length);
    g_free(bytes);
    return succeeded;
}

static void on_quick_send_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    quick_send_row(user_data);
}

static guint quick_ending_index(const char *ending) {
    if (g_strcmp0(ending, "CR") == 0) return 1;
    if (g_strcmp0(ending, "LF") == 0) return 2;
    if (g_strcmp0(ending, "CRLF") == 0) return 3;
    return 0;
}

static void save_button_text_window(GtkWindow *window) {
    QuickRow *row = g_object_get_data(G_OBJECT(window), "quick-row");
    GtkEntry *entry = g_object_get_data(G_OBJECT(window), "button-text-entry");
    g_free(row->button_text);
    row->button_text = g_strdup(gtk_editable_get_text(GTK_EDITABLE(entry)));
    quick_update_indices(row->state);
    quick_schedule_save(row->state);
    gtk_window_destroy(window);
}

static void on_button_text_save_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    save_button_text_window(GTK_WINDOW(user_data));
}

static void on_button_text_cancel_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    gtk_window_destroy(GTK_WINDOW(user_data));
}

static void on_button_text_entry_activate(GtkEntry *entry, gpointer user_data) {
    (void)entry;
    save_button_text_window(GTK_WINDOW(user_data));
}

static void on_send_button_right_pressed(GtkGestureClick *gesture, gint press_count,
                                         double x, double y, gpointer user_data) {
    (void)gesture;
    (void)press_count;
    (void)x;
    (void)y;
    QuickRow *row = user_data;
    GtkWidget *dialog = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(dialog), "编辑发送按钮文字");
    gtk_window_set_transient_for(GTK_WINDOW(dialog), GTK_WINDOW(row->state->window));
    gtk_window_set_modal(GTK_WINDOW(dialog), TRUE);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dialog), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 360, -1);

    GtkWidget *content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_top(content, 12);
    gtk_widget_set_margin_bottom(content, 12);
    gtk_widget_set_margin_start(content, 14);
    gtk_widget_set_margin_end(content, 14);
    GtkWidget *label = make_label("按钮文字（留空时使用数字编号）", "panel-title", 0.0f);
    gtk_box_append(GTK_BOX(content), label);
    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_max_length(GTK_ENTRY(entry), 32);
    gtk_editable_set_text(GTK_EDITABLE(entry),
                          row->button_text != NULL ? row->button_text : "");
    gtk_widget_set_hexpand(entry, TRUE);
    gtk_box_append(GTK_BOX(content), entry);

    GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_set_halign(actions, GTK_ALIGN_END);
    GtkWidget *cancel_button = gtk_button_new_with_label("取消");
    GtkWidget *save_button = gtk_button_new_with_label("保存");
    gtk_widget_add_css_class(save_button, "primary-button");
    gtk_box_append(GTK_BOX(actions), cancel_button);
    gtk_box_append(GTK_BOX(actions), save_button);
    gtk_box_append(GTK_BOX(content), actions);
    gtk_window_set_child(GTK_WINDOW(dialog), content);

    g_object_set_data(G_OBJECT(dialog), "quick-row", row);
    g_object_set_data(G_OBJECT(dialog), "button-text-entry", entry);
    g_signal_connect(cancel_button, "clicked",
                     G_CALLBACK(on_button_text_cancel_clicked), dialog);
    g_signal_connect(save_button, "clicked",
                     G_CALLBACK(on_button_text_save_clicked), dialog);
    g_signal_connect(entry, "activate",
                     G_CALLBACK(on_button_text_entry_activate), dialog);
    gtk_window_present(GTK_WINDOW(dialog));
    gtk_widget_grab_focus(entry);
    gtk_editable_select_region(GTK_EDITABLE(entry), 0, -1);
}

static QuickRow *quick_add_row(AppState *state, const char *name, const char *payload,
                               gboolean is_hex, const char *ending,
                               guint order, guint delay_ms) {
    if (state->quick_rows->len >= 99) {
        return NULL;
    }

    static const char *line_endings[] = {"无", "CR", "LF", "CRLF", NULL};
    QuickRow *row = g_new0(QuickRow, 1);
    row->state = state;
    row->button_text = g_strdup(name != NULL ? name : "");
    row->payload = g_strdup(payload != NULL ? payload : "");
    row->ending = g_strdup(ending != NULL ? ending : "无");
    row->is_hex = is_hex;
    row->order = order;
    row->delay_ms = delay_ms;
    row->container = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_add_css_class(row->container, "quick-row");
    row->index_label = GTK_LABEL(make_label("", "quick-index", 0.5f));
    gtk_box_append(GTK_BOX(row->container), GTK_WIDGET(row->index_label));

    row->payload_entry = GTK_ENTRY(gtk_entry_new());
    gtk_widget_add_css_class(GTK_WIDGET(row->payload_entry), "quick-payload");
    gtk_entry_set_placeholder_text(row->payload_entry, "发送内容");
    gtk_editable_set_text(GTK_EDITABLE(row->payload_entry), row->payload);
    gtk_widget_set_hexpand(GTK_WIDGET(row->payload_entry), TRUE);
    gtk_box_append(GTK_BOX(row->container), GTK_WIDGET(row->payload_entry));

    row->hex_toggle = GTK_TOGGLE_BUTTON(gtk_toggle_button_new_with_label("HEX"));
    gtk_widget_add_css_class(GTK_WIDGET(row->hex_toggle), "chip");
    gtk_toggle_button_set_active(row->hex_toggle, row->is_hex);
    gtk_widget_set_size_request(GTK_WIDGET(row->hex_toggle), 38, -1);
    gtk_box_append(GTK_BOX(row->container), GTK_WIDGET(row->hex_toggle));

    row->ending_dropdown = GTK_DROP_DOWN(make_dropdown(line_endings));
    gtk_drop_down_set_selected(row->ending_dropdown, quick_ending_index(row->ending));
    gtk_widget_set_size_request(GTK_WIDGET(row->ending_dropdown), 68, -1);
    gtk_box_append(GTK_BOX(row->container), GTK_WIDGET(row->ending_dropdown));

    row->order_entry = GTK_ENTRY(gtk_entry_new());
    char order_text[8];
    snprintf(order_text, sizeof(order_text), "%u", row->order);
    gtk_editable_set_text(GTK_EDITABLE(row->order_entry), order_text);
    gtk_entry_set_input_purpose(row->order_entry, GTK_INPUT_PURPOSE_DIGITS);
    gtk_entry_set_max_length(row->order_entry, 2);
    g_object_set(row->order_entry, "width-chars", 2, "max-width-chars", 2, NULL);
    gtk_widget_set_size_request(GTK_WIDGET(row->order_entry), 36, -1);
    gtk_widget_set_tooltip_text(GTK_WIDGET(row->order_entry),
                                "发送顺序：0 跳过，大于 0 按数值升序发送");
    gtk_box_append(GTK_BOX(row->container), GTK_WIDGET(row->order_entry));

    row->delay_entry = GTK_ENTRY(gtk_entry_new());
    char delay_text[16];
    snprintf(delay_text, sizeof(delay_text), "%u", row->delay_ms);
    gtk_editable_set_text(GTK_EDITABLE(row->delay_entry), delay_text);
    gtk_entry_set_input_purpose(row->delay_entry, GTK_INPUT_PURPOSE_DIGITS);
    gtk_entry_set_max_length(row->delay_entry, 5);
    g_object_set(row->delay_entry, "width-chars", 5, "max-width-chars", 5, NULL);
    gtk_widget_set_size_request(GTK_WIDGET(row->delay_entry), 60, -1);
    gtk_widget_set_tooltip_text(GTK_WIDGET(row->delay_entry),
                                "发送前等待时间（毫秒）");
    gtk_box_append(GTK_BOX(row->container), GTK_WIDGET(row->delay_entry));

    row->send_button = GTK_BUTTON(gtk_button_new_with_label(""));
    gtk_widget_add_css_class(GTK_WIDGET(row->send_button), "primary-button");
    gtk_widget_set_size_request(GTK_WIDGET(row->send_button), 80, -1);
    GtkWidget *send_label = gtk_button_get_child(row->send_button);
    if (GTK_IS_LABEL(send_label)) {
        gtk_label_set_ellipsize(GTK_LABEL(send_label), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(send_label), 10);
    }
    gtk_box_append(GTK_BOX(row->container), GTK_WIDGET(row->send_button));

    g_signal_connect(row->payload_entry, "changed", G_CALLBACK(on_quick_value_changed), row);
    g_signal_connect(row->hex_toggle, "toggled", G_CALLBACK(on_quick_toggle_changed), row);
    g_signal_connect(row->ending_dropdown, "notify::selected",
                     G_CALLBACK(on_quick_ending_changed), row);
    g_signal_connect(row->order_entry, "changed",
                     G_CALLBACK(on_quick_order_changed), row);
    g_signal_connect(row->delay_entry, "changed",
                     G_CALLBACK(on_quick_delay_changed), row);
    g_signal_connect(row->send_button, "clicked", G_CALLBACK(on_quick_send_clicked), row);
    GtkGesture *right_click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(right_click), GDK_BUTTON_SECONDARY);
    g_signal_connect(right_click, "pressed",
                     G_CALLBACK(on_send_button_right_pressed), row);
    gtk_widget_add_controller(GTK_WIDGET(row->send_button),
                              GTK_EVENT_CONTROLLER(right_click));

    g_ptr_array_add(state->quick_rows, row);
    gtk_box_append(state->quick_list, row->container);
    quick_update_indices(state);
    return row;
}

static void on_quick_add_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    AppState *state = user_data;
    if (quick_add_row(state, "", "", FALSE, "无", 0, 1000) != NULL) {
        quick_schedule_save(state);
    }
}

static gint quick_sequence_compare(gconstpointer left, gconstpointer right) {
    const QuickRow *const *left_row = left;
    const QuickRow *const *right_row = right;
    if ((*left_row)->order != (*right_row)->order) {
        return (*left_row)->order < (*right_row)->order ? -1 : 1;
    }
    if ((*left_row)->row_index == (*right_row)->row_index) {
        return 0;
    }
    return (*left_row)->row_index < (*right_row)->row_index ? -1 : 1;
}

static void schedule_quick_loop_next(AppState *state);

static void stop_quick_loop(AppState *state, gboolean add_log) {
    const gboolean was_running = state->quick_loop_source_id != 0 ||
                                 (state->quick_sequence != NULL &&
                                  state->quick_sequence->len > 0);
    if (state->quick_loop_source_id != 0) {
        g_source_remove(state->quick_loop_source_id);
        state->quick_loop_source_id = 0;
    }
    if (state->quick_sequence != NULL) {
        g_ptr_array_set_size(state->quick_sequence, 0);
    }
    state->quick_loop_position = 0;
    if (state->quick_loop_button != NULL) {
        gtk_button_set_label(state->quick_loop_button, "循环发送");
        gtk_widget_set_sensitive(GTK_WIDGET(state->quick_list), TRUE);
        gtk_widget_set_sensitive(GTK_WIDGET(state->quick_panel_toggle), TRUE);
        gtk_widget_set_sensitive(state->quick_close_button, TRUE);
        quick_update_indices(state);
    }
    if (add_log && was_running && state->window != NULL) {
        append_log(state, "--", "多条命令循环发送已停止");
    }
}

static gboolean quick_loop_tick(gpointer user_data) {
    AppState *state = user_data;
    state->quick_loop_source_id = 0;
    if (!sl_serial_session_is_open(&state->session) ||
        state->quick_sequence == NULL || state->quick_sequence->len == 0) {
        stop_quick_loop(state, TRUE);
        return G_SOURCE_REMOVE;
    }

    QuickRow *row = g_ptr_array_index(state->quick_sequence,
                                      state->quick_loop_position);
    if (!quick_send_row(row)) {
        stop_quick_loop(state, TRUE);
        return G_SOURCE_REMOVE;
    }
    state->quick_loop_position =
        (state->quick_loop_position + 1) % state->quick_sequence->len;
    schedule_quick_loop_next(state);
    return G_SOURCE_REMOVE;
}

static void schedule_quick_loop_next(AppState *state) {
    QuickRow *row = g_ptr_array_index(state->quick_sequence,
                                      state->quick_loop_position);
    const guint delay = MAX(row->delay_ms, 1u);
    state->quick_loop_source_id = g_timeout_add(delay, quick_loop_tick, state);
}

static void on_quick_loop_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    AppState *state = user_data;
    if (state->quick_loop_source_id != 0 || state->quick_sequence->len > 0) {
        stop_quick_loop(state, TRUE);
        return;
    }
    if (!sl_serial_session_is_open(&state->session)) {
        append_log(state, "!!", "请先连接串口");
        return;
    }

    for (guint i = 0; i < state->quick_rows->len; ++i) {
        QuickRow *row = g_ptr_array_index(state->quick_rows, i);
        if (row->order > 0) {
            if (row->payload[0] == '\0' && g_strcmp0(row->ending, "无") == 0) {
                append_log(state, "!!", "循环序列中存在空发送内容");
                g_ptr_array_set_size(state->quick_sequence, 0);
                return;
            }
            g_ptr_array_add(state->quick_sequence, row);
        }
    }
    if (state->quick_sequence->len == 0) {
        append_log(state, "!!", "请至少设置一个大于 0 的发送顺序号");
        return;
    }

    g_ptr_array_sort(state->quick_sequence, quick_sequence_compare);
    state->quick_loop_position = 0;
    gtk_button_set_label(state->quick_loop_button, "停止循环");
    gtk_widget_set_sensitive(GTK_WIDGET(state->quick_list), FALSE);
    gtk_widget_set_sensitive(GTK_WIDGET(state->quick_add_button), FALSE);
    gtk_widget_set_sensitive(GTK_WIDGET(state->quick_panel_toggle), FALSE);
    gtk_widget_set_sensitive(state->quick_close_button, FALSE);
    char message[96];
    snprintf(message, sizeof(message), "多条命令循环发送已启动，共 %u 条",
             state->quick_sequence->len);
    append_log(state, "--", message);
    quick_update_indices(state);
    schedule_quick_loop_next(state);
}

static void on_quick_save_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    AppState *state = user_data;
    if (state->quick_save_source_id != 0) {
        g_source_remove(state->quick_save_source_id);
        state->quick_save_source_id = 0;
    }
    quick_save_now(state);
    append_log(state, "--", "多条发送配置已保存");
}

static void on_quick_panel_toggled(GtkToggleButton *button, gpointer user_data) {
    AppState *state = user_data;
    if (state->quick_panel_revealer != NULL) {
        const gboolean visible = gtk_toggle_button_get_active(button);
        if (visible) {
            gtk_widget_set_visible(GTK_WIDGET(state->quick_panel_revealer), TRUE);
        }
        gtk_revealer_set_reveal_child(state->quick_panel_revealer, visible);
    }
}

static void on_quick_panel_revealed(GObject *object, GParamSpec *spec,
                                    gpointer user_data) {
    (void)spec;
    (void)user_data;
    GtkRevealer *revealer = GTK_REVEALER(object);
    if (!gtk_revealer_get_child_revealed(revealer) &&
        !gtk_revealer_get_reveal_child(revealer)) {
        gtk_widget_set_visible(GTK_WIDGET(revealer), FALSE);
    }
}

static void on_quick_close_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    AppState *state = user_data;
    gtk_toggle_button_set_active(state->quick_panel_toggle, FALSE);
}

static void quick_load_config(AppState *state) {
    GKeyFile *config = g_key_file_new();
    GError *error = NULL;
    gboolean loaded = g_key_file_load_from_file(config, state->quick_config_path,
                                                 G_KEY_FILE_NONE, &error);
    if (!loaded) {
        g_clear_error(&error);
        for (guint i = 0; i < 6; ++i) {
            quick_add_row(state, "", "", FALSE, "无", 0, 1000);
        }
        quick_schedule_save(state);
        g_key_file_unref(config);
        return;
    }

    gint count = g_key_file_get_integer(config, "meta", "count", NULL);
    count = CLAMP(count, 0, 99);
    gboolean needs_migration = FALSE;
    for (gint i = 1; i <= count; ++i) {
        char group[32];
        snprintf(group, sizeof(group), "command-%d", i);
        char *name = g_key_file_get_string(config, group, "button_text", NULL);
        if (name == NULL) {
            name = g_key_file_get_string(config, group, "name", NULL);
            needs_migration = TRUE;
        }
        char *payload = g_key_file_get_string(config, group, "payload", NULL);
        char *ending = g_key_file_get_string(config, group, "ending", NULL);
        if (payload == NULL) {
            payload = g_strdup("");
            needs_migration = TRUE;
        }
        if (ending == NULL) {
            ending = g_strdup("无");
            needs_migration = TRUE;
        }
        gboolean is_hex = g_key_file_get_boolean(config, group, "hex", NULL);
        guint order = 0;
        guint delay_ms = 1000;
        if (g_key_file_has_key(config, group, "order", NULL)) {
            order = (guint)CLAMP(g_key_file_get_integer(config, group, "order", NULL),
                                 0, 99);
        } else {
            needs_migration = TRUE;
        }
        if (g_key_file_has_key(config, group, "delay_ms", NULL)) {
            delay_ms = (guint)CLAMP(
                g_key_file_get_integer(config, group, "delay_ms", NULL), 0, 99999);
        } else {
            needs_migration = TRUE;
        }
        quick_add_row(state, name, payload, is_hex, ending, order, delay_ms);
        g_free(name);
        g_free(payload);
        g_free(ending);
    }
    g_key_file_unref(config);
    if (needs_migration) {
        quick_schedule_save(state);
    }
}

static GtkWidget *build_quick_panel(AppState *state) {
    GtkWidget *panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_add_css_class(panel, "quick-panel");
    gtk_widget_set_size_request(panel, -1, 184);

    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_add_css_class(header, "quick-header");
    GtkWidget *title = make_label("多条字符串发送", "composer-title", 0.0f);
    gtk_widget_set_hexpand(title, TRUE);
    gtk_box_append(GTK_BOX(header), title);
    state->quick_count_label = GTK_LABEL(make_label("已停止  ·  0 / 99", "panel-title", 1.0f));
    gtk_box_append(GTK_BOX(header), GTK_WIDGET(state->quick_count_label));
    state->quick_loop_button = GTK_BUTTON(gtk_button_new_with_label("循环发送"));
    gtk_widget_add_css_class(GTK_WIDGET(state->quick_loop_button), "primary-button");
    g_signal_connect(state->quick_loop_button, "clicked",
                     G_CALLBACK(on_quick_loop_clicked), state);
    gtk_box_append(GTK_BOX(header), GTK_WIDGET(state->quick_loop_button));
    state->quick_add_button = GTK_BUTTON(gtk_button_new_with_label("添加"));
    g_signal_connect(state->quick_add_button, "clicked", G_CALLBACK(on_quick_add_clicked), state);
    gtk_box_append(GTK_BOX(header), GTK_WIDGET(state->quick_add_button));
    GtkWidget *save_button = gtk_button_new_with_label("保存");
    gtk_widget_set_tooltip_text(save_button, state->quick_config_path);
    g_signal_connect(save_button, "clicked", G_CALLBACK(on_quick_save_clicked), state);
    gtk_box_append(GTK_BOX(header), save_button);
    state->quick_close_button = gtk_button_new_from_icon_name("window-close-symbolic");
    gtk_widget_add_css_class(state->quick_close_button, "icon-button");
    g_signal_connect(state->quick_close_button, "clicked",
                     G_CALLBACK(on_quick_close_clicked), state);
    gtk_box_append(GTK_BOX(header), state->quick_close_button);
    gtk_box_append(GTK_BOX(panel), header);

    GtkWidget *columns = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget *number_heading = make_label("#", "panel-title", 0.5f);
    gtk_widget_set_size_request(number_heading, 24, -1);
    gtk_box_append(GTK_BOX(columns), number_heading);
    GtkWidget *payload_heading = make_label("发送内容", "panel-title", 0.0f);
    gtk_widget_set_hexpand(payload_heading, TRUE);
    gtk_box_append(GTK_BOX(columns), payload_heading);
    GtkWidget *hex_heading = make_label("HEX", "panel-title", 0.5f);
    gtk_widget_set_size_request(hex_heading, 38, -1);
    gtk_box_append(GTK_BOX(columns), hex_heading);
    GtkWidget *ending_heading = make_label("行尾", "panel-title", 0.5f);
    gtk_widget_set_size_request(ending_heading, 68, -1);
    gtk_box_append(GTK_BOX(columns), ending_heading);
    GtkWidget *order_heading = make_label("顺序", "panel-title", 0.5f);
    gtk_widget_set_size_request(order_heading, 36, -1);
    gtk_box_append(GTK_BOX(columns), order_heading);
    GtkWidget *delay_heading = make_label("延迟 ms", "panel-title", 0.5f);
    gtk_widget_set_size_request(delay_heading, 60, -1);
    gtk_box_append(GTK_BOX(columns), delay_heading);
    GtkWidget *action_heading = make_label("操作", "panel-title", 0.5f);
    gtk_widget_set_size_request(action_heading, 80, -1);
    gtk_box_append(GTK_BOX(columns), action_heading);
    gtk_box_append(GTK_BOX(panel), columns);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, FALSE);
    gtk_widget_set_size_request(scroll, -1, 128);
    state->quick_list = GTK_BOX(gtk_box_new(GTK_ORIENTATION_VERTICAL, 3));
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), GTK_WIDGET(state->quick_list));
    gtk_box_append(GTK_BOX(panel), scroll);
    quick_load_config(state);
    return panel;
}

static void on_refresh_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    AppState *state = user_data;
    refresh_all_session_ports(state->controller);
}

static gboolean start_offline_logging(AppState *state) {
    close_offline_log(state);
    g_clear_pointer(&state->log_session_stamp, g_free);
    GDateTime *now = g_date_time_new_now_local();
    state->log_session_stamp = g_date_time_format(now, "%Y%m%d_%H%M%S");
    g_date_time_unref(now);
    state->log_file_sequence = 0;
    if (!open_next_offline_log(state)) {
        return FALSE;
    }

    GtkTextIter start;
    GtkTextIter end;
    gtk_text_buffer_get_bounds(state->log_buffer, &start, &end);
    char *visible_contents = gtk_text_buffer_get_text(state->log_buffer, &start, &end,
                                                      FALSE);
    const gboolean saved = visible_contents == NULL || *visible_contents == '\0' ||
        write_offline_log(state, visible_contents, strlen(visible_contents));
    g_free(visible_contents);
    if (!saved) {
        close_offline_log(state);
    }
    return saved;
}

static void on_logging_toggled(GtkToggleButton *button, gpointer user_data) {
    AppState *state = user_data;
    if (state->logging_toggle_updating) {
        return;
    }

    if (gtk_toggle_button_get_active(button)) {
        if (!start_offline_logging(state)) {
            state->logging_toggle_updating = TRUE;
            gtk_toggle_button_set_active(button, FALSE);
            gtk_button_set_label(GTK_BUTTON(button), "开始日志记录");
            state->logging_toggle_updating = FALSE;
            append_log(state, "!!", "无法创建日志文件，请检查保存目录权限");
            return;
        }
        gtk_button_set_label(GTK_BUTTON(button), "停止日志记录");
        gtk_widget_set_sensitive(GTK_WIDGET(state->log_directory_button), FALSE);
        char *message = g_strdup_printf("离线日志已开始：%s", state->log_file_path);
        append_log(state, "--", message);
        g_free(message);
    } else {
        char *last_path = g_strdup(state->log_file_path);
        close_offline_log(state);
        gtk_button_set_label(GTK_BUTTON(button), "开始日志记录");
        gtk_widget_set_sensitive(GTK_WIDGET(state->log_directory_button), TRUE);
        if (last_path != NULL) {
            char *message = g_strdup_printf("离线日志已停止：%s", last_path);
            append_log(state, "--", message);
            g_free(message);
        }
        g_free(last_path);
    }
}

static void on_log_directory_selected(GObject *source,
                                      GAsyncResult *result,
                                      gpointer user_data) {
    AppState *state = user_data;
    GError *error = NULL;
    GFile *folder = gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(source),
                                                         result, &error);
    if (folder != NULL) {
        char *path = g_file_get_path(folder);
        if (path != NULL) {
            g_free(state->log_directory);
            state->log_directory = path;
            save_log_settings(state);
            update_log_directory_tooltip(state);
            char *message = g_strdup_printf("日志保存目录：%s", state->log_directory);
            append_log(state, "--", message);
            g_free(message);
        }
        g_object_unref(folder);
    } else if (error != NULL &&
               !g_error_matches(error, GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED) &&
               !g_error_matches(error, GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_CANCELLED)) {
        append_log(state, "!!", error->message);
    }
    g_clear_error(&error);
}

static void on_choose_log_directory(GtkButton *button, gpointer user_data) {
    (void)button;
    AppState *state = user_data;
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "选择日志保存目录");
    char *directory = effective_log_directory(state);
    GFile *initial = g_file_new_for_path(directory);
    gtk_file_dialog_set_initial_folder(dialog, initial);
    gtk_file_dialog_select_folder(dialog, GTK_WINDOW(state->window), NULL,
                                  on_log_directory_selected, state);
    g_object_unref(initial);
    g_free(directory);
    g_object_unref(dialog);
}

static GtkWidget *build_topbar(AppState *state) {
    static const char *ports[] = {"未发现串口", NULL};
    static const char *baud_rates[] = {
        "50", "75", "110", "134", "150", "200", "300", "600",
        "1200", "1800", "2400", "4800", "9600", "14400", "19200",
        "28800", "38400", "56000", "57600", "76800", "115200",
        "128000", "230400", "256000", "460800", "500000", "576000",
        "921600", "1000000", "1152000", "1500000", "2000000", NULL
    };
    static const char *data_bits[] = {"8", "7", "6", "5", NULL};
    static const char *parities[] = {"无", "偶校验", "奇校验", NULL};
    static const char *stop_bits[] = {"1", "2", NULL};
    static const char *flow_controls[] = {"无", "RTS/CTS", "XON/XOFF", NULL};
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(bar, "topbar");

    GtkWidget *settings_title = make_label("连接设置", "composer-title", 0.0f);
    gtk_widget_set_margin_end(settings_title, 8);
    gtk_box_append(GTK_BOX(bar), settings_title);

    state->port_model = gtk_string_list_new(ports);
    state->port_dropdown = GTK_DROP_DOWN(
        gtk_drop_down_new(G_LIST_MODEL(g_object_ref(state->port_model)), NULL));
    gtk_widget_set_hexpand(GTK_WIDGET(state->port_dropdown), TRUE);
    gtk_widget_set_size_request(GTK_WIDGET(state->port_dropdown), 240, -1);
    gtk_box_append(GTK_BOX(bar), make_field("端口", GTK_WIDGET(state->port_dropdown)));

    state->baud_dropdown = GTK_DROP_DOWN(make_dropdown(baud_rates));
    gtk_drop_down_set_selected(state->baud_dropdown, 20);
    gtk_widget_set_size_request(GTK_WIDGET(state->baud_dropdown), 88, -1);
    gtk_box_append(GTK_BOX(bar), make_field("波特率", GTK_WIDGET(state->baud_dropdown)));

    state->data_bits_dropdown = GTK_DROP_DOWN(make_dropdown(data_bits));
    gtk_widget_set_size_request(GTK_WIDGET(state->data_bits_dropdown), 52, -1);
    gtk_box_append(GTK_BOX(bar), make_field("数据位", GTK_WIDGET(state->data_bits_dropdown)));

    state->parity_dropdown = GTK_DROP_DOWN(make_dropdown(parities));
    gtk_widget_set_size_request(GTK_WIDGET(state->parity_dropdown), 72, -1);
    gtk_box_append(GTK_BOX(bar), make_field("校验位", GTK_WIDGET(state->parity_dropdown)));

    state->stop_bits_dropdown = GTK_DROP_DOWN(make_dropdown(stop_bits));
    gtk_widget_set_size_request(GTK_WIDGET(state->stop_bits_dropdown), 52, -1);
    gtk_box_append(GTK_BOX(bar), make_field("停止位", GTK_WIDGET(state->stop_bits_dropdown)));

    state->flow_control_dropdown = GTK_DROP_DOWN(make_dropdown(flow_controls));
    gtk_widget_set_size_request(GTK_WIDGET(state->flow_control_dropdown), 88, -1);
    gtk_box_append(GTK_BOX(bar), make_field("流控", GTK_WIDGET(state->flow_control_dropdown)));

    state->connect_button = GTK_BUTTON(gtk_button_new_with_label("连接"));
    gtk_widget_add_css_class(GTK_WIDGET(state->connect_button), "primary-button");
    gtk_widget_set_valign(GTK_WIDGET(state->connect_button), GTK_ALIGN_END);
    g_signal_connect(state->connect_button, "clicked", G_CALLBACK(on_connect_clicked), state);
    gtk_box_append(GTK_BOX(bar), GTK_WIDGET(state->connect_button));
    return bar;
}

static void rebuild_virtual_pair_list(AppState *state) {
    GtkWidget *child = gtk_widget_get_first_child(GTK_WIDGET(state->virtual_pair_list));
    while (child != NULL) {
        GtkWidget *next = gtk_widget_get_next_sibling(child);
        gtk_box_remove(state->virtual_pair_list, child);
        child = next;
    }

    if (state->virtual_pairs->len == 0) {
        GtkWidget *empty = make_label("尚未创建虚拟串口对", "section-title", 0.5f);
        gtk_widget_set_margin_top(empty, 28);
        gtk_box_append(state->virtual_pair_list, empty);
        return;
    }

    for (guint i = 0; i < state->virtual_pairs->len; ++i) {
        SlVirtualPortPair *pair = g_ptr_array_index(state->virtual_pairs, i);
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        gtk_widget_add_css_class(row, "virtual-pair-row");

        char *number = g_strdup_printf("%02u", i + 1);
        GtkWidget *index = make_label(number, "panel-title", 0.5f);
        gtk_widget_set_size_request(index, 28, -1);
        g_free(number);
        gtk_box_append(GTK_BOX(row), index);

        GtkWidget *ports = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
        gtk_widget_set_hexpand(ports, TRUE);
        char *endpoint_a = g_strdup_printf("A  %s",
            sl_virtual_port_pair_endpoint_a(pair));
        char *endpoint_b = g_strdup_printf("B  %s",
            sl_virtual_port_pair_endpoint_b(pair));
        GtkWidget *label_a = make_label(endpoint_a, "port-path", 0.0f);
        GtkWidget *label_b = make_label(endpoint_b, "port-path", 0.0f);
        gtk_label_set_selectable(GTK_LABEL(label_a), TRUE);
        gtk_label_set_selectable(GTK_LABEL(label_b), TRUE);
        gtk_box_append(GTK_BOX(ports), label_a);
        gtk_box_append(GTK_BOX(ports), label_b);
        gtk_box_append(GTK_BOX(row), ports);
        g_free(endpoint_a);
        g_free(endpoint_b);

        GtkWidget *delete_button = gtk_button_new_with_label("删除");
        gtk_widget_add_css_class(delete_button, "destructive-action");
        g_object_set_data(G_OBJECT(delete_button), "virtual-pair", pair);
        g_signal_connect(delete_button, "clicked",
                         G_CALLBACK(on_virtual_pair_delete), state);
        gtk_box_append(GTK_BOX(row), delete_button);
        gtk_box_append(state->virtual_pair_list, row);
    }
}

static void on_virtual_pair_delete(GtkButton *button, gpointer user_data) {
    AppState *state = user_data;
    if (state->virtual_pair_busy) {
        return;
    }
    SlVirtualPortPair *pair = g_object_get_data(G_OBJECT(button), "virtual-pair");
    guint index = 0;
    for (; index < state->virtual_pairs->len; ++index) {
        if (g_ptr_array_index(state->virtual_pairs, index) == pair) {
            break;
        }
    }
    if (index == state->virtual_pairs->len) {
        return;
    }

    char *endpoint_a = g_strdup(sl_virtual_port_pair_endpoint_a(pair));
    char *endpoint_b = g_strdup(sl_virtual_port_pair_endpoint_b(pair));
    AppController *controller = state->controller;
    if (controller != NULL && controller->sessions != NULL) {
        for (guint i = 0; i < controller->sessions->len; ++i) {
            AppState *session_state = g_ptr_array_index(controller->sessions, i);
            if (session_state->connected_port == NULL ||
                (strcmp(session_state->connected_port, endpoint_a) != 0 &&
                 strcmp(session_state->connected_port, endpoint_b) != 0)) {
                continue;
            }
            stop_auto_send(session_state);
            stop_quick_loop(session_state, FALSE);
            sl_serial_session_close(&session_state->session);
            g_clear_pointer(&session_state->connected_port, g_free);
            set_connection_ui(session_state, FALSE);
            append_log(session_state, "--", "已断开即将删除的虚拟串口");
        }
    }

    state->virtual_pair_busy = TRUE;
    gtk_widget_set_sensitive(state->virtual_pair_window, FALSE);
    gtk_label_set_text(state->virtual_pair_status_label, "正在删除虚拟串口对…");
    g_application_hold(G_APPLICATION(state->application));

    GTask *task = g_task_new(state->application, NULL,
                             on_virtual_pair_delete_finished, state);
    g_task_set_task_data(task, pair, NULL);
    g_task_run_in_thread(task, virtual_pair_delete_worker);
    g_object_unref(task);
    g_free(endpoint_a);
    g_free(endpoint_b);
}

static void update_virtual_pair_list(AppState *state) {
    rebuild_virtual_pair_list(state);
}

static GQuark virtual_pair_error_quark(void) {
    return g_quark_from_static_string("seriallab-virtual-pair-error");
}

static void virtual_pair_create_worker(GTask *task,
                                       gpointer source_object,
                                       gpointer task_data,
                                       GCancellable *cancellable) {
    (void)source_object;
    (void)task_data;
    (void)cancellable;
    char *error_message = NULL;
    SlVirtualPortPair *pair = sl_virtual_port_pair_create(&error_message);
    if (pair == NULL) {
        g_task_return_new_error(task, virtual_pair_error_quark(), 1, "%s",
            error_message != NULL ? error_message : "创建虚拟串口对失败");
        g_free(error_message);
        return;
    }
    g_task_return_pointer(task, pair,
                          (GDestroyNotify)sl_virtual_port_pair_destroy);
}

static void virtual_pair_delete_worker(GTask *task,
                                       gpointer source_object,
                                       gpointer task_data,
                                       GCancellable *cancellable) {
    (void)source_object;
    (void)cancellable;
    char *error_message = NULL;
    if (!sl_virtual_port_pair_remove(task_data, &error_message)) {
        g_task_return_new_error(task, virtual_pair_error_quark(), 2, "%s",
            error_message != NULL ? error_message : "删除虚拟串口对失败");
        g_free(error_message);
        return;
    }
    g_task_return_boolean(task, TRUE);
}

static void finish_virtual_pair_operation(AppState *state) {
    state->virtual_pair_busy = FALSE;
    if (state->virtual_pair_window != NULL) {
        gtk_widget_set_sensitive(state->virtual_pair_window, TRUE);
    }
    if (state->window == NULL && state->virtual_pairs != NULL) {
        g_ptr_array_set_size(state->virtual_pairs, 0);
    }
    g_application_release(G_APPLICATION(state->application));
}

static void on_virtual_pair_create_finished(GObject *source,
                                            GAsyncResult *result,
                                            gpointer user_data) {
    (void)source;
    AppState *state = user_data;
    GError *error = NULL;
    SlVirtualPortPair *pair = g_task_propagate_pointer(G_TASK(result), &error);
    if (state->window == NULL) {
        if (pair != NULL) {
            sl_virtual_port_pair_destroy(pair);
        }
        g_clear_error(&error);
        finish_virtual_pair_operation(state);
        return;
    }

    if (pair == NULL) {
        gtk_label_set_text(state->virtual_pair_status_label,
                           error != NULL ? error->message : "创建失败");
        append_log(state, "!!",
                   error != NULL ? error->message : "创建虚拟串口对失败");
    } else {
        g_ptr_array_add(state->virtual_pairs, pair);
        update_virtual_pair_list(state);
        refresh_all_session_ports(state->controller);
        char *status = g_strdup_printf("已创建：%s ↔ %s",
            sl_virtual_port_pair_endpoint_a(pair),
            sl_virtual_port_pair_endpoint_b(pair));
        gtk_label_set_text(state->virtual_pair_status_label, status);
        append_log(state, "--", status);
        g_free(status);
    }
    g_clear_error(&error);
    finish_virtual_pair_operation(state);
}

static void on_virtual_pair_delete_finished(GObject *source,
                                            GAsyncResult *result,
                                            gpointer user_data) {
    (void)source;
    AppState *state = user_data;
    SlVirtualPortPair *pair = g_task_get_task_data(G_TASK(result));
    GError *error = NULL;
    const gboolean removed = g_task_propagate_boolean(G_TASK(result), &error);
    if (removed) {
        for (guint i = 0; i < state->virtual_pairs->len; ++i) {
            if (g_ptr_array_index(state->virtual_pairs, i) == pair) {
                char *message = g_strdup_printf("已删除虚拟串口对：%s ↔ %s",
                    sl_virtual_port_pair_endpoint_a(pair),
                    sl_virtual_port_pair_endpoint_b(pair));
                g_ptr_array_remove_index(state->virtual_pairs, i);
                if (state->window != NULL) {
                    update_virtual_pair_list(state);
                    refresh_all_session_ports(state->controller);
                    gtk_label_set_text(state->virtual_pair_status_label,
                                       "虚拟串口对已删除");
                    append_log(state, "--", message);
                }
                g_free(message);
                break;
            }
        }
    } else if (state->window != NULL) {
        gtk_label_set_text(state->virtual_pair_status_label,
                           error != NULL ? error->message : "删除失败");
        append_log(state, "!!",
                   error != NULL ? error->message : "删除虚拟串口对失败");
    }
    g_clear_error(&error);
    finish_virtual_pair_operation(state);
}

static void on_virtual_pair_create(GtkButton *button, gpointer user_data) {
    (void)button;
    AppState *state = user_data;
    if (state->virtual_pair_busy) {
        return;
    }
    state->virtual_pair_busy = TRUE;
    gtk_widget_set_sensitive(state->virtual_pair_window, FALSE);
    gtk_label_set_text(state->virtual_pair_status_label, "正在创建虚拟串口对…");
    g_application_hold(G_APPLICATION(state->application));
    GTask *task = g_task_new(state->application, NULL,
                             on_virtual_pair_create_finished, state);
    g_task_run_in_thread(task, virtual_pair_create_worker);
    g_object_unref(task);
}

static GtkWidget *build_virtual_pair_window(AppState *state) {
    GtkWidget *window = gtk_application_window_new(state->application);
    gtk_window_set_title(GTK_WINDOW(window), "虚拟串口对");
    gtk_window_set_default_size(GTK_WINDOW(window), 620, 420);
    gtk_window_set_transient_for(GTK_WINDOW(window), GTK_WINDOW(state->window));
    gtk_window_set_hide_on_close(GTK_WINDOW(window), TRUE);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_top(root, 14);
    gtk_widget_set_margin_bottom(root, 14);
    gtk_widget_set_margin_start(root, 14);
    gtk_widget_set_margin_end(root, 14);
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *titles = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    gtk_widget_set_hexpand(titles, TRUE);
    gtk_box_append(GTK_BOX(titles),
                   make_label("虚拟串口对", "composer-title", 0.0f));
#ifdef _WIN32
    const char *description = "创建相互连通的 COM 口；需要已安装 com0com 驱动并具有管理员权限。";
#else
    const char *description = "程序直接创建并桥接两个系统 PTY，不依赖 socat 或外部脚本；退出程序时自动释放。";
#endif
    GtkWidget *description_label = make_label(description, NULL, 0.0f);
    gtk_label_set_wrap(GTK_LABEL(description_label), TRUE);
    gtk_box_append(GTK_BOX(titles), description_label);
    gtk_box_append(GTK_BOX(header), titles);
    GtkWidget *create_button = gtk_button_new_with_label("新建串口对");
    gtk_widget_add_css_class(create_button, "primary-button");
    g_signal_connect(create_button, "clicked",
                     G_CALLBACK(on_virtual_pair_create), state);
    gtk_box_append(GTK_BOX(header), create_button);
    gtk_box_append(GTK_BOX(root), header);

#ifdef _WIN32
    const char *initial_status = "准备就绪；点击新建时将在后台检测 com0com";
#else
    const char *initial_status = "准备就绪";
#endif
    state->virtual_pair_status_label = GTK_LABEL(
        make_label(initial_status, NULL, 0.0f));
    gtk_label_set_wrap(state->virtual_pair_status_label, TRUE);
    gtk_box_append(GTK_BOX(root), GTK_WIDGET(state->virtual_pair_status_label));

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    state->virtual_pair_list = GTK_BOX(
        gtk_box_new(GTK_ORIENTATION_VERTICAL, 6));
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll),
                                  GTK_WIDGET(state->virtual_pair_list));
    gtk_box_append(GTK_BOX(root), scroll);
    gtk_window_set_child(GTK_WINDOW(window), root);
    update_virtual_pair_list(state);
    return window;
}

static void on_virtual_pair_manager_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    AppState *state = user_data;
    if (state->virtual_pair_window == NULL) {
        state->virtual_pair_window = build_virtual_pair_window(state);
    }
    gtk_window_present(GTK_WINDOW(state->virtual_pair_window));
}

static GtkWidget *build_sidebar(AppState *state) {
    GtkWidget *sidebar = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(sidebar, "sidebar");
    gtk_widget_set_size_request(sidebar, 70, -1);

    GtkWidget *session_button = make_nav_button("view-reveal-symbolic", "监视");
    gtk_widget_add_css_class(session_button, "nav-selected");
    gtk_box_append(GTK_BOX(sidebar), session_button);

    GtkWidget *send_focus = make_nav_button("media-playback-start-symbolic", "发送");
    g_signal_connect_swapped(send_focus, "clicked",
                             G_CALLBACK(gtk_widget_grab_focus), state->send_entry);
    gtk_box_append(GTK_BOX(sidebar), send_focus);

    state->quick_panel_toggle = GTK_TOGGLE_BUTTON(gtk_toggle_button_new());
    gtk_widget_add_css_class(GTK_WIDGET(state->quick_panel_toggle), "nav-button");
    gtk_button_set_child(GTK_BUTTON(state->quick_panel_toggle),
                         make_nav_content("view-list-symbolic", "多发"));
    GtkWidget *virtual_pairs = make_nav_button("network-server-symbolic", "虚拟串口");
    GtkWidget *statistics = make_nav_button("view-grid-symbolic", "统计");
    state->logging_button = GTK_TOGGLE_BUTTON(gtk_toggle_button_new());
    gtk_widget_add_css_class(GTK_WIDGET(state->logging_button), "nav-button");
    gtk_button_set_child(GTK_BUTTON(state->logging_button),
                         make_nav_content("folder-download-symbolic", "日志"));
    state->log_directory_button = GTK_BUTTON(
        make_nav_button("folder-symbolic", "目录"));
    g_signal_connect(state->quick_panel_toggle, "toggled",
                     G_CALLBACK(on_quick_panel_toggled), state);
    g_signal_connect(virtual_pairs, "clicked",
                     G_CALLBACK(on_virtual_pair_manager_clicked), state);
    g_signal_connect(state->logging_button, "toggled",
                     G_CALLBACK(on_logging_toggled), state);
    g_signal_connect(state->log_directory_button, "clicked",
                     G_CALLBACK(on_choose_log_directory), state);
    gtk_box_append(GTK_BOX(sidebar), GTK_WIDGET(state->quick_panel_toggle));
    gtk_box_append(GTK_BOX(sidebar), virtual_pairs);
    gtk_box_append(GTK_BOX(sidebar), statistics);
    gtk_box_append(GTK_BOX(sidebar), GTK_WIDGET(state->logging_button));
    gtk_box_append(GTK_BOX(sidebar), GTK_WIDGET(state->log_directory_button));
    update_log_directory_tooltip(state);

    GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_vexpand(spacer, TRUE);
    gtk_box_append(GTK_BOX(sidebar), spacer);
    GtkWidget *refresh = make_nav_button("view-refresh-symbolic", "刷新");
    g_signal_connect(refresh, "clicked", G_CALLBACK(on_refresh_clicked), state);
    gtk_box_append(GTK_BOX(sidebar), refresh);
    return sidebar;
}

static GtkWidget *build_monitor(AppState *state) {
    GtkWidget *area = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(area, TRUE);
    gtk_widget_set_vexpand(area, TRUE);

    GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 18);
    gtk_widget_add_css_class(toolbar, "monitor-toolbar");
    state->rx_stat_label = GTK_LABEL(make_label("RX  0  (0.00 MB)", "stat-label", 0.0f));
    gtk_widget_add_css_class(GTK_WIDGET(state->rx_stat_label), "rx-stat");
    state->tx_stat_label = GTK_LABEL(make_label("TX  0  (0.00 MB)", "stat-label", 0.0f));
    gtk_widget_add_css_class(GTK_WIDGET(state->tx_stat_label), "tx-stat");
    state->line_stat_label = GTK_LABEL(make_label("行数  0 / 20000", "stat-label", 0.0f));
    gtk_box_append(GTK_BOX(toolbar), GTK_WIDGET(state->rx_stat_label));
    gtk_box_append(GTK_BOX(toolbar), GTK_WIDGET(state->tx_stat_label));
    gtk_box_append(GTK_BOX(toolbar), GTK_WIDGET(state->line_stat_label));
    gtk_box_append(GTK_BOX(toolbar), make_label("日志  已停止", "stat-label", 0.0f));

    GtkWidget *toolbar_spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(toolbar_spacer, TRUE);
    gtk_box_append(GTK_BOX(toolbar), toolbar_spacer);

    GtkWidget *display_revealer = gtk_revealer_new();
    gtk_revealer_set_transition_type(GTK_REVEALER(display_revealer),
                                     GTK_REVEALER_TRANSITION_TYPE_SLIDE_DOWN);
    gtk_revealer_set_transition_duration(GTK_REVEALER(display_revealer), 180);
    GtkWidget *display_toggle = gtk_toggle_button_new_with_label("显示");
    gtk_widget_add_css_class(display_toggle, "chip");
    g_object_set_data(G_OBJECT(display_toggle), "settings-name", "显示设置");
    g_signal_connect(display_toggle, "toggled", G_CALLBACK(on_settings_toggled),
                     display_revealer);
    gtk_box_append(GTK_BOX(toolbar), display_toggle);

    GtkWidget *clear = gtk_button_new_with_label("清空");
    g_signal_connect(clear, "clicked", G_CALLBACK(on_clear_clicked), state);
    gtk_box_append(GTK_BOX(toolbar), clear);
    gtk_box_append(GTK_BOX(area), toolbar);

    GtkWidget *display_controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(display_controls, "settings-strip");

    gtk_box_append(GTK_BOX(display_controls),
                   make_label("数据显示", "panel-title", 0.0f));
    state->ascii_button = GTK_TOGGLE_BUTTON(gtk_toggle_button_new_with_label("ASCII"));
    state->hex_button = GTK_TOGGLE_BUTTON(gtk_toggle_button_new_with_label("HEX"));
    state->mixed_button = GTK_TOGGLE_BUTTON(gtk_toggle_button_new_with_label("混合"));
    gtk_widget_add_css_class(GTK_WIDGET(state->ascii_button), "chip");
    gtk_widget_add_css_class(GTK_WIDGET(state->hex_button), "chip");
    gtk_widget_add_css_class(GTK_WIDGET(state->mixed_button), "chip");
    gtk_toggle_button_set_group(state->hex_button, state->ascii_button);
    gtk_toggle_button_set_group(state->mixed_button, state->ascii_button);
    gtk_toggle_button_set_active(state->mixed_button, TRUE);
    g_signal_connect(state->ascii_button, "toggled", G_CALLBACK(on_mode_toggled), state);
    g_signal_connect(state->hex_button, "toggled", G_CALLBACK(on_mode_toggled), state);
    g_signal_connect(state->mixed_button, "toggled", G_CALLBACK(on_mode_toggled), state);
    gtk_box_append(GTK_BOX(display_controls), GTK_WIDGET(state->ascii_button));
    gtk_box_append(GTK_BOX(display_controls), GTK_WIDGET(state->hex_button));
    gtk_box_append(GTK_BOX(display_controls), GTK_WIDGET(state->mixed_button));

    state->auto_scroll = GTK_TOGGLE_BUTTON(gtk_toggle_button_new_with_label("自动滚动"));
    gtk_toggle_button_set_active(state->auto_scroll, TRUE);
    gtk_widget_add_css_class(GTK_WIDGET(state->auto_scroll), "chip");
    gtk_box_append(GTK_BOX(display_controls), GTK_WIDGET(state->auto_scroll));

    state->show_timestamp = GTK_TOGGLE_BUTTON(gtk_toggle_button_new_with_label("时间戳"));
    gtk_toggle_button_set_active(state->show_timestamp, TRUE);
    gtk_widget_add_css_class(GTK_WIDGET(state->show_timestamp), "chip");
    gtk_box_append(GTK_BOX(display_controls), GTK_WIDGET(state->show_timestamp));

    state->show_direction = GTK_TOGGLE_BUTTON(gtk_toggle_button_new_with_label("RX/TX"));
    gtk_toggle_button_set_active(state->show_direction, TRUE);
    gtk_widget_add_css_class(GTK_WIDGET(state->show_direction), "chip");
    gtk_box_append(GTK_BOX(display_controls), GTK_WIDGET(state->show_direction));
    gtk_revealer_set_child(GTK_REVEALER(display_revealer), display_controls);
    gtk_revealer_set_reveal_child(GTK_REVEALER(display_revealer), FALSE);
    gtk_box_append(GTK_BOX(area), display_revealer);

    GtkWidget *columns = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_add_css_class(columns, "column-header");
    GtkWidget *time_column = make_label("时间 (ms)", NULL, 0.0f);
    gtk_widget_set_size_request(time_column, 126, -1);
    GtkWidget *direction_column = make_label("方向", NULL, 0.0f);
    gtk_widget_set_size_request(direction_column, 54, -1);
    GtkWidget *data_column = make_label("HEX / 数据", NULL, 0.0f);
    gtk_widget_set_hexpand(data_column, TRUE);
    gtk_box_append(GTK_BOX(columns), time_column);
    gtk_box_append(GTK_BOX(columns), direction_column);
    gtk_box_append(GTK_BOX(columns), data_column);
    gtk_box_append(GTK_BOX(columns), make_label("ASCII", NULL, 0.0f));
    gtk_box_append(GTK_BOX(area), columns);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_add_css_class(scroll, "monitor-frame");
    gtk_widget_set_vexpand(scroll, TRUE);
    GtkWidget *view = gtk_text_view_new();
    state->log_view = GTK_TEXT_VIEW(view);
    gtk_widget_add_css_class(view, "monitor");
    gtk_text_view_set_editable(GTK_TEXT_VIEW(view), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(view), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(view), GTK_WRAP_CHAR);
    state->log_buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    state->timestamp_tag = gtk_text_buffer_create_tag(state->log_buffer,
                                                       "timestamp", NULL);
    state->direction_tag = gtk_text_buffer_create_tag(state->log_buffer,
                                                       "direction", NULL);
    state->rx_content_tag = gtk_text_buffer_create_tag(state->log_buffer,
                                                        "rx-content",
                                                        "foreground", "#83dc69", NULL);
    state->tx_content_tag = gtk_text_buffer_create_tag(state->log_buffer,
                                                        "tx-content",
                                                        "foreground", "#63a9ff", NULL);
    state->status_content_tag = gtk_text_buffer_create_tag(state->log_buffer,
                                                            "status-content",
                                                            "foreground", "#9eafbd", NULL);
    state->error_content_tag = gtk_text_buffer_create_tag(state->log_buffer,
                                                           "error-content",
                                                           "foreground", "#ff7f86", NULL);
    g_object_set(state->timestamp_tag, "foreground", "#a6b3bf", NULL);
    g_object_set(state->direction_tag, "weight", PANGO_WEIGHT_BOLD, NULL);
    g_signal_connect(state->show_timestamp, "toggled",
                     G_CALLBACK(on_metadata_toggled), state);
    g_signal_connect(state->show_direction, "toggled",
                     G_CALLBACK(on_metadata_toggled), state);
    GtkTextIter log_end;
    gtk_text_buffer_get_end_iter(state->log_buffer, &log_end);
    state->log_end_mark = gtk_text_buffer_create_mark(state->log_buffer, NULL,
                                                       &log_end, FALSE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), view);
    gtk_box_append(GTK_BOX(area), scroll);

    GtkWidget *composer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    gtk_widget_add_css_class(composer, "composer");

    state->send_settings_revealer = GTK_REVEALER(gtk_revealer_new());
    gtk_revealer_set_transition_type(state->send_settings_revealer,
                                     GTK_REVEALER_TRANSITION_TYPE_SLIDE_UP);
    gtk_revealer_set_transition_duration(state->send_settings_revealer, 180);
    state->send_settings_toggle = GTK_TOGGLE_BUTTON(
        gtk_toggle_button_new_with_label("设置"));
    gtk_widget_add_css_class(GTK_WIDGET(state->send_settings_toggle), "chip");
    g_object_set_data(G_OBJECT(state->send_settings_toggle), "settings-name", "发送设置");
    g_signal_connect(state->send_settings_toggle, "toggled",
                     G_CALLBACK(on_settings_toggled), state->send_settings_revealer);
    GtkWidget *send_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(send_row), GTK_WIDGET(state->send_settings_toggle));
    state->send_entry = GTK_ENTRY(gtk_entry_new());
    gtk_widget_add_css_class(GTK_WIDGET(state->send_entry), "send-entry");
    gtk_entry_set_placeholder_text(state->send_entry, "输入要发送的数据…");
    gtk_widget_set_hexpand(GTK_WIDGET(state->send_entry), TRUE);

    static const char *line_endings[] = {"无", "CR", "LF", "CRLF", NULL};
    state->line_ending_dropdown = GTK_DROP_DOWN(make_dropdown(line_endings));
    gtk_drop_down_set_selected(state->line_ending_dropdown, 0);
    gtk_widget_set_size_request(GTK_WIDGET(state->line_ending_dropdown), 82, -1);
    state->hex_send = GTK_TOGGLE_BUTTON(gtk_toggle_button_new_with_label("HEX"));
    gtk_widget_add_css_class(GTK_WIDGET(state->hex_send), "chip");

    state->send_button = GTK_BUTTON(gtk_button_new_with_label("发送"));
    gtk_widget_add_css_class(GTK_WIDGET(state->send_button), "primary-button");
    gtk_widget_add_css_class(GTK_WIDGET(state->send_button), "send-action");
    g_signal_connect(state->send_button, "clicked", G_CALLBACK(on_send_clicked), state);
    g_signal_connect(state->send_entry, "activate", G_CALLBACK(on_send_entry_activate), state);
    gtk_box_append(GTK_BOX(send_row), GTK_WIDGET(state->send_entry));
    gtk_box_append(GTK_BOX(send_row), GTK_WIDGET(state->line_ending_dropdown));
    gtk_box_append(GTK_BOX(send_row), GTK_WIDGET(state->hex_send));
    gtk_box_append(GTK_BOX(send_row), GTK_WIDGET(state->send_button));
    gtk_box_append(GTK_BOX(composer), send_row);

    GtkWidget *automation_panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
    gtk_widget_add_css_class(automation_panel, "send-panel");
    gtk_widget_set_hexpand(automation_panel, TRUE);
    gtk_box_append(GTK_BOX(automation_panel), make_label("自动发送", "panel-title", 0.0f));
    GtkWidget *automation_controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);

    state->auto_interval = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(1, 600000, 1));
    gtk_spin_button_set_value(state->auto_interval, 1000);
    gtk_widget_set_size_request(GTK_WIDGET(state->auto_interval), 105, -1);
    gtk_box_append(GTK_BOX(automation_controls), make_field("间隔（ms）", GTK_WIDGET(state->auto_interval)));

    state->auto_count = GTK_SPIN_BUTTON(gtk_spin_button_new_with_range(1, 1000000, 1));
    gtk_spin_button_set_value(state->auto_count, 10);
    gtk_widget_set_size_request(GTK_WIDGET(state->auto_count), 105, -1);
    gtk_box_append(GTK_BOX(automation_controls), make_field("发送次数", GTK_WIDGET(state->auto_count)));

    state->auto_forever = GTK_TOGGLE_BUTTON(gtk_toggle_button_new_with_label("持续发送"));
    gtk_widget_add_css_class(GTK_WIDGET(state->auto_forever), "chip");
    gtk_widget_set_valign(GTK_WIDGET(state->auto_forever), GTK_ALIGN_END);
    g_signal_connect(state->auto_forever, "toggled",
                     G_CALLBACK(on_auto_forever_toggled), state);
    gtk_box_append(GTK_BOX(automation_controls), GTK_WIDGET(state->auto_forever));

    state->auto_send_button = GTK_BUTTON(gtk_button_new_with_label("开始自动发送"));
    gtk_widget_add_css_class(GTK_WIDGET(state->auto_send_button), "primary-button");
    gtk_widget_set_valign(GTK_WIDGET(state->auto_send_button), GTK_ALIGN_END);
    g_signal_connect(state->auto_send_button, "clicked",
                     G_CALLBACK(on_auto_send_clicked), state);
    gtk_box_append(GTK_BOX(automation_controls), GTK_WIDGET(state->auto_send_button));
    gtk_box_append(GTK_BOX(automation_panel), automation_controls);
    gtk_revealer_set_child(state->send_settings_revealer, automation_panel);
    gtk_revealer_set_reveal_child(state->send_settings_revealer, FALSE);
    gtk_box_append(GTK_BOX(composer), GTK_WIDGET(state->send_settings_revealer));
    gtk_box_append(GTK_BOX(area), composer);

    state->quick_panel_revealer = GTK_REVEALER(gtk_revealer_new());
    gtk_revealer_set_transition_type(state->quick_panel_revealer,
                                     GTK_REVEALER_TRANSITION_TYPE_SLIDE_UP);
    gtk_revealer_set_transition_duration(state->quick_panel_revealer, 160);
    gtk_revealer_set_child(state->quick_panel_revealer, build_quick_panel(state));
    gtk_revealer_set_reveal_child(state->quick_panel_revealer, FALSE);
    g_signal_connect(state->quick_panel_revealer, "notify::child-revealed",
                     G_CALLBACK(on_quick_panel_revealed), state);
    gtk_widget_set_visible(GTK_WIDGET(state->quick_panel_revealer), FALSE);
    gtk_box_append(GTK_BOX(area), GTK_WIDGET(state->quick_panel_revealer));

    GtkWidget *statusbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    gtk_widget_add_css_class(statusbar, "statusbar");
    state->connection_label = GTK_LABEL(make_label("○ 未连接", NULL, 0.0f));
    gtk_widget_set_hexpand(GTK_WIDGET(state->connection_label), TRUE);
    gtk_box_append(GTK_BOX(statusbar), GTK_WIDGET(state->connection_label));
    gtk_box_append(GTK_BOX(statusbar), gtk_label_new("事件驱动接收"));
    gtk_box_append(GTK_BOX(statusbar), gtk_label_new("LF"));
    gtk_box_append(GTK_BOX(statusbar), gtk_label_new("UTF-8"));
    gtk_box_append(GTK_BOX(area), statusbar);
    return area;
}

static AppState *active_session(AppController *controller) {
    if (controller == NULL || controller->notebook == NULL) {
        return NULL;
    }
    const int page_index = gtk_notebook_get_current_page(controller->notebook);
    if (page_index < 0) {
        return NULL;
    }
    GtkWidget *page = gtk_notebook_get_nth_page(controller->notebook, page_index);
    return page != NULL ? g_object_get_data(G_OBJECT(page), "seriallab-session") : NULL;
}

static void update_controller_session_count(AppController *controller) {
    if (controller == NULL || controller->session_count_label == NULL ||
        controller->sessions == NULL) {
        return;
    }
    char text[32];
    snprintf(text, sizeof(text), "%u 个串口会话", controller->sessions->len);
    gtk_label_set_text(controller->session_count_label, text);
}

static void update_session_tab(AppState *state) {
    if (state == NULL || state->tab_title_label == NULL ||
        state->tab_subtitle_label == NULL || state->tab_status_label == NULL) {
        return;
    }

    gtk_label_set_text(state->tab_title_label,
                       state->display_name != NULL ? state->display_name : "串口会话");
    const gboolean connected = state->session_initialized &&
                               sl_serial_session_is_open(&state->session);
    const char *port = state->connected_port != NULL
                           ? state->connected_port
                           : selected_string(state->port_dropdown);
    const char *baud = selected_string(state->baud_dropdown);
    if (port == NULL) {
        port = "未发现串口";
    }
    if (baud == NULL) {
        baud = "115200";
    }
    char subtitle[256];
    snprintf(subtitle, sizeof(subtitle), "%s   %s", port, baud);
    gtk_label_set_text(state->tab_subtitle_label, subtitle);
    gtk_label_set_text(state->tab_status_label, "●");
    if (connected) {
        gtk_widget_add_css_class(GTK_WIDGET(state->tab_status_label), "tab-connected");
        gtk_widget_remove_css_class(GTK_WIDGET(state->tab_status_label),
                                    "tab-disconnected");
    } else {
        gtk_widget_add_css_class(GTK_WIDGET(state->tab_status_label),
                                 "tab-disconnected");
        gtk_widget_remove_css_class(GTK_WIDGET(state->tab_status_label),
                                    "tab-connected");
    }

    if (state->tab_badge_label != NULL) {
        if (state->unread_count == 0) {
            gtk_widget_set_visible(GTK_WIDGET(state->tab_badge_label), FALSE);
        } else {
            char badge[16];
            if (state->unread_count > 99) {
                g_strlcpy(badge, "99+", sizeof(badge));
            } else {
                snprintf(badge, sizeof(badge), "%u", state->unread_count);
            }
            gtk_label_set_text(state->tab_badge_label, badge);
            gtk_widget_set_visible(GTK_WIDGET(state->tab_badge_label), TRUE);
        }
    }
}

static void on_session_setting_changed(GObject *object, GParamSpec *pspec,
                                       gpointer user_data) {
    (void)object;
    (void)pspec;
    update_session_tab(user_data);
}

static gboolean reset_close_arm(gpointer user_data) {
    AppState *state = user_data;
    state->close_arm_source_id = 0;
    state->close_armed = FALSE;
    if (state->tab_close_button != NULL) {
        gtk_widget_remove_css_class(GTK_WIDGET(state->tab_close_button), "close-armed");
        gtk_widget_set_tooltip_text(GTK_WIDGET(state->tab_close_button), "关闭串口会话");
    }
    return G_SOURCE_REMOVE;
}

static void session_shutdown(AppState *state) {
    if (state == NULL || state->shutting_down) {
        return;
    }
    state->shutting_down = TRUE;
    stop_auto_send(state);
    stop_quick_loop(state, FALSE);
    cancel_connection_hide(state);
    if (state->close_arm_source_id != 0) {
        g_source_remove(state->close_arm_source_id);
        state->close_arm_source_id = 0;
    }
    if (state->quick_save_source_id != 0) {
        g_source_remove(state->quick_save_source_id);
        state->quick_save_source_id = 0;
    }
    quick_save_now(state);
    close_offline_log(state);
    if (state->session_initialized) {
        sl_serial_session_close(&state->session);
    }
    g_clear_pointer(&state->connected_port, g_free);
    if (state->virtual_pairs != NULL && !state->virtual_pair_busy) {
        g_ptr_array_set_size(state->virtual_pairs, 0);
    }
    if (state->virtual_pair_window != NULL) {
        gtk_window_destroy(GTK_WINDOW(state->virtual_pair_window));
        state->virtual_pair_window = NULL;
    }
    state->window = NULL;
}

static GtkWidget *create_session(AppController *controller);

static void remove_session(AppState *state) {
    if (state == NULL || state->controller == NULL) {
        return;
    }
    AppController *controller = state->controller;
    const int page_index = gtk_notebook_page_num(controller->notebook, state->page);
    session_shutdown(state);
    if (page_index >= 0) {
        gtk_notebook_remove_page(controller->notebook, page_index);
    }
    for (guint i = 0; i < controller->sessions->len; ++i) {
        if (g_ptr_array_index(controller->sessions, i) == state) {
            g_ptr_array_remove_index(controller->sessions, i);
            break;
        }
    }
    update_controller_session_count(controller);
    if (controller->sessions->len == 0 && controller->window != NULL) {
        create_session(controller);
    }
}

static void on_session_close_clicked(GtkButton *button, gpointer user_data) {
    AppState *state = user_data;
    if (state->session_initialized && sl_serial_session_is_open(&state->session) &&
        !state->close_armed) {
        state->close_armed = TRUE;
        gtk_widget_add_css_class(GTK_WIDGET(button), "close-armed");
        gtk_widget_set_tooltip_text(GTK_WIDGET(button), "再次点击：断开串口并关闭会话");
        append_log(state, "--", "串口仍处于连接状态，再次点击标签关闭按钮即可断开并关闭");
        if (state->close_arm_source_id != 0) {
            g_source_remove(state->close_arm_source_id);
        }
        state->close_arm_source_id = g_timeout_add(3000, reset_close_arm, state);
        return;
    }
    remove_session(state);
}

static void on_tab_name_saved(GtkButton *button, gpointer user_data) {
    (void)button;
    AppState *state = user_data;
    const char *name = gtk_editable_get_text(GTK_EDITABLE(state->tab_rename_entry));
    char *trimmed = g_strstrip(g_strdup(name));
    if (*trimmed != '\0') {
        g_free(state->display_name);
        state->display_name = g_strndup(trimmed, 32);
        update_session_tab(state);
    }
    g_free(trimmed);
    gtk_popover_popdown(state->tab_rename_popover);
}

static void on_tab_name_entry_activate(GtkEntry *entry, gpointer user_data) {
    (void)entry;
    on_tab_name_saved(NULL, user_data);
}

static void on_tab_title_pressed(GtkGestureClick *gesture, int n_press,
                                 double x, double y, gpointer user_data) {
    (void)gesture;
    (void)x;
    (void)y;
    if (n_press != 2) {
        return;
    }
    AppState *state = user_data;
    gtk_editable_set_text(GTK_EDITABLE(state->tab_rename_entry),
                          state->display_name != NULL ? state->display_name : "");
    gtk_popover_popup(state->tab_rename_popover);
    gtk_widget_grab_focus(GTK_WIDGET(state->tab_rename_entry));
}

static GtkWidget *build_session_tab(AppState *state) {
    GtkWidget *tab = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_widget_add_css_class(tab, "session-tab");

    state->tab_status_label = GTK_LABEL(make_label("●", "session-tab-status", 0.5f));
    gtk_box_append(GTK_BOX(tab), GTK_WIDGET(state->tab_status_label));

    GtkWidget *texts = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    state->tab_title_label = GTK_LABEL(
        make_label(state->display_name, "session-tab-title", 0.0f));
    gtk_label_set_ellipsize(state->tab_title_label, PANGO_ELLIPSIZE_END);
    gtk_widget_set_tooltip_text(GTK_WIDGET(state->tab_title_label), "双击重命名标签");
    GtkGesture *rename_gesture = gtk_gesture_click_new();
    g_signal_connect(rename_gesture, "pressed",
                     G_CALLBACK(on_tab_title_pressed), state);
    gtk_widget_add_controller(GTK_WIDGET(state->tab_title_label),
                              GTK_EVENT_CONTROLLER(rename_gesture));
    state->tab_subtitle_label = GTK_LABEL(
        make_label("未发现串口   115200", "session-tab-subtitle", 0.0f));
    gtk_label_set_ellipsize(state->tab_subtitle_label, PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars(state->tab_subtitle_label, 30);
    gtk_box_append(GTK_BOX(texts), GTK_WIDGET(state->tab_title_label));
    gtk_box_append(GTK_BOX(texts), GTK_WIDGET(state->tab_subtitle_label));
    gtk_box_append(GTK_BOX(tab), texts);

    state->tab_badge_label = GTK_LABEL(make_label("", "session-tab-badge", 0.5f));
    gtk_widget_set_visible(GTK_WIDGET(state->tab_badge_label), FALSE);
    gtk_box_append(GTK_BOX(tab), GTK_WIDGET(state->tab_badge_label));

    state->tab_close_button = GTK_BUTTON(
        gtk_button_new_from_icon_name("window-close-symbolic"));
    gtk_widget_add_css_class(GTK_WIDGET(state->tab_close_button), "session-tab-close");
    gtk_widget_set_tooltip_text(GTK_WIDGET(state->tab_close_button), "关闭串口会话");
    g_signal_connect(state->tab_close_button, "clicked",
                     G_CALLBACK(on_session_close_clicked), state);
    gtk_box_append(GTK_BOX(tab), GTK_WIDGET(state->tab_close_button));

    state->tab_rename_popover = GTK_POPOVER(gtk_popover_new());
    GtkWidget *rename_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_size_request(rename_box, 220, -1);
    gtk_widget_set_margin_top(rename_box, 8);
    gtk_widget_set_margin_bottom(rename_box, 8);
    gtk_widget_set_margin_start(rename_box, 8);
    gtk_widget_set_margin_end(rename_box, 8);
    gtk_box_append(GTK_BOX(rename_box), make_label("标签名称", "panel-title", 0.0f));
    state->tab_rename_entry = GTK_ENTRY(gtk_entry_new());
    gtk_entry_set_max_length(state->tab_rename_entry, 32);
    gtk_box_append(GTK_BOX(rename_box), GTK_WIDGET(state->tab_rename_entry));
    GtkWidget *save_name = gtk_button_new_with_label("保存名称");
    gtk_widget_add_css_class(save_name, "primary-button");
    g_signal_connect(save_name, "clicked", G_CALLBACK(on_tab_name_saved), state);
    g_signal_connect(state->tab_rename_entry, "activate",
                     G_CALLBACK(on_tab_name_entry_activate), state);
    gtk_box_append(GTK_BOX(rename_box), save_name);
    gtk_popover_set_child(state->tab_rename_popover, rename_box);
    gtk_widget_set_parent(GTK_WIDGET(state->tab_rename_popover), tab);

    state->tab_widget = tab;
    return tab;
}

static GtkWidget *build_session_page(AppState *state) {
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_hexpand(root, TRUE);
    gtk_widget_set_vexpand(root, TRUE);
    state->page = root;
    g_object_set_data(G_OBJECT(root), "seriallab-session", state);

    state->connection_shell = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    state->connection_hotspot = gtk_button_new_with_label(
        "● 已连接  ·  移入显示连接设置 ⌄");
    gtk_widget_add_css_class(state->connection_hotspot, "connection-hotspot");
    gtk_widget_set_hexpand(state->connection_hotspot, TRUE);
    gtk_widget_set_tooltip_text(state->connection_hotspot, "显示当前标签的连接设置");
    gtk_widget_set_visible(state->connection_hotspot, FALSE);
    g_signal_connect(state->connection_hotspot, "clicked",
                     G_CALLBACK(on_connection_hotspot_clicked), state);
    gtk_box_append(GTK_BOX(state->connection_shell), state->connection_hotspot);

    state->connection_revealer = GTK_REVEALER(gtk_revealer_new());
    gtk_revealer_set_transition_type(state->connection_revealer,
                                     GTK_REVEALER_TRANSITION_TYPE_SLIDE_UP);
    gtk_revealer_set_transition_duration(state->connection_revealer, 220);
    gtk_revealer_set_child(state->connection_revealer, build_topbar(state));
    gtk_revealer_set_reveal_child(state->connection_revealer, TRUE);
    gtk_box_append(GTK_BOX(state->connection_shell),
                   GTK_WIDGET(state->connection_revealer));
    gtk_box_append(GTK_BOX(root), state->connection_shell);

    GtkEventController *connection_motion = gtk_event_controller_motion_new();
    g_signal_connect(connection_motion, "enter", G_CALLBACK(on_connection_enter), state);
    g_signal_connect(connection_motion, "leave", G_CALLBACK(on_connection_leave), state);
    gtk_widget_add_controller(state->connection_shell, connection_motion);

    GtkWidget *workspace = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_vexpand(workspace, TRUE);
    GtkWidget *monitor = build_monitor(state);
    gtk_box_append(GTK_BOX(workspace), build_sidebar(state));
    gtk_box_append(GTK_BOX(workspace), monitor);
    gtk_box_append(GTK_BOX(root), workspace);
    return root;
}

static GtkWidget *create_session(AppController *controller) {
    AppState *state = g_new0(AppState, 1);
    state->controller = controller;
    state->application = controller->application;
    state->window = controller->window;
    state->session_id = ++controller->next_session_id;
    state->display_name = g_strdup_printf("串口 %u", state->session_id);
    state->view_mode = VIEW_MIXED;
    state->quick_rows = g_ptr_array_new_with_free_func(quick_row_free);
    state->quick_sequence = g_ptr_array_new();
    state->virtual_pairs = g_ptr_array_new_with_free_func(
        (GDestroyNotify)sl_virtual_port_pair_destroy);

    char *quick_name = state->session_id == 1
                           ? g_strdup("quick-strings.ini")
                           : g_strdup_printf("quick-strings-%u.ini", state->session_id);
    char *settings_name = state->session_id == 1
                              ? g_strdup("settings.ini")
                              : g_strdup_printf("settings-%u.ini", state->session_id);
    state->quick_config_path = g_build_filename(g_get_user_config_dir(), "seriallab",
                                                quick_name, NULL);
    state->settings_path = g_build_filename(g_get_user_config_dir(), "seriallab",
                                            settings_name, NULL);
    g_free(quick_name);
    g_free(settings_name);
    load_log_settings(state);

    if (sl_serial_session_init(&state->session, 1024 * 1024,
                               on_serial_data_ready, state) != 0) {
        app_state_free(state);
        return NULL;
    }
    state->session_initialized = TRUE;

    GtkWidget *page = build_session_page(state);
    GtkWidget *tab = build_session_tab(state);
    const int page_index = gtk_notebook_append_page(controller->notebook, page, tab);
    GtkNotebookPage *notebook_page =
        gtk_notebook_get_page(controller->notebook, page);
    g_object_set(notebook_page, "tab-expand", FALSE, "tab-fill", FALSE, NULL);
    gtk_notebook_set_tab_reorderable(controller->notebook, page, TRUE);
    g_ptr_array_add(controller->sessions, state);
    gtk_notebook_set_current_page(controller->notebook, page_index);
    refresh_ports(state);
    g_signal_connect(state->port_dropdown, "notify::selected",
                     G_CALLBACK(on_session_setting_changed), state);
    g_signal_connect(state->baud_dropdown, "notify::selected",
                     G_CALLBACK(on_session_setting_changed), state);
    append_log(state, "--", "SerialLab 串口会话已就绪");
    update_session_tab(state);
    update_controller_session_count(controller);
    return page;
}

static void on_new_session_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    create_session(user_data);
}

static void on_session_switched(GtkNotebook *notebook, GtkWidget *page,
                                guint page_num, gpointer user_data) {
    (void)notebook;
    (void)page_num;
    AppController *controller = user_data;
    AppState *state = page != NULL
                          ? g_object_get_data(G_OBJECT(page), "seriallab-session")
                          : NULL;
    if (state != NULL) {
        state->unread_count = 0;
        update_session_tab(state);
        gtk_widget_grab_focus(GTK_WIDGET(state->send_entry));
    }
    update_controller_session_count(controller);
}

static void on_window_destroy(GtkWidget *widget, gpointer user_data) {
    (void)widget;
    AppController *controller = user_data;
    controller->window = NULL;
    if (controller->sessions != NULL) {
        for (guint i = 0; i < controller->sessions->len; ++i) {
            session_shutdown(g_ptr_array_index(controller->sessions, i));
        }
        g_ptr_array_set_size(controller->sessions, 0);
    }
}

static void app_state_free(gpointer data) {
    AppState *state = data;
    session_shutdown(state);
    if (state->session_initialized) {
        sl_serial_session_destroy(&state->session);
    }
    if (state->quick_rows != NULL) {
        g_ptr_array_unref(state->quick_rows);
    }
    if (state->quick_sequence != NULL) {
        g_ptr_array_unref(state->quick_sequence);
    }
    if (state->virtual_pairs != NULL) {
        g_ptr_array_unref(state->virtual_pairs);
    }
    g_clear_object(&state->port_model);
    g_free(state->quick_config_path);
    g_free(state->settings_path);
    g_free(state->log_directory);
    g_free(state->log_session_stamp);
    g_free(state->connected_port);
    g_free(state->display_name);
    g_free(state);
}

static void app_controller_free(gpointer data) {
    AppController *controller = data;
    if (controller->sessions != NULL) {
        g_ptr_array_unref(controller->sessions);
    }
    g_free(controller);
}

#ifdef __APPLE__
static void on_window_close_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    gtk_window_close(GTK_WINDOW(user_data));
}

static void on_window_minimize_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    gtk_window_minimize(GTK_WINDOW(user_data));
}

static void on_window_maximize_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    GtkWindow *window = GTK_WINDOW(user_data);
    if (gtk_window_is_maximized(window)) {
        gtk_window_unmaximize(window);
    } else {
        gtk_window_maximize(window);
    }
}

static GtkWidget *make_window_control(const char *icon_name,
                                      const char *css_class,
                                      const char *tooltip,
                                      GCallback callback,
                                      GtkWindow *window) {
    GtkWidget *button = gtk_button_new_from_icon_name(icon_name);
    gtk_widget_add_css_class(button, "window-control");
    gtk_widget_add_css_class(button, css_class);
    gtk_widget_set_tooltip_text(button, tooltip);
    g_signal_connect(button, "clicked", callback, window);
    return button;
}
#endif

static void on_activate(GtkApplication *application, gpointer user_data) {
    (void)user_data;
    AppController *existing = g_object_get_data(G_OBJECT(application),
                                                "seriallab-controller");
    if (existing != NULL && existing->window != NULL) {
        gtk_window_present(GTK_WINDOW(existing->window));
        return;
    }

    AppController *controller = g_new0(AppController, 1);
    controller->application = application;
    controller->sessions = g_ptr_array_new_with_free_func(app_state_free);
    g_object_set_data_full(G_OBJECT(application), "seriallab-controller", controller,
                           app_controller_free);

    GtkCssProvider *provider = gtk_css_provider_new();
    char *application_css = g_strconcat(APP_CSS_BASE, APP_CSS_WINDOW_CONTROLS,
                                        APP_CSS_TABS, APP_CSS_WORKSPACE, NULL);
    gtk_css_provider_load_from_string(provider, application_css);
    g_free(application_css);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);

    controller->window = gtk_application_window_new(application);
    gtk_window_set_title(GTK_WINDOW(controller->window), "SerialLab");
    gtk_window_set_default_size(GTK_WINDOW(controller->window), 1440, 900);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    GtkWidget *app_header = gtk_header_bar_new();
    gtk_widget_add_css_class(app_header, "app-header");
#ifdef __APPLE__
    gtk_header_bar_set_show_title_buttons(GTK_HEADER_BAR(app_header), FALSE);
    GtkWidget *window_controls = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
    gtk_box_append(GTK_BOX(window_controls),
                   make_window_control("window-close-symbolic", "window-close",
                                       "关闭", G_CALLBACK(on_window_close_clicked),
                                       GTK_WINDOW(controller->window)));
    gtk_box_append(GTK_BOX(window_controls),
                   make_window_control("window-minimize-symbolic", "window-minimize",
                                       "最小化", G_CALLBACK(on_window_minimize_clicked),
                                       GTK_WINDOW(controller->window)));
    gtk_box_append(GTK_BOX(window_controls),
                   make_window_control("window-maximize-symbolic", "window-maximize",
                                       "最大化 / 还原",
                                       G_CALLBACK(on_window_maximize_clicked),
                                       GTK_WINDOW(controller->window)));
    gtk_header_bar_pack_start(GTK_HEADER_BAR(app_header), window_controls);
#else
    gtk_header_bar_set_show_title_buttons(GTK_HEADER_BAR(app_header), TRUE);
#endif
    GtkWidget *brand_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 7);
    GtkWidget *brand_icon = gtk_image_new_from_icon_name("media-playlist-repeat-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(brand_icon), 19);
    gtk_widget_add_css_class(brand_icon, "brand-icon");
    gtk_box_append(GTK_BOX(brand_box), brand_icon);
    gtk_box_append(GTK_BOX(brand_box), make_label("SerialLab", "brand", 0.0f));
    gtk_header_bar_pack_start(GTK_HEADER_BAR(app_header), brand_box);

    controller->session_count_label = GTK_LABEL(
        make_label("0 个串口会话", "session-count", 1.0f));
    gtk_header_bar_pack_end(GTK_HEADER_BAR(app_header),
                            GTK_WIDGET(controller->session_count_label));
    gtk_window_set_titlebar(GTK_WINDOW(controller->window), app_header);

    controller->notebook = GTK_NOTEBOOK(gtk_notebook_new());
    gtk_widget_add_css_class(GTK_WIDGET(controller->notebook), "session-notebook");
    gtk_notebook_set_show_border(controller->notebook, FALSE);
    gtk_notebook_set_scrollable(controller->notebook, TRUE);
    gtk_notebook_set_tab_pos(controller->notebook, GTK_POS_TOP);
    gtk_widget_set_hexpand(GTK_WIDGET(controller->notebook), TRUE);
    gtk_widget_set_vexpand(GTK_WIDGET(controller->notebook), TRUE);
    g_signal_connect(controller->notebook, "switch-page",
                     G_CALLBACK(on_session_switched), controller);

    GtkWidget *new_session = gtk_button_new_from_icon_name("list-add-symbolic");
    gtk_widget_add_css_class(new_session, "new-session-button");
    gtk_widget_set_tooltip_text(new_session, "新建串口会话");
    g_signal_connect(new_session, "clicked",
                     G_CALLBACK(on_new_session_clicked), controller);
    gtk_notebook_set_action_widget(controller->notebook, new_session, GTK_PACK_END);
    gtk_box_append(GTK_BOX(root), GTK_WIDGET(controller->notebook));
    gtk_window_set_child(GTK_WINDOW(controller->window), root);

    create_session(controller);
    g_signal_connect(controller->window, "destroy",
                     G_CALLBACK(on_window_destroy), controller);
    gtk_window_present(GTK_WINDOW(controller->window));
}

int main(int argc, char **argv) {
#ifdef __APPLE__
    configure_macos_bundle();
#endif
    GtkApplication *application = gtk_application_new("dev.seriallab.app",
                                                       G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(application, "activate", G_CALLBACK(on_activate), NULL);
    const int status = g_application_run(G_APPLICATION(application), argc, argv);
    g_object_unref(application);
    return status;
}
