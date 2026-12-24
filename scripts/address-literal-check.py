#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
"""Check that no driver has a peripheral's address written into its source.

Where Emu68 maps a register block differs between Pi models and Emu68 versions,
so an address comes from the device tree (devtree.h), never from a constant
(rule R8 of the stack's device tree contract).  A constant works on the board
it was written for, and reads something else, or nothing, on the next.

Emu68 maps the peripherals into the upper 2 GiB, so every hexadecimal number
from 0x80000000 on is suspect, wherever it stands in the C and assembler
sources; comments, strings and all-ones are not looked at.  Masks, magic
numbers and ioctl codes of that size are listed, with the reason, in the
component's address-literals.txt:

    # a comment
    <file> <value> <reason>
    <directory>/ * <reason>       nothing below it is looked at

A file is named from the component's root; one line covers a value wherever
the file has it.  A line that covers nothing fails too, so the list never
allows more than there is.  Drawers named test, tests or build*, and hidden
ones, are left out.

Usage: address-literal-check.py COMPONENT [COMPONENT ...]
"""

import re
import sys
from pathlib import Path

LIST = 'address-literals.txt'
SUFFIXES = ('.c', '.h', '.S', '.s')
LEFT_OUT = re.compile(r'\.|build|tests?$')
LOWEST = 0x80000000

# Comments, strings and characters first, so that a number inside one is not seen as a number.
TOKEN = re.compile(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\''
                   r'|\b0[xX]([0-9a-fA-F]+)[uUlL]*\b', re.S)


def is_suspect(value):
    """Can this number be a peripheral's address?  All-ones is the usual "none" or "all"."""
    return value >= LOWEST and value not in (0xffffffff, 0xffffffffffffffff)


def literals(text):
    """[(line, value), ...] of the suspect numbers in a source text."""
    found = ((m.start(), int(m[1], 16)) for m in TOKEN.finditer(text) if m[1])
    return [(text.count('\n', 0, at) + 1, value) for at, value in found if is_suspect(value)]


def read_list(path):
    """({(file, value): line}, {directory: line}) of a component's list."""
    values, directories = {}, {}
    lines = path.read_text(encoding='utf-8').splitlines() if path.is_file() else []
    for number, line in enumerate(lines, 1):
        if not line.strip() or line.startswith('#'):
            continue
        name, value, reason = (line.split(None, 2) + ['', ''])[:3]
        if reason and name.endswith('/') and value == '*':
            directories[name] = number
        elif reason and re.fullmatch(r'0[xX][0-9a-fA-F]+', value):
            values[name, int(value, 16)] = number
        else:
            sys.exit(f'address-literal-check: {path}:{number}: not "<file> <value> <reason>": {line}')
    return values, directories


def sources(root, directories):
    """[(name, path), ...] of a component's sources outside the directories its list names."""
    found = []
    for path in sorted(root.rglob('*')):
        name = path.relative_to(root)
        if path.suffix in SUFFIXES and path.is_file() \
                and not any(LEFT_OUT.match(part) for part in name.parts[:-1]) \
                and not name.as_posix().startswith(tuple(directories)):
            found.append((name.as_posix(), path))
    return found


def check(root):
    """What is wrong in a component, a line each."""
    values, directories = read_list(root / LIST)
    problems, used = [], set()
    for name, path in sources(root, directories):
        for line, value in literals(path.read_text(encoding='utf-8', errors='replace')):
            if (name, value) in values:
                used.add((name, value))
            else:
                problems.append(f'{root.name}/{name}:{line}: 0x{value:08X}')
    for (name, value), line in values.items():
        if (name, value) not in used:
            problems.append(f'{root.name}/{LIST}:{line}: {name} has no 0x{value:08X} any more')
    for name, line in directories.items():
        if not (root / name).is_dir():
            problems.append(f'{root.name}/{LIST}:{line}: there is no {name}')
    return problems


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    components = [Path(name).resolve() for name in sys.argv[1:]]
    for root in components:
        if not root.is_dir():
            sys.exit(f'address-literal-check: there is no {root}')

    problems = [problem for root in components for problem in check(root)]
    if problems:
        sys.exit('address-literal-check: possible peripheral addresses in the source.\n\n  '
                 + '\n  '.join(problems) +
                 '\n\nTake an address from the device tree: devtree.h has the calls.  A number that\n'
                 f'is no address goes into the component\'s {LIST}, with the reason.\n')
    print(f'address-literal-check: {len(components)} component(s), no address in the source')


if __name__ == '__main__':
    main()
