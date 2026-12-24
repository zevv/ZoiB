"""Shared helpers: ELF reader, memory view of LDR blocks."""
from pathlib import Path
import struct

import ldr

DESC_SIZE = 0x5c


# --- ELF (32-bit little endian, as written by bfin-elf-ld) ------------------

class Elf:
    def __init__(self, path):
        self.raw = raw = Path(path).read_bytes()
        if raw[:4] != b'\x7fELF' or raw[4] != 1 or raw[5] != 1:
            raise ValueError('%s: not a 32-bit little-endian ELF' % path)
        (self.type, self.machine, _, self.entry, _, shoff, _, _, _, _,
         shentsize, shnum, shstrndx) = struct.unpack_from('<HHIIIIIHHHHHH', raw, 16)
        self.sections = []
        for i in range(shnum):
            self.sections.append(struct.unpack_from('<10I', raw, shoff + i * shentsize))
        names = self.sections[shstrndx]
        self.secname = lambda s: self._str(names[4], s[0])
        self.symbols = {}
        for s in self.sections:
            if s[1] == 2:                       # SHT_SYMTAB
                strtab = self.sections[s[6]][4]
                for o in range(s[4], s[4] + s[5], 16):
                    name, value, size, info, other, shndx = struct.unpack_from('<IIIBBH', raw, o)
                    n = self._str(strtab, name)
                    if n and (info >> 4) == 1:  # STB_GLOBAL
                        self.symbols[n] = (value, size, shndx)
        self.local_symbols = {}
        for s in self.sections:
            if s[1] == 2:
                strtab = self.sections[s[6]][4]
                for o in range(s[4], s[4] + s[5], 16):
                    name, value, size, info, other, shndx = struct.unpack_from('<IIIBBH', raw, o)
                    n = self._str(strtab, name)
                    if n and (info & 0xf) in (1, 2) and shndx not in (0, 0xfff1):
                        self.local_symbols[n] = (value, size, shndx)

    def _str(self, off, i):
        a = off + i
        return self.raw[a:self.raw.index(b'\0', a)].decode()

    def sym(self, cname):
        """Address of a C symbol (bfin-elf adds a leading underscore)."""
        for n in ('_' + cname, cname):
            if n in self.symbols:
                return self.symbols[n][0]
        raise KeyError('symbol not found in ELF: %s' % cname)

# --- memory view of blocks ---------------------------------------------------

class Memory:
    """What the boot ROM writes, by address. Later blocks win (boot order).
    INIT and IGNORE blocks are left out."""

    def __init__(self, blocks):
        self.ranges = []                 # (lo, hi, block index, data)
        for i, b in enumerate(blocks):
            if b.flags & (ldr.F_INIT | ldr.F_IGNORE):
                continue
            m = b.memory()
            if m:
                self.ranges.append((b.addr, b.addr + len(m), i, m))

    def find(self, addr, n=1):
        hit = None
        for lo, hi, i, m in self.ranges:
            if lo <= addr and addr + n <= hi:
                hit = (lo, hi, i, m)
        return hit

    def read(self, addr, n):
        """n bytes from addr; may span adjacent blocks. None if a byte is not loaded."""
        out, p = b'', addr
        while p < addr + n:
            h = self.find(p)
            if not h:
                return None
            take = min(addr + n, h[1]) - p
            out += h[3][p - h[0]:p - h[0] + take]
            p += take
        return out
