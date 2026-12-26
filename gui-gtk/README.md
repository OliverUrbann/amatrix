# Amatrix für Linux (GTK 3)

Dieselbe Oberfläche wie die Amiga-Version (`gui/amatrix.c`), mit GTK-3-Bedienelementen
und demselben Kern (`core/`, unverändert). Gedacht für ein Tablet: große Zeilen und
Knöpfe, jedes Fenster füllt auf kleinen Bildschirmen (Breite ≤ 1024) den Arbeitsbereich.

## Bauen

    make TARGET=native gtk          # -> build/native/gtk/amatrix-gtk

Nötig: C-Compiler, `pkg-config`, GTK 3, OpenSSL, Python 3 (erzeugt die Texte aus den
Katalogen). Alpine: `apk add build-base pkgconf gtk+3.0-dev openssl-dev python3`.
Debian/Ubuntu: `apt install build-essential pkg-config libgtk-3-dev libssl-dev python3`.

## Benutzen

Daten liegen in `~/.config/amatrix/Amatrix.prefs` (Server, Benutzer) und
`~/.local/share/amatrix/Amatrix-<hash>/` (Schlüssel und Sitzung, wie auf dem Amiga).
Die Sprache kommt aus `LANG` (die Amiga-Kataloge: de, en, es, fr, it, nl, sv).

Bildschirmtastatur (onboard): unter *Einstellungen → Fenster* „Andocken“ und
„Arbeitsbereich verkleinern“ einschalten. Dann werden die Fenster über der Tastatur
kleiner, und die Eingabezeile bleibt sichtbar.

## Test

    tests/gtk/run_gtk.py [-v] [--keyboard] [--target asan]

Unsichtbar unter Xvfb (800x1280, xfwm4) gegen ein privates Synapse; Prüfungen über den
Test-Socket (`AMATRIX_TEST=<Pfad>`, nur dann aktiv), Bildschirmfotos in
`build/native/gtk-shots/`.
