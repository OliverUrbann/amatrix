/* desktop.c - what the GTK client needs from the desktop: notifications
 * (org.freedesktop.Notifications, what Herald is on the Amiga), opening
 * links and files, the clipboard, icons.
 */
#include "app.h"
#include <glib/gstdio.h>
#include <fontconfig/fontconfig.h>
#include <gio/gio.h>
#include <gtk/gtkx.h>
#include <sys/stat.h>
#include <unistd.h>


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
        guint32 old = GPOINTER_TO_UINT(g_hash_table_lookup(shown, room));
        if (old && old != id) notify_close(room);     /* two messages before the first ID came: only one stays */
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

GdkPixbuf *app_icon(int size, int unread)
{
    cairo_surface_t *c = program_icon(size, unread);
    GdkPixbuf *p = gdk_pixbuf_get_from_surface(c, 0, 0, size, size);
    cairo_surface_destroy(c);
    return p;
}

/* in all sizes a panel or window manager may want */
void set_app_icon(GtkWidget *win, int unread)      /* NULL: all windows without one of their own */
{
    static const int sizes[] = { 16, 24, 32, 48, 64, 128 };
    GList *l = NULL;
    unsigned i;
    for (i = 0; i < G_N_ELEMENTS(sizes); i++) l = g_list_append(l, app_icon(sizes[i], unread));
    if (win) gtk_window_set_icon_list(GTK_WINDOW(win), l); else gtk_window_set_default_icon_list(l);
    g_list_free_full(l, g_object_unref);
}

/* The buttons with a picture: always our own (icons.c).  Icon themes have
 * the names, but often mixed from several sets, so a row looked patched up. */
#define ICON 36                                       /* pixels, in a button of about 46 */
static const struct { const char *art; int name; } buttons[] = {
    { "newchat", LX_B_NEWCHAT }, { "newroom", LX_B_NEWROOM }, { "menu", LX_MENU }, { "up", LX_B_OLDER }, { "reply", LX_B_REPLY },
    { "edit", LX_B_EDIT }, { "trash", LX_B_DELETE }, { "react", LX_B_REACT }, { "attach", LX_B_ATTACH }, { "invite", LX_B_INVITE },
    { "info", LX_B_INFO }, { "leave", LX_B_LEAVE } };

static int button_no(const char *art)
{
    int i;
    for (i = 0; i < (int)G_N_ELEMENTS(buttons) - 1 && strcmp(buttons[i].art, art); i++) ;
    return i;
}

/* also when the user changes the theme (or the scale) while we run */
static void button_picture(GtkWidget *b)
{
    cairo_surface_t *s;
    GdkRGBA k;
    gtk_style_context_get_color(gtk_widget_get_style_context(gtk_widget_get_toplevel(b)), GTK_STATE_FLAG_NORMAL, &k);
    s = own_icon(g_object_get_data(G_OBJECT(b), "art"), ICON, gtk_widget_get_scale_factor(b),
                 (unsigned)(k.red * 255) << 16 | (unsigned)(k.green * 255) << 8 | (unsigned)(k.blue * 255));
    gtk_image_set_from_surface(GTK_IMAGE(gtk_button_get_image(GTK_BUTTON(b))), s);
    cairo_surface_destroy(s);
}

GtkWidget *icon_button(const char *art, const char *tip)
{
    GtkWidget *b = gtk_button_new();
    g_object_set_data(G_OBJECT(b), "art", (gpointer)art);
    gtk_button_set_image(GTK_BUTTON(b), gtk_image_new());
    gtk_button_set_always_show_image(GTK_BUTTON(b), TRUE);
    button_picture(b);
    g_signal_connect(b, "notify::scale-factor", G_CALLBACK(button_picture), NULL);
    g_signal_connect(b, "realize", G_CALLBACK(button_picture), NULL);        /* now it has the window's colours */
    g_signal_connect_object(gtk_settings_get_default(), "notify::gtk-theme-name", G_CALLBACK(button_picture), b, G_CONNECT_SWAPPED | G_CONNECT_AFTER);
    gtk_widget_set_tooltip_text(b, tip);
    atk_object_set_name(gtk_widget_get_accessible(b), lx(buttons[button_no(art)].name));
    gtk_widget_set_can_focus(b, FALSE);               /* the input keeps the focus */
    gtk_style_context_add_class(gtk_widget_get_style_context(b), "amx-tool");
    return b;
}

/* ---- holding a finger on such a button shows its name (there is no pointer
 * to rest on it); the button is not pressed then */

static GtkWidget *name_pop;                           /* the name shown now */
static guint name_timer;

static gboolean name_away(gpointer d)                 /* once, a moment after lifting the finger */
{
    (void)d;
    name_timer = 0;
    if (name_pop) gtk_widget_destroy(name_pop);
    return G_SOURCE_REMOVE;
}

static void find_button(GtkWidget *w, gpointer d)
{
    struct { GtkWidget *in, *hit; int x, y; } *f = d;
    int x, y;
    if (f->hit || !gtk_widget_get_mapped(w)) return;
    if (g_object_get_data(G_OBJECT(w), "art")) {
        if (gtk_widget_translate_coordinates(f->in, w, f->x, f->y, &x, &y) && x >= 0 && y >= 0
            && x < gtk_widget_get_allocated_width(w) && y < gtk_widget_get_allocated_height(w)) f->hit = w;
    } else if (GTK_IS_CONTAINER(w)) gtk_container_foreach(GTK_CONTAINER(w), find_button, d);
}

static void name_show(GtkGesture *g, double x, double y, gpointer d)
{
    struct { GtkWidget *in, *hit; int x, y; } f = { gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g)), NULL, (int)x, (int)y };
    GdkRectangle r;
    GtkWidget *l;
    char *t;
    (void)d;
    find_button(f.in, &f);
    if (!f.hit) return;
    gtk_gesture_set_state(g, GTK_EVENT_SEQUENCE_CLAIMED);
    if (name_timer) { g_source_remove(name_timer); name_timer = 0; }
    if (name_pop) gtk_widget_destroy(name_pop);
    name_pop = gtk_popover_new(f.in);                 /* (not at the button: a greyed out one would grey the name) */
    r.width = gtk_widget_get_allocated_width(f.hit);
    r.height = gtk_widget_get_allocated_height(f.hit);
    gtk_widget_translate_coordinates(f.hit, f.in, 0, 0, &r.x, &r.y);
    gtk_popover_set_pointing_to(GTK_POPOVER(name_pop), &r);
    g_signal_connect(name_pop, "destroy", G_CALLBACK(gtk_widget_destroyed), &name_pop);
    gtk_popover_set_modal(GTK_POPOVER(name_pop), FALSE);
    t = g_markup_printf_escaped("<b>%s</b>", lx(buttons[button_no(g_object_get_data(G_OBJECT(f.hit), "art"))].name));
    l = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(l), t);
    g_free(t);
    g_object_set(l, "margin", 8, NULL);
    gtk_container_add(GTK_CONTAINER(name_pop), l);
    gtk_widget_show(l);
    gtk_popover_popup(GTK_POPOVER(name_pop));
}

static void name_end(GtkGesture *g, GdkEventSequence *s, gpointer d)
{
    (void)g; (void)s; (void)d;
    if (name_pop && !name_timer) name_timer = g_timeout_add(1500, name_away, NULL);
}

/* for the container of the buttons, so that greyed out ones tell their name, too */
void hold_for_names(GtkWidget *box)
{
    GtkGesture *g = gtk_gesture_long_press_new(box);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(g), GTK_PHASE_CAPTURE);
    g_signal_connect(g, "pressed", G_CALLBACK(name_show), NULL);
    g_signal_connect(g, "end", G_CALLBACK(name_end), NULL);
    g_object_set_data_full(G_OBJECT(box), "hold", g, g_object_unref);
}

/* for the test: the name shown now */
const char *name_shown(void)
{
    return name_pop && gtk_widget_get_mapped(name_pop) ? gtk_label_get_text(GTK_LABEL(gtk_bin_get_child(GTK_BIN(name_pop)))) : "";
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

static void place_note(GtkWidget *win);
static void hide_one(GtkWidget *w)
{
    int x, y;
    if (g_slist_find(hidden, w) || !gtk_widget_get_visible(w)) return;
    if (g_object_get_data(G_OBJECT(w), "place")) place_note(w);
    gtk_window_get_position(GTK_WINDOW(w), &x, &y);
    g_object_set_data(G_OBJECT(w), "x", GINT_TO_POINTER(x));
    g_object_set_data(G_OBJECT(w), "y", GINT_TO_POINTER(y));
    hidden = g_slist_prepend(hidden, w);
    g_object_weak_ref(G_OBJECT(w), forget_window, NULL);
    gtk_widget_hide(w);
}

static void hide_windows(void)
{
    GList *tl = gtk_window_list_toplevels(), *l;
    for (l = tl; l; l = l->next)
        if (gtk_window_get_window_type(l->data) == GTK_WINDOW_TOPLEVEL && !GTK_IS_PLUG(l->data) /* the icon itself */) hide_one(l->data);
    g_list_free(tl);
}

/* closed by the program while it was in the tray: it does not come back */
void window_forget(GtkWidget *w)
{
    if (!g_slist_find(hidden, w)) return;
    hidden = g_slist_remove(hidden, w);
    g_object_weak_unref(G_OBJECT(w), forget_window, NULL);
}

/* one window out of the tray */
void window_back(GtkWidget *w, int minimized)
{
    if (!g_slist_find(hidden, w)) return;
    window_forget(w);
    gtk_window_move(GTK_WINDOW(w), GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "x")), GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "y")));
    if (minimized) gtk_window_iconify(GTK_WINDOW(w)); else gtk_window_deiconify(GTK_WINDOW(w));
    gtk_widget_show(w);
}

static void bring_back(int minimized) { while (hidden) window_back(hidden->data, minimized); }

void iconify(void)
{
    ChatWin *c;
    if ((iconified && hidden) || gtk_grab_get_current()) return;     /* (a requester waits for an answer) */
    iconified = 1;
    if (tray_here()) { hide_windows(); return; }
    for (c = chats; c; c = c->next) gtk_window_iconify(GTK_WINDOW(c->win));
    gtk_window_iconify(GTK_WINDOW(win_main));
}

static void all_back(void)
{
    ChatWin *c;
    if (iconified && !hidden) for (c = chats; c; c = c->next) gtk_window_deiconify(GTK_WINDOW(c->win));
    iconified = 0;
    bring_back(0);
    gtk_window_deiconify(GTK_WINDOW(win_main));
}

/* a window opens: if all were iconified, they come, too; single minimized ones stay away */
void uniconify(void) { if (iconified) all_back(); }

/* "show the desktop" minimizes, too, but brings the windows back itself */
static int showing_desktop(GdkWindow *w)
{
    guchar *d = NULL;
    int n = 0, r = 0;
    if (gdk_property_get(gdk_screen_get_root_window(gdk_window_get_screen(w)), gdk_atom_intern("_NET_SHOWING_DESKTOP", FALSE),
                         gdk_atom_intern("CARDINAL", FALSE), 0, 4, FALSE, NULL, NULL, &n, &d) && d) r = d[0] != 0;
    g_free(d);
    return r;
}

static gboolean minimized_away(gpointer d)
{
    GdkWindow *g = gtk_widget_get_window(d);
    if (tray_here() && !gtk_grab_get_current() && gtk_widget_get_visible(d) && g
        && gdk_window_get_state(g) & GDK_WINDOW_STATE_ICONIFIED && !showing_desktop(g)) hide_one(d);
    g_object_unref(d);
    return G_SOURCE_REMOVE;
}

static gboolean window_state(GtkWidget *w, GdkEventWindowState *e, gpointer d)
{
    (void)d;
    if (e->changed_mask & e->new_window_state & GDK_WINDOW_STATE_ICONIFIED) g_idle_add(minimized_away, g_object_ref(w));
    return FALSE;
}

/* minimized with its own button, a window goes into the tray, out of the task bar */
void window_to_tray(GtkWidget *w) { g_signal_connect(w, "window-state-event", G_CALLBACK(window_state), NULL); }

/* the panel came (after our start) or went: never without windows and icon */
static void tray_embedded(GObject *o, GParamSpec *p, gpointer d)
{
    (void)o; (void)p; (void)d;
    if (!tray_here() && hidden) { bring_back(1); return; }
    if (!iconified) return;
    if (tray_here() && !hidden) {
        GdkWindow *g = gtk_widget_get_window(win_main);
        if (g && gdk_window_get_state(g) & GDK_WINDOW_STATE_ICONIFIED) hide_windows();
        else iconified = 0;                           /* brought back from the task bar meanwhile */
    }
}

static gboolean tray_size(GtkStatusIcon *t, int size, gpointer d)
{
    GdkPixbuf *p = app_icon(CLAMP(size, 16, 64), tray_new);
    (void)d;
    gtk_status_icon_set_from_pixbuf(t, p);
    g_object_unref(p);
    return TRUE;
}

/* all windows; in front the list, or an open chat with something new */
void tray_show(void)
{
    ChatWin *c, *news = NULL;
    for (c = chats; c; c = c->next) {
        const Room *r = room_by_id(c->room_id);
        if (r && r->unread && !c->thread_root) news = c;
    }
    all_back();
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
    if (active && !hidden) iconify();
    else tray_show();
}

static void tray_menu(GtkStatusIcon *t, guint button, guint time, gpointer d)
{
    GtkWidget *m = gtk_menu_new(), *i;
    char *s;
    (void)d;
    i = gtk_menu_item_new_with_label(hidden || iconified ? lx(LX_OPEN) : tr(MSG_ICONIFY));
    g_signal_connect(i, "activate", hidden || iconified ? G_CALLBACK(tray_show) : G_CALLBACK(iconify), NULL);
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

/* ---------------------------------------------------------------- emoji
 * Without a colour emoji font, emoji are boxes with numbers or crude line
 * drawings.  The package brings one along (beside the program, or in
 * ../share/amatrix); it is used if the system has none.  Before gtk_init(). */
void emoji_font(void)
{
    static const char *const at[] = { "NotoColorEmoji.ttf", "../share/amatrix/NotoColorEmoji.ttf", NULL };
    FcPattern *want = FcPatternCreate();
    FcCharSet *cs = FcCharSetCreate();
    FcObjectSet *os = FcObjectSetBuild(FC_FAMILY, (char *)NULL);
    FcFontSet *have;
    char *exe = g_file_read_link("/proc/self/exe", NULL), *dir = exe ? g_path_get_dirname(exe) : NULL;
    int i, found;
    FcCharSetAddChar(cs, 0x1f600);
    FcCharSetAddChar(cs, 0x1f914);
    FcPatternAddCharSet(want, FC_CHARSET, cs);
    FcPatternAddBool(want, FC_COLOR, FcTrue);
    have = FcFontList(NULL, want, os);
    found = have && have->nfont > 0;
    for (i = 0; !found && dir && at[i]; i++) {
        char *f = g_build_filename(dir, at[i], NULL);
        if (g_file_test(f, G_FILE_TEST_EXISTS)) found = FcConfigAppFontAddFile(NULL, (const FcChar8 *)f);
        g_free(f);
    }
    if (have) FcFontSetDestroy(have);
    FcObjectSetDestroy(os);
    FcCharSetDestroy(cs);
    FcPatternDestroy(want);
    g_free(exe); g_free(dir);
}

/* ---------------------------------------------------------------- where the windows are
 * Each window comes back where it was: a chat closed and opened again, and
 * all of them after the next start (~/.config/amatrix/windows, a line for
 * each: x y width height maximized room; the room list is "main"). */
typedef struct { int x, y, w, h, max, keep; } Place;   /* w 0: only ever seen maximized */
static GHashTable *places;                            /* key -> Place */
static GSList *placed;                                /* the open windows */
static guint place_timer;

static void place_note(GtkWidget *win)
{
    GdkWindow *g = gtk_widget_get_window(win);
    Place *p = g_hash_table_lookup(places, g_object_get_data(G_OBJECT(win), "place"));
    GdkWindowState st;
    if (!p || !g || !gtk_widget_get_mapped(win)) return;
    st = gdk_window_get_state(g);
    if (st & (GDK_WINDOW_STATE_ICONIFIED | GDK_WINDOW_STATE_WITHDRAWN)) return;
    p->max = (st & GDK_WINDOW_STATE_MAXIMIZED) != 0;
    if (st & (GDK_WINDOW_STATE_MAXIMIZED | GDK_WINDOW_STATE_FULLSCREEN | GDK_WINDOW_STATE_TILED)) return;
    gtk_window_get_position(GTK_WINDOW(win), &p->x, &p->y);
    gtk_window_get_size(GTK_WINDOW(win), &p->w, &p->h);
}

static void places_save(void)
{
    static char *last;
    char *path = g_build_filename(dir_config, "windows", NULL);
    GString *o = g_string_new(NULL);
    GList *keys = g_list_sort(g_hash_table_get_keys(places), (GCompareFunc)strcmp), *l;
    for (l = keys; l; l = l->next) {
        const Place *p = g_hash_table_lookup(places, l->data);
        if (p->keep && (*(char *)l->data != '!' || !first_sync_done || room_by_id(l->data)))     /* (not of rooms we left) */
            g_string_append_printf(o, "%d %d %d %d %d %s\n", p->x, p->y, p->w, p->h, p->max, (char *)l->data);
    }
    g_list_free(keys);
    if (!last || strcmp(last, o->str)) {
        g_mkdir_with_parents(dir_config, 0700);
        g_file_set_contents(path, o->str, o->len, NULL);
        g_free(last);
        last = g_strdup(o->str);
    }
    g_string_free(o, TRUE);
    g_free(path);
}

void places_now(void)
{
    if (place_timer) { g_source_remove(place_timer); place_timer = 0; }
    g_slist_foreach(placed, (GFunc)place_note, NULL);
    places_save();
}

static gboolean place_later(gpointer d) { (void)d; place_timer = 0; places_now(); return G_SOURCE_REMOVE; }

/* moved, resized, maximized: noted once it has come to rest (size and state
 * arrive apart), and saved, in case the session ends without asking us */
static gboolean place_changed(GtkWidget *w, GdkEvent *e, gpointer d)
{
    (void)w; (void)e; (void)d;
    if (place_timer) g_source_remove(place_timer);
    place_timer = g_timeout_add(700, place_later, NULL);
    return FALSE;
}

static void place_gone(GtkWidget *w, gpointer d) { (void)d; placed = g_slist_remove(placed, w); }

/* before a window is shown; keep: also for the next start */
void place_window(GtkWidget *win, const char *key, int keep)
{
    Place *p = g_hash_table_lookup(places, key);
    int max = p ? p->max : small_screen();            /* first time on a small screen: all of it */
    if (p && p->w > 0) {
        GdkRectangle r;
        GdkDisplay *dp = gdk_display_get_default();
        int x = p->x, y = p->y, w = p->w, h = p->h;   /* the screen may be another one now, or turned */
        gdk_monitor_get_geometry(gdk_display_get_monitor_at_point(dp, x + w / 2, y + 10), &r);
        w = MIN(w, r.width);
        h = MIN(h, r.height);
        x = CLAMP(x, r.x, r.x + r.width - w);
        y = CLAMP(y, r.y, r.y + r.height - h);
        gtk_window_set_default_size(GTK_WINDOW(win), w, h);
        gtk_window_move(GTK_WINDOW(win), x, y);
    }
    if (max) gtk_window_maximize(GTK_WINDOW(win));
    if (!p) { p = g_new0(Place, 1); p->max = max; g_hash_table_insert(places, g_strdup(key), p); }
    p->keep = keep;
    g_object_set_data_full(G_OBJECT(win), "place", g_strdup(key), g_free);
    placed = g_slist_prepend(placed, win);
    g_signal_connect(win, "configure-event", G_CALLBACK(place_changed), NULL);
    g_signal_connect(win, "window-state-event", G_CALLBACK(place_changed), NULL);
    g_signal_connect(win, "destroy", G_CALLBACK(place_gone), NULL);
}

/* logged out: the rooms of this account are nobody's business any more */
static gboolean is_room_place(gpointer k, gpointer v, gpointer d) { (void)v; (void)d; return *(char *)k == '!'; }
void places_forget(void)
{
    g_hash_table_foreach_remove(places, is_room_place, NULL);
    places_save();
}

static void places_load(void)
{
    char *path = g_build_filename(dir_config, "windows", NULL), *t = NULL, **l;
    int i;
    places = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    if (g_file_get_contents(path, &t, NULL, NULL)) {
        l = g_strsplit(t, "\n", 0);
        for (i = 0; l[i]; i++) {
            Place p = { 0, 0, 0, 0, 0, 1 };
            int n = 0;
            if (sscanf(l[i], "%d %d %d %d %d %n", &p.x, &p.y, &p.w, &p.h, &p.max, &n) == 5 && n && l[i][n] && p.w >= 0 && p.h >= 0)
                g_hash_table_replace(places, g_strdup(l[i] + n), g_memdup2(&p, sizeof p));
        }
        g_strfreev(l);
        g_free(t);
    }
    g_free(path);
}

void desktop_init(void)
{
    shown = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    set_app_icon(NULL, 0);
    places_load();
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
