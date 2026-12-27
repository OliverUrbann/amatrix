#!/bin/sh
# Installs amatrix-gtk for the current user (no root needed): the program,
# a menu entry and its icon.  "install.sh remove" takes them away again
# (settings and messages stay: ~/.config/amatrix, ~/.local/share/amatrix).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
data=${XDG_DATA_HOME:-$HOME/.local/share}
bin=$HOME/.local/bin
app=$data/applications/amatrix.desktop
icon=$data/icons/hicolor/96x96/apps/amatrix.png
font=$HOME/.local/share/amatrix/NotoColorEmoji.ttf   # where the program looks: ../share/amatrix
if [ "${1:-}" = remove ]; then
    rm -f "$bin/amatrix-gtk" "$app" "$icon" "$font"
    echo "removed"
    exit 0
fi
mkdir -p "$bin" "$(dirname "$app")" "$(dirname "$icon")" "$(dirname "$font")"
# a new file, not written over the old one: it may be running
cp "$here/amatrix-gtk" "$bin/amatrix-gtk.new"
chmod 755 "$bin/amatrix-gtk.new"
mv "$bin/amatrix-gtk.new" "$bin/amatrix-gtk"
cp "$here/amatrix.png" "$icon"
cp "$here/NotoColorEmoji.ttf" "$font"
sed "s|^Exec=.*|Exec=\"$bin/amatrix-gtk\"|" "$here/amatrix.desktop" > "$app"
echo "installed: $bin/amatrix-gtk (menu: Internet > Amatrix)"
