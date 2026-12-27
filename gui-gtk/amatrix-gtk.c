/* amatrix-gtk.c - Amatrix for Linux with GTK 3: start, state, texts,
 * settings, login, room list, menus and the network messages.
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
 * (settings and store, same formats as on the Amiga).
 */
#include "app.h"
#include <glib-unix.h>
#include <fcntl.h>
#include <locale.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <sys/file.h>
#include <time.h>
#include <unistd.h>

const char amx_gtk_version[] = AMX_GTK_VERSION;

AmxAsync *A;
GtkWidget *win_main, *lst_rooms, *str_filter, *cyc_space;
Room *rooms;
int n_rooms;
ChatWin *chats, *last_chat;
char *my_user, *cfg_server, *cfg_user, *pending_open, *status_text, *pending_password;
int verified, store_protected, store_removing, first_sync_done;
char **space_ids;
int n_spaces;

static guint net_watch;
static GtkWidget *txt_status, *grp_space, **main_menu, *main_popup;
static GHashTable *room_rows;     /* room ID -> GtkListBoxRow */
static GHashTable *avatars;       /* mxc URL -> GdkPixbuf (NULL: asked for) */
static char *dir_config, *dir_data;

/* settings (the same names as on the Amiga) */
int opt_notify = 1, opt_notify_all = 1, opt_previews = 1, opt_iconified, opt_typing = 1, opt_receipts = 1,
    opt_linkprev = 1, opt_linkprev_enc, opt_hcache = 1, opt_avatars = 1, opt_readers = 1, opt_joins = 1, opt_24h = 1,
    opt_compact;
static GPtrArray *muted;          /* rooms muted by an old version's local list */
typedef struct { char *room, *text; } Draft;
static GPtrArray *drafts;         /* typed but not sent, per room */

/* ------------------------------------------------------------------ texts */

extern const int amx_n_strings;
extern const char *const *amx_strings_en;
const char *const *amx_strings_for(const char *code);
static const char *const *lang_strings;
static int lang_no;               /* column of lx_text */

/*   en, de, es, fr, it, nl, sv */
static const char *const lx_text[N_LX][7] = {
    [LX_SAVED] = { "Saved.", "Gespeichert.", "Guardado.", "Enregistré.", "Salvato.", "Opgeslagen.", "Sparat." },
    [LX_DONE] = { "Done.", "Erledigt.", "Hecho.", "Terminé.", "Fatto.", "Klaar.", "Klart." },
    [LX_FORWARDED] = { "Forwarded.", "Weitergeleitet.", "Reenviado.", "Transféré.", "Inoltrato.", "Doorgestuurd.",
                       "Vidarebefordrat." },
    [LX_REPORTED] = { "Reported.", "Gemeldet.", "Denunciado.", "Signalé.", "Segnalato.", "Gemeld.", "Rapporterat." },
    [LX_INVITED] = { " (invited)", " (eingeladen)", " (invitado)", " (invité)", " (invitato)", " (uitgenodigd)",
                     " (inbjuden)" },
    [LX_BANNED] = { " (banned)", " (gesperrt)", " (vetado)", " (banni)", " (bandito)", " (verbannen)", " (bannlyst)" },
    [LX_KNOCKS] = { " (knocking)", " (klopft an)", " (llama)", " (frappe)", " (bussa)", " (klopt aan)", " (knackar)" },
    [LX_NOTIFY_OK] = { "Notifications appear through the desktop.", "Benachrichtigungen erscheinen über den Desktop.",
                       "Las notificaciones aparecen en el escritorio.", "Les notifications passent par le bureau.",
                       "Le notifiche appaiono tramite il desktop.", "Meldingen verschijnen via het bureaublad.",
                       "Aviseringar visas via skrivbordet." },
    [LX_NOTIFY_NONE] = { "\33bNo notification service is running\33n - without one\nAmatrix shows no notifications.",
                         "\33bEs läuft kein Benachrichtigungsdienst\33n - ohne ihn\nzeigt Amatrix keine Benachrichtigungen.",
                         "\33bNo hay servicio de notificaciones\33n: sin él\nAmatrix no muestra notificaciones.",
                         "\33bAucun service de notification\33n : sans lui,\nAmatrix n'affiche pas de notifications.",
                         "\33bNessun servizio di notifica attivo\33n: senza,\nAmatrix non mostra notifiche.",
                         "\33bEr draait geen meldingsdienst\33n - zonder\ntoont Amatrix geen meldingen.",
                         "\33bIngen aviseringstjänst körs\33n - utan den\nvisar Amatrix inga aviseringar." },
    [LX_LINK_FAILED] = { "The link could not be opened\n(is a web browser set up?):\n\n%s",
                         "Der Link konnte nicht geöffnet werden\n(ist ein Browser eingerichtet?):\n\n%s",
                         "No se pudo abrir el enlace\n(¿hay un navegador configurado?):\n\n%s",
                         "Impossible d'ouvrir le lien\n(un navigateur est-il configuré ?) :\n\n%s",
                         "Impossibile aprire il link\n(è configurato un browser?):\n\n%s",
                         "De link kon niet worden geopend\n(is er een browser ingesteld?):\n\n%s",
                         "Länken kunde inte öppnas\n(finns det en webbläsare?):\n\n%s" },
    [LX_FILE_FAILED] = { "No program is set up for this file:\n\n%s", "Für diese Datei ist kein Programm eingerichtet:\n\n%s",
                         "No hay ningún programa para este archivo:\n\n%s", "Aucun programme pour ce fichier :\n\n%s",
                         "Nessun programma per questo file:\n\n%s", "Geen programma voor dit bestand:\n\n%s",
                         "Inget program finns för filen:\n\n%s" },
    [LX_LOOK_HINT] = { "\33iFont and colours come from the desktop theme.", "\33iSchrift und Farben kommen vom Thema des Desktops.",
                       "\33iLa letra y los colores vienen del tema del escritorio.",
                       "\33iPolice et couleurs viennent du thème du bureau.",
                       "\33iCarattere e colori vengono dal tema del desktop.",
                       "\33iLettertype en kleuren komen van het bureaubladthema.",
                       "\33iTypsnitt och färger kommer från skrivbordstemat." },
    [LX_LOOK_MENU] = { "Desktop appearance ...", "Aussehen des Desktops ...", "Aspecto del escritorio ...",
                       "Apparence du bureau ...", "Aspetto del desktop ...", "Uiterlijk van het bureaublad ...",
                       "Skrivbordets utseende ..." },
    [LX_STORE_HINT] = { "Protects login, keys and sessions on this computer.\nWithout the password they are useless -\nit cannot be recovered.",
                        "Schützt Anmeldung, Schlüssel und Sitzungen auf diesem\nRechner. Ohne das Passwort sind sie nicht zu gebrauchen -\nes lässt sich nicht wiederherstellen.",
                        "Protege el inicio de sesión, las claves y las sesiones\nen este equipo. Sin la contraseña no sirven:\nno se puede recuperar.",
                        "Protège la connexion, les clés et les sessions\nsur cet ordinateur. Sans le mot de passe, elles sont\ninutilisables ; il ne peut pas être récupéré.",
                        "Protegge accesso, chiavi e sessioni su questo\ncomputer. Senza la password sono inutili:\nnon può essere recuperata.",
                        "Beschermt aanmelding, sleutels en sessies op deze\ncomputer. Zonder het wachtwoord zijn ze waardeloos -\nhet kan niet worden hersteld.",
                        "Skyddar inloggning, nycklar och sessioner på den här\ndatorn. Utan lösenordet är de oanvändbara -\ndet kan inte återställas." },
    [LX_ABOUT] = { "\33bAmatrix %s\33n\n\nMatrix with end-to-end encryption,\nfrom the Amiga, now for Linux too.\n\nOliver Urbann\n\n%s",
                   "\33bAmatrix %s\33n\n\nMatrix mit Ende-zu-Ende-Verschlüsselung,\nvom Amiga, jetzt auch für Linux.\n\nOliver Urbann\n\n%s",
                   "\33bAmatrix %s\33n\n\nMatrix con cifrado de extremo a extremo,\ndel Amiga, ahora también para Linux.\n\nOliver Urbann\n\n%s",
                   "\33bAmatrix %s\33n\n\nMatrix avec chiffrement de bout en bout,\nvenu de l'Amiga, maintenant aussi pour Linux.\n\nOliver Urbann\n\n%s",
                   "\33bAmatrix %s\33n\n\nMatrix con crittografia end-to-end,\ndall'Amiga, ora anche per Linux.\n\nOliver Urbann\n\n%s",
                   "\33bAmatrix %s\33n\n\nMatrix met end-to-end-versleuteling,\nvan de Amiga, nu ook voor Linux.\n\nOliver Urbann\n\n%s",
                   "\33bAmatrix %s\33n\n\nMatrix med totalsträckskryptering,\nfrån Amiga, nu även för Linux.\n\nOliver Urbann\n\n%s" },
    [LX_ATTACH_HELP] = { "Send a picture or file\n(or drop files on the window)", "Bild oder Datei senden\n(oder Dateien auf das Fenster ziehen)",
                         "Enviar una imagen o un archivo\n(o soltar archivos en la ventana)",
                         "Envoyer une image ou un fichier\n(ou déposer des fichiers dans la fenêtre)",
                         "Invia un'immagine o un file\n(o trascina i file sulla finestra)",
                         "Afbeelding of bestand versturen\n(of sleep bestanden naar het venster)",
                         "Skicka en bild eller fil\n(eller släpp filer på fönstret)" },
    [LX_MENU] = { "Menu", "Menü", "Menú", "Menu", "Menu", "Menu", "Meny" },
    /* the names of the buttons with a picture (shown while a finger rests on one) */
    [LX_B_NEWCHAT] = { "New chat", "Neuer Chat", "Nuevo chat", "Nouvelle discussion", "Nuova chat", "Nieuwe chat", "Ny chatt" },
    [LX_B_NEWROOM] = { "New room", "Neuer Raum", "Nueva sala", "Nouveau salon", "Nuova stanza", "Nieuwe kamer", "Nytt rum" },
    [LX_B_OLDER] = { "Older", "Ältere", "Anteriores", "Plus anciens", "Precedenti", "Ouder", "Äldre" },
    [LX_B_REPLY] = { "Reply", "Antworten", "Responder", "Répondre", "Rispondi", "Beantwoorden", "Svara" },
    [LX_B_EDIT] = { "Edit", "Bearbeiten", "Editar", "Modifier", "Modifica", "Bewerken", "Redigera" },
    [LX_B_DELETE] = { "Delete", "Löschen", "Eliminar", "Supprimer", "Elimina", "Verwijderen", "Ta bort" },
    [LX_B_REACT] = { "Reaction", "Reaktion", "Reacción", "Réaction", "Reazione", "Reactie", "Reaktion" },
    [LX_B_ATTACH] = { "Attachment", "Anhang", "Adjunto", "Pièce jointe", "Allegato", "Bijlage", "Bilaga" },
    [LX_B_INVITE] = { "Invite", "Einladen", "Invitar", "Inviter", "Invita", "Uitnodigen", "Bjud in" },
    [LX_B_INFO] = { "Info", "Info", "Información", "Infos", "Info", "Info", "Info" },
    [LX_B_LEAVE] = { "Leave", "Verlassen", "Salir", "Quitter", "Esci", "Verlaten", "Lämna" },
    [LX_OPEN] = { "Open", "Öffnen", "Abrir", "Ouvrir", "Apri", "Openen", "Öppna" },
    [LX_LOGGED_OUT] = { "Logged out.", "Abgemeldet.", "Sesión cerrada.", "Déconnecté.", "Disconnesso.", "Afgemeld.",
                        "Utloggad." },
};

const char *tr(int id)
{
    const char *s = lang_strings && id < amx_n_strings ? lang_strings[id] : NULL;
    return s ? s : amx_strings_en[id];
}

const char *lx(int id) { return lx_text[id][lang_no]; }

static void init_language(void)
{
    static const char *const codes[] = { "en", "de", "es", "fr", "it", "nl", "sv" };
    const char *l = getenv("LC_ALL");
    int i;
    if (!l || !*l) l = getenv("LC_MESSAGES");
    if (!l || !*l) l = getenv("LANG");
    if (!l || strlen(l) < 2) return;
    lang_strings = amx_strings_for(l);
    for (i = 0; i < 7; i++) if (!strncmp(l, codes[i], 2)) lang_no = i;
}

/* past a code ("ESC b", "ESC P[...]", ...); s points at the ESC */
static const char *skip_code(const char *s)
{
    if (!*++s) return s;
    if (strchr("oPA", *s) && s[1] == '[') {
        while (*s && *s != ']') s++;
        return *s ? s + 1 : s;
    }
    return s + 1;
}

/* a coded text as plain text; keep_ul: keep '_' (the key of a button, GTK's
 * convention too), else drop it.  The '*' of a default button goes. */
char *plain(const char *s, int keep_ul)
{
    GString *o = g_string_new(NULL);
    if (*s == '*') s++;
    while (*s) {
        if (*s == '\33') { s = skip_code(s); continue; }
        if (*s != '_' || keep_ul) g_string_append_c(o, *s);
        s++;
    }
    return g_string_free(o, FALSE);
}

/* the catalogs cut with "%.120s", which can split a character: drop the rest of it */
char *fmt(const char *f, ...)
{
    va_list ap;
    char *s;
    const char *p, *bad;
    GString *o;
    va_start(ap, f);
    s = g_strdup_vprintf(f, ap);
    va_end(ap);
    if (g_utf8_validate(s, -1, NULL)) return s;
    o = g_string_new(NULL);
    for (p = s; !g_utf8_validate(p, -1, &bad); p = bad + 1) g_string_append_len(o, p, bad - p);
    g_string_append(o, p);
    g_free(s);
    return g_string_free(o, FALSE);
}

/* a text from the network must not carry codes: every ESC is dropped, and
 * whatever is not UTF-8 (Pango would refuse the whole line) */
char *clean(const char *s)
{
    char *t = g_utf8_make_valid(s ? s : "", -1), *d = t, *p;
    for (p = t; *p; p++) if (*p != '\33') *d++ = *p;
    *d = 0;
    return t;
}

char *coded_esc(const char *s)
{
    char *t = g_strdup(s ? s : ""), *p;
    for (p = t; *p; p++) if (*p == '\33') *p = '^';
    return t;
}

/* escaped text; with w, web addresses become links (remembered in w->links) */
static void append_linked(GString *o, const char *t, gsize n, ChatWin *w)
{
    const char *end = t + n, *p, *seg = t;
    char *e;
    for (p = t; w && p < end; ) {
        int www = 0;
        const char *q;
        if (!(end - p > 7 && !strncmp(p, "http://", 7)) && !(end - p > 8 && !strncmp(p, "https://", 8))
            && !(www = end - p > 4 && !strncmp(p, "www.", 4) && (p == t || strchr(" (\n", p[-1])))) { p++; continue; }
        for (q = p; q < end && (unsigned char)*q > 32 && *q != '<' && *q != '>' && *q != '"'; q++) ;
        while (q > p && strchr(".,;:!?)'", q[-1])) q--;          /* end of the sentence */
        if (q - p <= 8) { p++; continue; }
        e = g_markup_escape_text(seg, p - seg);
        g_string_append(o, e);
        g_free(e);
        {
            char *shown = g_strndup(p, q - p), *url = www ? g_strconcat("http://", shown, NULL) : g_strdup(shown);
            char *a = g_markup_printf_escaped("<a href=\"%s\">%s</a>", url, shown);
            add_link(w, url, strlen(url));
            g_string_append(o, a);
            g_free(a); g_free(url); g_free(shown);
        }
        p = seg = q;
    }
    e = g_markup_escape_text(seg, end - seg);
    g_string_append(o, e);
    g_free(e);
}

char *coded_markup(const char *s, ChatWin *w)
{
    GString *o = g_string_new(NULL);
    int b = 0, i = 0, u = 0;
    const char *run = s;
    for (;;) {
        if (*s && *s != '\33') { s++; continue; }
        if (s > run) {
            if (b) g_string_append(o, "<b>");
            if (i) g_string_append(o, "<i>");
            if (u) g_string_append(o, "<u>");
            append_linked(o, run, s - run, w);
            if (u) g_string_append(o, "</u>");
            if (i) g_string_append(o, "</i>");
            if (b) g_string_append(o, "</b>");
        }
        if (!*s) break;
        if (s[1] == 'b') b = 1;
        else if (s[1] == 'i') i = 1;
        else if (s[1] == 'u') u = 1;
        else if (s[1] == 'n') b = i = u = 0;
        run = s = skip_code(s);
    }
    return g_string_free(o, FALSE);
}

void label_coded(GtkWidget *label, const char *coded)
{
    char *m = coded_markup(coded ? coded : "", NULL);
    gtk_label_set_markup(GTK_LABEL(label), m);
    g_free(m);
}

/* ---------------------------------------------------------------- helpers */

Room *room_by_id(const char *id)
{
    int i;
    for (i = 0; id && i < n_rooms; i++) if (!strcmp(rooms[i].id, id)) return &rooms[i];
    return NULL;
}

Room *room_by_name(const char *name)
{
    int i;
    Room *r = room_by_id(name);
    char *n;
    if (r || !name) return r;
    n = g_utf8_casefold(name, -1);
    for (i = 0; !r && i < n_rooms; i++) {
        char *c = g_utf8_casefold(rooms[i].name, -1);
        if (!strcmp(c, n)) r = &rooms[i];
        g_free(c);
    }
    g_free(n);
    return r;
}

/* "@name:server", completing a bare name with our server */
char *full_user_id(const char *in)
{
    const char *srv = my_user ? strchr(my_user, ':') : NULL;
    char *t, *o;
    while (*in == ' ') in++;
    t = g_strndup(in, strcspn(in, " ,;"));
    if (!*t) return t;
    o = g_strconcat(*t == '@' ? "" : "@", t, strchr(t, ':') || !srv ? "" : srv, NULL);
    g_free(t);
    return o;
}

void set_status(char *text)
{
    g_free(status_text);
    status_text = text;
    if (!txt_status) return;
    label_coded(txt_status, text);
    gtk_widget_set_tooltip_text(txt_status, text);
}

/* "Online - user (verified)": the one place for it, so no path forgets the suffix */
void set_online(void)
{
    set_status(fmt(tr(verified ? MSG_ONLINE_VERIFIED : MSG_ONLINE), my_user ? my_user : ""));
}

/* ------------------------------------------------- settings, drafts, muted */

const char *draft_of(const char *room)
{
    guint i;
    for (i = 0; room && i < drafts->len; i++) {
        Draft *d = drafts->pdata[i];
        if (!strcmp(d->room, room)) return d->text;
    }
    return NULL;
}

static void free_draft(gpointer p)
{
    Draft *d = p;
    g_free(d->room); g_free(d->text); g_free(d);
}

void set_draft(const char *room, const char *text)
{
    guint i;
    Draft *d;
    for (i = 0; i < drafts->len; i++)
        if (!strcmp(((Draft *)drafts->pdata[i])->room, room)) { g_ptr_array_remove_index(drafts, i); break; }
    if (!text || !*text || strchr(text, '\n')) return;
    if (drafts->len >= 40) g_ptr_array_remove_index(drafts, 0);
    d = g_new0(Draft, 1);
    d->room = g_strdup(room);
    d->text = g_strdup(text);
    g_ptr_array_add(drafts, d);
}

/* muted: off on the server (all devices), or in the local list */
int is_muted(const char *room)
{
    const Room *r = room_by_id(room);
    guint i;
    if (r && r->notify == AMX_NOTIFY_OFF) return 1;
    for (i = 0; room && i < muted->len; i++) if (!strcmp(muted->pdata[i], room)) return 1;
    return 0;
}

void set_muted(const char *room, int on)
{
    guint i;
    for (i = 0; i < muted->len; i++)
        if (!strcmp(muted->pdata[i], room)) {
            if (!on) g_ptr_array_remove_index(muted, i);
            return;
        }
    if (on) g_ptr_array_add(muted, g_strdup(room));
}

static const struct { const char *key; int *val; } prefs[] = {
    { "notify", &opt_notify }, { "notify_all", &opt_notify_all }, { "previews", &opt_previews },
    { "iconified", &opt_iconified }, { "typing", &opt_typing }, { "receipts", &opt_receipts },
    { "linkprev", &opt_linkprev }, { "linkprev_enc", &opt_linkprev_enc }, { "hcache", &opt_hcache },
    { "avatars", &opt_avatars }, { "joins", &opt_joins }, { "24h", &opt_24h }, { "compact", &opt_compact },
    { "readers", &opt_readers },
};

/* Amatrix.prefs: server, user, then key=value lines */
static void load_prefs(void)
{
    char *path = g_build_filename(dir_config, "Amatrix.prefs", NULL), *text = NULL, **l;
    int i;
    unsigned k;
    if (g_file_get_contents(path, &text, NULL, NULL)) {
        l = g_strsplit(text, "\n", 0);
        for (i = 0; l[i]; i++) {
            char *eq = strchr(l[i], '=');
            g_strchomp(l[i]);
            if (i == 0) { if (*l[i]) cfg_server = g_strdup(l[i]); }
            else if (i == 1) { if (*l[i]) cfg_user = g_strdup(l[i]); }
            else if (!eq) continue;
            else if (!strncmp(l[i], "draft=", 6)) {
                char *tab = strchr(l[i], '\t');
                if (tab) { *tab = 0; set_draft(l[i] + 6, tab + 1); }
            } else if (!strncmp(l[i], "mute=", 5)) { if (l[i][5]) set_muted(l[i] + 5, 1); }
            else {
                *eq = 0;
                for (k = 0; k < G_N_ELEMENTS(prefs); k++) if (!strcmp(prefs[k].key, l[i])) *prefs[k].val = atoi(eq + 1);
            }
        }
        g_strfreev(l);
        g_free(text);
    }
    g_free(path);
}

void save_prefs(void)
{
    char *path = g_build_filename(dir_config, "Amatrix.prefs", NULL);
    GString *o = g_string_new(NULL);
    guint i;
    g_string_append_printf(o, "%s\n%s\n", cfg_server ? cfg_server : "", cfg_user ? cfg_user : "");
    for (i = 0; i < G_N_ELEMENTS(prefs); i++) g_string_append_printf(o, "%s=%d\n", prefs[i].key, *prefs[i].val);
    for (i = 0; i < drafts->len; i++) {
        Draft *d = drafts->pdata[i];
        g_string_append_printf(o, "draft=%s\t%s\n", d->room, d->text);
    }
    for (i = 0; i < muted->len; i++) g_string_append_printf(o, "mute=%s\n", (char *)muted->pdata[i]);
    g_mkdir_with_parents(dir_config, 0700);
    g_file_set_contents(path, o->str, o->len, NULL);          /* written beside it and renamed */
    g_string_free(o, TRUE);
    g_free(path);
}

/* -------------------------------------------------------------- room list */

static void free_rooms(Room *l, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        Room *r = &l[i];
        g_free(r->id); g_free(r->name); g_free(r->dm_user); g_free(r->inviter); g_free(r->inviter_id);
        g_free(r->avatar_url); g_free(r->topic); g_free(r->last_sender); g_free(r->last_body); g_free(r->parents);
        g_free(r->pinned); g_free(r->replacement);
    }
    g_free(l);
}

/* the second line of a room in the list, without draft and marks */
char *second_line(const Room *r)
{
    char *s, *p;
    if (r->invited) s = fmt(tr(MSG_INVITATION_FROM), r->inviter ? r->inviter : "?");
    else if (r->last_body && r->last_own) s = fmt(tr(MSG_YOU), r->last_body);
    else if (r->last_body && (r->direct || !r->last_sender)) s = g_strdup(r->last_body);
    else if (r->last_body) s = fmt("%s: %s", r->last_sender, r->last_body);
    else if (r->topic) s = g_strdup(r->topic);
    else s = fmt(tr(r->members == 1 ? MSG_N_MEMBER : MSG_N_MEMBERS), r->members);
    for (p = s; *p; p++) if (*p == '\n') *p = ' ';
    return s;
}

/* 14:05 or 02:05PM (not %p: empty in many languages) */
void clock_text(const struct tm *t, char *buf, size_t n)
{
    if (opt_24h) g_snprintf(buf, n, "%02d:%02d", t->tm_hour, t->tm_min);
    else g_snprintf(buf, n, "%02d:%02d%s", t->tm_hour % 12 ? t->tm_hour % 12 : 12, t->tm_min, t->tm_hour < 12 ? "AM" : "PM");
}

void time_text(double ms, char *buf, size_t n)
{
    time_t t = (time_t)(ms / 1000), now = time(NULL);
    struct tm a, b;
    buf[0] = 0;
    if (ms <= 0) return;
    localtime_r(&now, &a);
    localtime_r(&t, &b);
    if (a.tm_yday == b.tm_yday && a.tm_year == b.tm_year) clock_text(&b, buf, n);
    else strftime(buf, n, tr(MSG_FMT_DAY), &b);
}

/* one row: picture | name, second line | time, unread count */
static GtkWidget *room_row_new(void)
{
    GtkWidget *row = gtk_list_box_row_new(), *g = gtk_grid_new(), *l[4], *img = gtk_image_new();
    static const char *const key[] = { "name", "when", "sec", "badge" };
    int i;
    gtk_style_context_add_class(gtk_widget_get_style_context(row), "amx-room");
    gtk_grid_set_column_spacing(GTK_GRID(g), 10);
    gtk_widget_set_valign(g, GTK_ALIGN_CENTER);
    for (i = 0; i < 4; i++) {
        l[i] = gtk_label_new("");
        gtk_label_set_xalign(GTK_LABEL(l[i]), i & 1 ? 1 : 0);
        if (!(i & 1)) { gtk_label_set_ellipsize(GTK_LABEL(l[i]), PANGO_ELLIPSIZE_END); gtk_widget_set_hexpand(l[i], TRUE); }
        g_object_set_data(G_OBJECT(row), key[i], l[i]);
    }
    g_object_set_data(G_OBJECT(row), "img", img);
    gtk_grid_attach(GTK_GRID(g), img, 0, 0, 1, 2);
    gtk_grid_attach(GTK_GRID(g), l[0], 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(g), l[1], 2, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(g), l[2], 1, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(g), l[3], 2, 1, 1, 1);
    gtk_container_add(GTK_CONTAINER(row), g);
    gtk_widget_show_all(row);
    return row;
}

static void room_row_fill(GtkWidget *row, const Room *r, int pos)
{
    char tbuf[32], *s, *m, *e;
    const char *mark = r->replacement ? tr(MSG_REPLACED_2) : is_muted(r->id) ? tr(MSG_MUTED_2) : "";
    GtkWidget *sec = g_object_get_data(G_OBJECT(row), "sec"), *img = g_object_get_data(G_OBJECT(row), "img");
    g_object_set_data_full(G_OBJECT(row), "room", g_strdup(r->id), g_free);
    g_object_set_data(G_OBJECT(row), "pos", GINT_TO_POINTER(pos));
    m = g_markup_printf_escaped(r->unread || r->invited || !r->low ? "<b>%s</b>%s<i>%s</i>" : "%s%s<i>%s</i>", r->name,
                                r->favourite ? " \342\230\205" : "", mark);
    gtk_label_set_markup(g_object_get_data(G_OBJECT(row), "name"), m);
    g_free(m);
    time_text(r->last_ts, tbuf, sizeof tbuf);
    gtk_label_set_text(g_object_get_data(G_OBJECT(row), "when"), r->invited ? "" : tbuf);
    if (!r->invited && draft_of(r->id)) { e = fmt(tr(MSG_DRAFT), draft_of(r->id)); s = coded_markup(e, NULL); g_free(e); }
    else { e = second_line(r); s = g_markup_printf_escaped("<i>%s</i>", e); g_free(e); }
    gtk_label_set_markup(GTK_LABEL(sec), s);
    g_free(s);
    if (r->unread || r->invited) gtk_style_context_remove_class(gtk_widget_get_style_context(sec), "dim-label");
    else gtk_style_context_add_class(gtk_widget_get_style_context(sec), "dim-label");
    m = r->unread ? g_strdup_printf("<b>%d%s</b>", r->unread, r->highlights ? " @" : "") : g_strdup("");
    gtk_label_set_markup(g_object_get_data(G_OBJECT(row), "badge"), m);
    g_free(m);
    if (opt_avatars) {
        GdkPixbuf *p = r->avatar_url ? g_hash_table_lookup(avatars, r->avatar_url) : NULL;
        if (p) gtk_image_set_from_pixbuf(GTK_IMAGE(img), p);
        else { p = placeholder(r->id, r->name, AV); gtk_image_set_from_pixbuf(GTK_IMAGE(img), p); g_object_unref(p); }
    }
    gtk_widget_set_visible(img, opt_avatars);
}

static gint room_sort(GtkListBoxRow *a, GtkListBoxRow *b, gpointer d)
{
    (void)d;
    return GPOINTER_TO_INT(g_object_get_data(G_OBJECT(a), "pos")) - GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "pos"));
}

/* the room list as shown: only the chosen space's rooms, only names with the filter text */
static gboolean room_filter(GtkListBoxRow *row, gpointer d)
{
    const Room *r = room_by_id(g_object_get_data(G_OBJECT(row), "room"));
    const char *f = gtk_entry_get_text(GTK_ENTRY(str_filter));
    int sel = gtk_combo_box_get_active(GTK_COMBO_BOX(cyc_space)), ok;
    char *a, *b;
    (void)d;
    if (!r) return FALSE;
    if (sel > 0 && sel <= n_spaces && !(r->parents && strstr(r->parents, space_ids[sel - 1]))) return FALSE;
    if (!*f) return TRUE;
    a = g_utf8_casefold(r->name, -1);
    b = g_utf8_casefold(f, -1);
    ok = strstr(a, b) != NULL;
    g_free(a); g_free(b);
    return ok;
}

void refilter_rooms(void) { gtk_list_box_invalidate_filter(GTK_LIST_BOX(lst_rooms)); }

Room *selected_room(void)
{
    GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(lst_rooms));
    return row ? room_by_id(g_object_get_data(G_OBJECT(row), "room")) : NULL;
}

void select_room(const char *id)
{
    GtkWidget *row = id ? g_hash_table_lookup(room_rows, id) : NULL;
    if (row) gtk_list_box_select_row(GTK_LIST_BOX(lst_rooms), GTK_LIST_BOX_ROW(row));
}

static void request_avatars(void)
{
    int i;
    if (!opt_avatars || !A) return;
    for (i = 0; i < n_rooms; i++) {
        const char *u = rooms[i].avatar_url;
        if (!u || g_hash_table_contains(avatars, u)) continue;
        g_hash_table_insert(avatars, g_strdup(u), NULL);
        amx_async_avatar(A, u, AV, TAG_AVATAR);
    }
}

static void unref_pix(gpointer p) { if (p) g_object_unref(p); }

static void got_avatar(const AmxMsg *m)
{
    int i;
    if (m->status || !m->pixels || !m->result) return;
    g_hash_table_insert(avatars, g_strdup(m->result), argb_pixbuf(m->pixels, m->size, m->size));
    for (i = 0; i < n_rooms; i++)
        if (rooms[i].avatar_url && !strcmp(rooms[i].avatar_url, m->result)) redraw_rooms();
}

/* every row again (a draft, a setting, a picture changed) */
void redraw_rooms(void)
{
    int i, pos = 0;
    for (i = 0; i < n_rooms * 2; i++) {               /* invitations first */
        Room *r = &rooms[i % n_rooms];
        GtkWidget *row;
        if (r->is_space && !r->invited) continue;
        if ((i < n_rooms) != r->invited || !(row = g_hash_table_lookup(room_rows, r->id))) continue;
        room_row_fill(row, r, pos++);
    }
}

static void show_unread_total(void)
{
    static int shown = -1;
    char *t;
    GList *icons = NULL;
    int i, total = 0;
    for (i = 0; i < n_rooms; i++) if (!rooms[i].invited && !is_muted(rooms[i].id)) total += rooms[i].unread;
    if (total == shown) return;
    tray_unread(total);
    t = total ? g_strdup_printf("Amatrix (%d)", total) : g_strdup("Amatrix");
    gtk_window_set_title(GTK_WINDOW(win_main), t);
    g_free(t);
    if (shown < 0 || !total != !shown) {              /* the other icon, as the AppIcon on the Amiga */
        icons = g_list_prepend(icons, app_icon(48, total > 0));
        icons = g_list_prepend(icons, app_icon(16, total > 0));
        gtk_window_set_icon_list(GTK_WINDOW(win_main), icons);
        g_list_free_full(icons, g_object_unref);
    }
    shown = total;
}

/* the space choice above the list */
static void update_spaces(void)
{
    int i, n = 0, sel = gtk_combo_box_get_active(GTK_COMBO_BOX(cyc_space)), nsel = 0;
    char *keep = sel > 0 && sel <= n_spaces ? g_strdup(space_ids[sel - 1]) : NULL, **ids;
    static char *sig;
    GString *s = g_string_new(NULL);
    for (i = 0; i < n_rooms; i++)
        if (rooms[i].is_space && !rooms[i].invited) { n++; g_string_append_printf(s, "%s\t%s\n", rooms[i].id, rooms[i].name); }
    if (sig && !strcmp(sig, s->str)) { g_string_free(s, TRUE); g_free(keep); return; }
    g_free(sig);
    sig = g_string_free(s, FALSE);
    ids = g_new0(char *, n + 1);
    g_signal_handlers_block_by_func(cyc_space, refilter_rooms, NULL);
    gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(cyc_space));
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cyc_space), tr(MSG_ALL_ROOMS));
    for (i = 0, n = 0; i < n_rooms; i++) {
        if (!rooms[i].is_space || rooms[i].invited) continue;
        ids[n++] = g_strdup(rooms[i].id);
        gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cyc_space), rooms[i].name);
        if (keep && !strcmp(keep, rooms[i].id)) nsel = n;
    }
    g_strfreev(space_ids);
    space_ids = ids;
    n_spaces = n;
    gtk_combo_box_set_active(GTK_COMBO_BOX(cyc_space), nsel);
    g_signal_handlers_unblock_by_func(cyc_space, refilter_rooms, NULL);
    gtk_widget_set_visible(grp_space, n > 0);
    g_free(keep);
}

static char *clean_or_null(const char *s) { return s ? clean(s) : NULL; }

static void update_rooms(const AmxMsg *m)
{
    Room *nl = g_new0(Room, m->n + 1);
    GHashTable *keep = g_hash_table_new(g_str_hash, g_str_equal);
    GHashTableIter it;
    gpointer k, v;
    ChatWin *w;
    int i;
    for (i = 0; i < m->n; i++) {
        const AmxRoomInfo *ri = &m->rooms[i];
        Room *r = &nl[i], *old = room_by_id(ri->room_id);
        r->id = g_strdup(ri->room_id);
        r->name = clean(ri->name ? ri->name : ri->room_id);
        r->dm_user = g_strdup(ri->dm_user);
        r->inviter = clean_or_null(ri->inviter_name ? ri->inviter_name : ri->inviter);
        r->inviter_id = g_strdup(ri->inviter);
        r->avatar_url = g_strdup(ri->avatar_url);
        r->topic = clean_or_null(ri->topic);
        r->last_sender = clean_or_null(ri->last_sender);
        r->last_body = clean_or_null(ri->last_body);
        r->parents = g_strdup(ri->parents);
        r->pinned = g_strdup(ri->pinned);
        r->replacement = g_strdup(ri->replacement);
        r->invited = ri->membership == AMX_ROOM_INVITED;
        r->unread = ri->unread;
        r->highlights = ri->highlights;
        r->direct = ri->is_direct;
        r->encrypted = ri->encrypted;
        r->members = ri->joined_members;
        r->last_own = ri->last_own;
        r->favourite = ri->favourite;
        r->low = ri->low_priority;
        r->is_space = ri->is_space;
        r->notify = ri->notify;
        r->last_ts = ri->last_activity;
        if (old) r->read_ts = old->read_ts;          /* only the GUI knows it */
    }
    free_rooms(rooms, n_rooms);
    rooms = nl;
    n_rooms = m->n;
    update_spaces();
    /* the rows stay (no flicker, the scroll position and the marked room
     * stay): gone rooms out, new rooms in, new data into all */
    for (i = 0; i < n_rooms; i++) {
        Room *r = &rooms[i];
        if (r->is_space && !r->invited) continue;
        if (!g_hash_table_contains(room_rows, r->id)) {
            GtkWidget *row = room_row_new();
            g_object_set_data_full(G_OBJECT(row), "room", g_strdup(r->id), g_free);
            g_hash_table_insert(room_rows, g_strdup(r->id), row);
            gtk_container_add(GTK_CONTAINER(lst_rooms), row);
        }
        g_hash_table_add(keep, r->id);
    }
    g_hash_table_iter_init(&it, room_rows);
    while (g_hash_table_iter_next(&it, &k, &v))
        if (!g_hash_table_contains(keep, k)) { gtk_widget_destroy(GTK_WIDGET(v)); g_hash_table_iter_remove(&it); }
    g_hash_table_destroy(keep);
    redraw_rooms();
    gtk_list_box_invalidate_sort(GTK_LIST_BOX(lst_rooms));
    refilter_rooms();
    show_unread_total();
    request_avatars();
    previews_joined();
    for (w = chats; w; w = w->next) {
        Room *r = room_by_id(w->room_id);
        w->mark_pending = 0;
        update_pinbar(w);
        update_status(w);
        if (r && !w->thread_root && strcmp(w->title, r->name)) {      /* the title follows a rename */
            g_free(w->title);
            w->title = g_strdup(r->name);
            gtk_window_set_title(GTK_WINDOW(w->win), w->title);
        }
    }
    if (pending_open && room_by_id(pending_open) && !room_by_id(pending_open)->invited) {
        char *id = pending_open;
        pending_open = NULL;
        if (!room_by_id(id)->is_space) open_chat(id);
        g_free(id);
    }
}

void accept_invite(const char *room_id, int yes)
{
    if (yes) {
        amx_async_join(A, room_id, TAG_ACCEPT);
        g_free(pending_open);
        pending_open = g_strdup(room_id);
    } else amx_async_leave(A, room_id, TAG_LEAVE);
}

static void room_activate(const char *room_id)
{
    Room *r = room_by_id(room_id);
    if (!r) return;
    if (r->invited) {
        char *id = g_strdup(r->id), *who = g_strdup(r->inviter_id);
        char *text = fmt(tr(MSG_INVITES_YOU), r->inviter ? r->inviter : tr(MSG_SOMEONE), r->name);
        int k = request(win_main, tr(MSG_INVITATION), tr(MSG_ACCEPT_DECLINE_DECLINE_BLOCK_LATER), text);
        if (k == 1 || k == 2) accept_invite(id, k == 1);      /* r may be gone: the list went on meanwhile */
        else if (k == 3) {                                    /* no more invitations / messages from them */
            if (who) amx_async_ignore(A, who, 1, TAG_CMD);
            accept_invite(id, 0);
        }
        g_free(id); g_free(who); g_free(text);
        return;
    }
    open_chat(r->id);
}

static void room_row_activated(GtkListBox *l, GtkListBoxRow *row, gpointer d)
{
    char *id = g_strdup(g_object_get_data(G_OBJECT(row), "room"));
    (void)l; (void)d;
    room_activate(id);
    g_free(id);
}

/* leaves a room for good (or declines an invitation); its chat window closes */
void leave_room(const char *room_id, int ask, GtkWidget *parent)
{
    Room *r = room_by_id(room_id);
    char *id, *name, *t;
    ChatWin *w;
    if (!A || !r) return;
    id = g_strdup(r->id);
    name = g_strdup(r->name);
    if (ask) {
        int ok, inv = r->invited;
        t = fmt(tr(inv ? MSG_DECLINE_THE_INVITATION_TO : MSG_REALLY_LEAVE_YOU_WILL_GET), name);
        ok = request(parent, "Amatrix", tr(inv ? MSG_DECLINE_CANCEL : MSG_LEAVE_CANCEL), t);
        g_free(t);
        if (ok != 1 || !A) { g_free(id); g_free(name); return; }
    }
    amx_async_leave(A, id, TAG_LEAVE);
    if ((w = chat_by_room(id)) != NULL) close_chat(w);
    set_status(fmt(tr(MSG_LEAVING), name));
    g_free(id); g_free(name);
}

void toggle_tag(const char *room_id, const char *tag)
{
    Room *r = room_by_id(room_id);
    if (r) amx_async_set_tag(A, r->id, tag, !strcmp(tag, "m.favourite") ? !r->favourite : !r->low, TAG_TAG);
}

void new_chat(const char *who)
{
    char *uid = full_user_id(who);
    const char *inv[2];
    AmxRoomOptions opt;
    int i;
    for (i = 0; i < n_rooms; i++)
        if (!rooms[i].invited && rooms[i].dm_user && !strcmp(rooms[i].dm_user, uid)) {
            open_chat(rooms[i].id);
            g_free(uid);
            return;
        }
    memset(&opt, 0, sizeof opt);
    inv[0] = uid; inv[1] = NULL;
    opt.invite = inv;
    opt.is_direct = 1;
    opt.encrypted = 1;
    amx_async_create_room(A, &opt, TAG_NEWCHAT);
    set_status(fmt(tr(MSG_CREATING_CHAT_WITH), uid));
    g_free(uid);
}

void new_room(const char *name, int enc, int pub, int space)
{
    AmxRoomOptions opt;
    memset(&opt, 0, sizeof opt);
    opt.name = name;
    opt.is_space = space;
    opt.encrypted = enc && !space;                /* a space has no messages */
    opt.is_public = pub;
    amx_async_create_room(A, &opt, TAG_NEWROOM);
    set_status(g_strdup(tr(MSG_CREATING_ROOM)));
}

/* -------------------------------------------------------------- login */

static gboolean net_ready(gint fd, GIOCondition cond, gpointer data);

static unsigned long hash(const char *s)
{
    unsigned long h = 5381;
    while (*s) h = h * 33 + (unsigned char)*s++;
    return h;
}

void login_now(const char *user, const char *password)
{
    set_status(fmt(tr(MSG_LOGGING_IN_AS), user));
    amx_async_login(A, user, password ? password : "", TAG_LOGIN);
}

void do_login(const char *server, const char *user, const char *password)
{
    char *s = g_strdup(server), *u = g_strdup(user), *key, *dir, *sj;    /* may be cfg_* themselves */
    int prot;
    if (net_watch) { g_source_remove(net_watch); net_watch = 0; }
    if (A) { amx_async_free(A); A = NULL; }
    first_sync_done = 0;
    g_free(cfg_server); cfg_server = s;
    g_free(cfg_user); cfg_user = u;
    /* the store: one directory per account, named as on the Amiga */
    key = g_strdup_printf("%s|%s", s, u);
    dir = g_strdup_printf("%s/Amatrix-%08lx", dir_data, hash(key) & 0xffffffffUL);
    g_free(key);
    g_mkdir_with_parents(dir_data, 0700);
    A = amx_async_new(s, dir);
    sj = g_build_filename(dir, "store.json", NULL);
    g_free(dir);
    prot = g_file_test(sj, G_FILE_TEST_EXISTS);
    g_free(sj);
    if (!A) { set_status(g_strdup(tr(MSG_THE_NETWORK_PROCESS_COULD_NOT))); return; }
    if (!opt_receipts) amx_async_private_receipts(A, 1);
    if (!opt_hcache) amx_async_history_cache(A, 0);
    if (getenv("AMX_VERBOSE")) amx_async_set_verbose(A, atoi(getenv("AMX_VERBOSE")));
    net_watch = g_unix_fd_add(amx_async_fd(A), G_IO_IN, net_ready, NULL);
    store_protected = prot;
    if (prot) {                                   /* a protected store needs its passphrase before the login */
        g_free(pending_password);
        pending_password = g_strdup(password ? password : "");
        set_status(g_strdup(tr(MSG_PASSWORD_FOR_THE_AMATRIX_DATA)));
        show_unlock();
        return;
    }
    login_now(u, password);
}

/* -------------------------------------------------------------- menus */

typedef struct { int id, msg; guint key; int shift; } Item;      /* id 0: a bar; msg < 0: lx(-msg) */
typedef struct { int msg; const Item *items; } Menu;             /* msg -1: "Amatrix" */
static const Item m_app[] = { { ID_ABOUT, MSG_ABOUT_AMATRIX, GDK_KEY_question, 0 }, { ID_ICONIFY, MSG_ICONIFY, 'i', 0 }, { 0 },
    { ID_LOGOUT, MSG_LOG_OUT, 0, 0 }, { ID_QUIT, MSG_QUIT, 'q', 0 }, { -1 } };
/* the Amiga's keys, with Shift where Ctrl+key edits text (A, Z) */
static const Item m_room[] = { { ID_NEWCHAT, MSG_NEW_CHAT, 'n', 0 }, { ID_NEWROOM, MSG_NEW_ROOM, 'a', 1 },
    { ID_JOINWIN, MSG_JOIN_ROOM, 'r', 0 }, { ID_SPACEWIN, MSG_BROWSE_SPACE, 0, 0 }, { 0 },
    { ID_INFO, MSG_MEMBERS_AND_SETTINGS, 't', 0 }, { ID_MUTE, MSG_MUTE, 'm', 0 }, { ID_FAV, MSG_FAVOURITE_ON_OFF, 'f', 0 },
    { ID_LOWPRIO, MSG_LOW_PRIORITY_ON_OFF, 0, 0 }, { 0 }, { ID_FIND, MSG_SEARCH_MESSAGES, 'd', 0 },
    { ID_POLLNEW, MSG_CREATE_POLL, 'u', 0 }, { ID_EXPORT, MSG_EXPORT_CHAT, 0, 0 }, { 0 },
    { ID_LEAVE, MSG_LEAVE_ROOM, 'l', 0 }, { -1 } };
static const Item m_msg[] = { { ID_QUOTE, MSG_QUOTE_2, 'z', 1 }, { ID_FWD, MSG_FORWARD, 'w', 0 }, { ID_COPY, MSG_COPY, 'k', 0 },
    { ID_COPYLINK, MSG_COPY_LINK_TO_MESSAGE, 0, 0 }, { ID_PIN, MSG_PIN_ON_OFF, 'p', 0 },
    { ID_EDITHIST, MSG_EDIT_HISTORY, 0, 0 }, { 0 }, { ID_REPORT, MSG_REPORT, 0, 0 }, { -1 } };
static const Item m_person[] = { { ID_P_DM, MSG_DIRECT_MESSAGE, 'b', 0 }, { ID_P_INFO, MSG_SHOW_PROFILE, 0, 0 },
    { ID_P_MENTION, MSG_MENTION, 'h', 0 }, { ID_P_COPYID, MSG_COPY_USER_ID, 0, 0 }, { 0 }, { ID_P_IGNORE, MSG_IGNORE, 0, 0 },
    { ID_P_UNIGNORE, MSG_STOP_IGNORING, 0, 0 }, { 0 }, { ID_P_KICK, MSG_REMOVE_FROM_ROOM, 0, 0 },
    { ID_P_BAN, MSG_BAN_FROM_ROOM, 0, 0 }, { -1 } };
static const Item m_acct[] = { { ID_PROFILE, MSG_MY_PROFILE, 'o', 0 }, { ID_SESS, MSG_SESSIONS, 'g', 0 },
    { ID_ACCOUNT, MSG_PASSWORD_AND_ACCOUNT, 0, 0 }, { 0 }, { ID_RECOVERY, MSG_ENTER_SECURITY_KEY, 's', 0 },
    { ID_STOREPASS, MSG_PASSWORD_FOR_AMATRIX_DATA, 0, 0 }, { -1 } };
static const Item m_set[] = { { ID_SETTINGS, MSG_SETTINGS_2, 'e', 0 }, { ID_LOOK, -LX_LOOK_MENU, 0, 0 }, { -1 } };
static const Menu menus[] = { { -1, m_app }, { MSG_ROOM_2, m_room }, { MSG_MESSAGE, m_msg }, { MSG_PERSON, m_person },
    { MSG_ACCOUNT, m_acct }, { MSG_SETTINGS, m_set } };
/* only in the popup of a message */
static const Item m_extra[] = { { ID_REPLY, MSG_REPLY_TO_THE_MARKED_MESSAGE, 0, 0 }, { ID_EDIT, MSG_EDIT_YOUR_MARKED_MESSAGE, 0, 0 },
    { ID_DELETE, MSG_DELETE_YOUR_MARKED_MESSAGE, 0, 0 }, { ID_REACT, MSG_REACTION, 0, 0 }, { -1 } };

static const char *item_text(const Item *it) { return it->msg < 0 ? lx(-it->msg) : tr(it->msg); }

/* items that need something: a room marked, a chat window, a marked message ... */
int action_enabled(int id, const Room *r, ChatWin *w)
{
    const Msg *m = w ? w->marked : NULL;
    int in = my_user != NULL, room = in && r && !r->invited, chat = in && w && !w->preview,
        msg = chat && m && !m->undec && !m->redacted, per = msg && !m->own && m->sender, rp = per && !w->thread_root;
    switch (id) {
    case ID_NEWCHAT: case ID_NEWROOM: case ID_JOINWIN: case ID_FIND: case ID_PROFILE: case ID_SESS: case ID_ACCOUNT:
    case ID_RECOVERY: case ID_STOREPASS: case ID_LOGOUT: case ID_SETTINGS: return in;
    case ID_SPACEWIN: return in && gtk_combo_box_get_active(GTK_COMBO_BOX(cyc_space)) > 0;
    case ID_INFO: case ID_MUTE: case ID_FAV: case ID_LOWPRIO: return room;
    case ID_LEAVE: return in && r != NULL;
    case ID_POLLNEW: return chat;
    case ID_EXPORT: return w != NULL;
    case ID_QUOTE: case ID_FWD: case ID_COPY: case ID_COPYLINK: case ID_PIN: case ID_REPORT: case ID_REPLY: case ID_REACT:
        return msg;
    case ID_EDITHIST: return msg && m->edited;
    case ID_EDIT: return msg && m->own && (!m->msgtype || !strcmp(m->msgtype, "m.text") || !strcmp(m->msgtype, "m.emote"));
    case ID_DELETE: return msg && m->own;
    case ID_P_DM: case ID_P_INFO: case ID_P_MENTION: case ID_P_COPYID: case ID_P_IGNORE: case ID_P_UNIGNORE: return per;
    case ID_P_KICK: case ID_P_BAN: return rp;
    default: return 1;
    }
}

/* the room an item is about: a chat window's own, else the marked one of the list */
static Room *menu_room(ChatWin *w, GtkWidget *win)
{
    return w && win == w->win ? room_by_id(w->room_id) : selected_room();
}

static void item_activated(GtkWidget *it, gpointer d)
{
    ChatWin *w = g_object_get_data(G_OBJECT(it), "chat");
    GtkWidget *win = g_object_get_data(G_OBJECT(it), "win");
    int id = GPOINTER_TO_INT(d);
    if (w && !chat_alive(w)) return;
    if (!w) w = current_chat();
    if (action_enabled(id, menu_room(w, win), w)) do_action(id, w, win);
}

static GtkWidget *make_item(const Item *it, GtkWidget *win, ChatWin *w)
{
    char *t = plain(item_text(it), 0);
    GtkWidget *mi = gtk_menu_item_new_with_label(t);
    g_free(t);
    g_object_set_data(G_OBJECT(mi), "win", win);
    g_object_set_data(G_OBJECT(mi), "chat", w);
    g_signal_connect(mi, "activate", G_CALLBACK(item_activated), GINT_TO_POINTER(it->id));
    return mi;
}

/* what a chat window's own menus hold: only what concerns its room; the rest
 * is in the menu of the room list */
static const Item m_chat[] = { { ID_INFO, MSG_MEMBERS_AND_SETTINGS, 't', 0 }, { ID_MUTE, MSG_MUTE, 'm', 0 },
    { ID_FAV, MSG_FAVOURITE_ON_OFF, 'f', 0 }, { 0 }, { ID_POLLNEW, MSG_CREATE_POLL, 'u', 0 }, { ID_EXPORT, MSG_EXPORT_CHAT, 0, 0 },
    { 0 }, { ID_LEAVE, MSG_LEAVE_ROOM, 'l', 0 }, { -1 } };
static const Menu chat_menus[] = { { MSG_ROOM_2, m_chat }, { MSG_MESSAGE, m_msg }, { MSG_PERSON, m_person } };

/* the keys belong to the window, not to menu items: they work for all
 * actions in every window, also for those its menus do not show */
static gboolean key_hit(GtkAccelGroup *ag, GObject *win, guint key, GdkModifierType mods, gpointer d)
{
    ChatWin *w;
    int id = GPOINTER_TO_INT(d);
    (void)ag; (void)key; (void)mods;
    for (w = chats; w && G_OBJECT(w->win) != win; w = w->next) ;
    if (!w) w = current_chat();
    if (action_enabled(id, menu_room(w, GTK_WIDGET(win)), w)) do_action(id, w, GTK_WIDGET(win));
    return TRUE;
}

static void window_keys(GtkWidget *win)
{
    GtkAccelGroup *ag = gtk_accel_group_new();
    const Item *it;
    unsigned i;
    for (i = 0; i < G_N_ELEMENTS(menus); i++)
        for (it = menus[i].items; it->id >= 0; it++)
            if (it->key) gtk_accel_group_connect(ag, it->key, GDK_CONTROL_MASK | (it->shift ? GDK_SHIFT_MASK : 0), GTK_ACCEL_VISIBLE,
                                                 g_cclosure_new(G_CALLBACK(key_hit), GINT_TO_POINTER(it->id), NULL));
    gtk_window_add_accel_group(GTK_WINDOW(win), ag);
    g_object_unref(ag);
}

/* the menus into a bar (a chat window) or a popup (the room list's button); items[id] = the widget */
static void fill_menus(GtkWidget *shell, const Menu *mn, unsigned n, GtkWidget *win, ChatWin *w, GtkWidget **items)
{
    unsigned i;
    for (i = 0; i < n; i++) {
        GtkWidget *top = gtk_menu_item_new_with_label(mn[i].msg < 0 ? "Amatrix" : tr(mn[i].msg)), *m = gtk_menu_new();
        const Item *it;
        for (it = mn[i].items; it->id >= 0; it++) {
            GtkWidget *mi;
            if (it->id == ID_LOOK && !look_program(NULL)) continue;
            mi = it->id ? make_item(it, win, w) : gtk_separator_menu_item_new();
            if (it->id) items[it->id] = mi;
            if (it->key) gtk_accel_label_set_accel(GTK_ACCEL_LABEL(gtk_bin_get_child(GTK_BIN(mi))), it->key,
                                                   GDK_CONTROL_MASK | (it->shift ? GDK_SHIFT_MASK : 0));
            gtk_menu_shell_append(GTK_MENU_SHELL(m), mi);
        }
        gtk_menu_item_set_submenu(GTK_MENU_ITEM(top), m);
        gtk_menu_shell_append(GTK_MENU_SHELL(shell), top);
    }
    gtk_widget_show_all(shell);
}

GtkWidget *make_menubar(GtkWidget *win, ChatWin *w, GtkWidget ***items)
{
    GtkWidget *bar = gtk_menu_bar_new();
    *items = g_new0(GtkWidget *, N_ID);
    fill_menus(bar, chat_menus, G_N_ELEMENTS(chat_menus), win, w, *items);
    window_keys(win);
    return bar;
}

/* a context menu (long press, right button): ids ends with -1, 0 = a bar */
GtkWidget *make_popup(const int *ids, ChatWin *w, GtkWidget *parent)
{
    GtkWidget *m = gtk_menu_new();
    const Room *r = menu_room(w, parent);
    unsigned i;
    int last_bar = 1;
    for (; *ids >= 0; ids++) {
        const Item *it = NULL;
        if (!*ids) {
            if (!last_bar) gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
            last_bar = 1;
            continue;
        }
        if (!action_enabled(*ids, r, w)) continue;
        for (i = 0; !it && i < G_N_ELEMENTS(menus); i++)
            for (it = menus[i].items; it->id >= 0 && it->id != *ids; it++) ;
        for (i = 0; i < G_N_ELEMENTS(menus); i++) {
            const Item *x;
            for (x = menus[i].items; x->id >= 0; x++) if (x->id == *ids) it = x;
        }
        if (!it || it->id != *ids) for (it = m_extra; it->id >= 0 && it->id != *ids; it++) ;
        if (it->id < 0) continue;
        gtk_menu_shell_append(GTK_MENU_SHELL(m), make_item(it, parent, w));
        last_bar = 0;
    }
    gtk_widget_show_all(m);
    g_signal_connect(m, "selection-done", G_CALLBACK(gtk_widget_destroy), NULL);
    gtk_menu_attach_to_widget(GTK_MENU(m), parent, NULL);
    return m;
}

static void menubar_enable(GtkWidget **items, const Room *r, ChatWin *w)
{
    int id;
    for (id = 1; id < N_ID; id++)
        if (items[id]) gtk_widget_set_sensitive(items[id], action_enabled(id, r, w));   /* no-op if unchanged */
}

void update_menus(void)
{
    ChatWin *w;
    if (!main_menu) return;
    menubar_enable(main_menu, selected_room(), current_chat());
    for (w = chats; w; w = w->next) menubar_enable(w->menu, room_by_id(w->room_id), w);
}

/* for the test control: -1 no such item */
int menu_item_enabled(const char *title)
{
    unsigned i;
    const Item *it;
    for (i = 0; i < G_N_ELEMENTS(menus); i++)
        for (it = menus[i].items; it->id >= 0; it++)
            if (it->id > 0 && !strncmp(item_text(it), title, strlen(title))) {
                ChatWin *w = current_chat();
                update_menus();
                if (w && it->id >= ID_QUOTE && it->id <= ID_P_BAN) return gtk_widget_get_sensitive(w->menu[it->id]);
                return main_menu[it->id] ? gtk_widget_get_sensitive(main_menu[it->id]) : -1;
            }
    return -1;
}

static char *person_id;           /* whose profile was asked for */

static void need(GtkWidget *parent, int msg) { notice(parent, "Amatrix", tr(msg)); }

/* what the Person menu does with the sender of the marked message */
static void person_action(int id, ChatWin *w)
{
    Msg *m = w ? w->marked : NULL;
    char *who, *nm, *room, *t;
    int ok;
    if (!m || m->own || !m->sender) { need(w ? w->win : win_main, MSG_PLEASE_MARK_A_MESSAGE_FROM); return; }
    who = g_strdup(m->sender);
    nm = clean(m->name ? m->name : m->sender);
    room = g_strdup(w->room_id);
    switch (id) {
    case ID_P_DM: new_chat(who); break;
    case ID_P_INFO:
        g_free(person_id);
        person_id = g_strdup(who);
        amx_async_profile_of(A, who, TAG_PERSON);
        break;
    case ID_P_MENTION: mention_person(w, nm, who); break;
    case ID_P_COPYID: clip_write(who); chat_say(w, g_strdup(tr(MSG_USER_ID_COPIED))); break;
    case ID_P_UNIGNORE: amx_async_ignore(A, who, 0, TAG_CMD); break;
    case ID_P_IGNORE:
        t = fmt(tr(MSG_IGNORE_MESSAGES_AND_INVITATIONS_FROM), nm);
        ok = request(w->win, tr(MSG_IGNORE_2), tr(MSG_IGNORE_CANCEL), t);
        g_free(t);
        if (ok == 1 && A) amx_async_ignore(A, who, 1, TAG_CMD);
        break;
    case ID_P_KICK: case ID_P_BAN: {
        int kick = id == ID_P_KICK;
        t = fmt(tr(kick ? MSG_REMOVE_FROM_THIS_ROOM : MSG_BAN_FROM_THIS_ROOM), nm);
        ok = request(w->win, tr(kick ? MSG_REMOVE_3 : MSG_BAN_2), tr(kick ? MSG_REMOVE_CANCEL : MSG_BAN_CANCEL), t);
        g_free(t);
        if (ok == 1 && A) {
            amx_async_moderate(A, room, who, kick ? "kick" : "ban", "", 0, TAG_CMD);
            if (chat_alive(w)) chat_say(w, g_strdup(tr(MSG_PLEASE_WAIT)));
        }
        break;
    }
    }
    g_free(who); g_free(nm); g_free(room);
}

static void report_msg(ChatWin *w, Msg *m)
{
    static const int why[] = { MSG_SPAM, MSG_OFFENSIVE, MSG_OTHER };
    char *eid = g_strdup(m->eid), *room = g_strdup(w->room_id);
    int k = request(w->win, tr(MSG_REPORT_MESSAGE), tr(MSG_SPAM_OFFENSIVE_OTHER_CANCEL), tr(MSG_REPORT_THIS_MESSAGE_TO_THE));
    if (k >= 1 && k <= 3 && A) {
        amx_async_report(A, room, eid, tr(why[k - 1]), TAG_REPORT);
        if (chat_alive(w)) chat_say(w, g_strdup(tr(MSG_REPORTING)));
    }
    g_free(eid); g_free(room);
}

void do_action(int id, ChatWin *w, GtkWidget *parent)
{
    Room *r = menu_room(w, parent);
    Msg *m = w ? w->marked : NULL;
    char *t;
    if (dialog_action(id, w)) return;
    switch (id) {
    case ID_ABOUT:
        t = fmt(lx(LX_ABOUT), amx_gtk_version, my_user ? my_user : tr(MSG_NOT_LOGGED_IN));
        notice(parent, tr(MSG_ABOUT_AMATRIX_2), t);
        g_free(t);
        break;
    case ID_ICONIFY: iconify(); break;
    case ID_QUIT: gtk_main_quit(); break;
    case ID_LOGOUT:
        if (A && my_user && request(parent, "Amatrix", tr(MSG_LOG_OUT_NO), tr(MSG_LOG_OUT_THIS_DEVICE_AND)) == 1 && A)
            amx_async_logout(A, TAG_LOGOUT);
        break;
    case ID_INFO: if (r && !r->invited) open_info(r->id); else need(parent, MSG_PLEASE_SELECT_A_ROOM_IN); break;
    case ID_MUTE: {     /* on the server, so all devices are quiet; the old local list goes */
        int off;
        if (!r) { need(parent, MSG_PLEASE_SELECT_A_ROOM_IN); break; }
        off = !is_muted(r->id);
        set_muted(r->id, 0);
        save_prefs();
        amx_async_room_notify(A, r->id, off ? AMX_NOTIFY_OFF : AMX_NOTIFY_DEFAULT, TAG_CMD);
        break;
    }
    case ID_FAV: case ID_LOWPRIO:
        if (r && !r->invited) toggle_tag(r->id, id == ID_FAV ? "m.favourite" : "m.lowpriority");
        else need(parent, MSG_PLEASE_SELECT_A_ROOM_IN);
        break;
    case ID_LEAVE: if (r) leave_room(r->id, 1, parent); else need(parent, MSG_PLEASE_SELECT_A_ROOM_IN); break;
    case ID_EXPORT: {
        int all;
        char *path;
        if (!w) { need(parent, MSG_PLEASE_OPEN_A_CHAT_WINDOW); break; }
        all = request(w->win, tr(MSG_EXPORT_CHAT_2), tr(MSG_WHOLE_HISTORY_ONLY_LOADED_CANCEL), tr(MSG_WHAT_SHOULD_GO_INTO_THE));
        if (!all || !chat_alive(w)) break;
        path = pick_file(w->win, tr(MSG_EXPORT_CHAT_2), "Chat.txt");
        if (path && chat_alive(w)) export_chat(w, path, all == 1);
        g_free(path);
        break;
    }
    case ID_REPLY: case ID_EDIT: case ID_DELETE: case ID_REACT: case ID_QUOTE: case ID_FWD: case ID_COPY: case ID_COPYLINK:
    case ID_PIN: case ID_EDITHIST: case ID_REPORT:
        if (!m || m->undec || m->redacted) { need(parent, MSG_PLEASE_MARK_A_MESSAGE_IN); break; }
        if (id == ID_REPLY) start_reply(w, m);
        else if (id == ID_EDIT) start_edit(w, m);
        else if (id == ID_DELETE) delete_msg(w, m, 1);
        else if (id == ID_REACT) open_picker(w);
        else if (id == ID_QUOTE) start_quote(w, m);
        else if (id == ID_FWD) open_forward(w, m);
        else if (id == ID_COPY) copy_msg(w, m);
        else if (id == ID_COPYLINK) copy_link(w, m);
        else if (id == ID_REPORT) report_msg(w, m);
        else if (id == ID_EDITHIST) {
            if (m->edited) open_edit_history(w, m);
            else chat_say(w, g_strdup(tr(MSG_THIS_MESSAGE_WAS_NOT_EDITED)));
        } else {
            const Room *x = room_by_id(w->room_id);
            int on = !(x && x->pinned && strstr(x->pinned, m->eid));
            amx_async_pin(A, w->room_id, m->eid, on, TAG_PIN);
            chat_say(w, g_strdup(tr(on ? MSG_PINNING : MSG_UNPINNING)));
        }
        break;
    case ID_P_DM: case ID_P_INFO: case ID_P_MENTION: case ID_P_COPYID: case ID_P_IGNORE: case ID_P_UNIGNORE:
    case ID_P_KICK: case ID_P_BAN: person_action(id, w); break;
    case ID_LOOK: {
        char *path, *argv[2] = { NULL, NULL };
        if (look_program(&path)) {
            argv[0] = path;
            g_spawn_async(NULL, argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL);
            g_free(path);
        }
        break;
    }
    }
}

/* -------------------------------------------------------------- network */

static void failed(const AmxMsg *m, int msg)
{
    char *t = fmt(tr(msg), m->error ? m->error : "");
    notice(active_window(), "Amatrix", t);
    g_free(t);
}

static void handle_result(const AmxMsg *m)
{
    ChatWin *w;
    char *t, *n;
    if (dialog_result(m)) return;
    switch (m->tag) {
    case TAG_LOGIN:
        if (m->status) {
            set_status(g_strdup(tr(MSG_LOGIN_FAILED)));
            show_login(m->error);
            return;
        }
        g_free(my_user);
        my_user = g_strdup(m->result);
        verified = m->verified;
        save_prefs();
        hide_dialogs();
        set_status(fmt(tr(MSG_CONNECTING_AS), my_user));
        amx_async_devices(A, TAG_MYDEV);
        break;
    case TAG_MYDEV: {                                 /* the core logs in as the Amiga client: our own name */
        int i;
        for (i = 0; !m->status && i < m->n; i++)
            if (m->devices[i].current && !g_strcmp0(m->devices[i].name, "Amatrix (Amiga)"))
                amx_async_device_rename(A, m->devices[i].device_id, "Amatrix (Linux)", TAG_NAMED);
        return;
    }
    case TAG_NAMED: return;
    case TAG_LOGOUT: {
        AmxMsg none;
        store_protected = 0;
        g_free(my_user); my_user = NULL;
        verified = 0;
        while (chats) close_chat(chats);
        memset(&none, 0, sizeof none);
        update_rooms(&none);
        logged_out();
        set_status(g_strdup(tr(MSG_LOGGED_OUT)));
        show_login(lx(LX_LOGGED_OUT));
        break;
    }
    case TAG_NEWCHAT: case TAG_NEWROOM: case TAG_JOIN:
        set_online();
        if (m->status) {
            t = clean(m->error ? m->error : tr(MSG_ERROR));
            notice(active_window(), "Amatrix", t);
            g_free(t);
            return;
        }
        g_free(pending_open);
        pending_open = g_strdup(m->result);
        if (room_by_id(pending_open) && !room_by_id(pending_open)->invited) {
            char *id = pending_open;
            pending_open = NULL;
            open_chat(id);
            g_free(id);
        }
        break;
    case TAG_ACCEPT:
        if (!m->status) break;
        g_free(pending_open); pending_open = NULL;
        t = clean(m->error ? m->error : tr(MSG_ERROR));
        notice(active_window(), "Amatrix", t);
        g_free(t);
        break;
    case TAG_INVITE: invite_done(m); set_online(); break;
    case TAG_SEND: send_done(m, 0); break;
    case TAG_FILE: send_done(m, 1); break;
    case TAG_LEAVE: if (m->status) failed(m, MSG_LEAVING_DID_NOT_WORK); set_online(); break;
    case TAG_THREAD: thread_done(m); break;
    case TAG_THUMB: media_thumb(m); break;
    case TAG_SAVE: media_saved(m); break;
    case TAG_HIST: history_done(m); break;
    case TAG_AVATAR: got_avatar(m); break;
    case TAG_PREVIEW: got_preview(m); break;
    case TAG_MEMB2: got_members2(m); break;
    case TAG_TAG: if (m->status) failed(m, MSG_THAT_DID_NOT_WORK_3); break;
    case TAG_POLLVOTE:
        if (m->status && m->result && (w = chat_by_room(m->result))) chat_say(w, fmt(tr(MSG_POLL_2), m->error ? m->error : ""));
        break;
    case TAG_REACT: if (m->status && (w = current_chat())) chat_say(w, fmt(tr(MSG_THAT_DID_NOT_WORK_2), m->error ? m->error : "")); break;
    case TAG_REPORT: case TAG_PIN: case TAG_FWD: case TAG_CMD: case TAG_WHOIS:
        if (!(w = current_chat())) break;
        if (m->status) chat_say(w, fmt(tr(m->tag == TAG_REPORT ? MSG_REPORTING_DID_NOT_WORK : MSG_THAT_DID_NOT_WORK_2),
                                       m->error ? m->error : ""));
        else if (m->tag == TAG_WHOIS) {
            n = clean(m->result ? m->result : tr(MSG_NO_NAME));
            chat_say(w, g_strconcat(n, m->result2 ? tr(MSG_WITH_PICTURE) : "", NULL));
            g_free(n);
        } else chat_say(w, g_strdup(lx(m->tag == TAG_REPORT ? LX_REPORTED : m->tag == TAG_FWD ? LX_FORWARDED : LX_DONE)));
        break;
    case TAG_PERSON:
        if (m->status) t = fmt(tr(MSG_PROFILE_NOT_LOADED), m->error ? m->error : "");
        else {
            n = clean(m->result ? m->result : "");
            t = fmt("\33b%s\33n\n%s\n%s", *n ? n : tr(MSG_NO_NAME), person_id ? person_id : "",
                    tr(m->result2 ? MSG_WITH_PROFILE_PICTURE : MSG_WITHOUT_PROFILE_PICTURE));
            g_free(n);
        }
        notice(active_window(), tr(MSG_PROFILE), t);
        g_free(t);
        break;
    }
}

static gboolean net_ready(gint fd, GIOCondition cond, gpointer data)
{
    AmxMsg *m;
    (void)fd; (void)cond; (void)data;
    while (A && (m = amx_async_get(A)) != NULL) {
        switch (m->type) {
        case AMX_MSG_EVENT:
            if (m->ev.lookup) lookup_event(&m->ev);
            else if (m->ev.type == AMX_EV_TYPING) typing_event(&m->ev);
            else if (m->ev.type == AMX_EV_RECEIPT) receipt_event(&m->ev);
            else { chat_event(&m->ev); notify_event(&m->ev); }
            break;
        case AMX_MSG_ROOMS:  update_rooms(m); break;
        case AMX_MSG_RESULT: handle_result(m); break;
        case AMX_MSG_STATE:
            if (m->online) { set_online(); first_sync_done = 1; }
            else set_status(fmt(tr(MSG_OFFLINE), m->error ? m->error : ""));
            break;
        }
        amx_async_msg_free(m);
    }
    flush_chats();
    if (A && my_user) send_read_markers();
    update_menus();
    return G_SOURCE_CONTINUE;
}

/* -------------------------------------------------------------- main window */

static void button_action(GtkWidget *b, gpointer id)
{
    (void)b;
    if (my_user) do_action(GPOINTER_TO_INT(id), current_chat(), win_main);
}

/* Lifting the finger (or the button) after a long press must not close the
 * menu it opened: a release without a press before it is not for the menu. */
static gboolean menu_pressed(GtkWidget *m, GdkEvent *e, gpointer d)
{
    (void)e; (void)d;
    g_object_set_data(G_OBJECT(m), "pressed", GINT_TO_POINTER(1));
    return FALSE;
}

static gboolean menu_released(GtkWidget *m, GdkEvent *e, gpointer d)
{
    (void)e; (void)d;
    return g_object_get_data(G_OBJECT(m), "pressed") == NULL;
}

/* a context menu for a right click or a long press */
void popup_menu(GtkWidget *menu, GtkGesture *g)
{
    if (GTK_IS_GESTURE_LONG_PRESS(g)) {
        g_signal_connect(menu, "button-press-event", G_CALLBACK(menu_pressed), NULL);
        g_signal_connect(menu, "button-release-event", G_CALLBACK(menu_released), NULL);
    }
    /* (a long press comes from a timer: no current event) */
    gtk_menu_popup_at_pointer(GTK_MENU(menu), gtk_gesture_get_last_event(g, gtk_gesture_get_last_updated_sequence(g)));
}

static void room_popup(GtkGesture *g, double y, GtkWidget *l)
{
    static const int ids[] = { ID_INFO, ID_MUTE, ID_FAV, ID_LOWPRIO, 0, ID_LEAVE, -1 };
    GtkListBoxRow *row = gtk_list_box_get_row_at_y(GTK_LIST_BOX(l), (int)y);
    if (!row) return;
    gtk_list_box_select_row(GTK_LIST_BOX(l), row);
    popup_menu(make_popup(ids, NULL, win_main), g);
}

static void room_long_press(GtkGesture *g, double x, double y, gpointer l)
{
    (void)x;
    gtk_gesture_set_state(g, GTK_EVENT_SEQUENCE_CLAIMED);
    room_popup(g, y, l);
}

static void room_right_press(GtkGesture *g, int n, double x, double y, gpointer l)
{
    (void)n; (void)x;
    room_popup(g, y, l);
}

static gboolean main_closed(GtkWidget *w, GdkEvent *e, gpointer d)
{
    (void)w; (void)e; (void)d;
    gtk_main_quit();
    return TRUE;                                      /* still needed while the chats close */
}

/* all menus at one button (a window of its own is no place for a wide bar) */
static void menu_button(GtkWidget *b, gpointer d)
{
    (void)d;
    update_menus();
    gtk_menu_popup_at_widget(GTK_MENU(main_popup), b, GDK_GRAVITY_NORTH_EAST, GDK_GRAVITY_SOUTH_EAST, NULL);
}

static gboolean menu_key(GtkWidget *b)                /* F10, the menu key */
{
    menu_button(b, NULL);
    return TRUE;
}

static void build_main(int hide)
{
    GtkWidget *box, *sc, *b;
    GtkGesture *g;
    win_main = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(win_main), "Amatrix");
    gtk_window_set_default_size(GTK_WINDOW(win_main), 420, 640);
    gtk_window_set_role(GTK_WINDOW(win_main), "rooms");
    g_signal_connect(win_main, "delete-event", G_CALLBACK(main_closed), NULL);
    window_to_tray(win_main);
    box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(win_main), box);
    window_keys(win_main);
    main_menu = g_new0(GtkWidget *, N_ID);
    main_popup = reg("menu", gtk_menu_new());
    fill_menus(main_popup, menus, G_N_ELEMENTS(menus), win_main, NULL, main_menu);

    grp_space = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    cyc_space = reg("space", gtk_combo_box_text_new());
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(cyc_space), tr(MSG_ALL_ROOMS));
    gtk_combo_box_set_active(GTK_COMBO_BOX(cyc_space), 0);
    gtk_widget_set_tooltip_text(cyc_space, tr(MSG_SHOW_ONLY_THE_ROOMS_OF));
    g_signal_connect(cyc_space, "changed", G_CALLBACK(refilter_rooms), NULL);
    gtk_box_pack_start(GTK_BOX(grp_space), cyc_space, TRUE, TRUE, 4);
    gtk_box_pack_start(GTK_BOX(box), grp_space, FALSE, FALSE, 4);
    str_filter = reg("filter", gtk_search_entry_new());
    gtk_widget_set_tooltip_text(str_filter, tr(MSG_FILTER_ROOMS_BY_NAME));
    gtk_entry_set_placeholder_text(GTK_ENTRY(str_filter), tr(MSG_FILTER_ROOMS_BY_NAME));
    g_object_set(str_filter, "margin", 4, NULL);
    g_signal_connect(str_filter, "changed", G_CALLBACK(refilter_rooms), NULL);
    gtk_box_pack_start(GTK_BOX(box), str_filter, FALSE, FALSE, 0);

    sc = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    lst_rooms = gtk_list_box_new();
    gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(lst_rooms), TRUE);
    gtk_list_box_set_sort_func(GTK_LIST_BOX(lst_rooms), room_sort, NULL, NULL);
    gtk_list_box_set_filter_func(GTK_LIST_BOX(lst_rooms), room_filter, NULL, NULL);
    g_signal_connect(lst_rooms, "row-activated", G_CALLBACK(room_row_activated), NULL);
    g_signal_connect(lst_rooms, "row-selected", G_CALLBACK(update_menus), NULL);
    g = gtk_gesture_long_press_new(lst_rooms);
    gtk_event_controller_set_propagation_phase(GTK_EVENT_CONTROLLER(g), GTK_PHASE_CAPTURE);
    g_signal_connect(g, "pressed", G_CALLBACK(room_long_press), lst_rooms);
    g = gtk_gesture_multi_press_new(lst_rooms);
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(g), GDK_BUTTON_SECONDARY);
    g_signal_connect(g, "pressed", G_CALLBACK(room_right_press), lst_rooms);
    gtk_container_add(GTK_CONTAINER(sc), lst_rooms);
    gtk_box_pack_start(GTK_BOX(box), sc, TRUE, TRUE, 0);

    b = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_box_set_homogeneous(GTK_BOX(b), TRUE);
    g_object_set(b, "margin", 4, NULL);
    {
        char *t1 = plain(tr(MSG_NEW_CHAT_2), 0), *t2 = plain(tr(MSG_NEW_ROOM_2), 0);
        GtkWidget *c = reg("main.newchat", icon_button("newchat", t1)), *r = reg("main.newroom", icon_button("newroom", t2)),
                  *m = reg("main.menu", icon_button("menu", lx(LX_MENU)));
        GtkAccelGroup *ag = gtk_accel_group_new();
        g_free(t1); g_free(t2);
        g_signal_connect(m, "clicked", G_CALLBACK(menu_button), NULL);
        gtk_accel_group_connect(ag, GDK_KEY_F10, 0, 0, g_cclosure_new_swap(G_CALLBACK(menu_key), m, NULL));
        gtk_accel_group_connect(ag, GDK_KEY_Menu, 0, 0, g_cclosure_new_swap(G_CALLBACK(menu_key), m, NULL));
        gtk_window_add_accel_group(GTK_WINDOW(win_main), ag);
        g_object_unref(ag);
        g_signal_connect(c, "clicked", G_CALLBACK(button_action), GINT_TO_POINTER(ID_NEWCHAT));
        g_signal_connect(r, "clicked", G_CALLBACK(button_action), GINT_TO_POINTER(ID_NEWROOM));
        gtk_box_pack_start(GTK_BOX(b), c, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(b), r, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(b), m, TRUE, TRUE, 0);
        hold_for_names(b);
    }
    gtk_box_pack_start(GTK_BOX(box), b, FALSE, FALSE, 0);
    txt_status = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(txt_status), 0);
    gtk_label_set_ellipsize(GTK_LABEL(txt_status), PANGO_ELLIPSIZE_END);
    g_object_set(txt_status, "margin", 6, "margin-top", 0, NULL);
    gtk_box_pack_start(GTK_BOX(box), txt_status, FALSE, FALSE, 0);
    room_rows = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    avatars = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, unref_pix);
    if (small_screen()) gtk_window_maximize(GTK_WINDOW(win_main));
    gtk_widget_show_all(box);
    gtk_widget_hide(grp_space);
    gtk_widget_grab_focus(lst_rooms);                 /* not the filter: no on-screen keyboard at the start */
    show_unread_total();
    if (opt_iconified || hide) iconify();
    gtk_widget_show(win_main);
}

/* sizes for fingers only; colours, frames and fonts stay the theme's */
static void finger_css(void)
{
    static const char css[] =
        ".amx-room { min-height: 56px; padding: 4px 10px; }\n"
        ".amx-msg { padding: 5px 8px; }\n"
        ".amx-sep { padding: 6px 8px; }\n"
        "button.amx-finger, .amx-dlg entry, entry.amx-finger, .amx-dlg combobox button { min-height: 42px; }\n"
        "button.amx-tool { min-height: 42px; min-width: 42px; padding: 0 4px; }\n"
        "toolbar button { min-width: 38px; }\n"
        ".amx-dlg checkbutton { min-height: 38px; }\n"
        ".amx-dlg notebook tab { min-height: 38px; }\n"
        "button.amx-chip { min-height: 32px; padding: 0 8px; }\n"
        "menubar > menuitem { min-height: 36px; padding-left: 10px; padding-right: 10px; }\n"
        "menu menuitem { min-height: 38px; }\n";
    GtkCssProvider *p = gtk_css_provider_new();
    gtk_css_provider_load_from_data(p, css, -1, NULL);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(p);
}

/* one Amatrix per user: two would write the same store.  The lock file holds
 * the process ID; a second start brings the first one's window to the front. */
static int already_running(void)
{
    static int fd = -1;
    char *path = g_build_filename(dir_data, ".lock", NULL), b[32] = "";
    int other = 0;
    g_mkdir_with_parents(dir_data, 0700);
    if ((fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600)) >= 0) {
        if (flock(fd, LOCK_EX | LOCK_NB)) {
            if (read(fd, b, sizeof b - 1) > 0 && atoi(b) > 1) kill(atoi(b), SIGUSR1);
            other = 1;
        } else {
            g_snprintf(b, sizeof b, "%d\n", (int)getpid());
            if (ftruncate(fd, 0) || write(fd, b, strlen(b)) < 0) other = 0;
        }
    }
    g_free(path);
    return other;
}

static gboolean show_signal(gpointer d)
{
    (void)d;
    tray_show();
    return G_SOURCE_CONTINUE;
}

static gboolean stop_signal(gpointer d)               /* the session ends: drafts and store are saved */
{
    (void)d;
    gtk_main_quit();
    return G_SOURCE_REMOVE;
}

int main(int argc, char **argv)
{
    char *server = NULL, *user = NULL, *password = NULL;
    gboolean hide = FALSE, version = FALSE;
    GOptionEntry opts[] = {
        { "server", 's', 0, G_OPTION_ARG_STRING, &server, "homeserver (https://...)", "URL" },
        { "user", 'u', 0, G_OPTION_ARG_STRING, &user, "user name", "NAME" },
        { "password", 'p', 0, G_OPTION_ARG_STRING, &password, "password (only for the first login)", "TEXT" },
        { "hide", 0, 0, G_OPTION_ARG_NONE, &hide, "start iconified", NULL },
        { "version", 'v', 0, G_OPTION_ARG_NONE, &version, "show the version", NULL },
        { NULL, 0, 0, 0, NULL, NULL, NULL } };
    GError *err = NULL;
    setlocale(LC_ALL, "");
    g_set_prgname("amatrix-gtk");
    emoji_font();
    if (!gtk_init_with_args(&argc, &argv, NULL, opts, NULL, &err)) {
        fprintf(stderr, "amatrix-gtk: %s\n", err ? err->message : "no display");
        return 1;
    }
    if (version) { printf("Amatrix %s\n", amx_gtk_version); return 0; }
    /* the core writes numbers for the server with printf: "0.5" also where
     * the language says "0,5" (dates and texts stay in the user's language) */
    setlocale(LC_NUMERIC, "C");
    init_language();
    muted = g_ptr_array_new_with_free_func(g_free);
    drafts = g_ptr_array_new_with_free_func(free_draft);
    dir_config = g_build_filename(g_get_user_config_dir(), "amatrix", NULL);
    dir_data = g_build_filename(g_get_user_data_dir(), "amatrix", NULL);
    if (already_running()) return 0;
    finger_css();
    load_prefs();
    if (server) { g_free(cfg_server); cfg_server = server; }
    if (user) { g_free(cfg_user); cfg_user = user; }
    desktop_init();
    build_main(hide);
    build_dialogs();
    test_init();
    g_unix_signal_add(SIGUSR1, show_signal, NULL);
    g_unix_signal_add(SIGTERM, stop_signal, NULL);
    g_unix_signal_add(SIGINT, stop_signal, NULL);
    if (cfg_server && cfg_user) do_login(cfg_server, cfg_user, password);
    else { set_status(g_strdup(tr(MSG_NOT_LOGGED_IN_2))); show_login(NULL); }
    update_menus();
    gtk_main();
    while (chats) close_chat(chats);                  /* before A goes: they may still use it */
    if (net_watch) g_source_remove(net_watch);
    if (A) amx_async_free(A);
    A = NULL;
    desktop_cleanup();
    return 0;
}
