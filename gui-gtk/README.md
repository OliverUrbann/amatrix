# Amatrix for Linux (GTK 3)

The same user interface as the Amiga version (`gui/amatrix.c`), with GTK 3 widgets
and the same core (`core/`, unchanged). Made for a tablet: large rows and buttons,
and on small screens (width ≤ 1024) every window fills the work area.

Unfinished: login, room list, reading and writing chats work; replies, edits,
reactions, images, files and notifications are still missing.

## Building

    make TARGET=native gtk          # -> build/native/gtk/amatrix-gtk

Needs a C compiler, `pkg-config`, GTK 3, OpenSSL and Python 3 (which generates the
texts from the catalogs). Alpine: `apk add build-base pkgconf gtk+3.0-dev openssl-dev python3`.
Debian/Ubuntu: `apt install build-essential pkg-config libgtk-3-dev libssl-dev python3`.

Ready-made builds for Alpine Linux (aarch64, musl) come from GitHub Actions
(`.github/workflows/linux-gtk.yml`, `gui-gtk/alpine-build.sh`) as the pre-release
`gtk-nightly`.

## Using

Settings are kept in `~/.config/amatrix/Amatrix.prefs` (server, user), keys and session
in `~/.local/share/amatrix/Amatrix-<hash>/` (the same layout as on the Amiga).
The language follows `LANG` (the Amiga catalogs: de, en, es, fr, it, nl, sv).

On-screen keyboard (onboard): under *Preferences → Window* switch on docking and
"shrink work area". The windows then get smaller above the keyboard and the input
line stays visible.

## Testing

    tests/gtk/run_gtk.py [-v] [--keyboard] [--target asan]

Runs invisibly under Xvfb (800x1280, xfwm4) against a private Synapse. The checks go
through the test socket (`AMATRIX_TEST=<path>`, active only then); screenshots end up
in `build/native/gtk-shots/`.
