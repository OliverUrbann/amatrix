/* desktop.c - what the GTK client needs from the desktop: notifications
 * (org.freedesktop.Notifications, what Herald is on the Amiga), opening
 * links and files, the clipboard, icons.
 */
#include "app.h"
#include <glib/gstdio.h>
#include <gio/gio.h>
#include <gtk/gtkx.h>
#include <sys/stat.h>
#include <unistd.h>

const unsigned int *amx_art(const char *name);
extern const int amx_icon_w, amx_icon_h, amx_icon_new_w, amx_icon_new_h;
extern const unsigned int amx_icon[], amx_icon_new[];

/* ---------------------------------------------------------------- notifications */

#define N_NAME "org.freedesktop.Notifications"
#define N_PATH "/org/freedesktop/Notifications"

static GDBusConnection *bus;
static int service, markup, actions;     /* a service runs; what it can do */
static GHashTable *shown;                /* room -> notification ID */
static double backlog_ts;                /* the newest message of the first sync */

static void got_caps(GObject *o, GAsyncResult *res, gpointer d)
{
    GVariant *r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(o), res, NULL);
    char **c;
    (void)d;
    service = r != NULL;
    if (!r) return;
    g_variant_get(r, "(^as)", &c);
    markup = g_strv_contains((const char *const *)c, "body-markup");
    actions = g_strv_contains((const char *const *)c, "actions");
    g_strfreev(c);
    g_variant_unref(r);
}

static void ask_caps(void)
{
    g_dbus_connection_call(bus, N_NAME, N_PATH, N_NAME, "GetCapabilities", NULL, G_VARIANT_TYPE("(as)"),
                           G_DBUS_CALL_FLAGS_NONE, 5000, NULL, got_caps, NULL);
}

static const char *room_of(guint32 id)
{
    GHashTableIter it;
    gpointer k, v;
    g_hash_table_iter_init(&it, shown);
    while (g_hash_table_iter_next(&it, &k, &v)) if (GPOINTER_TO_UINT(v) == id) return k;
    return NULL;
}

static void n_signal(GDBusConnection *c, const char *sender, const char *path, const char *iface, const char *sig,
                     GVariant *p, gpointer d)
{
    guint32 id;
    const char *room;
    (void)c; (void)sender; (void)path; (void)iface; (void)d;
    if (g_variant_n_children(p) < 1) return;
    g_variant_get_child(p, 0, "u", &id);
    if (!(room = room_of(id))) return;
    if (!strcmp(sig, "ActionInvoked")) {              /* a tap on it: the chat */
        char *r = g_strdup(room);
        open_chat(r);
        g_free(r);
    } else if (!strcmp(sig, "NotificationClosed")) g_hash_table_remove(shown, room);
}

void notify_close(const char *room);

static void got_id(GObject *o, GAsyncResult *res, gpointer room)
{
    GVariant *r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(o), res, NULL);
    guint32 id;
    if (r) {
        g_variant_get(r, "(u)", &id);
        const ChatWin *w = chat_by_room(room);
        g_hash_table_insert(shown, room, GUINT_TO_POINTER(id));
        service = 1;
        if (w && gtk_window_is_active(GTK_WINDOW(w->win))) notify_close(room);   /* opened meanwhile */
        g_variant_unref(r);
    } else g_free(room);
}

int notify_here(void) { return bus && service; }

/* a new message from someone else: a notification, unless the room's window
 * is in front, the room is muted or the user does not want them */
void notify_event(const AmxEvent *e)
{
    Room *r;
    ChatWin *w;
    char *name, *body, *t, *lp = NULL;
    int mention;
    GVariantBuilder h, a;
    if (e->type != AMX_EV_MESSAGE || e->own || e->history || !e->room_id || e->redacted) return;
    if (!first_sync_done) {                           /* the backlog: not one notification for each */
        if (e->timestamp > backlog_ts) backlog_ts = e->timestamp;
        return;
    }
    if (e->timestamp > 0 && e->timestamp <= backlog_ts) return;
    if (!(r = room_by_id(e->room_id)) || is_muted(r->id)) return;
    w = chat_by_room(e->room_id);
    if (w && gtk_window_is_active(GTK_WINDOW(w->win))) return;
    if (my_user) lp = g_strndup(my_user + 1, strcspn(my_user + 1, ":"));
    mention = e->mention || (e->body && my_user && (strstr(e->body, my_user) || (lp && *lp && strstr(e->body, lp))));
    g_free(lp);
    if (r->notify == AMX_NOTIFY_MENTIONS && !mention) return;     /* the server's setting for the room */
    if (!opt_notify_all && !r->direct && !mention && r->notify != AMX_NOTIFY_ALL) return;
    if (!opt_notify || !bus) return;
    name = clean(e->sender_name ? e->sender_name : e->sender);
    body = clean(e->body);
    if (!r->direct) { t = g_strconcat(name, ": ", body, NULL); g_free(body); body = t; }
    if (g_utf8_strlen(body, -1) > 300) { t = g_utf8_substring(body, 0, 297); g_free(body); body = g_strconcat(t, "...", NULL); g_free(t); }
    if (markup) { t = g_markup_escape_text(body, -1); g_free(body); body = t; }
    g_variant_builder_init(&a, G_VARIANT_TYPE("as"));
    if (actions) { g_variant_builder_add(&a, "s", "default"); g_variant_builder_add(&a, "s", lx(LX_OPEN)); }
    g_variant_builder_init(&h, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&h, "{sv}", "urgency", g_variant_new_byte(1));
    g_variant_builder_add(&h, "{sv}", "category", g_variant_new_string("im.received"));
    g_variant_builder_add(&h, "{sv}", "desktop-entry", g_variant_new_string("amatrix"));
    /* one per room: a new message replaces the text of the last one */
    g_dbus_connection_call(bus, N_NAME, N_PATH, N_NAME, "Notify",
                           g_variant_new("(susssasa{sv}i)", "Amatrix", GPOINTER_TO_UINT(g_hash_table_lookup(shown, r->id)),
                                         "amatrix", r->name, body, &a, &h, -1),
                           G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 5000, NULL, got_id, g_strdup(r->id));
    g_free(name); g_free(body);
}

/* read: away with the room's notification */
void notify_close(const char *room)
{
    guint32 id = bus && room ? GPOINTER_TO_UINT(g_hash_table_lookup(shown, room)) : 0;
    if (!id) return;
    g_dbus_connection_call(bus, N_NAME, N_PATH, N_NAME, "CloseNotification", g_variant_new("(u)", id), NULL,
                           G_DBUS_CALL_FLAGS_NONE, 5000, NULL, NULL, NULL);
    g_hash_table_remove(shown, room);
}

static void got_bus(GObject *o, GAsyncResult *res, gpointer d)
{
    (void)o; (void)d;
    if (!(bus = g_bus_get_finish(res, NULL))) return;
    g_dbus_connection_set_exit_on_close(bus, FALSE);
    g_dbus_connection_signal_subscribe(bus, N_NAME, N_NAME, NULL, N_PATH, NULL, G_DBUS_SIGNAL_FLAGS_NONE, n_signal, NULL, NULL);
    ask_caps();
}

/* ---------------------------------------------------------------- links, files */

/* with the program the desktop has for it */
static int launch(const char *uri, GtkWidget *parent)
{
    GError *e = NULL;
    int ok;
    GdkAppLaunchContext *c = gdk_display_get_app_launch_context(gtk_widget_get_display(parent));
    ok = g_app_info_launch_default_for_uri(uri, G_APP_LAUNCH_CONTEXT(c), &e);
    if (!ok) {                                        /* the desktop's own opener may know better */
        char *x = g_find_program_in_path("xdg-open"), *argv[3] = { x, (char *)uri, NULL };
        ok = x && g_spawn_async(NULL, argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL);
        g_free(x);
    }
    g_clear_error(&e);
    g_object_unref(c);
    return ok;
}

int open_link(const char *url, GtkWidget *parent, int quiet)
{
    int ok = (g_str_has_prefix(url, "http://") || g_str_has_prefix(url, "https://")) && launch(url, parent);
    if (!ok && !quiet) {
        char *t = fmt(lx(LX_LINK_FAILED), url);
        notice(parent, "Amatrix", t);
        g_free(t);
    }
    return ok;
}

int open_path(const char *path, GtkWidget *parent)
{
    char *u = g_filename_to_uri(path, NULL, NULL), *t;
    int ok = u && launch(u, parent);
    g_free(u);
    if (!ok) {
        t = fmt(lx(LX_FILE_FAILED), path);
        notice(parent, "Amatrix", t);
        g_free(t);
    }
    return ok;
}

/* attachments opened from encrypted chats: only for us, in memory where
 * there is a runtime directory, emptied at the next start (T: on the Amiga) */
char *open_dir(void)
{
    const char *rt = g_getenv("XDG_RUNTIME_DIR");
    char *d;
    struct stat st;
    if (rt && *rt && g_file_test(rt, G_FILE_TEST_IS_DIR)) d = g_build_filename(rt, "amatrix", NULL);
    else d = g_build_filename(g_get_user_cache_dir(), "amatrix", NULL);
    g_mkdir_with_parents(d, 0700);
    if (g_lstat(d, &st) == 0 && S_ISDIR(st.st_mode) && st.st_uid == getuid()) chmod(d, 0700);
    return d;
}

static void empty_open_dir(void)
{
    char *d = open_dir();
    GDir *g = g_dir_open(d, 0, NULL);
    const char *n;
    while (g && (n = g_dir_read_name(g)) != NULL) { char *p = g_build_filename(d, n, NULL); g_unlink(p); g_free(p); }
    if (g) g_dir_close(g);
    g_free(d);
}

void clip_write(const char *text)
{
    gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), text, -1);
    gtk_clipboard_store(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
}

/* where fonts and colours are chosen (the MUI settings on the Amiga) */
int look_program(char **path)
{
    static const char *const p[] = { "xfce4-appearance-settings", "lxappearance", "mate-appearance-properties", "nwg-look", NULL };
    int i;
    for (i = 0; p[i]; i++) {
        char *x = g_find_program_in_path(p[i]);
        if (!x) continue;
        if (path) *path = x; else g_free(x);
        return 1;
    }
    return 0;
}

/* ---------------------------------------------------------------- pictures */

static void put_px(guchar *d, unsigned long c)
{
    d[0] = (guchar)(c >> 16); d[1] = (guchar)(c >> 8); d[2] = (guchar)c; d[3] = (guchar)(c >> 24);
}

GdkPixbuf *argb_pixbuf(const unsigned long *px, int w, int h)
{
    GdkPixbuf *p = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, w, h);
    int x, y, rs = gdk_pixbuf_get_rowstride(p);
    guchar *d = gdk_pixbuf_get_pixels(p);
    for (y = 0; y < h; y++) for (x = 0; x < w; x++) put_px(d + y * rs + x * 4, px[y * w + x]);
    return p;
}

/* small pixel pictures, enlarged to whole multiples (they stay crisp) */
static GdkPixbuf *art_pixbuf(const unsigned int *px, int w, int h, int k)
{
    GdkPixbuf *p = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, w * k, h * k);
    int x, y, rs = gdk_pixbuf_get_rowstride(p);
    guchar *d = gdk_pixbuf_get_pixels(p);
    for (y = 0; y < h * k; y++) for (x = 0; x < w * k; x++) put_px(d + y * rs + x * 4, px[y / k * w + x / k]);
    return p;
}

GdkPixbuf *app_icon(int size, int unread)
{
    GdkPixbuf *a = unread ? art_pixbuf(amx_icon_new, amx_icon_new_w, amx_icon_new_h, 1) : art_pixbuf(amx_icon, amx_icon_w, amx_icon_h, 1), *b;
    if (size >= 48) return a;
    b = gdk_pixbuf_scale_simple(a, size, size, GDK_INTERP_BILINEAR);
    g_object_unref(a);
    return b;
}

GdkPixbuf *tool_icon(const char *name) { return art_pixbuf(amx_art(name), 16, 16, 2); }

/* a tool bar button: the theme's icon if it has one, else the Amiga client's */
GtkWidget *icon_button(const char *amiga, const char *const *theme, const char *tip)
{
    GtkWidget *b = gtk_button_new(), *img = NULL;
    GtkIconTheme *t = gtk_icon_theme_get_default();
    for (; !img && *theme; theme++) if (gtk_icon_theme_has_icon(t, *theme)) img = gtk_image_new_from_icon_name(*theme, GTK_ICON_SIZE_LARGE_TOOLBAR);
    if (!img) { GdkPixbuf *p = tool_icon(amiga); img = gtk_image_new_from_pixbuf(p); g_object_unref(p); }
    gtk_button_set_image(GTK_BUTTON(b), img);
    gtk_button_set_always_show_image(GTK_BUTTON(b), TRUE);
    gtk_widget_set_tooltip_text(b, tip);
    gtk_widget_set_can_focus(b, FALSE);               /* the input keeps the focus */
    gtk_style_context_add_class(gtk_widget_get_style_context(b), "amx-tool");
    return b;
}

/* rooms without a picture: a coloured square with the first letter */
GdkPixbuf *placeholder(const char *id, const char *name, int size)
{
    static const double col[8][3] = { { .23, .40, .64 }, { .67, .56, .49 }, { .35, .67, .35 }, { .84, .59, .12 },
                                      { .59, .37, .62 }, { .20, .58, .58 }, { .76, .33, .29 }, { .45, .45, .50 } };
    unsigned long h = 5381;
    const char *p;
    char letter[8] = "?";
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t *c = cairo_create(s);
    PangoLayout *l = pango_cairo_create_layout(c);
    PangoFontDescription *f = pango_font_description_from_string("Sans Bold");
    GdkPixbuf *r;
    int w, ht;
    for (p = id; *p; p++) h = h * 33 + (unsigned char)*p;
    for (p = name; *p && !g_unichar_isalnum(g_utf8_get_char(p)); p = g_utf8_next_char(p)) ;
    if (*p) letter[g_unichar_to_utf8(g_unichar_toupper(g_utf8_get_char(p)), letter)] = 0;
    cairo_set_source_rgb(c, col[h % 8][0], col[h % 8][1], col[h % 8][2]);
    cairo_paint(c);
    pango_font_description_set_absolute_size(f, size * 0.55 * PANGO_SCALE);
    pango_layout_set_font_description(l, f);
    pango_layout_set_text(l, letter, -1);
    pango_layout_get_pixel_size(l, &w, &ht);
    cairo_set_source_rgb(c, 1, 1, 1);
    cairo_move_to(c, (size - w) / 2.0, (size - ht) / 2.0);
    pango_cairo_show_layout(c, l);
    cairo_surface_flush(s);
    r = gdk_pixbuf_get_from_surface(s, 0, 0, size, size);
    pango_font_description_free(f);
    g_object_unref(l);
    cairo_destroy(c);
    cairo_surface_destroy(s);
    return r;
}

/* ---------------------------------------------------------------- iconified: the icon in the panel
 * What the AppIcon is on the Amiga: all windows go, an icon stays, with a
 * badge for unread messages.  It is a tray icon (GtkStatusIcon: deprecated in
 * GTK 3, but the one kind every panel shows); without a tray the windows are
 * minimized instead. */

G_GNUC_BEGIN_IGNORE_DEPRECATIONS
static GtkStatusIcon *tray;
static int iconified, tray_new;
static GSList *hidden;                                /* the windows to bring back */

static int tray_here(void) { return tray && gtk_status_icon_is_embedded(tray); }

static void forget_window(gpointer d, GObject *w) { (void)d; hidden = g_slist_remove(hidden, w); }

static void hide_windows(void)
{
    GList *tl = gtk_window_list_toplevels(), *l;
    for (l = tl; l; l = l->next) {
        int x, y;
        if (gtk_window_get_window_type(l->data) != GTK_WINDOW_TOPLEVEL || GTK_IS_PLUG(l->data) /* the icon itself */ || !gtk_widget_get_visible(l->data)) continue;
        gtk_window_get_position(l->data, &x, &y);
        g_object_set_data(l->data, "x", GINT_TO_POINTER(x));
        g_object_set_data(l->data, "y", GINT_TO_POINTER(y));
        hidden = g_slist_prepend(hidden, l->data);
        g_object_weak_ref(l->data, forget_window, NULL);
        gtk_widget_hide(l->data);
    }
    g_list_free(tl);
}

static void bring_back(int minimized)
{
    while (hidden) {
        GtkWidget *w = hidden->data;
        hidden = g_slist_delete_link(hidden, hidden);
        g_object_weak_unref(G_OBJECT(w), forget_window, NULL);
        gtk_window_move(GTK_WINDOW(w), GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "x")), GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "y")));
        if (minimized) gtk_window_iconify(GTK_WINDOW(w)); else gtk_window_deiconify(GTK_WINDOW(w));
        gtk_widget_show(w);
    }
}

void iconify(void)
{
    ChatWin *c;
    if (hidden || gtk_grab_get_current()) return;  /* (a requester waits for an answer) */
    iconified = 1;
    if (tray_here()) { hide_windows(); return; }
    for (c = chats; c; c = c->next) gtk_window_iconify(GTK_WINDOW(c->win));
    gtk_window_iconify(GTK_WINDOW(win_main));
}

void uniconify(void)
{
    ChatWin *c;
    if (iconified && !hidden) for (c = chats; c; c = c->next) gtk_window_deiconify(GTK_WINDOW(c->win));
    iconified = 0;
    bring_back(0);
    gtk_window_deiconify(GTK_WINDOW(win_main));
}

/* the panel came (after our start) or went: never without windows and icon */
static void tray_embedded(GObject *o, GParamSpec *p, gpointer d)
{
    (void)o; (void)p; (void)d;
    if (!iconified) return;
    if (tray_here() && !hidden) {
        GdkWindow *g = gtk_widget_get_window(win_main);
        if (g && gdk_window_get_state(g) & GDK_WINDOW_STATE_ICONIFIED) hide_windows();
        else iconified = 0;                           /* brought back from the task bar meanwhile */
    }
    else if (!tray_here() && hidden) bring_back(1);
}

static gboolean tray_size(GtkStatusIcon *t, int size, gpointer d)
{
    GdkPixbuf *p = app_icon(CLAMP(size, 16, 48), tray_new);
    (void)d;
    gtk_status_icon_set_from_pixbuf(t, p);
    g_object_unref(p);
    return TRUE;
}

/* all windows; in front the list, or an open chat with something new */
static void tray_show(void)
{
    ChatWin *c, *news = NULL;
    for (c = chats; c; c = c->next) {
        const Room *r = room_by_id(c->room_id);
        if (r && r->unread && !c->thread_root) news = c;
    }
    uniconify();
    gtk_window_present(GTK_WINDOW(win_main));
    if (news) gtk_window_present(GTK_WINDOW(news->win));
}

static void tray_clicked(GtkStatusIcon *t, gpointer d)
{
    GList *tl = gtk_window_list_toplevels(), *l;
    int active = 0;
    (void)t; (void)d;
    for (l = tl; l; l = l->next) if (gtk_window_is_active(l->data)) active = 1;
    g_list_free(tl);
    if (active && !iconified) iconify();
    else tray_show();
}

static void tray_menu(GtkStatusIcon *t, guint button, guint time, gpointer d)
{
    GtkWidget *m = gtk_menu_new(), *i;
    char *s;
    (void)d;
    i = gtk_menu_item_new_with_label(iconified ? lx(LX_OPEN) : tr(MSG_ICONIFY));
    g_signal_connect(i, "activate", iconified ? G_CALLBACK(tray_show) : G_CALLBACK(iconify), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
    s = plain(tr(MSG_QUIT), 0);
    i = gtk_menu_item_new_with_label(s);
    g_free(s);
    g_signal_connect(i, "activate", G_CALLBACK(gtk_main_quit), NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), i);
    gtk_widget_show_all(m);
    g_signal_connect(m, "selection-done", G_CALLBACK(gtk_widget_destroy), NULL);
    gtk_menu_popup(GTK_MENU(m), NULL, NULL, gtk_status_icon_position_menu, t, button, time);
}

void tray_unread(int n)
{
    char *t = n ? g_strdup_printf("Amatrix (%d)", n) : g_strdup("Amatrix");
    if (!tray) { g_free(t); return; }
    gtk_status_icon_set_tooltip_text(tray, t);
    g_free(t);
    if (tray_new == (n > 0)) return;
    tray_new = n > 0;
    tray_size(tray, gtk_status_icon_get_size(tray), NULL);
}

static void tray_init(void)
{
    tray = gtk_status_icon_new();
    gtk_status_icon_set_title(tray, "Amatrix");
    gtk_status_icon_set_name(tray, "amatrix");
    gtk_status_icon_set_tooltip_text(tray, "Amatrix");
    tray_size(tray, 24, NULL);
    g_signal_connect(tray, "size-changed", G_CALLBACK(tray_size), NULL);
    g_signal_connect(tray, "activate", G_CALLBACK(tray_clicked), NULL);
    g_signal_connect(tray, "popup-menu", G_CALLBACK(tray_menu), NULL);
    g_signal_connect(tray, "notify::embedded", G_CALLBACK(tray_embedded), NULL);
}

/* for the test: in the tray? iconified? unread badge? where */
void tray_state(GString *o)
{
    GdkRectangle r = { 0, 0, 0, 0 };
    if (tray_here()) gtk_status_icon_get_geometry(tray, NULL, &r, NULL);
    g_string_append_printf(o, "%d %d %d %d %d", tray_here(), iconified, tray_new, r.x + r.width / 2, r.y + r.height / 2);
}
G_GNUC_END_IGNORE_DEPRECATIONS

void desktop_init(void)
{
    GList *icons = NULL;
    shown = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    icons = g_list_prepend(icons, app_icon(48, 0));
    icons = g_list_prepend(icons, app_icon(16, 0));
    gtk_window_set_default_icon_list(icons);
    g_list_free_full(icons, g_object_unref);
    empty_open_dir();
    tray_init();
    g_bus_get(G_BUS_TYPE_SESSION, NULL, got_bus, NULL);
}

void desktop_cleanup(void)
{
    GHashTableIter it;
    gpointer k, v;
    if (!bus) return;
    g_hash_table_iter_init(&it, shown);
    while (g_hash_table_iter_next(&it, &k, &v))
        g_dbus_connection_call(bus, N_NAME, N_PATH, N_NAME, "CloseNotification", g_variant_new("(u)", GPOINTER_TO_UINT(v)), NULL,
                               G_DBUS_CALL_FLAGS_NONE, 5000, NULL, NULL, NULL);
    g_dbus_connection_flush_sync(bus, NULL, NULL);
}
