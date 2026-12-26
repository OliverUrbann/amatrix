/* testctl.c - test control for amatrix-gtk.c (included there).
 *
 * Only with AMATRIX_TEST=<path>: a Unix socket at <path> takes one command
 * per line and answers one line "<rc> <result>" (newlines in the result as
 * "\n").  The commands follow the ARexx port of the Amiga version, and go
 * through the widgets where a user would (SAY types into the input and
 * presses the send button), so the test sees what a user sees.
 */

static GSocketService *test_service;

/* the rows of a chat in list order */
static GList *chat_rows(ChatWin *w)
{
    GList *ch = gtk_container_get_children(GTK_CONTAINER(w->list)), *l, *out = NULL;
    for (l = ch; l; l = l->next) out = g_list_append(out, g_object_get_data(l->data, "msg"));
    g_list_free(ch);
    return out;
}

static ChatWin *test_chat(const char *name)
{
    Room *r = room_by_name(name);
    return r ? chat_by_room(r->id) : NULL;
}

static void geom(GtkWidget *win, GtkWidget *inner, GString *o)
{
    int x, y, w, h, ix = 0, iy = 0;
    GtkAllocation a;
    gtk_window_get_position(GTK_WINDOW(win), &x, &y);
    gtk_window_get_size(GTK_WINDOW(win), &w, &h);
    g_string_append_printf(o, "%d %d %d %d", x, y, w, h);
    if (inner && gtk_widget_translate_coordinates(inner, win, 0, 0, &ix, &iy)) {
        gtk_widget_get_allocation(inner, &a);
        g_string_append_printf(o, " %d %d %d %d", ix, iy, a.width, a.height);
    }
}

static int test_cmd(const char *line, GString *o)
{
    char cmd[32] = "", *arg;
    const char *rest;
    Room *r;
    ChatWin *w;
    int i;
    sscanf(line, "%31s", cmd);
    rest = line + strlen(cmd);
    while (*rest == ' ') rest++;
    arg = g_strdup(rest);

#define ROOMARG  (r = room_by_name(arg))
    if (!strcmp(cmd, "STATUS")) {
        int inv = 0;
        for (i = 0; i < n_rooms; i++) inv += rooms[i].invited;
        g_string_append_printf(o, "%s|rooms=%d|invites=%d", status_buf, n_rooms, inv);
    } else if (!strcmp(cmd, "ROOMS")) {
        GList *ch = gtk_container_get_children(GTK_CONTAINER(lst_rooms)), *l;
        for (l = ch; l; l = l->next) {
            Room *x = room_by_id(g_object_get_data(l->data, "room"));
            if (x) g_string_append_printf(o, "%s%s", o->len ? "\t" : "", x->name);
        }
        g_list_free(ch);
    } else if (!strcmp(cmd, "ROOMLINE")) {
        GtkWidget *row;
        if (!ROOMARG || !(row = g_hash_table_lookup(room_rows, r->id))) { g_free(arg); return 5; }
        g_string_append(o, gtk_label_get_text(g_object_get_data(G_OBJECT(row), "sec")));
    } else if (!strcmp(cmd, "UNREAD")) {
        if (!ROOMARG) { g_free(arg); return 5; }
        g_string_append_printf(o, "%d", r->unread);
    } else if (!strcmp(cmd, "ACCEPT") || !strcmp(cmd, "DECLINE")) {
        if (!ROOMARG) { g_free(arg); return 5; }
        if (!r->invited) { g_free(arg); return 10; }
        accept_invite(r, cmd[0] == 'A');
    } else if (!strcmp(cmd, "OPENCHAT")) {
        GtkWidget *row;
        if (!ROOMARG) { g_free(arg); return 5; }
        if (r->invited) { g_free(arg); return 10; }
        if ((row = g_hash_table_lookup(room_rows, r->id)) != NULL)   /* as a tap on its row */
            g_signal_emit_by_name(lst_rooms, "row-activated", row);
        else open_chat(r->id);
    } else if (!strcmp(cmd, "CLOSE")) {
        if (!(w = test_chat(arg))) { g_free(arg); return 5; }
        close_chat(w);
    } else if (!strcmp(cmd, "SAY") || !strcmp(cmd, "TYPE")) {
        /* SAY <room>|<text>: room and text apart by '|' (names have spaces) */
        char *bar = strchr(arg, '|');
        if (!bar) { g_free(arg); return 20; }
        *bar = 0;
        if (!(w = test_chat(arg))) { g_free(arg); return 5; }
        gtk_entry_set_text(GTK_ENTRY(w->entry), bar + 1);
        if (cmd[0] == 'S') gtk_button_clicked(GTK_BUTTON(w->send));
    } else if (!strcmp(cmd, "SENDINPUT")) {
        if (!(w = test_chat(arg))) { g_free(arg); return 5; }
        gtk_widget_activate(w->entry);
    } else if (!strcmp(cmd, "INPUT")) {
        if (!(w = test_chat(arg))) { g_free(arg); return 5; }
        g_string_append(o, gtk_entry_get_text(GTK_ENTRY(w->entry)));
    } else if (!strcmp(cmd, "CHATLINES")) {
        GList *rows;
        if (!(w = test_chat(arg))) { g_string_append(o, "-1"); g_free(arg); return 0; }
        rows = chat_rows(w);
        g_string_append_printf(o, "%u", g_list_length(rows));
        g_list_free(rows);
    } else if (!strcmp(cmd, "TEXTS") || !strcmp(cmd, "LASTLINE")) {
        /* TEXTS <n> <room>: the last n rows */
        int n = 1, skip;
        const char *name = arg;
        GList *rows, *l;
        if (cmd[0] == 'T') { n = atoi(arg); name = strchr(arg, ' ') ? strchr(arg, ' ') + 1 : ""; }
        if (!(w = test_chat(name))) { g_free(arg); return 5; }
        rows = chat_rows(w);
        skip = (int)g_list_length(rows) - n;
        for (l = rows, i = 0; l; l = l->next, i++)
            if (i >= skip) g_string_append_printf(o, "%s%s", o->len ? "\n" : "", ((MsgRow *)l->data)->plain);
        g_list_free(rows);
    } else if (!strcmp(cmd, "OLDER")) {
        if (!(w = test_chat(arg))) { g_free(arg); return 5; }
        if (!gtk_widget_get_sensitive(w->older)) { g_free(arg); return 10; }
        gtk_button_clicked(GTK_BUTTON(w->older));
    } else if (!strcmp(cmd, "BUSY")) {
        if (!(w = test_chat(arg))) { g_free(arg); return 5; }
        g_string_append_printf(o, "%d|%d|%s", w->loading, w->at_start, gtk_label_get_text(GTK_LABEL(w->busy)));
    } else if (!strcmp(cmd, "ATBOTTOM")) {
        double v, up, pg;
        if (!(w = test_chat(arg))) { g_free(arg); return 5; }
        v = gtk_adjustment_get_value(w->adj); up = gtk_adjustment_get_upper(w->adj); pg = gtk_adjustment_get_page_size(w->adj);
        g_string_append_printf(o, "%d", v >= up - pg - 8);
    } else if (!strcmp(cmd, "SCROLLPOS")) {
        if (!(w = test_chat(arg))) { g_free(arg); return 5; }
        g_string_append_printf(o, "%.0f %.0f %.0f", gtk_adjustment_get_value(w->adj), gtk_adjustment_get_upper(w->adj),
                               gtk_adjustment_get_page_size(w->adj));
    } else if (!strcmp(cmd, "SCROLLTOP")) {
        if (!(w = test_chat(arg))) { g_free(arg); return 5; }
        gtk_adjustment_set_value(w->adj, 0);
    } else if (!strcmp(cmd, "GEOM")) {
        /* the window and its input field (x y w h, then the input's) */
        if (!strcmp(arg, "main")) geom(win_main, txt_status, o);
        else if (!strcmp(arg, "login")) geom(win_login, b_login, o);
        else if ((w = test_chat(arg)) != NULL) geom(w->win, w->entry, o);
        else { g_free(arg); return 5; }
    } else if (!strcmp(cmd, "WINDOWS")) {
        GList *tl = gtk_window_list_toplevels(), *l;
        for (l = tl; l; l = l->next)
            if (gtk_widget_get_visible(l->data) && gtk_window_get_title(l->data))
                g_string_append_printf(o, "%s%s", o->len ? "\t" : "", gtk_window_get_title(l->data));
        g_list_free(tl);
    } else if (!strcmp(cmd, "LOGIN")) {
        /* LOGIN <server> <user> <password>: typed into the login window */
        char s[300] = "", u[200] = "", p[200] = "";
        if (sscanf(arg, "%299s %199s %199s", s, u, p) != 3) { g_free(arg); return 20; }
        if (!gtk_widget_get_visible(win_login)) show_login(NULL);
        gtk_entry_set_text(GTK_ENTRY(str_server), s);
        gtk_entry_set_text(GTK_ENTRY(str_user), u);
        gtk_entry_set_text(GTK_ENTRY(str_pass), p);
        gtk_button_clicked(GTK_BUTTON(b_login));
    } else if (!strcmp(cmd, "LOGINTEXT")) {
        g_string_append_printf(o, "%d|%s", gtk_widget_get_visible(win_login), gtk_label_get_text(GTK_LABEL(txt_login)));
    } else if (!strcmp(cmd, "LOGOUT")) {
        if (A) amx_async_logout(A, TAG_LOGOUT);
    } else if (!strcmp(cmd, "QUIT")) {
        gtk_main_quit();
    } else {
        g_free(arg);
        return 30;
    }
    g_free(arg);
    return 0;
}

static void test_line(GObject *src, GAsyncResult *res, gpointer data)
{
    GDataInputStream *in = G_DATA_INPUT_STREAM(src);
    GSocketConnection *conn = data;
    gsize len;
    char *line = g_data_input_stream_read_line_finish(in, res, &len, NULL);
    GString *o, *reply;
    int rc;
    const char *p;
    if (!line) { g_object_unref(in); g_object_unref(conn); return; }
    o = g_string_new(NULL);
    rc = test_cmd(line, o);
    reply = g_string_new(NULL);
    g_string_append_printf(reply, "%d ", rc);
    for (p = o->str; *p; p++) {
        if (*p == '\n') g_string_append(reply, "\\n");
        else if (*p == '\\') g_string_append(reply, "\\\\");
        else g_string_append_c(reply, *p);
    }
    g_string_append_c(reply, '\n');
    g_output_stream_write_all(g_io_stream_get_output_stream(G_IO_STREAM(conn)), reply->str, reply->len, NULL, NULL, NULL);
    g_string_free(o, TRUE);
    g_string_free(reply, TRUE);
    g_free(line);
    g_data_input_stream_read_line_async(in, G_PRIORITY_DEFAULT, NULL, test_line, conn);
}

static gboolean test_incoming(GSocketService *s, GSocketConnection *conn, GObject *src, gpointer d)
{
    GDataInputStream *in = g_data_input_stream_new(g_io_stream_get_input_stream(G_IO_STREAM(conn)));
    (void)s; (void)src; (void)d;
    g_object_ref(conn);
    g_data_input_stream_read_line_async(in, G_PRIORITY_DEFAULT, NULL, test_line, conn);
    return TRUE;
}

static void test_init(void)
{
    const char *path = getenv("AMATRIX_TEST");
    GSocketAddress *a;
    if (!path || !*path) return;
    unlink(path);
    test_service = g_socket_service_new();
    a = g_unix_socket_address_new(path);
    if (!g_socket_listener_add_address(G_SOCKET_LISTENER(test_service), a, G_SOCKET_TYPE_STREAM,
                                       G_SOCKET_PROTOCOL_DEFAULT, NULL, NULL, NULL))
        g_printerr("amatrix: test socket %s not opened\n", path);
    g_object_unref(a);
    g_signal_connect(test_service, "incoming", G_CALLBACK(test_incoming), NULL);
    g_socket_service_start(test_service);
}
