#include <gtk/gtk.h>
#include <vte/vte.h>
#include <gdk/gdkkeysyms.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <glib/gstdio.h>

typedef struct _App App;
typedef struct _Tab Tab;

typedef struct {
    char language[8];
    char theme[32];
    char chat_backend[32];
    char shell[32];
    int font_size;
} TerminalSettings;

struct _App {
    GtkApplication *application;
    GtkWidget *window;
    GtkWidget *header;
    GtkWidget *notebook;
    GtkWidget *new_tab_button;
    GtkWidget *chat_button;
    GtkWidget *settings_button;
    GtkCssProvider *css_provider;
    GtkAccelGroup *accel_group;
    TerminalSettings settings;
    char *settings_path;
    guint tab_counter;
};

struct _Tab {
    App *app;
    GtkWidget *page;
    GtkWidget *terminal;
    GtkWidget *label;
    GtkWidget *close_button;
    char *fallback_title;
    char *paste_on_start; // Текст для вставки после старта
    char *exec_path;      // Что запускаем
    GPid child_pid;
};

static void update_window_title(App *app);
static void update_tab_title(Tab *tab, const char *title);
static void create_new_tab_ext(App *app, const char *exec_path, const char *paste_data, const char *title);
static void open_chat_with_selection(App *app);
static void open_settings_dialog(App *app);
static void apply_all_settings(App *app);

static void create_new_tab(App *app) {
    create_new_tab_ext(app, NULL, NULL, NULL);
}

typedef struct {
    const char *id;
    const char *name;
    const char *window_bg;
    const char *header_bg;
    const char *header_border;
    const char *tab_bg;
    const char *tab_hover_bg;
    const char *tab_active_bg;
    const char *button_bg;
    const char *button_hover_bg;
    const char *button_border;
    const char *button_text;
    const char *terminal_fg;
    const char *terminal_bg;
    const char *terminal_cursor;
    const char *terminal_cursor_fg;
} ThemePreset;

static const ThemePreset THEME_PRESETS[] = {
    {"tokyo-night", "Tokyo Night", "#24283b", "#1f2335", "#292e42", "#1f2335", "#292e42", "#7aa2f7", "#292e42", "#3b4261", "#7aa2f7", "#c0caf5", "#c0caf5", "#1a1b26", "#7aa2f7", "#1a1b26"},
    {"github-dark", "GitHub Dark", "#0d1117", "#161b22", "#30363d", "#161b22", "#21262d", "#1f6feb", "#21262d", "#30363d", "#58a6ff", "#c9d1d9", "#c9d1d9", "#0d1117", "#58a6ff", "#0d1117"},
    {"github-light", "GitHub Light", "#f6f8fa", "#ffffff", "#d0d7de", "#ffffff", "#f3f4f6", "#0969da", "#f3f4f6", "#d0d7de", "#0969da", "#1f2328", "#1f2328", "#ffffff", "#0969da", "#ffffff"},
    {"dracula", "Dracula", "#282a36", "#21222c", "#44475a", "#21222c", "#282a36", "#6272a4", "#282a36", "#44475a", "#bd93f9", "#f8f8f2", "#f8f8f2", "#282a36", "#bd93f9", "#282a36"},
    {"nord", "Nord", "#2e3440", "#3b4252", "#4c566a", "#3b4252", "#434c5e", "#5e81ac", "#434c5e", "#4c566a", "#88c0d0", "#d8dee9", "#d8dee9", "#2e3440", "#88c0d0", "#2e3440"},
};

typedef struct {
    const char *id;
    const char *label;
    const char *command;
    const char *aliases[5];
} ChatBackendPreset;

static const ChatBackendPreset CHAT_BACKENDS[] = {
    {"pi", "Pi", "pi", {"pi", "pi-cli", NULL}},
    {"codex", "Codex", "codex", {"codex", "codex-cli", NULL}},
    {"opencode", "OpenCode", "opencode", {"opencode", "open-code", "open_code", NULL}},
    {"openclaude", "OpenClaude", "openclaude", {"openclaude", "open-claude", NULL}},
    {"claude", "Claude Code", "claude", {"claude", "claude-code", NULL}},
    {"gemini", "Gemini CLI", "gemini", {"gemini", "gemini-cli", NULL}},
    {"qwen", "Qwen Code", "qwen", {"qwen", "qwen-code", NULL}},
    {"copilot", "GitHub Copilot", "copilot", {"copilot", "github-copilot", NULL}},
};

static const ThemePreset *find_theme_preset(const char *id) {
    for (guint i = 0; i < G_N_ELEMENTS(THEME_PRESETS); i++) {
        if (g_strcmp0(THEME_PRESETS[i].id, id) == 0) {
            return &THEME_PRESETS[i];
        }
    }
    return &THEME_PRESETS[0];
}

static const ChatBackendPreset *find_chat_backend_preset(const char *id) {
    for (guint i = 0; i < G_N_ELEMENTS(CHAT_BACKENDS); i++) {
        if (g_strcmp0(CHAT_BACKENDS[i].id, id) == 0) {
            return &CHAT_BACKENDS[i];
        }
    }
    return &CHAT_BACKENDS[0];
}

static char *find_asset_path_for_aliases(const char *const *aliases) {
    char *cwd = g_get_current_dir();
    char *exe = NULL;
    GError *err = NULL;
    char *exe_path = g_file_read_link("/proc/self/exe", &err);
    if (exe_path) {
        exe = g_path_get_dirname(exe_path);
        g_free(exe_path);
    } else if (err) {
        g_error_free(err);
    }

    const char *roots[3] = { cwd, exe, NULL };
    const char *exts[] = { "png", "jpg", "jpeg", "webp", "bmp", NULL };

    for (guint r = 0; roots[r]; r++) {
        for (guint a = 0; aliases[a]; a++) {
            for (guint e = 0; exts[e]; e++) {
                char *path = g_build_filename(roots[r], "images", aliases[a], NULL);
                char *full = g_strdup_printf("%s.%s", path, exts[e]);
                g_free(path);
                if (g_file_test(full, G_FILE_TEST_EXISTS)) {
                    g_free(cwd);
                    g_free(exe);
                    return full;
                }
                g_free(full);
            }
        }
    }

    g_free(cwd);
    g_free(exe);
    return NULL;
}

static GtkWidget *create_backend_image(const char *const *aliases, int size) {
    char *path = find_asset_path_for_aliases(aliases);
    if (path) {
        GError *err = NULL;
        GdkPixbuf *pix = gdk_pixbuf_new_from_file_at_scale(path, size, size, TRUE, &err);
        g_free(path);
        if (pix) {
            GtkWidget *img = gtk_image_new_from_pixbuf(pix);
            g_object_unref(pix);
            return img;
        }
        if (err) g_error_free(err);
    }

    return gtk_image_new_from_icon_name("application-x-executable-symbolic", GTK_ICON_SIZE_DIALOG);
}

static PangoFontDescription *create_font_desc(int size) {
    const char *fonts[] = { "JetBrains Mono", "Fira Code", "Monospace" };
    for (guint i = 0; i < G_N_ELEMENTS(fonts); i++) {
        char *desc_str = g_strdup_printf("%s %d", fonts[i], size > 0 ? size : 11);
        PangoFontDescription *desc = pango_font_description_from_string(desc_str);
        g_free(desc_str);
        if (desc) return desc;
    }
    return NULL;
}

static void apply_terminal_profile(App *app, VteTerminal *term) {
    const ThemePreset *theme = find_theme_preset(app->settings.theme);
    GdkRGBA fg, bg, cursor, cursor_fg;
    gdk_rgba_parse(&fg, theme->terminal_fg);
    gdk_rgba_parse(&bg, theme->terminal_bg);
    gdk_rgba_parse(&cursor, theme->terminal_cursor);
    gdk_rgba_parse(&cursor_fg, theme->terminal_cursor_fg);

    PangoFontDescription *desc = create_font_desc(app->settings.font_size);
    if (desc) {
        vte_terminal_set_font(term, desc);
        pango_font_description_free(desc);
    }

    vte_terminal_set_color_foreground(term, &fg);
    vte_terminal_set_color_background(term, &bg);
    vte_terminal_set_color_cursor(term, &cursor);
    vte_terminal_set_color_cursor_foreground(term, &cursor_fg);
    vte_terminal_set_cursor_shape(term, VTE_CURSOR_SHAPE_BLOCK);
    vte_terminal_set_cursor_blink_mode(term, VTE_CURSOR_BLINK_ON);
    vte_terminal_set_scroll_on_output(term, TRUE);
    vte_terminal_set_scroll_on_keystroke(term, TRUE);
    vte_terminal_set_scrollback_lines(term, 10000);
    vte_terminal_set_mouse_autohide(term, TRUE);
}

static char *build_theme_css(const ThemePreset *theme, int font_size) {
    char *window_bg = g_strdup(theme->window_bg);
    char *header_bg = g_strdup(theme->header_bg);
    char *header_border = g_strdup(theme->header_border);
    char *tab_bg = g_strdup(theme->tab_bg);
    char *tab_hover = g_strdup(theme->tab_hover_bg);
    char *tab_active = g_strdup(theme->tab_active_bg);
    char *button_bg = g_strdup(theme->button_bg);
    char *button_hover = g_strdup(theme->button_hover_bg);
    char *button_border = g_strdup(theme->button_border);
    char *button_text = g_strdup(theme->button_text);
    char *terminal_bg = g_strdup(theme->terminal_bg);
    char *terminal_fg = g_strdup(theme->terminal_fg);
    char *css = g_strdup_printf(
        "* { font-family: 'Inter', 'Cantarell', 'Sans'; font-size: %dpt; }"
        "window { background: %s; }"
        "headerbar { background: %s; color: %s; border: 0; border-bottom: 1px solid %s; box-shadow: none; }"
        "headerbar button { background: %s; color: %s; border: 1px solid %s; border-radius: 10px; padding: 6px 10px; background-image: none; }"
        "headerbar button:hover { background: %s; }"
        "headerbar button:active { background: %s; }"
        "notebook, notebook > stack, notebook > header, notebook > header.top, notebook > header.bottom, notebook > header.left, notebook > header.right { background: %s; border: 0; box-shadow: none; }"
        "notebook tab { background: %s; color: %s; border: 1px solid %s; border-radius: 12px; padding: 6px 12px; margin: 8px 4px 6px 4px; min-width: 160px; }"
        "notebook tab label { color: %s; }"
        "#tab-close-button { background: %s; color: %s; border: 1px solid %s; border-radius: 8px; min-width: 24px; min-height: 24px; padding: 0; margin-left: 8px; background-image: none; }"
        "#tab-close-button:hover { background: %s; }"
        "notebook tab:hover { background: %s; }"
        "notebook tab:checked { background: %s; border-color: %s; }"
        "notebook tab:checked label { color: %s; }"
        "button#backend-card { background: %s; color: %s; border: 1px solid %s; border-radius: 14px; padding: 8px; background-image: none; }"
        "button#backend-card:hover { background: %s; }"
        "button#backend-card:checked { background: %s; border-color: %s; }"
        "button#backend-card label { color: %s; }"
        "#settings-root { background: %s; }"
        "#settings-dialog, #settings-dialog > box, #settings-root, #settings-root > box { background: %s; }"
        "#settings-frame { background: %s; border: 1px solid %s; border-radius: 16px; }"
        "#settings-frame > label { color: %s; font-weight: 700; padding: 4px 10px; }"
        "#settings-subtitle, #settings-hint { color: %s; opacity: 0.75; }"
        "#settings-dialog label { color: %s; }"
        "#settings-dialog combobox, #settings-dialog spinbutton, #settings-dialog entry { background: %s; color: %s; border: 1px solid %s; border-radius: 10px; background-image: none; }"
        "#settings-dialog combobox button, #settings-dialog spinbutton button { background: %s; color: %s; border: 1px solid %s; background-image: none; }"
        "#settings-dialog combobox button:hover, #settings-dialog spinbutton button:hover { background: %s; }"
        "combobox window.popup, combobox menu { background: %s; border: 1px solid %s; border-radius: 10px; }"
        "combobox menuitem { color: %s; padding: 6px 12px; }"
        "combobox menuitem:hover { background: %s; }"
        "#settings-dialog button { background: %s; color: %s; border: 1px solid %s; border-radius: 10px; background-image: none; }"
        "#settings-dialog button:hover { background: %s; }"
        "#settings-dialog button:active { background: %s; }"
        "#backend-flow { background: transparent; }"
        "#terminal-page { background: %s; }"
        ".background { background: %s; }",
        font_size,
        window_bg, header_bg, button_text, header_border,
        button_bg, button_text, button_border, button_hover, button_bg,
        window_bg, tab_bg, button_text, button_border, button_text,
        button_bg, button_text, button_border, button_hover, tab_hover,
        tab_active, button_border, button_text,
        button_bg, button_text, button_border, button_hover, tab_active, button_border, button_text,
        window_bg, window_bg, window_bg, button_border, button_text, button_text,
        button_text, // #settings-dialog label
        button_bg, button_text, button_border, // combobox entry
        button_bg, button_text, button_border, // combobox button
        button_hover, // combobox button hover
        button_bg, button_border, // combobox popup
        button_text, // menuitem color
        button_hover, // menuitem hover
        button_bg, button_text, button_border, // dialog button
        button_hover, button_bg, // dialog button hover/active
        terminal_bg, terminal_bg);
    g_free(window_bg);
    g_free(header_bg);
    g_free(header_border);
    g_free(tab_bg);
    g_free(tab_hover);
    g_free(tab_active);
    g_free(button_bg);
    g_free(button_hover);
    g_free(button_border);
    g_free(button_text);
    g_free(terminal_bg);
    g_free(terminal_fg);
    return css;
}

static const char *ui_text(App *app, const char *key) {
    const char *lang = app->settings.language;
    if (g_strcmp0(key, "chat") == 0) {
        if (g_strcmp0(lang, "ru") == 0) return "Чат";
        if (g_strcmp0(lang, "ua") == 0) return "Чат";
        if (g_strcmp0(lang, "de") == 0) return "Chat";
        if (g_strcmp0(lang, "es") == 0) return "Chat";
        if (g_strcmp0(lang, "fr") == 0) return "Chat";
        return "Chat";
    }
    if (g_strcmp0(key, "settings") == 0) {
        if (g_strcmp0(lang, "ru") == 0) return "Настройки";
        if (g_strcmp0(lang, "ua") == 0) return "Налаштування";
        if (g_strcmp0(lang, "de") == 0) return "Einstellungen";
        if (g_strcmp0(lang, "es") == 0) return "Ajustes";
        if (g_strcmp0(lang, "fr") == 0) return "Paramètres";
        if (g_strcmp0(lang, "ko") == 0) return "설정";
        if (g_strcmp0(lang, "zh") == 0) return "设置";
        if (g_strcmp0(lang, "ja") == 0) return "設定";
        return "Settings";
    }
    if (g_strcmp0(key, "new_tab") == 0) {
        if (g_strcmp0(lang, "ru") == 0) return "Новая вкладка";
        if (g_strcmp0(lang, "ua") == 0) return "Нова вкладка";
        if (g_strcmp0(lang, "de") == 0) return "Neuer Tab";
        if (g_strcmp0(lang, "es") == 0) return "Nueva pestaña";
        if (g_strcmp0(lang, "fr") == 0) return "Nouvel onglet";
        return "New Tab";
    }
    if (g_strcmp0(key, "close_tab") == 0) {
        if (g_strcmp0(lang, "ru") == 0) return "Закрыть вкладку";
        if (g_strcmp0(lang, "ua") == 0) return "Закрити вкладку";
        if (g_strcmp0(lang, "de") == 0) return "Tab schließen";
        if (g_strcmp0(lang, "es") == 0) return "Cerrar pestaña";
        if (g_strcmp0(lang, "fr") == 0) return "Fermer l'onglet";
        return "Close tab";
    }
    if (g_strcmp0(key, "save") == 0) {
        if (g_strcmp0(lang, "ru") == 0) return "Сохранить";
        if (g_strcmp0(lang, "ua") == 0) return "Зберегти";
        if (g_strcmp0(lang, "de") == 0) return "Speichern";
        if (g_strcmp0(lang, "es") == 0) return "Guardar";
        if (g_strcmp0(lang, "fr") == 0) return "Enregistrer";
        if (g_strcmp0(lang, "ko") == 0) return "저장";
        if (g_strcmp0(lang, "zh") == 0) return "保存";
        if (g_strcmp0(lang, "ja") == 0) return "保存";
        return "Save";
    }
    if (g_strcmp0(key, "cancel") == 0) {
        if (g_strcmp0(lang, "ru") == 0) return "Отмена";
        if (g_strcmp0(lang, "ua") == 0) return "Скасувати";
        if (g_strcmp0(lang, "de") == 0) return "Abbrechen";
        if (g_strcmp0(lang, "es") == 0) return "Cancelar";
        if (g_strcmp0(lang, "fr") == 0) return "Annuler";
        if (g_strcmp0(lang, "ko") == 0) return "취소";
        if (g_strcmp0(lang, "zh") == 0) return "取消";
        if (g_strcmp0(lang, "ja") == 0) return "キャンセル";
        return "Cancel";
    }
    if (g_strcmp0(key, "language") == 0) {
        if (g_strcmp0(lang, "ru") == 0) return "Язык";
        if (g_strcmp0(lang, "ua") == 0) return "Мова";
        if (g_strcmp0(lang, "de") == 0) return "Sprache";
        if (g_strcmp0(lang, "es") == 0) return "Idioma";
        if (g_strcmp0(lang, "fr") == 0) return "Langue";
        if (g_strcmp0(lang, "ko") == 0) return "언어";
        if (g_strcmp0(lang, "zh") == 0) return "语言";
        if (g_strcmp0(lang, "ja") == 0) return "言語";
        return "Language";
    }
    if (g_strcmp0(key, "theme") == 0) {
        if (g_strcmp0(lang, "ru") == 0) return "Тема";
        if (g_strcmp0(lang, "ua") == 0) return "Тема";
        if (g_strcmp0(lang, "de") == 0) return "Thema";
        if (g_strcmp0(lang, "es") == 0) return "Tema";
        if (g_strcmp0(lang, "fr") == 0) return "Thème";
        if (g_strcmp0(lang, "ko") == 0) return "테마";
        if (g_strcmp0(lang, "zh") == 0) return "主题";
        if (g_strcmp0(lang, "ja") == 0) return "テーマ";
        return "Theme";
    }
    if (g_strcmp0(key, "font_size") == 0) {
        if (g_strcmp0(lang, "ru") == 0) return "Размер шрифта";
        if (g_strcmp0(lang, "ua") == 0) return "Розмір шрифту";
        if (g_strcmp0(lang, "de") == 0) return "Schriftgröße";
        if (g_strcmp0(lang, "es") == 0) return "Tamaño de fuente";
        if (g_strcmp0(lang, "fr") == 0) return "Taille de police";
        if (g_strcmp0(lang, "ko") == 0) return "글꼴 크기";
        if (g_strcmp0(lang, "zh") == 0) return "字体大小";
        if (g_strcmp0(lang, "ja") == 0) return "フォントサイズ";
        return "Font size";
    }
    if (g_strcmp0(key, "chat_backend") == 0) {
        if (g_strcmp0(lang, "ru") == 0) return "Чат-агент";
        if (g_strcmp0(lang, "ua") == 0) return "Чат-агент";
        if (g_strcmp0(lang, "de") == 0) return "Chat-Backend";
        if (g_strcmp0(lang, "es") == 0) return "Backend de chat";
        if (g_strcmp0(lang, "fr") == 0) return "Backend de chat";
        if (g_strcmp0(lang, "ko") == 0) return "채팅 백엔드";
        if (g_strcmp0(lang, "zh") == 0) return "聊天后端";
        if (g_strcmp0(lang, "ja") == 0) return "チャットバックエンド";
        return "Chat backend";
    }
    if (g_strcmp0(key, "settings_title") == 0) {
        if (g_strcmp0(lang, "ru") == 0) return "Настройки терминала";
        if (g_strcmp0(lang, "ua") == 0) return "Налаштування термінала";
        if (g_strcmp0(lang, "de") == 0) return "Terminal-Einstellungen";
        if (g_strcmp0(lang, "es") == 0) return "Ajustes del terminal";
        if (g_strcmp0(lang, "fr") == 0) return "Paramètres du terminal";
        if (g_strcmp0(lang, "ko") == 0) return "터미널 설정";
        if (g_strcmp0(lang, "zh") == 0) return "终端设置";
        if (g_strcmp0(lang, "ja") == 0) return "ターミナル設定";
        return "Terminal Settings";
    }
    if (g_strcmp0(key, "settings_subtitle") == 0) {
        if (g_strcmp0(lang, "ru") == 0) return "Язык • Тема • Шрифт • Чат-агент";
        if (g_strcmp0(lang, "ua") == 0) return "Мова • Тема • Шрифт • Чат-агент";
        if (g_strcmp0(lang, "de") == 0) return "Sprache • Thema • Schrift • Chat-Backend";
        if (g_strcmp0(lang, "es") == 0) return "Idioma • Tema • Fuente • Backend de chat";
        if (g_strcmp0(lang, "fr") == 0) return "Langue • Thème • Police • Backend de chat";
        if (g_strcmp0(lang, "ko") == 0) return "언어 • 테마 • 글꼴 • 채팅 백엔드";
        if (g_strcmp0(lang, "zh") == 0) return "语言 • 主题 • 字体 • 聊天后端";
        if (g_strcmp0(lang, "ja") == 0) return "言語 • テーマ • フォント • チャットバックエンド";
        return "Language • Theme • Font • Chat backend";
    }
    if (g_strcmp0(key, "general") == 0) {
        if (g_strcmp0(lang, "ru") == 0) return "Основные";
        if (g_strcmp0(lang, "ua") == 0) return "Основні";
        if (g_strcmp0(lang, "de") == 0) return "Allgemein";
        if (g_strcmp0(lang, "es") == 0) return "General";
        if (g_strcmp0(lang, "fr") == 0) return "Général";
        if (g_strcmp0(lang, "ko") == 0) return "일반";
        if (g_strcmp0(lang, "zh") == 0) return "通用";
        if (g_strcmp0(lang, "ja") == 0) return "一般";
        return "General";
    }
    if (g_strcmp0(key, "settings_hint") == 0) {
        if (g_strcmp0(lang, "ru") == 0) return "Подсказка: настройки сохраняются в ~/.config/blue-terminal/settings.ini";
        if (g_strcmp0(lang, "ua") == 0) return "Підказка: налаштування зберігаються в ~/.config/blue-terminal/settings.ini";
        if (g_strcmp0(lang, "de") == 0) return "Tipp: Einstellungen werden in ~/.config/blue-terminal/settings.ini gespeichert";
        if (g_strcmp0(lang, "es") == 0) return "Tip: los ajustes se guardan en ~/.config/blue-terminal/settings.ini";
        if (g_strcmp0(lang, "fr") == 0) return "Astuce: les paramètres sont enregistrés dans ~/.config/blue-terminal/settings.ini";
        return "Tip: these settings are saved to ~/.config/blue-terminal/settings.ini";
    }
    if (g_strcmp0(key, "chat_hint") == 0) {
        if (g_strcmp0(lang, "ru") == 0) return "Выберите AI CLI, который откроется при нажатии Chat или Ctrl+L.";
        if (g_strcmp0(lang, "ua") == 0) return "Оберіть AI CLI, який відкриється при натисканні Chat або Ctrl+L.";
        if (g_strcmp0(lang, "de") == 0) return "Wählen Sie das AI CLI, das beim Drücken von Chat oder Ctrl+L geöffnet wird.";
        if (g_strcmp0(lang, "es") == 0) return "Elija el AI CLI que se abre al presionar Chat o Ctrl+L.";
        if (g_strcmp0(lang, "fr") == 0) return "Choisissez le CLI AI qui s'ouvre en appuyant sur Chat ou Ctrl+L.";
        return "Choose which AI CLI opens when you press Chat or Ctrl+L.";
    }
    if (g_strcmp0(key, "images_hint") == 0) {
        if (g_strcmp0(lang, "ru") == 0) return "Изображения загружаются из ./images и масштабируются автоматически.";
        if (g_strcmp0(lang, "ua") == 0) return "Зображення завантажуються з ./images і масштабуються автоматично.";
        if (g_strcmp0(lang, "de") == 0) return "Bilder werden aus ./images geladen und automatisch skaliert.";
        if (g_strcmp0(lang, "es") == 0) return "Las imágenes se cargan desde ./images y se escalan automáticamente.";
        if (g_strcmp0(lang, "fr") == 0) return "Les images sont chargées depuis ./images et redimensionnées automatiquement.";
        return "Images are loaded from ./images and auto-scaled.";
    }
    if (g_strcmp0(key, "shell") == 0) {
        if (g_strcmp0(lang, "ru") == 0) return "Оболочка";
        if (g_strcmp0(lang, "ua") == 0) return "Оболонка";
        return "Shell";
    }
    return key;
}

static void apply_language_labels(App *app) {
    if (app->chat_button) {
        gtk_button_set_label(GTK_BUTTON(app->chat_button), ui_text(app, "chat"));
        gtk_widget_set_tooltip_text(app->chat_button, ui_text(app, "chat"));
    }
    if (app->settings_button) {
        gtk_button_set_label(GTK_BUTTON(app->settings_button), ui_text(app, "settings"));
        gtk_widget_set_tooltip_text(app->settings_button, ui_text(app, "settings"));
    }
    if (app->new_tab_button) gtk_widget_set_tooltip_text(app->new_tab_button, ui_text(app, "new_tab"));
}

static void apply_css(App *app) {
    const ThemePreset *theme = find_theme_preset(app->settings.theme);
    char *css = build_theme_css(theme, app->settings.font_size);
    if (!app->css_provider) {
        app->css_provider = gtk_css_provider_new();
        gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(app->css_provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }
    gtk_css_provider_load_from_data(app->css_provider, css, -1, NULL);
    g_free(css);
}

static void apply_existing_terminals(App *app) {
    GtkNotebook *nb = GTK_NOTEBOOK(app->notebook);
    int pages = gtk_notebook_get_n_pages(nb);
    for (int i = 0; i < pages; i++) {
        GtkWidget *page = gtk_notebook_get_nth_page(nb, i);
        GtkWidget *terminal = g_object_get_data(G_OBJECT(page), "terminal");
        if (terminal) {
            apply_terminal_profile(app, VTE_TERMINAL(terminal));
        }
    }
}

static void apply_all_settings(App *app) {
    apply_css(app);
    apply_existing_terminals(app);
    apply_language_labels(app);
}

static void init_default_settings(TerminalSettings *s) {
    g_strlcpy(s->language, "en", sizeof(s->language));
    g_strlcpy(s->theme, "tokyo-night", sizeof(s->theme));
    g_strlcpy(s->chat_backend, "pi", sizeof(s->chat_backend));
    g_strlcpy(s->shell, "zsh", sizeof(s->shell));
    s->font_size = 11;
}

static char *get_settings_path(void) {
    char *dir = g_build_filename(g_get_user_config_dir(), "blue-terminal", NULL);
    g_mkdir_with_parents(dir, 0700);
    char *path = g_build_filename(dir, "settings.ini", NULL);
    g_free(dir);
    return path;
}

static void load_terminal_settings(App *app) {
    init_default_settings(&app->settings);
    if (!app->settings_path) {
        app->settings_path = get_settings_path();
    }

    GKeyFile *kf = g_key_file_new();
    if (g_key_file_load_from_file(kf, app->settings_path, G_KEY_FILE_NONE, NULL)) {
        gchar *v = NULL;
        if ((v = g_key_file_get_string(kf, "Terminal", "language", NULL))) {
            g_strlcpy(app->settings.language, v, sizeof(app->settings.language));
            g_free(v);
        }
        if ((v = g_key_file_get_string(kf, "Terminal", "theme", NULL))) {
            g_strlcpy(app->settings.theme, v, sizeof(app->settings.theme));
            g_free(v);
        }
        if ((v = g_key_file_get_string(kf, "Terminal", "chat_backend", NULL))) {
            g_strlcpy(app->settings.chat_backend, v, sizeof(app->settings.chat_backend));
            g_free(v);
        }
        if ((v = g_key_file_get_string(kf, "Terminal", "shell", NULL))) {
            g_strlcpy(app->settings.shell, v, sizeof(app->settings.shell));
            g_free(v);
        }
        app->settings.font_size = g_key_file_get_integer(kf, "Terminal", "font_size", NULL);
        if (app->settings.font_size <= 0) app->settings.font_size = 11;
    }
    g_key_file_unref(kf);
}

static void save_terminal_settings(App *app) {
    if (!app->settings_path) {
        app->settings_path = get_settings_path();
    }

    GKeyFile *kf = g_key_file_new();
    g_key_file_set_string(kf, "Terminal", "language", app->settings.language);
    g_key_file_set_string(kf, "Terminal", "theme", app->settings.theme);
    g_key_file_set_string(kf, "Terminal", "chat_backend", app->settings.chat_backend);
    g_key_file_set_string(kf, "Terminal", "shell", app->settings.shell);
    g_key_file_set_integer(kf, "Terminal", "font_size", app->settings.font_size);

    gsize length = 0;
    gchar *data = g_key_file_to_data(kf, &length, NULL);
    if (data) {
        g_file_set_contents(app->settings_path, data, length, NULL);
        g_free(data);
    }
    g_key_file_unref(kf);
}

typedef struct {
    App *app;
    GtkWidget *lang_combo;
    GtkWidget *theme_combo;
    GtkWidget *shell_combo;
    GtkWidget *font_spin;
    GtkWidget *backend_grid;
    gchar *selected_backend;
    gboolean updating_backend_selection;
} SettingsDialogState;

static void settings_state_free(SettingsDialogState *state) {
    if (!state) return;
    g_free(state->selected_backend);
    g_free(state);
}

static void sync_backend_cards(SettingsDialogState *state) {
    if (!state || !state->backend_grid) return;
    state->updating_backend_selection = TRUE;
    GList *children = gtk_container_get_children(GTK_CONTAINER(state->backend_grid));
    for (GList *l = children; l; l = l->next) {
        GtkWidget *btn = gtk_bin_get_child(GTK_BIN(l->data));
        if (GTK_IS_TOGGLE_BUTTON(btn)) {
            const char *id = g_object_get_data(G_OBJECT(btn), "backend-id");
            gboolean active = g_strcmp0(id, state->selected_backend) == 0;
            if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(btn)) != active) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(btn), active);
            }
        }
    }
    g_list_free(children);
    state->updating_backend_selection = FALSE;
}

static void on_backend_card_toggled(GtkToggleButton *button, gpointer user_data) {
    SettingsDialogState *state = user_data;
    if (state->updating_backend_selection) return;

    if (!gtk_toggle_button_get_active(button)) {
        const char *id = g_object_get_data(G_OBJECT(button), "backend-id");
        if (g_strcmp0(id, state->selected_backend) == 0) {
            state->updating_backend_selection = TRUE;
            gtk_toggle_button_set_active(button, TRUE);
            state->updating_backend_selection = FALSE;
        }
        return;
    }

    const char *id = g_object_get_data(G_OBJECT(button), "backend-id");
    if (id) {
        g_free(state->selected_backend);
        state->selected_backend = g_strdup(id);
        sync_backend_cards(state);
    }
}

static GtkWidget *build_backend_card(SettingsDialogState *state, const ChatBackendPreset *preset, gboolean active) {
    GtkWidget *button = gtk_toggle_button_new();
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    GtkWidget *img = create_backend_image(preset->aliases, 56);
    GtkWidget *label = gtk_label_new(preset->label);
    GtkWidget *cmd = gtk_label_new(preset->command);

    gtk_widget_set_size_request(button, 170, 150);
    gtk_widget_set_name(button, "backend-card");
    gtk_button_set_relief(GTK_BUTTON(button), GTK_RELIEF_NONE);

    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_label_set_ellipsize(GTK_LABEL(cmd), PANGO_ELLIPSIZE_END);
    gtk_widget_set_halign(img, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(label, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(cmd, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top(box, 10);
    gtk_widget_set_margin_bottom(box, 10);
    gtk_widget_set_margin_start(box, 12);
    gtk_widget_set_margin_end(box, 12);

    gtk_box_pack_start(GTK_BOX(box), img, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), cmd, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(button), box);
    
    g_object_set_data(G_OBJECT(button), "backend-id", (gpointer)preset->id);
    
    // Сначала устанавливаем состояние, потом подключаем сигнал, чтобы избежать лишнего вызова во время создания
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(button), active);
    g_signal_connect(button, "toggled", G_CALLBACK(on_backend_card_toggled), state);
    
    return button;
}

static void on_settings_dialog_response(GtkDialog *dialog, gint response_id, gpointer user_data) {
    App *app = user_data;
    SettingsDialogState *state = g_object_get_data(G_OBJECT(dialog), "settings-state");
    if (response_id == GTK_RESPONSE_OK && state) {
        const char *lang = gtk_combo_box_get_active_id(GTK_COMBO_BOX(state->lang_combo));
        const char *theme = gtk_combo_box_get_active_id(GTK_COMBO_BOX(state->theme_combo));
        const char *shell = gtk_combo_box_get_active_id(GTK_COMBO_BOX(state->shell_combo));
        const char *backend = state->selected_backend;
        if (lang) g_strlcpy(app->settings.language, lang, sizeof(app->settings.language));
        if (theme) g_strlcpy(app->settings.theme, theme, sizeof(app->settings.theme));
        if (shell) g_strlcpy(app->settings.shell, shell, sizeof(app->settings.shell));
        if (backend) g_strlcpy(app->settings.chat_backend, backend, sizeof(app->settings.chat_backend));
        app->settings.font_size = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(state->font_spin));
        save_terminal_settings(app);
        apply_all_settings(app);
    }
    gtk_widget_destroy(GTK_WIDGET(dialog));
}

static void open_settings_dialog(App *app) {
    GtkWidget *dialog = gtk_dialog_new_with_buttons(
        ui_text(app, "settings"),
        GTK_WINDOW(app->window),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        ui_text(app, "cancel"), GTK_RESPONSE_CANCEL,
        ui_text(app, "save"), GTK_RESPONSE_OK,
        NULL);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 980, 720);
    gtk_widget_set_name(dialog, "settings-dialog");

    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_set_name(root, "settings-root");
    gtk_container_set_border_width(GTK_CONTAINER(root), 18);
    // Ключевое исправление: используем pack_start с расширением
    gtk_box_pack_start(GTK_BOX(content), root, TRUE, TRUE, 0);

    GtkWidget *title = gtk_label_new(NULL);
    char *title_markup = g_markup_printf_escaped("<span size='large' weight='bold'>%s</span>", ui_text(app, "settings_title"));
    gtk_label_set_markup(GTK_LABEL(title), title_markup);
    g_free(title_markup);
    gtk_widget_set_halign(title, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(root), title, FALSE, FALSE, 0);

    GtkWidget *subtitle = gtk_label_new(ui_text(app, "settings_subtitle"));
    gtk_widget_set_halign(subtitle, GTK_ALIGN_START);
    gtk_widget_set_name(subtitle, "settings-subtitle");
    gtk_box_pack_start(GTK_BOX(root), subtitle, FALSE, FALSE, 0);

    GtkWidget *columns = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    gtk_widget_set_hexpand(columns, TRUE);
    gtk_widget_set_vexpand(columns, TRUE);
    gtk_box_pack_start(GTK_BOX(root), columns, TRUE, TRUE, 0);

    SettingsDialogState *state = g_new0(SettingsDialogState, 1);
    state->app = app;
    state->selected_backend = g_strdup(app->settings.chat_backend);
    g_object_set_data_full(G_OBJECT(dialog), "settings-state", state, (GDestroyNotify)settings_state_free);

    // General Column
    GtkWidget *general_frame = gtk_frame_new(NULL);
    gtk_widget_set_hexpand(general_frame, TRUE);
    gtk_widget_set_vexpand(general_frame, TRUE);
    gtk_widget_set_name(general_frame, "settings-frame");
    gtk_frame_set_shadow_type(GTK_FRAME(general_frame), GTK_SHADOW_NONE);

    GtkWidget *general_label = gtk_label_new(NULL);
    char *general_markup = g_markup_printf_escaped("<b>%s</b>", ui_text(app, "general"));
    gtk_label_set_markup(GTK_LABEL(general_label), general_markup);
    g_free(general_markup);
    gtk_widget_set_halign(general_label, GTK_ALIGN_START);
    gtk_frame_set_label_widget(GTK_FRAME(general_frame), general_label);

    GtkWidget *general_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_container_set_border_width(GTK_CONTAINER(general_box), 18);
    gtk_container_add(GTK_CONTAINER(general_frame), general_box);

    GtkWidget *general_grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(general_grid), 12);
    gtk_grid_set_column_spacing(GTK_GRID(general_grid), 14);

    GtkWidget *lang_label = gtk_label_new(ui_text(app, "language"));
    GtkWidget *theme_label = gtk_label_new(ui_text(app, "theme"));
    GtkWidget *shell_label = gtk_label_new(ui_text(app, "shell"));
    GtkWidget *font_label = gtk_label_new(ui_text(app, "font_size"));
    gtk_widget_set_halign(lang_label, GTK_ALIGN_START);
    gtk_widget_set_halign(theme_label, GTK_ALIGN_START);
    gtk_widget_set_halign(shell_label, GTK_ALIGN_START);
    gtk_widget_set_halign(font_label, GTK_ALIGN_START);

    state->lang_combo = gtk_combo_box_text_new();
    const struct { const char *id; const char *name; } langs[] = {
        {"en", "English"}, {"ru", "Русский"}, {"ua", "Українська"}, {"ko", "한국어"}, {"cz", "Čeština"},
        {"de", "Deutsch"}, {"es", "Español"}, {"fr", "Français"}, {"zh", "中文"}, {"ja", "日本語"}, {"pt", "Português"}, {"it", "Italiano"}
    };
    for (guint i = 0; i < G_N_ELEMENTS(langs); i++) {
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(state->lang_combo), langs[i].id, langs[i].name);
    }
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(state->lang_combo), app->settings.language);

    state->theme_combo = gtk_combo_box_text_new();
    for (guint i = 0; i < G_N_ELEMENTS(THEME_PRESETS); i++) {
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(state->theme_combo), THEME_PRESETS[i].id, THEME_PRESETS[i].name);
    }
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(state->theme_combo), app->settings.theme);

    state->shell_combo = gtk_combo_box_text_new();
    const struct { const char *id; const char *name; } shells[] = {
        {"zsh", "Zsh (macOS Default)"}, {"bash", "Bash"}, {"fish", "Fish"}, {"sh", "Sh"}, {"vosh", "Vosh"}, {"pwsh", "PowerShell"}, {"cmd", "Windows CMD"}
    };
    for (guint i = 0; i < G_N_ELEMENTS(shells); i++) {
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(state->shell_combo), shells[i].id, shells[i].name);
    }
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(state->shell_combo), app->settings.shell);

    state->font_spin = gtk_spin_button_new_with_range(8, 20, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(state->font_spin), app->settings.font_size);

    gtk_widget_set_hexpand(state->lang_combo, TRUE);
    gtk_widget_set_hexpand(state->theme_combo, TRUE);
    gtk_widget_set_hexpand(state->shell_combo, TRUE);
    gtk_widget_set_hexpand(state->font_spin, TRUE);

    gtk_grid_attach(GTK_GRID(general_grid), lang_label, 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(general_grid), state->lang_combo, 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(general_grid), theme_label, 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(general_grid), state->theme_combo, 1, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(general_grid), shell_label, 0, 2, 1, 1);
    gtk_grid_attach(GTK_GRID(general_grid), state->shell_combo, 1, 2, 1, 1);
    gtk_grid_attach(GTK_GRID(general_grid), font_label, 0, 3, 1, 1);
    gtk_grid_attach(GTK_GRID(general_grid), state->font_spin, 1, 3, 1, 1);
    gtk_box_pack_start(GTK_BOX(general_box), general_grid, FALSE, FALSE, 0);

    GtkWidget *general_hint = gtk_label_new(ui_text(app, "settings_hint"));
    gtk_widget_set_name(general_hint, "settings-hint");
    gtk_widget_set_halign(general_hint, GTK_ALIGN_START);
    gtk_label_set_line_wrap(GTK_LABEL(general_hint), TRUE);
    gtk_box_pack_start(GTK_BOX(general_box), general_hint, FALSE, FALSE, 0);

    // Chat Column
    GtkWidget *chat_frame = gtk_frame_new(NULL);
    gtk_widget_set_hexpand(chat_frame, TRUE);
    gtk_widget_set_vexpand(chat_frame, TRUE);
    gtk_widget_set_name(chat_frame, "settings-frame");
    gtk_frame_set_shadow_type(GTK_FRAME(chat_frame), GTK_SHADOW_NONE);

    GtkWidget *chat_label = gtk_label_new(NULL);
    char *chat_markup = g_markup_printf_escaped("<b>%s</b>", ui_text(app, "chat_backend"));
    gtk_label_set_markup(GTK_LABEL(chat_label), chat_markup);
    g_free(chat_markup);
    gtk_widget_set_halign(chat_label, GTK_ALIGN_START);
    gtk_frame_set_label_widget(GTK_FRAME(chat_frame), chat_label);

    GtkWidget *chat_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_container_set_border_width(GTK_CONTAINER(chat_box), 18);
    gtk_container_add(GTK_CONTAINER(chat_frame), chat_box);

    GtkWidget *chat_hint = gtk_label_new(ui_text(app, "chat_hint"));
    gtk_widget_set_name(chat_hint, "settings-hint");
    gtk_widget_set_halign(chat_hint, GTK_ALIGN_START);
    gtk_label_set_line_wrap(GTK_LABEL(chat_hint), TRUE);
    gtk_box_pack_start(GTK_BOX(chat_box), chat_hint, FALSE, FALSE, 0);

    // Добавляем ScrolledWindow для сетки бэкендов
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_NONE);
    gtk_box_pack_start(GTK_BOX(chat_box), sw, TRUE, TRUE, 0);

    state->backend_grid = gtk_flow_box_new();
    gtk_widget_set_name(state->backend_grid, "backend-flow");
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(state->backend_grid), 2); // Уменьшаем до 2 для лучшего вида в колонке
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(state->backend_grid), GTK_SELECTION_NONE);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(state->backend_grid), 12);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(state->backend_grid), 12);
    gtk_container_add(GTK_CONTAINER(sw), state->backend_grid);

    // Блокируем обновление во время начального заполнения
    state->updating_backend_selection = TRUE;
    for (guint i = 0; i < G_N_ELEMENTS(CHAT_BACKENDS); i++) {
        GtkWidget *card = build_backend_card(state, &CHAT_BACKENDS[i], g_strcmp0(CHAT_BACKENDS[i].id, app->settings.chat_backend) == 0);
        gtk_flow_box_insert(GTK_FLOW_BOX(state->backend_grid), card, -1);
    }
    state->updating_backend_selection = FALSE;

    GtkWidget *flow_hint = gtk_label_new(ui_text(app, "images_hint"));
    gtk_widget_set_name(flow_hint, "settings-hint");
    gtk_widget_set_halign(flow_hint, GTK_ALIGN_START);
    gtk_label_set_line_wrap(GTK_LABEL(flow_hint), TRUE);
    gtk_box_pack_start(GTK_BOX(chat_box), flow_hint, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(columns), general_frame, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(columns), chat_frame, TRUE, TRUE, 0);

    g_signal_connect(dialog, "response", G_CALLBACK(on_settings_dialog_response), app);
    gtk_widget_show_all(dialog);
}

static void set_tab_label_text(GtkLabel *label, const char *text) {
    gtk_label_set_text(label, text ? text : "");
}

static GtkWidget *build_tab_label(Tab *tab) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    GtkWidget *label = gtk_label_new(NULL);
    GtkWidget *button = gtk_button_new_from_icon_name("window-close-symbolic", GTK_ICON_SIZE_MENU);

    tab->label = label;
    tab->close_button = button;

    set_tab_label_text(GTK_LABEL(label), tab->fallback_title);
    gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
    gtk_widget_set_halign(label, GTK_ALIGN_START);
    gtk_widget_set_valign(label, GTK_ALIGN_CENTER);
    
    // Позволяем тексту расширяться, чтобы прижать крестик вправо
    gtk_widget_set_hexpand(label, TRUE);

    gtk_widget_set_name(button, "tab-close-button");
    gtk_button_set_relief(GTK_BUTTON(button), GTK_RELIEF_NONE);
    gtk_widget_set_focus_on_click(button, FALSE);
    gtk_widget_set_tooltip_text(button, "Закрыть вкладку");
    gtk_widget_set_size_request(button, 20, 20);

    gtk_box_pack_start(GTK_BOX(box), label, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(box), button, FALSE, FALSE, 0);
    
    gtk_widget_show_all(box);

    return box;
}

static void update_tab_title(Tab *tab, const char *title) {
    const char *text = (title && *title) ? title : tab->fallback_title;
    set_tab_label_text(GTK_LABEL(tab->label), text);
    gtk_widget_set_tooltip_text(tab->label, text);
    update_window_title(tab->app);
}

G_GNUC_BEGIN_IGNORE_DEPRECATIONS
static void on_window_title_changed(VteTerminal *terminal, gpointer user_data) {
    Tab *tab = user_data;
    const char *title = vte_terminal_get_window_title(terminal);
    update_tab_title(tab, title);
}
G_GNUC_END_IGNORE_DEPRECATIONS

static void on_tab_destroy(GtkWidget *widget, gpointer user_data) {
    (void)widget;
    Tab *tab = user_data;
    g_free(tab->fallback_title);
    g_free(tab->paste_on_start);
    g_free(tab->exec_path);
    g_free(tab);
}

static App *g_app = NULL;
#define TERMINAL_BRIDGE_PORT 8766

typedef struct {
    char *command;
} TerminalCommandRequest;

static gboolean dispatch_terminal_command_idle(gpointer user_data) {
    TerminalCommandRequest *req = user_data;
    if (g_app && req->command && *req->command) {
        create_new_tab_ext(g_app, NULL, req->command, "SYSTEM");
    }
    g_free(req->command);
    g_free(req);
    return G_SOURCE_REMOVE;
}

static gpointer terminal_bridge_server_thread(gpointer data) {
    (void)data;

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) {
        return NULL;
    }

    int yes = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(TERMINAL_BRIDGE_PORT);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    if (bind(server_fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(server_fd, 8) != 0) {
        close(server_fd);
        return NULL;
    }

    while (1) {
        int client_fd = accept(server_fd, NULL, NULL);
        if (client_fd < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }

        GString *buffer = g_string_new(NULL);
        char chunk[4096];
        ssize_t n = 0;
        while ((n = recv(client_fd, chunk, sizeof(chunk), 0)) > 0) {
            g_string_append_len(buffer, chunk, (gssize)n);
        }
        close(client_fd);

        if (buffer->len > 0) {
            g_strstrip(buffer->str);
            if (buffer->str[0] != '\0') {
                TerminalCommandRequest *req = g_new0(TerminalCommandRequest, 1);
                req->command = g_strdup(buffer->str);
                g_idle_add(dispatch_terminal_command_idle, req);
            }
        }

        g_string_free(buffer, TRUE);
    }

    close(server_fd);
    return NULL;
}

static void start_terminal_bridge_server(void) {
    static gboolean started = FALSE;
    if (started) return;
    started = TRUE;
    g_thread_new("terminal-bridge", terminal_bridge_server_thread, NULL);
}

static void open_chat_with_selection(App *app) {
    GtkNotebook *nb = GTK_NOTEBOOK(app->notebook);
    gint current = gtk_notebook_get_current_page(nb);
    if (current < 0) return;

    GtkWidget *page = gtk_notebook_get_nth_page(nb, current);
    VteTerminal *term = VTE_TERMINAL(g_object_get_data(G_OBJECT(page), "terminal"));
    if (!term) return;

    char *selection = vte_terminal_get_text_selected(term, VTE_FORMAT_TEXT);
    if (selection) {
        g_strstrip(selection);
    }

    const ChatBackendPreset *backend = find_chat_backend_preset(app->settings.chat_backend);
    create_new_tab_ext(app, backend->command, (selection && *selection) ? selection : NULL, backend->label);
    g_free(selection);
}

static gboolean terminal_key_press(GtkWidget *widget, GdkEventKey *event, gpointer user_data) {
    Tab *tab = user_data;
    App *app = tab->app;
    guint key = gdk_keyval_to_lower(event->keyval);
    guint mods = event->state & gtk_accelerator_get_default_mod_mask();

    if (mods & GDK_CONTROL_MASK) {
        if (key == GDK_KEY_c || key == 0x6d3) {
            vte_terminal_copy_clipboard_format(VTE_TERMINAL(widget), VTE_FORMAT_TEXT);
            return TRUE;
        }
        if (key == GDK_KEY_v || key == 0x6cd) {
            vte_terminal_paste_clipboard(VTE_TERMINAL(widget));
            return TRUE;
        }
        if (key == GDK_KEY_q || key == 0x6ca) {
            vte_terminal_feed_child(VTE_TERMINAL(widget), "", 1);
            return TRUE;
        }
        if ((key == GDK_KEY_t || key == 0x6c5) && (event->state & GDK_SHIFT_MASK)) {
            create_new_tab(app);
            return TRUE;
        }
        if (key == GDK_KEY_l || key == 0x6c4 || key == GDK_KEY_L) {
            open_chat_with_selection(app);
            return TRUE;
        }
        if (key == GDK_KEY_w || key == 0x6c3) {
            gtk_widget_destroy(tab->page);
            return TRUE;
        }
        if (key == GDK_KEY_comma) {
            open_settings_dialog(app);
            return TRUE;
        }
        if (key == GDK_KEY_Tab && (event->state & GDK_SHIFT_MASK)) {
            gtk_notebook_prev_page(GTK_NOTEBOOK(app->notebook));
            return TRUE;
        }
        if (key == GDK_KEY_Tab || key == GDK_KEY_Page_Down) {
            gtk_notebook_next_page(GTK_NOTEBOOK(app->notebook));
            return TRUE;
        }
        if (key == GDK_KEY_Page_Up) {
            gtk_notebook_prev_page(GTK_NOTEBOOK(app->notebook));
            return TRUE;
        }
    }

    return FALSE;
}

typedef struct {
    VteTerminal *term;
    char *cmd;
} FeedData;

static gboolean delayed_feed(gpointer data) {
    FeedData *fd = data;
    if (VTE_IS_TERMINAL(fd->term)) {
        vte_terminal_feed_child(fd->term, fd->cmd, -1);
    }
    g_free(fd->cmd);
    g_free(fd);
    return G_SOURCE_REMOVE;
}

static void spawn_shell_cb(VteTerminal *terminal, GPid pid, GError *error, gpointer user_data) {
    Tab *tab = user_data;
    if (error) {
        g_warning("Не удалось запустить процесс: %s", error->message);
        update_tab_title(tab, "spawn error");
        return;
    }

    tab->child_pid = pid;
    vte_terminal_watch_child(terminal, pid);

    if (tab->paste_on_start) {
        FeedData *fd = g_new(FeedData, 1);
        fd->term = terminal;
        fd->cmd = g_strdup(tab->paste_on_start);
        // Даем TUI чуть времени на отрисовку интерфейса
        g_timeout_add(500, delayed_feed, fd);
    }
}

static void update_window_title(App *app) {
    GtkWidget *page = gtk_notebook_get_nth_page(GTK_NOTEBOOK(app->notebook), gtk_notebook_get_current_page(GTK_NOTEBOOK(app->notebook)));
    if (!page) {
        gtk_window_set_title(GTK_WINDOW(app->window), "STWAI 1.1.0");
        return;
    }

    GtkWidget *terminal = g_object_get_data(G_OBJECT(page), "terminal");
    Tab *tab = terminal ? g_object_get_data(G_OBJECT(terminal), "tab") : NULL;
    const char *tab_title = tab ? gtk_label_get_text(GTK_LABEL(tab->label)) : "Terminal";
    char *title = g_strdup_printf("%s — STWAI 1.1.0", tab_title);
    gtk_window_set_title(GTK_WINDOW(app->window), title);
    g_free(title);
}

static void on_switch_page(GtkNotebook *notebook, GtkWidget *page, guint page_num, gpointer user_data) {
    (void)notebook;
    (void)page;
    (void)page_num;
    App *app = user_data;
    update_window_title(app);
}

static gboolean ensure_tab_exists_idle(gpointer user_data) {
    App *app = user_data;
    if (gtk_notebook_get_n_pages(GTK_NOTEBOOK(app->notebook)) == 0) {
        create_new_tab(app);
    }
    return G_SOURCE_REMOVE;
}

static void close_current_tab(Tab *tab) {
    App *app = tab->app;
    GtkWidget *page = tab->page;
    GtkNotebook *notebook = GTK_NOTEBOOK(app->notebook);
    int pages = gtk_notebook_get_n_pages(notebook);
    gtk_widget_destroy(page);
    if (pages <= 1) {
        g_idle_add(ensure_tab_exists_idle, app);
    }
}

static void on_close_tab_clicked(GtkButton *button, gpointer user_data) {
    (void)button;
    Tab *tab = user_data;
    close_current_tab(tab);
}

static void setup_terminal(Tab *tab) {
    VteTerminal *term = VTE_TERMINAL(tab->terminal);
    char **argv = NULL;
    char **envv = g_get_environ();
    
    // Пытаемся использовать выбранный шелл из настроек
    char *shell = g_find_program_in_path(tab->app->settings.shell);
    if (!shell) shell = g_find_program_in_path("zsh");
    if (!shell) shell = g_find_program_in_path("sh");
    if (!shell) shell = g_strdup("/bin/sh");

    if (tab->exec_path) {
        // Используем -i (interactive) и -l (login) вместе с -c, 
        // чтобы гарантированно загрузить .zshrc и окружение.
        char *cmd = g_strdup_printf("exec %s", tab->exec_path);
        char *a[] = { shell, "-i", "-l", "-c", cmd, NULL };
        argv = g_strdupv(a);
        g_free(cmd);
    } else {
        char *a[] = { shell, "--login", NULL };
        argv = g_strdupv(a);
    }

    const char *cwd = g_get_home_dir();

    apply_terminal_profile(tab->app, term);

    vte_terminal_spawn_async(term,
                             VTE_PTY_DEFAULT,
                             cwd,
                             argv,
                             envv,
                             G_SPAWN_DEFAULT,
                             NULL,
                             NULL,
                             NULL,
                             -1,
                             NULL,
                             spawn_shell_cb,
                             tab);

    g_free(shell);
    g_strfreev(argv);
    g_strfreev(envv);
}

static void create_new_tab_ext(App *app, const char *exec_path, const char *paste_data, const char *title) {
    Tab *tab = g_new0(Tab, 1);
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *scroller = gtk_scrolled_window_new(NULL, NULL);
    GtkWidget *terminal = vte_terminal_new();
    GtkWidget *tab_box;
    int page_num;

    tab->app = app;
    tab->page = page;
    tab->terminal = terminal;
    tab->fallback_title = title ? g_strdup(title) : g_strdup_printf("zsh • %u", ++app->tab_counter);
    tab->paste_on_start = g_strdup(paste_data);
    tab->exec_path = g_strdup(exec_path);

    gtk_widget_set_name(page, "terminal-page");
    gtk_widget_set_margin_start(page, 12);
    gtk_widget_set_margin_end(page, 12);
    gtk_widget_set_margin_top(page, 12);
    gtk_widget_set_margin_bottom(page, 12);

    gtk_widget_set_hexpand(scroller, TRUE);
    gtk_widget_set_vexpand(scroller, TRUE);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroller), GTK_SHADOW_NONE);

    gtk_widget_set_hexpand(terminal, TRUE);
    gtk_widget_set_vexpand(terminal, TRUE);
    gtk_widget_set_can_focus(terminal, TRUE);

    gtk_container_add(GTK_CONTAINER(scroller), terminal);
    gtk_box_pack_start(GTK_BOX(page), scroller, TRUE, TRUE, 0);

    tab_box = build_tab_label(tab);

    page_num = gtk_notebook_append_page(GTK_NOTEBOOK(app->notebook), page, tab_box);
    gtk_notebook_set_tab_reorderable(GTK_NOTEBOOK(app->notebook), page, TRUE);
    gtk_notebook_set_tab_detachable(GTK_NOTEBOOK(app->notebook), page, FALSE);
    gtk_notebook_set_current_page(GTK_NOTEBOOK(app->notebook), page_num);

    g_object_set_data(G_OBJECT(page), "terminal", terminal);
    g_object_set_data(G_OBJECT(terminal), "tab", tab);
    g_object_set_data(G_OBJECT(tab_box), "tab", tab);
    g_object_set_data(G_OBJECT(tab->label), "tab", tab);
    g_object_set_data(G_OBJECT(tab->close_button), "tab", tab);

    g_signal_connect(terminal, "key-press-event", G_CALLBACK(terminal_key_press), tab);
    g_signal_connect(terminal, "window-title-changed", G_CALLBACK(on_window_title_changed), tab);
    g_signal_connect(terminal, "destroy", G_CALLBACK(on_tab_destroy), tab);
    g_signal_connect(tab->close_button, "clicked", G_CALLBACK(on_close_tab_clicked), tab);

    setup_terminal(tab);

    gtk_widget_show_all(page);
    gtk_widget_grab_focus(terminal);
    update_tab_title(tab, tab->fallback_title);
    update_window_title(app);
}

static void activate(GtkApplication *application, gpointer user_data) {
    (void)user_data;
    App *app = g_new0(App, 1);
    GtkWidget *window = gtk_application_window_new(application);
    GtkWidget *header = gtk_header_bar_new();
    GtkWidget *notebook = gtk_notebook_new();
    GtkWidget *new_tab_button = gtk_button_new_from_icon_name("tab-new-symbolic", GTK_ICON_SIZE_BUTTON);
    GtkWidget *chat_button = gtk_button_new_with_label("Chat");
    GtkWidget *settings_button = gtk_button_new_with_label("Settings");

    app->application = application;
    app->window = window;
    app->header = header;
    app->notebook = notebook;
    app->new_tab_button = new_tab_button;
    app->chat_button = chat_button;
    app->settings_button = settings_button;

    g_app = app;
    start_terminal_bridge_server();
    load_terminal_settings(app);

    gtk_window_set_default_size(GTK_WINDOW(window), 1280, 760);
    gtk_window_set_title(GTK_WINDOW(window), "STWAI 1.1.0");
    gtk_window_set_icon_name(GTK_WINDOW(window), "utilities-terminal");

    gtk_header_bar_set_show_close_button(GTK_HEADER_BAR(header), TRUE);
    gtk_header_bar_set_title(GTK_HEADER_BAR(header), "STWAI 1.1.0");
    gtk_header_bar_set_subtitle(GTK_HEADER_BAR(header), "Smart Terminal • v1.1.0");
    gtk_widget_set_margin_start(header, 0);
    gtk_widget_set_margin_end(header, 0);

    gtk_button_set_relief(GTK_BUTTON(chat_button), GTK_RELIEF_NONE);
    gtk_widget_set_tooltip_text(chat_button, "Open chat backend with selected text (Ctrl+L)");
    g_signal_connect_swapped(chat_button, "clicked", G_CALLBACK(open_chat_with_selection), app);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header), chat_button);

    gtk_button_set_relief(GTK_BUTTON(settings_button), GTK_RELIEF_NONE);
    gtk_widget_set_tooltip_text(settings_button, "Settings");
    g_signal_connect_swapped(settings_button, "clicked", G_CALLBACK(open_settings_dialog), app);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header), settings_button);

    gtk_button_set_relief(GTK_BUTTON(new_tab_button), GTK_RELIEF_NONE);
    gtk_widget_set_tooltip_text(new_tab_button, "New tab (Ctrl+Shift+T)");
    g_signal_connect_swapped(new_tab_button, "clicked", G_CALLBACK(create_new_tab), app);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), new_tab_button);

    gtk_notebook_set_scrollable(GTK_NOTEBOOK(notebook), TRUE);
    gtk_notebook_set_show_border(GTK_NOTEBOOK(notebook), FALSE);
    gtk_notebook_set_show_tabs(GTK_NOTEBOOK(notebook), TRUE);
    gtk_notebook_set_tab_pos(GTK_NOTEBOOK(notebook), GTK_POS_TOP);
    g_signal_connect(notebook, "switch-page", G_CALLBACK(on_switch_page), app);

    gtk_container_add(GTK_CONTAINER(window), notebook);
    gtk_window_set_titlebar(GTK_WINDOW(window), header);

    g_object_set_data_full(G_OBJECT(application), "app-state", app, g_free);
    apply_all_settings(app);

    gtk_widget_show_all(window);
    create_new_tab(app);
    update_window_title(app);
}

int main(int argc, char **argv) {
    GtkApplication *app;
    int status;

    app = gtk_application_new("com.stwain.terminal", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);

    status = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    return status;
}
