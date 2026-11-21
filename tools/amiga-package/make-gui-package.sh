#!/bin/bash
# Builds the Aminet upload pair build/amiga/Amatrix.lha + Amatrix.readme:
# the MUI client Amatrix with its icons, the language catalogs and
# Amatrix.readme (English + German, Aminet header, pure ASCII), the AmigaGuide
# manuals Amatrix.guide / Amatrix.de.guide (from guide/*.txt, ISO-8859-1).
# TARGET=mos / TARGET=os4: the same for MorphOS / AmigaOS 4 (build/<t>/Amatrix.lha,
# the readme header with that architecture).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
top=$here/../..
t=${TARGET:-amiga}
case $t in
    amiga) arch="m68k-amigaos >= 3.0.0"; req="MUI 5 (NList, BetterString), AmiSSL 5, TCP/IP stack, 68020+" ;;
    mos)   arch="ppc-morphos >= 3.0"; req="MorphOS 3 with NList, BetterString, TextEditor" ;;
    os4)   arch="ppc-amigaos >= 4.1"; req="MUI 5 (NList, BetterString), AmiSSL 5, TCP/IP stack" ;;
    *) echo "TARGET: amiga, mos or os4" >&2; exit 1 ;;
esac
make -C "$top" -j4 TARGET=$t gui >/dev/null
tmp=$(mktemp -d); mkdir "$tmp/Amatrix"
cp "$top/build/$t/gui/Amatrix" "$tmp/Amatrix/"
python3 "$here/make-icon.py" "$tmp/Amatrix/Amatrix.info" 65536
mkdir -p "$tmp/Amatrix/Icons"
for c in "$top"/build/$t/catalogs/*/amatrix.catalog; do          # languages (English is built in)
    f=$(basename "$(dirname "$c")")
    l=$(sed -n 's/^## language *//p' "$top/catalogs/$f.ct" | iconv -f utf-8 -t latin1)   # AmigaOS name, e.g. fran\347ais
    mkdir -p "$tmp/Amatrix/Catalogs/$l"; cp "$c" "$tmp/Amatrix/Catalogs/$l/"
done
python3 "$here/make-icon.py" "$tmp/Amatrix/Icons/Amatrix-neu.info" 65536 new   # AppIcon: unread
if LC_ALL=C grep -n '[^ -~]' "$here/Amatrix.readme.txt"; then   # pure ASCII: readable in every editor and on the web
    echo "Amatrix.readme.txt: only ASCII please (ae, oe, ue, ss)" >&2; exit 1
fi
sed -e "s|^Architecture: .*|Architecture: $arch|" -e "s|^Requires: .*|Requires:     $req|" \
    "$here/Amatrix.readme.txt" > "$tmp/Amatrix/Amatrix.readme"
python3 "$here/make-icon.py" "$tmp/Amatrix/Amatrix.readme.info" 4096 text     # text icon, opens in MultiView
python3 "$here/mkguide.py" en "$tmp/Amatrix/Amatrix.guide" >/dev/null           # AmigaGuide manual (en, de)
python3 "$here/mkguide.py" de "$tmp/Amatrix/Amatrix.de.guide" >/dev/null
for g in Amatrix.guide Amatrix.de.guide; do python3 "$here/make-icon.py" "$tmp/Amatrix/$g.info" 4096 guide; done
python3 "$here/make-icon.py" "$tmp/Amatrix.info" 4096 drawer                  # the drawer itself
# Aminet: Short <= 40 characters, lines <= 78
short=$(sed -n 's/^Short: *//p' "$here/Amatrix.readme.txt")
[ ${#short} -le 40 ] || { echo "Short is ${#short} characters (max 40)"; exit 1; }
awk 'length>78{print FILENAME": line "NR" too long"; bad=1} END{exit bad}' "$tmp/Amatrix/Amatrix.readme"
out="$top/build/$t/Amatrix.lha"
rm -f "$out" "$top/build/$t/amatrix-gui.lha"
(cd "$tmp" && /opt/amiga/bin/lha aq --system-kanji-code=latin1 --archive-kanji-code=latin1 "$out" Amatrix Amatrix.info >/dev/null)
cp "$tmp/Amatrix/Amatrix.readme" "$top/build/$t/Amatrix.readme"
rm -rf "$tmp"; ls -la "$out" "$top/build/$t/Amatrix.readme"
