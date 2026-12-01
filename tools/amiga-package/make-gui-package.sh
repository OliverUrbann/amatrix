#!/bin/bash
# Builds the Aminet upload pair build/Amatrix.lha + Amatrix.readme: one
# drawer for all systems with Amatrix_OS3 (68k), Amatrix_OS4 and
# Amatrix_MorphOS, each with its icon, the language catalogs and
# Amatrix.readme (English + German, Aminet header, pure ASCII), the AmigaGuide
# manuals Amatrix.guide / Amatrix.de.guide (from guide/*.txt, ISO-8859-1).
# TARGET=amiga / mos / os4: a package for one system only, its program named
# "Amatrix" (build/<t>/Amatrix.lha, the readme header with that architecture).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
top=$here/../..
t=${TARGET:-all}
case $t in
    all)   arch=; req=; progs="amiga:Amatrix_OS3 os4:Amatrix_OS4 mos:Amatrix_MorphOS"; outdir=build ;;
    amiga) arch="m68k-amigaos >= 3.0.0"; req="MUI 5 (NList, BetterString), AmiSSL 5, TCP/IP stack, 68020+"; progs="amiga:Amatrix"; outdir=build/amiga ;;
    mos)   arch="ppc-morphos >= 3.0"; req="MorphOS 3 with NList, BetterString, TextEditor"; progs="mos:Amatrix"; outdir=build/mos ;;
    os4)   arch="ppc-amigaos >= 4.1"; req="MUI 5 (NList, BetterString), AmiSSL 5, TCP/IP stack"; progs="os4:Amatrix"; outdir=build/os4 ;;
    *) echo "TARGET: all (default), amiga, mos or os4" >&2; exit 1 ;;
esac
tmp=$(mktemp -d); mkdir "$tmp/Amatrix"
for p in $progs; do                                              # the program(s), each with its icon
    pt=${p%%:*}; name=${p#*:}
    make -C "$top" -j4 TARGET=$pt gui >/dev/null
    cp "$top/build/$pt/gui/Amatrix" "$tmp/Amatrix/$name"
    python3 "$here/make-icon.py" "$tmp/Amatrix/$name.info" 65536
done
ct=${progs%%:*}                                                  # catalogs: the same for every system
mkdir -p "$tmp/Amatrix/Icons"
for c in "$top"/build/$ct/catalogs/*/amatrix.catalog; do          # languages (English is built in)
    f=$(basename "$(dirname "$c")")
    l=$(sed -n 's/^## language *//p' "$top/catalogs/$f.ct" | iconv -f utf-8 -t latin1)   # AmigaOS name, e.g. fran\347ais
    mkdir -p "$tmp/Amatrix/Catalogs/$l"; cp "$c" "$tmp/Amatrix/Catalogs/$l/"
done
python3 "$here/make-icon.py" "$tmp/Amatrix/Icons/Amatrix-neu.info" 65536 new   # AppIcon: unread
if LC_ALL=C grep -n '[^ -~]' "$here/Amatrix.readme.txt"; then   # pure ASCII: readable in every editor and on the web
    echo "Amatrix.readme.txt: only ASCII please (ae, oe, ue, ss)" >&2; exit 1
fi
if [ -n "$arch" ]; then                                         # one system: its header lines
    sed -e "s|^Architecture: .*|Architecture: $arch|" -e "s|^Requires: .*|Requires:     $req|" \
        "$here/Amatrix.readme.txt" > "$tmp/Amatrix/Amatrix.readme"
else
    cp "$here/Amatrix.readme.txt" "$tmp/Amatrix/Amatrix.readme"
fi
python3 "$here/make-icon.py" "$tmp/Amatrix/Amatrix.readme.info" 4096 text     # text icon, opens in MultiView
python3 "$here/mkguide.py" en "$tmp/Amatrix/Amatrix.guide" >/dev/null           # AmigaGuide manual (en, de)
python3 "$here/mkguide.py" de "$tmp/Amatrix/Amatrix.de.guide" >/dev/null
for g in Amatrix.guide Amatrix.de.guide; do python3 "$here/make-icon.py" "$tmp/Amatrix/$g.info" 4096 guide; done
python3 "$here/make-icon.py" "$tmp/Amatrix.info" 4096 drawer                  # the drawer itself
# Aminet: Short <= 40 characters, lines <= 78
short=$(sed -n 's/^Short: *//p' "$here/Amatrix.readme.txt")
[ ${#short} -le 40 ] || { echo "Short is ${#short} characters (max 40)"; exit 1; }
awk 'length>78{print FILENAME": line "NR" too long"; bad=1} END{exit bad}' "$tmp/Amatrix/Amatrix.readme"
out="$top/$outdir/Amatrix.lha"
mkdir -p "$top/$outdir"; rm -f "$out" "$top/$outdir/amatrix-gui.lha"
(cd "$tmp" && /opt/amiga/bin/lha aq --system-kanji-code=latin1 --archive-kanji-code=latin1 "$out" Amatrix Amatrix.info >/dev/null)
cp "$tmp/Amatrix/Amatrix.readme" "$top/$outdir/Amatrix.readme"
rm -rf "$tmp"; ls -la "$out" "$top/$outdir/Amatrix.readme"
