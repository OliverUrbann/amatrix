#!/bin/sh
# Build amatrix-gtk inside an Alpine container (CI: .github/workflows/linux-gtk.yml)
# and check that it starts: the login window opens, the test socket answers.
# Result: dist/amatrix-gtk-alpine<version>-<arch>.tar.gz
set -eux
apk add --no-cache build-base pkgconf gtk+3.0-dev openssl-dev python3 linux-headers \
    xvfb-run font-dejavu adwaita-icon-theme file
make -j"$(nproc)" TARGET=native gtk
strip build/native/gtk/amatrix-gtk
file build/native/gtk/amatrix-gtk
export HOME=/tmp/amx-home AMATRIX_TEST=/tmp/amx-home/ctl.sock LANG=de_DE.UTF-8
mkdir -p "$HOME"
xvfb-run -a -s "-screen 0 800x1280x24" python3 tests/gtk/smoke.py build/native/gtk/amatrix-gtk
ver=$(cut -d. -f1,2 /etc/alpine-release)
arch=$(uname -m)
rm -rf dist && mkdir -p dist/amatrix-gtk
cp build/native/gtk/amatrix-gtk gui-gtk/README.md dist/amatrix-gtk/
echo "Alpine $(cat /etc/alpine-release) $arch" > dist/amatrix-gtk/BUILT-ON
tar -C dist -czf "dist/amatrix-gtk-alpine$ver-$arch.tar.gz" amatrix-gtk
