/* dialogs.c - every window of the GTK client besides the room list and the
 * chats: login, passphrase, new chat/room, directory, invite, room settings
 * and members, profile, sessions, account, search, spaces, polls, forward,
 * edit history, security key, settings; and the requesters.
 */
#include "app.h"
#include <time.h>

int test_answer = -1;

/* ---------------------------------------------------------------- requesters */

GtkWidget *active_window(void)
{
    GList *tl = gtk_window_list_toplevels(), *l;
    GtkWidget *w = win_main;
    for (l = tl; l; l = l->next)
        if (gtk_window_is_active(l->data) && gtk_widget_get_visible(l->data) && !GTK_IS_DIALOG(l->data)) w = l->data;
    g_list_free(tl);
    return w;
}

/* a small screen (a tablet): windows fill it, so a docked on-screen keyboard
 * (which shrinks the work area) cannot cover an input */
int small_screen(void)
{
    GdkRectangle r;
    GdkDisplay *d = gdk_display_get_default();
    GdkMonitor *mon = gdk_display_get_primary_monitor(d);
    if (!mon) mon = gdk_display_get_monitor(d, 0);
    if (!mon) return 0;
    gdk_monitor_get_geometry(mon, &r);
    return r.width <= 1024;
}

GtkWidget *finger_button(const char *coded_label)
{
    char *t = plain(coded_label, 1);
    GtkWidget *b = gtk_button_new_with_mnemonic(t);
    g_free(t);
    gtk_style_context_add_class(gtk_widget_get_style_context(b), "amx-finger");
    return b;
}

/* a requester with the buttons of a MUI one ("*_Yes|_No") */
static GtkWidget *requester(GtkWidget *parent, const char *title, const char *buttons, const char *coded)
{
    GtkWidget *d = gtk_dialog_new(), *area = gtk_dialog_get_content_area(GTK_DIALOG(d)), *l = gtk_label_new(NULL);
    char **b = g_strsplit(buttons, "|", 0), *t = plain(title, 0);
    int n = (int)g_strv_length(b), i;
    gtk_window_set_title(GTK_WINDOW(d), t);
    g_free(t);
    if (parent && gtk_widget_get_visible(parent)) gtk_window_set_transient_for(GTK_WINDOW(d), GTK_WINDOW(parent));
    gtk_window_set_position(GTK_WINDOW(d), GTK_WIN_POS_CENTER_ON_PARENT);
    label_coded(l, coded);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(l), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(l), 64);
    gtk_label_set_selectable(GTK_LABEL(l), FALSE);
    g_object_set(l, "margin", 18, NULL);
    gtk_container_add(GTK_CONTAINER(area), l);
    for (i = 0; i < n; i++) {
        GtkWidget *w = finger_button(b[i]);
        gtk_widget_set_can_default(w, TRUE);
        gtk_dialog_add_action_widget(GTK_DIALOG(d), w, i == n - 1 ? 0 : i + 1);
        if (b[i][0] == '*') gtk_dialog_set_default_response(GTK_DIALOG(d), i == n - 1 ? 0 : i + 1);
    }
    g_strfreev(b);
    gtk_widget_show_all(d);
    return d;
}

/* asks and waits (the program goes on meanwhile: rooms and chat windows may
 * be gone afterwards!); 1, 2, ... from the left, the last button is 0 */
int request(GtkWidget *parent, const char *title, const char *buttons, const char *coded)
{
    GtkWidget *d;
    int r;
    if (test_answer >= 0) { r = test_answer; test_answer = -1; return r; }
    d = requester(parent, title, buttons, coded);
    gtk_window_set_modal(GTK_WINDOW(d), TRUE);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    return r < 0 ? 0 : r;
}

/* tells something, does not wait */
void notice(GtkWidget *parent, const char *title, const char *coded)
{
    GtkWidget *d = requester(parent, title, tr(MSG_OK), coded);
    reg("notice", d);
    g_signal_connect(d, "response", G_CALLBACK(gtk_widget_destroy), NULL);
}

static char *last_dir;

static GtkWidget *file_dialog(GtkWidget *parent, const char *title, GtkFileChooserAction a, int yes)
{
    char *no = plain(tr(MSG_CANCEL), 1), *y = plain(tr(yes), 1), *t = plain(title, 0);
    GtkWidget *d = gtk_file_chooser_dialog_new(t, GTK_WINDOW(parent), a, no, GTK_RESPONSE_CANCEL, y, GTK_RESPONSE_ACCEPT, NULL);
    g_free(no); g_free(y); g_free(t);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    if (!last_dir) {
        const char *dl = g_get_user_special_dir(a == GTK_FILE_CHOOSER_ACTION_SAVE ? G_USER_DIRECTORY_DOWNLOAD : G_USER_DIRECTORY_PICTURES);
        last_dir = g_strdup(dl && g_file_test(dl, G_FILE_TEST_IS_DIR) ? dl : g_get_home_dir());
    }
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), last_dir);
    if (small_screen()) {                             /* it remembers its size and may be wider than the screen */
        gtk_window_set_type_hint(GTK_WINDOW(d), GDK_WINDOW_TYPE_HINT_NORMAL);
        gtk_window_maximize(GTK_WINDOW(d));
    }
    return d;
}

static void keep_dir(GtkWidget *d)
{
    char *f = gtk_file_chooser_get_current_folder(GTK_FILE_CHOOSER(d));
    if (f) { g_free(last_dir); last_dir = f; }
}

static void picture_preview(GtkFileChooser *c, gpointer img)
{
    char *f = gtk_file_chooser_get_preview_filename(c);
    GdkPixbuf *p = f && g_file_test(f, G_FILE_TEST_IS_REGULAR) ? gdk_pixbuf_new_from_file_at_size(f, 200, 200, NULL) : NULL;
    gtk_image_set_from_pixbuf(GTK_IMAGE(img), p);
    gtk_file_chooser_set_preview_widget_active(c, p != NULL);
    if (p) g_object_unref(p);
    g_free(f);
}

static void with_preview(GtkWidget *d)
{
    GtkWidget *img = gtk_image_new();
    gtk_file_chooser_set_preview_widget(GTK_FILE_CHOOSER(d), img);
    g_signal_connect(d, "update-preview", G_CALLBACK(picture_preview), img);
}

/* save_name: a file to write, else one to open; g_free, NULL if cancelled */
char *pick_file(GtkWidget *parent, const char *title, const char *save_name)
{
    GtkWidget *d = file_dialog(parent, title, save_name ? GTK_FILE_CHOOSER_ACTION_SAVE : GTK_FILE_CHOOSER_ACTION_OPEN, save_name ? MSG_SAVE : MSG_OK);
    char *r = NULL;
    if (save_name) {
        gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(d), TRUE);
        gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(d), save_name);
    } else with_preview(d);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) { r = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d)); keep_dir(d); }
    gtk_widget_destroy(d);
    return r;
}

GSList *pick_files(GtkWidget *parent, const char *title)
{
    GtkWidget *d = file_dialog(parent, title, GTK_FILE_CHOOSER_ACTION_OPEN, MSG_SEND);
    GSList *r = NULL;
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(d), TRUE);
    with_preview(d);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) { r = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(d)); keep_dir(d); }
    gtk_widget_destroy(d);
    return r;
}

/* ---------------------------------------------------------------- building blocks */

static GSList *windows;                               /* all dialog windows */

static gboolean win_hide(GtkWidget *w, GdkEvent *e, gpointer d)
{
    (void)e; (void)d;
    gtk_widget_hide(w);
    return TRUE;
}

static gboolean win_key(GtkWidget *w, GdkEventKey *k, gpointer d)
{
    (void)d;
    if (k->keyval != GDK_KEY_Escape) return FALSE;
    gtk_window_close(GTK_WINDOW(w));
    return TRUE;
}

/* a window that is hidden, not destroyed, when closed; big: fills a small screen */
static GtkWidget *new_window(const char *name, const char *title, int w, int h, int big, GtkWidget **box)
{
    GtkWidget *win = reg(name, gtk_window_new(GTK_WINDOW_TOPLEVEL)), *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    char *t = plain(title, 0);
    gtk_window_set_title(GTK_WINDOW(win), t);
    g_free(t);
    gtk_window_set_default_size(GTK_WINDOW(win), w, h);
    gtk_window_set_role(GTK_WINDOW(win), name);
    gtk_style_context_add_class(gtk_widget_get_style_context(win), "amx-dlg");
    if (big && small_screen()) gtk_window_maximize(GTK_WINDOW(win));
    g_object_set_data(G_OBJECT(win), "big", GINT_TO_POINTER(big));
    g_object_set(b, "margin", 10, NULL);
    gtk_container_add(GTK_CONTAINER(win), b);
    g_signal_connect(win, "delete-event", G_CALLBACK(win_hide), NULL);
    g_signal_connect(win, "key-press-event", G_CALLBACK(win_key), NULL);
    windows = g_slist_prepend(windows, win);
    window_to_tray(win);
    *box = b;
    return win;
}

void show_window(GtkWidget *win)
{
    GtkWidget *over;
    uniconify();
    window_forget(win);
    over = active_window();
    if (over == win) over = win_main;
    gtk_widget_show_all(gtk_bin_get_child(GTK_BIN(win)));
    if (!gtk_widget_get_visible(win)) {
        gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(over));
        if (small_screen() && !g_object_get_data(G_OBJECT(win), "big")) {     /* at the top: room for the keyboard below */
            GdkRectangle r;
            GtkRequisition q;
            GdkMonitor *m = gdk_display_get_monitor(gdk_display_get_default(), 0);
            int w;
            gdk_monitor_get_workarea(m, &r);
            gtk_window_get_default_size(GTK_WINDOW(win), &w, NULL);
            gtk_widget_get_preferred_size(win, NULL, &q);
            if (q.width > w) w = q.width;
            gtk_window_move(GTK_WINDOW(win), r.x + MAX(0, (r.width - w) / 2), r.y + 40);
        } else gtk_window_set_position(GTK_WINDOW(win), GTK_WIN_POS_CENTER_ON_PARENT);
    }
    gtk_window_present(GTK_WINDOW(win));
}

void hide_dialogs(void)
{
    GSList *l;
    for (l = windows; l; l = l->next) { window_forget(l->data); gtk_widget_hide(l->data); }
}

static GtkWidget *put(GtkWidget *box, GtkWidget *w, int expand)
{
    gtk_box_pack_start(GTK_BOX(box), w, expand, TRUE, 0);
    return w;
}

static GtkWidget *hbox(GtkWidget *box, int same)
{
    GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_set_homogeneous(GTK_BOX(h), same);
    return put(box, h, 0);
}

static GtkWidget *text(GtkWidget *box, const char *coded)
{
    GtkWidget *l = gtk_label_new(NULL);
    label_coded(l, coded);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_xalign(GTK_LABEL(l), 0);
    return put(box, l, 0);
}

static GtkWidget *button(GtkWidget *box, const char *name, int label, GCallback cb)
{
    GtkWidget *b = reg(name, finger_button(tr(label)));
    g_signal_connect(b, "clicked", cb, NULL);
    return put(box, b, 1);
}

static GtkWidget *entry(const char *name, int secret)
{
    GtkWidget *e = reg(name, gtk_entry_new());
    gtk_widget_set_hexpand(e, TRUE);
    if (secret) { gtk_entry_set_visibility(GTK_ENTRY(e), FALSE); gtk_entry_set_input_purpose(GTK_ENTRY(e), GTK_INPUT_PURPOSE_PASSWORD); }
    return e;
}

static GtkWidget *grid(GtkWidget *box)
{
    GtkWidget *g = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(g), 6);
    gtk_grid_set_column_spacing(GTK_GRID(g), 8);
    g_object_set_data(G_OBJECT(g), "row", GINT_TO_POINTER(0));
    return put(box, g, 0);
}

static GtkWidget *row(GtkWidget *g, const char *label, GtkWidget *w)
{
    int r = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(g), "row"));
    char *t = plain(label, 0);
    GtkWidget *l = gtk_label_new(t);
    g_free(t);
    gtk_label_set_xalign(GTK_LABEL(l), 1);
    gtk_grid_attach(GTK_GRID(g), l, 0, r, 1, 1);
    gtk_grid_attach(GTK_GRID(g), w, 1, r, 1, 1);
    g_object_set_data(G_OBJECT(g), "row", GINT_TO_POINTER(r + 1));
    return w;
}

static GtkWidget *check(GtkWidget *box, const char *name, int label)
{
    char *t = plain(tr(label), 0);
    GtkWidget *c = reg(name, gtk_check_button_new_with_label(t));
    g_free(t);
    return put(box, c, 0);
}

static GtkWidget *cycle(const char *name, const int *ids)
{
    GtkWidget *c = reg(name, gtk_combo_box_text_new());
    for (; *ids >= 0; ids++) gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(c), tr(*ids));
    gtk_combo_box_set_active(GTK_COMBO_BOX(c), 0);
    gtk_widget_set_hexpand(c, TRUE);
    return c;
}

static GtkWidget *frame(GtkWidget *box, int label, int expand)
{
    GtkWidget *f = gtk_frame_new(tr(label)), *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    g_object_set(b, "margin", 8, NULL);
    gtk_container_add(GTK_CONTAINER(f), b);
    put(box, f, expand);
    return b;
}

static const char *get(GtkWidget *e) { return gtk_entry_get_text(GTK_ENTRY(e)); }
static void setx(GtkWidget *e, const char *t) { gtk_entry_set_text(GTK_ENTRY(e), t ? t : ""); }
static int on(GtkWidget *c) { return gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(c)) != 0; }
static void check_set(GtkWidget *c, int v) { gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c), v != 0); }
static int cyc(GtkWidget *c) { return gtk_combo_box_get_active(GTK_COMBO_BOX(c)); }
static void cyc_set(GtkWidget *c, int v) { gtk_combo_box_set_active(GTK_COMBO_BOX(c), v); }

static void take_secret(GtkWidget *e, char **to)      /* a typed password, wiped from the input */
{
    *to = g_strdup(get(e));
    setx(e, "");
}

static void wipe(char *s) { if (s) { memset(s, 0, strlen(s)); g_free(s); } }

/* a table: columns of markup, and which entry a line stands for */
static GtkWidget *table(GtkWidget *box, const char *name, int n, const int *titles, int height, GCallback opened)
{
    GType t[8];
    GtkListStore *s;
    GtkWidget *tv, *sc = gtk_scrolled_window_new(NULL, NULL);
    int i;
    for (i = 0; i < n; i++) t[i] = G_TYPE_STRING;
    t[n] = G_TYPE_INT;
    s = gtk_list_store_newv(n + 1, t);
    tv = reg(name, gtk_tree_view_new_with_model(GTK_TREE_MODEL(s)));
    g_object_unref(s);
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(tv), titles != NULL);
    for (i = 0; i < n; i++) {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(titles && titles[i] >= 0 ? tr(titles[i]) : "", r, "markup", i, NULL);
        g_object_set(r, "ypad", 10, "ellipsize", i == n - 1 && n > 1 ? PANGO_ELLIPSIZE_END : PANGO_ELLIPSIZE_NONE, NULL);
        if (n == 1) g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
        gtk_tree_view_column_set_resizable(c, TRUE);
        gtk_tree_view_column_set_expand(c, i == n - 1);
        gtk_tree_view_append_column(GTK_TREE_VIEW(tv), c);
    }
    g_object_set_data(G_OBJECT(tv), "cols", GINT_TO_POINTER(n));
    gtk_tree_view_set_enable_search(GTK_TREE_VIEW(tv), FALSE);
    if (opened) g_signal_connect(tv, "row-activated", opened, NULL);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sc), GTK_SHADOW_IN);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sc), height);
    gtk_container_add(GTK_CONTAINER(sc), tv);
    put(box, sc, 1);
    return tv;
}

static void table_clear(GtkWidget *tv) { gtk_list_store_clear(GTK_LIST_STORE(gtk_tree_view_get_model(GTK_TREE_VIEW(tv)))); }

/* cells: coded texts, taken over (g_free) */
static void table_add(GtkWidget *tv, int idx, char *const *cells)
{
    GtkListStore *s = GTK_LIST_STORE(gtk_tree_view_get_model(GTK_TREE_VIEW(tv)));
    int n = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(tv), "cols")), i;
    GtkTreeIter it;
    gtk_list_store_append(s, &it);
    for (i = 0; i < n; i++) {
        char *m = coded_markup(cells[i], NULL), *p;
        for (p = m; *p; p++) if (*p == '\n') *p = ' ';
        gtk_list_store_set(s, &it, i, m, -1);
        g_free(m);
        g_free(cells[i]);
    }
    gtk_list_store_set(s, &it, n, idx, -1);
}

static int table_sel(GtkWidget *tv)
{
    GtkTreeModel *m;
    GtkTreeIter it;
    int i = -1;
    if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), &m, &it))
        gtk_tree_model_get(m, &it, GPOINTER_TO_INT(g_object_get_data(G_OBJECT(tv), "cols")), &i, -1);
    return i;
}

static void on_select(GtkWidget *tv, GCallback cb)
{
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(tv)), "changed", cb, NULL);
}

static char *did_not_work(const AmxMsg *m) { return fmt(tr(MSG_THAT_DID_NOT_WORK), m->error ? m->error : ""); }

static void say(GtkWidget *l, char *coded)            /* a window's status line; takes the text */
{
    label_coded(l, coded);
    g_object_set_data_full(G_OBJECT(l), "coded", coded, g_free);
}
static void sayc(GtkWidget *l, const char *coded) { say(l, g_strdup(coded ? coded : "")); }

/* ---------------------------------------------------------------- login, passphrase of the store */

static GtkWidget *win_login, *str_server, *str_user, *str_pass, *txt_login, *b_login;
static GtkWidget *win_unlock, *str_unlock, *txt_unlock, *b_unlock;

void show_login(const char *msg)
{
    char *t = clean(msg);
    setx(str_server, cfg_server ? cfg_server : "https://");
    setx(str_user, cfg_user);
    setx(str_pass, "");
    say(txt_login, t);
    gtk_widget_set_sensitive(b_login, TRUE);
    show_window(win_login);
    gtk_widget_grab_focus(cfg_user ? str_pass : str_server);
    if (!cfg_user) gtk_editable_set_position(GTK_EDITABLE(str_server), -1);
}

static void login_clicked(void)
{
    const char *s = get(str_server), *u = get(str_user);
    char *srv, *usr, *pw;
    if (!*s || !*u || !strcmp(s, "https://")) { sayc(txt_login, tr(MSG_ENTER_SERVER_AND_USER)); return; }
    sayc(txt_login, tr(MSG_LOGGING_IN));
    gtk_widget_set_sensitive(b_login, FALSE);
    srv = g_strstrip(strstr(s, "://") ? g_strdup(s) : g_strconcat("https://", s, NULL));
    usr = g_strstrip(g_strdup(u));
    take_secret(str_pass, &pw);
    do_login(srv, usr, pw);
    g_free(srv); g_free(usr); wipe(pw);
}

void show_unlock(void)
{
    sayc(txt_unlock, "");
    gtk_widget_set_sensitive(b_unlock, TRUE);
    show_window(win_unlock);
    gtk_widget_grab_focus(str_unlock);
}

static void unlock_go(void)
{
    char *t;
    if (!A) return;
    take_secret(str_unlock, &t);
    amx_async_store_unlock(A, t, TAG_UNLOCK);
    wipe(t);
    sayc(txt_unlock, tr(MSG_CHECKING));
    gtk_widget_set_sensitive(b_unlock, FALSE);
}

static gboolean unlock_closed(GtkWidget *w, GdkEvent *e, gpointer d)     /* without it there is nothing to do */
{
    (void)w; (void)e; (void)d;
    gtk_main_quit();
    return TRUE;
}

static void build_login(void)
{
    GtkWidget *b, *g;
    win_login = new_window("login", tr(MSG_AMATRIX_LOG_IN), 480, -1, 0, &b);
    g = grid(b);
    str_server = row(g, tr(MSG_SERVER), entry("login.server", 0));
    str_user = row(g, tr(MSG_USER), entry("login.user", 0));
    str_pass = row(g, tr(MSG_PASSWORD), entry("login.password", 1));
    gtk_entry_set_input_purpose(GTK_ENTRY(str_server), GTK_INPUT_PURPOSE_URL);
    txt_login = reg("login.text", text(b, ""));
    b_login = button(b, "login.go", MSG_LOG_IN, G_CALLBACK(login_clicked));
    g_signal_connect(str_pass, "activate", G_CALLBACK(login_clicked), NULL);
    g_signal_connect_swapped(str_server, "activate", G_CALLBACK(gtk_widget_grab_focus), str_user);
    g_signal_connect_swapped(str_user, "activate", G_CALLBACK(gtk_widget_grab_focus), str_pass);

    win_unlock = new_window("unlock", tr(MSG_AMATRIX_PASSWORD), 480, -1, 0, &b);
    g_signal_handlers_disconnect_by_func(win_unlock, win_hide, NULL);
    g_signal_connect(win_unlock, "delete-event", G_CALLBACK(unlock_closed), NULL);
    text(b, tr(MSG_THE_AMATRIX_DATA_LOGIN_KEYS));
    str_unlock = put(b, entry("unlock.password", 1), 0);
    txt_unlock = reg("unlock.text", text(b, ""));
    b_unlock = button(b, "unlock.go", MSG_UNLOCK, G_CALLBACK(unlock_go));
    g_signal_connect(str_unlock, "activate", G_CALLBACK(unlock_go), NULL);
}

/* ---------------------------------------------------------------- new chat, new room, invite */

static GtkWidget *win_newchat, *str_chatuser, *win_newroom, *str_roomname, *chk_enc, *chk_pub, *chk_space;
static GtkWidget *win_invite, *txt_inviteroom, *str_inviteuser;
static char *invite_room;

static void newchat_go(void)
{
    if (!*get(str_chatuser) || !A) return;
    gtk_widget_hide(win_newchat);
    new_chat(get(str_chatuser));
}

static void newroom_go(void)
{
    if (!*get(str_roomname) || !A) return;
    new_room(get(str_roomname), on(chk_enc), on(chk_pub), on(chk_space));
    gtk_widget_hide(win_newroom);
}

void show_invite(const char *room_id)
{
    const Room *r = room_by_id(room_id);
    char *n = g_strdup(r ? r->name : room_id);
    g_free(invite_room);
    invite_room = g_strdup(room_id);
    say(txt_inviteroom, fmt(tr(MSG_INVITE_TO), n));
    g_free(n);
    setx(str_inviteuser, "");
    show_window(win_invite);
    gtk_widget_grab_focus(str_inviteuser);
}

static void invite_go(void)
{
    char *uid;
    if (!*get(str_inviteuser) || !invite_room || !A) return;
    uid = full_user_id(get(str_inviteuser));
    amx_async_invite(A, invite_room, uid, TAG_INVITE);
    note_invite(invite_room);
    set_status(fmt(tr(MSG_INVITING_2), uid));
    g_free(uid);
    gtk_widget_hide(win_invite);
}

static void build_new(void)
{
    GtkWidget *b, *g;
    win_newchat = new_window("newchat", tr(MSG_NEW_CHAT_3), 480, -1, 0, &b);
    text(b, tr(MSG_WITH_WHOM_E_G_NAME));
    str_chatuser = put(b, entry("newchat.user", 0), 0);
    button(b, "newchat.go", MSG_START_CHAT, G_CALLBACK(newchat_go));
    g_signal_connect(str_chatuser, "activate", G_CALLBACK(newchat_go), NULL);

    win_newroom = new_window("newroom", tr(MSG_NEW_ROOM_3), 480, -1, 0, &b);
    g = grid(b);
    str_roomname = row(g, tr(MSG_NAME_2), entry("newroom.name", 0));
    chk_enc = row(g, tr(MSG_ENCRYPTED), reg("newroom.encrypted", gtk_check_button_new()));
    chk_pub = row(g, tr(MSG_IN_THE_DIRECTORY), reg("newroom.public", gtk_check_button_new()));
    chk_space = row(g, tr(MSG_AS_A_SPACE), reg("newroom.space", gtk_check_button_new()));
    check_set(chk_enc, 1);
    button(b, "newroom.go", MSG_CRE_ATE_ROOM, G_CALLBACK(newroom_go));
    g_signal_connect(str_roomname, "activate", G_CALLBACK(newroom_go), NULL);

    win_invite = new_window("invite", tr(MSG_INVITE_2), 480, -1, 0, &b);
    txt_inviteroom = text(b, "");
    text(b, tr(MSG_WHOM_E_G_NAME_SERVER));
    str_inviteuser = put(b, entry("invite.user", 0), 0);
    button(b, "invite.go", MSG_INVITE_3, G_CALLBACK(invite_go));
    g_signal_connect(str_inviteuser, "activate", G_CALLBACK(invite_go), NULL);
}

/* ---------------------------------------------------------------- the room directory, previews */

typedef struct { char *id, *name; } Pub;
static GtkWidget *win_join, *str_search, *lst_pub, *txt_pubinfo, *b_preview;
static GPtrArray *pubs;

static void free_pub(gpointer p) { Pub *x = p; g_free(x->id); g_free(x->name); g_free(x); }
static Pub *pub_sel(void) { int i = table_sel(lst_pub); return i >= 0 && i < (int)pubs->len ? pubs->pdata[i] : NULL; }

static void join_go(void)
{
    Pub *p = pub_sel();
    const char *t = get(str_search);
    if (p) amx_async_join(A, p->id, TAG_JOIN);
    else if (*t == '#' || *t == '!') amx_async_join(A, t, TAG_JOIN);
    else return;
    set_status(g_strdup(tr(MSG_JOINING_ROOM)));
    gtk_widget_hide(win_join);
}

static void search_go(void)
{
    const char *s = get(str_search);
    if (*s == '#' || *s == '!') { gtk_tree_selection_unselect_all(gtk_tree_view_get_selection(GTK_TREE_VIEW(lst_pub))); join_go(); return; }
    amx_async_public_rooms(A, NULL, s, 50, TAG_SEARCH);
}

static void got_public(const AmxMsg *m)
{
    int i;
    table_clear(lst_pub);
    g_ptr_array_set_size(pubs, 0);
    if (m->status) { say(txt_pubinfo, clean(m->error)); return; }
    sayc(txt_pubinfo, "");
    for (i = 0; i < m->n; i++) {
        const AmxPublicRoom *p = &m->pub[i];
        Pub *x = g_new0(Pub, 1);
        char *c[3] = { clean(p->name ? p->name : p->room_id), g_strdup_printf("%d", p->members), clean(p->alias ? p->alias : p->room_id) };
        x->id = g_strdup(p->room_id);
        x->name = clean(p->name ? p->name : p->room_id);
        g_ptr_array_add(pubs, x);
        table_add(lst_pub, i, c);
    }
}

static void pub_selected(void)
{
    Pub *p = pub_sel();
    sayc(txt_pubinfo, p ? tr(MSG_LOADING) : "");
    gtk_widget_set_sensitive(b_preview, FALSE);
    if (p && A) amx_async_room_summary(A, p->id, TAG_SUMMARY);
}

static void got_summary(const AmxMsg *m)
{
    const AmxRoomSummary *x = m->summary;
    if (m->status || !x) say(txt_pubinfo, fmt("\33i%s", m->error ? m->error : ""));
    else {
        char *t = clean(x->topic);
        const char *jr = x->join_rule ? x->join_rule : "";
        say(txt_pubinfo, fmt(tr(MSG_DIR_INFO), *t ? "\33i" : "", t, *t ? "\33n\n" : "",
            x->is_space ? "Space" : tr(!strcmp(jr, "public") ? MSG_PUBLIC_LC : !strcmp(jr, "knock") ? MSG_ON_REQUEST : MSG_INVITATION_ONLY_LC),
            x->members, tr(x->world_readable ? MSG_HISTORY_READABLE_WITHOUT_JOINING : MSG_HISTORY_ONLY_AFTER_JOINING),
            x->joined ? tr(MSG_YOU_ARE_IN) : ""));
        g_free(t);
    }
    gtk_widget_set_sensitive(b_preview, !m->status && x && x->world_readable && !x->joined);
}

void open_preview(const char *room_id, const char *name)
{
    if (room_by_id(room_id)) open_chat(room_id);              /* joined after all */
    else open_chat_ex(room_id, NULL, name);
}

static void preview_go(void) { Pub *p = pub_sel(); if (p) open_preview(p->id, p->name); }

static void build_join(void)
{
    static const int t[] = { MSG_NAME, MSG_MEMBERS_2, MSG_ADDRESS };
    GtkWidget *b, *h;
    pubs = g_ptr_array_new_with_free_func(free_pub);
    win_join = new_window("join", tr(MSG_JOIN_ROOM_2), 640, 560, 1, &b);
    h = hbox(b, 0);
    str_search = put(h, entry("join.search", 0), 1);
    gtk_box_set_child_packing(GTK_BOX(h), button(h, "join.find", MSG_SEARCH, G_CALLBACK(search_go)), FALSE, TRUE, 0, GTK_PACK_START);
    g_signal_connect(str_search, "activate", G_CALLBACK(search_go), NULL);
    lst_pub = table(b, "join.list", 3, t, 200, G_CALLBACK(join_go));
    on_select(lst_pub, G_CALLBACK(pub_selected));
    txt_pubinfo = reg("join.info", text(b, ""));
    h = hbox(b, 1);
    b_preview = button(h, "join.preview", MSG_PREVIEW_2, G_CALLBACK(preview_go));
    button(h, "join.go", MSG_JOIN, G_CALLBACK(join_go));
    gtk_widget_set_sensitive(b_preview, FALSE);
}

/* ---------------------------------------------------------------- a space's rooms */

typedef struct { char *id, *name; int joined, readable; } SpRoom;
static GtkWidget *win_spc, *lst_spc, *txt_spc;
static GPtrArray *sprooms;
static char *spc_id;

static void free_sproom(gpointer p) { SpRoom *x = p; g_free(x->id); g_free(x->name); g_free(x); }
static SpRoom *spc_sel(void) { int i = table_sel(lst_spc); return i > 0 && i < (int)sprooms->len ? sprooms->pdata[i] : NULL; }

void open_space_window(const char *space)
{
    const Room *r = room_by_id(space);
    char *t = fmt(tr(MSG_SPACE_2), r ? r->name : space);
    g_free(spc_id);
    spc_id = g_strdup(space);
    gtk_window_set_title(GTK_WINDOW(win_spc), t);
    g_free(t);
    table_clear(lst_spc);
    g_ptr_array_set_size(sprooms, 0);
    sayc(txt_spc, tr(MSG_LOADING));
    show_window(win_spc);
    amx_async_space_rooms(A, spc_id, TAG_SPACEROOMS);
}

static void spc_got(const AmxMsg *m)
{
    int i;
    if (!spc_id || !m->result || strcmp(m->result, spc_id)) return;
    table_clear(lst_spc);
    g_ptr_array_set_size(sprooms, 0);
    if (m->status) { say(txt_spc, clean(m->error)); return; }
    for (i = 0; i < m->n; i++) {
        const AmxRoomSummary *x = &m->summary[i];
        SpRoom *s = g_new0(SpRoom, 1);
        char *c[3];
        s->id = g_strdup(x->room_id);
        s->name = clean(x->name ? x->name : x->alias ? x->alias : x->room_id);
        s->joined = x->joined;
        s->readable = x->world_readable;
        c[0] = g_strconcat(x->is_space ? "\33b" : "", s->name, NULL);
        c[1] = g_strdup_printf("%d", x->members);
        c[2] = g_strdup(i == 0 ? tr(MSG_THE_SPACE) : x->joined ? tr(MSG_JOINED) : x->is_space ? tr(MSG_SPACE) : "");
        g_ptr_array_add(sprooms, s);
        table_add(lst_spc, i, c);
    }
    say(txt_spc, fmt(tr(MSG_ROOMS_DOUBLE_CLICK_OPEN_OR), m->n > 0 ? m->n - 1 : 0));
}

static void spc_join(void)
{
    SpRoom *x = spc_sel();
    if (!x) sayc(txt_spc, tr(MSG_PLEASE_MARK_A_ROOM_FIRST));
    else if (x->joined) open_chat(x->id);
    else { amx_async_join(A, x->id, TAG_JOIN); sayc(txt_spc, tr(MSG_JOINING)); }
}

static void spc_preview(void)
{
    SpRoom *x = spc_sel();
    if (!x) sayc(txt_spc, tr(MSG_PLEASE_MARK_A_ROOM_FIRST));
    else if (x->joined) open_chat(x->id);
    else if (!x->readable) sayc(txt_spc, tr(MSG_THE_HISTORY_IS_ONLY_AVAILABLE));
    else open_preview(x->id, x->name);
}

static void spc_open(void)
{
    SpRoom *x = spc_sel();
    if (x && !x->joined && x->readable) spc_preview();
    else if (x) spc_join();
}

static void spc_add(void)
{
    Room *r = selected_room();
    if (!r || r->invited || r->is_space) { sayc(txt_spc, tr(MSG_PLEASE_MARK_A_ROOM_IN_2)); return; }
    amx_async_space_add(A, spc_id, r->id, 1, TAG_SPACEADD);
    sayc(txt_spc, tr(MSG_ADDING));
}

static void spc_remove(void)
{
    SpRoom *x = spc_sel();
    if (!x) { sayc(txt_spc, tr(MSG_PLEASE_MARK_A_ROOM_FIRST)); return; }
    amx_async_space_add(A, spc_id, x->id, 0, TAG_SPACEADD);
    sayc(txt_spc, tr(MSG_REMOVING));
}

static void build_space(void)
{
    static const int t[] = { MSG_ROOM_2, MSG_MEMBERS_2, -1 };
    GtkWidget *b, *h;
    sprooms = g_ptr_array_new_with_free_func(free_sproom);
    win_spc = new_window("spacewin", tr(MSG_SPACE), 560, 480, 1, &b);
    lst_spc = table(b, "spacewin.list", 3, t, 180, G_CALLBACK(spc_open));
    h = hbox(b, 1);
    button(h, "spacewin.join", MSG_JOIN_OPEN, G_CALLBACK(spc_join));
    button(h, "spacewin.preview", MSG_PREVIEW_2, G_CALLBACK(spc_preview));
    h = hbox(b, 1);
    button(h, "spacewin.add", MSG_ADD_MARKED_ROOM, G_CALLBACK(spc_add));
    button(h, "spacewin.remove", MSG_REMOVE, G_CALLBACK(spc_remove));
    txt_spc = reg("spacewin.text", text(b, ""));
}

/* ---------------------------------------------------------------- the room window: settings, members */

static const char *const join_rules[] = { "invite", "public", "knock", NULL };
static const char *const hist_values[] = { "shared", "invited", "joined", "world_readable", NULL };
static const int role_levels[] = { 0, 50, 100 };
static GtkWidget *win_info, *str_iname, *str_itopic, *cyc_ijoin, *cyc_ihist, *cyc_inotify, *chk_ienc, *b_ipic, *b_isave, *lst_mem,
                 *b_iinvite, *b_iadmit, *b_ikick, *b_iban, *b_iunban, *cyc_irole, *b_irole, *txt_istatus;
static char *info_room;
static AmxRoomSettings info_set;               /* our copy (g_malloc) */
static int info_have, info_busy, info_setting;
static AmxMember *info_mem;
static int n_info_mem;

static int idx_of(const char *const *list, const char *v)
{
    int i;
    for (i = 0; v && list[i]; i++) if (!strcmp(list[i], v)) return i;
    return 0;
}

static const char *role_of(int power)
{
    return tr(power >= AMX_POWER_CREATOR ? MSG_FOUNDER : power >= 100 ? MSG_ADMIN : power >= 50 ? MSG_MODERATOR
              : power > 0 ? MSG_MEMBER_2 : MSG_MEMBER);
}

static const char *state_of(const AmxMember *p)
{
    return !strcmp(p->membership, "invite") ? lx(LX_INVITED) : !strcmp(p->membership, "ban") ? lx(LX_BANNED)
         : !strcmp(p->membership, "knock") ? lx(LX_KNOCKS) : "";
}

static void info_free(void)
{
    int i;
    g_free(info_set.name); g_free(info_set.topic); g_free(info_set.avatar_url); g_free(info_set.join_rule); g_free(info_set.history);
    memset(&info_set, 0, sizeof info_set);
    info_have = 0;
    for (i = 0; i < n_info_mem; i++) { g_free(info_mem[i].user_id); g_free(info_mem[i].name); g_free(info_mem[i].membership); }
    g_free(info_mem);
    info_mem = NULL;
    n_info_mem = 0;
}

static AmxMember *info_selected(void) { int i = table_sel(lst_mem); return i >= 0 && i < n_info_mem ? &info_mem[i] : NULL; }

/* what we may do: greyed out by our power level */
static void info_enable(void)
{
    const AmxRoomSettings *st = &info_set;
    AmxMember *p = info_selected();
    int me = info_have ? st->my_power : -1, above = p && me > p->power, ban = p && !strcmp(p->membership, "ban"),
        knock = p && !strcmp(p->membership, "knock"), self = p && my_user && !strcmp(p->user_id, my_user);
#define EN(w, c) gtk_widget_set_sensitive(w, info_have && (c))
    EN(str_iname, me >= st->level_name); EN(str_itopic, me >= st->level_topic); EN(cyc_ijoin, me >= st->level_join_rules);
    EN(cyc_ihist, me >= st->level_history); EN(chk_ienc, !st->encrypted && me >= st->level_encryption);
    EN(b_ipic, me >= st->level_avatar); EN(b_isave, 1); EN(b_iinvite, me >= st->level_invite);
    EN(b_ikick, p && !ban && above && !self && me >= st->level_kick);
    EN(b_iban, p && !ban && above && me >= st->level_ban);
    EN(b_iunban, ban && me >= st->level_ban);
    EN(b_iadmit, knock && me >= st->level_invite);
    EN(cyc_irole, p && above && me >= st->level_power);
    EN(b_irole, p && above && me >= st->level_power);
#undef EN
    if (p) cyc_set(cyc_irole, p->power >= 100 ? 2 : p->power >= 50 ? 1 : 0);
}

static void info_reload(int settings, int members)
{
    if (!info_room) return;
    if (settings) amx_async_room_settings(A, info_room, TAG_RSETTINGS);
    if (members) amx_async_members(A, info_room, TAG_MEMBERS);
}

void open_info(const char *room_id)
{
    const Room *r = room_by_id(room_id);
    char *t = fmt(tr(MSG_ROOM), r ? r->name : room_id), *id = g_strdup(room_id);
    g_free(info_room);
    info_room = id;
    info_busy = 0;
    table_clear(lst_mem);
    info_free();
    gtk_window_set_title(GTK_WINDOW(win_info), t);
    g_free(t);
    info_setting = 1;
    cyc_set(cyc_inotify, r ? r->notify : 0);
    info_setting = 0;
    setx(str_iname, ""); setx(str_itopic, "");
    sayc(txt_istatus, tr(MSG_LOADING));
    info_enable();
    show_window(win_info);
    info_reload(1, 1);
}

static void info_got_settings(const AmxMsg *m)
{
    const AmxRoomSettings *s = m->settings;
    if (!info_room || !m->result || strcmp(m->result, info_room)) return;
    if (m->status || !s) { say(txt_istatus, clean(m->error)); return; }
    g_free(info_set.name); g_free(info_set.topic); g_free(info_set.avatar_url); g_free(info_set.join_rule); g_free(info_set.history);
    info_set = *s;
    info_set.name = g_strdup(s->name); info_set.topic = g_strdup(s->topic); info_set.avatar_url = g_strdup(s->avatar_url);
    info_set.join_rule = g_strdup(s->join_rule); info_set.history = g_strdup(s->history);
    info_have = 1;
    setx(str_iname, info_set.name);
    setx(str_itopic, info_set.topic);
    cyc_set(cyc_ijoin, idx_of(join_rules, info_set.join_rule));
    cyc_set(cyc_ihist, idx_of(hist_values, info_set.history));
    check_set(chk_ienc, info_set.encrypted);
    if (!info_busy) sayc(txt_istatus, info_set.my_power >= 50 ? "" : tr(MSG_ONLY_ADMINS_AND_MODERATORS_MAY));
    info_enable();
}

static void info_got_members(const AmxMsg *m)
{
    int i, sel = table_sel(lst_mem);
    char *keep = sel >= 0 && sel < n_info_mem ? g_strdup(info_mem[sel].user_id) : NULL;
    if (!info_room || !m->result || strcmp(m->result, info_room)) { g_free(keep); return; }
    if (m->status) { say(txt_istatus, clean(m->error)); g_free(keep); return; }
    table_clear(lst_mem);
    for (i = 0; i < n_info_mem; i++) { g_free(info_mem[i].user_id); g_free(info_mem[i].name); g_free(info_mem[i].membership); }
    g_free(info_mem);
    info_mem = g_new0(AmxMember, m->n + 1);
    n_info_mem = m->n;
    for (i = 0; i < m->n; i++) {
        AmxMember *p = &info_mem[i];
        char *c[3];
        p->user_id = g_strdup(m->members[i].user_id);
        p->name = clean(m->members[i].name ? m->members[i].name : p->user_id);
        p->membership = g_strdup(m->members[i].membership ? m->members[i].membership : "");
        p->power = m->members[i].power;
        c[0] = g_strconcat(strcmp(p->membership, "join") ? "\33i" : "", p->name, NULL);
        c[1] = g_strconcat(role_of(p->power), state_of(p), NULL);
        c[2] = clean(p->user_id);
        table_add(lst_mem, i, c);
        if (keep && !strcmp(keep, p->user_id)) {
            GtkTreePath *tp = gtk_tree_path_new_from_indices(i, -1);
            gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(lst_mem)), tp);
            gtk_tree_path_free(tp);
        }
    }
    g_free(keep);
    info_enable();
}

static void info_put(const char *what, const char *v) { amx_async_room_set(A, info_room, what, v, TAG_ROOMSET); info_busy++; }

/* the changed settings to the server, one command each */
static void info_save(void)
{
    int k;
    if (!info_room || !info_have || !A) return;
    if (g_strcmp0(get(str_iname), info_set.name ? info_set.name : "")) info_put("name", get(str_iname));
    if (g_strcmp0(get(str_itopic), info_set.topic ? info_set.topic : "")) info_put("topic", get(str_itopic));
    k = cyc(cyc_ijoin);
    if (k >= 0 && g_strcmp0(join_rules[k], info_set.join_rule)) info_put("join_rule", join_rules[k]);
    k = cyc(cyc_ihist);
    if (k >= 0 && g_strcmp0(hist_values[k], info_set.history)) info_put("history", hist_values[k]);
    if (on(chk_ienc) && !info_set.encrypted) {
        char *room = g_strdup(info_room);
        int ok = request(win_info, "Amatrix", tr(MSG_TURN_ON_CANCEL), tr(MSG_ENCRYPTION_CANNOT_BE_TURNED_OFF)) == 1;
        if (ok && A && info_room && !strcmp(room, info_room)) info_put("encryption", "");
        else check_set(chk_ienc, 0);
        g_free(room);
    }
    if (info_busy) { sayc(txt_istatus, tr(MSG_SAVING)); info_reload(1, 0); }
    else sayc(txt_istatus, tr(MSG_NOTHING_CHANGED));
}

static void info_picture(void)
{
    char *room = g_strdup(info_room), *f = pick_file(win_info, tr(MSG_PICTURE_FOR_THE_ROOM_PNG), NULL);
    if (f && A && info_room && room && !strcmp(room, info_room)) {
        info_put("avatar", f);
        sayc(txt_istatus, tr(MSG_UPLOADING_THE_PICTURE));
        info_reload(1, 0);
    }
    g_free(room); g_free(f);
}

static void info_moderate(const char *action)
{
    AmxMember *p = info_selected();
    char *who, *t, *room;
    int level = 0, ok = 1;
    if (!p || !info_room) return;
    who = g_strdup(p->user_id);
    room = g_strdup(info_room);
    if (!strcmp(action, "power")) level = role_levels[MAX(0, cyc(cyc_irole))];
    else if (strcmp(action, "unban")) {
        t = fmt(tr(!strcmp(action, "kick") ? MSG_REMOVE_FROM_ROOM_Q : MSG_BAN_CANNOT_JOIN_AGAIN), p->name);
        ok = request(win_info, "Amatrix", tr(MSG_YES_NO), t) == 1;
        g_free(t);
    }
    if (ok && A) {
        amx_async_moderate(A, room, who, action, NULL, level, TAG_MODERATE);
        info_busy++;
        sayc(txt_istatus, tr(MSG_PLEASE_WAIT));
        info_reload(0, 1);
    }
    g_free(who); g_free(room);
}
static void info_kick(void) { info_moderate("kick"); }
static void info_ban(void) { info_moderate("ban"); }
static void info_unban(void) { info_moderate("unban"); }
static void info_role(void) { info_moderate("power"); }
static void info_invite(void) { if (info_room) show_invite(info_room); }

static void info_admit(void)
{
    AmxMember *p = info_selected();
    if (!p || !info_room) return;
    amx_async_invite(A, info_room, p->user_id, TAG_MODERATE);
    info_busy++;
    sayc(txt_istatus, tr(MSG_LETTING_IN));
    info_reload(0, 1);
}

static void info_notify(void)
{
    if (info_setting || !info_room || !A) return;
    amx_async_room_notify(A, info_room, cyc(cyc_inotify), TAG_ROOMSET);
    info_busy++;
    sayc(txt_istatus, tr(MSG_SAVING));
}

static void info_done(const AmxMsg *m)
{
    if (info_busy) info_busy--;
    if (m->status) say(txt_istatus, did_not_work(m));
    else if (!info_busy) sayc(txt_istatus, lx(LX_SAVED));
}

static void build_info(void)
{
    static const int joins[] = { MSG_INVITATION_ONLY, MSG_PUBLIC, MSG_ON_REQUEST_KNOCK, -1 };
    static const int hists[] = { MSG_MEMBERS_WHOLE_HISTORY, MSG_MEMBERS_SINCE_THEIR_INVITATION, MSG_MEMBERS_SINCE_THEY_JOINED,
                                 MSG_ANYONE_EVEN_WITHOUT_JOINING, -1 };
    static const int notes[] = { MSG_DEFAULT, MSG_ALL_MESSAGES_2, MSG_ONLY_MENTIONS_AND_KEYWORDS, MSG_OFF_MUTED, -1 };
    static const int roles[] = { MSG_MEMBER, MSG_MODERATOR, MSG_ADMIN, -1 };
    static const int t[] = { MSG_NAME, MSG_ROLE, MSG_MATRIX_ID };
    GtkWidget *b, *f, *g, *h, *l;
    char *r;
    win_info = new_window("info", tr(MSG_ROOM_2), 600, 720, 1, &b);
    f = frame(b, MSG_SETTINGS, 0);
    g = grid(f);
    str_iname = row(g, tr(MSG_NAME), entry("info.name", 0));
    str_itopic = row(g, tr(MSG_TOPIC), entry("info.topic", 0));
    cyc_ijoin = row(g, tr(MSG_JOINING_2), cycle("info.join", joins));
    cyc_ihist = row(g, tr(MSG_READ_HISTORY), cycle("info.history", hists));
    cyc_inotify = row(g, tr(MSG_NOTIFICATIONS), cycle("info.notify", notes));
    gtk_widget_set_tooltip_text(cyc_inotify, tr(MSG_APPLIES_ON_ALL_YOUR_DEVICES));
    g_signal_connect(cyc_inotify, "changed", G_CALLBACK(info_notify), NULL);
    chk_ienc = row(g, tr(MSG_ENCRYPTED_2), reg("info.encrypted", gtk_check_button_new()));
    h = hbox(f, 1);
    b_ipic = button(h, "info.picture", MSG_PICTURE, G_CALLBACK(info_picture));
    b_isave = button(h, "info.save", MSG_SAVE, G_CALLBACK(info_save));
    f = frame(b, MSG_MEMBERS_2, 1);
    lst_mem = table(f, "info.members", 3, t, 150, NULL);
    on_select(lst_mem, G_CALLBACK(info_enable));
    h = hbox(f, 1);
    b_iinvite = button(h, "info.invite", MSG_INVITE, G_CALLBACK(info_invite));
    b_iadmit = button(h, "info.admit", MSG_LET_IN, G_CALLBACK(info_admit));
    b_ikick = button(h, "info.kick", MSG_REMOVE_2, G_CALLBACK(info_kick));
    b_iban = button(h, "info.ban", MSG_BAN, G_CALLBACK(info_ban));
    b_iunban = button(h, "info.unban", MSG_UNLOCK, G_CALLBACK(info_unban));
    h = hbox(f, 0);
    r = plain(tr(MSG_ROLE), 0);
    l = gtk_label_new(r);
    g_free(r);
    gtk_box_pack_start(GTK_BOX(h), l, FALSE, FALSE, 0);
    cyc_irole = put(h, cycle("info.role", roles), 1);
    b_irole = button(h, "info.assign", MSG_ASSIGN, G_CALLBACK(info_role));
    txt_istatus = reg("info.text", text(b, ""));
}

/* ---------------------------------------------------------------- our profile */

static GtkWidget *win_prof, *img_prof, *txt_pid, *str_pname, *txt_pstatus;
static char *prof_name, *prof_av;
static int prof_busy;

void open_profile(void)
{
    say(txt_pid, fmt("\33b%s", my_user ? my_user : ""));
    sayc(txt_pstatus, tr(MSG_LOADING));
    show_window(win_prof);
    amx_async_profile(A, TAG_PROFILE);
}

static void prof_got(const AmxMsg *m)
{
    if (m->status) { say(txt_pstatus, clean(m->error)); return; }
    g_free(prof_name); prof_name = g_strdup(m->result);
    g_free(prof_av); prof_av = g_strdup(m->result2);
    setx(str_pname, prof_name);
    if (!prof_busy) sayc(txt_pstatus, prof_av ? "" : tr(MSG_NO_PICTURE_YET));
    if (prof_av) amx_async_avatar(A, prof_av, 96, TAG_PROFAV);
    else gtk_image_clear(GTK_IMAGE(img_prof));
    if (!prof_av) g_object_set_data(G_OBJECT(win_prof), "picture", NULL);
}

static void prof_got_av(const AmxMsg *m)
{
    GdkPixbuf *p;
    if (m->status || !m->pixels || g_strcmp0(m->result, prof_av)) return;
    p = argb_pixbuf(m->pixels, m->size, m->size);
    gtk_image_set_from_pixbuf(GTK_IMAGE(img_prof), p);
    g_object_set_data(G_OBJECT(win_prof), "picture", GINT_TO_POINTER(1));
    g_object_unref(p);
}

static void prof_set(const char *what, const char *v, int msg)
{
    amx_async_set_profile(A, what, v, TAG_SETPROF);
    prof_busy++;
    sayc(txt_pstatus, tr(msg));
    amx_async_profile(A, TAG_PROFILE);
}

static void prof_save(void)
{
    const char *t = get(str_pname);
    if (*t && g_strcmp0(t, prof_name)) prof_set("name", t, MSG_SAVING);
    else sayc(txt_pstatus, tr(MSG_NOTHING_CHANGED));
}

static void prof_picture(void)
{
    char *f = pick_file(win_prof, tr(MSG_PROFILE_PICTURE_PNG_JPEG_GIF), NULL);
    if (f && A) prof_set("avatar", f, MSG_UPLOADING_THE_PICTURE);
    g_free(f);
}

static void prof_done(const AmxMsg *m)
{
    if (prof_busy) prof_busy--;
    if (m->status) say(txt_pstatus, did_not_work(m));
    else if (!prof_busy) sayc(txt_pstatus, lx(LX_SAVED));
}

static void build_profile(void)
{
    GtkWidget *b, *h, *g;
    win_prof = new_window("profile", tr(MSG_MY_PROFILE_2), 480, -1, 0, &b);
    h = hbox(b, 0);
    img_prof = gtk_image_new();
    gtk_widget_set_size_request(img_prof, 96, 96);
    gtk_box_pack_start(GTK_BOX(h), img_prof, FALSE, FALSE, 0);
    txt_pid = text(h, "");
    g = grid(b);
    str_pname = row(g, tr(MSG_NAME), entry("profile.name", 0));
    g_signal_connect(str_pname, "activate", G_CALLBACK(prof_save), NULL);
    h = hbox(b, 1);
    button(h, "profile.picture", MSG_CHANGE_PICTURE, G_CALLBACK(prof_picture));
    button(h, "profile.save", MSG_SAVE, G_CALLBACK(prof_save));
    txt_pstatus = reg("profile.text", text(b, ""));
}

/* ---------------------------------------------------------------- our sessions */

typedef struct { char *id, *name; int current, verified; } Sess;
static GtkWidget *win_sess, *lst_sess, *str_sname, *b_srename, *str_spass, *b_sdelete, *txt_sstatus;
static GPtrArray *sess;
static int sess_busy;

static void free_sess(gpointer p) { Sess *x = p; g_free(x->id); g_free(x->name); g_free(x); }
static Sess *sess_selected(void) { int i = table_sel(lst_sess); return i >= 0 && i < (int)sess->len ? sess->pdata[i] : NULL; }

static void sess_active(void)
{
    Sess *d = sess_selected();
    setx(str_sname, d ? d->name : "");
    gtk_widget_set_sensitive(b_srename, d != NULL);
    gtk_widget_set_sensitive(b_sdelete, d && !d->current);
}

void open_sessions(void)
{
    sayc(txt_sstatus, tr(MSG_LOADING));
    sess_active();
    show_window(win_sess);
    amx_async_devices(A, TAG_DEVICES);
}

static void sess_got(const AmxMsg *m)
{
    int i;
    if (m->status) { say(txt_sstatus, clean(m->error)); return; }
    table_clear(lst_sess);
    g_ptr_array_set_size(sess, 0);
    for (i = 0; i < m->n; i++) {
        const AmxDevice *d = &m->devices[i];
        Sess *s = g_new0(Sess, 1);
        char when[48] = "-", *c[4];
        s->id = g_strdup(d->device_id);
        s->name = clean(d->name);
        s->current = d->current;
        s->verified = d->verified;
        if (d->last_seen_ts > 0) {
            time_t t = (time_t)(d->last_seen_ts / 1000);
            struct tm tm;
            localtime_r(&t, &tm);
            strftime(when, sizeof when, tr(MSG_FMT_DATETIME), &tm);
        }
        c[0] = g_strconcat(d->current ? "\33b" : "", s->name, NULL);
        c[1] = clean(d->device_id);
        c[2] = g_strdup(when);
        c[3] = g_strdup(tr(d->current ? MSG_THIS_ONE : d->verified > 0 ? MSG_VERIFIED : d->verified == 0 ? MSG_NOT_VERIFIED : MSG_WITHOUT_KEYS));
        g_ptr_array_add(sess, s);
        table_add(lst_sess, i, c);
    }
    if (!sess_busy) say(txt_sstatus, fmt(tr(m->n == 1 ? MSG_N_SESSION : MSG_N_SESSIONS), m->n));
    sess_active();
}

static void sess_rename(void)
{
    Sess *d = sess_selected();
    if (!d) return;
    amx_async_device_rename(A, d->id, get(str_sname), TAG_DEVCHANGE);
    sess_busy++;
    sayc(txt_sstatus, tr(MSG_SAVING));
    amx_async_devices(A, TAG_DEVICES);
}

static void sess_delete(void)
{
    Sess *d = sess_selected();
    char *t, *pw, *id;
    if (!d || d->current) return;
    if (!*get(str_spass)) { sayc(txt_sstatus, tr(MSG_PLEASE_ENTER_YOUR_PASSWORD_TO)); return; }
    take_secret(str_spass, &pw);
    id = g_strdup(d->id);
    t = fmt(tr(MSG_LOG_OUT_THE_SESSION_IT), *d->name ? d->name : d->id);
    if (request(win_sess, "Amatrix", tr(MSG_LOG_OUT_CANCEL), t) == 1 && A) {
        amx_async_device_delete(A, id, pw, TAG_DEVCHANGE);
        sess_busy++;
        sayc(txt_sstatus, tr(MSG_LOGGING_OUT));
        amx_async_devices(A, TAG_DEVICES);
    }
    g_free(t); g_free(id); wipe(pw);
}

static void sess_done(const AmxMsg *m)
{
    if (sess_busy) sess_busy--;
    if (m->status) say(txt_sstatus, did_not_work(m));
    else if (!sess_busy) sayc(txt_sstatus, lx(LX_DONE));
}

static void build_sessions(void)
{
    static const int t[] = { MSG_NAME, MSG_SESSION, MSG_LAST_ACTIVE, MSG_STATUS };
    GtkWidget *b, *g;
    sess = g_ptr_array_new_with_free_func(free_sess);
    win_sess = new_window("sessions", tr(MSG_SESSIONS_2), 640, 480, 1, &b);
    lst_sess = table(b, "sessions.list", 4, t, 180, NULL);
    on_select(lst_sess, G_CALLBACK(sess_active));
    g = grid(b);
    str_sname = row(g, tr(MSG_NAME), entry("sessions.name", 0));
    b_srename = reg("sessions.rename", finger_button(tr(MSG_RENAME)));
    gtk_grid_attach(GTK_GRID(g), b_srename, 2, 0, 1, 1);
    str_spass = row(g, tr(MSG_PASSWORD_2), entry("sessions.password", 1));
    b_sdelete = reg("sessions.delete", finger_button(tr(MSG_LOG_OUT_2)));
    gtk_grid_attach(GTK_GRID(g), b_sdelete, 2, 1, 1, 1);
    g_signal_connect(b_srename, "clicked", G_CALLBACK(sess_rename), NULL);
    g_signal_connect(b_sdelete, "clicked", G_CALLBACK(sess_delete), NULL);
    txt_sstatus = reg("sessions.text", text(b, ""));
}

/* ---------------------------------------------------------------- password and account */

static GtkWidget *win_acct, *str_pwold, *str_pwnew, *str_pwnew2, *str_dpw, *chk_derase, *txt_acct;

static void pw_go(void)
{
    char *o, *n, *n2;
    if (!*get(str_pwnew) || strcmp(get(str_pwnew), get(str_pwnew2))) { sayc(txt_acct, tr(MSG_PASSWORDS_DIFFER)); return; }
    take_secret(str_pwold, &o); take_secret(str_pwnew, &n); take_secret(str_pwnew2, &n2);
    amx_async_change_password(A, o, n, TAG_PASSWORD);
    wipe(o); wipe(n); wipe(n2);
    sayc(txt_acct, tr(MSG_PLEASE_WAIT));
}

static void deact_go(void)
{
    char *pw, *t;
    if (!*get(str_dpw)) { sayc(txt_acct, tr(MSG_PLEASE_ENTER_YOUR_PASSWORD)); return; }
    take_secret(str_dpw, &pw);
    t = fmt(tr(MSG_REALLY_DEACTIVATE_THE_ACCOUNT_FOR), my_user ? my_user : "");
    if (request(win_acct, tr(MSG_DEACTIVATE_ACCOUNT), tr(MSG_DEACTIVATE_CANCEL), t) == 1 && A) {
        amx_async_deactivate(A, pw, on(chk_derase), TAG_DEACT);
        sayc(txt_acct, tr(MSG_PLEASE_WAIT));
    }
    g_free(t); wipe(pw);
}

static void build_account(void)
{
    GtkWidget *b, *f, *g;
    win_acct = new_window("account", tr(MSG_ACCOUNT), 520, -1, 0, &b);
    f = frame(b, MSG_CHANGE_PASSWORD, 0);
    g = grid(f);
    str_pwold = row(g, tr(MSG_OLD_PASSWORD), entry("account.old", 1));
    str_pwnew = row(g, tr(MSG_NEW_PASSWORD), entry("account.new", 1));
    str_pwnew2 = row(g, tr(MSG_AGAIN), entry("account.again", 1));
    button(f, "account.change", MSG_CHANGE_PASSWORD_2, G_CALLBACK(pw_go));
    f = frame(b, MSG_DEACTIVATE_ACCOUNT, 0);
    text(f, tr(MSG_FINAL_THE_ACCOUNT_CAN_NO));
    g = grid(f);
    str_dpw = row(g, tr(MSG_PASSWORD_2), entry("account.password", 1));
    chk_derase = check(f, "account.erase", MSG_HAVE_MY_MESSAGES_ERASED);
    button(f, "account.deactivate", MSG_DEACTIVATE_ACCOUNT_2, G_CALLBACK(deact_go));
    txt_acct = reg("account.text", text(b, ""));
}

/* ---------------------------------------------------------------- security key, passphrase for our data */

static GtkWidget *win_recovery, *str_recovery, *txt_recovery, *b_recovery;
static GtkWidget *win_storepass, *str_sp1, *str_sp2, *txt_sp, *b_sp_del;

static void recovery_go(void)
{
    char *t;
    if (!*get(str_recovery) || !A || !my_user) return;
    take_secret(str_recovery, &t);
    amx_async_recovery(A, t, TAG_RECOVERY);
    wipe(t);
    sayc(txt_recovery, tr(MSG_CHECKING_A_PASSPHRASE_CAN_TAKE));
    gtk_widget_set_sensitive(b_recovery, FALSE);
    set_status(g_strdup(tr(MSG_CHECKING_THE_SECURITY_KEY)));
}

static void recovery_done(const AmxMsg *m)
{
    ChatWin *w;
    gtk_widget_set_sensitive(b_recovery, TRUE);
    if (m->status) {
        if (m->error && strstr(m->error, "wrong")) sayc(txt_recovery, tr(MSG_WRONG_KEY_OR_PASSPHRASE));
        else say(txt_recovery, clean(m->error ? m->error : tr(MSG_ERROR)));
        set_online();
        return;
    }
    if (m->verified) verified = 1;
    say(txt_recovery, fmt("\33b%s\33n\n%s", tr(m->verified ? MSG_THIS_DEVICE_IS_VERIFIED_NOW : MSG_VERIFYING_WAS_NOT_POSSIBLE_CROSS),
                          tr(m->backup ? MSG_OLD_MESSAGES_ARE_DECRYPTED_WHEN : MSG_THERE_IS_NO_KEY_BACKUP)));
    set_online();
    /* open windows: reload, which fetches their keys from the backup */
    for (w = chats; w; w = w->next) if (!w->thread_root) amx_async_load_history(A, w->room_id, FIRST_PAGE, 1, TAG_HIST);
}

static void storepass_go(int remove_it)
{
    char *p, *p2;
    if (!A || !my_user) return;
    if (!remove_it) {
        if (g_utf8_strlen(get(str_sp1), -1) < 4) { sayc(txt_sp, tr(MSG_AT_LEAST_4_CHARACTERS_PLEASE)); return; }
        if (strcmp(get(str_sp1), get(str_sp2))) { sayc(txt_sp, tr(MSG_PASSWORDS_DIFFER)); return; }
    }
    take_secret(str_sp1, &p); take_secret(str_sp2, &p2);
    store_removing = remove_it;
    amx_async_store_passphrase(A, remove_it ? "" : p, TAG_STOREPASS);
    wipe(p); wipe(p2);
    sayc(txt_sp, tr(MSG_RE_ENCRYPTING_THE_DATA));
    if (remove_it) gtk_widget_set_sensitive(b_sp_del, FALSE);
}
static void storepass_set(void) { storepass_go(0); }
static void storepass_del(void) { storepass_go(1); }

static void build_security(void)
{
    GtkWidget *b, *g, *h;
    win_recovery = new_window("recovery", tr(MSG_SECURITY_KEY), 520, -1, 0, &b);
    text(b, tr(MSG_THE_SECURITY_KEY_FROM_ELEMENT));
    str_recovery = put(b, entry("recovery.key", 0), 0);
    txt_recovery = reg("recovery.text", text(b, ""));
    b_recovery = button(b, "recovery.go", MSG_UNLOCK, G_CALLBACK(recovery_go));
    g_signal_connect(str_recovery, "activate", G_CALLBACK(recovery_go), NULL);

    win_storepass = new_window("storepass", tr(MSG_PASSWORD_FOR_AMATRIX_DATA_2), 520, -1, 0, &b);
    text(b, lx(LX_STORE_HINT));
    g = grid(b);
    str_sp1 = row(g, tr(MSG_PASSWORD), entry("storepass.password", 1));
    str_sp2 = row(g, tr(MSG_AGAIN_2), entry("storepass.again", 1));
    txt_sp = reg("storepass.text", text(b, ""));
    h = hbox(b, 1);
    button(h, "storepass.set", MSG_SET, G_CALLBACK(storepass_set));
    b_sp_del = button(h, "storepass.remove", MSG_REMOVE_PROTECTION, G_CALLBACK(storepass_del));
    g_signal_connect(str_sp2, "activate", G_CALLBACK(storepass_set), NULL);
}

/* ---------------------------------------------------------------- message search */

typedef struct { char *room, *sender, *body; } Hit;
static GtkWidget *win_find, *str_find, *cyc_where, *lst_hits, *txt_find;
static GPtrArray *hits;

static void free_hit(gpointer p) { Hit *h = p; g_free(h->room); g_free(h->sender); g_free(h->body); g_free(h); }

static void find_go(void)
{
    Room *r = NULL;
    if (!*get(str_find) || !A) return;
    if (cyc(cyc_where) == 1 && !(r = selected_room())) { sayc(txt_find, tr(MSG_PLEASE_MARK_A_ROOM_IN)); return; }
    amx_async_search(A, r ? r->id : NULL, get(str_find), TAG_FIND);
    sayc(txt_find, tr(MSG_SEARCHING));
}

static void find_got(const AmxMsg *m)
{
    int i;
    table_clear(lst_hits);
    g_ptr_array_set_size(hits, 0);
    if (m->status) { say(txt_find, clean(m->error)); return; }
    for (i = 0; i < m->n; i++) {
        const AmxSearchHit *h = &m->hits[i];
        const Room *r = room_by_id(h->room_id);
        Hit *x = g_new0(Hit, 1);
        char when[48], *c[3], *n = clean(h->name);
        time_t t = (time_t)(h->timestamp / 1000);
        struct tm tm;
        localtime_r(&t, &tm);
        strftime(when, sizeof when, tr(MSG_FMT_DATETIME_SHORT), &tm);
        x->room = g_strdup(h->room_id);
        x->sender = g_strdup(h->sender);
        x->body = clean(h->body);
        c[0] = g_strdup(when);
        c[1] = g_strdup(r ? r->name : h->room_id);
        c[2] = g_strdup_printf("\33b%s:\33n %s", n, x->body);
        g_free(n);
        g_ptr_array_add(hits, x);
        table_add(lst_hits, i, c);
    }
    if (m->n) say(txt_find, fmt(tr(MSG_HITS_DOUBLE_CLICK_OPENS_THE), m->n));
    else sayc(txt_find, tr(MSG_NOTHING_FOUND_ENCRYPTED_ROOMS_ONLY));
}

static void hit_open(void)
{
    int i = table_sel(lst_hits);
    if (i >= 0 && i < (int)hits->len && room_by_id(((Hit *)hits->pdata[i])->room)) open_chat(((Hit *)hits->pdata[i])->room);
}

static void build_find(void)
{
    static const int where[] = { MSG_ALL_ROOMS, MSG_THE_MARKED_ROOM, -1 };
    static const int t[] = { MSG_WHEN, MSG_ROOM_2, MSG_MESSAGE };
    GtkWidget *b, *h;
    hits = g_ptr_array_new_with_free_func(free_hit);
    win_find = new_window("find", tr(MSG_SEARCH_MESSAGES_2), 680, 520, 1, &b);
    h = hbox(b, 0);
    str_find = put(h, entry("find.term", 0), 1);
    cyc_where = cycle("find.where", where);
    gtk_widget_set_hexpand(cyc_where, FALSE);
    gtk_box_pack_start(GTK_BOX(h), cyc_where, FALSE, FALSE, 0);
    button(h, "find.go", MSG_SEARCH, G_CALLBACK(find_go));
    g_signal_connect(str_find, "activate", G_CALLBACK(find_go), NULL);
    lst_hits = table(b, "find.hits", 3, t, 220, G_CALLBACK(hit_open));
    txt_find = reg("find.text", text(b, ""));
}

/* ---------------------------------------------------------------- a new poll */

static GtkWidget *win_poll, *str_pollq, *str_polla[6], *chk_pollmulti, *chk_pollhide;
static char *poll_room;

static void open_pollnew(ChatWin *w)
{
    int i;
    if (!w) { notice(win_main, "Amatrix", tr(MSG_PLEASE_OPEN_THE_CHAT_WINDOW)); return; }
    g_free(poll_room);
    poll_room = g_strdup(w->room_id);
    setx(str_pollq, "");
    for (i = 0; i < 6; i++) setx(str_polla[i], "");
    show_window(win_poll);
    gtk_widget_grab_focus(str_pollq);
}

static void poll_send(void)
{
    GString *l = g_string_new(NULL);
    int i, n = 0;
    for (i = 0; i < 6; i++) if (*get(str_polla[i])) g_string_append_printf(l, "%s%s", n++ ? "\n" : "", get(str_polla[i]));
    if (!*get(str_pollq) || n < 2 || !poll_room) notice(win_poll, "Amatrix", tr(MSG_A_POLL_NEEDS_A_QUESTION));
    else {
        amx_async_send_poll(A, poll_room, get(str_pollq), l->str, on(chk_pollmulti) ? n : 1, !on(chk_pollhide), TAG_POLLVOTE);
        gtk_widget_hide(win_poll);
    }
    g_string_free(l, TRUE);
}

static void build_poll(void)
{
    static const int a[] = { MSG_ANSWER_1, MSG_ANSWER_2, MSG_ANSWER_3, MSG_ANSWER_4, MSG_ANSWER_5, MSG_ANSWER_6 };
    GtkWidget *b, *g;
    int i;
    win_poll = new_window("poll", tr(MSG_CREATE_POLL_2), 520, -1, 0, &b);
    g = grid(b);
    str_pollq = row(g, tr(MSG_QUESTION), entry("poll.question", 0));
    for (i = 0; i < 6; i++) {
        char *n = g_strdup_printf("poll.answer%d", i + 1);
        str_polla[i] = row(g, tr(a[i]), entry(n, 0));
        g_free(n);
    }
    chk_pollmulti = check(b, "poll.several", MSG_SEVERAL_CHOICES_2);
    chk_pollhide = check(b, "poll.hide", MSG_RESULT_ONLY_AT_THE_END);
    button(b, "poll.send", MSG_SEND, G_CALLBACK(poll_send));
}

/* ---------------------------------------------------------------- forward, edit history */

static GtkWidget *win_fwd, *lst_fwd, *win_hist, *lst_hist;
static GPtrArray *fwd_ids;
static char *fwd_room, *fwd_eid, *hist_eid;
typedef struct { double ts; char *text; } HistRow;
static GPtrArray *hist;

void open_forward(ChatWin *w, Msg *m)
{
    int i, n = 0;
    g_free(fwd_room); g_free(fwd_eid);
    fwd_room = g_strdup(w->room_id);
    fwd_eid = g_strdup(m->eid);
    table_clear(lst_fwd);
    g_ptr_array_set_size(fwd_ids, 0);
    for (i = 0; i < n_rooms; i++) {
        char *c[1];
        if (rooms[i].invited || rooms[i].is_space || !strcmp(rooms[i].id, w->room_id)) continue;
        c[0] = g_strdup(rooms[i].name);
        g_ptr_array_add(fwd_ids, g_strdup(rooms[i].id));
        table_add(lst_fwd, n++, c);
    }
    show_window(win_fwd);
}

static void forward_go(void)
{
    int i = table_sel(lst_fwd);
    if (i < 0 || i >= (int)fwd_ids->len || !fwd_room || !fwd_eid) return;
    amx_async_forward(A, fwd_ids->pdata[i], fwd_room, fwd_eid, TAG_FWD);
    gtk_widget_hide(win_fwd);
}

void open_edit_history(ChatWin *w, Msg *m)
{
    g_free(hist_eid);
    hist_eid = g_strdup(m->eid);
    g_ptr_array_set_size(hist, 0);
    table_clear(lst_hist);
    show_window(win_hist);
    amx_async_fetch_event(A, w->room_id, m->eid, TAG_FETCH);      /* the original */
    amx_async_edits(A, w->room_id, m->eid, TAG_EDITS);
}

static void free_hist(gpointer p) { HistRow *h = p; g_free(h->text); g_free(h); }

static gint hist_cmp(gconstpointer a, gconstpointer b)
{
    const HistRow *x = *(HistRow *const *)a, *y = *(HistRow *const *)b;
    return x->ts < y->ts ? -1 : x->ts > y->ts;
}

static void hist_add(double ts, const char *body)
{
    HistRow *h = g_new0(HistRow, 1);
    char when[48], *t = clean(body);
    time_t tt = (time_t)(ts / 1000);
    struct tm tm;
    guint i;
    localtime_r(&tt, &tm);
    strftime(when, sizeof when, tr(MSG_FMT_DAYTIME), &tm);
    h->ts = ts;
    h->text = g_strdup_printf("\33b%s\33n  %s", when, t);
    g_free(t);
    g_ptr_array_add(hist, h);
    g_ptr_array_sort(hist, hist_cmp);
    table_clear(lst_hist);
    for (i = 0; i < hist->len; i++) { char *c[1] = { g_strdup(((HistRow *)hist->pdata[i])->text) }; table_add(lst_hist, (int)i, c); }
}

/* events fetched on request: a pin's text, the original / the edits of a message */
void lookup_event(const AmxEvent *e)
{
    ChatWin *w;
    if (e->type == AMX_EV_MESSAGE && e->event_id) {
        remember_pin_text(e->event_id, e->body ? e->body : "");
        for (w = chats; w; w = w->next) if (w->pin_shown && !strcmp(w->pin_shown, e->event_id)) update_pinbar(w);
        if (hist_eid && !strcmp(hist_eid, e->event_id)) hist_add(e->timestamp, e->body);
    } else if (e->type == AMX_EV_EDIT && hist_eid && e->relates_to && !strcmp(e->relates_to, hist_eid)) hist_add(e->timestamp, e->body);
}

static void build_forward(void)
{
    static const int t[] = { MSG_ROOM_2 };
    GtkWidget *b;
    fwd_ids = g_ptr_array_new_with_free_func(g_free);
    hist = g_ptr_array_new_with_free_func(free_hist);
    win_fwd = new_window("forward", tr(MSG_FORWARD_TO), 460, 520, 1, &b);
    lst_fwd = table(b, "forward.list", 1, t, 260, G_CALLBACK(forward_go));
    gtk_box_set_child_packing(GTK_BOX(b), button(b, "forward.go", MSG_FORWARD_2, G_CALLBACK(forward_go)), FALSE, TRUE, 0, GTK_PACK_START);
    win_hist = new_window("history", tr(MSG_EDIT_HISTORY_2), 560, 400, 1, &b);
    lst_hist = table(b, "history.list", 1, NULL, 200, NULL);
}

/* ---------------------------------------------------------------- settings */

static GtkWidget *win_settings, *nb_set, *txt_notify, *chk_notify, *cyc_notify, *chk_previews, *chk_linkprev, *chk_linkprev_enc,
                 *chk_typing, *chk_receipts, *chk_hcache, *chk_iconified, *chk_avatars, *chk_readers, *chk_joins, *chk_24h, *chk_compact;
static GtkWidget *lst_kw, *str_kw, *lst_ign;
static char *kw_list, *ign_list;

void open_settings(void)
{
    sayc(txt_notify, lx(notify_here() ? LX_NOTIFY_OK : LX_NOTIFY_NONE));
    check_set(chk_notify, opt_notify);
    cyc_set(cyc_notify, opt_notify_all ? 0 : 1);
    check_set(chk_previews, opt_previews); check_set(chk_linkprev, opt_linkprev); check_set(chk_linkprev_enc, opt_linkprev_enc);
    check_set(chk_typing, opt_typing); check_set(chk_receipts, opt_receipts); check_set(chk_hcache, opt_hcache);
    check_set(chk_iconified, opt_iconified); check_set(chk_avatars, opt_avatars); check_set(chk_readers, opt_readers);
    check_set(chk_joins, opt_joins); check_set(chk_24h, opt_24h); check_set(chk_compact, opt_compact);
    if (A && my_user) { amx_async_ignored(A, TAG_IGNLIST); amx_async_keywords(A, TAG_KEYWORDS); }
    show_window(win_settings);
}

static void settings_ok(void)
{
    int look = opt_joins != on(chk_joins) || opt_24h != on(chk_24h) || opt_compact != on(chk_compact) || opt_readers != on(chk_readers)
               || opt_previews != on(chk_previews) || opt_linkprev != on(chk_linkprev) || opt_avatars != on(chk_avatars);
    opt_notify = on(chk_notify); opt_notify_all = cyc(cyc_notify) == 0;
    opt_previews = on(chk_previews); opt_linkprev = on(chk_linkprev); opt_linkprev_enc = on(chk_linkprev_enc);
    opt_typing = on(chk_typing); opt_iconified = on(chk_iconified); opt_avatars = on(chk_avatars); opt_readers = on(chk_readers);
    opt_joins = on(chk_joins); opt_24h = on(chk_24h); opt_compact = on(chk_compact);
    if (opt_hcache != on(chk_hcache)) { opt_hcache = !opt_hcache; if (A) amx_async_history_cache(A, opt_hcache); }
    if (opt_receipts != on(chk_receipts)) { opt_receipts = !opt_receipts; if (A) amx_async_private_receipts(A, !opt_receipts); }
    save_prefs();
    gtk_widget_hide(win_settings);
    if (look) { rerender_windows(); redraw_rooms(); }                /* shown again in all windows */
}

/* a list of lines ("a\nb") into a table; keeps a copy */
static void fill_list(GtkWidget *tv, char **keep, const AmxMsg *m)
{
    char **l;
    int i;
    if (m->status) return;
    g_free(*keep);
    *keep = g_strdup(m->result ? m->result : "");
    table_clear(tv);
    l = g_strsplit(*keep, "\n", 0);
    for (i = 0; l[i]; i++) if (*l[i]) { char *c[1] = { clean(l[i]) }; table_add(tv, i, c); }
    g_strfreev(l);
}

static char *list_line(GtkWidget *tv, const char *list)
{
    char **l = g_strsplit(list ? list : "", "\n", 0), *r = NULL;
    int i = table_sel(tv);
    if (i >= 0 && i < (int)g_strv_length(l)) r = g_strdup(l[i]);
    g_strfreev(l);
    return r;
}

static void kw_add(void)
{
    if (!*get(str_kw) || !A) return;
    amx_async_keyword(A, get(str_kw), 1, TAG_KEYWORDS);
    setx(str_kw, "");
}

static void kw_del(void)
{
    char *w = list_line(lst_kw, kw_list);
    if (w && A) amx_async_keyword(A, w, 0, TAG_KEYWORDS);
    g_free(w);
}

static void unignore(void)
{
    char *u = list_line(lst_ign, ign_list);
    if (u && A) { amx_async_ignore(A, u, 0, TAG_CMD); amx_async_ignored(A, TAG_IGNLIST); }
    g_free(u);
}

static GtkWidget *page(int title)
{
    GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    g_object_set(b, "margin", 10, NULL);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb_set), b, gtk_label_new(tr(title)));
    return b;
}

static void build_settings(void)
{
    static const int modes[] = { MSG_ALL_MESSAGES, MSG_DIRECT_MESSAGES_AND_MENTIONS, -1 };
    GtkWidget *b, *p, *f, *g, *h;
    win_settings = new_window("settings", tr(MSG_AMATRIX_SETTINGS), 560, 600, 1, &b);
    nb_set = reg("settings.pages", gtk_notebook_new());
    put(b, nb_set, 1);
    p = page(MSG_TAB_NOTIFY);
    f = frame(p, MSG_NOTIFICATIONS, 0);
    txt_notify = text(f, "");
    chk_notify = check(f, "settings.notify", MSG_NOTIFY);
    g = grid(f);
    cyc_notify = row(g, tr(MSG_FOR), cycle("settings.notify_for", modes));
    text(f, tr(MSG_SINGLE_ROOMS_MENU_ROOM_MUTE));
    f = frame(p, MSG_KEYWORDS_LIKE_A_MENTION, 1);
    lst_kw = table(f, "settings.keywords", 1, NULL, 110, NULL);
    h = hbox(f, 0);
    str_kw = put(h, entry("settings.keyword", 0), 1);
    g_signal_connect(str_kw, "activate", G_CALLBACK(kw_add), NULL);
    button(h, "settings.kw_add", MSG_ADD, G_CALLBACK(kw_add));
    button(h, "settings.kw_del", MSG_R_EMOVE, G_CALLBACK(kw_del));
    p = page(MSG_CHAT);
    chk_previews = check(p, "settings.previews", MSG_PICTURE_PREVIEW_IN_THE_CHAT);
    text(p, tr(MSG_WITHOUT_PREVIEW_A_CLICK_ON));
    chk_linkprev = check(p, "settings.linkprev", MSG_LINK_PREVIEW);
    chk_linkprev_enc = check(p, "settings.linkprev_enc", MSG_ALSO_IN_ENCRYPTED_ROOMS);
    text(p, tr(MSG_THE_SERVER_FETCHES_THE_PREVIEW));
    p = page(MSG_TAB_PRIVACY);
    f = frame(p, MSG_PRIVACY, 0);
    chk_typing = check(f, "settings.typing", MSG_SHOW_THAT_I_AM_TYPING);
    chk_receipts = check(f, "settings.receipts", MSG_SEND_READ_RECEIPTS);
    chk_hcache = check(f, "settings.hcache", MSG_STORE_HISTORY_LOCALLY);
    f = frame(p, MSG_IGNORED_USERS, 1);
    lst_ign = table(f, "settings.ignored", 1, NULL, 110, NULL);
    gtk_box_set_child_packing(GTK_BOX(f), button(f, "settings.unignore", MSG_STOP_IGNORING_2, G_CALLBACK(unignore)), FALSE, TRUE, 0, GTK_PACK_START);
    p = page(MSG_TAB_LOOK);
    chk_iconified = check(p, "settings.iconified", MSG_START_ICONIFIED);
    chk_avatars = check(p, "settings.avatars", MSG_PICTURES_IN_THE_ROOM_LIST);
    chk_readers = check(p, "settings.readers", MSG_SHOW_WHO_HAS_READ_WHAT);
    chk_joins = check(p, "settings.joins", MSG_SHOW_JOINS_AND_LEAVES);
    chk_24h = check(p, "settings.24h", MSG_24_HOUR_CLOCK);
    chk_compact = check(p, "settings.compact", MSG_COMPACT_NAME_ONLY_ON_CHANGE);
    text(p, lx(LX_LOOK_HINT));
    gtk_box_set_child_packing(GTK_BOX(b), button(b, "settings.save", MSG_SAVE, G_CALLBACK(settings_ok)), FALSE, TRUE, 0, GTK_PACK_START);
}

/* ---------------------------------------------------------------- all together */

void build_dialogs(void)
{
    build_login(); build_new(); build_join(); build_space(); build_info(); build_profile(); build_sessions(); build_account();
    build_security(); build_find(); build_poll(); build_forward(); build_settings();
}

/* the menu items that open a window */
int dialog_action(int id, ChatWin *w)
{
    int sel;
    switch (id) {
    case ID_NEWCHAT: setx(str_chatuser, ""); show_window(win_newchat); gtk_widget_grab_focus(str_chatuser); return 1;
    case ID_NEWROOM: setx(str_roomname, ""); show_window(win_newroom); gtk_widget_grab_focus(str_roomname); return 1;
    case ID_JOINWIN: show_window(win_join); gtk_widget_grab_focus(str_search); amx_async_public_rooms(A, NULL, NULL, 50, TAG_SEARCH); return 1;
    case ID_SPACEWIN:
        sel = gtk_combo_box_get_active(GTK_COMBO_BOX(cyc_space));
        if (sel > 0 && sel <= n_spaces) open_space_window(space_ids[sel - 1]);
        else notice(win_main, "Amatrix", tr(MSG_PLEASE_CHOOSE_A_SPACE_ABOVE));
        return 1;
    case ID_FIND: show_window(win_find); gtk_widget_grab_focus(str_find); return 1;
    case ID_POLLNEW: open_pollnew(w); return 1;
    case ID_PROFILE: open_profile(); return 1;
    case ID_SESS: open_sessions(); return 1;
    case ID_ACCOUNT: sayc(txt_acct, ""); show_window(win_acct); return 1;
    case ID_RECOVERY:
        sayc(txt_recovery, "");
        gtk_widget_set_sensitive(b_recovery, TRUE);
        show_window(win_recovery);
        gtk_widget_grab_focus(str_recovery);
        return 1;
    case ID_STOREPASS:
        sayc(txt_sp, tr(store_protected ? MSG_CURRENTLY_PROTECTED_BY_A_PASSWORD : MSG_CURRENTLY_WITHOUT_A_PASSWORD));
        gtk_widget_set_sensitive(b_sp_del, store_protected);
        show_window(win_storepass);
        gtk_widget_grab_focus(str_sp1);
        return 1;
    case ID_SETTINGS: open_settings(); return 1;
    }
    return 0;
}

int dialog_result(const AmxMsg *m)
{
    switch (m->tag) {
    case TAG_UNLOCK:
        gtk_widget_set_sensitive(b_unlock, TRUE);
        if (m->status) {
            if (m->error && strstr(m->error, "wrong")) sayc(txt_unlock, tr(MSG_WRONG_PASSWORD));
            else say(txt_unlock, clean(m->error ? m->error : tr(MSG_ERROR)));
            gtk_widget_grab_focus(str_unlock);
            return 1;
        }
        gtk_widget_hide(win_unlock);
        login_now(cfg_user, pending_password);
        wipe(pending_password);
        pending_password = NULL;
        return 1;
    case TAG_STOREPASS:
        if (m->status) { say(txt_sp, clean(m->error ? m->error : tr(MSG_ERROR))); return 1; }
        store_protected = !store_removing;
        gtk_widget_set_sensitive(b_sp_del, store_protected);
        sayc(txt_sp, tr(store_protected ? MSG_THE_AMATRIX_DATA_IS_NOW : MSG_THE_PASSWORD_PROTECTION_IS_REMOVED));
        return 1;
    case TAG_RECOVERY: recovery_done(m); return 1;
    case TAG_SEARCH: got_public(m); return 1;
    case TAG_SUMMARY: got_summary(m); return 1;
    case TAG_SPACEROOMS: spc_got(m); return 1;
    case TAG_SPACEADD:
        if (m->status) say(txt_spc, did_not_work(m));
        else if (spc_id) amx_async_space_rooms(A, spc_id, TAG_SPACEROOMS);
        return 1;
    case TAG_RSETTINGS: info_got_settings(m); return 1;
    case TAG_MEMBERS: info_got_members(m); return 1;
    case TAG_ROOMSET: case TAG_MODERATE: info_done(m); return 1;
    case TAG_PROFILE: prof_got(m); return 1;
    case TAG_PROFAV: prof_got_av(m); return 1;
    case TAG_SETPROF: prof_done(m); return 1;
    case TAG_DEVICES: sess_got(m); return 1;
    case TAG_DEVCHANGE: sess_done(m); return 1;
    case TAG_FIND: find_got(m); return 1;
    case TAG_IGNLIST: fill_list(lst_ign, &ign_list, m); return 1;
    case TAG_KEYWORDS: fill_list(lst_kw, &kw_list, m); return 1;
    case TAG_PASSWORD: case TAG_DEACT:
        if (m->status) say(txt_acct, did_not_work(m));
        else sayc(txt_acct, tr(m->tag == TAG_PASSWORD ? MSG_PASSWORD_CHANGED : MSG_ACCOUNT_DEACTIVATED));
        if (!m->status && m->tag == TAG_DEACT) { gtk_widget_hide(win_acct); amx_async_logout(A, TAG_LOGOUT); }
        return 1;
    }
    return 0;
}

/* logged out: nothing of the account stays in the windows */
void logged_out(void)
{
    AmxMsg m;
    memset(&m, 0, sizeof m);
    hide_dialogs();
    table_clear(lst_pub); table_clear(lst_spc); table_clear(lst_mem); table_clear(lst_sess); table_clear(lst_hits);
    table_clear(lst_fwd); table_clear(lst_hist);
    g_ptr_array_set_size(hits, 0);
    fill_list(lst_kw, &kw_list, &m);
    fill_list(lst_ign, &ign_list, &m);
    info_free();
}
