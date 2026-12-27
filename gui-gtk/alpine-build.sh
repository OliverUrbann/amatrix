#!/bin/sh
# Build amatrix-gtk inside an Alpine container (CI: .github/workflows/linux-gtk.yml)
# and check that it starts: the login window opens, the test socket answers.
# Result: dist/amatrix-gtk-alpine<version>-<arch>.tar.gz
set -eux
apk add --no-cache build-base pkgconf gtk+3.0-dev openssl-dev python3 linux-headers \
    xvfb-run font-dejavu font-noto-emoji adwaita-icon-theme shared-mime-info file tar
make -j"$(nproc)" TARGET=native gtk
strip build/native/gtk/amatrix-gtk
file build/native/gtk/amatrix-gtk
export HOME=/tmp/amx-home AMATRIX_TEST=/tmp/amx-home/ctl.sock LANG=de_DE.UTF-8
mkdir -p "$HOME"
xvfb-run -a -s "-screen 0 800x1280x24" python3 tests/gtk/smoke.py build/native/gtk/amatrix-gtk
arch=$(uname -m)
rm -rf dist && mkdir -p dist/amatrix-gtk
cp build/native/gtk/amatrix-gtk build/native/gtk/amatrix-*.png gui-gtk/amatrix.desktop gui-gtk/install.sh gui-gtk/README.md dist/amatrix-gtk/
font=$(apk info -L font-noto-emoji | grep NotoColorEmoji.ttf)
cp "/$font" gui-gtk/NotoColorEmoji-LICENSE.txt dist/amatrix-gtk/
echo "Alpine $(cat /etc/alpine-release) $arch" > dist/amatrix-gtk/BUILT-ON
# fixed name: the download address of the gtk-nightly pre-release stays the same
out="dist/amatrix-gtk-alpine-$arch.tar.gz"
tar -C dist --owner=0 --group=0 -czf "$out" amatrix-gtk
HOME=/tmp/amx-inst sh dist/amatrix-gtk/install.sh && test -x /tmp/amx-inst/.local/bin/amatrix-gtk
# without the system's emoji font: the installed program finds its own
apk del font-noto-emoji
rm -f "$AMATRIX_TEST"
xvfb-run -a -s "-screen 0 800x1280x24" python3 tests/gtk/smoke.py /tmp/amx-inst/.local/bin/amatrix-gtk --emoji
# only these files go in (no config, no store, no keys)
test "$(tar tzf "$out" | LC_ALL=C sort | tr '\n' ' ')" = "amatrix-gtk/ amatrix-gtk/BUILT-ON amatrix-gtk/NotoColorEmoji-LICENSE.txt amatrix-gtk/NotoColorEmoji.ttf amatrix-gtk/README.md amatrix-gtk/amatrix-128.png amatrix-gtk/amatrix-256.png amatrix-gtk/amatrix-48.png amatrix-gtk/amatrix-gtk amatrix-gtk/amatrix.desktop amatrix-gtk/install.sh "
(cd dist && sha256sum "$(basename "$out")" > "$(basename "$out").sha256" && cat ./*.sha256)
