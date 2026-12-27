/* testctl.c - test control of the GTK client.
 *
 * Only with AMATRIX_TEST=<path>: a Unix socket at <path> takes one command
 * per line and answers "<rc> <result>" (newlines in the result as "\n").
 *
 * The commands, their arguments and their answers are those of the Amiga
 * client's ARexx port (rexx_cmds in gui/amatrix.c), so that one scenario
 * (tests/gui/run_gui.py) tests both clients.  Codes in the texts are ESC, or
 * "^" where the ARexx command shows them so.  Beyond that, for GTK only:
 *
 *   WGET/WSET/WCLICK/WSEL/WLIST name ...   any widget named with reg()
 *   MENU room item, MSGMENU, ANSWER n, GEOM, SCROLLPOS, SCROLLTOP, ...
 */
#include "app.h"
#include <gio/gio.h>
#include <gio/gunixsocketaddress.h>
#include <stdio.h>
#include <unistd.h>

static GSocketService *service;
static GHashTable *names;

GtkWidget *reg(const char *name, GtkWidget *w)
{
    if (!names) names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    g_hash_table_insert(names, g_strdup(name), w);
    gtk_widget_set_name(w, name);
    return w;
}

static GtkWidget *wid(const char *name) { return name ? g_hash_table_lookup(names, name) : NULL; }

/* ---- arguments as AmigaDOS' ReadArgs reads them: "ROOM/A,TEXT/F", /S /N /K */

#define MAXARG 8
static int parse(const char *tmpl, const char *line, char **av)
{
    char **t = g_strsplit(tmpl, ",", 0), **w;
    GPtrArray *words = g_ptr_array_new(), *starts = g_ptr_array_new();
    const char *p = line;
    int n = (int)g_strv_length(t), i, k = 0, ok = 1;
    char *names_[MAXARG];
    memset(av, 0, sizeof *av * MAXARG);
    while (*p) {
        GString *s = g_string_new(NULL);
        while (*p == ' ') p++;
        if (!*p) { g_string_free(s, TRUE); break; }
        g_ptr_array_add(starts, (gpointer)p);
        if (*p == '"') { for (p++; *p && *p != '"'; p++) g_string_append_c(s, *p); if (*p) p++; }
        else while (*p && *p != ' ') g_string_append_c(s, *p++);
        g_ptr_array_add(words, g_string_free(s, FALSE));
    }
    g_ptr_array_add(words, NULL);
    for (i = 0; i < n; i++) names_[i] = g_strndup(t[i], strcspn(t[i], "/"));
    for (w = (char **)words->pdata; w[k]; k++) {                /* keywords and switches first */
        for (i = 0; i < n; i++) {
            const char *o = t[i] + strlen(names_[i]);
            if (strcmp(names_[i], w[k]) || (!strstr(o, "/S") && !strstr(o, "/K"))) continue;
            if (strstr(o, "/S")) av[i] = g_strdup("1");
            else if (w[k + 1]) { av[i] = g_strdup(w[k + 1]); w[k + 1][0] = 1; w[k + 1][1] = 0; }
            w[k][0] = 1; w[k][1] = 0;
            break;
        }
    }
    for (i = k = 0; i < n; i++) {
        const char *o = t[i] + strlen(names_[i]);
        if (strstr(o, "/S") || strstr(o, "/K")) continue;
        while (w[k] && w[k][0] == 1) k++;
        if (strstr(o, "/F")) {                                  /* the rest of the line as it is */
            if (w[k]) { g_free(av[i]); av[i] = g_strdup(w[k][0] && !w[k + 1] ? w[k] : (char *)starts->pdata[k]); }
            break;
        }
        if (w[k]) av[i] = g_strdup(w[k++]);
        else if (strstr(o, "/A")) ok = 0;
    }
    for (i = 0; i < n; i++) g_free(names_[i]);
    for (k = 0; k < (int)words->len; k++) g_free(words->pdata[k]);
    g_ptr_array_free(words, TRUE);
    g_ptr_array_free(starts, TRUE);
    g_strfreev(t);
    return ok;
}

/* ---- the lines a chat window shows, as the MUI client's list has them */

static void add_line(GString *o, const char *t) { if (o->len) g_string_append_c(o, '|'); g_string_append(o, t); }

static GPtrArray *lines_of(ChatWin *w)
{
    GPtrArray *a = g_ptr_array_new_with_free_func(g_free);
    GList *rows = chat_rows(w), *l;
    guint i;
    for (l = rows; l; l = l->next) {
        Msg *m = l->data;
        char **t = g_strsplit(m->coded ? m->coded : "", "\n", 0), *s;
        for (i = 0; t[i]; i++) {
            if (g_str_has_suffix(t[i], "\33n")) t[i][strlen(t[i]) - 2] = 0;      /* (a line ends its codes anyway) */
            g_ptr_array_add(a, g_strdup(t[i]));
        }
        g_strfreev(t);
        if (m->kind != ROW_MSG) continue;
        if ((s = link_preview_text(w, m)) != NULL && !m->undec && !m->redacted) g_ptr_array_add(a, s);
        for (i = 0; m->is_poll && i < w->polls->len; i++)
            if (!strcmp(((Poll *)w->polls->pdata[i])->eid, m->eid)) g_ptr_array_add(a, poll_rows_text(w, w->polls->pdata[i]));
        if (m->thread_count > 0 && !w->thread_root)
            { char *f = fmt(tr(MSG_THREAD_2), 0, 0L, m->thread_count, tr(m->thread_count == 1 ? MSG_REPLY : MSG_REPLIES)); g_ptr_array_add(a, plain(f, 0)); g_free(f); }
    }
    g_list_free(rows);
    return a;
}

static ChatWin *chat_of(const char *name)
{
    Room *r = room_by_name(name);
    ChatWin *w = r ? chat_by_room(r->id) : NULL;
    if (!w && name && !strcmp(name, "Vorschau")) for (w = chats; w && !w->preview; w = w->next) ;
    return w;
}

static ChatWin *thread_of(const char *name)
{
    Room *r = room_by_name(name);
    ChatWin *w;
    for (w = chats; r && w; w = w->next) if (w->thread_root && !strcmp(w->room_id, r->id)) return w;
    return NULL;
}

static Msg *newest(ChatWin *w, int own)
{
    Msg *best = NULL;
    guint i;
    for (i = 0; i < w->msgs->len; i++) {
        Msg *m = w->msgs->pdata[i];
        if (m->kind != ROW_MSG || m->undec || m->member || m->redacted || (own >= 0 && m->own != own)) continue;
        if (!best || m->ts >= best->ts) best = m;
    }
    return best;
}

static void type(ChatWin *w, const char *t) { gtk_entry_set_text(GTK_ENTRY(w->entry), t ? t : ""); }

static void geom(GtkWidget *win, GtkWidget *inner, GString *o)
{
    int x, y, w, h, ix = 0, iy = 0;
    GtkAllocation a;
    if (gtk_widget_get_window(win)) gdk_window_get_origin(gtk_widget_get_window(win), &x, &y);   /* without the title bar */
    else gtk_window_get_position(GTK_WINDOW(win), &x, &y);
    gtk_window_get_size(GTK_WINDOW(win), &w, &h);
    g_string_append_printf(o, "%d %d %d %d", x, y, w, h);
    if (inner && gtk_widget_translate_coordinates(inner, win, 0, 0, &ix, &iy)) {
        gtk_widget_get_allocation(inner, &a);
        g_string_append_printf(o, " %d %d %d %d", ix, iy, a.width, a.height);
    }
}

static void put_widget(GtkWidget *w, GString *o)
{
    const char *c = g_object_get_data(G_OBJECT(w), "coded");
    if (c) g_string_append(o, c);
    else if (GTK_IS_ENTRY(w)) g_string_append(o, gtk_entry_get_text(GTK_ENTRY(w)));
    else if (GTK_IS_TOGGLE_BUTTON(w)) g_string_append(o, gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w)) ? "1" : "0");
    else if (GTK_IS_COMBO_BOX(w)) g_string_append_printf(o, "%d", gtk_combo_box_get_active(GTK_COMBO_BOX(w)));
    else if (GTK_IS_NOTEBOOK(w)) g_string_append_printf(o, "%d", gtk_notebook_get_current_page(GTK_NOTEBOOK(w)));
    else if (GTK_IS_LABEL(w)) g_string_append(o, gtk_label_get_text(GTK_LABEL(w)));
    else if (GTK_IS_BUTTON(w)) g_string_append(o, gtk_widget_get_sensitive(w) ? "1" : "0");
    else if (GTK_IS_WINDOW(w)) g_string_append(o, gtk_widget_get_visible(w) ? "1" : "0");
}

static int set_widget(GtkWidget *w, const char *v)
{
    if (!gtk_widget_is_sensitive(w)) return 10;
    if (GTK_IS_ENTRY(w)) gtk_entry_set_text(GTK_ENTRY(w), v);
    else if (GTK_IS_TOGGLE_BUTTON(w)) gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w), atoi(v));
    else if (GTK_IS_COMBO_BOX(w)) gtk_combo_box_set_active(GTK_COMBO_BOX(w), atoi(v));
    else if (GTK_IS_NOTEBOOK(w)) gtk_notebook_set_current_page(GTK_NOTEBOOK(w), atoi(v));
    else return 5;
    return 0;
}

static int click(const char *name)
{
    GtkWidget *w = wid(name);
    if (!w || !GTK_IS_BUTTON(w)) return 5;
    if (!gtk_widget_is_sensitive(w)) return 10;
    gtk_button_clicked(GTK_BUTTON(w));
    return 0;
}

/* a table: its rows, cells apart by tabs */
static void table_rows(GtkWidget *tv, GString *o, const char *sep)
{
    GtkTreeModel *m = gtk_tree_view_get_model(GTK_TREE_VIEW(tv));
    int n = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(tv), "cols")), i;
    GtkTreeIter it;
    gboolean ok = gtk_tree_model_get_iter_first(m, &it);
    for (; ok; ok = gtk_tree_model_iter_next(m, &it)) {
        if (o->len) g_string_append(o, "|");
        for (i = 0; i < n; i++) {
            char *mk, *t = NULL;
            gtk_tree_model_get(m, &it, i, &mk, -1);
            pango_parse_markup(mk ? mk : "", -1, 0, NULL, &t, NULL, NULL);
            g_string_append_printf(o, "%s%s", i ? sep : "", t ? t : "");
            g_free(mk); g_free(t);
        }
    }
}

static int table_mark(GtkWidget *tv, int n)
{
    GtkTreePath *p = gtk_tree_path_new_from_indices(n, -1);
    GtkTreeSelection *s = gtk_tree_view_get_selection(GTK_TREE_VIEW(tv));
    int ok;
    gtk_tree_selection_unselect_all(s);
    gtk_tree_selection_select_path(s, p);
    ok = gtk_tree_selection_path_is_selected(s, p);
    gtk_tree_path_free(p);
    return ok ? 0 : 5;
}

/* on how many lines of the layout each link shows, and where its first and
 * last part are on screen: "link:lines ..." (LINKHIT), "x y ..." (LINKPOS) */
static void link_hits(ChatWin *w, GString *o, int only)
{
    guint i, k;
    for (i = 0; i < w->links->len; i++) {
        const char *u = w->links->pdata[i], *s = g_str_has_prefix(u, "http://www.") ? u + 7 : u;
        int rows = 0;
        if (only >= 0 && (int)i != only) continue;
        for (k = 0; k < w->msgs->len; k++) {
            Msg *m = w->msgs->pdata[k];
            const char *t = m->label ? gtk_label_get_text(GTK_LABEL(m->label)) : "", *p = strstr(t, s);
            PangoLayout *l;
            int a, b, x, lx_, ly, wx, wy, ox, oy;
            PangoRectangle r;
            if (!p) continue;
            l = gtk_label_get_layout(GTK_LABEL(m->label));
            pango_layout_index_to_line_x(l, (int)(p - t) + 1, FALSE, &a, &x);
            pango_layout_index_to_line_x(l, (int)(p - t + strlen(s)) - 1, FALSE, &b, &x);
            rows += b - a + 1;
            if (only < 0) continue;
            gtk_label_get_layout_offsets(GTK_LABEL(m->label), &lx_, &ly);
            gdk_window_get_origin(gtk_widget_get_window(m->label), &ox, &oy);
            for (a = 0; a < 2; a++) {
                pango_layout_index_to_pos(l, (int)(p - t) + (a ? (int)strlen(s) - 3 : 3), &r);
                wx = ox + lx_ + PANGO_PIXELS(r.x) + 2;
                wy = oy + ly + PANGO_PIXELS(r.y) + PANGO_PIXELS(r.height) / 2;
                g_string_append_printf(o, "%s%d %d", o->len ? " " : "", wx, wy);
            }
            return;
        }
        if (rows && only < 0) g_string_append_printf(o, "%s%u:%d", o->len ? " " : "", i, rows);
    }
}

/* ---- the commands: name, arguments (as in rexx_cmds), then what they do */

enum { C_WINDOWS, C_SETTINGS, C_FOCUS, C_LISTBOX, C_OPENCHAT, C_SAY, C_ACCEPT, C_NEWCHAT, C_NEWROOM, C_INVITE, C_STATUS,
       C_CHATLINES, C_UNREADABLE, C_OLDER, C_UNREAD, C_ROOMLINE, C_REACT, C_REACTIONS, C_LEAVE, C_LASTLINE, C_PICKER, C_MUTE,
       C_MEDIA, C_SAVEMEDIA, C_OPENMEDIA, C_LINKS, C_OPENLINK, C_LINKHIT, C_REPLY, C_EDITLAST, C_DELETELAST, C_TEXTS,
       C_OPENTHREAD, C_THREADSAY, C_COPY, C_TYPING, C_READ, C_TYPE, C_ROOMINFO, C_PROFILE, C_PROFILESTATE, C_PREVIEWS,
       C_SETOPTION, C_SESSIONS, C_CHATCACHED, C_FILTER, C_SPACE, C_ROOMS, C_FAVOURITE, C_FIND, C_HITS, C_OPENPREVIEW,
       C_SUMMARY, C_PUBINFO, C_SPACEWIN, C_SPACELIST, C_SPACEADD, C_READERS, C_ATBOTTOM, C_MENUON, C_POLL, C_VOTE,
       C_POLLROWS, C_VISIBLE, C_SUGGEST, C_COMPLETE, C_SENDINPUT, C_MARK, C_ACTION, C_PINBAR, C_EDITHIST, C_NOTIFYLEVEL,
       C_KEYWORD, C_KEYWORDS, C_EXPORT, C_PASSWORD, C_ACCOUNTSTATE, C_REPLACED, C_GOREPLACEMENT, C_EDITUP, C_DRAFT, C_INPUT,
       C_SESSIONLIST, C_SESSIONSET, C_MEMBERS, C_INFOSTATE, C_INFOSET, C_INFOMEMBER, C_CLIP, C_SENDFILE, C_RECOVERY,
       C_UNLOCK, C_CHATSTATUS, C_CLOSECHAT, C_STOREPASS, C_FIRSTLINE, C_QUIT, C_HIDE,
       /* only here */
       C_LOGIN, C_WGET, C_WSET, C_WCLICK, C_WSEL, C_WLIST, C_MENU, C_ANSWER, C_GEOM, C_SCROLLPOS, C_SCROLLTOP, C_LINKPOS,
       C_ROWPOS, C_ALIVE, C_BUSY, C_TRAY, C_EMOJI, C_ICONTHEME, C_NAMESHOWN, C_WCLOSE };
static const struct { const char *name, *args; int id; } cmds[] = {
    { "WINDOWS", "", C_WINDOWS }, { "SETTINGS", "PAGE/N", C_SETTINGS }, { "FOCUS", "WHAT/A", C_FOCUS },
    { "ROOMLISTBOX", "", C_LISTBOX }, { "OPENCHAT", "ROOM/F", C_OPENCHAT }, { "SAY", "ROOM/A,TEXT/A/F", C_SAY },
    { "ACCEPT", "ROOM/F", C_ACCEPT }, { "NEWCHAT", "USER/A", C_NEWCHAT }, { "NEWROOM", "NAME/A", C_NEWROOM },
    { "INVITE", "ROOM/A,USER/A", C_INVITE }, { "STATUS", "", C_STATUS }, { "CHATLINES", "ROOM/F", C_CHATLINES },
    { "UNREADABLE", "ROOM/F", C_UNREADABLE }, { "OLDER", "ROOM/F", C_OLDER }, { "UNREAD", "ROOM/F", C_UNREAD },
    { "ROOMLINE", "ROOM/F", C_ROOMLINE }, { "REACT", "ROOM/A,NAME/A", C_REACT }, { "REACTIONS", "ROOM/F", C_REACTIONS },
    { "LEAVE", "ROOM/F", C_LEAVE }, { "LASTLINE", "ROOM/F", C_LASTLINE }, { "PICKER", "ROOM/F", C_PICKER },
    { "MUTE", "ROOM/A,OFF/S", C_MUTE }, { "MEDIA", "ROOM/F", C_MEDIA }, { "SAVEMEDIA", "ROOM/A,N/N/A,PATH/A", C_SAVEMEDIA },
    { "OPENMEDIA", "ROOM/A,N/N/A", C_OPENMEDIA }, { "LINKS", "ROOM/F", C_LINKS }, { "OPENLINK", "ROOM/A,N/N/A", C_OPENLINK },
    { "LINKHIT", "ROOM/F", C_LINKHIT }, { "REPLY", "ROOM/A,TEXT/F", C_REPLY }, { "EDITLAST", "ROOM/A,TEXT/F", C_EDITLAST },
    { "DELETELAST", "ROOM/F", C_DELETELAST }, { "TEXTS", "ROOM/A,N/N,THREAD/S", C_TEXTS }, { "OPENTHREAD", "ROOM/F", C_OPENTHREAD },
    { "THREADSAY", "ROOM/A,TEXT/F", C_THREADSAY }, { "COPY", "ROOM/F", C_COPY }, { "TYPING", "ROOM/F", C_TYPING },
    { "READ", "ROOM/F", C_READ }, { "TYPE", "ROOM/A,TEXT/F", C_TYPE }, { "ROOMINFO", "ROOM/F", C_ROOMINFO },
    { "PROFILE", "NAME/K,PICTURE/K", C_PROFILE }, { "PROFILESTATE", "", C_PROFILESTATE }, { "PREVIEWS", "ROOM/F", C_PREVIEWS },
    { "SETOPTION", "NAME/A,VALUE/N/A", C_SETOPTION }, { "SESSIONS", "", C_SESSIONS }, { "CHATCACHED", "ROOM/F", C_CHATCACHED },
    { "FILTER", "TEXT/F", C_FILTER }, { "SPACE", "NAME/F", C_SPACE }, { "ROOMS", "", C_ROOMS },
    { "FAVOURITE", "ROOM/A,OFF/S", C_FAVOURITE }, { "FIND", "TERM/F", C_FIND }, { "HITS", "", C_HITS },
    { "OPENPREVIEW", "ROOM/A", C_OPENPREVIEW }, { "SUMMARY", "ROOM/A", C_SUMMARY }, { "PUBINFO", "", C_PUBINFO },
    { "SPACEWIN", "NAME/F", C_SPACEWIN }, { "SPACELIST", "", C_SPACELIST }, { "SPACEADD", "ROOM/A,OFF/S", C_SPACEADD },
    { "READERS", "ROOM/F", C_READERS }, { "ATBOTTOM", "ROOM/F", C_ATBOTTOM }, { "MENUON", "TITLE/F", C_MENUON },
    { "POLL", "ROOM/A,QUESTION/A,ANSWERS/A,MULTI/S,HIDE/S", C_POLL }, { "VOTE", "ROOM/A,N/N/A", C_VOTE },
    { "POLLROWS", "ROOM/F", C_POLLROWS }, { "VISIBLE", "ROOM/F", C_VISIBLE }, { "SUGGEST", "ROOM/F", C_SUGGEST },
    { "COMPLETE", "ROOM/A,N/N/A", C_COMPLETE }, { "SENDINPUT", "ROOM/F", C_SENDINPUT }, { "MARK", "ROOM/A,TEXT/F", C_MARK },
    { "ACTION", "ROOM/A,WHAT/A,TO/F", C_ACTION }, { "PINBAR", "ROOM/F", C_PINBAR }, { "EDITHIST", "", C_EDITHIST },
    { "NOTIFYLEVEL", "ROOM/A,LEVEL/N", C_NOTIFYLEVEL }, { "KEYWORD", "WORD/A,OFF/S", C_KEYWORD }, { "KEYWORDS", "", C_KEYWORDS },
    { "EXPORT", "ROOM/A,PATH/A,ALL/S", C_EXPORT }, { "PASSWORD", "OLD/A,NEW/A", C_PASSWORD }, { "ACCOUNTSTATE", "", C_ACCOUNTSTATE },
    { "REPLACED", "ROOM/F", C_REPLACED }, { "GOREPLACEMENT", "ROOM/F", C_GOREPLACEMENT }, { "EDITUP", "ROOM/F", C_EDITUP },
    { "DRAFT", "ROOM/F", C_DRAFT }, { "INPUT", "ROOM/F", C_INPUT }, { "SESSIONLIST", "", C_SESSIONLIST },
    { "SESSIONSET", "N/N/A,NAME/K,PASSWORD/K", C_SESSIONSET }, { "MEMBERS", "", C_MEMBERS }, { "INFOSTATE", "", C_INFOSTATE },
    { "INFOSET", "WHAT/A,VALUE/F", C_INFOSET }, { "INFOMEMBER", "N/N/A,ACTION/A,LEVEL/N", C_INFOMEMBER }, { "CLIP", "", C_CLIP },
    { "SENDFILE", "ROOM/A,FILE/A,THREAD/S", C_SENDFILE }, { "RECOVERY", "KEY/F", C_RECOVERY }, { "UNLOCK", "PASS/F", C_UNLOCK },
    { "CHATSTATUS", "ROOM/F", C_CHATSTATUS }, { "CLOSECHAT", "ROOM/F", C_CLOSECHAT }, { "STOREPASS", "PASS/F", C_STOREPASS },
    { "FIRSTLINE", "ROOM/F", C_FIRSTLINE }, { "QUIT", "", C_QUIT }, { "HIDE", "", C_HIDE },
    { "LOGIN", "SERVER/A,USER/A,PASSWORD/A", C_LOGIN }, { "WGET", "NAME/A", C_WGET }, { "WSET", "NAME/A,VALUE/F", C_WSET },
    { "WCLICK", "NAME/A", C_WCLICK }, { "WSEL", "NAME/A,N/N/A", C_WSEL }, { "WLIST", "NAME/A", C_WLIST },
    { "MENU", "ROOM/A,ITEM/A/F", C_MENU }, { "ANSWER", "N/N/A", C_ANSWER }, { "GEOM", "WHAT/F", C_GEOM },
    { "SCROLLPOS", "ROOM/F", C_SCROLLPOS }, { "SCROLLTOP", "ROOM/F", C_SCROLLTOP }, { "LINKPOS", "ROOM/A,N/N/A", C_LINKPOS },
    { "ROWPOS", "ROOM/A,TEXT/F", C_ROWPOS }, { "ALIVE", "", C_ALIVE }, { "TRAY", "", C_TRAY }, { "WCLOSE", "NAME/A", C_WCLOSE }, { "EMOJI", "", C_EMOJI }, { "ICONTHEME", "NAME/A", C_ICONTHEME }, { "NAMESHOWN", "", C_NAMESHOWN }, { "BUSY", "ROOM/F", C_BUSY },
};

static int run(int id, char **a, GString *o)
{
    const char *a0 = a[0] ? a[0] : "", *a1 = a[1] ? a[1] : "";
    int n0 = atoi(a0), n1 = atoi(a1), i, rc;
    Room *r = room_by_name(a0);
    ChatWin *w = chat_of(a0);
    GPtrArray *l;
    char *t;
    Msg *m;

    switch (id) {                                       /* these need the chat window */
    case C_UNREADABLE: case C_CHATLINES: case C_FIRSTLINE: case C_OPENCHAT: case C_SAY: case C_TEXTS: case C_SENDFILE: break;
    case C_OLDER: case C_REACT: case C_REACTIONS: case C_LASTLINE: case C_PICKER: case C_MEDIA: case C_SAVEMEDIA:
    case C_OPENMEDIA: case C_LINKS: case C_OPENLINK: case C_LINKHIT: case C_REPLY: case C_EDITLAST: case C_DELETELAST:
    case C_OPENTHREAD: case C_COPY: case C_TYPING: case C_READ: case C_TYPE: case C_PREVIEWS: case C_CHATCACHED:
    case C_READERS: case C_ATBOTTOM: case C_VOTE: case C_POLLROWS: case C_VISIBLE: case C_SUGGEST: case C_COMPLETE:
    case C_SENDINPUT: case C_MARK: case C_ACTION: case C_PINBAR: case C_EXPORT: case C_GOREPLACEMENT: case C_EDITUP:
    case C_INPUT: case C_CHATSTATUS: case C_CLOSECHAT: case C_SCROLLPOS: case C_SCROLLTOP: case C_LINKPOS: case C_ROWPOS: case C_BUSY:
        if (!w) return 5;
        break;
    case C_ACCEPT: if (!r || !r->invited) return 5; break;
    case C_INVITE: if (!r || r->invited) return 5; break;
    case C_UNREAD: break;
    case C_ROOMLINE: case C_LEAVE: case C_MUTE: case C_ROOMINFO: case C_FAVOURITE: case C_SPACEADD: case C_POLL:
    case C_NOTIFYLEVEL: case C_REPLACED: case C_DRAFT: if (!r) return 5; break;
    }

    switch (id) {
    case C_ALIVE: break;
    case C_WCLOSE: if (!wid(a0) || !GTK_IS_WINDOW(wid(a0))) return 5; gtk_window_close(GTK_WINDOW(wid(a0))); break;
    case C_EMOJI: emoji_check(o); break;
    case C_ICONTHEME: g_object_set(gtk_settings_get_default(), "gtk-icon-theme-name", a0, NULL); break;
    case C_NAMESHOWN: g_string_append(o, name_shown()); break;
    case C_TRAY: tray_state(o); break;
    case C_WINDOWS: {
        GList *tl = gtk_window_list_toplevels(), *x;
        for (x = tl; x; x = x->next)
            if (gtk_widget_get_visible(x->data) && gtk_window_get_title(x->data)) add_line(o, gtk_window_get_title(x->data));
        g_list_free(tl);
        break;
    }
    case C_SETTINGS: {
        int h;
        if (a[0] && n0 < 0) { gtk_widget_hide(wid("settings")); break; }
        open_settings();
        if (a[0]) set_widget(wid("settings.pages"), a0);
        gtk_window_get_size(GTK_WINDOW(wid("settings")), NULL, &h);
        g_string_append_printf(o, "%d %d", h, gdk_window_get_height(gdk_get_default_root_window()));
        break;
    }
    case C_FOCUS:
        if (!strcmp(a0, "DOWN")) {
            GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(lst_rooms));
            row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(lst_rooms), row ? gtk_list_box_row_get_index(row) + 1 : 0);
            if (row) gtk_list_box_select_row(GTK_LIST_BOX(lst_rooms), row);
        } else gtk_widget_grab_focus(!strcmp(a0, "FILTER") ? str_filter : lst_rooms);
        break;
    case C_LISTBOX: {
        int x, y, ox, oy;
        GtkAllocation al;
        GdkWindow *root = gdk_get_default_root_window();
        gtk_window_present(GTK_WINDOW(win_main));
        gdk_window_get_origin(gtk_widget_get_window(win_main), &ox, &oy);
        gtk_widget_translate_coordinates(lst_rooms, win_main, 0, 0, &x, &y);
        gtk_widget_get_allocation(lst_rooms, &al);
        g_string_append_printf(o, "%d %d %d %d %d %d", ox + x, oy + y, al.width, al.height, gdk_window_get_width(root), gdk_window_get_height(root));
        break;
    }
    case C_OPENCHAT: {
        GtkListBoxRow *row;
        if (!r) return 5;
        if (r->invited) return 10;
        uniconify();
        select_room(r->id);
        row = gtk_list_box_get_selected_row(GTK_LIST_BOX(lst_rooms));
        if (row) g_signal_emit_by_name(lst_rooms, "row-activated", row);      /* as a tap on its row */
        else open_chat(r->id);
        break;
    }
    case C_SAY:
        if (!r) return 5;
        if (!w) { open_chat(r->id); w = chat_by_room(r->id); }
        if (!w) return 10;
        type(w, a1);
        gtk_button_clicked(GTK_BUTTON(w->send));
        break;
    case C_ACCEPT: accept_invite(r->id, 1); break;
    case C_NEWCHAT: case C_NEWROOM:
        if (!my_user) return 10;
        do_action(id == C_NEWCHAT ? ID_NEWCHAT : ID_NEWROOM, NULL, win_main);
        set_widget(wid(id == C_NEWCHAT ? "newchat.user" : "newroom.name"), a0);
        return click(id == C_NEWCHAT ? "newchat.go" : "newroom.go");
    case C_INVITE:
        if (!w) { open_chat(r->id); w = chat_by_room(r->id); }
        if (!w) return 10;
        gtk_button_clicked(GTK_BUTTON(w->inviteb));
        set_widget(wid("invite.user"), a1);
        return click("invite.go");
    case C_STATUS: {
        int inv = 0;
        for (i = 0; i < n_rooms; i++) inv += rooms[i].invited;
        g_string_append_printf(o, "%s|rooms=%d|invites=%d", status_text ? status_text : "", n_rooms, inv);
        break;
    }
    case C_CHATLINES:
        if (!w) { g_string_append(o, "-1"); break; }
        l = lines_of(w);
        g_string_append_printf(o, "%u", l->len);
        g_ptr_array_unref(l);
        break;
    case C_UNREADABLE: g_string_append_printf(o, "%d", w ? w->n_undec : -1); break;
    case C_OLDER:
        if (!gtk_widget_get_sensitive(w->older)) return 10;
        gtk_button_clicked(GTK_BUTTON(w->older));
        break;
    case C_UNREAD: g_string_append_printf(o, "%d", r ? r->unread : -1); break;
    case C_ROOMLINE:
        t = !r->invited && draft_of(r->id) ? fmt(tr(MSG_DRAFT_2), draft_of(r->id)) : second_line(r);
        g_string_append(o, t);
        g_free(t);
        if (r->unread) g_string_append_printf(o, " (%d%s)", r->unread, r->highlights ? " @" : "");
        g_string_append(o, r->replacement ? tr(MSG_REPLACED_2) : is_muted(r->id) ? tr(MSG_MUTED_2) : "");
        break;
    case C_REACT: {
        static const struct { const char *n, *k; } key[] = { { "thumbsup", "\360\237\221\215" }, { "heart", "\342\235\244\357\270\217" },
            { "joy", "\360\237\230\202" }, { "tada", "\360\237\216\211" } };
        if (!(m = newest(w, 0))) return 10;
        for (i = 0; i < (int)G_N_ELEMENTS(key); i++) if (!strcmp(key[i].n, a1)) { react_toggle(w, m->eid, key[i].k); return 0; }
        return 10;
    }
    case C_REACTIONS: {
        GList *rows = chat_rows(w), *x;
        for (x = rows; x; x = x->next) {
            m = x->data;
            if (m->kind != ROW_MSG || !m->eid) continue;
            t = reactions_text(w, m->eid, 1);
            if (*t) g_string_append_printf(o, "%s%s", o->len ? " | " : "", t);
            g_free(t);
        }
        g_list_free(rows);
        break;
    }
    case C_LEAVE: leave_room(r->id, 0, win_main); break;
    case C_LASTLINE: case C_FIRSTLINE:
        if (!w) break;
        l = lines_of(w);
        if (id == C_LASTLINE && l->len) { t = coded_esc(l->pdata[l->len - 1]); g_string_append(o, t); g_free(t); }
        else {
            GList *rows = chat_rows(w), *x;
            for (x = rows; x && ((Msg *)x->data)->kind == ROW_SEP; x = x->next) ;
            if (x && ((Msg *)x->data)->coded) g_string_append(o, ((Msg *)x->data)->coded);
            g_list_free(rows);
        }
        g_ptr_array_unref(l);
        break;
    case C_PICKER: gtk_button_clicked(GTK_BUTTON(w->reactb)); break;
    case C_MUTE: set_muted(r->id, !a[1]); save_prefs(); redraw_rooms(); break;
    case C_MEDIA:
        for (i = 0; i < (int)w->media->len; i++) {
            Media *x = w->media->pdata[i];
            g_string_append_printf(o, "%s%s:%d:%d", i ? "|" : "", x->name, x->state, x->pix != NULL);
        }
        break;
    case C_SAVEMEDIA: save_media(w, n1, a[2]); break;
    case C_OPENMEDIA: open_media(w, n1); break;
    case C_LINKS: for (i = 0; i < (int)w->links->len; i++) g_string_append_printf(o, "%s%s", i ? " " : "", (char *)w->links->pdata[i]); break;
    case C_OPENLINK: return n1 >= 0 && n1 < (int)w->links->len && open_link(w->links->pdata[n1], w->win, 1) ? 0 : 10;
    case C_LINKHIT: link_hits(w, o, -1); break;
    case C_LINKPOS: link_hits(w, o, n1); break;
    case C_REPLY: case C_EDITLAST:
        if (!(m = newest(w, id == C_EDITLAST))) return 5;
        mark_msg(w, m);
        gtk_button_clicked(GTK_BUTTON(id == C_REPLY ? w->replyb : w->editb));
        type(w, a1);
        gtk_button_clicked(GTK_BUTTON(w->send));
        mark_msg(w, NULL);
        break;
    case C_DELETELAST:
        if (!(m = newest(w, 1))) return 5;
        mark_msg(w, m);
        test_answer = 1;
        gtk_button_clicked(GTK_BUTTON(w->delb));
        mark_msg(w, NULL);
        break;
    case C_TEXTS: {
        int want = a[1] ? n1 : 10, k;
        if (a[2]) w = thread_of(a0);
        if (!w) return 5;
        l = lines_of(w);
        for (k = MAX(0, (int)l->len - want); k < (int)l->len; k++) { t = coded_esc(l->pdata[k]); add_line(o, t); g_free(t); }
        g_ptr_array_unref(l);
        break;
    }
    case C_OPENTHREAD: {
        Msg *best = NULL;
        for (i = 0; i < (int)w->msgs->len; i++) { m = w->msgs->pdata[i]; if (m->thread_count > 0 && (!best || m->ts > best->ts)) best = m; }
        if (!best) return 10;
        open_chat_ex(w->room_id, best->eid, NULL);
        break;
    }
    case C_THREADSAY:
        if (!(w = thread_of(a0))) return 5;
        type(w, a1);
        gtk_button_clicked(GTK_BUTTON(w->send));
        break;
    case C_COPY: if (!(m = w->marked ? w->marked : newest(w, -1))) return 5; copy_msg(w, m); break;
    case C_CLIP:
        t = gtk_clipboard_wait_for_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
        g_string_append(o, t ? t : "");
        g_free(t);
        break;
    case C_TYPING: g_string_append(o, w->typing ? w->typing : ""); break;
    case C_READ: { int n = 0; for (i = 0; i < (int)w->msgs->len; i++) n += ((Msg *)w->msgs->pdata[i])->read; g_string_append_printf(o, "%d", n); break; }
    case C_TYPE: type(w, a1); break;
    case C_ROOMINFO: open_info(r->id); break;
    case C_MEMBERS: {
        GString *x = g_string_new(NULL);
        char **row, **c;
        table_rows(wid("info.members"), x, "\t");
        row = g_strsplit(x->str, "|", 0);
        for (i = 0; row[i]; i++) if ((c = g_strsplit(row[i], "\t", 3)) != NULL) { if (c[0] && c[1]) g_string_append_printf(o, "%s%s:%s", i ? "|" : "", c[0], c[1]); g_strfreev(c); }
        g_strfreev(row);
        g_string_free(x, TRUE);
        break;
    }
    case C_INFOSTATE: {
        static const char *const w_[] = { "info.name", "info.topic", "info.join", "info.history", "info.encrypted", "info.text" };
        for (i = 0; i < 6; i++) { if (i) g_string_append_c(o, '|'); put_widget(wid(w_[i]), o); }
        break;
    }
    case C_INFOSET:
        t = g_strconcat("info.", a0, NULL);
        rc = wid(t) ? set_widget(wid(t), a1) : 5;
        g_free(t);
        return rc ? rc : click("info.save");
    case C_INFOMEMBER:
        if (table_mark(wid("info.members"), n0)) return 5;
        test_answer = 1;
        if (!strcmp(a1, "role")) { test_answer = -1; if ((rc = set_widget(wid("info.role"), a[2] ? a[2] : "0")) != 0) return rc; return click("info.assign"); }
        t = g_strconcat("info.", a1, NULL);
        rc = click(t);
        g_free(t);
        return rc;
    case C_PROFILE:
        open_profile();
        if (a[0]) amx_async_set_profile(A, "name", a0, TAG_SETPROF);
        if (a[1]) amx_async_set_profile(A, "avatar", a1, TAG_SETPROF);
        amx_async_profile(A, TAG_PROFILE);
        break;
    case C_PROFILESTATE: {
        GtkWidget *b = gtk_widget_get_parent(wid("profile.name"));
        (void)b;
        put_widget(wid("profile.name"), o);
        g_string_append_printf(o, "|%d|", GPOINTER_TO_INT(g_object_get_data(G_OBJECT(wid("profile")), "picture")));
        put_widget(wid("profile.text"), o);
        break;
    }
    case C_PREVIEWS:
        for (i = 0; i < (int)w->msgs->len; i++) {
            m = w->msgs->pdata[i];
            if (m->kind == ROW_MSG && !m->undec && !m->member && (t = link_preview_text(w, m)) != NULL) { add_line(o, t + 2); g_free(t); }
        }
        break;
    case C_SETOPTION: {
        static const struct { const char *n; int *v; } opt[] = { { "linkprev", &opt_linkprev }, { "linkprev_enc", &opt_linkprev_enc },
            { "typing", &opt_typing }, { "previews", &opt_previews }, { "avatars", &opt_avatars }, { "joins", &opt_joins },
            { "24h", &opt_24h }, { "compact", &opt_compact }, { "readers", &opt_readers } };
        for (i = 0; i < (int)G_N_ELEMENTS(opt); i++) if (!strcmp(opt[i].n, a0)) { *opt[i].v = n1; rerender_windows(); redraw_rooms(); return 0; }
        return 5;
    }
    case C_SESSIONS: open_sessions(); break;
    case C_SESSIONLIST: {
        GString *x = g_string_new(NULL);
        char **row, **c;
        table_rows(wid("sessions.list"), x, "\t");
        row = g_strsplit(x->str, "|", 0);
        for (i = 0; row[i]; i++) {
            c = g_strsplit(row[i], "\t", 4);
            if (g_strv_length(c) == 4) g_string_append_printf(o, "%s%s:%s:%s", i ? "|" : "", c[0], c[1],
                !strcmp(c[3], tr(MSG_THIS_ONE)) ? "current" : !strcmp(c[3], tr(MSG_VERIFIED)) ? "verified" : "unverified");
            g_strfreev(c);
        }
        g_strfreev(row);
        g_string_free(x, TRUE);
        break;
    }
    case C_SESSIONSET:
        if (table_mark(wid("sessions.list"), n0)) return 5;
        if (a[1]) { set_widget(wid("sessions.name"), a1); if ((rc = click("sessions.rename")) != 0) return rc; }
        if (a[2]) { set_widget(wid("sessions.password"), a[2]); test_answer = 1; rc = click("sessions.delete"); test_answer = -1; return rc; }
        break;
    case C_CHATCACHED: g_string_append_printf(o, "%d", w->n_cached); break;
    case C_FILTER: gtk_entry_set_text(GTK_ENTRY(str_filter), a0); break;
    case C_SPACE:
        if (!*a0) { gtk_combo_box_set_active(GTK_COMBO_BOX(cyc_space), 0); break; }
        for (i = 0; i < n_spaces; i++) if (r && !strcmp(space_ids[i], r->id)) { gtk_combo_box_set_active(GTK_COMBO_BOX(cyc_space), i + 1); return 0; }
        return 5;
    case C_ROOMS:
        for (i = 0; ; i++) {
            GtkListBoxRow *row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(lst_rooms), i);
            Room *x;
            if (!row) break;
            x = room_by_id(g_object_get_data(G_OBJECT(row), "room"));
            if (!x || !gtk_widget_get_child_visible(GTK_WIDGET(row))) continue;
            add_line(o, x->name);
            if (x->favourite) g_string_append_c(o, '*');
        }
        break;
    case C_FAVOURITE: amx_async_set_tag(A, r->id, "m.favourite", !a[1], TAG_TAG); break;
    case C_FIND:
        do_action(ID_FIND, NULL, win_main);
        set_widget(wid("find.term"), a0);
        set_widget(wid("find.where"), "0");
        return click("find.go");
    case C_HITS: {
        GString *x = g_string_new(NULL);
        char **row, **c;
        table_rows(wid("find.hits"), x, "\t");
        row = g_strsplit(x->str, "|", 0);
        for (i = 0; row[i]; i++) { c = g_strsplit(row[i], "\t", 3); if (g_strv_length(c) == 3) g_string_append_printf(o, "%s%s:%s", i ? "|" : "", c[1], c[2]); g_strfreev(c); }
        g_strfreev(row);
        g_string_free(x, TRUE);
        break;
    }
    case C_OPENPREVIEW: open_preview(a0, NULL); break;
    case C_SUMMARY: amx_async_room_summary(A, a0, TAG_SUMMARY); break;
    case C_PUBINFO: put_widget(wid("join.info"), o); break;
    case C_SPACEWIN: if (!r || !r->is_space) return 5; open_space_window(r->id); break;
    case C_SPACELIST: {
        GString *x = g_string_new(NULL);
        char **row, **c;
        table_rows(wid("spacewin.list"), x, "\t");
        row = g_strsplit(x->str, "|", 0);
        for (i = 0; row[i]; i++) {
            c = g_strsplit(row[i], "\t", 3);
            if (g_strv_length(c) == 3) g_string_append_printf(o, "%s%s:%s", i ? "|" : "", c[0], i == 0 ? "space" : !strcmp(c[2], tr(MSG_JOINED)) ? "joined" : "-");
            g_strfreev(c);
        }
        g_strfreev(row);
        g_string_free(x, TRUE);
        break;
    }
    case C_SPACEADD: {
        if (!gtk_widget_get_visible(wid("spacewin"))) return 5;
        if (a[1]) return 5;
        select_room(r->id);
        return click("spacewin.add");
    }
    case C_READERS:
        for (i = 0; i < (int)w->msgs->len; i++)
            if ((m = w->msgs->pdata[i])->readers) {
                char *f = fmt(tr(MSG_808080_READ_BY), m->readers), *p = plain(f, 0);
                add_line(o, g_strstrip(p));
                g_free(f); g_free(p);
            }
        break;
    case C_ATBOTTOM: g_string_append(o, chat_at_bottom(w) ? "1" : "0"); break;
    case C_MENUON: if ((i = menu_item_enabled(a0)) < 0) return 5; g_string_append(o, i ? "1" : "0"); break;
    case C_POLL:
        open_chat(r->id);
        if (!(w = chat_by_room(r->id))) return 10;
        do_action(ID_POLLNEW, w, w->win);
        set_widget(wid("poll.question"), a1);
        {
            char **x = g_strsplit(a[2], "|", 6), nm[16];
            for (i = 0; x[i]; i++) { g_snprintf(nm, sizeof nm, "poll.answer%d", i + 1); set_widget(wid(nm), x[i]); }
            g_strfreev(x);
        }
        set_widget(wid("poll.several"), a[3] ? "1" : "0");
        set_widget(wid("poll.hide"), a[4] ? "1" : "0");
        return click("poll.send");
    case C_VOTE: if (!w->polls->len) return 5; poll_click(w, w->polls->pdata[w->polls->len - 1], n1, 0); break;
    case C_POLLROWS: for (i = 0; i < (int)w->polls->len; i++) { t = poll_rows_text(w, w->polls->pdata[i]); add_line(o, t); g_free(t); } break;
    case C_VISIBLE: {                                   /* "marker|first|text of the first line shown" */
        GList *rows = chat_rows(w), *x;
        double v = gtk_adjustment_get_value(w->adj);
        int k = 0, mark = -1, first = -1;
        const char *ft = "";
        for (x = rows; x; x = x->next, k++) {
            GtkAllocation al;
            m = x->data;
            gtk_widget_get_allocation(m->row, &al);
            if (m->kind == ROW_NEW && al.y + al.height > v && al.y < v + gtk_adjustment_get_page_size(w->adj)) mark = k;   /* in view */
            if (first < 0 && al.y + al.height > v) { first = k; ft = m->coded ? m->coded : ""; }
        }
        t = plain(ft, 0);
        g_string_append_printf(o, "%d|%d|%s", mark, first, t);
        g_free(t);
        g_list_free(rows);
        break;
    }
    case C_SUGGEST: for (i = 0; i < w->n_sugg; i++) add_line(o, w->stext[i]); break;
    case C_COMPLETE: if (n1 >= w->n_sugg) return 5; gtk_button_clicked(GTK_BUTTON(w->sbtn[n1])); break;
    case C_SENDINPUT: gtk_widget_activate(w->entry); break;
    case C_MARK: {
        Msg *best = NULL;
        for (i = 0; i < (int)w->msgs->len; i++) {
            m = w->msgs->pdata[i];
            if (m->kind == ROW_MSG && !m->undec && !m->member && !m->redacted && m->body && strstr(m->body, a1) && (!best || m->ts > best->ts)) best = m;
        }
        if (!best) return 5;
        gtk_window_present(GTK_WINDOW(w->win));
        last_chat = w;
        mark_msg(w, best);
        break;
    }
    case C_ACTION: {
        static const struct { const char *n; int id; } act[] = { { "pin", ID_PIN }, { "quote", ID_QUOTE }, { "copylink", ID_COPYLINK },
            { "edithist", ID_EDITHIST }, { "mention", ID_P_MENTION }, { "copyid", ID_P_COPYID }, { "report", ID_REPORT }, { "forward", ID_FWD } };
        if (!w->marked) return 5;
        if (!strcmp(a1, "report")) test_answer = 1;                          /* "Spam" */
        for (i = 0; i < (int)G_N_ELEMENTS(act); i++) if (!strcmp(act[i].n, a1)) break;
        if (i == (int)G_N_ELEMENTS(act)) return 5;
        do_action(act[i].id, w, w->win);
        if (act[i].id == ID_FWD) {
            GString *x = g_string_new(NULL);
            char **row;
            table_rows(wid("forward.list"), x, "\t");
            row = g_strsplit(x->str, "|", 0);
            for (i = 0; row[i] && strcmp(row[i], a[2] ? a[2] : ""); i++) ;
            rc = row[i] ? table_mark(wid("forward.list"), i) : 5;
            g_strfreev(row);
            g_string_free(x, TRUE);
            return rc ? rc : click("forward.go");
        }
        break;
    }
    case C_PINBAR: if (gtk_widget_get_visible(w->pinbar) && w->coded_pin) g_string_append(o, w->coded_pin); break;
    case C_EDITHIST: table_rows(wid("history.list"), o, "\t"); break;
    case C_NOTIFYLEVEL: if (a[1]) amx_async_room_notify(A, r->id, n1, TAG_CMD); g_string_append_printf(o, "%d", r->notify); break;
    case C_KEYWORD:
        amx_async_keyword(A, a0, !a[1], TAG_KEYWORDS);
        break;
    case C_KEYWORDS: table_rows(wid("settings.keywords"), o, "\t"); break;
    case C_EXPORT: export_chat(w, a1, a[2] != NULL); break;
    case C_PASSWORD:
        do_action(ID_ACCOUNT, NULL, win_main);
        set_widget(wid("account.old"), a0); set_widget(wid("account.new"), a1); set_widget(wid("account.again"), a1);
        return click("account.change");
    case C_ACCOUNTSTATE: put_widget(wid("account.text"), o); break;
    case C_REPLACED: {
        Room *nr = r->replacement ? room_by_id(r->replacement) : NULL;
        g_string_append(o, !r->replacement ? "" : !w || !gtk_widget_get_visible(w->tombbar) ? "(no bar)" : nr ? nr->name : r->replacement);
        break;
    }
    case C_GOREPLACEMENT: gtk_button_clicked(GTK_BUTTON(w->tombbar)); break;
    case C_EDITUP: edit_newest_own(w); break;
    case C_DRAFT: g_string_append(o, draft_of(r->id) ? draft_of(r->id) : ""); break;
    case C_INPUT: g_string_append(o, gtk_entry_get_text(GTK_ENTRY(w->entry))); break;
    case C_SENDFILE: if (a[2]) w = thread_of(a0); if (!w) return 5; send_file(w, a1); break;
    case C_RECOVERY:
        if (!my_user) return 10;
        do_action(ID_RECOVERY, NULL, win_main);
        set_widget(wid("recovery.key"), a0);
        return click("recovery.go");
    case C_UNLOCK:
        if (!gtk_widget_get_visible(wid("unlock"))) return 5;
        set_widget(wid("unlock.password"), a0);
        return click("unlock.go");
    case C_STOREPASS:
        if (!my_user) return 10;
        do_action(ID_STOREPASS, NULL, win_main);
        if (!*a0) return click("storepass.remove");
        set_widget(wid("storepass.password"), a0); set_widget(wid("storepass.again"), a0);
        return click("storepass.set");
    case C_CHATSTATUS: g_string_append(o, w->coded_status ? w->coded_status : ""); break;
    case C_CLOSECHAT: gtk_window_close(GTK_WINDOW(w->win)); break;
    case C_QUIT: gtk_main_quit(); break;
    case C_HIDE: do_action(ID_ICONIFY, NULL, win_main); break;
    case C_LOGIN:
        if (!gtk_widget_get_visible(wid("login"))) show_login(NULL);
        set_widget(wid("login.server"), a0); set_widget(wid("login.user"), a1); set_widget(wid("login.password"), a[2]);
        return click("login.go");
    case C_WGET: if (!wid(a0)) return 5; put_widget(wid(a0), o); break;
    case C_WSET: return wid(a0) ? set_widget(wid(a0), a1) : 5;
    case C_WCLICK: return click(a0);
    case C_WSEL: return wid(a0) ? table_mark(wid(a0), n1) : 5;
    case C_WLIST: if (!wid(a0)) return 5; table_rows(wid(a0), o, "\t"); break;
    case C_MENU: {                                       /* through the menu item itself; room "-": the main window's */
        GtkWidget **items = NULL, *bar;
        GList *top, *x, *sub, *y;
        rc = 5;
        (void)items;
        bar = w ? g_object_get_data(G_OBJECT(w->win), "menubar") : wid("menu");
        top = gtk_container_get_children(GTK_CONTAINER(bar));
        for (x = top; x && rc == 5; x = x->next) {
            sub = gtk_container_get_children(GTK_CONTAINER(gtk_menu_item_get_submenu(x->data)));
            for (y = sub; y && rc == 5; y = y->next) {
                const char *lb = gtk_menu_item_get_label(y->data);
                if (!lb || strncmp(lb, a1, strlen(a1)) || !*lb) continue;
                rc = gtk_widget_get_sensitive(y->data) ? 0 : 10;
                if (!rc) gtk_menu_item_activate(y->data);
            }
            g_list_free(sub);
        }
        g_list_free(top);
        return rc;
    }
    case C_ANSWER: test_answer = n0; break;
    case C_GEOM:
        if (!strcmp(a0, "main")) geom(win_main, NULL, o);
        else if (!strncmp(a0, "del ", 4) && chat_of(a0 + 4)) geom(chat_of(a0 + 4)->win, chat_of(a0 + 4)->delb, o);
        else if (!strncmp(a0, "attach ", 7) && chat_of(a0 + 7)) geom(chat_of(a0 + 7)->win, chat_of(a0 + 7)->attachb, o);
        else if (w) geom(w->win, w->entry, o);
        else if (wid(a0) && GTK_IS_WINDOW(wid(a0))) geom(wid(a0), NULL, o);
        else if (!strncmp(a0, "min ", 4)) {              /* how narrow can it get */
            GtkWidget *x = !strcmp(a0 + 4, "main") ? win_main : chat_of(a0 + 4) ? chat_of(a0 + 4)->win : NULL;
            int mn = 0;
            if (!x) return 5;
            gtk_widget_get_preferred_width(gtk_bin_get_child(GTK_BIN(x)), &mn, NULL);
            g_string_append_printf(o, "%d", mn);
        }
        else if (wid(a0)) geom(gtk_widget_get_toplevel(wid(a0)), wid(a0), o);
        else return 5;
        break;
    case C_SCROLLPOS:
        g_string_append_printf(o, "%.0f %.0f %.0f", gtk_adjustment_get_value(w->adj), gtk_adjustment_get_upper(w->adj), gtk_adjustment_get_page_size(w->adj));
        break;
    case C_BUSY: g_string_append_printf(o, "%d|%d|%s", w->loading || w->loading_older, w->at_start, w->coded_status ? w->coded_status : ""); break;
    case C_SCROLLTOP: gtk_adjustment_set_value(w->adj, 0); break;
    case C_ROWPOS:                                       /* where the newest message with this text is on screen */
        for (i = (int)w->msgs->len - 1; i >= 0; i--) {
            int ox, oy;
            GtkAllocation al;
            m = w->msgs->pdata[i];
            if (m->kind != ROW_MSG || !m->coded || !strstr(m->coded, a1)) continue;
            gdk_window_get_origin(gtk_widget_get_window(m->row), &ox, &oy);
            gtk_widget_get_allocation(m->row, &al);
            if (!gtk_widget_get_has_window(m->row)) { ox += al.x; oy += al.y; }
            g_string_append_printf(o, "%d %d %d %d", ox, oy, al.width, al.height);
            return 0;
        }
        return 5;
    default: return 30;
    }
    return 0;
}

static int test_cmd(const char *line, GString *o)
{
    char *name = g_strndup(line, strcspn(line, " ")), *a[MAXARG];
    const char *rest = line + strlen(name);
    int rc = 30;
    unsigned i, k;
    while (*rest == ' ') rest++;
    for (i = 0; i < G_N_ELEMENTS(cmds); i++)
        if (!strcmp(cmds[i].name, name)) {
            rc = parse(cmds[i].args, rest, a) ? 0 : 20;
            if (!rc) rc = A || cmds[i].id == C_LOGIN || cmds[i].id == C_WGET || cmds[i].id == C_WSET || cmds[i].id == C_WCLICK
                          || cmds[i].id == C_STATUS || cmds[i].id == C_WINDOWS || cmds[i].id == C_QUIT || cmds[i].id == C_GEOM
                          || cmds[i].id == C_ALIVE || cmds[i].id == C_EMOJI || cmds[i].id == C_MENUON || cmds[i].id == C_ANSWER ? run(cmds[i].id, a, o) : 10;
            for (k = 0; k < MAXARG; k++) g_free(a[k]);
            break;
        }
    g_free(name);
    flush_chats();
    return rc;
}

static void test_line(GObject *src, GAsyncResult *res, gpointer data)
{
    GDataInputStream *in = G_DATA_INPUT_STREAM(src);
    GSocketConnection *conn = data;
    char *line = g_data_input_stream_read_line_finish(in, res, NULL, NULL);
    GString *o, *reply;
    const char *p;
    if (!line) { g_object_unref(in); g_object_unref(conn); return; }
    o = g_string_new(NULL);
    reply = g_string_new(NULL);
    g_string_append_printf(reply, "%d ", test_cmd(line, o));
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

void test_init(void)
{
    const char *path = getenv("AMATRIX_TEST");
    GSocketAddress *a;
    if (!path || !*path) return;
    unlink(path);
    service = g_socket_service_new();
    a = g_unix_socket_address_new(path);
    if (!g_socket_listener_add_address(G_SOCKET_LISTENER(service), a, G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_DEFAULT, NULL, NULL, NULL))
        g_printerr("amatrix: test socket %s not opened\n", path);
    g_object_unref(a);
    g_signal_connect(service, "incoming", G_CALLBACK(test_incoming), NULL);
    g_socket_service_start(service);
}
