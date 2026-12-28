#!/usr/bin/env python3
"""Refuse a compiled program or library the head unit could not load, or that says too much.

    python3 -I tools/exe_check.py FILE...

Reads the ELF files themselves, no compiler needed. Each FILE must
  - be 32-bit ARM, EABI 5, little endian; a program must use the unit's loader (ldqnx.so.2);
  - need only libraries every unit has (LIBS), with no search path of its own (RPATH) and no TEXTREL;
  - have no emutls symbol (thread-local storage the unit's libc lacks);
  - as a library, export only the names listed in EXPORTS: a preloaded library must not replace names of
    the program it sits in;
  - hold no path of the computer it was built on.
Every name a file takes from outside must be in tools/outside_names.txt. A new one fails here until somebody
has checked that the units have it; then add it there.
"""
import os
import re
import struct
import sys

LIBS = {"libc.so.3", "libsocket.so.3", "libm.so.2"}
# library -> names it may export, besides what the linker always adds
EXPORTS = {
    "libaabt_probe.so": set(),
    "devu-wlaa.so": {"io_usb_dll_entry"},
    # replaced on purpose, and handed on to the unit's own (wlaa_direct.c)
    "libwlaa_direct.so": {"_ZN9Transport5startEv", "_ZN9Transport11waitForExitEv"},
}
LINKER = re.compile(r"^(_init|_fini|__bss.*|_bss_end__|_edata|_end|__end__|__data_start|__exidx_(start|end)|_btext|_stack|_start)$")
PRIVATE = re.compile(rb"/(?:Users|Volumes|home)/[A-Za-z0-9._-]+")


class Elf:
    def __init__(self, path):
        d = self.d = open(path, "rb").read()
        if d[:4] != b"\x7fELF":
            raise ValueError("not an ELF file")
        self.cls, self.data = d[4], d[5]
        if self.cls != 1 or self.data != 1:
            raise ValueError("not 32-bit little endian")
        self.type, self.machine = struct.unpack_from("<HH", d, 16)
        phoff, _, self.flags = struct.unpack_from("<III", d, 28)
        phsize, phnum = struct.unpack_from("<HH", d, 42)
        self.load, self.interp, dyn = [], "", None
        for i in range(phnum):
            t, off, va, _, fsz, msz, _, _ = struct.unpack_from("<8I", d, phoff + i * phsize)
            if t == 1:
                self.load.append((va, off, fsz))
            elif t == 2:
                dyn = (off, fsz)
            elif t == 3:
                self.interp = d[off:off + fsz].rstrip(b"\0").decode("latin1")
        self.needed, self.tags, self.names = [], {}, []
        if not dyn:
            return
        entries = []
        for p in range(dyn[0], dyn[0] + dyn[1], 8):
            tag, val = struct.unpack_from("<iI", d, p)
            if tag == 0:
                break
            entries.append((tag, val))
            self.tags.setdefault(tag, val)
        strtab, symtab = self.off(self.tags[5]), self.off(self.tags[6])
        self.needed = [self.text(strtab + v) for t, v in entries if t == 1]
        count = struct.unpack_from("<I", d, self.off(self.tags[4]) + 4)[0]     # DT_HASH: number of chains
        for i in range(1, count):
            n, val, _, info, _, shndx = struct.unpack_from("<IIIBBH", d, symtab + i * 16)
            self.names.append((self.text(strtab + n), info >> 4, shndx))

    def off(self, va):
        for v, o, size in self.load:
            if v <= va < v + size:
                return va - v + o
        raise ValueError("address 0x%x is in no segment" % va)

    def text(self, o):
        return self.d[o:self.d.index(b"\0", o)].decode("latin1")


def check(path, have):
    name, bad = os.path.basename(path), []
    try:
        e = Elf(path)
    except (ValueError, KeyError, struct.error) as x:
        return ["%s" % x]
    if e.machine != 40 or e.flags >> 24 != 5:
        bad.append("not ARM EABI 5")
    library = not e.interp
    if e.interp and os.path.basename(e.interp) != "ldqnx.so.2":
        bad.append("loader %s, not the unit's" % e.interp)
    for n in e.needed:
        if n not in LIBS:
            bad.append("needs %s, which is not known to be on every unit" % n)
    if 15 in e.tags or 29 in e.tags:
        bad.append("has a library search path of its own")
    if 22 in e.tags or e.tags.get(30, 0) & 4:
        bad.append("has text relocations")
    for n, bind, shndx in e.names:
        if "emutls" in n:
            bad.append("uses %s" % n)
        if shndx == 0 and bind == 1 and n not in have:
            bad.append("takes %s from outside, which tools/outside_names.txt does not list" % n)
        if shndx != 0 and bind != 0 and library and not LINKER.match(n) and n not in EXPORTS.get(name, set()):
            bad.append("exports %s" % n)
    if b"emutls" in e.d:
        bad.append("holds emutls symbols")
    m = PRIVATE.search(e.d)
    if m:
        bad.append("holds a path of the build computer")
    return sorted(set(bad))


def main(argv):
    if not argv:
        print(__doc__)
        return 2
    lst = os.path.join(os.path.dirname(os.path.abspath(__file__)), "outside_names.txt")
    have = {l.strip() for l in open(lst) if l.strip() and l[0] != "#"}
    fails = 0
    for path in argv:
        for b in check(path, have):
            fails += 1
            print("%s: %s" % (path, b))
    print("exe_check: %d files, %d problems" % (len(argv), fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
