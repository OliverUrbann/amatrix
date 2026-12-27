# Amatrix for Linux (GTK 3)

The same user interface as the Amiga version (`gui/amatrix.c`), with GTK 3 widgets
and the same core (`core/`, unchanged). Made for a tablet: large rows and buttons,
and on small screens (width ≤ 1024) every window fills the work area. It uses plain
GTK widgets, so desktop themes (retro ones, too) apply.

It does what the Amiga version does:

- **Rooms:** list with pictures, unread counts and the newest message; filter, spaces,
  favourites, low priority; new chats and rooms, public room directory with preview,
  invitations, knocking, room settings, members and roles, replaced rooms
- **Chats:** each in its own window; end-to-end encryption, replies, edits and their
  history, deleting, reactions, threads, mentions, Markdown, emoji codes, polls,
  pictures and files, voice messages (opened with your player), link previews, pins,
  forwarding, quoting, read receipts, typing notices, drafts, `/commands` (`/help`),
  jumping to a date, export as HTML
- **Account:** profile, sessions, password, security key and key backup, passphrase
  for the local data, search (encrypted rooms too), keywords, ignored users
- **Desktop:** notifications (a tap opens the chat), links and attachments open in the
  desktop's programs, drag and drop of files; *Iconify* leaves only an icon in the
  panel's tray (the Amiga's AppIcon), with a badge for unread messages: a tap brings
  the windows back. A window minimized with its own button goes there, too

The room list has all menus at its menu button (or F10); a chat window shows only those
about its room. The keys (Ctrl+N new chat, Ctrl+D search ...) work in every window.

The buttons take the icons of the desktop's theme if it has one for each button of the
row whose name means exactly the same (the list is in `desktop.c`), else all of them are
our own (`icons.c`). Holding a button shows its
name.

A long press (or the right mouse button) on a room or a message opens its menu.

It is young: a development build, tested mostly in a virtual display. Please report
what does not work.

## Installing the ready-made build

For Alpine Linux (aarch64, musl), from the pre-release
[`gtk-nightly`](https://github.com/OliverUrbann/amatrix/releases/tag/gtk-nightly):

    apk add gtk+3.0 openssl font-noto-emoji      # as root, once
    tar xzf amatrix-gtk-alpine-aarch64.tar.gz
    ./amatrix-gtk/install.sh                     # to ~/.local, with a menu entry

or just start `./amatrix-gtk/amatrix-gtk`. Without an emoji font, emoji show as empty
boxes. Notifications need a notification service (Xfce: `xfce4-notifyd`).

## Building

    make TARGET=native gtk          # -> build/native/gtk/amatrix-gtk
    make TARGET=native install-gtk  # to /usr/local (PREFIX, DESTDIR)

Needs a C compiler, `pkg-config`, GTK 3, OpenSSL and Python 3 (which generates texts
and icons from the Amiga version's sources). Alpine:
`apk add build-base pkgconf gtk+3.0-dev openssl-dev python3`. Debian/Ubuntu:
`apt install build-essential pkg-config libgtk-3-dev libssl-dev python3`.

The builds for Alpine come from GitHub Actions (`.github/workflows/linux-gtk.yml`,
`gui-gtk/alpine-build.sh`).

## Using

Settings are kept in `~/.config/amatrix/Amatrix.prefs`, keys and session in
`~/.local/share/amatrix/Amatrix-<hash>/` (the same layout as on the Amiga). The
language follows `LANG` (the Amiga catalogs: de, en, es, fr, it, nl, sv).
Started a second time, it brings the running program's window to the front.

On-screen keyboard (onboard): under *Preferences → Window* switch on docking and
"shrink work area". The windows then get smaller above the keyboard and the input
line stays visible.

## Testing

    tests/gtk/run_gtk.py [-v] [--part shared|own] [--target asan]

Runs invisibly under Xvfb (800x1280, xfwm4) against a private Synapse, with a
stand-in for the notification service and a tray (`stalonetray`). *shared* is the scenario of the Amiga GUI
test (`tests/gui/run_gui.py`), check for check: the test socket
(`AMATRIX_TEST=<path>`, active only then) takes the commands of the Amiga client's
ARexx port. *own* tests what is different here: small screen, on-screen keyboard,
scrolling, dialogs, mouse, notifications, idle CPU. Needs `xvfb`, `xfwm4`, `xdotool`,
`imagemagick`, `dbus` and PyGObject. Screenshots end up in `build/native/gtk-shots/`.
