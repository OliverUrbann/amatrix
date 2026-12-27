#!/bin/sh
# Installs amatrix-gtk for the current user (no root needed): the program,
# a menu entry and its icon.  "install.sh remove" takes them away again
# (settings and messages stay: ~/.config/amatrix, ~/.local/share/amatrix).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
data=${XDG_DATA_HOME:-$HOME/.local/share}
bin=$HOME/.local/bin
app=$data/applications/amatrix.desktop
icons=$data/icons/hicolor
font=$HOME/.local/share/amatrix/NotoColorEmoji.ttf   # where the program looks: ../share/amatrix
if [ "${1:-}" = remove ]; then
    rm -f "$bin/amatrix-gtk" "$app" "$icons"/*x*/apps/amatrix.png "$font"
    echo "removed"
    exit 0
fi
mkdir -p "$bin" "$(dirname "$app")" "$(dirname "$font")"
# a new file, not written over the old one: it may be running
cp "$here/amatrix-gtk" "$bin/amatrix-gtk.new"
chmod 755 "$bin/amatrix-gtk.new"
mv "$bin/amatrix-gtk.new" "$bin/amatrix-gtk"
rm -f "$icons/96x96/apps/amatrix.png"                 # (of earlier versions)
for n in 48 128 256; do
    mkdir -p "$icons/${n}x$n/apps"
    cp "$here/amatrix-$n.png" "$icons/${n}x$n/apps/amatrix.png"
done
touch "$icons"                                        # an icon cache there is out of date now
cp "$here/NotoColorEmoji.ttf" "$font"
sed "s|^Exec=.*|Exec=\"$bin/amatrix-gtk\"|; s|^Icon=.*|Icon=$icons/128x128/apps/amatrix.png|" "$here/amatrix.desktop" > "$app"
echo "installed: $bin/amatrix-gtk (menu: Internet > Amatrix)"
