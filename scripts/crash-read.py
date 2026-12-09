#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0+
"""Turn the places in a Paperman crash report into functions and lines

A crash report gives each place in the stack as a module and an offset
into it, such as 'paperman.exe+0x1a2b3c'. Given the programs as they were
built, with their debug information, this finds the function, file and
line for each place in them, using addr2line. Places in other modules,
such as Qt's libraries, are left as they are.

Usage:
    scripts/crash-read.py REPORT PROGRAM...

where each PROGRAM is paperman.exe, paperman-viewer.exe, paperman or
paperman-viewer as built, before it is stripped. For a release, these are
in the release's debug archive. Set ADDR2LINE to the addr2line to use, such
as x86_64-w64-mingw32-addr2line, if the one on the path cannot read the
programs
"""

import os
import re
import struct
import subprocess
import sys

# a place in the stack: '  3 paperman.exe+0x1a2b3c'
RE_PLACE = re.compile(r'^(\s+\d+ )(\S+)\+0x([0-9a-f]+)\s*$')


def load_base(fname):
    """Find the address a program expects to be loaded at

    The report's offsets are from where the module was loaded, while
    addr2line wants addresses as the program gives them

    Args:
        fname (str): Path to the program

    Returns:
        int: The address which an offset of zero corresponds to
    """
    with open(fname, 'rb') as inf:
        data = inf.read(4096)
    if data[:2] == b'MZ':
        pe_at = struct.unpack_from('<I', data, 0x3c)[0]
        opt = pe_at + 24
        magic = struct.unpack_from('<H', data, opt)[0]
        if magic == 0x20b:      # PE32+
            return struct.unpack_from('<Q', data, opt + 24)[0]
        return struct.unpack_from('<I', data, opt + 28)[0]
    if data[:4] == b'\x7fELF':
        if data[4] != 2:
            raise ValueError(f'{fname}: only 64-bit programs are handled')
        phoff = struct.unpack_from('<Q', data, 0x20)[0]
        phentsize, phnum = struct.unpack_from('<HH', data, 0x36)
        with open(fname, 'rb') as inf:
            inf.seek(phoff)
            phdrs = inf.read(phentsize * phnum)
        for i in range(phnum):
            ptype, _, _, vaddr = struct.unpack_from('<IIQQ', phdrs,
                                                    i * phentsize)
            if ptype == 1:      # PT_LOAD
                return vaddr & ~0xfff
        return 0
    raise ValueError(f'{fname}: neither a Windows nor an ELF program')


def module_names(fname):
    """The names a report may give a program by

    Args:
        fname (str): Path to the program

    Returns:
        set of str: Its file name, with and without '.exe', in lower case
    """
    name = os.path.basename(fname).lower()
    return {name, name.removesuffix('.exe')}


def lookup(addr2line, prog, addrs):
    """Find the function and line for each of some addresses

    Args:
        addr2line (str): The addr2line to run
        prog (str): Path to the program
        addrs (list of int): Addresses in it

    Returns:
        list of str: What addr2line says of each, on one line
    """
    out = subprocess.run(
        [addr2line, '-f', '-C', '-i', '-p', '-e', prog]
        + [hex(addr) for addr in addrs],
        capture_output=True, text=True, check=True).stdout
    # with -i a place in an inlined function takes several lines, each
    # after the first starting '(inlined by)'
    found = []
    for line in out.splitlines():
        if line.lstrip().startswith('(inlined by)') and found:
            found[-1] += '\n        ' + line.strip()
        else:
            found.append(line.strip())
    return found


def main(argv):
    """Read a report and print it with each place in a program filled in"""
    if len(argv) < 2:
        print(__doc__.strip(), file=sys.stderr)
        return 1
    report, progs = argv[0], argv[1:]
    addr2line = os.environ.get('ADDR2LINE', 'addr2line')

    by_name = {}
    for prog in progs:
        for name in module_names(prog):
            by_name[name] = prog

    with open(report, encoding='utf-8', errors='replace') as inf:
        lines = inf.read().splitlines()

    # collect the places in each program, so that each is looked up once
    wanted = {}
    for i, line in enumerate(lines):
        match = RE_PLACE.match(line)
        if match and match.group(2).lower() in by_name:
            prog = by_name[match.group(2).lower()]
            offset = int(match.group(3), 16)
            # each place but the first is a return address, just after the
            # call, which may be on the line after it
            if not match.group(1).strip() == '0':
                offset -= 1
            wanted.setdefault(prog, []).append((i, offset))

    found = {}
    for prog, places in wanted.items():
        base = load_base(prog)
        names = lookup(addr2line, prog, [base + off for _, off in places])
        for (i, _), name in zip(places, names):
            found[i] = name

    for i, line in enumerate(lines):
        print(f'{line}  {found[i]}' if i in found else line)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
