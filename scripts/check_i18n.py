#!/usr/bin/env python3
"""Static consistency checks for GameHub Zero's C i18n strings.

Run from the repository root with ``python3 scripts/check_i18n.py .``.
Missing table entries are reported as English fallbacks, which is an
intentional part of gz_tr(); malformed rows, bad format conversions, and
Polish text used as the English key are errors.
"""
from __future__ import annotations
import re
import sys
from pathlib import Path

ROOT = Path(sys.argv[1] if len(sys.argv) > 1 else ".").resolve()


def decode_c(raw: str) -> str:
    assert raw[0] == raw[-1] == '"'
    body = raw[1:-1]
    out = []
    i = 0
    simple = {'a': '\a', 'b': '\b', 'f': '\f', 'n': '\n', 'r': '\r',
              't': '\t', 'v': '\v', '\\': '\\', "'": "'", '"': '"', '?': '?'}
    while i < len(body):
        if body[i] != '\\':
            out.append(body[i])
            i += 1
            continue
        i += 1
        if i >= len(body):
            raise ValueError('trailing backslash')
        c = body[i]
        i += 1
        if c in simple:
            out.append(simple[c])
        elif c in '01234567':
            digits = c
            while i < len(body) and len(digits) < 3 and body[i] in '01234567':
                digits += body[i]
                i += 1
            out.append(chr(int(digits, 8)))
        elif c == 'x':
            start = i
            while i < len(body) and body[i] in '0123456789abcdefABCDEF':
                i += 1
            if i == start:
                raise ValueError('empty hex escape')
            out.append(chr(int(body[start:i], 16)))
        elif c in 'uU':
            n = 4 if c == 'u' else 8
            out.append(chr(int(body[i:i+n], 16)))
            i += n
        else:
            raise ValueError(f'unknown C escape \\{c}')
    return ''.join(out)


def scan_code(text: str, start: int = 0, end=None):
    """Yield (kind, value, position) for strings and punctuation in C code."""
    if end is None:
        end = len(text)
    i = start
    while i < end:
        c = text[i]
        if c == '/' and i + 1 < end and text[i+1] == '/':
            i = text.find('\n', i + 2, end)
            if i < 0:
                return
            continue
        if c == '/' and i + 1 < end and text[i+1] == '*':
            j = text.find('*/', i + 2, end)
            if j < 0:
                raise ValueError(f'unclosed comment at {i}')
            i = j + 2
            continue
        if c in ('"', "'"):
            quote = c
            j = i + 1
            while j < end:
                if text[j] == '\\':
                    j += 2
                    continue
                if text[j] == quote:
                    j += 1
                    break
                j += 1
            else:
                raise ValueError(f'unclosed literal at {i}')
            raw = text[i:j]
            yield ('string' if quote == '"' else 'char', decode_c(raw) if quote == '"' else raw, i)
            i = j
            continue
        if c in '{}(),':
            yield (c, c, i)
        i += 1


def parse_table(text: str):
    marker = re.search(r'\bTR\s*\[\s*\]\s*=\s*\{', text)
    if not marker:
        raise ValueError('TR table not found')
    start = marker.end()
    depth = 1
    row_depth = None
    strings = []
    rows = []
    for kind, value, pos in scan_code(text, start):
        if kind == '{':
            depth += 1
            if depth == 2:
                row_depth = pos
                strings = []
        elif kind == '}':
            if depth == 2:
                if len(strings) != 5:
                    raise ValueError(f'row at {row_depth}: expected 5 strings, got {len(strings)}')
                rows.append((row_depth, strings))
                row_depth = None
            depth -= 1
            if depth == 0:
                return rows
        elif kind == 'string' and depth == 2:
            strings.append(value)
    raise ValueError('unclosed TR table')


def literal_argument(arg: str):
    tokens = list(scan_code(arg))
    if not tokens or any(kind != 'string' for kind, _, _ in tokens):
        return None
    return ''.join(value for _, value, _ in tokens)


def split_args(body: str):
    args = []
    start = 0
    depth = 0
    i = 0
    while i < len(body):
        c = body[i]
        if c == '/' and i + 1 < len(body) and body[i+1] == '/':
            j = body.find('\n', i + 2)
            i = len(body) if j < 0 else j + 1
            continue
        if c == '/' and i + 1 < len(body) and body[i+1] == '*':
            j = body.find('*/', i + 2)
            if j < 0:
                raise ValueError('unclosed comment in T call')
            i = j + 2
            continue
        if c in ('"', "'"):
            quote = c
            i += 1
            while i < len(body):
                if body[i] == '\\':
                    i += 2
                elif body[i] == quote:
                    i += 1
                    break
                else:
                    i += 1
            continue
        if c in '([':
            depth += 1
        elif c in ')]':
            depth -= 1
        elif c == ',' and depth == 0:
            args.append(body[start:i])
            start = i + 1
        i += 1
    args.append(body[start:])
    return args


def find_t_calls(text: str):
    calls = []
    i = 0
    while i < len(text):
        c = text[i]
        if c == '/' and i + 1 < len(text) and text[i+1] == '/':
            j = text.find('\n', i + 2)
            i = len(text) if j < 0 else j + 1
            continue
        if c == '/' and i + 1 < len(text) and text[i+1] == '*':
            j = text.find('*/', i + 2)
            if j < 0:
                raise ValueError('unclosed comment')
            i = j + 2
            continue
        if c in ('"', "'"):
            quote = c
            i += 1
            while i < len(text):
                if text[i] == '\\':
                    i += 2
                elif text[i] == quote:
                    i += 1
                    break
                else:
                    i += 1
            continue
        if c.isalpha() or c == '_':
            j = i + 1
            while j < len(text) and (text[j].isalnum() or text[j] == '_'):
                j += 1
            name = text[i:j]
            k = j
            while k < len(text) and text[k].isspace():
                k += 1
            if name == 'T' and k < len(text) and text[k] == '(':
                # Skip preprocessor definitions; only .c files are scanned.
                line_start = text.rfind('\n', 0, i) + 1
                if not text[line_start:i].lstrip().startswith('#'):
                    body_start = k + 1
                    depth = 1
                    p = body_start
                    while p < len(text) and depth:
                        if text[p] in ('"', "'"):
                            quote = text[p]
                            p += 1
                            while p < len(text):
                                if text[p] == '\\':
                                    p += 2
                                elif text[p] == quote:
                                    p += 1
                                    break
                                else:
                                    p += 1
                            continue
                        if text[p] == '/' and p + 1 < len(text) and text[p+1] == '*':
                            p = text.find('*/', p + 2) + 2
                            continue
                        if text[p] in '([':
                            depth += 1
                        elif text[p] in ')]':
                            depth -= 1
                        p += 1
                    if depth:
                        raise ValueError(f'unclosed T call at {i}')
                    args = split_args(text[body_start:p-1])
                    calls.append((i, args))
                    i = p
                    continue
            i = j
            continue
        i += 1
    return calls


def conversions(fmt: str):
    result = []
    i = 0
    while i < len(fmt):
        if fmt[i] != '%':
            i += 1
            continue
        i += 1
        if i < len(fmt) and fmt[i] == '%':
            i += 1
            continue
        start = i
        stars = 0
        while i < len(fmt) and fmt[i] in "-+ #0'I'":
            i += 1
        while i < len(fmt) and (fmt[i].isdigit() or fmt[i] == '*'):
            if fmt[i] == '*':
                stars += 1
            i += 1
        if i < len(fmt) and fmt[i] == '.':
            i += 1
            while i < len(fmt) and (fmt[i].isdigit() or fmt[i] == '*'):
                if fmt[i] == '*':
                    stars += 1
                i += 1
        length = ''
        for candidate in ('hh', 'll', 'h', 'l', 'j', 'z', 't', 'L'):
            if fmt.startswith(candidate, i):
                length = candidate
                i += len(candidate)
                break
        if i >= len(fmt):
            raise ValueError(f'truncated conversion in {fmt!r}')
        conv = fmt[i]
        i += 1
        if conv not in 'diouxXfFeEgGaAcspn':
            raise ValueError(f'unknown conversion % in {fmt!r} at {start}')
        result.append((conv, length, stars))
    return result


def main():
    i18n_path = ROOT / 'src/core/gz_i18n.c'
    table_text = i18n_path.read_text()
    rows = parse_table(table_text)
    by_en = {}
    errors = []
    for pos, values in rows:
        en = values[0]
        if en in by_en:
            errors.append(f'duplicate table key at byte {pos}: {en!r}')
        by_en[en] = values
        baseline = sorted((c, l, s) for c, l, s in conversions(en))
        for lang, value in zip(('es', 'fr', 'zh', 'ja'), values[1:]):
            got = sorted(conversions(value))
            if got != baseline:
                errors.append(f'{lang} conversion mismatch for {en!r}: {baseline} != {got}')
    calls = 0
    dynamic = []
    missing = []
    for path in sorted((ROOT / 'src').rglob('*.c')):
        text = path.read_text()
        for pos, args in find_t_calls(text):
            calls += 1
            if len(args) != 2:
                errors.append(f'{path.relative_to(ROOT)}:{text.count(chr(10), 0, pos)+1}: T has {len(args)} args')
                continue
            en = literal_argument(args[0])
            pl = literal_argument(args[1])
            line = text.count(chr(10), 0, pos) + 1
            if en is None or pl is None:
                dynamic.append((str(path.relative_to(ROOT)), line))
                continue
            if en == pl and any(c in en for c in 'ąćęłńóśźżĄĆĘŁŃÓŚŹŻ'):
                errors.append(f'{path.relative_to(ROOT)}:{line}: Polish text used as the English key')
            if sorted(conversions(en)) != sorted(conversions(pl)):
                errors.append(f'{path.relative_to(ROOT)}:{text.count(chr(10), 0, pos)+1}: EN/PL conversion mismatch: {en!r} / {pl!r}')
            if en not in by_en:
                missing.append((str(path.relative_to(ROOT)), text.count(chr(10), 0, pos)+1, en))
    print(f'table rows: {len(rows)}; T calls: {calls}; dynamic labels: {len(dynamic)}; English fallback entries: {len(missing)}')
    for path, line in dynamic:
        print(f'  DYNAMIC {path}:{line}')
    for path, line, en in missing:
        print(f'  FALLBACK {path}:{line}: {en!r}')
    if errors:
        print('ERRORS:')
        for error in errors:
            print('  ' + error)
        return 1
    print('i18n static checks: OK')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
