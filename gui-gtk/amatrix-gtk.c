/* amatrix-gtk.c - Amatrix for Linux with GTK 3.
 *
 * The same client as gui/amatrix.c (MUI) on the same core (libamatrix,
 * amatrix_async.h), built the same way: a room list window, every chat in
 * its own window with a tool bar, the history and the input line.  Real GTK
 * widgets, so the desktop theme applies; sized for fingers (a tablet).
 *
 * The network process signals through amx_async_fd(), which is a GLib fd
 * watch: when nothing happens nothing runs (no timers, no polling).
 *
 * Texts: the Amiga catalogs (tools/gtk_strings.py), language from LANG.
 * Data: ~/.config/amatrix/Amatrix.prefs and ~/.local/share/amatrix/Amatrix-<hash>/
 * (the store, same layout as on the Amiga).
 *
 * Test control (only with AMATRIX_TEST=<socket path>): line commands like the
 * ARexx port of the Amiga version, see test_cmd().
 */
#define _GNU_SOURCE
#include <gtk/gtk.h>
#include <glib-unix.h>
#include <gio/gunixsocketaddress.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "amatrix_async.h"
#include "richtext.h"
#include "markdown.h"
#include "amatrix_strings.h"

#define FIRST_PAGE 30             /* messages loaded when a chat window opens */
#define OLDER_PAGE 20             /* per tap on "20 ältere Nachrichten laden" */

enum { TAG_LOGIN = 1, TAG_LOGOUT, TAG_SEND, TAG_HIST, TAG_READ, TAG_ACCEPT, TAG_LEAVE, TAG_UNLOCK, TAG_CMD };

/* ------------------------------------------------------------------ texts */

extern const int amx_n_strings;
extern const char *const *amx_strings_en;
const char *const *amx_strings_for(const char *code);
static const char *const *lang_strings;

static const char *tr(int id)
{
    const char *s = lang_strings && id < amx_n_strings ? lang_strings[id] : NULL;
    return s ? s : amx_strings_en[id];
}

static void init_language(void)
{
    const char *l = getenv("LC_ALL");
    if (!l || !*l) l = getenv("LC_MESSAGES");
    if (!l || !*l) l = getenv("LANG");
    if (l && strlen(l) >= 2) lang_strings = amx_strings_for(l);
}

/* a catalog text without the MUI codes ("\33b" etc.); keep_ul: keep '_'
 * (a GTK mnemonic, the same convention as MUI), else drop it.  A leading
 * '*' (the default button of a requester) goes too.  g_free() it. */
static char *plain(const char *s, int keep_ul)
{
    GString *o = g_string_new(NULL);
    if (*s == '*') s++;
    for (; *s; s++) {
        if (*s == '\33') {
            if (s[1]) s++;
            if (s[1] == '[') { while (s[1] && s[1] != ']') s++; if (s[1]) s++; }
            continue;
        }
        if (*s == '_' && !keep_ul) continue;
        g_string_append_c(o, *s);
    }
    return g_string_free(o, FALSE);
}

/* text with MUI codes (\33b \33i \33u \33n, others dropped) as Pango
 * markup.  g_free() it. */
static char *mui_markup(const char *s)
{
    GString *o = g_string_new(NULL);
    int b = 0, i = 0, u = 0;
    const char *run = s;
    for (;; s++) {
        if (*s == '\33' || !*s) {
            if (s > run) { char *e = g_markup_escape_text(run, s - run); g_string_append(o, e); g_free(e); }
            if (!*s) break;
            if (s[1]) {
                char c = *++s;
                if (c == '[' || s[1] == '[') { while (*s && *s != ']') s++; if (!*s) break; }
                else if (c == 'b' && !b) { g_string_append(o, "<b>"); b = 1; }
                else if (c == 'i' && !i) { g_string_append(o, "<i>"); i = 1; }
                else if (c == 'u' && !u) { g_string_append(o, "<u>"); u = 1; }
                else if (c == 'n') {
                    if (u) g_string_append(o, "</u>");
                    if (i) g_string_append(o, "</i>");
                    if (b) g_string_append(o, "</b>");
                    b = i = u = 0;
                }
            }
            run = s + 1;
        }
    }
    if (u) g_string_append(o, "</u>");
    if (i) g_string_append(o, "</i>");
    if (b) g_string_append(o, "</b>");
    return g_string_free(o, FALSE);
}

/* plain text escaped, with web links made clickable */
static void append_linked(GString *o, const char *t, size_t n)
{
    const char *end = t + n;
    while (t < end) {
        const char *h = NULL, *p;
        for (p = t; p < end; p++)
            if ((!strncmp(p, "https://", 8) || !strncmp(p, "http://", 7)) && (p == t || p[-1] == ' ' || p[-1] == '(' || p[-1] == '\n' || p[-1] == '<')) { h = p; break; }
        if (!h) h = end;
        if (h > t) { char *e = g_markup_escape_text(t, h - t); g_string_append(o, e); g_free(e); }
        if (h == end) break;
        for (p = h; p < end && *p != ' ' && *p != '\n' && *p != '\t' && *p != '>'; p++) ;
        while (p > h && strchr(".,;:!?)\"'", p[-1])) p--;   /* sentence end, closing bracket */
        {
            char *u = g_markup_escape_text(h, p - h);
            g_string_append_printf(o, "<a href=\"%s\">%s</a>", u, u);
            g_free(u);
        }
        t = p;
    }
}

/* the output of amx_rich_from_html() (or plain text) as Pango markup */
static void append_rich(GString *o, const char *s)
{
    int b = 0, i = 0, u = 0;
    const char *run = s;
    for (;; s++) {
        if (*s == RICH_MARK || !*s) {
            if (s > run) append_linked(o, run, s - run);
            if (!*s) break;
            if (s[1]) {
                char c = *++s;
                if (c == 'b' && !b) { g_string_append(o, "<b>"); b = 1; }
                else if (c == 'i' && !i) { g_string_append(o, "<i>"); i = 1; }
                else if (c == 'u' && !u) { g_string_append(o, "<u>"); u = 1; }
                else if (c == 'n') {
                    if (u) g_string_append(o, "</u>");
                    if (i) g_string_append(o, "</i>");
                    if (b) g_string_append(o, "</b>");
                    b = i = u = 0;
                }
            }
            run = s + 1;
        }
    }
    if (u) g_string_append(o, "</u>");
    if (i) g_string_append(o, "</i>");
    if (b) g_string_append(o, "</b>");
}

/* ------------------------------------------------------------------ state */

typedef struct {
    char *id, *name, *topic, *last_sender, *last_body, *inviter, *inviter_id;
    int invited, direct, encrypted, unread, highlights, members, is_space, last_own;
    double last_activity;
} Room;

typedef struct ChatWin ChatWin;

/* one row of a chat history: a day separator, the "new messages" mark or
 * an event; the list is sorted by (ts, kind, seq) */
enum { ROW_SEP, ROW_NEW, ROW_EVENT };
typedef struct {
    double ts;
    int kind;
    long seq;
    char *eid;
    int undec;                    /* placeholder for a message we cannot decrypt (yet) */
    int own;
    int undec_member;             /* a membership line (not a message) */
    char *plain;                  /* the text without markup (test control) */
    GtkWidget *row, *label;
} MsgRow;

struct ChatWin {
    ChatWin *next;
    char *room_id;
    GtkWidget *win, *list, *scroll, *entry, *send, *older, *busy;
    GtkAdjustment *adj;
    GHashTable *by_eid;           /* event ID -> MsgRow */
    GHashTable *days;             /* yyyymmdd -> 1 */
    GList *rows;                  /* every MsgRow (freed with the window) */
    long seq;
    int loading, loading_older, at_start, sending, older_tries, n_msgs, older_msgs;
    int stick;                    /* the view follows the newest line */
    double old_upper;
    int unread_open;              /* unread when opened: where the "new" mark goes */
    int new_marked;
    MsgRow *jump;                 /* to be scrolled to the top of the view */
    char err[256];
    char *last_event, *marked;
    double last_ts;
};

static AmxAsync *A;
static guint net_watch;
static Room *rooms;
static int n_rooms;
static ChatWin *chats;
static char *cfg_server, *cfg_user, *my_user, *pending_open, *pending_password;
static int verified, online;
static char status_buf[400];
static char *dir_config, *dir_data;

static GtkWidget *win_main, *lst_rooms, *txt_status;
static GtkWidget *win_login, *str_server, *str_user, *str_pass, *txt_login, *b_login;
static GtkWidget *win_unlock, *str_unlock, *txt_unlock, *b_unlock;
static GHashTable *room_rows;     /* room ID -> GtkListBoxRow */

/* the rooms of sends / opens, in the order the results come back */
static GQueue q_send = G_QUEUE_INIT;

static void open_chat(const char *room_id);
static void close_chat(ChatWin *w);
static void update_status(ChatWin *w);

static Room *room_by_id(const char *id)
{
    int i;
    for (i = 0; id && i < n_rooms; i++) if (!strcmp(rooms[i].id, id)) return &rooms[i];
    return NULL;
}

/* by ID, exact name, or the start of a name (test control) */
static Room *room_by_name(const char *name)
{
    int i;
    Room *r = room_by_id(name);
    if (r || !name) return r;
    for (i = 0; i < n_rooms; i++) if (rooms[i].name && !strcmp(rooms[i].name, name)) return &rooms[i];
    for (i = 0; i < n_rooms; i++) if (rooms[i].name && !g_ascii_strncasecmp(rooms[i].name, name, strlen(name))) return &rooms[i];
    return NULL;
}

static ChatWin *chat_by_room(const char *id)
{
    ChatWin *w;
    for (w = chats; w && id; w = w->next) if (!strcmp(w->room_id, id)) return w;
    return NULL;
}

/* -------------------------------------------------------------- files */

static unsigned long hash(const char *s)
{
    unsigned long h = 5381;
    while (*s) h = h * 33 + (unsigned char)*s++;
    return h;
}

/* the store: one directory per account, named as on the Amiga */
static char *store_dir(const char *server, const char *user)
{
    char key[600];
    snprintf(key, sizeof key, "%s|%s", server, user);
    return g_strdup_printf("%s/Amatrix-%08lx", dir_data, hash(key) & 0xffffffffUL);
}

static void load_prefs(void)
{
    char *path = g_build_filename(dir_config, "Amatrix.prefs", NULL), line[512];
    FILE *f = fopen(path, "r");
    g_free(path);
    if (!f) return;
    if (fgets(line, sizeof line, f)) { line[strcspn(line, "\r\n")] = 0; cfg_server = g_strdup(line); }
    if (fgets(line, sizeof line, f)) { line[strcspn(line, "\r\n")] = 0; cfg_user = g_strdup(line); }
    fclose(f);
    if (cfg_user && !*cfg_user) { g_free(cfg_user); cfg_user = NULL; }
    if (cfg_server && !*cfg_server) { g_free(cfg_server); cfg_server = NULL; }
}

static void save_prefs(void)
{
    char *path = g_build_filename(dir_config, "Amatrix.prefs", NULL);
    FILE *f;
    g_mkdir_with_parents(dir_config, 0700);
    if ((f = fopen(path, "w")) != NULL) {
        fprintf(f, "%s\n%s\n", cfg_server ? cfg_server : "", cfg_user ? cfg_user : "");
        fclose(f);
    }
    g_free(path);
}

/* -------------------------------------------------------------- status */

static void set_status(const char *fmt, const char *a, const char *b)
{
    char *p = plain(fmt, 0);
    snprintf(status_buf, sizeof status_buf, p, a ? a : "", b ? b : "");
    g_free(p);
    if (txt_status) gtk_label_set_text(GTK_LABEL(txt_status), status_buf);
}

static void set_online(void)
{
    set_status(verified ? tr(MSG_ONLINE_VERIFIED) : tr(MSG_ONLINE), my_user, NULL);
}

/* a message box with the buttons of a MUI requester ("*_Yes|_No"); the
 * answer as MUI gives it: 1, 2, ... from the left, the last one 0 */
static int request(GtkWidget *parent, const char *title, const char *buttons, const char *text)
{
    GtkWidget *d = gtk_dialog_new();
    GtkWidget *area = gtk_dialog_get_content_area(GTK_DIALOG(d)), *l;
    char **b = g_strsplit(buttons, "|", 0), *t, *m;
    int n = g_strv_length(b), i, r;
    gtk_window_set_title(GTK_WINDOW(d), t = plain(title, 0));
    g_free(t);
    if (parent) gtk_window_set_transient_for(GTK_WINDOW(d), GTK_WINDOW(parent));
    gtk_window_set_modal(GTK_WINDOW(d), TRUE);
    l = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(l), m = mui_markup(text));
    g_free(m);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_justify(GTK_LABEL(l), GTK_JUSTIFY_CENTER);
    g_object_set(l, "margin", 16, NULL);
    gtk_container_add(GTK_CONTAINER(area), l);
    for (i = 0; i < n; i++) {
        GtkWidget *bt = gtk_dialog_add_button(GTK_DIALOG(d), "", i == n - 1 ? 0 : i + 1);
        char *lb = plain(b[i], 1);
        gtk_button_set_label(GTK_BUTTON(bt), lb);
        gtk_button_set_use_underline(GTK_BUTTON(bt), TRUE);
        g_free(lb);
        if (b[i][0] == '*') gtk_dialog_set_default_response(GTK_DIALOG(d), i == n - 1 ? 0 : i + 1);
    }
    g_strfreev(b);
    gtk_widget_show_all(d);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    return r < 0 ? 0 : r;
}

/* -------------------------------------------------------------- login */

static void show_login(const char *msg)
{
    gtk_entry_set_text(GTK_ENTRY(str_server), cfg_server ? cfg_server : "https://");
    gtk_entry_set_text(GTK_ENTRY(str_user), cfg_user ? cfg_user : "");
    gtk_entry_set_text(GTK_ENTRY(str_pass), "");
    gtk_label_set_text(GTK_LABEL(txt_login), msg ? msg : "");
    gtk_widget_set_sensitive(b_login, TRUE);
    gtk_widget_show_all(win_login);
    gtk_window_present(GTK_WINDOW(win_login));
    gtk_widget_grab_focus(cfg_user ? str_pass : str_server);
}

static void login_now(const char *user, const char *password)
{
    set_status(tr(MSG_LOGGING_IN_AS), user, NULL);
    amx_async_login(A, user, password ? password : "", TAG_LOGIN);
}

static gboolean net_ready(gint fd, GIOCondition cond, gpointer data);

static void do_login(const char *server, const char *user, const char *password)
{
    char *dir, *sj, *s = g_strdup(server), *u = g_strdup(user);
    if (net_watch) { g_source_remove(net_watch); net_watch = 0; }
    if (A) { amx_async_free(A); A = NULL; }
    g_free(cfg_server); cfg_server = s;
    g_free(cfg_user); cfg_user = u;
    dir = store_dir(s, u);
    g_mkdir_with_parents(dir_data, 0700);
    A = amx_async_new(s, dir);
    if (!A) { g_free(dir); set_status(tr(MSG_THE_NETWORK_PROCESS_COULD_NOT), NULL, NULL); return; }
    if (getenv("AMX_VERBOSE")) amx_async_set_verbose(A, atoi(getenv("AMX_VERBOSE")));
    net_watch = g_unix_fd_add(amx_async_fd(A), G_IO_IN, net_ready, NULL);
    sj = g_strdup_printf("%s/store.json", dir);
    g_free(dir);
    if (g_file_test(sj, G_FILE_TEST_EXISTS)) {   /* a protected store needs its passphrase first */
        g_free(sj);
        g_free(pending_password);
        pending_password = g_strdup(password ? password : "");
        set_status(tr(MSG_PASSWORD_FOR_THE_AMATRIX_DATA), NULL, NULL);
        gtk_label_set_text(GTK_LABEL(txt_unlock), "");
        gtk_widget_set_sensitive(b_unlock, TRUE);
        gtk_widget_show_all(win_unlock);
        gtk_window_present(GTK_WINDOW(win_unlock));
        gtk_widget_grab_focus(str_unlock);
        return;
    }
    g_free(sj);
    login_now(u, password);
}

static void login_clicked(GtkWidget *b, gpointer d)
{
    const char *s = gtk_entry_get_text(GTK_ENTRY(str_server)), *u = gtk_entry_get_text(GTK_ENTRY(str_user)),
               *p = gtk_entry_get_text(GTK_ENTRY(str_pass));
    char *srv;
    (void)b; (void)d;
    if (!*s || !*u) return;
    srv = strstr(s, "://") ? g_strdup(s) : g_strdup_printf("https://%s", s);
    gtk_label_set_text(GTK_LABEL(txt_login), "");
    gtk_widget_set_sensitive(b_login, FALSE);
    do_login(srv, u, p);
    g_free(srv);
    gtk_entry_set_text(GTK_ENTRY(str_pass), "");
}

static void unlock_clicked(GtkWidget *b, gpointer d)
{
    char *t, *c;
    (void)b; (void)d;
    if (!A) return;
    t = g_strdup(gtk_entry_get_text(GTK_ENTRY(str_unlock)));
    amx_async_store_unlock(A, t, TAG_UNLOCK);
    memset(t, 0, strlen(t));
    g_free(t);
    gtk_entry_set_text(GTK_ENTRY(str_unlock), "");
    gtk_label_set_text(GTK_LABEL(txt_unlock), c = plain(tr(MSG_CHECKING), 0));
    g_free(c);
    gtk_widget_set_sensitive(b_unlock, FALSE);
}

static void do_logout(void)
{
    char *t;
    if (!A || !my_user) return;
    t = plain(tr(MSG_LOG_OUT), 0);
    if (request(win_main, t, tr(MSG_LOG_OUT_NO), tr(MSG_LOG_OUT_THIS_DEVICE_AND)) == 1)
        amx_async_logout(A, TAG_LOGOUT);
    g_free(t);
}

/* -------------------------------------------------------------- room list */

static void free_rooms(Room *l, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        g_free(l[i].id); g_free(l[i].name); g_free(l[i].topic); g_free(l[i].last_sender);
        g_free(l[i].last_body); g_free(l[i].inviter); g_free(l[i].inviter_id);
    }
    g_free(l);
}

/* the second line of a room in the list */
static char *second_line(const Room *r)
{
    char buf[400];
    char *f;
    if (r->invited)
        snprintf(buf, sizeof buf, f = plain(tr(MSG_INVITATION_FROM), 0), r->inviter ? r->inviter : "?");
    else if (r->last_body && r->last_own)
        snprintf(buf, sizeof buf, f = plain(tr(MSG_YOU), 0), r->last_body);
    else if (r->last_body && (r->direct || !r->last_sender))
        snprintf(buf, sizeof buf, "%s", f = g_strdup(r->last_body));
    else if (r->last_body)
        snprintf(buf, sizeof buf, "%s: %s", r->last_sender, f = g_strdup(r->last_body));
    else if (r->topic)
        snprintf(buf, sizeof buf, "%s", f = g_strdup(r->topic));
    else
        snprintf(buf, sizeof buf, f = plain(tr(r->members == 1 ? MSG_N_MEMBER : MSG_N_MEMBERS), 0), r->members);
    g_free(f);
    for (f = buf; *f; f++) if (*f == '\n') *f = ' ';
    return g_strdup(buf);
}

static void time_text(double ms, char *buf, size_t n)
{
    time_t t = (time_t)(ms / 1000), now = time(NULL);
    struct tm a, b;
    buf[0] = 0;
    if (ms <= 0) return;
    localtime_r(&now, &a);
    localtime_r(&t, &b);
    strftime(buf, n, a.tm_yday == b.tm_yday && a.tm_year == b.tm_year ? "%H:%M" : tr(MSG_FMT_DAY), &b);
}

/* one row: name and time, then the last message; unread count on the right */
static GtkWidget *room_row_new(void)
{
    GtkWidget *row = gtk_list_box_row_new(), *g = gtk_grid_new(), *name = gtk_label_new(""), *when = gtk_label_new(""),
              *sec = gtk_label_new(""), *badge = gtk_label_new("");
    gtk_style_context_add_class(gtk_widget_get_style_context(row), "amx-room");
    gtk_grid_set_column_spacing(GTK_GRID(g), 8);
    gtk_label_set_xalign(GTK_LABEL(name), 0);
    gtk_label_set_xalign(GTK_LABEL(sec), 0);
    gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
    gtk_label_set_ellipsize(GTK_LABEL(sec), PANGO_ELLIPSIZE_END);
    gtk_widget_set_hexpand(name, TRUE);
    gtk_widget_set_hexpand(sec, TRUE);
    gtk_style_context_add_class(gtk_widget_get_style_context(sec), "dim-label");
    gtk_grid_attach(GTK_GRID(g), name, 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(g), when, 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(g), sec, 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(g), badge, 1, 1, 1, 1);
    gtk_container_add(GTK_CONTAINER(row), g);
    g_object_set_data(G_OBJECT(row), "name", name);
    g_object_set_data(G_OBJECT(row), "when", when);
    g_object_set_data(G_OBJECT(row), "sec", sec);
    g_object_set_data(G_OBJECT(row), "badge", badge);
    gtk_widget_show_all(row);
    return row;
}

static void room_row_fill(GtkWidget *row, const Room *r, int pos)
{
    char tbuf[32], *s, *m;
    GtkLabel *name = g_object_get_data(G_OBJECT(row), "name");
    g_object_set_data_full(G_OBJECT(row), "room", g_strdup(r->id), g_free);
    g_object_set_data(G_OBJECT(row), "pos", GINT_TO_POINTER(pos));
    m = g_markup_printf_escaped(r->unread || r->invited ? "<b>%s</b>" : "%s", r->name ? r->name : r->id);
    gtk_label_set_markup(name, m);
    g_free(m);
    time_text(r->last_activity, tbuf, sizeof tbuf);
    gtk_label_set_text(g_object_get_data(G_OBJECT(row), "when"), r->invited ? "" : tbuf);
    s = second_line(r);
    gtk_label_set_text(g_object_get_data(G_OBJECT(row), "sec"), s);
    g_free(s);
    if (r->highlights) m = g_strdup_printf("<b>@%d</b>", r->unread > r->highlights ? r->unread : r->highlights);
    else if (r->unread) m = g_strdup_printf("<b>%d</b>", r->unread);
    else m = g_strdup("");
    gtk_label_set_markup(g_object_get_data(G_OBJECT(row), "badge"), m);
    g_free(m);
}

static gint room_sort(GtkListBoxRow *a, GtkListBoxRow *b, gpointer d)
{
    (void)d;
    return GPOINTER_TO_INT(g_object_get_data(G_OBJECT(a), "pos")) - GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "pos"));
}

static void update_window_title(void)
{
    int i, unread = 0;
    char t[64];
    for (i = 0; i < n_rooms; i++) if (!rooms[i].is_space) unread += rooms[i].unread > 0;
    if (unread) snprintf(t, sizeof t, "Amatrix (%d)", unread);
    else snprintf(t, sizeof t, "Amatrix");
    gtk_window_set_title(GTK_WINDOW(win_main), t);
}

static void update_rooms(const AmxMsg *m)
{
    Room *nl = g_new0(Room, m->n > 0 ? m->n : 1);
    GHashTable *keep = g_hash_table_new(g_str_hash, g_str_equal);
    GHashTableIter it;
    gpointer k, v;
    int i, pos = 0;
    ChatWin *w;
    for (i = 0; i < m->n; i++) {
        const AmxRoomInfo *ri = &m->rooms[i];
        nl[i].id = g_strdup(ri->room_id);
        nl[i].name = g_strdup(ri->name ? ri->name : ri->room_id);
        nl[i].topic = g_strdup(ri->topic);
        nl[i].last_sender = g_strdup(ri->last_sender);
        nl[i].last_body = g_strdup(ri->last_body);
        nl[i].inviter = g_strdup(ri->inviter_name ? ri->inviter_name : ri->inviter);
        nl[i].inviter_id = g_strdup(ri->inviter);
        nl[i].invited = ri->membership == AMX_ROOM_INVITED;
        nl[i].direct = ri->is_direct;
        nl[i].encrypted = ri->encrypted;
        nl[i].unread = ri->unread;
        nl[i].highlights = ri->highlights;
        nl[i].members = ri->joined_members;
        nl[i].is_space = ri->is_space;
        nl[i].last_own = ri->last_own;
        nl[i].last_activity = ri->last_activity;
    }
    free_rooms(rooms, n_rooms);
    rooms = nl;
    n_rooms = m->n;
    /* the rows stay (no flicker, the scroll position stays): new data in,
     * gone rooms out, new rooms in; invitations first, as on the Amiga */
    for (i = 0; i < n_rooms * 2; i++) {
        Room *r = &rooms[i % n_rooms];
        GtkWidget *row;
        if (r->is_space || (i < n_rooms) != r->invited) continue;
        if (!(row = g_hash_table_lookup(room_rows, r->id))) {
            row = room_row_new();
            g_hash_table_insert(room_rows, g_strdup(r->id), row);
            gtk_container_add(GTK_CONTAINER(lst_rooms), row);
        }
        room_row_fill(row, r, pos++);
        g_hash_table_add(keep, r->id);
    }
    g_hash_table_iter_init(&it, room_rows);
    while (g_hash_table_iter_next(&it, &k, &v))
        if (!g_hash_table_contains(keep, k)) { gtk_widget_destroy(GTK_WIDGET(v)); g_hash_table_iter_remove(&it); }
    g_hash_table_destroy(keep);
    gtk_list_box_invalidate_sort(GTK_LIST_BOX(lst_rooms));
    update_window_title();
    for (w = chats; w; w = w->next) {          /* window titles follow renames */
        Room *r = room_by_id(w->room_id);
        if (r) gtk_window_set_title(GTK_WINDOW(w->win), r->name);
        update_status(w);
    }
    if (pending_open && room_by_id(pending_open) && !room_by_id(pending_open)->invited) {
        char *id = pending_open;
        pending_open = NULL;
        if (!room_by_id(id)->is_space) open_chat(id);
        g_free(id);
    }
}

static void accept_invite(Room *r, int yes)
{
    if (yes) {
        amx_async_join(A, r->id, TAG_ACCEPT);
        g_free(pending_open);
        pending_open = g_strdup(r->id);
    } else amx_async_leave(A, r->id, TAG_LEAVE);
}

static void room_activate(Room *r)
{
    if (!r) return;
    if (r->invited) {
        char text[600], *f = g_strdup(tr(MSG_INVITES_YOU));
        int k;
        snprintf(text, sizeof text, f, r->inviter ? r->inviter : plain(tr(MSG_SOMEONE), 0), r->name);
        g_free(f);
        k = request(win_main, tr(MSG_INVITATION), tr(MSG_ACCEPT_DECLINE_DECLINE_BLOCK_LATER), text);
        if (k == 1) accept_invite(r, 1);
        else if (k == 2) accept_invite(r, 0);
        else if (k == 3) {                          /* no more invitations / messages from them */
            if (r->inviter_id) amx_async_ignore(A, r->inviter_id, 1, TAG_CMD);
            accept_invite(r, 0);
        }
        return;
    }
    open_chat(r->id);
}

static void room_row_activated(GtkListBox *l, GtkListBoxRow *row, gpointer d)
{
    (void)l; (void)d;
    room_activate(room_by_id(g_object_get_data(G_OBJECT(row), "room")));
}

/* -------------------------------------------------------------- chat windows */

static long day_of(double ms)
{
    time_t t = (time_t)(ms / 1000);
    struct tm tm;
    localtime_r(&t, &tm);
    return (tm.tm_year + 1900) * 10000L + (tm.tm_mon + 1) * 100 + tm.tm_mday;
}

static gint msg_sort(GtkListBoxRow *ra, GtkListBoxRow *rb, gpointer d)
{
    MsgRow *a = g_object_get_data(G_OBJECT(ra), "msg"), *b = g_object_get_data(G_OBJECT(rb), "msg");
    (void)d;
    if (a->ts != b->ts) return a->ts < b->ts ? -1 : 1;
    if (a->kind != b->kind) return a->kind - b->kind;
    return a->seq < b->seq ? -1 : a->seq > b->seq;
}

static void msg_free(gpointer p)
{
    MsgRow *m = p;
    g_free(m->eid);
    g_free(m->plain);
    g_free(m);
}

static MsgRow *add_row(ChatWin *w, int kind, double ts, const char *eid, const char *markup, int center)
{
    MsgRow *m = g_new0(MsgRow, 1);
    GtkWidget *l = gtk_label_new(NULL);
    m->ts = ts;
    m->kind = kind;
    m->seq = ++w->seq;
    m->eid = g_strdup(eid);
    m->row = gtk_list_box_row_new();
    m->label = l;
    gtk_label_set_markup(GTK_LABEL(l), markup);
    m->plain = g_strdup(gtk_label_get_text(GTK_LABEL(l)));
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(l), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_xalign(GTK_LABEL(l), center ? 0.5 : 0);
    gtk_widget_set_halign(l, center ? GTK_ALIGN_CENTER : GTK_ALIGN_FILL);
    gtk_style_context_add_class(gtk_widget_get_style_context(m->row), kind == ROW_EVENT ? "amx-msg" : "amx-sep");
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(m->row), FALSE);
    gtk_container_add(GTK_CONTAINER(m->row), l);
    g_object_set_data(G_OBJECT(m->row), "msg", m);
    w->rows = g_list_prepend(w->rows, m);
    if (eid) g_hash_table_insert(w->by_eid, m->eid, m);
    gtk_widget_show_all(m->row);
    gtk_container_add(GTK_CONTAINER(w->list), m->row);
    return m;
}

/* the day separator for ts, once per day */
static void day_separator(ChatWin *w, double ms)
{
    static const int wd[] = { MSG_SUNDAY, MSG_MONDAY, MSG_TUESDAY, MSG_WEDNESDAY, MSG_THURSDAY, MSG_FRIDAY, MSG_SATURDAY };
    static const int mo[] = { MSG_JANUARY, MSG_FEBRUARY, MSG_MARCH, MSG_APRIL, MSG_MAY, MSG_JUNE, MSG_JULY,
                              MSG_AUGUST, MSG_SEPTEMBER, MSG_OCTOBER, MSG_NOVEMBER, MSG_DECEMBER };
    long d = day_of(ms);
    time_t t = (time_t)(ms / 1000);
    struct tm tm;
    char text[160], *mk;
    if (g_hash_table_contains(w->days, GINT_TO_POINTER(d))) return;
    g_hash_table_add(w->days, GINT_TO_POINTER(d));
    localtime_r(&t, &tm);
    snprintf(text, sizeof text, tr(MSG_DATE_LINE), tr(wd[tm.tm_wday]), tm.tm_mday, tr(mo[tm.tm_mon]), tm.tm_year + 1900);
    tm.tm_hour = tm.tm_min = tm.tm_sec = 0;
    tm.tm_isdst = -1;
    mk = mui_markup(text);
    add_row(w, ROW_SEP, (double)mktime(&tm) * 1000, NULL, mk, 1);
    g_free(mk);
}

static const char *strip_ul(const char *s)
{
    static char b[64];
    char *o = b;
    for (; *s && o < b + sizeof b - 1; s++) if (*s != '_') *o++ = *s;
    *o = 0;
    if (o - b > 4 && !strcmp(o - 4, " ...")) o[-4] = 0;
    return b;
}

/* a format of the catalog with "%s" for the time and name, filled with
 * (escaped) markup */
static void append_fmt(GString *o, const char *fmt, const char *tbuf, const char *name, const char *body)
{
    char *t = g_markup_escape_text(tbuf, -1), *n = g_markup_escape_text(name, -1), *b = g_markup_escape_text(body ? body : "", -1);
    char *f = g_strdup(fmt), *mk, *res;
    /* %s in the MUI-coded format first, then markup: do it on escaped text
     * with codes kept, so codes and markup stay apart */
    res = g_strdup_printf(f, t, n, b);
    mk = mui_markup(res);
    /* mui_markup escaped the already escaped text once more: undo that */
    {
        GString *u = g_string_new(NULL);
        const char *p;
        for (p = mk; *p; p++) {
            if (!strncmp(p, "&amp;", 5)) { g_string_append_c(u, '&'); p += 4; }
            else g_string_append_c(u, *p);
        }
        g_string_append(o, u->str);
        g_string_free(u, TRUE);
    }
    g_free(t); g_free(n); g_free(b); g_free(f); g_free(mk); g_free(res);
}

/* one event as markup for the history (as format_event() on the Amiga) */
static char *format_event(const AmxEvent *e)
{
    const char *name = e->sender_name ? e->sender_name : e->sender ? e->sender : "?";
    const char *mt = e->msgtype ? e->msgtype : "";
    char tbuf[32] = "";
    GString *o = g_string_new(NULL);
    char *n;
    if (e->timestamp > 0) {
        time_t t = (time_t)(e->timestamp / 1000);
        struct tm tm;
        localtime_r(&t, &tm);
        strftime(tbuf, sizeof tbuf, "%H:%M ", &tm);
    }
    n = g_markup_escape_text(name, -1);
    switch (e->type) {
    case AMX_EV_MESSAGE: {
        char *rich = e->formatted && !e->media && !e->redacted ? amx_rich_from_html(e->formatted) : NULL;
        const char *body = e->redacted ? NULL : rich && rich[0] ? rich : e->body ? e->body : "";
        char *del = e->redacted ? plain(tr(MSG_MESSAGE_DELETED), 0) : NULL;
        g_string_append_printf(o, "<span size=\"smaller\">%s</span>", tbuf);
        if (e->mention && !e->own) g_string_prepend(o, "<b>@</b> ");
        if (del) g_string_append_printf(o, "<b>%s:</b> <i>%s</i>", n, del);
        else if (!strcmp(mt, "m.emote")) { g_string_append_printf(o, "<i>* %s ", n); append_rich(o, body); g_string_append(o, "</i>"); }
        else if (!strcmp(mt, "m.notice")) { g_string_append_printf(o, "<b>%s:</b> <i>", n); append_rich(o, body); g_string_append(o, "</i>"); }
        else if (!strcmp(mt, "m.location")) append_fmt(o, tr(MSG_LOCATION), "", name, body);
        else if (!strcmp(mt, "m.poll")) append_fmt(o, tr(MSG_POLL), "", name, body);
        else if (!strcmp(mt, "m.image") || !strcmp(mt, "m.file") || !strcmp(mt, "m.video") || !strcmp(mt, "m.audio")) {
            char *b = g_markup_escape_text(body, -1);
            g_string_append_printf(o, "<b>%s:</b> [%s: %s]", n,
                                   !strcmp(mt, "m.image") ? strip_ul(tr(MSG_PICTURE)) : !strcmp(mt, "m.video") ? "Video"
                                   : !strcmp(mt, "m.audio") ? "Audio" : tr(MSG_FILE), b);
            g_free(b);
        } else { g_string_append_printf(o, "<b>%s:</b> ", n); append_rich(o, body); }
        g_free(rich);
        g_free(del);
        break;
    }
    case AMX_EV_UNDECRYPTABLE:
        if (e->reason && !strcmp(e->reason, "UNKNOWN_MESSAGE_INDEX")) append_fmt(o, tr(MSG_ENCRYPTED_THE_KEY_ONLY_STARTS), tbuf, name, NULL);
        else if (!e->reason || !strcmp(e->reason, "no key")) append_fmt(o, tr(MSG_ENCRYPTED_NO_KEY_ON_THIS), tbuf, name, NULL);
        else append_fmt(o, tr(MSG_ENCRYPTED_NOT_READABLE), tbuf, name, e->reason);
        break;
    case AMX_EV_MEMBERSHIP: {
        const char *what = e->body ? e->body : "";
        char *who = g_markup_escape_text(e->sender_name && e->state_key && e->sender && !strcmp(e->sender, e->state_key)
                                         ? e->sender_name : e->state_key ? e->state_key : "", -1);
        char *w2 = plain(!strcmp(what, "join") ? tr(MSG_IS_IN_THE_ROOM) : !strcmp(what, "leave") ? tr(MSG_LEFT_THE_ROOM)
                         : !strcmp(what, "invite") ? tr(MSG_WAS_INVITED) : !strcmp(what, "ban") ? tr(MSG_WAS_BANNED) : what, 0);
        char *w3 = g_markup_escape_text(w2, -1);
        g_string_append_printf(o, "<span size=\"smaller\">%s</span><i>%s %s</i>", tbuf, who, w3);
        g_free(who); g_free(w2); g_free(w3);
        break;
    }
    default:
        g_string_free(o, TRUE);
        g_free(n);
        return NULL;
    }
    g_free(n);
    return g_string_free(o, FALSE);
}

static void note_newest(ChatWin *w, const AmxEvent *e)
{
    if (e->type != AMX_EV_MESSAGE || !e->event_id || e->timestamp < w->last_ts) return;
    w->last_ts = e->timestamp;
    g_free(w->last_event);
    w->last_event = g_strdup(e->event_id);
}

static void chat_event(const AmxEvent *e)
{
    ChatWin *w = chat_by_room(e->room_id);
    MsgRow *old;
    char *text;
    double ts;
    if (!w) return;
    if (e->type == AMX_EV_MESSAGE && e->thread_root) return;        /* threads: in their own window (later) */
    if (e->type != AMX_EV_MESSAGE && e->type != AMX_EV_UNDECRYPTABLE && e->type != AMX_EV_MEMBERSHIP) return;
    if (e->type == AMX_EV_MEMBERSHIP && e->history) return;          /* keep old history quiet */
    old = e->event_id ? g_hash_table_lookup(w->by_eid, e->event_id) : NULL;
    if (old && !(old->undec && e->type == AMX_EV_MESSAGE)) return;  /* seen (cache, then server) */
    if (!(text = format_event(e))) return;
    if (old) {                                                       /* the key came: readable now */
        gtk_label_set_markup(GTK_LABEL(old->label), text);
        g_free(old->plain);
        old->plain = g_strdup(gtk_label_get_text(GTK_LABEL(old->label)));
        old->undec = 0;
        g_free(text);
        note_newest(w, e);
        return;
    }
    ts = e->timestamp > 0 ? e->timestamp : w->last_ts > 0 ? w->last_ts : (double)time(NULL) * 1000;
    day_separator(w, ts);
    old = add_row(w, ROW_EVENT, ts, e->event_id, text, 0);
    old->undec = e->type == AMX_EV_UNDECRYPTABLE;
    old->own = e->own;
    old->undec_member = e->type == AMX_EV_MEMBERSHIP;
    g_free(text);
    if (e->type == AMX_EV_MESSAGE) w->n_msgs++;
    note_newest(w, e);
}

/* the "new messages" mark above the first unread message (unread_open
 * messages of others from the end), shown at the top of the view; with more
 * unread than loaded it goes on top, and the status line says so */
static void mark_first_unread(ChatWin *w)
{
    GList *sorted = NULL, *l;
    GList *ch = gtk_container_get_children(GTK_CONTAINER(w->list));
    int left = w->unread_open;
    MsgRow *first = NULL;
    char *mk;
    w->new_marked = 1;
    /* the children come in list order (sorted): reversed, newest first */
    for (l = ch; l; l = l->next) sorted = g_list_prepend(sorted, g_object_get_data(l->data, "msg"));
    g_list_free(ch);
    for (l = sorted; l && left > 0; l = l->next) {
        MsgRow *m = l->data;
        if (m->kind == ROW_EVENT && !m->own && m->eid && !m->undec_member) { first = m; left--; }
    }
    g_list_free(sorted);
    if (!first) return;
    if (left > 0 && !w->at_start) snprintf(w->err, sizeof w->err, "%s", tr(MSG_MORE_UNREAD_MESSAGES_THE_UP));
    mk = mui_markup(tr(MSG_NEW_MESSAGES));
    w->jump = add_row(w, ROW_NEW, first->ts, NULL, mk, 1);
    g_free(mk);
    w->stick = 0;
}

static void update_status(ChatWin *w)
{
    char t[340], *mk;
    const Room *r = room_by_id(w->room_id);
    if (w->loading) snprintf(t, sizeof t, "%s", w->loading_older ? tr(MSG_LOADING_OLDER_MESSAGES) : tr(MSG_LOADING_HISTORY));
    else if (w->sending) snprintf(t, sizeof t, w->sending > 1 ? tr(MSG_SENDING_MESSAGES) : tr(MSG_SENDING), w->sending);
    else if (w->err[0]) snprintf(t, sizeof t, "\33b%s", w->err);
    else snprintf(t, sizeof t, "%s", !r ? "" : r->encrypted ? tr(MSG_END_TO_END_ENCRYPTED) : tr(MSG_NOT_ENCRYPTED));
    gtk_label_set_markup(GTK_LABEL(w->busy), mk = mui_markup(t));
    g_free(mk);
    gtk_widget_set_tooltip_text(w->busy, w->err[0] ? w->err : NULL);
}

/* once per round: open chat windows are read up to their newest message */
static void send_read_markers(void)
{
    ChatWin *w;
    for (w = chats; w; w = w->next) {
        Room *r = room_by_id(w->room_id);
        if (!w->last_event || w->loading) continue;
        if (w->marked && !strcmp(w->marked, w->last_event) && !(r && r->unread)) continue;
        if (w->marked && !strcmp(w->marked, w->last_event)) continue;
        amx_async_mark_read(A, w->room_id, w->last_event, TAG_READ);
        g_free(w->marked);
        w->marked = g_strdup(w->last_event);
    }
}

/* the view: following the newest line while it is at the bottom; while
 * older messages come in on top, what is on screen stays where it is */
static void adj_changed(GtkAdjustment *a, gpointer d)
{
    ChatWin *w = d;
    double up = gtk_adjustment_get_upper(a), pg = gtk_adjustment_get_page_size(a);
    int x = 0, y = 0;
    if (w->jump && gtk_widget_translate_coordinates(w->jump->row, w->list, 0, 0, &x, &y) && y >= 0) {
        gtk_adjustment_set_value(a, y > 8 ? y - 8 : 0);
        w->jump = NULL;
    } else if (w->stick) gtk_adjustment_set_value(a, up - pg);
    else if (w->old_upper > 0 && up > w->old_upper && w->loading_older)
        gtk_adjustment_set_value(a, gtk_adjustment_get_value(a) + up - w->old_upper);
    w->old_upper = up;
}

static void adj_value(GtkAdjustment *a, gpointer d)
{
    ChatWin *w = d;
    w->stick = gtk_adjustment_get_value(a) >= gtk_adjustment_get_upper(a) - gtk_adjustment_get_page_size(a) - 8;
}

static void load_older(GtkWidget *b, gpointer d)
{
    ChatWin *w = d;
    (void)b;
    if (w->loading || w->at_start) return;
    w->loading = w->loading_older = 1;
    w->older_tries = 0;
    w->older_msgs = w->n_msgs;
    w->stick = 0;
    gtk_widget_set_sensitive(w->older, FALSE);
    amx_async_load_history(A, w->room_id, OLDER_PAGE, 0, TAG_HIST);
    update_status(w);
}

static void history_done(const AmxMsg *m)
{
    ChatWin *w = m->result ? chat_by_room(m->result) : NULL;
    char *f;
    if (!w) return;
    if (w->loading_older && !m->status && !m->at_start && w->n_msgs < w->older_msgs + OLDER_PAGE / 2
        && ++w->older_tries < 5) {
        /* the page was shown already (local history cache): the next one */
        amx_async_load_history(A, w->room_id, OLDER_PAGE, 0, TAG_HIST);
        return;
    }
    w->loading = 0;
    w->loading_older = 0;
    if (m->status) snprintf(w->err, sizeof w->err, f = plain(tr(MSG_HISTORY), 0), m->error ? m->error : tr(MSG_ERROR)), g_free(f);
    w->at_start = m->status == 0 && m->at_start;
    gtk_widget_set_sensitive(w->older, !w->at_start);
    gtk_widget_set_tooltip_text(w->older, f = plain(tr(w->at_start ? MSG_START_OF_THE_CHAT_NO : MSG_LOAD_20_OLDER_MESSAGES), 0));
    g_free(f);
    update_status(w);
    if (!m->status && w->unread_open > 0 && !w->new_marked) mark_first_unread(w);
}

static void send_clicked(GtkWidget *b, gpointer d)
{
    ChatWin *w = d;
    const char *t = gtk_entry_get_text(GTK_ENTRY(w->entry));
    AmxOutMsg om;
    char *html;
    (void)b;
    if (!*t || !A) return;
    memset(&om, 0, sizeof om);
    html = md_to_html(t);
    om.msgtype = "m.text";
    om.body = t;
    om.html = html;
    amx_async_send_message(A, w->room_id, &om, TAG_SEND);
    g_free(NULL);
    free(html);
    g_queue_push_tail(&q_send, g_strdup(w->room_id));
    w->sending++;
    w->err[0] = 0;
    w->stick = 1;
    update_status(w);
    gtk_entry_set_text(GTK_ENTRY(w->entry), "");
    gtk_widget_grab_focus(w->entry);
}

static gboolean chat_delete(GtkWidget *win, GdkEvent *e, gpointer d)
{
    (void)win; (void)e;
    close_chat(d);
    return TRUE;
}

static void close_chat(ChatWin *w)
{
    ChatWin **pp;
    for (pp = &chats; *pp; pp = &(*pp)->next) if (*pp == w) { *pp = w->next; break; }
    g_signal_handlers_disconnect_by_data(w->adj, w);
    gtk_widget_destroy(w->win);
    g_hash_table_destroy(w->by_eid);
    g_hash_table_destroy(w->days);
    g_list_free_full(w->rows, msg_free);
    g_free(w->room_id); g_free(w->last_event); g_free(w->marked);
    g_free(w);
}

/* a small screen (a tablet): every window fills it, so the on-screen
 * keyboard (docked, shrinking the work area) cannot cover the input */
static int small_screen(void)
{
    GdkRectangle r;
    GdkMonitor *mon = gdk_display_get_primary_monitor(gdk_display_get_default());
    if (!mon) mon = gdk_display_get_monitor(gdk_display_get_default(), 0);
    if (!mon) return 0;
    gdk_monitor_get_workarea(mon, &r);
    return r.width <= 1024;
}

static GtkWidget *tool_button(const char *icon, int tip, GCallback cb, gpointer d)
{
    GtkWidget *b = gtk_button_new_from_icon_name(icon, GTK_ICON_SIZE_LARGE_TOOLBAR);
    char *t = plain(tr(tip), 0);
    gtk_widget_set_tooltip_text(b, t);
    g_free(t);
    gtk_style_context_add_class(gtk_widget_get_style_context(b), "amx-tool");
    g_signal_connect(b, "clicked", cb, d);
    return b;
}

static void open_chat(const char *room_id)
{
    ChatWin *w = chat_by_room(room_id);
    Room *r = room_by_id(room_id);
    GtkWidget *box, *bar, *inp;
    char *t;
    if (w) { gtk_window_present(GTK_WINDOW(w->win)); return; }
    if (!r || r->invited) return;
    w = g_new0(ChatWin, 1);
    w->room_id = g_strdup(room_id);
    w->by_eid = g_hash_table_new(g_str_hash, g_str_equal);
    w->days = g_hash_table_new(NULL, NULL);
    w->stick = 1;
    w->unread_open = r->unread;
    w->win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(w->win), r->name);
    gtk_window_set_default_size(GTK_WINDOW(w->win), 520, 640);
    gtk_window_set_role(GTK_WINDOW(w->win), "chat");
    g_signal_connect(w->win, "delete-event", G_CALLBACK(chat_delete), w);
    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(w->win), box);

    /* the tool bar: older messages ... , the busy / encryption text */
    bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    g_object_set(bar, "margin", 4, NULL);
    w->older = tool_button("go-up", MSG_LOAD_20_OLDER_MESSAGES, G_CALLBACK(load_older), w);
    gtk_box_pack_start(GTK_BOX(bar), w->older, FALSE, FALSE, 0);
    w->busy = gtk_label_new("");
    gtk_label_set_ellipsize(GTK_LABEL(w->busy), PANGO_ELLIPSIZE_END);
    gtk_label_set_xalign(GTK_LABEL(w->busy), 1);
    gtk_box_pack_end(GTK_BOX(bar), w->busy, TRUE, TRUE, 4);
    gtk_box_pack_start(GTK_BOX(box), bar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);

    /* the history */
    w->scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(w->scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_kinetic_scrolling(GTK_SCROLLED_WINDOW(w->scroll), TRUE);
    w->list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(w->list), GTK_SELECTION_NONE);
    gtk_list_box_set_sort_func(GTK_LIST_BOX(w->list), msg_sort, NULL, NULL);
    gtk_style_context_add_class(gtk_widget_get_style_context(w->list), "amx-history");
    gtk_container_add(GTK_CONTAINER(w->scroll), w->list);
    w->adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(w->scroll));
    g_signal_connect(w->adj, "changed", G_CALLBACK(adj_changed), w);
    g_signal_connect(w->adj, "value-changed", G_CALLBACK(adj_value), w);
    gtk_box_pack_start(GTK_BOX(box), w->scroll, TRUE, TRUE, 0);

    /* the input, at the bottom edge (above a docked on-screen keyboard) */
    gtk_box_pack_start(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);
    inp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    g_object_set(inp, "margin", 4, NULL);
    w->entry = gtk_entry_new();
    gtk_entry_set_input_hints(GTK_ENTRY(w->entry), GTK_INPUT_HINT_SPELLCHECK | GTK_INPUT_HINT_EMOJI);
    gtk_style_context_add_class(gtk_widget_get_style_context(w->entry), "amx-input");
    g_signal_connect(w->entry, "activate", G_CALLBACK(send_clicked), w);
    w->send = gtk_button_new_with_mnemonic(t = plain(tr(MSG_SEND), 1));
    g_free(t);
    gtk_style_context_add_class(gtk_widget_get_style_context(w->send), "amx-tool");
    g_signal_connect(w->send, "clicked", G_CALLBACK(send_clicked), w);
    gtk_box_pack_start(GTK_BOX(inp), w->entry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(inp), w->send, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), inp, FALSE, FALSE, 0);

    w->next = chats;
    chats = w;
    if (small_screen()) gtk_window_maximize(GTK_WINDOW(w->win));
    gtk_widget_show_all(w->win);
    gtk_widget_grab_focus(w->entry);
    w->loading = 1;
    gtk_widget_set_sensitive(w->older, FALSE);
    update_status(w);
    amx_async_load_history(A, room_id, FIRST_PAGE, 1, TAG_HIST);
}

/* -------------------------------------------------------------- results */

static void handle_result(const AmxMsg *m)
{
    char *f;
    switch (m->tag) {
    case TAG_LOGIN:
        if (m->status) {
            set_status(tr(MSG_LOGIN_FAILED), NULL, NULL);
            show_login(m->error);
            return;
        }
        g_free(my_user);
        my_user = g_strdup(m->result);
        verified = m->verified;
        save_prefs();
        gtk_widget_hide(win_login);
        set_status(tr(MSG_CONNECTING_AS), my_user, NULL);
        break;
    case TAG_LOGOUT:
        g_free(my_user); my_user = NULL;
        verified = online = 0;
        while (chats) close_chat(chats);
        {
            AmxMsg empty;
            memset(&empty, 0, sizeof empty);
            update_rooms(&empty);
        }
        set_status(tr(MSG_LOGGED_OUT), NULL, NULL);
        show_login(NULL);
        break;
    case TAG_UNLOCK:
        gtk_widget_set_sensitive(b_unlock, TRUE);
        if (m->status) {
            gtk_label_set_text(GTK_LABEL(txt_unlock), f = plain(m->error && strstr(m->error, "wrong")
                               ? tr(MSG_WRONG_PASSWORD) : (m->error ? m->error : tr(MSG_ERROR)), 0));
            g_free(f);
            break;
        }
        gtk_widget_hide(win_unlock);
        login_now(cfg_user, pending_password);
        if (pending_password) { memset(pending_password, 0, strlen(pending_password)); g_free(pending_password); }
        pending_password = NULL;
        break;
    case TAG_SEND: {
        char *room = g_queue_pop_head(&q_send);
        ChatWin *w = room ? chat_by_room(room) : NULL;
        if (w) {
            if (w->sending) w->sending--;
            if (m->status) snprintf(w->err, sizeof w->err, f = plain(tr(MSG_SENDING_FAILED), 0), m->error ? m->error : ""), g_free(f);
            update_status(w);
        }
        g_free(room);
        break;
    }
    case TAG_HIST:
        history_done(m);
        break;
    case TAG_ACCEPT:
        if (m->status) {
            request(win_main, "Amatrix", tr(MSG_OK), m->error ? m->error : tr(MSG_ERROR));
            g_free(pending_open); pending_open = NULL;
        }
        break;
    default:
        break;
    }
}

static gboolean net_ready(gint fd, GIOCondition cond, gpointer data)
{
    AmxMsg *m;
    ChatWin *w;
    (void)fd; (void)cond; (void)data;
    while (A && (m = amx_async_get(A)) != NULL) {
        switch (m->type) {
        case AMX_MSG_EVENT:
            if (m->ev.type != AMX_EV_TYPING && m->ev.type != AMX_EV_RECEIPT && !m->ev.lookup) chat_event(&m->ev);
            break;
        case AMX_MSG_ROOMS:  update_rooms(m); break;
        case AMX_MSG_RESULT: handle_result(m); break;
        case AMX_MSG_STATE:
            online = m->online;
            if (m->online) set_online();
            else set_status(tr(MSG_OFFLINE), m->error, NULL);
            break;
        }
        amx_async_msg_free(m);
    }
    if (A && my_user) send_read_markers();
    for (w = chats; w; w = w->next) update_status(w);
    return G_SOURCE_CONTINUE;
}

/* -------------------------------------------------------------- windows */

static void menu_item(GtkWidget *menu, int id, GCallback cb)
{
    char *t = plain(tr(id), 1);
    GtkWidget *it = gtk_menu_item_new_with_mnemonic(t);
    g_free(t);
    g_signal_connect_swapped(it, "activate", cb, NULL);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
}

static void quit_app(void) { gtk_main_quit(); }

static void build_main(void)
{
    GtkWidget *box, *bar, *m, *top, *sc;
    win_main = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(win_main), "Amatrix");
    gtk_window_set_default_size(GTK_WINDOW(win_main), 420, 640);
    gtk_window_set_role(GTK_WINDOW(win_main), "rooms");
    g_signal_connect(win_main, "destroy", G_CALLBACK(gtk_main_quit), NULL);
    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(win_main), box);

    bar = gtk_menu_bar_new();
    m = gtk_menu_new();
    top = gtk_menu_item_new_with_label("Amatrix");
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(top), m);
    menu_item(m, MSG_LOG_OUT, G_CALLBACK(do_logout));
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    menu_item(m, MSG_QUIT, G_CALLBACK(quit_app));
    gtk_menu_shell_append(GTK_MENU_SHELL(bar), top);
    gtk_box_pack_start(GTK_BOX(box), bar, FALSE, FALSE, 0);

    sc = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    lst_rooms = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(lst_rooms), GTK_SELECTION_SINGLE);
    gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(lst_rooms), TRUE);
    gtk_list_box_set_sort_func(GTK_LIST_BOX(lst_rooms), room_sort, NULL, NULL);
    g_signal_connect(lst_rooms, "row-activated", G_CALLBACK(room_row_activated), NULL);
    gtk_container_add(GTK_CONTAINER(sc), lst_rooms);
    gtk_box_pack_start(GTK_BOX(box), sc, TRUE, TRUE, 0);

    gtk_box_pack_start(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);
    txt_status = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(txt_status), 0);
    gtk_label_set_ellipsize(GTK_LABEL(txt_status), PANGO_ELLIPSIZE_END);
    g_object_set(txt_status, "margin", 6, NULL);
    gtk_box_pack_start(GTK_BOX(box), txt_status, FALSE, FALSE, 0);
    room_rows = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    if (small_screen()) gtk_window_maximize(GTK_WINDOW(win_main));
    gtk_widget_show_all(win_main);
}

static GtkWidget *form_label(int id)
{
    char *t = plain(tr(id), 0);
    GtkWidget *l = gtk_label_new(t);
    g_free(t);
    gtk_label_set_xalign(GTK_LABEL(l), 1);
    return l;
}

static gboolean hide_on_delete(GtkWidget *w, GdkEvent *e, gpointer d)
{
    (void)e; (void)d;
    gtk_widget_hide(w);
    return TRUE;
}

static void build_login(void)
{
    GtkWidget *box, *g;
    char *t;
    win_login = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(win_login), t = plain(tr(MSG_AMATRIX_LOG_IN), 0));
    g_free(t);
    gtk_window_set_transient_for(GTK_WINDOW(win_login), GTK_WINDOW(win_main));
    gtk_window_set_position(GTK_WINDOW(win_login), GTK_WIN_POS_CENTER_ON_PARENT);
    gtk_window_set_default_size(GTK_WINDOW(win_login), 420, -1);
    g_signal_connect(win_login, "delete-event", G_CALLBACK(hide_on_delete), NULL);
    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    g_object_set(box, "margin", 12, NULL);
    gtk_container_add(GTK_CONTAINER(win_login), box);
    g = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(g), 8);
    gtk_grid_set_column_spacing(GTK_GRID(g), 8);
    str_server = gtk_entry_new();
    str_user = gtk_entry_new();
    str_pass = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(str_pass), FALSE);
    gtk_entry_set_input_purpose(GTK_ENTRY(str_pass), GTK_INPUT_PURPOSE_PASSWORD);
    gtk_entry_set_input_purpose(GTK_ENTRY(str_server), GTK_INPUT_PURPOSE_URL);
    gtk_widget_set_hexpand(str_server, TRUE);
    gtk_grid_attach(GTK_GRID(g), form_label(MSG_SERVER), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(g), str_server, 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(g), form_label(MSG_USER), 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(g), str_user, 1, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(g), form_label(MSG_PASSWORD), 0, 2, 1, 1);
    gtk_grid_attach(GTK_GRID(g), str_pass, 1, 2, 1, 1);
    gtk_box_pack_start(GTK_BOX(box), g, FALSE, FALSE, 0);
    txt_login = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(txt_login), TRUE);
    gtk_box_pack_start(GTK_BOX(box), txt_login, FALSE, FALSE, 0);
    b_login = gtk_button_new_with_mnemonic(t = plain(tr(MSG_LOG_IN), 1));
    g_free(t);
    gtk_style_context_add_class(gtk_widget_get_style_context(b_login), "amx-tool");
    gtk_box_pack_start(GTK_BOX(box), b_login, FALSE, FALSE, 0);
    g_signal_connect(b_login, "clicked", G_CALLBACK(login_clicked), NULL);
    g_signal_connect(str_pass, "activate", G_CALLBACK(login_clicked), NULL);
    g_signal_connect_swapped(str_server, "activate", G_CALLBACK(gtk_widget_grab_focus), str_user);
    g_signal_connect_swapped(str_user, "activate", G_CALLBACK(gtk_widget_grab_focus), str_pass);

    /* the passphrase of a protected store */
    win_unlock = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(win_unlock), t = plain(tr(MSG_PASSWORD_FOR_AMATRIX_DATA), 0));
    g_free(t);
    gtk_window_set_transient_for(GTK_WINDOW(win_unlock), GTK_WINDOW(win_main));
    gtk_window_set_position(GTK_WINDOW(win_unlock), GTK_WIN_POS_CENTER_ON_PARENT);
    g_signal_connect(win_unlock, "delete-event", G_CALLBACK(hide_on_delete), NULL);
    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    g_object_set(box, "margin", 12, NULL);
    gtk_container_add(GTK_CONTAINER(win_unlock), box);
    gtk_box_pack_start(GTK_BOX(box), form_label(MSG_PASSWORD), FALSE, FALSE, 0);
    str_unlock = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(str_unlock), FALSE);
    gtk_entry_set_input_purpose(GTK_ENTRY(str_unlock), GTK_INPUT_PURPOSE_PASSWORD);
    gtk_box_pack_start(GTK_BOX(box), str_unlock, FALSE, FALSE, 0);
    txt_unlock = gtk_label_new("");
    gtk_box_pack_start(GTK_BOX(box), txt_unlock, FALSE, FALSE, 0);
    b_unlock = gtk_button_new_with_mnemonic(t = plain(tr(MSG_UNLOCK), 1));
    g_free(t);
    gtk_style_context_add_class(gtk_widget_get_style_context(b_unlock), "amx-tool");
    gtk_box_pack_start(GTK_BOX(box), b_unlock, FALSE, FALSE, 0);
    g_signal_connect(b_unlock, "clicked", G_CALLBACK(unlock_clicked), NULL);
    g_signal_connect(str_unlock, "activate", G_CALLBACK(unlock_clicked), NULL);
}

/* sizes for fingers only; colours, frames and fonts stay the theme's */
static void finger_css(void)
{
    static const char css[] =
        ".amx-room { min-height: 56px; padding: 4px 10px; }\n"
        ".amx-msg { padding: 5px 8px; }\n"
        ".amx-sep { padding: 6px 8px; }\n"
        "button.amx-tool { min-height: 44px; min-width: 44px; }\n"
        "entry.amx-input { min-height: 44px; }\n"
        "menubar > menuitem { min-height: 36px; padding-left: 12px; padding-right: 12px; }\n"
        "menu menuitem { min-height: 40px; }\n";
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, css, -1, NULL);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(p);
}

/* -------------------------------------------------------------- test control */

#include "testctl.c"

int main(int argc, char **argv)
{
    setlocale(LC_ALL, "");
    gtk_init(&argc, &argv);
    init_language();
    dir_config = g_build_filename(g_get_user_config_dir(), "amatrix", NULL);
    dir_data = g_build_filename(g_get_user_data_dir(), "amatrix", NULL);
    finger_css();
    load_prefs();
    build_main();
    build_login();
    test_init();
    if (cfg_server && cfg_user) do_login(cfg_server, cfg_user, NULL);
    else show_login(NULL);
    gtk_main();
    while (chats) close_chat(chats);
    if (net_watch) g_source_remove(net_watch);
    if (A) amx_async_free(A);
    return 0;
}
