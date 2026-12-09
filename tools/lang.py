#!/usr/bin/env python3
"""Checks the language files against the texts in the source (core/Text.h).

    python tools/lang.py            report per language: missing, unused, broken placeholders, foreign characters
    python tools/lang.py new fr     begin assets/lang/fr.txt with all texts (empty = not translated yet)
    python tools/lang.py add fr     append the texts that are missing in assets/lang/fr.txt (empty)

Keys are also the names and descriptions of the items of the built-in project "Freies Spiel"
(assets/projects/freiesspiel/templates.txt: templates with "translated 1"). Keys are found in the source by tr("..."), trf("..."), trn("one", "many", ...), trKey("..."), packText("...") and
TrArg{"..."}; in tables between the comment lines "lang-table-begin" and "lang-table-end" every text counts that is not
a key of a file format (those consist only of lowercase letters, digits, "." and "_").
Exit code 1 if a language misses texts or has broken lines.
"""
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LANG = os.path.join(ROOT, 'assets', 'lang')
CALLS = re.compile(r'\b(trf|trn|trKey|tr|packText)\s*\(|\bTrArg\s*\{')
FORMAT_KEY = re.compile(r'^[a-z0-9_.]*$')
# Typographic characters the overlay draws as a similar Latin-1 one (latin1Glyph in renderer/overlay/Overlay.cpp)
SUBSTITUTED = '\u2013\u2014\u2212\u2018\u2019\u201a\u201c\u201d\u201e\u2022'


def unescape(text):
    return re.sub(r'\\(.)', lambda m: '\n' if m.group(1) == 'n' else m.group(1), text)


def escape(text):
    return text.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n')


def read_literal(src, pos):
    """One or more adjacent string literals from pos (after spaces). Returns (text, end) or (None, pos)."""
    parts = []
    while True:
        while pos < len(src) and src[pos] in ' \t\r\n':
            pos += 1
        if pos >= len(src) or src[pos] != '"':
            break
        end = pos + 1
        while end < len(src) and src[end] != '"':
            end += 2 if src[end] == '\\' else 1
        parts.append(unescape(src[pos + 1:end]))
        pos = end + 1
    return (''.join(parts), pos) if parts else (None, pos)


def strip_comments(src):
    """Remove // comments outside of strings (keeps the line structure)."""
    out = []
    for line in src.split('\n'):
        quoted, i = False, 0
        while i < len(line):
            c = line[i]
            if c == '\\' and quoted:
                i += 2
                continue
            if c == '"':
                quoted = not quoted
            elif not quoted and line.startswith('//', i):
                line = line[:i]
                break
            i += 1
        out.append(line)
    return '\n'.join(out)


def source_keys():
    """English text -> first place it is used (file:line)."""
    keys = {}
    files = sorted(glob.glob(os.path.join(ROOT, 'src', '**', '*.cpp'), recursive=True) +
                   glob.glob(os.path.join(ROOT, 'src', '**', '*.h'), recursive=True))
    for path in files:
        raw = open(path, encoding='utf-8').read()
        name = os.path.relpath(path, ROOT)
        if name.replace(os.sep, '/') == 'src/core/Text.h':
            continue  # only examples in comments and the declarations
        src = strip_comments(raw)

        def note(key, pos):
            if key:
                keys.setdefault(key, f'{name}:{src.count(chr(10), 0, pos) + 1}')

        for match in CALLS.finditer(src):
            key, end = read_literal(src, match.end())
            note(key, match.start())
            if match.group(1) == 'trn' and key is not None:  # second form after the comma
                comma = src.find(',', end)
                if comma >= 0:
                    note(read_literal(src, comma + 1)[0], match.start())
        # Tables without marks
        for table in re.finditer(r'lang-table-begin(.*?)lang-table-end', raw, re.S):
            body = strip_comments(table.group(1))
            offset = raw.count('\n', 0, table.start())
            pos = 0
            while True:
                start = body.find('"', pos)
                if start < 0:
                    break
                key, pos = read_literal(body, start)
                if key and not FORMAT_KEY.match(key):
                    keys.setdefault(key, f'{name}:{offset + body.count(chr(10), 0, start) + 1}')
    # The items of the built-in project "Freies Spiel" are English and shown in the language of the player: the name
    # and the description of every template that says "translated 1"
    path = os.path.join(ROOT, 'assets', 'projects', 'freiesspiel', 'templates.txt')
    name = os.path.relpath(path, ROOT)
    block = []  # (line number, text) of the template being read

    def close():
        if any(line.startswith('property "translated" 1') for _, line in block):
            for number, line in block:
                for start in ('template ', 'property "description" '):
                    if line.startswith(start):
                        key = read_literal(line, len(start))[0]
                        if key:
                            keys.setdefault(key, f'{name}:{number}')
        block.clear()
    for number, line in enumerate(open(path, encoding='utf-8'), 1):
        if line.startswith('template '):
            close()
        block.append((number, line.strip()))
    close()
    return keys


def read_language(path):
    """Returns (name, {english: translation}, problems)."""
    name, table, problems = '', {}, []
    for number, line in enumerate(open(path, encoding='utf-8'), 1):
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        if line.startswith('language '):
            name = read_literal(line, len('language '))[0] or ''
            continue
        key, pos = read_literal(line, 0)
        rest = line[pos:].lstrip()
        value = read_literal(rest, 1)[0] if rest.startswith('=') else None
        if key is None or value is None:
            problems.append(f'line {number}: not of the form "English" = "Translation"')
            continue
        if key in table:
            problems.append(f'line {number}: "{key}" stands twice')
        table[key] = value
    return name, table, problems


def placeholders(text):
    """Placeholders of a pattern as a sorted list: {} counts in order, {0} by its number, format specs are kept."""
    found, automatic = [], 0
    for inside in re.findall(r'(?<!\{)\{([^{}]*)\}(?!\})', text):
        index, _, spec = inside.partition(':')
        if index == '':
            index = str(automatic)
            automatic += 1
        found.append(f'{index}:{spec}')
    return sorted(found)


def without_context(key):
    return key.split('##')[0]


def check(code, keys):
    name, table, problems = read_language(os.path.join(LANG, code + '.txt'))
    missing = [k for k in keys if not table.get(k)]
    unused = [k for k in table if k not in keys]
    for key, value in table.items():
        if value and placeholders(without_context(key)) != placeholders(value):
            problems.append(f'"{key}": placeholders differ in "{value}"')
        foreign = sorted({c for c in value if ord(c) > 0xFF and c not in SUBSTITUTED})
        if foreign:
            problems.append(f'"{key}": characters outside Latin-1 (the font has none): {" ".join(foreign)}')
    print(f'{code} ({name or "no name"}): {len(table)} texts, {len(missing)} missing, {len(unused)} unused, '
          f'{len(problems)} problems')
    for key in missing:
        print(f'  missing: "{escape(key)}"   ({keys[key]})')
    for key in unused:
        print(f'  unused:  "{escape(key)}"')
    for problem in problems:
        print(f'  problem: {problem}')
    return not missing and not problems


def write_missing(code, keys, new):
    path = os.path.join(LANG, code + '.txt')
    if new and os.path.exists(path):
        sys.exit(f'{path} exists already - use "add"')
    table = {} if new else read_language(path)[1]
    missing = [k for k in keys if k not in table]
    with open(path, 'a', encoding='utf-8') as out:
        if new:
            out.write(f'# best3dgame - {code}\n#\n# One text per line: "English" = "Translation" (empty = not translated '
                      f'yet, the English text is shown).\n# Format and rules: see assets/lang/de.txt.\n\n'
                      f'language "{code}"\n')
        by_file = {}
        for key in missing:
            by_file.setdefault(keys[key].rsplit(':', 1)[0], []).append(key)
        for name, group in by_file.items():
            out.write(f'\n# {name}\n')
            for key in group:
                out.write(f'"{escape(key)}" = ""\n')
    print(f'{path}: {len(missing)} texts appended')


def main():
    keys = source_keys()
    if len(sys.argv) == 3 and sys.argv[1] in ('new', 'add'):
        write_missing(sys.argv[2], keys, sys.argv[1] == 'new')
        return
    print(f'{len(keys)} texts in the source')
    codes = sorted(os.path.splitext(os.path.basename(p))[0] for p in glob.glob(os.path.join(LANG, '*.txt')))
    ok = all([check(code, keys) for code in codes])
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
