/* chat.c - chat windows (and thread windows) of the GTK client.
 *
 * Every message is one row of a GtkListBox with real widgets in it: the text
 * (quote, time, name, body), its pictures and files, the link preview, "read
 * by", the answers of a poll, the thread button and the reactions.  Events
 * only change the data and mark rows as dirty; flush_chats() renders them
 * once after each batch, so a page of history is laid out once.
 */
#include "app.h"
#include <stdio.h>
#include <time.h>
#include "cJSON.h"
#include "markdown.h"
#include "richtext.h"

#define ORNULL(s) ((s) ? g_strdup(s) : NULL)

static GQueue q_send = G_QUEUE_INIT, q_invite = G_QUEUE_INIT;   /* the results come in this order */
static guint flush_id;

/* ---------------------------------------------------------------- lookup */

ChatWin *chat_by_room(const char *id)
{
    ChatWin *w;
    for (w = chats; id && w; w = w->next) if (!w->thread_root && !strcmp(w->room_id, id)) return w;
    return NULL;
}

ChatWin *chat_thread(const char *room, const char *root)
{
    ChatWin *w;
    for (w = chats; w; w = w->next)
        if (w->thread_root && !strcmp(w->room_id, room) && !strcmp(w->thread_root, root)) return w;
    return NULL;
}

int chat_alive(ChatWin *w)
{
    ChatWin *c;
    for (c = chats; c; c = c->next) if (c == w) return 1;
    return 0;
}

/* the chat window the user works in: the active one, else the last one */
ChatWin *current_chat(void)
{
    ChatWin *w;
    for (w = chats; w; w = w->next) if (gtk_window_is_active(GTK_WINDOW(w->win))) return w;
    return last_chat && chat_alive(last_chat) ? last_chat : chats;
}

/* "room" or "room\tthread root": which window a pending send belongs to */
static char *win_key(ChatWin *w) { return w->thread_root ? g_strconcat(w->room_id, "\t", w->thread_root, NULL) : g_strdup(w->room_id); }

static ChatWin *win_of_key(char *key)
{
    char *tab = key ? strchr(key, '\t') : NULL;
    if (!tab) return key ? chat_by_room(key) : NULL;
    *tab = 0;
    return chat_thread(key, tab + 1);
}

Msg *find_msg(ChatWin *w, const char *eid)
{
    Msg *m = eid ? g_hash_table_lookup(w->by_eid, eid) : NULL;
    return m && m->kind == ROW_MSG && !m->undec && !m->member ? m : NULL;
}

/* ---------------------------------------------------------------- rendering */

static gboolean flush_idle(gpointer d)
{
    (void)d;
    flush_id = 0;
    flush_chats();
    return G_SOURCE_REMOVE;
}

static void dirty(ChatWin *w, Msg *m)
{
    if (m) m->dirty = 1;
    w->any_dirty = 1;
    if (!flush_id) flush_id = g_idle_add_full(GTK_PRIORITY_RESIZE - 5, flush_idle, NULL, NULL);
}

static Poll *poll_by_eid(ChatWin *w, const char *eid)
{
    guint i;
    for (i = 0; eid && i < w->polls->len; i++) if (!strcmp(((Poll *)w->polls->pdata[i])->eid, eid)) return w->polls->pdata[i];
    return NULL;
}

/* a button label as a plain word: "_Picture ..." -> "Picture" */
static char *plain_label(const char *s)
{
    char *t = plain(s, 0);
    if (g_str_has_suffix(t, " ...")) t[strlen(t) - 4] = 0;
    return t;
}

/* a sender's text, ready for coded texts: no codes of theirs, the style
 * marks of richtext.c as ours */
static char *body_coded(const Msg *m)
{
    char *rich = m->formatted && !m->media ? amx_rich_from_html(m->formatted) : NULL;
    char *t = clean(rich && *rich ? rich : m->body), *p, *d;
    free(rich);
    for (p = d = t; *p; p++) {
        if (*p == RICH_MARK) {
            if (p[1] && strchr("biun", p[1])) *d++ = '\33';
            continue;
        }
        *d++ = *p;
    }
    *d = 0;
    return t;
}

/* "» Name: the beginning of the message" for a reply */
char *quote_line(ChatWin *w, const char *eid)
{
    Msg *m = find_msg(w, eid);
    char *name, *body, *p, *r;
    if (!m) return g_strdup(tr(MSG_AN_OLDER_MESSAGE));
    name = clean(m->name);
    body = m->redacted ? g_strdup(tr(MSG_DELETED)) : clean(m->body);
    for (p = body; *p; p++) if (*p == '\n') *p = ' ';
    if (g_utf8_strlen(body, -1) > 60) {
        char *cut = g_utf8_substring(body, 0, 57);
        g_free(body);
        body = g_strconcat(cut, "...", NULL);
        g_free(cut);
    }
    r = fmt(tr(MSG_X), name, body);
    g_free(name); g_free(body);
    return r;
}

static int is_type(const Msg *m, const char *t) { return m->msgtype && !strcmp(m->msgtype, t); }

/* the text of a row: quote, time, name, body, "(edited)" (as format_event()
 * and message_text() of the MUI client) */
static char *message_text(ChatWin *w, const Msg *m)
{
    char *name = clean(m->name ? m->name : m->sender), tbuf[48] = "", t0[32] = "", *body = NULL, *out, *t, vb[24];
    if (m->ts > 0) {
        time_t tt = (time_t)(m->ts / 1000);
        struct tm tm;
        localtime_r(&tt, &tm);
        clock_text(&tm, t0, sizeof t0 - 1);
        g_strlcat(t0, " ", sizeof t0);
        g_strlcpy(tbuf, t0, sizeof tbuf);
    }
    if (m->undec) {
        if (m->reason && !strcmp(m->reason, "UNKNOWN_MESSAGE_INDEX")) out = fmt(tr(MSG_ENCRYPTED_THE_KEY_ONLY_STARTS), tbuf, name);
        else if (!m->reason || !strcmp(m->reason, "no key")) out = fmt(tr(MSG_ENCRYPTED_NO_KEY_ON_THIS), tbuf, name);
        else out = fmt(tr(MSG_ENCRYPTED_NOT_READABLE), tbuf, name, m->reason);
        g_free(name);
        return out;
    }
    if (m->member) {
        const char *b = m->body ? m->body : "";
        char *who = clean(m->sender && !strcmp(m->sender, m->member) && m->name ? m->name : m->member);
        out = fmt("%s\33i%s %s", tbuf, who, !strcmp(b, "join") ? tr(MSG_IS_IN_THE_ROOM) : !strcmp(b, "leave") ? tr(MSG_LEFT_THE_ROOM)
                  : !strcmp(b, "invite") ? tr(MSG_WAS_INVITED) : !strcmp(b, "ban") ? tr(MSG_WAS_BANNED) : b);
        g_free(who); g_free(name);
        return out;
    }
    if (m->redacted) {
        out = fmt("%s\33b%s:\33n \33i%s", tbuf, name, tr(MSG_MESSAGE_DELETED));
        g_free(name);
        return out;
    }
    if (m->mention && !m->own) g_snprintf(tbuf, sizeof tbuf, "\33b@\33n %s", t0);
    body = body_coded(m);
    if (is_type(m, "m.emote")) out = fmt("%s\33i* %s %s", tbuf, name, body);
    else if (is_type(m, "m.location")) out = fmt(tr(MSG_LOCATION), tbuf, name, body);
    else if (m->is_poll) out = fmt(tr(MSG_POLL), tbuf, name, body);
    else if (is_type(m, "m.audio") && m->media && amx_media_info(m->media, 0, "voice", vb, sizeof vb)) {
        long ms = amx_media_info(m->media, 0, "duration", vb, sizeof vb) ? atol(vb) : 0;
        out = ms > 0 ? fmt(tr(MSG_VOICE_MESSAGE), tbuf, name, ms / 60000, ms / 1000 % 60) : fmt(tr(MSG_VOICE_MESSAGE_2), tbuf, name);
    } else if (is_type(m, "m.image") || is_type(m, "m.file") || is_type(m, "m.video") || is_type(m, "m.audio")) {
        char *l = is_type(m, "m.image") ? plain_label(tr(MSG_PICTURE)) : g_strdup(is_type(m, "m.video") ? "Video"
                  : is_type(m, "m.audio") ? "Audio" : tr(MSG_FILE));
        out = fmt("%s\33b%s:\33n [%s: %s]", tbuf, name, l, body);
        g_free(l);
    } else {
        const char *style = is_type(m, "m.notice") ? "\33i" : "";
        if (m->compact) out = fmt("%s%s%s", tbuf, style, body);          /* the same person goes on */
        else out = fmt("%s\33b%s:\33n %s%s", tbuf, name, style, body);
    }
    if (m->edited) { t = fmt(tr(MSG_EDITED), out); g_free(out); out = t; }
    if (m->own && m->read) { t = g_strconcat(out, " \33n\342\234\223", NULL); g_free(out); out = t; }   /* check mark */
    if (m->reply_to) {
        char *q = quote_line(w, m->reply_to);
        t = g_strconcat(q, "\33n\n", out, NULL);
        g_free(q); g_free(out);
        out = t;
    }
    g_free(name); g_free(body);
    return out;
}

/* ---- clicks in a message; the widgets carry the event ID, as rows are rebuilt */

static gboolean link_clicked(GtkLabel *l, const char *url, gpointer d)
{
    (void)l;
    open_link(url, ((ChatWin *)d)->win, 0);
    return TRUE;
}

static void media_clicked(GtkWidget *b, gpointer d)
{
    int k = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "media"));
    if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "save"))) save_media(d, k, NULL);
    else open_media(d, k);
}

static void thread_clicked(GtkWidget *b, gpointer d)
{
    ChatWin *w = d;
    char *eid = g_strdup(g_object_get_data(G_OBJECT(b), "eid"));
    open_chat_ex(w->room_id, eid, NULL);
    g_free(eid);
}

static void chip_clicked(GtkWidget *b, gpointer d)
{
    react_toggle(d, g_object_get_data(G_OBJECT(b), "eid"), g_object_get_data(G_OBJECT(b), "key"));
}

static void poll_clicked(GtkWidget *b, gpointer d)
{
    ChatWin *w = d;
    Poll *p = poll_by_eid(w, g_object_get_data(G_OBJECT(b), "eid"));
    if (p) poll_click(w, p, GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "answer")), 1);
}

static GtkWidget *coded_label(ChatWin *w, const char *coded, int center)
{
    GtkWidget *l = gtk_label_new(NULL);
    char *mk = coded_markup(coded, w);
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(l), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_track_visited_links(GTK_LABEL(l), FALSE);
    gtk_label_set_markup(GTK_LABEL(l), mk);
    gtk_label_set_xalign(GTK_LABEL(l), center ? 0.5 : 0);
    if (w) g_signal_connect(l, "activate-link", G_CALLBACK(link_clicked), w);
    g_free(mk);
    return l;
}

static GtkWidget *small_button(const char *text, int markup)
{
    GtkWidget *b = gtk_button_new(), *l = gtk_label_new(NULL);
    if (markup) gtk_label_set_markup(GTK_LABEL(l), text); else gtk_label_set_text(GTK_LABEL(l), text);
    gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_MIDDLE);
    gtk_container_add(GTK_CONTAINER(b), l);
    gtk_style_context_add_class(gtk_widget_get_style_context(b), "amx-chip");
    gtk_widget_set_halign(b, GTK_ALIGN_START);
    return b;
}

static void add_media_widgets(ChatWin *w, Msg *m)
{
    guint i;
    for (i = 0; i < w->media->len; i++) {
        Media *x = w->media->pdata[i];
        GtkWidget *h, *b;
        if (strcmp(x->eid, m->eid)) continue;
        if (x->pix && opt_previews) {
            b = gtk_button_new();
            gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
            gtk_container_add(GTK_CONTAINER(b), gtk_image_new_from_pixbuf(x->pix));
            gtk_widget_set_halign(b, GTK_ALIGN_START);
            gtk_widget_set_tooltip_text(b, x->name);
            g_object_set_data(G_OBJECT(b), "media", GINT_TO_POINTER(i));
            g_signal_connect(b, "clicked", G_CALLBACK(media_clicked), w);
            gtk_box_pack_start(GTK_BOX(m->box), b, FALSE, FALSE, 0);
        }
        h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        {
            char *t = g_strdup_printf("%s: %s", lx(LX_OPEN), x->name), *s = plain_label(tr(MSG_SAVE));
            b = small_button(t, 0);
            g_object_set_data(G_OBJECT(b), "media", GINT_TO_POINTER(i));
            g_signal_connect(b, "clicked", G_CALLBACK(media_clicked), w);
            gtk_box_pack_start(GTK_BOX(h), b, FALSE, TRUE, 0);
            b = small_button(s, 0);
            gtk_widget_set_tooltip_text(b, tr(MSG_SAVE_FILE));
            g_object_set_data(G_OBJECT(b), "media", GINT_TO_POINTER(i));
            g_object_set_data(G_OBJECT(b), "save", GINT_TO_POINTER(1));
            g_signal_connect(b, "clicked", G_CALLBACK(media_clicked), w);
            gtk_box_pack_start(GTK_BOX(h), b, FALSE, FALSE, 0);
            g_free(t); g_free(s);
        }
        gtk_box_pack_start(GTK_BOX(m->box), h, FALSE, FALSE, 0);
    }
}

static const char *vote_of(ChatWin *w, const Poll *p, const char *sender);
static int has_answer(const char *list, const char *id);
static int tally(ChatWin *w, const Poll *p, int *count);

static char *poll_status(ChatWin *w, Poll *p, int voters)
{
    (void)w;
    return fmt("%d %s%s%s", voters, tr(voters == 1 ? MSG_VOTE : MSG_VOTES),
               p->ended ? tr(MSG_ENDED) : p->disclosed ? "" : tr(MSG_RESULT_AT_THE_END),
               p->max > 1 && !p->ended ? tr(MSG_SEVERAL_CHOICES) : "");
}

static void add_poll_widgets(ChatWin *w, Msg *m)
{
    Poll *p = poll_by_eid(w, m->eid);
    int count[20], voters, j, best = 0;
    const char *mine;
    GtkWidget *first = NULL, *l;
    char *t;
    if (!p) return;
    voters = tally(w, p, count);
    mine = my_user ? vote_of(w, p, my_user) : NULL;
    for (j = 0; j < p->n; j++) if (count[j] > best) best = count[j];
    if (p->max == 1) { first = gtk_radio_button_new(NULL); g_object_ref_sink(first); }   /* "none chosen" */
    for (j = 0; j < p->n; j++) {
        int show = p->disclosed || p->ended, win = p->ended && best > 0 && count[j] == best;
        GtkWidget *b = p->max > 1 ? gtk_check_button_new() : gtk_radio_button_new_from_widget(GTK_RADIO_BUTTON(first));
        l = gtk_label_new(NULL);
        t = show ? g_markup_printf_escaped(win ? "<b>%s</b>  (%d)" : "%s  (%d)", p->texts[j], count[j])
                 : g_markup_printf_escaped("%s", p->texts[j]);
        gtk_label_set_markup(GTK_LABEL(l), t);
        g_free(t);
        gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
        gtk_label_set_xalign(GTK_LABEL(l), 0);
        gtk_container_add(GTK_CONTAINER(b), l);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(b), mine && has_answer(mine, p->ids[j]));
        gtk_widget_set_sensitive(b, !p->ended && !w->preview);
        gtk_widget_set_size_request(b, -1, 36);
        gtk_widget_set_margin_start(b, 16);
        g_object_set_data_full(G_OBJECT(b), "eid", g_strdup(p->eid), g_free);
        g_object_set_data(G_OBJECT(b), "answer", GINT_TO_POINTER(j));
        g_signal_connect(b, "clicked", G_CALLBACK(poll_clicked), w);
        gtk_box_pack_start(GTK_BOX(m->box), b, FALSE, FALSE, 0);
    }
    if (first) { gtk_widget_destroy(first); g_object_unref(first); }
    t = poll_status(w, p, voters);
    l = gtk_label_new(NULL);
    { char *mk = g_markup_printf_escaped("<i>%s</i>", t); gtk_label_set_markup(GTK_LABEL(l), mk); g_free(mk); }
    g_free(t);
    {
        GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        gtk_widget_set_margin_start(h, 16);
        gtk_box_pack_start(GTK_BOX(h), l, FALSE, FALSE, 0);
        if (p->creator && my_user && !strcmp(p->creator, my_user) && !p->ended) {
            char *e = fmt(tr(MSG_END), 0, 0L), *e2 = plain(e, 0);
            GtkWidget *b = small_button(g_strstrip(e2), 0);
            g_object_set_data_full(G_OBJECT(b), "eid", g_strdup(p->eid), g_free);
            g_object_set_data(G_OBJECT(b), "answer", GINT_TO_POINTER(255));
            g_signal_connect(b, "clicked", G_CALLBACK(poll_clicked), w);
            gtk_box_pack_start(GTK_BOX(h), b, FALSE, FALSE, 0);
            g_free(e); g_free(e2);
        }
        gtk_box_pack_start(GTK_BOX(m->box), h, FALSE, FALSE, 0);
    }
}

static int same_key(const char *a, const char *b);
static int group_count(ChatWin *w, const char *target, guint i, int *own);

/* is reaction i the first of its group under its message? */
static int first_of_group(ChatWin *w, guint i)
{
    const React *r = w->react->pdata[i];
    guint j;
    for (j = 0; j < i; j++) {
        const React *x = w->react->pdata[j];
        if (!strcmp(x->target, r->target) && same_key(x->key, r->key)) return 0;
    }
    return 1;
}

static void add_reaction_widgets(ChatWin *w, Msg *m)
{
    GtkWidget *f = NULL;
    guint i;
    for (i = 0; i < w->react->len; i++) {
        const React *r = w->react->pdata[i];
        GtkWidget *b;
        char *t, *k;
        int own, n;
        if (strcmp(r->target, m->eid) || !first_of_group(w, i)) continue;
        n = group_count(w, m->eid, i, &own);
        if (!f) {
            f = gtk_flow_box_new();
            gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(f), GTK_SELECTION_NONE);
            gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(f), 20);
            gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(f), 4);
            gtk_widget_set_halign(f, GTK_ALIGN_START);
        }
        k = clean(r->key);
        t = g_markup_printf_escaped(own ? "<span face=\"" EMOJI_FACE "\">%s</span> <b>%d</b>" : "<span face=\"" EMOJI_FACE "\">%s</span> %d", k, n);
        b = small_button(t, 1);
        if (own) gtk_style_context_add_class(gtk_widget_get_style_context(b), "suggested-action");
        g_object_set_data_full(G_OBJECT(b), "eid", g_strdup(m->eid), g_free);
        g_object_set_data_full(G_OBJECT(b), "key", g_strdup(r->key), g_free);
        g_signal_connect(b, "clicked", G_CALLBACK(chip_clicked), w);
        gtk_widget_set_sensitive(b, !w->preview);
        gtk_container_add(GTK_CONTAINER(f), b);
        g_free(t); g_free(k);
    }
    if (f) {                                          /* side by side: a flow box alone would stack them */
        GList *c = gtk_container_get_children(GTK_CONTAINER(f));
        gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(f), MIN(4, g_list_length(c)));
        g_list_free(c);
        gtk_box_pack_start(GTK_BOX(m->box), f, FALSE, FALSE, 0);
    }
}

/* builds the widgets of a row anew from its data */
static void render(ChatWin *w, Msg *m)
{
    GList *ch = gtk_container_get_children(GTK_CONTAINER(m->box)), *l;
    m->dirty = 0;
    if (m->kind == ROW_MSG) { g_free(m->coded); m->coded = message_text(w, m); }
    for (l = ch; l; l = l->next) gtk_widget_destroy(l->data);
    g_list_free(ch);
    m->label = coded_label(w, m->coded, m->kind != ROW_MSG);
    gtk_box_pack_start(GTK_BOX(m->box), m->label, FALSE, FALSE, 0);
    if (m->kind == ROW_MSG && !m->undec && !m->member) {
        if (!m->redacted) {
            char *t = link_preview_text(w, m);
            if (m->media) add_media_widgets(w, m);
            if (t) {
                GtkWidget *p = coded_label(w, t, 0);
                gtk_widget_set_margin_start(p, 16);
                gtk_box_pack_start(GTK_BOX(m->box), p, FALSE, FALSE, 0);
                g_free(t);
            }
            if (m->is_poll) add_poll_widgets(w, m);
        }
        if (m->thread_count > 0 && !w->thread_root) {
            char *t = fmt(tr(MSG_THREAD_2), 0, 0L, m->thread_count, tr(m->thread_count == 1 ? MSG_REPLY : MSG_REPLIES)), *p = plain(t, 0);
            GtkWidget *b = small_button(g_strstrip(p), 0);
            gtk_widget_set_margin_start(b, 16);
            g_object_set_data_full(G_OBJECT(b), "eid", g_strdup(m->eid), g_free);
            g_signal_connect(b, "clicked", G_CALLBACK(thread_clicked), w);
            gtk_box_pack_start(GTK_BOX(m->box), b, FALSE, FALSE, 0);
            g_free(t); g_free(p);
        }
        if (!m->redacted) add_reaction_widgets(w, m);
        if (m->readers) {
            char *t = fmt(tr(MSG_808080_READ_BY), m->readers), *p = plain(t, 0), *mk = g_markup_printf_escaped("<i>%s</i>", g_strstrip(p));
            GtkWidget *r = gtk_label_new(NULL);
            gtk_label_set_markup(GTK_LABEL(r), mk);
            gtk_label_set_xalign(GTK_LABEL(r), 0);
            gtk_label_set_line_wrap(GTK_LABEL(r), TRUE);
            gtk_widget_set_margin_start(r, 16);
            gtk_style_context_add_class(gtk_widget_get_style_context(r), "dim-label");
            gtk_box_pack_start(GTK_BOX(m->box), r, FALSE, FALSE, 0);
            g_free(t); g_free(p); g_free(mk);
        }
    }
    gtk_widget_show_all(m->box);
}

GList *chat_rows(ChatWin *w)
{
    GList *ch = gtk_container_get_children(GTK_CONTAINER(w->list)), *l;
    for (l = ch; l; l = l->next) l->data = g_object_get_data(l->data, "msg");
    return ch;
}

/* "compact": the name only when the sender changes (or after 5 minutes) */
static void update_compact(ChatWin *w)
{
    GList *rows = chat_rows(w), *l;
    const Msg *prev = NULL;
    for (l = rows; l; l = l->next) {
        Msg *m = l->data;
        int c;
        if (m->kind != ROW_MSG) { prev = NULL; continue; }
        c = opt_compact && prev && !m->undec && !m->member && !prev->undec && !prev->member && m->sender && prev->sender
            && !strcmp(m->sender, prev->sender) && m->ts - prev->ts < 300000.0;
        if (c != m->compact) { m->compact = c; m->dirty = 1; w->any_dirty = 1; }
        prev = m;
    }
    g_list_free(rows);
}

static void update_readers(ChatWin *w);

void flush_chats(void)
{
    ChatWin *w;
    guint i;
    if (flush_id) { g_source_remove(flush_id); flush_id = 0; }
    for (w = chats; w; w = w->next) {
        if (w->readers_dirty) { w->readers_dirty = 0; update_readers(w); }
        if (w->order_dirty) { w->order_dirty = 0; update_compact(w); }
        if (!w->any_dirty) continue;
        w->any_dirty = 0;
        for (i = 0; i < w->msgs->len; i++) if (((Msg *)w->msgs->pdata[i])->dirty) render(w, w->msgs->pdata[i]);
    }
}

/* every message again (a display option changed) */
void rerender_windows(void)
{
    ChatWin *w;
    guint i;
    for (w = chats; w; w = w->next) {
        for (i = 0; i < w->msgs->len; i++) ((Msg *)w->msgs->pdata[i])->dirty = 1;
        w->any_dirty = w->order_dirty = w->readers_dirty = 1;
    }
    flush_chats();
}

/* ---------------------------------------------------------------- scrolling */

/* The view stays at the newest line if it was there; otherwise the row at
 * its top stays where it is, whatever comes above it (older messages,
 * pictures, reactions).  Works on allocations, so without timers. */
static void keep_view(ChatWin *w)
{
    double up = gtk_adjustment_get_upper(w->adj), pg = gtk_adjustment_get_page_size(w->adj), v = -1;
    if (w->adjusting) return;
    if (w->stick) v = up - pg;
    else if (w->anchor && w->anchor->row) {
        GtkAllocation a;
        gtk_widget_get_allocation(w->anchor->row, &a);
        if (a.height > 1) v = a.y - w->anchor_off;
    }
    w->adjusting = 1;
    if (v >= 0 && ABS(v - gtk_adjustment_get_value(w->adj)) >= 1) gtk_adjustment_set_value(w->adj, v);
    w->adjusting = 0;
    w->seen_upper = up;
    w->seen_page = pg;
}

static void list_allocated(GtkWidget *l, GdkRectangle *a, gpointer d) { (void)l; (void)a; keep_view(d); }
static void adj_changed(GtkAdjustment *a, gpointer d) { (void)a; keep_view(d); }

static void adj_value(GtkAdjustment *a, gpointer d)          /* the user scrolled */
{
    ChatWin *w = d;
    double v = gtk_adjustment_get_value(a), up = gtk_adjustment_get_upper(a), pg = gtk_adjustment_get_page_size(a);
    GtkListBoxRow *row;
    if (w->adjusting || up != w->seen_upper || pg != w->seen_page) return;
    w->stick = v >= up - pg - 8;
    row = gtk_list_box_get_row_at_y(GTK_LIST_BOX(w->list), (int)v);
    w->anchor = NULL;
    /* a message, not a separator: those move when older messages come in */
    while (row && ((Msg *)g_object_get_data(G_OBJECT(row), "msg"))->kind != ROW_MSG)
        row = gtk_list_box_get_row_at_index(GTK_LIST_BOX(w->list), gtk_list_box_row_get_index(row) + 1);
    if (row) {
        GtkAllocation al;
        gtk_widget_get_allocation(GTK_WIDGET(row), &al);
        w->anchor = g_object_get_data(G_OBJECT(row), "msg");
        w->anchor_off = al.y - (int)v;
    }
}

int chat_at_bottom(ChatWin *w)
{
    return gtk_adjustment_get_value(w->adj) >= gtk_adjustment_get_upper(w->adj) - gtk_adjustment_get_page_size(w->adj) - 8;
}

static void show_row(ChatWin *w, Msg *m)                    /* at the top of the view */
{
    w->stick = 0;
    w->anchor = m;
    w->anchor_off = 30;                                     /* with a bit of what is above it */
    gtk_widget_queue_resize(m->row);
    keep_view(w);
}

static void to_bottom(ChatWin *w)
{
    w->stick = 1;
    keep_view(w);
}

/* ---------------------------------------------------------------- rows */

static gint msg_sort(GtkListBoxRow *ra, GtkListBoxRow *rb, gpointer d)
{
    const Msg *a = g_object_get_data(G_OBJECT(ra), "msg"), *b = g_object_get_data(G_OBJECT(rb), "msg");
    (void)d;
    if (a->ts != b->ts) return a->ts < b->ts ? -1 : 1;
    if (a->kind != b->kind) return a->kind - b->kind;
    return a->seq < b->seq ? -1 : a->seq > b->seq;
}

static void free_msg(gpointer p)
{
    Msg *m = p;
    g_free(m->eid); g_free(m->sender); g_free(m->name); g_free(m->body); g_free(m->msgtype); g_free(m->formatted);
    g_free(m->reply_to); g_free(m->thread_root); g_free(m->media); g_free(m->reason); g_free(m->member);
    g_free(m->coded); g_free(m->readers);
    g_free(m);
}

static Msg *add_row(ChatWin *w, int kind, double ts, const char *eid, char *coded)
{
    Msg *m = g_new0(Msg, 1);
    m->kind = kind;
    m->ts = ts;
    m->seq = ++w->seq;
    m->eid = ORNULL(eid);
    m->coded = coded;
    m->row = gtk_list_box_row_new();
    m->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    gtk_container_add(GTK_CONTAINER(m->row), m->box);
    gtk_style_context_add_class(gtk_widget_get_style_context(m->row), kind == ROW_MSG ? "amx-msg" : "amx-sep");
    if (kind != ROW_MSG) {
        gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(m->row), FALSE);
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(m->row), FALSE);
    }
    gtk_widget_set_can_focus(m->row, FALSE);                /* the input keeps the focus (and its keyboard) */
    g_object_set_data(G_OBJECT(m->row), "msg", m);
    g_ptr_array_add(w->msgs, m);
    if (eid) g_hash_table_insert(w->by_eid, m->eid, m);
    gtk_widget_show_all(m->row);
    gtk_container_add(GTK_CONTAINER(w->list), m->row);
    w->order_dirty = 1;
    dirty(w, m);
    return m;
}

static void remove_row(ChatWin *w, Msg *m)
{
    if (w->anchor == m) w->anchor = NULL;
    if (w->marked == m) mark_msg(w, NULL);
    if (m->eid) g_hash_table_remove(w->by_eid, m->eid);
    gtk_widget_destroy(m->row);
    g_ptr_array_remove(w->msgs, m);                         /* frees it */
}

/* the date separator for ms, once per day */
static void day_separator(ChatWin *w, double ms)
{
    static const int wd[] = { MSG_SUNDAY, MSG_MONDAY, MSG_TUESDAY, MSG_WEDNESDAY, MSG_THURSDAY, MSG_FRIDAY, MSG_SATURDAY };
    static const int mo[] = { MSG_JANUARY, MSG_FEBRUARY, MSG_MARCH, MSG_APRIL, MSG_MAY, MSG_JUNE, MSG_JULY,
                              MSG_AUGUST, MSG_SEPTEMBER, MSG_OCTOBER, MSG_NOVEMBER, MSG_DECEMBER };
    time_t t = (time_t)(ms / 1000);
    struct tm tm;
    int d;
    char *text;
    localtime_r(&t, &tm);
    d = (tm.tm_year + 1900) * 10000 + (tm.tm_mon + 1) * 100 + tm.tm_mday;
    if (!g_hash_table_add(w->days, GINT_TO_POINTER(d))) return;
    text = fmt(tr(MSG_DATE_LINE), tr(wd[tm.tm_wday]), tm.tm_mday, tr(mo[tm.tm_mon]), tm.tm_year + 1900);
    tm.tm_hour = tm.tm_min = tm.tm_sec = 0;
    tm.tm_isdst = -1;
    add_row(w, ROW_SEP, (double)mktime(&tm) * 1000, NULL, text);
}

/* ---------------------------------------------------------------- the status text */

void update_status(ChatWin *w)
{
    const Room *r = room_by_id(w->room_id);
    char *t;
    if (w->loading) t = g_strdup(tr(w->loading_older ? MSG_LOADING_OLDER_MESSAGES : MSG_LOADING_HISTORY));
    else if (w->uploading) t = fmt(tr(w->uploading > 1 ? MSG_UPLOADING_FILES : MSG_UPLOADING_FILE), w->uploading);
    else if (w->sending) t = fmt(tr(w->sending > 1 ? MSG_SENDING_MESSAGES : MSG_SENDING), w->sending);
    else if (w->inviting) t = g_strdup(tr(MSG_INVITING));
    else if (w->err) t = g_strconcat("\33b", w->err, NULL);
    else if (w->typing) t = fmt("\33i%s %s ...", w->typing, tr(strchr(w->typing, ',') ? MSG_ARE_TYPING : MSG_IS_TYPING));
    else t = g_strdup(!r ? "" : tr(r->encrypted ? MSG_END_TO_END_ENCRYPTED : MSG_NOT_ENCRYPTED));
    if (w->coded_status && !strcmp(w->coded_status, t)) { g_free(t); return; }
    g_free(w->coded_status);
    w->coded_status = t;
    label_coded(w->busy, t);
    { char *tip = plain(t, 0); gtk_widget_set_tooltip_text(w->busy, tip); g_free(tip); }      /* all of it, if cut off */
}

void chat_say(ChatWin *w, char *msg)
{
    g_free(w->err);
    w->err = msg && *msg ? msg : NULL;
    if (msg && !*msg) g_free(msg);
    update_status(w);
}

/* ---------------------------------------------------------------- reactions */

/* the key without variation selector and skin tone: the same group */
static void norm_key(const char *key, char *k, size_t size)
{
    size_t n = 0;
    const unsigned char *p = (const unsigned char *)key;
    while (*p && n < size - 1) {
        if (p[0] == 0xef && p[1] == 0xb8 && p[2] == 0x8f) { p += 3; continue; }                          /* U+FE0F */
        if (p[0] == 0xf0 && p[1] == 0x9f && p[2] == 0x8f && p[3] >= 0xbb && p[3] <= 0xbf) { p += 4; continue; }
        k[n++] = (char)*p++;
    }
    k[n] = 0;
}

static int same_key(const char *a, const char *b)
{
    char x[80], y[80];
    norm_key(a, x, sizeof x);
    norm_key(b, y, sizeof y);
    return !strcmp(x, y);
}

/* how many people reacted like reaction i, and whether we are one */
static int group_count(ChatWin *w, const char *target, guint i, int *own)
{
    const React *g = w->react->pdata[i];
    guint j, k;
    int count = 0;
    *own = 0;
    for (j = i; j < w->react->len; j++) {
        const React *r = w->react->pdata[j];
        if (strcmp(r->target, target) || !same_key(r->key, g->key)) continue;
        for (k = i; k < j; k++) {
            const React *x = w->react->pdata[k];
            if (!strcmp(x->target, target) && same_key(x->key, g->key) && !strcmp(x->sender, r->sender)) break;
        }
        if (k < j) continue;
        count++;
        *own |= r->own;
    }
    return count;
}

/* our reaction with key to target: taken back if we have one, else sent */
void react_toggle(ChatWin *w, const char *target, const char *key)
{
    guint i;
    if (!target || !key || !A) return;
    for (i = 0; i < w->react->len; i++) {
        const React *r = w->react->pdata[i];
        if (r->own && !strcmp(r->target, target) && same_key(r->key, key)) {
            amx_async_redact(A, w->room_id, r->id, TAG_REACT);
            return;
        }
    }
    amx_async_react(A, w->room_id, target, key, TAG_REACT);
}

static void free_react(gpointer p)
{
    React *r = p;
    g_free(r->id); g_free(r->target); g_free(r->key); g_free(r->sender);
    g_free(r);
}

/* a placeholder whose event turned out to be a reaction or an edit: away with it */
static void remove_placeholder(ChatWin *w, const char *eid)
{
    Msg *m = eid ? g_hash_table_lookup(w->by_eid, eid) : NULL;
    if (!m || !m->undec) return;
    w->n_undec--;
    remove_row(w, m);
}

static void reaction_event(ChatWin *w, const AmxEvent *e)
{
    guint i;
    React *r;
    if (e->type == AMX_EV_REDACTION) {
        for (i = 0; e->relates_to && i < w->react->len; i++) {
            r = w->react->pdata[i];
            if (strcmp(r->id, e->relates_to)) continue;
            dirty(w, g_hash_table_lookup(w->by_eid, r->target));
            g_ptr_array_remove_index(w->react, i);
            return;
        }
        return;
    }
    if (!e->event_id || !e->relates_to || !e->body) return;
    remove_placeholder(w, e->event_id);
    for (i = 0; i < w->react->len; i++) if (!strcmp(((React *)w->react->pdata[i])->id, e->event_id)) return;
    r = g_new0(React, 1);
    r->id = g_strdup(e->event_id);
    r->target = g_strdup(e->relates_to);
    r->key = g_strdup(e->body);
    r->sender = g_strdup(e->sender ? e->sender : "");
    r->own = e->own;
    g_ptr_array_add(w->react, r);
    dirty(w, g_hash_table_lookup(w->by_eid, r->target));
}

/* for the test control: "thumbsup 2 heart 1*" as the MUI client's */
static const struct { const char *key, *name; int help; } picks[] = {
    { "\360\237\221\215", "thumbsup", MSG_THUMBS_UP }, { "\360\237\221\216", "thumbsdown", MSG_THUMBS_DOWN },
    { "\342\235\244\357\270\217", "heart", MSG_HEART }, { "\360\237\230\204", "smile", MSG_SMILE },
    { "\360\237\230\202", "joy", MSG_LAUGH }, { "\360\237\244\224", "confused", MSG_THINKING },
    { "\360\237\221\200", "eyes", MSG_EYES }, { "\360\237\216\211", "tada", MSG_CELEBRATE },
    { "\360\237\232\200", "rocket", MSG_ROCKET },
};

char *reactions_text(ChatWin *w, const char *target, int names)
{
    GString *o = g_string_new(NULL);
    guint i, k;
    for (i = 0; i < w->react->len; i++) {
        const React *r = w->react->pdata[i];
        const char *n = "other";
        int own, c;
        if (strcmp(r->target, target) || !first_of_group(w, i)) continue;
        c = group_count(w, target, i, &own);
        for (k = 0; k < G_N_ELEMENTS(picks); k++) if (same_key(picks[k].key, r->key)) n = picks[k].name;
        g_string_append_printf(o, "%s%s %d%s", o->len ? " " : "", names ? n : r->key, c, own ? "*" : "");
    }
    return g_string_free(o, FALSE);
}

/* ---- completing :emojis:, and the picker's second part */

static const struct { const char *code, *utf8; } shortcodes[] = {
    { "thumbsup", "\xf0\x9f\x91\x8d" }, { "thumbsdown", "\xf0\x9f\x91\x8e" }, { "heart", "\xe2\x9d\xa4\xef\xb8\x8f" },
    { "smile", "\xf0\x9f\x98\x8a" }, { "joy", "\xf0\x9f\x98\x82" }, { "laughing", "\xf0\x9f\x98\x86" },
    { "wink", "\xf0\x9f\x98\x89" }, { "grin", "\xf0\x9f\x98\x81" }, { "confused", "\xf0\x9f\x98\x95" },
    { "cry", "\xf0\x9f\x98\xa2" }, { "eyes", "\xf0\x9f\x91\x80" }, { "tada", "\xf0\x9f\x8e\x89" },
    { "rocket", "\xf0\x9f\x9a\x80" }, { "kiss", "\xf0\x9f\x98\x98" }, { "heart_eyes", "\xf0\x9f\x98\x8d" },
    { "thinking", "\xf0\x9f\xa4\x94" }, { "clap", "\xf0\x9f\x91\x8f" }, { "fire", "\xf0\x9f\x94\xa5" },
    { "ok_hand", "\xf0\x9f\x91\x8c" }, { "wave", "\xf0\x9f\x91\x8b" }, { "pray", "\xf0\x9f\x99\x8f" },
    { "sunglasses", "\xf0\x9f\x98\x8e" }, { "check", "\xe2\x9c\x85" }, { "star", "\xe2\xad\x90" },
};

static void pick_clicked(GtkWidget *b, gpointer d)
{
    GtkWidget *pop = gtk_widget_get_ancestor(b, GTK_TYPE_POPOVER);
    react_toggle(d, g_object_get_data(G_OBJECT(pop), "eid"), g_object_get_data(G_OBJECT(b), "key"));
    gtk_popover_popdown(GTK_POPOVER(pop));
}

static void pick_button(GtkWidget *grid, ChatWin *w, const char *key, const char *tip, int n, int cols)
{
    GtkWidget *b = gtk_button_new(), *l = gtk_label_new(NULL);
    char *mk = g_markup_printf_escaped("<span face=\"" EMOJI_FACE "\" size=\"x-large\">%s</span>", key);
    gtk_label_set_markup(GTK_LABEL(l), mk);
    g_free(mk);
    gtk_container_add(GTK_CONTAINER(b), l);
    gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
    gtk_widget_set_size_request(b, 52, 48);
    gtk_widget_set_tooltip_text(b, tip);
    g_object_set_data(G_OBJECT(b), "key", (gpointer)key);
    g_signal_connect(b, "clicked", G_CALLBACK(pick_clicked), w);
    gtk_grid_attach(GTK_GRID(grid), b, n % cols, n / cols, 1, 1);
}

/* the message a reaction is for: the marked one, else the newest of someone else */
static const char *react_target(ChatWin *w)
{
    const Msg *best = NULL;
    guint i;
    if (w->marked && w->marked->eid) return w->marked->eid;
    for (i = 0; i < w->msgs->len; i++) {
        const Msg *m = w->msgs->pdata[i];
        if (m->kind != ROW_MSG || m->undec || m->member || m->own || m->redacted || !m->eid) continue;
        if (!best || m->ts >= best->ts) best = m;
    }
    return best ? best->eid : NULL;
}

void open_picker(ChatWin *w)
{
    const char *t = react_target(w);
    GtkWidget *pop, *g;
    guint i, k, n = 0;
    int cols;
    if (!t) return;
    cols = CLAMP((gtk_widget_get_allocated_width(w->win) - 50) / 52, 4, 9);      /* a popover must fit in its window */
    pop = gtk_popover_new(gtk_widget_get_mapped(w->reactb) ? w->reactb : w->entry);
    g = gtk_grid_new();
    for (i = 0; i < G_N_ELEMENTS(picks); i++) pick_button(g, w, picks[i].key, tr(picks[i].help), n++, cols);
    for (i = 0; i < G_N_ELEMENTS(shortcodes); i++) {
        for (k = 0; k < G_N_ELEMENTS(picks) && !same_key(picks[k].key, shortcodes[i].utf8); k++) ;
        if (k == G_N_ELEMENTS(picks)) pick_button(g, w, shortcodes[i].utf8, shortcodes[i].code, n++, cols);
    }
    g_object_set(g, "margin", 6, NULL);
    gtk_container_add(GTK_CONTAINER(pop), g);
    g_object_set_data_full(G_OBJECT(pop), "eid", g_strdup(t), g_free);
    reg("picker", pop);
    g_signal_connect(pop, "closed", G_CALLBACK(gtk_widget_destroy), NULL);
    gtk_widget_show_all(g);
    gtk_popover_popup(GTK_POPOVER(pop));
}

/* emoji without a picture, and those not from a colour font */
void emoji_check(GString *o)
{
    guint i, n = G_N_ELEMENTS(picks) + G_N_ELEMENTS(shortcodes);
    int none = 0, plain_ = 0;
    char *font = NULL;
    for (i = 0; i < n; i++) {
        PangoLayout *l = gtk_widget_create_pango_layout(win_main, NULL);
        PangoLayoutIter *it;
        char *mk = g_markup_printf_escaped("<span face=\"" EMOJI_FACE "\">%s</span>",
                                           i < G_N_ELEMENTS(picks) ? picks[i].key : shortcodes[i - G_N_ELEMENTS(picks)].utf8);
        pango_layout_set_markup(l, mk, -1);
        none += pango_layout_get_unknown_glyphs_count(l);
        it = pango_layout_get_iter(l);
        if (pango_layout_iter_get_run_readonly(it)) {
            PangoFontDescription *d = pango_font_describe(pango_layout_iter_get_run_readonly(it)->item->analysis.font);
            if (!strstr(pango_font_description_get_family(d), "Emoji")) plain_++;
            g_free(font);
            font = g_strdup(pango_font_description_get_family(d));
            pango_font_description_free(d);
        }
        pango_layout_iter_free(it);
        g_object_unref(l);
        g_free(mk);
    }
    g_string_append_printf(o, "%u %d %d %s", n, none, plain_, font ? font : "-");
    g_free(font);
}

/* :code: in a text replaced by the emoji */
static char *expand_shortcodes(const char *t)
{
    GString *o = g_string_new(NULL);
    guint i;
    while (*t) {
        int hit = -1;
        for (i = 0; *t == ':' && hit < 0 && i < G_N_ELEMENTS(shortcodes); i++) {
            size_t k = strlen(shortcodes[i].code);
            if (!strncmp(t + 1, shortcodes[i].code, k) && t[1 + k] == ':') hit = (int)i;
        }
        if (hit >= 0) { g_string_append(o, shortcodes[hit].utf8); t += strlen(shortcodes[hit].code) + 2; }
        else g_string_append_c(o, *t++);
    }
    return g_string_free(o, FALSE);
}

/* ---------------------------------------------------------------- links and their previews */

int add_link(ChatWin *w, const char *url, gsize n)
{
    guint i;
    for (i = 0; i < w->links->len; i++) if (strlen(w->links->pdata[i]) == n && !strncmp(w->links->pdata[i], url, n)) return (int)i;
    g_ptr_array_add(w->links, g_strndup(url, n));
    return (int)w->links->len - 1;
}

typedef struct { char *title, *desc; int state; } Preview;   /* state 0 asked for, 1 there, 2 none */
static GHashTable *previews;                                  /* URL -> Preview, one request per address */

/* the first http(s) address in a text; g_free */
static char *first_url(const char *t)
{
    const char *p = t ? strstr(t, "http") : NULL;
    for (; p; p = strstr(p + 4, "http")) {
        size_t k;
        if (strncmp(p, "http://", 7) && strncmp(p, "https://", 8)) continue;
        k = strcspn(p, " \n\t<>\"");
        while (k > 0 && strchr(".,;:!?)'", p[k - 1])) k--;
        return k < 10 || k > 600 ? NULL : g_strndup(p, k);
    }
    return NULL;
}

char *link_preview_text(ChatWin *w, Msg *m)
{
    char *u, *r = NULL;
    Preview *p;
    (void)w;
    if (!opt_linkprev || !previews || !(u = first_url(m->body))) return NULL;
    p = g_hash_table_lookup(previews, u);
    if (p && p->state == 1) r = g_strdup_printf("\33b%s\33n%s%s", p->title ? p->title : "", p->title && p->desc ? " - " : "", p->desc ? p->desc : "");
    g_free(u);
    return r;
}

/* a message was shown: ask for its link's preview (the server fetches the page) */
static void want_preview(ChatWin *w, Msg *m)
{
    const Room *r = room_by_id(w->room_id);
    char *u;
    if (!opt_linkprev || m->redacted || (r && r->encrypted && !opt_linkprev_enc) || !(u = first_url(m->body))) return;
    if (!previews) previews = g_hash_table_new(g_str_hash, g_str_equal);
    if (g_hash_table_contains(previews, u)) { g_free(u); return; }
    amx_async_url_preview(A, u, u, TAG_PREVIEW);
    g_hash_table_insert(previews, u, g_new0(Preview, 1));
}

static char *preview_text(const char *s, int max)
{
    char *t = s ? g_strdelimit(clean(s), "\n\r\t", ' ') : NULL, *c;
    if (t && !*t) { g_free(t); return NULL; }
    if (t && g_utf8_strlen(t, -1) > max) { c = g_utf8_substring(t, 0, max - 3); g_free(t); t = g_strconcat(c, "...", NULL); g_free(c); }
    return t;
}

void got_preview(const AmxMsg *m)
{
    Preview *p = m->result && previews ? g_hash_table_lookup(previews, m->result) : NULL;
    ChatWin *w;
    guint i;
    if (!p) return;
    p->state = 2;
    if (m->status) return;
    p->title = preview_text(m->title, 90);
    p->desc = preview_text(m->description, 200);
    if (!p->title && !p->desc) return;
    p->state = 1;
    for (w = chats; w; w = w->next)
        for (i = 0; i < w->msgs->len; i++) {
            Msg *x = w->msgs->pdata[i];
            char *u = x->kind == ROW_MSG && !x->undec && !x->member ? first_url(x->body) : NULL;
            if (u && !strcmp(u, m->result)) dirty(w, x);
            g_free(u);
        }
}

/* ---------------------------------------------------------------- attachments */

static void free_media(gpointer p)
{
    Media *m = p;
    g_free(m->eid); g_free(m->media); g_free(m->name); g_free(m->type); g_free(m->path); g_free(m->saving);
    if (m->pix) g_object_unref(m->pix);
    g_free(m);
}

static void add_media(ChatWin *w, Msg *m)
{
    int i, n = amx_media_count(m->media);
    for (i = 0; i < n; i++) {
        Media *x = g_new0(Media, 1);
        char b[300];
        x->eid = g_strdup(m->eid);
        x->media = g_strdup(m->media);
        x->idx = i;
        x->type = g_strdup(amx_media_info(m->media, i, "type", b, sizeof b) ? b : "m.file");
        x->name = clean(amx_media_info(m->media, i, "name", b, sizeof b) ? b : tr(MSG_FILE));
        g_ptr_array_add(w->media, x);
        if (opt_previews && (!strcmp(x->type, "m.image") || !strcmp(x->type, "m.sticker"))) {
            char *key = g_strdup_printf("%s\n%s\n%d", w->room_id, m->eid, i);
            x->state = 1;
            amx_async_media_thumbnail(A, m->media, i, key, THUMB_W, THUMB_H, TAG_THUMB);
            g_free(key);
        }
    }
}

void media_thumb(const AmxMsg *msg)
{
    char **k = g_strsplit(msg->result ? msg->result : "", "\n", 3);
    ChatWin *w;
    guint i;
    if (g_strv_length(k) == 3)
        for (w = chats; w; w = w->next) {
            if (strcmp(w->room_id, k[0])) continue;
            for (i = 0; i < w->media->len; i++) {
                Media *m = w->media->pdata[i];
                if (m->state != 1 || strcmp(m->eid, k[1]) || m->idx != atoi(k[2])) continue;
                m->state = 3;
                if (msg->status || !msg->pixels || msg->width < 1 || msg->height < 1) continue;
                m->pix = argb_pixbuf(msg->pixels, msg->width, msg->height);
                m->state = 2;
                dirty(w, g_hash_table_lookup(w->by_eid, m->eid));
            }
        }
    g_strfreev(k);
}

/* a file name from the network as one of ours: no directories, no leading dot */
static char *safe_name(const char *name)
{
    char *t = g_strdelimit(g_strdup(name), "/\\\"\n\r\t", '_');
    if (*t == '.') *t = '_';
    if (!*t) { g_free(t); t = g_strdup("file"); }
    return t;
}

void open_media(ChatWin *w, int mi)
{
    Media *m;
    char *dir, *base, *n;
    if (mi < 0 || mi >= (int)w->media->len) return;
    m = w->media->pdata[mi];
    if (m->path && g_file_test(m->path, G_FILE_TEST_EXISTS)) { open_path(m->path, w->win); return; }
    if (m->saving) return;
    dir = open_dir();
    n = safe_name(m->name);
    base = g_strdup_printf("%.8s-%s", m->eid + 1, n);
    g_strdelimit(base, "/", '_');
    m->saving = g_build_filename(dir, base, NULL);
    m->open_after = 1;
    chat_say(w, fmt(tr(MSG_LOADING_2), m->name));
    amx_async_media_save(A, m->media, m->idx, m->saving, TAG_SAVE);
    g_free(dir); g_free(base); g_free(n);
}

/* download to a place the user picks (to: without asking) */
void save_media(ChatWin *w, int mi, const char *to)
{
    Media *m;
    char *path, *n;
    if (mi < 0 || mi >= (int)w->media->len) return;
    m = w->media->pdata[mi];
    if (m->saving) return;
    n = safe_name(m->name);
    path = to ? g_strdup(to) : pick_file(w->win, tr(MSG_SAVE_FILE), n);
    g_free(n);
    if (!path) return;
    if (!chat_alive(w) || !A || m->saving) { g_free(path); return; }
    m->saving = path;
    m->open_after = 0;
    chat_say(w, fmt(tr(MSG_SAVING_2), m->name));
    amx_async_media_save(A, m->media, m->idx, path, TAG_SAVE);
}

void media_saved(const AmxMsg *msg)
{
    ChatWin *w;
    guint i;
    for (w = chats; w; w = w->next)
        for (i = 0; i < w->media->len; i++) {
            Media *m = w->media->pdata[i];
            if (!m->saving || !msg->result || strcmp(m->saving, msg->result)) continue;
            g_free(m->saving);
            m->saving = NULL;
            if (msg->status) chat_say(w, fmt(tr(MSG_LOADING_FAILED), msg->error ? msg->error : ""));
            else if (m->open_after) {
                g_free(m->path);
                m->path = g_strdup(msg->result);
                chat_say(w, NULL);
                open_path(m->path, w->win);
            } else chat_say(w, fmt(tr(MSG_SAVED), msg->result));
            return;
        }
}

/* ---------------------------------------------------------------- polls */

/* the answers a sender chose last (before the end), NULL if none */
static const char *vote_of(ChatWin *w, const Poll *p, const char *sender)
{
    const Vote *best = NULL;
    guint i;
    for (i = 0; i < w->votes->len; i++) {
        const Vote *v = w->votes->pdata[i];
        if (strcmp(v->poll, p->eid) || strcmp(v->sender, sender) || v->answers[0] == '\001') continue;   /* \001: the end */
        if (p->ended && p->end_ts > 0 && v->ts > p->end_ts) continue;
        if (!best || v->ts >= best->ts) best = v;
    }
    return best && best->answers[0] ? best->answers : NULL;
}

static int has_answer(const char *list, const char *id)
{
    size_t k = strlen(id);
    while (list && *list) {
        if (!strncmp(list, id, k) && (list[k] == '\n' || !list[k])) return 1;
        if ((list = strchr(list, '\n')) != NULL) list++;
    }
    return 0;
}

/* votes per answer (each voter's newest choice, at most max answers) */
static int tally(ChatWin *w, const Poll *p, int *count)
{
    GHashTable *seen = g_hash_table_new(g_str_hash, g_str_equal);
    guint i;
    int j, voters = 0;
    for (j = 0; j < p->n; j++) count[j] = 0;
    for (i = 0; i < w->votes->len; i++) {
        const Vote *v = w->votes->pdata[i];
        const char *a;
        int used = 0;
        if (strcmp(v->poll, p->eid) || !g_hash_table_add(seen, v->sender) || !(a = vote_of(w, p, v->sender))) continue;
        for (j = 0; j < p->n && used < p->max; j++) if (has_answer(a, p->ids[j])) { count[j]++; used++; }
        if (used) voters++;
    }
    g_hash_table_destroy(seen);
    return voters;
}

/* the answers as the MUI client's rows ("|" between them) */
char *poll_rows_text(ChatWin *w, Poll *p)
{
    int count[20], voters = tally(w, p, count), j, best = 0;
    const char *mine = my_user ? vote_of(w, p, my_user) : NULL;
    GString *o = g_string_new(NULL);
    char *s;
    for (j = 0; j < p->n; j++) if (count[j] > best) best = count[j];
    for (j = 0; j < p->n; j++) {
        g_string_append_printf(o, " %s%s\33n", p->ended && best > 0 && count[j] == best ? "\33b" : "", p->texts[j]);
        if (p->disclosed || p->ended) g_string_append_printf(o, "  (%d)", count[j]);
        g_string_append(o, mine && has_answer(mine, p->ids[j]) ? " <X>|" : "|");
    }
    s = poll_status(w, p, voters);
    g_string_append(o, s);
    g_free(s);
    return g_string_free(o, FALSE);
}

static void free_poll(gpointer x)
{
    Poll *p = x;
    int j;
    g_free(p->eid); g_free(p->creator);
    for (j = 0; j < p->n; j++) { g_free(p->ids[j]); g_free(p->texts[j]); }
    g_free(p);
}

static void free_vote(gpointer x)
{
    Vote *v = x;
    g_free(v->eid); g_free(v->poll); g_free(v->sender); g_free(v->answers);
    g_free(v);
}

/* a poll message was shown: remember it, and fetch its votes once */
static void add_poll(ChatWin *w, const AmxEvent *e)
{
    cJSON *j, *a;
    Poll *p;
    guint i;
    if (!e->poll || !e->event_id || poll_by_eid(w, e->event_id) || !(j = cJSON_Parse(e->poll))) return;
    p = g_new0(Poll, 1);
    p->eid = g_strdup(e->event_id);
    p->creator = ORNULL(e->sender);
    p->max = cJSON_GetObjectItem(j, "max") ? cJSON_GetObjectItem(j, "max")->valueint : 1;
    p->disclosed = cJSON_IsTrue(cJSON_GetObjectItem(j, "disclosed"));
    cJSON_ArrayForEach(a, cJSON_GetObjectItem(j, "answers")) {
        const cJSON *id = cJSON_GetObjectItem(a, "id"), *tx = cJSON_GetObjectItem(a, "text");
        if (p->n >= 20 || !cJSON_IsString(id)) continue;
        p->ids[p->n] = g_strdup(id->valuestring);
        p->texts[p->n++] = clean(cJSON_IsString(tx) ? tx->valuestring : "");
    }
    cJSON_Delete(j);
    for (i = 0; i < w->votes->len; i++) {                      /* an end that came first */
        const Vote *v = w->votes->pdata[i];
        if (!strcmp(v->poll, p->eid) && !strcmp(v->answers, "\001end") && p->creator && !strcmp(v->sender, p->creator)) {
            p->ended = 1;
            p->end_ts = v->ts;
        }
    }
    g_ptr_array_add(w->polls, p);
    amx_async_relations(A, w->room_id, p->eid, TAG_POLL);
}

/* a vote or an end (kept also when the poll is not here yet) */
static void poll_event(ChatWin *w, const AmxEvent *e)
{
    Poll *p = poll_by_eid(w, e->relates_to);
    Vote *v;
    int i;
    if (!e->relates_to) return;
    if (e->event_id) {
        remove_placeholder(w, e->event_id);
        for (i = 0; i < (int)w->votes->len; i++) {
            v = w->votes->pdata[i];
            if (v->eid && !strcmp(v->eid, e->event_id)) return;
        }
        for (i = (int)w->votes->len - 1; e->sender && i >= 0; i--) {   /* the server's copy replaces what we showed at once */
            v = w->votes->pdata[i];
            if (!v->eid && !strcmp(v->poll, e->relates_to) && !strcmp(v->sender, e->sender)) g_ptr_array_remove_index(w->votes, i);
        }
    }
    v = g_new0(Vote, 1);
    v->eid = ORNULL(e->event_id);
    v->poll = g_strdup(e->relates_to);
    v->sender = g_strdup(e->sender ? e->sender : "");
    v->answers = g_strdup(e->type == AMX_EV_POLL_END ? "\001end" : e->body ? e->body : "");
    v->ts = e->timestamp;
    g_ptr_array_add(w->votes, v);
    if (e->type == AMX_EV_POLL_END && p && p->creator && e->sender && !strcmp(p->creator, e->sender)) {
        p->ended = 1;
        p->end_ts = e->timestamp;
    }
    if (p) dirty(w, g_hash_table_lookup(w->by_eid, p->eid));
}

/* a click on an answer: vote (one answer: switch / take back; several: toggle); 255: end it */
void poll_click(ChatWin *w, Poll *p, int ai, int ask)
{
    const char *mine;
    char *eid;
    GString *list;
    AmxEvent e;
    int j, n = 0;
    if (p->ended || !my_user) return;
    if (ai == 255) {
        eid = g_strdup(p->eid);
        if ((!ask || request(w->win, "Amatrix", tr(MSG_END_CANCEL), tr(MSG_END_THE_POLL_NO_MORE)) == 1) && chat_alive(w))
            amx_async_poll_end(A, w->room_id, eid, TAG_POLLVOTE);
        g_free(eid);
        return;
    }
    if (ai < 0 || ai >= p->n) return;
    mine = vote_of(w, p, my_user);
    list = g_string_new(NULL);
    for (j = 0; j < p->n; j++) {
        int on = mine && has_answer(mine, p->ids[j]);
        if (j == ai) on = !on;
        else if (p->max == 1) on = 0;
        if (on && n < p->max) { if (n++) g_string_append_c(list, '\n'); g_string_append(list, p->ids[j]); }
    }
    amx_async_poll_vote(A, w->room_id, p->eid, list->str, TAG_POLLVOTE);
    memset(&e, 0, sizeof e);                                  /* shown at once; the server's copy follows */
    e.type = AMX_EV_POLL_VOTE;
    e.relates_to = p->eid;
    e.sender = my_user;
    e.body = list->str;
    e.timestamp = (double)time(NULL) * 1000.0 + 1;
    poll_event(w, &e);
    g_string_free(list, TRUE);
    dirty(w, g_hash_table_lookup(w->by_eid, p->eid));
}

/* ---------------------------------------------------------------- who has read what */

/* where a reader is shown: at the message they have read up to - if that is
 * their own (they wrote last), at the newest one from someone else before it */
static Msg *shown_at(ChatWin *w, const Reader *r)
{
    Msg *m = find_msg(w, r->eid), *best = NULL;
    guint j;
    if (!m || !m->sender || strcmp(m->sender, r->user)) return m;
    for (j = 0; j < w->msgs->len; j++) {
        Msg *x = w->msgs->pdata[j];
        if (x->kind != ROW_MSG || x->undec || x->member || x == m || x->ts <= 0 || x->ts > m->ts || !x->sender
            || !strcmp(x->sender, r->user)) continue;
        if (!best || x->ts > best->ts) best = x;
    }
    return best;
}

static void update_readers(ChatWin *w)
{
    GHashTable *at = g_hash_table_new_full(NULL, NULL, NULL, (GDestroyNotify)g_ptr_array_unref);
    const Room *room = room_by_id(w->room_id);
    guint i, j;
    for (i = 0; opt_readers && !w->thread_root && i < w->readers->len; i++) {
        Msg *m = shown_at(w, w->readers->pdata[i]);
        GPtrArray *l;
        if (!m || m->redacted) continue;
        if (!(l = g_hash_table_lookup(at, m))) { l = g_ptr_array_new(); g_hash_table_insert(at, m, l); }
        g_ptr_array_add(l, w->readers->pdata[i]);
    }
    for (i = 0; i < w->msgs->len; i++) {
        Msg *m = w->msgs->pdata[i];
        GPtrArray *l = g_hash_table_lookup(at, m);
        GString *s = l ? g_string_new(NULL) : NULL;
        char *names;
        for (j = 0; l && j < l->len && j < 5; j++) {
            const char *u = ((Reader *)l->pdata[j])->user;
            char *n = NULL;
            guint k;
            for (k = w->msgs->len; !n && k > 0; k--) {
                const Msg *x = w->msgs->pdata[k - 1];
                if (x->sender && x->name && !strcmp(x->sender, u)) n = clean(x->name);
            }
            if (!n) n = g_strndup(u + (*u == '@'), strcspn(u + (*u == '@'), ":"));
            g_string_append_printf(s, "%s%s", j ? ", " : "", n);
            g_free(n);
        }
        if (l && l->len > 5) g_string_append_printf(s, tr(MSG_AND_MORE), (int)l->len - 5);
        names = s ? g_string_free(s, FALSE) : NULL;
        if (g_strcmp0(names, m->readers)) { g_free(m->readers); m->readers = names; m->dirty = 1; w->any_dirty = 1; }
        else g_free(names);
        if (m->own && !m->read && m->ts > 0 && room && m->ts <= room->read_ts) { m->read = 1; m->dirty = 1; w->any_dirty = 1; }
    }
    g_hash_table_destroy(at);
}

static void free_reader(gpointer p)
{
    Reader *r = p;
    g_free(r->user); g_free(r->eid);
    g_free(r);
}

static void note_reader(ChatWin *w, const char *user, const char *eid, double ts)
{
    guint i;
    Reader *r = NULL;
    for (i = 0; i < w->readers->len; i++) if (!strcmp(((Reader *)w->readers->pdata[i])->user, user)) r = w->readers->pdata[i];
    if (r) {
        if (!strcmp(r->eid, eid) || (ts > 0 && r->ts > ts)) return;     /* they have read further already */
        g_free(r->eid);
    } else {
        r = g_new0(Reader, 1);
        r->user = g_strdup(user);
        g_ptr_array_add(w->readers, r);
    }
    r->eid = g_strdup(eid);
    r->ts = ts;
    w->readers_dirty = 1;
    dirty(w, NULL);
}

/* a read receipt of someone else */
void receipt_event(const AmxEvent *e)
{
    Room *r = room_by_id(e->room_id);
    ChatWin *w;
    double ts = e->timestamp;
    if (!r || !e->sender || !e->event_id) return;
    for (w = chats; w; w = w->next) {
        Msg *m = !strcmp(w->room_id, e->room_id) ? find_msg(w, e->event_id) : NULL;
        if (m && m->ts > 0) { ts = m->ts; break; }
    }
    if (ts > r->read_ts) r->read_ts = ts;
    for (w = chats; w; w = w->next) {
        if (strcmp(w->room_id, e->room_id)) continue;
        if (!w->thread_root) note_reader(w, e->sender, e->event_id, ts);
        w->readers_dirty = 1;
        dirty(w, NULL);
    }
}

void typing_event(const AmxEvent *e)
{
    ChatWin *w;
    char *t = clean(e->body), **n;
    g_strstrip(t);
    n = g_strsplit(t, "\n", 0);
    g_free(t);
    t = g_strjoinv(", ", n);
    g_strfreev(n);
    for (w = chats; w; w = w->next)
        if (!strcmp(w->room_id, e->room_id)) {
            g_free(w->typing);
            w->typing = *t ? g_strdup(t) : NULL;
            update_status(w);
        }
    g_free(t);
}

/* ---------------------------------------------------------------- events */

static void free_pedit(gpointer p)
{
    PendingEdit *e = p;
    g_free(e->body); g_free(e->formatted); g_free(e->msgtype);
    g_free(e);
}

static void set_str(char **d, const char *s) { g_free(*d); *d = ORNULL(s); }

/* a message changed: its row and the replies quoting it */
static void dirty_all(ChatWin *w, Msg *m)
{
    guint i;
    dirty(w, m);
    for (i = 0; i < w->msgs->len; i++) {
        Msg *x = w->msgs->pdata[i];
        if (x->reply_to && m->eid && !strcmp(x->reply_to, m->eid)) x->dirty = 1;
    }
}

static void edit_event(ChatWin *w, const AmxEvent *e)
{
    Msg *m = find_msg(w, e->relates_to);
    PendingEdit *p;
    remove_placeholder(w, e->event_id);
    if (!e->relates_to) return;
    if (m) {
        if (!m->sender || !e->sender || strcmp(m->sender, e->sender)) return;       /* only the author */
        if (m->edited && e->timestamp < m->edit_ts) return;                         /* an older edit */
        set_str(&m->body, e->body);
        set_str(&m->formatted, e->formatted);
        set_str(&m->msgtype, e->msgtype);
        m->edited = 1;
        m->edit_ts = e->timestamp;
        dirty_all(w, m);
        return;
    }
    p = g_hash_table_lookup(w->pedit, e->relates_to);                               /* the message comes later (history) */
    if (p && e->timestamp < p->ts) return;
    p = g_new0(PendingEdit, 1);
    p->body = ORNULL(e->body);
    p->formatted = ORNULL(e->formatted);
    p->msgtype = ORNULL(e->msgtype);
    p->ts = e->timestamp;
    g_hash_table_replace(w->pedit, g_strdup(e->relates_to), p);
}

/* remembers the newest message shown; the read marker follows it */
static void note_newest(ChatWin *w, const AmxEvent *e)
{
    if (e->type != AMX_EV_MESSAGE || !e->event_id || e->timestamp < w->last_ts) return;
    w->last_ts = e->timestamp;
    set_str(&w->last_event, e->event_id);
}

/* nobody reads in a minimized window, or while Amatrix is only an icon in the tray */
static int on_screen(ChatWin *w)
{
    GdkWindow *g = gtk_widget_get_window(w->win);
    return g && gtk_widget_get_visible(w->win) && !(gdk_window_get_state(g) & GDK_WINDOW_STATE_ICONIFIED);
}

/* once per round: open chat windows are read up to their newest message */
void send_read_markers(void)
{
    ChatWin *w;
    for (w = chats; w; w = w->next) {
        const Room *r = room_by_id(w->room_id);
        if (!w->last_event || w->loading || w->preview || !on_screen(w)) continue;
        if (w->marked_read && !strcmp(w->marked_read, w->last_event) && (!(r && r->unread) || w->mark_pending)) continue;
        amx_async_mark_read(A, w->room_id, w->last_event, TAG_READ);
        set_str(&w->marked_read, w->last_event);
        w->mark_pending = 1;
    }
}

static void chat_event_in(ChatWin *w, const AmxEvent *e)
{
    Msg *m;
    PendingEdit *pe;
    double ts;
    if (e->type == AMX_EV_EDIT) { edit_event(w, e); return; }
    if (e->type == AMX_EV_REDACTION && (m = find_msg(w, e->relates_to)) != NULL) {   /* a message was deleted */
        if (!m->redacted) { m->redacted = 1; dirty_all(w, m); }
        return;
    }
    if (e->type == AMX_EV_REACTION || e->type == AMX_EV_REDACTION) { reaction_event(w, e); return; }
    if (e->type == AMX_EV_POLL_VOTE || e->type == AMX_EV_POLL_END) { poll_event(w, e); return; }
    if (e->type != AMX_EV_MESSAGE && e->type != AMX_EV_UNDECRYPTABLE && e->type != AMX_EV_MEMBERSHIP) return;
    if (e->type == AMX_EV_MEMBERSHIP) {
        if (e->event_id && !g_hash_table_add(w->seen, g_strdup(e->event_id))) return;
        if (e->history) return;                                                     /* keep old history quiet */
        if (e->body && !strcmp(e->body, "knock") && e->state_key) {
            char *n = clean(e->sender_name ? e->sender_name : e->state_key);
            chat_say(w, fmt(tr(MSG_IS_KNOCKING_LET_THEM_IN), n));
            g_free(n);
        }
        if (!opt_joins) return;
    }
    m = e->event_id ? g_hash_table_lookup(w->by_eid, e->event_id) : NULL;
    if (m && !(m->undec && e->type == AMX_EV_MESSAGE)) return;                       /* history and live overlap */
    if (!m) {
        if (e->event_id && e->type != AMX_EV_MEMBERSHIP) g_hash_table_add(w->seen, g_strdup(e->event_id));
        ts = e->timestamp > 0 ? e->timestamp : w->last_ts > 0 ? w->last_ts : (double)time(NULL) * 1000;
        day_separator(w, ts);
        m = add_row(w, ROW_MSG, ts, e->event_id, NULL);
    } else {                                                                        /* the key came: readable now */
        w->n_undec--;
        m->undec = 0;
        dirty(w, m);
    }
    set_str(&m->sender, e->sender);
    set_str(&m->name, e->sender_name ? e->sender_name : e->sender);
    set_str(&m->body, e->body ? e->body : "");
    m->own = e->own;
    if (e->type == AMX_EV_UNDECRYPTABLE) { m->undec = 1; w->n_undec++; set_str(&m->reason, e->reason); return; }
    if (e->type == AMX_EV_MEMBERSHIP) { m->member = g_strdup(e->state_key ? e->state_key : ""); return; }
    set_str(&m->msgtype, e->msgtype);
    set_str(&m->formatted, e->formatted);
    set_str(&m->reply_to, e->reply_to);
    set_str(&m->thread_root, e->thread_root);
    m->mention = e->mention;
    m->redacted = e->redacted;
    m->cached = e->cached;
    m->is_poll = e->poll != NULL || is_type(m, "m.poll");
    if (e->cached) w->n_cached++;
    if (e->thread_count > m->thread_count) m->thread_count = e->thread_count;
    if ((pe = e->event_id ? g_hash_table_lookup(w->pedit, e->event_id) : NULL) != NULL) {
        set_str(&m->body, pe->body);
        set_str(&m->formatted, pe->formatted);
        set_str(&m->msgtype, pe->msgtype);
        m->edited = 1;
        m->edit_ts = pe->ts;
    }
    if (e->media && e->event_id && !e->redacted) { m->media = g_strdup(e->media); add_media(w, m); }
    if (e->poll && !e->redacted) add_poll(w, e);
    if (!e->redacted) want_preview(w, m);
    dirty_all(w, m);                                             /* replies to it may be here already (history) */
    w->readers_dirty = 1;
    if (!e->own && !e->thread_root && !w->thread_root && e->sender && e->event_id && e->timestamp > 0) {
        AmxEvent rc;                                             /* who writes has read everything before */
        memset(&rc, 0, sizeof rc);
        rc.type = AMX_EV_RECEIPT;
        rc.room_id = e->room_id;
        rc.sender = e->sender;
        rc.event_id = e->event_id;
        rc.timestamp = e->timestamp;
        receipt_event(&rc);
    }
    note_newest(w, e);
}

/* an event to the room's window and to its open thread windows */
void chat_event(const AmxEvent *e)
{
    ChatWin *w, *tw;
    if (!e->room_id) return;
    w = chat_by_room(e->room_id);
    if (e->type == AMX_EV_MESSAGE && e->thread_root) {           /* a message in a thread */
        if (w && !e->history && e->event_id && g_hash_table_add(w->seen, g_strdup(e->event_id))) {
            Msg *root = find_msg(w, e->thread_root);
            if (root) { root->thread_count++; dirty(w, root); }
        }
        if (w) remove_placeholder(w, e->event_id);
        if ((tw = chat_thread(e->room_id, e->thread_root)) != NULL) chat_event_in(tw, e);
        return;
    }
    if (w) chat_event_in(w, e);
    if (e->type == AMX_EV_MEMBERSHIP || e->type == AMX_EV_UNDECRYPTABLE) return;
    for (tw = chats; tw; tw = tw->next)                          /* the root, edits, reactions, deleting */
        if (tw->thread_root && !strcmp(tw->room_id, e->room_id)
            && (e->type != AMX_EV_MESSAGE || (e->event_id && !strcmp(e->event_id, tw->thread_root)))) chat_event_in(tw, e);
}

/* ---------------------------------------------------------------- history, jumps, export */

static void load_page(ChatWin *w)
{
    w->loading = w->loading_older = 1;
    gtk_widget_set_sensitive(w->older, FALSE);
    if (w->thread_root) amx_async_load_thread(A, w->room_id, w->thread_root, OLDER_PAGE, 0, TAG_THREAD);
    else amx_async_load_history(A, w->room_id, OLDER_PAGE, 0, TAG_HIST);
    update_status(w);
}

static int n_messages(ChatWin *w)
{
    guint i;
    int n = 0;
    for (i = 0; i < w->msgs->len; i++) n += ((Msg *)w->msgs->pdata[i])->kind == ROW_MSG;
    return n;
}

void load_older(ChatWin *w)
{
    if (w->loading || w->at_start || !A) return;
    w->older_tries = 0;
    w->older_msgs = n_messages(w);
    chat_say(w, NULL);
    /* what is on screen stays there; the new page is above it */
    if (w->stick) { w->seen_upper = gtk_adjustment_get_upper(w->adj); w->seen_page = gtk_adjustment_get_page_size(w->adj);
                    adj_value(w->adj, w); w->stick = 0; }
    load_page(w);
}

/* the message at or after ts (the nearest) */
static void jump_step(ChatWin *w)
{
    double oldest = 0;
    Msg *best = NULL;
    guint i;
    for (i = 0; i < w->msgs->len; i++) {
        Msg *m = w->msgs->pdata[i];
        if (m->kind != ROW_MSG || m->ts <= 0) continue;
        if (oldest == 0 || m->ts < oldest) oldest = m->ts;
        if (m->ts >= w->jump_ts && (!best || m->ts < best->ts)) best = m;
    }
    if (oldest > w->jump_ts && !w->at_start && w->jump_pages < 30) { w->jump_pages++; load_page(w); return; }
    if (best) show_row(w, best);
    chat_say(w, g_strdup(oldest > w->jump_ts ? tr(MSG_THE_HISTORY_DOES_NOT_GO) : best ? "" : tr(MSG_THERE_ARE_NO_MESSAGES_AFTER)));
    w->jump_ts = 0;
}

static void jump_to_date(ChatWin *w, const char *date)
{
    int d = 0, mo = 0, y = 0;
    struct tm tm;
    time_t t;
    if ((sscanf(date, "%d.%d.%d", &d, &mo, &y) != 3 && sscanf(date, "%d-%d-%d", &y, &mo, &d) != 3)
        || mo < 1 || mo > 12 || d < 1 || d > 31) { chat_say(w, g_strdup(tr(MSG_PLEASE_GIVE_THE_DATE_AS))); return; }
    if (y < 100) y += 2000;
    memset(&tm, 0, sizeof tm);
    tm.tm_mday = d; tm.tm_mon = mo - 1; tm.tm_year = y - 1900; tm.tm_isdst = -1;
    if ((t = mktime(&tm)) == (time_t)-1) { chat_say(w, g_strdup(tr(MSG_THAT_DATE_DOES_NOT_WORK))); return; }
    w->jump_ts = (double)t * 1000.0;
    w->jump_pages = 0;
    chat_say(w, g_strdup(tr(MSG_LOOKING_FOR_THE_DAY)));
    if (!w->loading) jump_step(w);
}

/* "--- new messages ---" above the first unread message, and show it */
static void mark_first_unread(ChatWin *w)
{
    GList *rows = chat_rows(w), *l;
    int left = w->unread_open;
    Msg *first = NULL;
    w->unread_done = 1;
    for (l = g_list_last(rows); l && left > 0; l = l->prev) {
        Msg *m = l->data;
        if (m->kind == ROW_MSG && !m->own && !m->undec && !m->member) { first = m; left--; }
    }
    g_list_free(rows);
    if (!first) return;
    if (left > 0 && !w->at_start) chat_say(w, g_strdup(tr(MSG_MORE_UNREAD_MESSAGES_THE_UP)));
    show_row(w, add_row(w, ROW_NEW, first->ts, NULL, g_strdup(tr(MSG_NEW_MESSAGES))));
}

static void write_export(ChatWin *w, const char *path)
{
    const Room *r = room_by_id(w->room_id);
    const char *title = r ? r->name : w->title;
    int html = g_str_has_suffix(path, ".html") || g_str_has_suffix(path, ".htm"), n = 0;
    GString *o = g_string_new(NULL);
    GList *rows = chat_rows(w), *l;
    char *e = g_markup_escape_text(title, -1);
    if (html) g_string_append_printf(o, "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>%s</title><style>body{font-family:"
                                     "sans-serif}.t{color:#888}.n{font-weight:bold}</style></head><body>\n<h1>%s</h1>\n", e, e);
    else g_string_append_printf(o, "Amatrix - %s\n\n", title);
    g_free(e);
    for (l = rows; l; l = l->next) {
        const Msg *m = l->data;
        char when[32], *name, *body;
        time_t t = (time_t)(m->ts / 1000);
        struct tm tm;
        if (m->kind != ROW_MSG || m->undec || m->member || m->redacted || !m->body) continue;
        localtime_r(&t, &tm);
        strftime(when, sizeof when, tr(MSG_FMT_DATETIME), &tm);
        name = clean(m->name);
        body = clean(m->body);
        if (html) {
            char *hn = g_markup_escape_text(name, -1), *hb = g_markup_escape_text(body, -1), **br = g_strsplit(hb, "\n", 0);
            g_free(hb);
            hb = g_strjoinv("<br>", br);
            g_string_append_printf(o, "<p><span class=\"t\">%s</span> <span class=\"n\">%s:</span> %s</p>\n", when, hn, hb);
            g_strfreev(br); g_free(hn); g_free(hb);
        } else g_string_append_printf(o, "%s %s: %s\n", when, name, body);
        g_free(name); g_free(body);
        n++;
    }
    g_list_free(rows);
    if (html) g_string_append(o, "</body></html>\n");
    if (g_file_set_contents(path, o->str, o->len, NULL)) chat_say(w, fmt(tr(MSG_MESSAGES_EXPORTED), n));
    else chat_say(w, g_strdup(tr(MSG_THE_FILE_CANNOT_BE_WRITTEN)));
    g_string_free(o, TRUE);
}

static void export_step(ChatWin *w)
{
    if (!w->at_start && w->jump_pages < 60) { w->jump_pages++; load_page(w); return; }
    write_export(w, w->export_path);
    g_free(w->export_path);
    w->export_path = NULL;
}

void export_chat(ChatWin *w, const char *path, int all)
{
    if (!all) { write_export(w, path); return; }
    g_free(w->export_path);
    w->export_path = g_strdup(path);
    w->jump_pages = 0;
    chat_say(w, g_strdup(tr(MSG_LOADING_THE_WHOLE_HISTORY)));
    if (!w->loading) export_step(w);
}

static void older_state(ChatWin *w)
{
    gtk_widget_set_sensitive(w->older, !w->at_start);
    gtk_widget_set_tooltip_text(w->older, tr(w->at_start ? MSG_START_OF_THE_CHAT_NO : MSG_LOAD_20_OLDER_MESSAGES));
}

void history_done(const AmxMsg *m)
{
    ChatWin *w = chat_by_room(m->result);
    if (!w) return;
    if (w->loading_older && !m->status && !m->at_start && !w->jump_ts && !w->export_path
        && n_messages(w) < w->older_msgs + OLDER_PAGE / 2 && ++w->older_tries < 5) {
        /* the page was shown already (local history cache): the next one */
        amx_async_load_history(A, w->room_id, OLDER_PAGE, 0, TAG_HIST);
        return;
    }
    if (!w->loading_older && !w->receipts_asked) {
        w->receipts_asked = 1;                            /* who has read what: also from before */
        amx_async_receipts(A, w->room_id);
    }
    w->loading = w->loading_older = 0;
    w->at_start = m->status == 0 && m->at_start;
    older_state(w);
    if (m->status) { chat_say(w, fmt(tr(MSG_HISTORY), m->error ? m->error : tr(MSG_ERROR))); return; }
    update_status(w);
    if (w->jump_ts > 0) { jump_step(w); return; }
    if (w->export_path) { export_step(w); return; }
    if (w->unread_open > 0 && !w->unread_done && n_messages(w)) mark_first_unread(w);
}

void thread_done(const AmxMsg *m)
{
    ChatWin *w;
    for (w = chats; w; w = w->next) {
        if (!w->thread_root || !m->result || strcmp(w->thread_root, m->result)) continue;
        w->loading = w->loading_older = 0;
        w->at_start = m->status == 0 && m->at_start;
        older_state(w);
        if (m->status) chat_say(w, fmt(tr(MSG_THREAD_3), m->error ? m->error : tr(MSG_ERROR)));
        update_status(w);
    }
}

/* ---------------------------------------------------------------- writing */

/* back to plain writing (no reply, no edit, no quote) */
void clear_mode(ChatWin *w)
{
    g_clear_pointer(&w->quote, g_free);
    g_clear_pointer(&w->reply_eid, g_free);
    g_clear_pointer(&w->edit_eid, g_free);
    gtk_widget_hide(w->modebar);
}

static void focus_input(ChatWin *w)
{
    gtk_widget_grab_focus(w->entry);
    gtk_editable_set_position(GTK_EDITABLE(w->entry), -1);
}

static void show_mode(ChatWin *w, char *coded)
{
    label_coded(w->modetext, coded);
    g_free(coded);
    gtk_widget_show_all(w->modebar);
    focus_input(w);
}

/* the quote line without its indent and arrow */
static char *quoted(ChatWin *w, Msg *m, int msg)
{
    char *q = quote_line(w, m->eid), *p = strstr(q, "\302\273"), *r = fmt(tr(msg), p ? p + 2 : "");
    g_free(q);
    return r;
}

void start_reply(ChatWin *w, Msg *m)
{
    clear_mode(w);
    w->reply_eid = g_strdup(m->eid);
    show_mode(w, quoted(w, m, MSG_REPLY_TO));
}

void start_quote(ChatWin *w, Msg *m)
{
    clear_mode(w);
    w->quote = g_strdup(m->body ? m->body : "");
    show_mode(w, quoted(w, m, MSG_QUOTE));
}

void start_edit(ChatWin *w, Msg *m)
{
    char *t = clean(m->body);
    clear_mode(w);
    w->edit_eid = g_strdup(m->eid);
    gtk_entry_set_text(GTK_ENTRY(w->entry), t);
    g_free(t);
    show_mode(w, g_strdup(tr(MSG_EDIT_MESSAGE_RETURN_SAVES)));
}

/* cursor up in an empty input: edit our newest message */
void edit_newest_own(ChatWin *w)
{
    Msg *best = NULL;
    guint i;
    if (*gtk_entry_get_text(GTK_ENTRY(w->entry)) || w->edit_eid) return;
    for (i = 0; i < w->msgs->len; i++) {
        Msg *m = w->msgs->pdata[i];
        if (m->kind != ROW_MSG || !m->own || m->redacted || m->undec || m->member || !m->body
            || (m->msgtype && !is_type(m, "m.text") && !is_type(m, "m.emote"))) continue;
        if (!best || m->ts > best->ts) best = m;
    }
    if (best) start_edit(w, best);
}

void delete_msg(ChatWin *w, Msg *m, int ask)
{
    char *eid = g_strdup(m->eid);
    if ((!ask || request(w->win, "Amatrix", tr(MSG_DELETE_CANCEL), tr(MSG_DELETE_THIS_MESSAGE_FOR_EVERYONE)) == 1) && chat_alive(w) && A)
        amx_async_redact(A, w->room_id, eid, TAG_REACT);
    g_free(eid);
}

void copy_msg(ChatWin *w, Msg *m)
{
    if (m->redacted || !m->body) return;
    clip_write(m->body);
    chat_say(w, g_strdup(tr(MSG_TEXT_COPIED)));
}

void copy_link(ChatWin *w, Msg *m)
{
    char *l = g_strdup_printf("https://matrix.to/#/%s/%s", w->room_id, m->eid);
    clip_write(l);
    g_free(l);
    chat_say(w, g_strdup(tr(MSG_LINK_COPIED)));
}

static void clear_mentions(ChatWin *w)
{
    while (w->n_ment) { w->n_ment--; g_free(w->ment_name[w->n_ment]); g_free(w->ment_id[w->n_ment]); }
}

static void add_mention(ChatWin *w, const char *name, const char *id)
{
    if (w->n_ment >= 16) return;
    w->ment_name[w->n_ment] = g_strdup(name);
    w->ment_id[w->n_ment++] = g_strdup(id);
}

void mention_person(ChatWin *w, const char *name, const char *id)
{
    const char *t = gtk_entry_get_text(GTK_ENTRY(w->entry));
    char *n = g_strconcat(t, *t && !g_str_has_suffix(t, " ") ? " " : "", name, " ", NULL);
    add_mention(w, name, id);
    gtk_entry_set_text(GTK_ENTRY(w->entry), n);
    g_free(n);
    focus_input(w);
}

/* a message to the server from this window (reply / thread / edit mode applied) */
static void send_out(ChatWin *w, const char *msgtype, const char *body, const char *html, const char *mentions)
{
    AmxOutMsg om;
    memset(&om, 0, sizeof om);
    om.msgtype = msgtype;
    om.body = body;
    om.html = html;
    om.mentions = mentions;
    if (w->edit_eid) om.replaces = w->edit_eid;
    else { om.reply_to = w->reply_eid; om.thread_root = w->thread_root; }
    amx_async_send_message(A, w->room_id, &om, TAG_SEND);
    clear_mode(w);
    g_queue_push_tail(&q_send, win_key(w));
    w->sending++;
    chat_say(w, NULL);
    to_bottom(w);
}

/* the part after the user ID ("@a:b reason" -> "reason") */
static const char *after_word(const char *t)
{
    while (*t == ' ') t++;
    while (*t && *t != ' ') t++;
    while (*t == ' ') t++;
    return t;
}

static char *strip_tags(const char *h)
{
    GString *o = g_string_new(NULL);
    int in = 0;
    for (; *h; h++) { if (*h == '<') in = 1; else if (*h == '>') in = 0; else if (!in) g_string_append_c(o, *h); }
    return g_string_free(o, FALSE);
}

/* 1 = a command (done or refused), 0 = send the text as it is */
static int chat_command(ChatWin *w, const char *t)
{
    char *cmd, *u, *room = NULL;
    const char *arg;
    int keep = 0;
    if (t[0] != '/' || t[1] == '/' || t[1] == ' ' || !t[1]) return 0;
    cmd = g_strndup(t + 1, strcspn(t + 1, " "));
    arg = t + 1 + strlen(cmd);
    while (*arg == ' ') arg++;
    { char *l = g_ascii_strdown(cmd, -1); g_free(cmd); cmd = l; }
#define IS(x) (!strcmp(cmd, x))
    if (IS("me") || IS("shrug") || IS("spoiler") || IS("plain") || IS("html")) {
        if (!*arg && !IS("shrug")) { chat_say(w, g_strdup(tr(MSG_PLEASE_ADD_A_TEXT))); keep = 1; }
        else if (IS("me")) send_out(w, "m.emote", arg, NULL, NULL);
        else if (IS("plain")) send_out(w, NULL, arg, NULL, NULL);
        else if (IS("shrug")) {
            char *b = g_strconcat("\302\257\\_(\343\203\204)_/\302\257", *arg ? " " : "", arg, NULL);
            send_out(w, NULL, b, NULL, NULL);
            g_free(b);
        } else if (IS("spoiler")) {
            char *e = md_escape(arg), *h = g_strdup_printf("<span data-mx-spoiler>%s</span>", e ? e : "");
            send_out(w, NULL, arg, h, NULL);
            free(e); g_free(h);
        } else { char *b = strip_tags(arg); send_out(w, NULL, b, arg, NULL); g_free(b); }   /* the plain body without the tags */
    } else if (IS("nick") || IS("myroomnick") || IS("topic") || IS("roomname")) {
        if (!*arg && !IS("topic")) { chat_say(w, g_strdup(tr(MSG_PLEASE_ADD_A_NAME))); keep = 1; }
        else {
            if (IS("nick")) amx_async_set_profile(A, "name", arg, TAG_CMD);
            else if (IS("myroomnick")) amx_async_room_nick(A, w->room_id, arg, TAG_CMD);
            else amx_async_room_set(A, w->room_id, IS("topic") ? "topic" : "name", arg, TAG_CMD);
            chat_say(w, g_strdup(tr(MSG_PLEASE_WAIT)));
        }
    } else if (IS("invite") || IS("ignore") || IS("unignore") || IS("whois") || IS("op") || IS("deop") || IS("kick")
               || IS("remove") || IS("ban") || IS("unban")) {
        const char *v = after_word(arg);
        u = full_user_id(arg);
        if (!*u) { chat_say(w, g_strdup(tr(MSG_PLEASE_ADD_A_USER_NAME))); keep = 1; }
        else {
            if (IS("invite")) amx_async_invite(A, w->room_id, u, TAG_CMD);
            else if (IS("ignore") || IS("unignore")) amx_async_ignore(A, u, IS("ignore"), TAG_CMD);
            else if (IS("whois")) amx_async_profile_of(A, u, TAG_WHOIS);
            else if (IS("op") || IS("deop")) amx_async_moderate(A, w->room_id, u, "power", NULL, IS("deop") ? 0 : *v ? atoi(v) : 50, TAG_CMD);
            else amx_async_moderate(A, w->room_id, u, IS("remove") ? "kick" : cmd, v, 0, TAG_CMD);
            if (!IS("whois")) chat_say(w, g_strdup(tr(MSG_PLEASE_WAIT)));
        }
        g_free(u);
    } else if (IS("join") || IS("knock")) {
        if (!*arg) { chat_say(w, g_strdup(tr(MSG_PLEASE_ADD_A_ROOM_NAME))); keep = 1; }
        else if (IS("join")) amx_async_join(A, arg, TAG_JOIN);
        else { amx_async_knock(A, arg, NULL, TAG_CMD); chat_say(w, g_strdup(tr(MSG_KNOCKING))); }
    } else if (IS("upgraderoom")) {
        char *v = g_strdup(arg);
        room = g_strdup(w->room_id);
        if (request(w->win, "Amatrix", tr(MSG_UPGRADE_CANCEL), tr(MSG_UPGRADE_THE_ROOM_TO_A)) == 1 && A) {
            amx_async_upgrade(A, room, *v ? v : NULL, TAG_CMD);
            if (chat_alive(w)) chat_say(w, g_strdup(tr(MSG_UPGRADING)));
        }
        g_free(v); g_free(room);
        if (!chat_alive(w)) { g_free(cmd); return 1; }
    } else if (IS("part") || IS("leave")) {
        if (!w->thread_root) {
            gtk_entry_set_text(GTK_ENTRY(w->entry), "");
            leave_room(w->room_id, 0, w->win);                    /* closes the window */
            g_free(cmd);
            return 1;
        }
    } else if (IS("jumptodate")) jump_to_date(w, arg);
    else if (IS("help")) {
        char *h = g_strconcat("\33n", tr(MSG_ME_TEXT_ACTION_NAME_TEXT), NULL);
        notice(w->win, tr(MSG_AMATRIX_COMMANDS), h);
        g_free(h);
    } else { chat_say(w, fmt(tr(MSG_UNKNOWN_COMMAND_HELP_SHOWS_THEM), cmd)); keep = 1; }   /* the text stays in the input */
#undef IS
    g_free(cmd);
    if (!keep) gtk_entry_set_text(GTK_ENTRY(w->entry), "");
    return 1;
}

void chat_send(ChatWin *w)
{
    char *text = g_strdup(gtk_entry_get_text(GTK_ENTRY(w->entry))), *u, *body, *html, *ids = NULL;
    const char *names[16], *idl[16];
    int i, n = 0;
    if (!*text || !A || w->preview) { g_free(text); return; }
    if (chat_command(w, text)) { g_free(text); if (chat_alive(w)) focus_input(w); return; }
    if (!w->thread_root && draft_of(w->room_id)) { set_draft(w->room_id, NULL); save_prefs(); redraw_rooms(); }
    u = g_strdup(text[0] == '/' && text[1] == '/' ? text + 1 : text);
    if (w->quote) {                                               /* "> quote" above it: markdown makes it a quote */
        char **l = g_strsplit(w->quote, "\n", 0), *q = g_strjoinv("\n> ", l), *t = g_strconcat("> ", q, "\n\n", u, NULL);
        g_strfreev(l); g_free(q); g_free(u);
        u = t;
    }
    body = expand_shortcodes(u);
    html = md_to_html(body);
    for (i = 0; i < w->n_ment; i++) if (strstr(body, w->ment_name[i])) { names[n] = w->ment_name[i]; idl[n++] = w->ment_id[i]; }
    if (n) {
        char *base = html ? html : md_escape(body), *with = md_mentions(base, names, idl, n);
        GString *s = g_string_new(NULL);
        free(base);
        html = with;
        for (i = 0; i < n; i++) g_string_append_printf(s, "%s%s", i ? "\n" : "", idl[i]);
        ids = g_string_free(s, FALSE);
    }
    send_out(w, NULL, body, html, ids);
    g_free(ids); free(html); g_free(body); g_free(u); g_free(text);
    clear_mentions(w);
    gtk_entry_set_text(GTK_ENTRY(w->entry), "");
    focus_input(w);
}

void send_file(ChatWin *w, const char *path)
{
    char *name = g_path_get_basename(path);
    amx_async_send_file(A, w->room_id, path, name, w->thread_root, TAG_FILE);
    g_free(name);
    g_queue_push_tail(&q_send, win_key(w));
    w->uploading++;
    chat_say(w, NULL);
}

void send_done(const AmxMsg *m, int file)
{
    char *key = g_queue_pop_head(&q_send), *t;
    ChatWin *w = win_of_key(key);
    const char *e = m->error ? m->error : "";
    if (w) {
        int *n = file ? &w->uploading : &w->sending;
        if (*n) (*n)--;
        if (m->status) chat_say(w, fmt(tr(file ? MSG_FILE_NOT_SENT : MSG_SENDING_FAILED), e));
        update_status(w);
    } else if (m->status) {
        t = fmt(tr(file ? MSG_FILE_NOT_SENT_2 : MSG_MESSAGE_NOT_SENT), e);
        notice(active_window(), "Amatrix", t);
        g_free(t);
    }
    g_free(key);
}

void note_invite(const char *room_id)
{
    ChatWin *w = chat_by_room(room_id);
    g_queue_push_tail(&q_invite, g_strdup(room_id));
    if (w) { w->inviting++; chat_say(w, NULL); }
}

void invite_done(const AmxMsg *m)
{
    char *room = g_queue_pop_head(&q_invite), *t;
    ChatWin *w = chat_by_room(room);
    if (w) {
        if (w->inviting) w->inviting--;
        if (m->status) chat_say(w, fmt(tr(MSG_INVITING_FAILED), m->error ? m->error : ""));
        update_status(w);
    } else if (m->status) {
        t = fmt(tr(MSG_INVITING_DID_NOT_WORK), m->error ? m->error : "");
        notice(active_window(), "Amatrix", t);
        g_free(t);
    }
    g_free(room);
}

/* ---- suggestions above the input: @names, :emojis: */

static int prefix_ci(const char *s, const char *pre)
{
    char *a = g_utf8_casefold(s, -1), *b = g_utf8_casefold(pre, -1);
    int r = g_str_has_prefix(a, b);
    g_free(a); g_free(b);
    return r;
}

static void clear_suggestions(ChatWin *w)
{
    int k;
    for (k = 0; k < 5; k++) { g_clear_pointer(&w->stext[k], g_free); g_clear_pointer(&w->sid[k], g_free); }
    w->n_sugg = 0;
    gtk_widget_hide(w->sugg);
}

static const char *last_word(const char *t)
{
    const char *sp = strrchr(t, ' ');
    return sp ? sp + 1 : t;
}

static void update_suggestions(ChatWin *w)
{
    const char *tok = last_word(gtk_entry_get_text(GTK_ENTRY(w->entry)));
    int k, n = 0;
    clear_suggestions(w);
    if (tok[0] == '@' && tok[1]) {
        if (!w->mem_asked) { w->mem_asked = 1; amx_async_members(A, w->room_id, TAG_MEMB2); return; }
        for (k = 0; k < w->n_mem && n < 5; k++) {
            char *nm = clean(w->mem[k].name);
            if (!strcmp(w->mem[k].membership, "join") && !(my_user && !strcmp(w->mem[k].user_id, my_user))
                && (prefix_ci(nm, tok + 1) || prefix_ci(w->mem[k].user_id + 1, tok + 1))) {
                w->stext[n] = nm;
                w->sid[n++] = g_strdup(w->mem[k].user_id);
            } else g_free(nm);
        }
    } else if (tok[0] == ':' && strlen(tok) >= 3 && !strchr(tok + 1, ':'))
        for (k = 0; k < (int)G_N_ELEMENTS(shortcodes) && n < 5; k++)
            if (prefix_ci(shortcodes[k].code, tok + 1)) w->stext[n++] = g_strdup_printf(":%s:", shortcodes[k].code);
    w->n_sugg = n;
    for (k = 0; k < 5; k++) {
        char *l = NULL;
        guint i;
        if (k < n && !w->sid[k])                             /* the emoji beside its name */
            for (i = 0; i < G_N_ELEMENTS(shortcodes); i++)
                if (!strncmp(shortcodes[i].code, w->stext[k] + 1, strlen(w->stext[k]) - 2)
                    && strlen(shortcodes[i].code) == strlen(w->stext[k]) - 2) l = g_strconcat(shortcodes[i].utf8, " ", w->stext[k], NULL);
        if (k < n) {
            gtk_button_set_label(GTK_BUTTON(w->sbtn[k]), l ? l : w->stext[k]);
            gtk_label_set_ellipsize(GTK_LABEL(gtk_bin_get_child(GTK_BIN(w->sbtn[k]))), PANGO_ELLIPSIZE_END);
        }
        gtk_widget_set_visible(w->sbtn[k], k < n);
        g_free(l);
    }
    if (n) gtk_widget_show(w->sugg);
}

/* a suggestion chosen: it replaces the word being typed */
void complete(ChatWin *w, int k)
{
    const char *t = gtk_entry_get_text(GTK_ENTRY(w->entry)), *tok = last_word(t);
    char *n;
    if (k < 0 || k >= w->n_sugg) return;
    n = g_strdup_printf("%.*s%s ", (int)(tok - t), t, w->stext[k]);
    if (w->sid[k]) add_mention(w, w->stext[k], w->sid[k]);
    gtk_entry_set_text(GTK_ENTRY(w->entry), n);
    g_free(n);
    clear_suggestions(w);
    focus_input(w);
}

static void sugg_clicked(GtkWidget *b, gpointer d)
{
    complete(d, GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "k")));
}

static void free_mem(ChatWin *w)
{
    int i;
    for (i = 0; i < w->n_mem; i++) {
        g_free(w->mem[i].user_id); g_free(w->mem[i].name); g_free(w->mem[i].avatar_url); g_free(w->mem[i].membership);
    }
    g_free(w->mem);
    w->mem = NULL;
    w->n_mem = 0;
}

void got_members2(const AmxMsg *m)
{
    ChatWin *w;
    int i;
    for (w = chats; w; w = w->next) {
        if (m->status || !m->result || strcmp(w->room_id, m->result) || !w->mem_asked) continue;
        free_mem(w);
        w->mem = g_new0(AmxMember, m->n + 1);
        w->n_mem = m->n;
        for (i = 0; i < m->n; i++) {
            w->mem[i].user_id = g_strdup(m->members[i].user_id);
            w->mem[i].name = g_strdup(m->members[i].name);
            w->mem[i].membership = g_strdup(m->members[i].membership ? m->members[i].membership : "");
            w->mem[i].power = m->members[i].power;
        }
        update_suggestions(w);
    }
}

/* the input changed: "typing" to the server (renewed every 20 s), or stopped */
static void typing_stop(ChatWin *w)
{
    if (!w->typing_on) return;
    w->typing_on = 0;
    if (A) amx_async_typing(A, w->room_id, 0);
}

static void input_changed(GtkWidget *e, gpointer d)
{
    ChatWin *w = d;
    gint64 now = g_get_monotonic_time() / G_USEC_PER_SEC;
    if (!A) return;
    update_suggestions(w);
    if (!*gtk_entry_get_text(GTK_ENTRY(e)) || w->edit_eid) typing_stop(w);
    else if (opt_typing && (!w->typing_on || now - w->typing_sent >= 20)) {
        w->typing_on = 1;
        w->typing_sent = now;
        amx_async_typing(A, w->room_id, 30000);
    }
}

/* ---------------------------------------------------------------- pins, replaced rooms */

static GHashTable *pin_texts;                   /* event ID -> its text (NULL: asked for) */

void remember_pin_text(const char *eid, const char *body)
{
    char *t, *c;
    if (!eid || !body) return;
    if (!pin_texts) pin_texts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    if (g_hash_table_lookup(pin_texts, eid)) return;
    t = g_strdelimit(clean(body), "\n", ' ');
    if (g_utf8_strlen(t, -1) > 120) { c = g_utf8_substring(t, 0, 117); g_free(t); t = g_strconcat(c, "...", NULL); g_free(c); }
    g_hash_table_insert(pin_texts, g_strdup(eid), t);
}

/* the bar above the input shows the newest pin */
void update_pinbar(ChatWin *w)
{
    const Room *r = room_by_id(w->room_id);
    const char *pins = r && !w->thread_root ? r->pinned : NULL, *last, *t;
    Msg *m;
    int n = 1;
    gtk_widget_set_visible(w->tombbar, r && r->replacement && !w->thread_root);
    g_clear_pointer(&w->coded_pin, g_free);
    g_clear_pointer(&w->pin_shown, g_free);
    if (!pins || !*pins) { gtk_widget_hide(w->pinbar); return; }
    for (last = pins; strchr(last, '\n'); last = strchr(last, '\n') + 1) n++;       /* the last one is the newest */
    w->pin_shown = g_strdup(last);
    if (!pin_texts) pin_texts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    if ((m = find_msg(w, last)) != NULL) remember_pin_text(last, m->body);
    if (!g_hash_table_contains(pin_texts, last)) {
        g_hash_table_insert(pin_texts, g_strdup(last), NULL);
        amx_async_fetch_event(A, w->room_id, last, TAG_FETCH);
    }
    t = g_hash_table_lookup(pin_texts, last);
    w->coded_pin = fmt(tr(MSG_PINNED), n > 1 ? tr(MSG_NEWEST) : "", t ? t : "...");
    label_coded(gtk_bin_get_child(GTK_BIN(w->pinbar)), w->coded_pin);
    gtk_widget_show(w->pinbar);
}

static void pin_clicked(GtkWidget *b, gpointer d)
{
    ChatWin *w = d;
    Msg *m = find_msg(w, w->pin_shown);
    (void)b;
    if (m) { show_row(w, m); mark_msg(w, m); }
    else chat_say(w, g_strdup(tr(MSG_THE_PINNED_MESSAGE_IS_OLDER)));
}

/* the room was upgraded: to the new one (joined first if need be) */
void go_replacement(ChatWin *w)
{
    const Room *r = room_by_id(w->room_id), *nr;
    if (!r || !r->replacement) return;
    nr = room_by_id(r->replacement);
    if (nr && !nr->invited) { open_chat(nr->id); return; }
    g_free(pending_open);
    pending_open = g_strdup(r->replacement);
    amx_async_join(A, r->replacement, TAG_JOIN);
    chat_say(w, g_strdup(tr(MSG_JOINING_THE_NEW_ROOM)));
}

/* ---------------------------------------------------------------- the window */

static void tool_state(ChatWin *w)
{
    const Room *r = room_by_id(w->room_id);
    gtk_widget_set_sensitive(w->replyb, action_enabled(ID_REPLY, r, w));
    gtk_widget_set_sensitive(w->editb, action_enabled(ID_EDIT, r, w));
    gtk_widget_set_sensitive(w->delb, action_enabled(ID_DELETE, r, w));
}

void mark_msg(ChatWin *w, Msg *m)
{
    w->marked = m;
    if (m) gtk_list_box_select_row(GTK_LIST_BOX(w->list), GTK_LIST_BOX_ROW(m->row));
    else gtk_list_box_unselect_all(GTK_LIST_BOX(w->list));
    tool_state(w);
    update_menus();
}

/* a tap marks a message, a second one takes the mark away */
static void msg_activated(GtkListBox *l, GtkListBoxRow *row, gpointer d)
{
    ChatWin *w = d;
    Msg *m = g_object_get_data(G_OBJECT(row), "msg");
    (void)l;
    mark_msg(w, m == w->marked ? NULL : m);
}

static void msg_popup(GtkGesture *g, ChatWin *w, double y)
{
    static const int ids[] = { ID_REPLY, ID_EDIT, ID_DELETE, ID_REACT, 0, ID_QUOTE, ID_FWD, ID_COPY, ID_COPYLINK, ID_PIN,
                               ID_EDITHIST, ID_REPORT, 0, ID_P_DM, ID_P_INFO, ID_P_MENTION, ID_P_IGNORE, -1 };
    GtkListBoxRow *row = gtk_list_box_get_row_at_y(GTK_LIST_BOX(w->list), (int)y);
    Msg *m = row ? g_object_get_data(G_OBJECT(row), "msg") : NULL;
    if (!m || m->kind != ROW_MSG) return;
    mark_msg(w, m);
    popup_menu(make_popup(ids, w, w->win), g);
}

static void msg_long_press(GtkGesture *g, double x, double y, gpointer d)
{
    (void)x;
    gtk_gesture_set_state(g, GTK_EVENT_SEQUENCE_CLAIMED);
    msg_popup(g, d, y);
}

static void msg_right_press(GtkGesture *g, int n, double x, double y, gpointer d)
{
    (void)n; (void)x;
    msg_popup(g, d, y);
}

static gboolean input_key(GtkWidget *e, GdkEventKey *k, gpointer d)
{
    ChatWin *w = d;
    if (k->keyval == GDK_KEY_Up && !*gtk_entry_get_text(GTK_ENTRY(e))) { edit_newest_own(w); return TRUE; }
    if (k->keyval == GDK_KEY_Escape && gtk_widget_get_visible(w->modebar)) {
        if (w->edit_eid) gtk_entry_set_text(GTK_ENTRY(e), "");
        clear_mode(w);
        return TRUE;
    }
    if (k->keyval == GDK_KEY_Tab && w->n_sugg) { complete(w, 0); return TRUE; }
    return FALSE;
}

static void files_dropped(GtkWidget *win, GdkDragContext *c, int x, int y, GtkSelectionData *sd, guint info, guint t, gpointer d)
{
    char **u = gtk_selection_data_get_uris(sd), *path;
    int i, ok = 0;
    (void)win; (void)x; (void)y; (void)info;
    for (i = 0; u && u[i]; i++)
        if ((path = g_filename_from_uri(u[i], NULL, NULL)) != NULL) {
            if (!((ChatWin *)d)->preview && g_file_test(path, G_FILE_TEST_IS_REGULAR)) { send_file(d, path); ok = 1; }
            g_free(path);
        }
    g_strfreev(u);
    gtk_drag_finish(c, ok, FALSE, t);
}

static void tool_clicked(GtkWidget *b, gpointer d)
{
    ChatWin *w = d;
    if (b == w->older) load_older(w);
    else if (b == w->reactb) open_picker(w);
    else if (b == w->inviteb) show_invite(w->room_id);
    else if (b == w->infob) open_info(w->room_id);
    else if (b == w->leaveb) leave_room(w->room_id, 1, w->win);
    else if (b == w->attachb) {
        GSList *f = pick_files(w->win, tr(MSG_SEND_A_PICTURE_OR_FILE_2)), *l;
        for (l = f; l; l = l->next) if (chat_alive(w)) send_file(w, l->data);
        g_slist_free_full(f, g_free);
    } else if (w->marked) do_action(b == w->replyb ? ID_REPLY : b == w->editb ? ID_EDIT : ID_DELETE, w, w->win);
}

static GtkWidget *tool(ChatWin *w, GtkWidget *bar, const char *art, const char *tip)
{
    GtkWidget *b = icon_button(art, tip);
    GtkToolItem *it = gtk_tool_item_new();
    char *t = g_strndup(tip, strcspn(tip, "\n"));
    GtkWidget *mi = gtk_menu_item_new_with_label(t);   /* in a narrow window: the entry in the menu at the bar's end */
    g_free(t);
    g_signal_connect(b, "clicked", G_CALLBACK(tool_clicked), w);
    g_signal_connect_swapped(mi, "activate", G_CALLBACK(gtk_button_clicked), b);
    g_object_bind_property(b, "sensitive", mi, "sensitive", G_BINDING_SYNC_CREATE);
    g_object_bind_property(b, "visible", it, "visible", G_BINDING_DEFAULT);
    gtk_container_add(GTK_CONTAINER(it), b);
    gtk_container_set_border_width(GTK_CONTAINER(it), 1);
    gtk_tool_item_set_proxy_menu_item(it, "amatrix", mi);
    gtk_toolbar_insert(GTK_TOOLBAR(bar), it, -1);
    return b;
}

static void send_clicked(GtkWidget *b, gpointer d) { (void)b; chat_send(d); }
static void tomb_clicked(GtkWidget *b, gpointer d) { (void)b; go_replacement(d); }

static void mode_cancel(GtkWidget *b, gpointer d)
{
    ChatWin *w = d;
    (void)b;
    if (w->edit_eid) gtk_entry_set_text(GTK_ENTRY(w->entry), "");
    clear_mode(w);
}

static gboolean chat_delete(GtkWidget *win, GdkEvent *e, gpointer d)
{
    (void)win; (void)e;
    close_chat(d);
    return TRUE;
}

static gboolean chat_state(GtkWidget *win, GdkEventWindowState *e, gpointer d)      /* back on screen: read now */
{
    (void)win; (void)d;
    if (A && !(e->new_window_state & (GDK_WINDOW_STATE_ICONIFIED | GDK_WINDOW_STATE_WITHDRAWN))) send_read_markers();
    return FALSE;
}

static gboolean chat_focus(GtkWidget *win, GdkEvent *e, gpointer d)
{
    ChatWin *w = d;
    (void)win; (void)e;
    last_chat = w;
    if (!w->thread_root) notify_close(w->room_id);
    update_menus();
    return FALSE;
}

/* a line of text over the input that can be clicked */
static GtkWidget *bar_button(ChatWin *w, GCallback cb)
{
    GtkWidget *b = gtk_button_new(), *l = gtk_label_new("");
    gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
    gtk_container_add(GTK_CONTAINER(b), l);
    gtk_widget_show(l);
    gtk_style_context_add_class(gtk_widget_get_style_context(b), "amx-finger");
    g_signal_connect(b, "clicked", cb, w);
    return b;
}

void open_chat(const char *room_id) { open_chat_ex(room_id, NULL, NULL); }

/* a chat window for a room, or for one of its threads; for a room we are not
 * in, a preview (reading only) */
void open_chat_ex(const char *room_id, const char *thread_root, const char *preview_title)
{
    ChatWin *w = thread_root ? chat_thread(room_id, thread_root) : chat_by_room(room_id);
    Room *r = room_by_id(room_id);
    GtkWidget *box, *bar, *tools, *b;
    GtkGesture *g;
    int k;
    if (!A || (r && r->is_space && !w) || (r && r->invited)) return;        /* a space has no messages to show */
    uniconify();
    if (!thread_root) { notify_close(room_id); select_room(room_id); }
    if (w) { window_back(w->win, 0); gtk_window_deiconify(GTK_WINDOW(w->win)); gtk_window_present(GTK_WINDOW(w->win)); last_chat = w; return; }
    w = g_new0(ChatWin, 1);
    w->room_id = g_strdup(room_id);
    w->thread_root = ORNULL(thread_root);
    w->preview = !r;
    w->unread_open = !thread_root && r ? r->unread : 0;
    w->title = thread_root ? fmt(tr(MSG_THREAD), r ? r->name : room_id)
             : r ? g_strdup(r->name) : fmt(tr(MSG_PREVIEW), preview_title ? preview_title : room_id);
    w->by_eid = g_hash_table_new(g_str_hash, g_str_equal);
    w->seen = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    w->days = g_hash_table_new(NULL, NULL);
    w->pedit = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, free_pedit);
    w->msgs = g_ptr_array_new_with_free_func(free_msg);
    w->media = g_ptr_array_new_with_free_func(free_media);
    w->links = g_ptr_array_new_with_free_func(g_free);
    w->react = g_ptr_array_new_with_free_func(free_react);
    w->polls = g_ptr_array_new_with_free_func(free_poll);
    w->votes = g_ptr_array_new_with_free_func(free_vote);
    w->readers = g_ptr_array_new_with_free_func(free_reader);
    w->stick = 1;

    w->win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(w->win), w->title);
    gtk_window_set_default_size(GTK_WINDOW(w->win), 620, 640);
    gtk_window_set_role(GTK_WINDOW(w->win), "chat");
    gtk_window_set_icon(GTK_WINDOW(w->win), NULL);
    g_signal_connect(w->win, "delete-event", G_CALLBACK(chat_delete), w);
    g_signal_connect(w->win, "focus-in-event", G_CALLBACK(chat_focus), w);
    g_signal_connect(w->win, "window-state-event", G_CALLBACK(chat_state), w);
    window_to_tray(w->win);
    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(w->win), box);
    bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);           /* the menus, the status beside them */
    b = make_menubar(w->win, w, &w->menu);
    g_object_set_data(G_OBJECT(w->win), "menubar", b);
    gtk_box_pack_start(GTK_BOX(bar), b, FALSE, FALSE, 0);
    w->busy = gtk_label_new("");
    gtk_label_set_ellipsize(GTK_LABEL(w->busy), PANGO_ELLIPSIZE_END);
    gtk_label_set_xalign(GTK_LABEL(w->busy), 1);
    gtk_label_set_max_width_chars(GTK_LABEL(w->busy), 1);        /* it takes what the menus leave */
    gtk_box_pack_end(GTK_BOX(bar), w->busy, TRUE, TRUE, 8);
    gtk_box_pack_start(GTK_BOX(box), bar, FALSE, FALSE, 0);

    bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 3);
    g_object_set(bar, "margin", 4, NULL);
    tools = gtk_toolbar_new();                        /* what does not fit goes into a menu at its end */
    gtk_toolbar_set_show_arrow(GTK_TOOLBAR(tools), TRUE);
    hold_for_names(tools);
    gtk_box_pack_start(GTK_BOX(bar), tools, TRUE, TRUE, 0);
    w->older = tool(w, tools, "up", tr(MSG_LOAD_20_OLDER_MESSAGES));
    w->replyb = tool(w, tools, "reply", tr(MSG_REPLY_TO_THE_MARKED_MESSAGE));
    w->editb = tool(w, tools, "edit", tr(MSG_EDIT_YOUR_MARKED_MESSAGE));
    w->delb = tool(w, tools, "trash", tr(MSG_DELETE_YOUR_MARKED_MESSAGE));
    w->reactb = tool(w, tools, "react", tr(MSG_REACT_TO_THE_MARKED_MESSAGE));
    w->attachb = tool(w, tools, "attach", lx(LX_ATTACH_HELP));
    w->inviteb = tool(w, tools, "invite", tr(MSG_INVITE_SOMEONE_TO_THIS_ROOM));
    w->infob = tool(w, tools, "info", tr(MSG_MEMBERS_AND_ROOM_SETTINGS));
    w->leaveb = tool(w, tools, "leave", tr(MSG_LEAVE_THIS_ROOM));
    gtk_box_pack_start(GTK_BOX(box), bar, FALSE, FALSE, 0);

    w->scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(w->scroll), GTK_POLICY_NEVER, GTK_POLICY_ALWAYS);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(w->scroll), GTK_SHADOW_IN);
    w->list = gtk_list_box_new();
    gtk_list_box_set_sort_func(GTK_LIST_BOX(w->list), msg_sort, NULL, NULL);
    gtk_container_add(GTK_CONTAINER(w->scroll), w->list);
    w->adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(w->scroll));
    g_signal_connect(w->adj, "changed", G_CALLBACK(adj_changed), w);
    g_signal_connect(w->adj, "value-changed", G_CALLBACK(adj_value), w);
    g_signal_connect_after(w->list, "size-allocate", G_CALLBACK(list_allocated), w);
    g_signal_connect(w->list, "row-activated", G_CALLBACK(msg_activated), w);
    g = gtk_gesture_long_press_new(w->list);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(g), GTK_PHASE_CAPTURE);
    g_signal_connect(g, "pressed", G_CALLBACK(msg_long_press), w);
    g = gtk_gesture_multi_press_new(w->list);
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(g), GDK_BUTTON_SECONDARY);
    g_signal_connect(g, "pressed", G_CALLBACK(msg_right_press), w);
    gtk_box_pack_start(GTK_BOX(box), w->scroll, TRUE, TRUE, 0);

    w->pinbar = bar_button(w, G_CALLBACK(pin_clicked));
    gtk_widget_set_tooltip_text(w->pinbar, tr(MSG_CLICK_GO_TO_THE_PINNED));
    w->tombbar = bar_button(w, G_CALLBACK(tomb_clicked));
    label_coded(gtk_bin_get_child(GTK_BIN(w->tombbar)), tr(MSG_THIS_ROOM_WAS_REPLACED_BY));
    w->modebar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    w->modetext = gtk_label_new("");
    gtk_label_set_ellipsize(GTK_LABEL(w->modetext), PANGO_ELLIPSIZE_END);
    gtk_label_set_xalign(GTK_LABEL(w->modetext), 0);
    gtk_box_pack_start(GTK_BOX(w->modebar), w->modetext, TRUE, TRUE, 6);
    b = finger_button(tr(MSG_CANCEL));
    g_signal_connect(b, "clicked", G_CALLBACK(mode_cancel), w);
    gtk_box_pack_start(GTK_BOX(w->modebar), b, FALSE, FALSE, 4);
    w->sugg = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    g_object_set(w->sugg, "margin", 4, "margin-bottom", 0, NULL);
    for (k = 0; k < 5; k++) {
        w->sbtn[k] = gtk_button_new_with_label("");
        gtk_style_context_add_class(gtk_widget_get_style_context(w->sbtn[k]), "amx-finger");
        g_object_set_data(G_OBJECT(w->sbtn[k]), "k", GINT_TO_POINTER(k));
        g_signal_connect(w->sbtn[k], "clicked", G_CALLBACK(sugg_clicked), w);
        gtk_box_pack_start(GTK_BOX(w->sugg), w->sbtn[k], FALSE, TRUE, 0);
    }
    gtk_box_pack_start(GTK_BOX(box), w->pinbar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), w->tombbar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), w->modebar, FALSE, FALSE, 2);
    gtk_box_pack_start(GTK_BOX(box), w->sugg, FALSE, FALSE, 0);

    /* the input, at the bottom edge (above a docked on-screen keyboard) */
    bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    g_object_set(bar, "margin", 4, NULL);
    w->entry = gtk_entry_new();
    gtk_entry_set_input_hints(GTK_ENTRY(w->entry), GTK_INPUT_HINT_SPELLCHECK);
    gtk_style_context_add_class(gtk_widget_get_style_context(w->entry), "amx-finger");
    if (!thread_root && draft_of(room_id)) gtk_entry_set_text(GTK_ENTRY(w->entry), draft_of(room_id));
    g_signal_connect(w->entry, "activate", G_CALLBACK(send_clicked), w);
    g_signal_connect(w->entry, "changed", G_CALLBACK(input_changed), w);
    g_signal_connect(w->entry, "key-press-event", G_CALLBACK(input_key), w);
    w->send = finger_button(tr(MSG_SEND));
    g_signal_connect(w->send, "clicked", G_CALLBACK(send_clicked), w);
    gtk_box_pack_start(GTK_BOX(bar), w->entry, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(bar), w->send, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), bar, FALSE, FALSE, 0);
    gtk_drag_dest_unset(w->entry);                              /* files dropped on it go to the window */
    gtk_drag_dest_set(w->win, GTK_DEST_DEFAULT_ALL, NULL, 0, GDK_ACTION_COPY);
    gtk_drag_dest_add_uri_targets(w->win);
    g_signal_connect(w->win, "drag-data-received", G_CALLBACK(files_dropped), w);

    w->next = chats;
    chats = last_chat = w;
    { char *key = w->thread_root ? g_strconcat(w->room_id, "|", w->thread_root, NULL) : g_strdup(w->room_id);
      place_window(w->win, key, !w->thread_root && !w->preview);
      g_free(key); }
    gtk_widget_show_all(box);
    gtk_widget_hide(w->modebar);
    gtk_widget_hide(w->sugg);
    if (thread_root) { gtk_widget_hide(w->inviteb); gtk_widget_hide(w->infob); gtk_widget_hide(w->leaveb); }   /* in the room's window */
    if (w->preview) {
        GtkWidget *off[] = { w->entry, w->send, w->inviteb, w->infob, w->leaveb, w->reactb, w->attachb };
        for (k = 0; k < (int)G_N_ELEMENTS(off); k++) gtk_widget_set_sensitive(off[k], FALSE);
    }
    w->loading = 1;
    gtk_widget_set_sensitive(w->older, FALSE);
    tool_state(w);
    update_pinbar(w);
    if (w->preview) chat_say(w, g_strdup(tr(MSG_PREVIEW_YOU_ARE_NOT_IN)));
    update_status(w);
    gtk_widget_show(w->win);
    focus_input(w);
    update_menus();
    if (thread_root) amx_async_load_thread(A, room_id, thread_root, FIRST_PAGE, 1, TAG_THREAD);
    else amx_async_load_history(A, room_id, FIRST_PAGE, 1, TAG_HIST);
}

/* a preview window whose room we have joined: now a normal chat */
void previews_joined(void)
{
    ChatWin *w;
    int k;
    for (w = chats; w; w = w->next) {
        Room *r = room_by_id(w->room_id);
        GtkWidget *on[] = { w->entry, w->send, w->inviteb, w->infob, w->leaveb, w->reactb, w->attachb };
        if (!w->preview || !r || r->invited) continue;
        w->preview = 0;
        for (k = 0; k < (int)G_N_ELEMENTS(on); k++) gtk_widget_set_sensitive(on[k], TRUE);
        g_free(w->title);
        w->title = g_strdup(r->name);
        gtk_window_set_title(GTK_WINDOW(w->win), w->title);
        chat_say(w, NULL);
        tool_state(w);
    }
}

void close_chat(ChatWin *w)
{
    ChatWin **pp;
    const char *t = gtk_entry_get_text(GTK_ENTRY(w->entry));
    places_now();
    typing_stop(w);
    if (!w->thread_root && !w->edit_eid && !w->preview && (*t || draft_of(w->room_id))) {   /* unsent text: a draft for next time */
        set_draft(w->room_id, t);
        save_prefs();
        redraw_rooms();
    }
    for (pp = &chats; *pp; pp = &(*pp)->next) if (*pp == w) { *pp = w->next; break; }
    if (last_chat == w) last_chat = chats;
    g_signal_handlers_disconnect_by_data(w->adj, w);
    g_signal_handlers_disconnect_by_data(w->list, w);
    g_signal_handlers_disconnect_by_data(w->entry, w);
    g_signal_handlers_disconnect_by_data(w->win, w);
    gtk_widget_destroy(w->win);
    clear_mentions(w);
    { int k; for (k = 0; k < 5; k++) { g_free(w->stext[k]); g_free(w->sid[k]); } }
    free_mem(w);
    g_hash_table_destroy(w->by_eid); g_hash_table_destroy(w->seen); g_hash_table_destroy(w->days); g_hash_table_destroy(w->pedit);
    g_ptr_array_unref(w->msgs); g_ptr_array_unref(w->media); g_ptr_array_unref(w->links); g_ptr_array_unref(w->react);
    g_ptr_array_unref(w->polls); g_ptr_array_unref(w->votes); g_ptr_array_unref(w->readers);
    g_free(w->room_id); g_free(w->thread_root); g_free(w->title); g_free(w->menu); g_free(w->err); g_free(w->coded_status);
    g_free(w->coded_pin); g_free(w->pin_shown); g_free(w->typing); g_free(w->reply_eid); g_free(w->edit_eid); g_free(w->quote);
    g_free(w->export_path); g_free(w->last_event); g_free(w->marked_read);
    g_free(w);
    update_menus();
}
