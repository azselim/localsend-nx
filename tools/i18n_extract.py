#!/usr/bin/env python3
"""Collects the tr("...") strings in source/ui into romfs/lang/template.json and
adds new strings to (and drops removed ones from) every translation next to it.

usage: tools/i18n_extract.py
"""
import glob
import json
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LANG_DIR = os.path.join(ROOT, 'romfs', 'lang')
# tr( followed by one or more adjacent string literals.
CALL = re.compile(r'\btr\(\s*((?:"(?:[^"\\]|\\.)*"\s*)+)\)')
LITERAL = re.compile(r'"((?:[^"\\]|\\.)*)"')
SPEC = re.compile(r'%[-+ #0-9.]*(?:zu|lld|llu|[sdu%])')
ESCAPES = {'n': b'\n', 't': b'\t', '"': b'"', '\\': b'\\', "'": b"'", '0': b'\0'}


def decode(literal):
    """C string literal body to text, treating \\xNN as raw UTF-8 bytes."""
    out = bytearray()
    i = 0
    while i < len(literal):
        ch = literal[i]
        if ch == '\\':
            nxt = literal[i + 1]
            if nxt == 'x':
                m = re.match(r'[0-9A-Fa-f]{1,2}', literal[i + 2:])
                out += bytes([int(m.group(0), 16)])
                i += 2 + len(m.group(0))
                continue
            out += ESCAPES[nxt]
            i += 2
            continue
        out += ch.encode('utf-8')
        i += 1
    return out.decode('utf-8')


def collect():
    strings = set()
    for path in sorted(glob.glob(os.path.join(ROOT, 'source', 'ui', '*.cpp'))):
        with open(path, encoding='utf-8') as f:
            src = f.read()
        for call in CALL.finditer(src):
            strings.add(''.join(decode(m.group(1)) for m in LITERAL.finditer(call.group(1))))
    return sorted(strings, key=str.lower)


def write(path, data):
    with open(path, 'w', encoding='utf-8') as f:
        json.dump(data, f, ensure_ascii=False, indent=2)
        f.write('\n')


def main():
    strings = collect()
    os.makedirs(LANG_DIR, exist_ok=True)
    write(os.path.join(LANG_DIR, 'template.json'), {'_name': '', **{s: '' for s in strings}})
    for path in sorted(glob.glob(os.path.join(LANG_DIR, '*.json'))):
        if path.endswith('template.json'):
            continue
        with open(path, encoding='utf-8') as f:
            old = json.load(f)
        data = {'_name': old.get('_name', '')}
        data.update({s: old.get(s, '') for s in strings})
        missing = sum(1 for s in strings if not data[s])
        for s in strings:
            if data[s] and SPEC.findall(s) != SPEC.findall(data[s]):
                print(f'{os.path.basename(path)}: placeholders differ in "{s}"')
        write(path, data)
        print(f'{os.path.basename(path)}: {len(strings) - missing}/{len(strings)} translated')
    print(f'{len(strings)} strings')


if __name__ == '__main__':
    main()
