#!/usr/bin/env python3
"""Wraps user-facing string literals in the UI sources with tr(), or lists them.

usage: i18n_wrap.py [--apply] files...
"""
import re
import sys

LITERAL = re.compile(r'"((?:[^"\\]|\\.)*)"')
SKIP_LINE = re.compile(r'#include|\blog\(|getenv|extern "C"|\bassert\(')
NOT_TEXT = re.compile(r'^(?:[a-z0-9_.\-/:]*|romfs:.*|sdmc:.*|%[a-z]+|\\x[0-9A-Fa-f\\x]*)$')


KEEP = {'LocalSend NX', 'HTTPS', 'HTTP', 'localsend-nx '}


def user_facing(text, line, start):
    if not re.search(r'[A-Za-z]{2}', re.sub(r'\\x[0-9A-Fa-f]{2}|\\.', '', text)):
        return False
    if NOT_TEXT.match(text) or text in KEEP:
        return False
    before = line[:start].rstrip()
    after = line[start + len(text) + 2:].strip()
    if before.endswith('tr(') or before.endswith('operator""'):
        return False
    # Pieces of "a" "b" concatenations spanning lines are wrapped by hand.
    if before == '' or before.endswith('"') or after == '' or after.startswith('"'):
        return False
    # Keys and comparisons against fixed values are not text.
    if re.search(r'(==|!=)\s*$', before) or re.match(r'\s*(==|!=)', line[start + len(text) + 2:]):
        return False
    return True


def process(path, apply):
    out = []
    found = []
    with open(path, encoding='utf-8') as f:
        lines = f.read().split('\n')
    for n, line in enumerate(lines, 1):
        stripped = line.strip()
        if stripped.startswith('//') or SKIP_LINE.search(line):
            out.append(line)
            continue
        result, pos = '', 0
        for m in LITERAL.finditer(line):
            # Skip literals inside a trailing comment.
            comment = line.find('//')
            if comment != -1 and comment < m.start() and line.count('"', 0, comment) % 2 == 0:
                break
            result += line[pos:m.start()]
            if user_facing(m.group(1), line, m.start()):
                found.append((n, m.group(1)))
                result += 'tr(' + m.group(0) + ')'
            else:
                result += m.group(0)
            pos = m.end()
        out.append(result + line[pos:])
    if apply:
        with open(path, 'w', encoding='utf-8') as f:
            f.write('\n'.join(out))
    return found


def main():
    apply = '--apply' in sys.argv
    for path in [a for a in sys.argv[1:] if not a.startswith('--')]:
        for n, text in process(path, apply):
            print(f'{path}:{n}: {text}')


if __name__ == '__main__':
    main()
