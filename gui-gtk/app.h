/* app.h - shared by the modules of the GTK client:
 *   amatrix-gtk.c  state, texts, settings, login, room list, menus, network
 *   chat.c         chat and thread windows
 *   dialogs.c      all other windows
 *   desktop.c      notifications, opening links and files, clipboard, icons
 *   testctl.c      test control (only with AMATRIX_TEST)
 *
 * The structure follows gui/amatrix.c (the MUI client); functions that do the
 * same have the same name there.  Texts are UTF-8 everywhere.  "Coded" texts
 * carry the catalogs' MUI codes: ESC b/i/u/n (bold, italic, underline,
 * normal), ESC c (centred); they become Pango markup only for display.
 */
#ifndef AMX_GTK_APP_H
#define AMX_GTK_APP_H

#define _GNU_SOURCE
#include <gtk/gtk.h>
#include <stdlib.h>
#include <string.h>

#include "amatrix_async.h"
#include "amatrix_strings.h"

#define FIRST_PAGE 30             /* messages loaded when a chat window opens */
#define OLDER_PAGE 20             /* per press of "load 20 older messages" */
#define AV 40                     /* avatar size in the room list */
#define THUMB_W 360               /* picture previews fit into this */
#define THUMB_H 270
#define FINGER 44                 /* smallest height of a button */

enum { TAG_LOGIN = 1, TAG_NEWCHAT, TAG_NEWROOM, TAG_JOIN, TAG_SEND, TAG_HIST, TAG_AVATAR, TAG_READ, TAG_SEARCH,
       TAG_ACCEPT, TAG_LEAVE, TAG_LOGOUT, TAG_INVITE, TAG_RECOVERY, TAG_UNLOCK, TAG_STOREPASS, TAG_REACT, TAG_THUMB,
       TAG_SAVE, TAG_THREAD, TAG_FILE, TAG_MEMBERS, TAG_RSETTINGS, TAG_ROOMSET, TAG_MODERATE, TAG_PROFILE, TAG_PROFAV,
       TAG_SETPROF, TAG_PREVIEW, TAG_DEVICES, TAG_MYDEV, TAG_NAMED, TAG_DEVCHANGE, TAG_TAG, TAG_FIND, TAG_POLL, TAG_POLLVOTE, TAG_WHOIS,
       TAG_CMD, TAG_MEMB2, TAG_PIN, TAG_FETCH, TAG_FWD, TAG_EDITS, TAG_IGNLIST, TAG_KEYWORDS, TAG_PASSWORD, TAG_DEACT,
       TAG_SUMMARY, TAG_SPACEROOMS, TAG_SPACEADD, TAG_REPORT, TAG_PERSON };

/* what a menu item does (the ID_ numbers of the MUI client's menu) */
enum { ID_NONE, ID_ABOUT, ID_ICONIFY, ID_LOGOUT, ID_QUIT, ID_NEWCHAT, ID_NEWROOM, ID_JOINWIN, ID_SPACEWIN, ID_INFO,
       ID_MUTE, ID_FAV, ID_LOWPRIO, ID_FIND, ID_POLLNEW, ID_EXPORT, ID_LEAVE, ID_QUOTE, ID_FWD, ID_COPY, ID_COPYLINK,
       ID_PIN, ID_EDITHIST, ID_REPORT, ID_P_DM, ID_P_INFO, ID_P_MENTION, ID_P_COPYID, ID_P_IGNORE, ID_P_UNIGNORE,
       ID_P_KICK, ID_P_BAN, ID_PROFILE, ID_SESS, ID_ACCOUNT, ID_RECOVERY, ID_STOREPASS, ID_SETTINGS, ID_LOOK,
       ID_REPLY, ID_EDIT, ID_DELETE, ID_REACT, N_ID };

/* texts the Amiga catalogs do not have (they are about Linux, or fixed
 * strings there), in the languages of the catalogs */
enum { LX_SAVED, LX_DONE, LX_FORWARDED, LX_REPORTED, LX_INVITED, LX_BANNED, LX_KNOCKS, LX_NOTIFY_OK, LX_NOTIFY_NONE,
       LX_LINK_FAILED, LX_FILE_FAILED, LX_LOOK_HINT, LX_LOOK_MENU, LX_STORE_HINT, LX_ABOUT, LX_ATTACH_HELP, LX_OPEN, LX_MENU,
       LX_B_NEWCHAT, LX_B_NEWROOM, LX_B_OLDER, LX_B_REPLY, LX_B_EDIT, LX_B_DELETE, LX_B_REACT, LX_B_ATTACH, LX_B_INVITE,
       LX_B_INFO, LX_B_LEAVE,
       LX_LOGGED_OUT, N_LX };

typedef struct {
    char *id, *name, *dm_user, *inviter, *inviter_id, *avatar_url, *topic, *last_sender, *last_body;
    char *parents, *pinned, *replacement;          /* IDs, one per line */
    int invited, unread, highlights, direct, encrypted, members, last_own, favourite, low, is_space, notify;
    double last_ts, read_ts;                       /* read_ts: own messages up to here were read by someone */
} Room;

typedef struct { char *id, *target, *key, *sender; int own; } React;

/* an attachment of a message */
typedef struct {
    char *eid, *media, *name, *type;
    int idx;                      /* item of the event's attachment list */
    int state;                    /* 0 none, 1 loading, 2 shown, 3 no preview */
    GdkPixbuf *pix;
    char *path, *saving;          /* saved for opening; being saved to */
    int open_after;
} Media;

/* one row of a chat window; the rows are sorted by (ts, kind, seq) */
enum { ROW_SEP, ROW_NEW, ROW_MSG };
typedef struct Msg {
    int kind;
    double ts;
    long seq;
    char *eid, *sender, *name, *body, *msgtype, *formatted, *reply_to, *thread_root, *media, *reason, *member;
    int undec;                    /* a placeholder for a message we cannot decrypt (yet) */
    int own, mention, edited, redacted, read, thread_count, cached, compact, is_poll;
    double edit_ts;
    char *coded;                  /* its text as shown, with codes */
    char *readers;                /* "Alice, Bob": who has read up to here, or NULL */
    int dirty;
    GtkWidget *row, *box, *label;
} Msg;

typedef struct { char *eid, *creator; int n, max, disclosed, ended, asked; double end_ts; char *ids[20], *texts[20]; } Poll;
typedef struct { char *eid, *poll, *sender, *answers; double ts; } Vote;
typedef struct { char *user, *eid; double ts; } Reader;
typedef struct { char *body, *formatted, *msgtype; double ts; } PendingEdit;

typedef struct ChatWin {
    struct ChatWin *next;
    char *room_id, *thread_root, *title;
    GtkWidget *win, *list, *scroll, *entry, *send, *busy, **menu;
    GtkWidget *older, *replyb, *editb, *delb, *reactb, *attachb, *inviteb, *infob, *leaveb;
    GtkWidget *pinbar, *tombbar, *modebar, *modetext, *sugg, *sbtn[5];
    GtkAdjustment *adj;
    GHashTable *by_eid;           /* event ID -> Msg (messages and placeholders) */
    GHashTable *seen;             /* event IDs handled */
    GHashTable *days;             /* day number -> 1: has its separator */
    GHashTable *pedit;            /* event ID -> PendingEdit (an edit that came first) */
    GPtrArray *msgs;              /* every row (Msg), in the order they came */
    GPtrArray *media, *links, *react, *polls, *votes, *readers;
    Msg *marked;                  /* the marked message */
    long seq;
    int preview;                  /* a room we have not joined: reading only */
    int n_undec, n_cached;
    int loading, loading_older, at_start, sending, inviting, uploading;
    int older_msgs, older_tries, receipts_asked;
    int stick, adjusting;         /* the view follows the newest line */
    Msg *anchor;                  /* else: this row stays where it is on screen */
    int anchor_off;
    double seen_upper, seen_page;
    int unread_open, unread_done;
    char *err;                    /* message in the status text, until the next action */
    char *coded_status, *coded_pin, *pin_shown;
    char *typing;                 /* who is typing */
    int typing_on;
    gint64 typing_sent;
    char *reply_eid, *edit_eid, *quote;
    char *stext[5], *sid[5];      /* suggestions: what they insert, the user ID (a mention) */
    int n_sugg;
    AmxMember *mem;               /* the members, for @names */
    int n_mem, mem_asked;
    char *ment_name[16], *ment_id[16];
    int n_ment;
    char *export_path;
    double jump_ts;
    int jump_pages;
    char *last_event, *marked_read;
    double last_ts;
    int mark_pending;
    int readers_dirty, order_dirty, any_dirty;
} ChatWin;

/* ---- amatrix-gtk.c */
extern AmxAsync *A;
extern GtkWidget *win_main, *lst_rooms, *str_filter, *cyc_space;
extern Room *rooms;
extern int n_rooms;
extern ChatWin *chats, *last_chat;
extern char *my_user, *cfg_server, *cfg_user, *pending_open, *status_text;
extern int verified, store_protected, store_removing;
extern int opt_notify, opt_notify_all, opt_previews, opt_iconified, opt_typing, opt_receipts, opt_linkprev,
           opt_linkprev_enc, opt_hcache, opt_avatars, opt_readers, opt_joins, opt_24h, opt_compact;
extern char **space_ids;
extern int n_spaces;
extern const char amx_gtk_version[];

const char *tr(int id);
const char *lx(int id);
char *plain(const char *s, int keep_ul);           /* coded -> plain text; g_free */
char *fmt(const char *f, ...);                     /* printf, valid UTF-8; g_free */
char *clean(const char *s);                        /* a sender's text without ESC; g_free */
char *coded_markup(const char *coded, ChatWin *w); /* coded -> Pango markup; w: links clickable */
char *coded_esc(const char *s);                    /* ESC shown as ^ */
void label_coded(GtkWidget *label, const char *coded);
char *full_user_id(const char *in);
void set_status(char *text);                       /* takes text (g_free) */
void set_online(void);
Room *room_by_id(const char *id);
Room *room_by_name(const char *name);
Room *selected_room(void);
void select_room(const char *id);
int is_muted(const char *room);
void set_muted(const char *room, int on);
const char *draft_of(const char *room);
void set_draft(const char *room, const char *text);
void save_prefs(void);
void redraw_rooms(void);
void refilter_rooms(void);
char *second_line(const Room *r);
struct tm;
void clock_text(const struct tm *t, char *buf, size_t n);
void time_text(double ms, char *buf, size_t n);
void accept_invite(const char *room_id, int yes);
void leave_room(const char *room_id, int ask, GtkWidget *parent);
void toggle_tag(const char *room_id, const char *tag);
void do_login(const char *server, const char *user, const char *password);
void login_now(const char *user, const char *password);
void new_chat(const char *who);
void new_room(const char *name, int enc, int pub, int space);
void do_action(int id, ChatWin *w, GtkWidget *parent);
int action_enabled(int id, const Room *r, ChatWin *w);
int menu_item_enabled(const char *title);
GtkWidget *make_menubar(GtkWidget *win, ChatWin *w, GtkWidget ***items);
void popup_menu(GtkWidget *menu, GtkGesture *g);
GtkWidget *make_popup(const int *ids, ChatWin *w, GtkWidget *parent);
void update_menus(void);
extern char *pending_password;
extern int first_sync_done;
extern char *dir_config;

/* ---- chat.c */
ChatWin *chat_by_room(const char *id);
ChatWin *chat_thread(const char *room, const char *root);
ChatWin *current_chat(void);
int chat_alive(ChatWin *w);
void open_chat(const char *room_id);
void open_chat_ex(const char *room_id, const char *thread_root, const char *preview_title);
void close_chat(ChatWin *w);
void previews_joined(void);
void update_status(ChatWin *w);
void update_pinbar(ChatWin *w);
void chat_say(ChatWin *w, char *msg);              /* takes msg (g_free) */
void chat_event(const AmxEvent *e);
void typing_event(const AmxEvent *e);
void receipt_event(const AmxEvent *e);
void remember_pin_text(const char *eid, const char *body);
void history_done(const AmxMsg *m);
void thread_done(const AmxMsg *m);
void send_done(const AmxMsg *m, int file);
void invite_done(const AmxMsg *m);
void media_thumb(const AmxMsg *m);
void media_saved(const AmxMsg *m);
void got_preview(const AmxMsg *m);
void got_members2(const AmxMsg *m);
void send_read_markers(void);
void flush_chats(void);                            /* renders what changed */
void rerender_windows(void);
void chat_send(ChatWin *w);
void send_file(ChatWin *w, const char *path);
void note_invite(const char *room_id);
Msg *find_msg(ChatWin *w, const char *eid);
char *quote_line(ChatWin *w, const char *eid);
void clear_mode(ChatWin *w);
void start_reply(ChatWin *w, Msg *m);
void start_edit(ChatWin *w, Msg *m);
void start_quote(ChatWin *w, Msg *m);
void delete_msg(ChatWin *w, Msg *m, int ask);
void mark_msg(ChatWin *w, Msg *m);
void copy_msg(ChatWin *w, Msg *m);
void copy_link(ChatWin *w, Msg *m);
void mention_person(ChatWin *w, const char *name, const char *id);
void react_toggle(ChatWin *w, const char *target, const char *key);
void open_picker(ChatWin *w);
void edit_newest_own(ChatWin *w);
void complete(ChatWin *w, int k);
void poll_click(ChatWin *w, Poll *p, int ai, int ask);
void open_media(ChatWin *w, int mi);
void save_media(ChatWin *w, int mi, const char *to);
void export_chat(ChatWin *w, const char *path, int all);
void go_replacement(ChatWin *w);
void load_older(ChatWin *w);
int chat_at_bottom(ChatWin *w);
int add_link(ChatWin *w, const char *url, gsize n);
GList *chat_rows(ChatWin *w);                      /* Msg in list order; g_list_free */
char *poll_rows_text(ChatWin *w, Poll *p);         /* for the test control; g_free */
char *reactions_text(ChatWin *w, const char *target, int names);
char *link_preview_text(ChatWin *w, Msg *m);

/* ---- dialogs.c */
void build_dialogs(void);
int request(GtkWidget *parent, const char *title, const char *buttons, const char *coded);
void notice(GtkWidget *parent, const char *title, const char *coded);
int small_screen(void);
char *pick_file(GtkWidget *parent, const char *title, const char *save_name);
GSList *pick_files(GtkWidget *parent, const char *title);
GtkWidget *finger_button(const char *coded_label);
GtkWidget *active_window(void);
void show_window(GtkWidget *win);
int dialog_action(int id, ChatWin *w);             /* 1 if it was a window to open */
int dialog_result(const AmxMsg *m);                /* 1 if it was for a dialog */
void show_login(const char *msg);
void show_unlock(void);
void show_invite(const char *room_id);
void open_info(const char *room_id);
void open_profile(void);
void open_sessions(void);
void open_forward(ChatWin *w, Msg *m);
void open_edit_history(ChatWin *w, Msg *m);
void open_space_window(const char *space);
void open_preview(const char *room_id, const char *name);
void open_settings(void);
void lookup_event(const AmxEvent *e);
void hide_dialogs(void);
void logged_out(void);

/* ---- desktop.c */
void desktop_init(void);
void notify_event(const AmxEvent *e);
void notify_close(const char *room);
void iconify(void);
void uniconify(void);
void tray_show(void);
void window_to_tray(GtkWidget *w);
void window_back(GtkWidget *w, int minimized);
void window_forget(GtkWidget *w);
void tray_unread(int n);
void tray_state(GString *o);
int notify_here(void);
int open_link(const char *url, GtkWidget *parent, int quiet);
int open_path(const char *path, GtkWidget *parent);
void clip_write(const char *text);
#include "icons.h"
GtkWidget *icon_button(const char *art, const char *tip);
void emoji_font(void);
#define EMOJI_FACE "Noto Color Emoji, emoji"           /* for pango markup */
void emoji_check(GString *o);                         /* for the test */
void hold_for_names(GtkWidget *box);
const char *name_shown(void);
GdkPixbuf *app_icon(int size, int unread);
void set_app_icon(GtkWidget *win, int unread);
void place_window(GtkWidget *win, const char *key, int keep);
void places_now(void);
void places_forget(void);
GdkPixbuf *argb_pixbuf(const unsigned long *px, int w, int h);
GdkPixbuf *placeholder(const char *id, const char *name, int size);
int look_program(char **path);                     /* the desktop's appearance settings */
char *open_dir(void);                              /* for attachments opened; g_free */
void desktop_cleanup(void);

/* ---- testctl.c */
void test_init(void);
extern int test_answer;                            /* >= 0: answers requests by itself */
GtkWidget *reg(const char *name, GtkWidget *w);    /* names a widget for the test control */

#endif
