#!/usr/bin/env python3
"""The Amiga catalog texts for the GTK client, as one C file.

  gtk_strings.py catalogs/amatrix.cd catalogs/ out/strings.c

amatrix.cd (English, built in) and every catalogs/<language>.ct become
arrays of UTF-8 strings indexed by the MSG_ numbers of gui/amatrix_strings.h,
so both clients share one set of texts.  A missing translation is NULL (the
English text is used).  The MUI codes (\\33b etc.) stay in: the GTK client
turns them into Pango markup or removes them.
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from catalog import read_cd, read_ct  # noqa: E402

# catalog language name -> language code (LANG / LC_MESSAGES)
CODES = {'deutsch': 'de', 'espanol': 'es', 'francais': 'fr', 'italiano': 'it',
         'nederlands': 'nl', 'svenska': 'sv'}


def utf8(text):
    """the .cd's \\xNN are ISO-8859-1 characters: as UTF-8"""
    return re.sub(r'\\x([0-9a-fA-F]{2})', lambda m: chr(int(m.group(1), 16)), text)


def lit(text):
    text = utf8(text)
    # the texts are C-escaped already; "" between pieces keeps a \xNN from
    # running into following hex digits
    return '"' + text.replace('\\x', '""\\x') + '"' if '\\x' in text else '"' + text + '"'


def main():
    cd_path, ct_dir, out = sys.argv[1:4]
    cd = read_cd(cd_path)
    size = max(n for _, n, _ in cd) + 1
    langs = []
    with open(out, 'w', encoding='utf-8') as f:
        f.write('/* made by tools/gtk_strings.py from the catalogs - do not edit */\n#include <stddef.h>\n\n')
        en = [None] * size
        for name, n, text in cd:
            en[n] = text
        f.write('static const char *const s_en[%d] = {\n' % size)
        for t in en:
            f.write('    %s,\n' % (lit(t) if t is not None else 'NULL'))
        f.write('};\n\n')
        for fn in sorted(os.listdir(ct_dir)):
            if not fn.endswith('.ct'):
                continue
            lang = fn[:-3]
            code = CODES.get(lang)
            if not code:
                continue
            tr, _, _ = read_ct(os.path.join(ct_dir, fn))
            f.write('static const char *const s_%s[%d] = {\n' % (code, size))
            arr = [None] * size
            for name, n, _ in cd:
                if name in tr:
                    arr[n] = tr[name]
            for t in arr:
                f.write('    %s,\n' % (lit(t) if t is not None else 'NULL'))
            f.write('};\n\n')
            langs.append(code)
        f.write('const int amx_n_strings = %d;\n' % size)
        f.write('const char *const *amx_strings_en = s_en;\n\n')
        f.write('/* the table for a language code ("de"), NULL if none */\n')
        f.write('const char *const *amx_strings_for(const char *code)\n{\n')
        for c in langs:
            f.write('    if (code[0] == \'%s\' && code[1] == \'%s\') return s_%s;\n' % (c[0], c[1], c))
        f.write('    return NULL;\n}\n')


if __name__ == '__main__':
    main()
