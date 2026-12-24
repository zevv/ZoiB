"""Measure live sections, pack into fixed ABI ranges, then verify the link."""
import argparse, json, os, re, struct, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import base, image, ldr  # noqa: E402

TOOL = 'place'


# Sections whose input sections of all files form one unit, with the
# symbols __<name>_start and __<name>_end around it (tables that our code or
# the tools walk).
BOUNDED = {'.zmods': 'zmods'}


def align_up(a, n):
    return (a + n - 1) // n * n if n > 1 else a


def section_class(name):
    if name.startswith('.text.zstub.'):
        return 'stub'
    if name.startswith('.l1.text'):
        return 'l1'
    if name == '.text' or name.startswith('.text.'):
        return 'code'
    if name.startswith(('.rodata', '.data')) or name in ('.zinfo',) + tuple(BOUNDED):
        return 'data'
    if name.startswith('.bss') or name == 'COMMON':
        return 'zero'
    return None


# --- alignment from objects and archives ------------------------------------

def elf_aligns(raw):
    """{section name: alignment} of a relocatable ELF."""
    if raw[:4] != b'\x7fELF':
        return {}
    shoff, = struct.unpack_from('<I', raw, 32)
    shentsize, shnum, shstrndx = struct.unpack_from('<HHH', raw, 46)
    secs = [struct.unpack_from('<10I', raw, shoff + i * shentsize) for i in range(shnum)]
    stro = secs[shstrndx][4]
    out = {}
    for s in secs:
        n = raw[stro + s[0]:raw.index(b'\0', stro + s[0])].decode()
        out[n] = max(1, s[8])
    return out


def archive_aligns(path):
    """{member: {section: alignment}} of an ar archive (GNU long names)."""
    raw = open(path, 'rb').read()
    if raw[:8] != b'!<arch>\n':
        return {}
    o, names, out = 8, b'', {}
    while o + 60 <= len(raw):
        h = raw[o:o + 60]
        name = h[:16].decode().strip()
        size = int(h[48:58])
        body = raw[o + 60:o + 60 + size]
        if name == '//':
            names = body
        elif name.startswith('/') and name[1:].isdigit():
            k = int(name[1:])
            out[names[k:names.index(b'/', k)].decode()] = elf_aligns(body)
        elif name not in ('/', ''):
            out[name.rstrip('/')] = elf_aligns(body)
        o += 60 + size + (size & 1)
    return out


class Aligns:
    def __init__(self):
        self.cache = {}

    def get(self, file, sec):
        m = re.match(r'^(.*\.a)\((.*)\)$', file)
        key = m.group(1) if m else file
        if key not in self.cache:
            try:
                self.cache[key] = archive_aligns(key) if m else elf_aligns(open(key, 'rb').read())
            except OSError:
                self.cache[key] = {}
        tab = self.cache[key].get(m.group(2), {}) if m else self.cache[key]
        if sec not in tab:
            base.die(TOOL, 'no alignment for %s(%s)' % (file, sec))
        return tab[sec]


# --- link map ----------------------------------------------------------------

def read_map(path):
    """Input sections of a GNU ld map: [(section, addr, size, file)], size > 0,
    in map order, from the part 'Linker script and memory map'."""
    lines = open(path).read().split('Linker script and memory map', 1)[-1].splitlines()
    out, pend = [], None
    rx_full = re.compile(r'^ (\S+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S.*)$')
    rx_name = re.compile(r'^ (\.\S+|COMMON)$')
    rx_cont = re.compile(r'^\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S.*)$')
    for ln in lines:
        m = rx_full.match(ln)
        if m and not m.group(1).startswith('*'):
            pend = None
            sec, a, n, f = m.group(1), int(m.group(2), 16), int(m.group(3), 16), m.group(4)
            if n:
                out.append((sec, a, n, f.strip()))
            continue
        m = rx_name.match(ln)
        if m:
            pend = m.group(1)
            continue
        m = rx_cont.match(ln)
        if m and pend:
            a, n, f = int(m.group(1), 16), int(m.group(2), 16), m.group(3).strip()
            if n and not f.startswith('(size before'):
                out.append((pend, a, n, f))
            pend = None
            continue
        pend = None
    skip = ('.debug', '.comment', '.note', '.stab', '.gnu', '.line', '.zhooks')
    return [x for x in out if not x[0].startswith(skip)]


def ld_input(file, sec):
    """The linker-script spelling of one input section."""
    m = re.match(r'^(.*\.a)\((.*)\)$', file)
    if m:
        return '*%s:%s(%s)' % (os.path.basename(m.group(1)), m.group(2), sec)
    return '%s(%s)' % (file, sec)


# --- the packer ----------------------------------------------------------------

class Unit:
    """One placeable thing: one input section, or a group of them."""

    def __init__(self, name, cls, members):
        self.name, self.cls, self.members = name, cls, members   # members: [(file, sec, size, align)]
        self.align = max(m[3] for m in members)
        size = 0
        for f, s, n, a in members:
            size = align_up(size, a) + n
        self.size = size
        self.addr = None


class Region:
    def __init__(self, name, lo, hi, cls):
        self.name, self.lo, self.hi, self.cls = name, lo, hi, cls
        self.cur = lo
        self.units = []

    def fit(self, u):
        a = align_up(self.cur, u.align)
        return a if a + u.size <= self.hi else None

    def put(self, u, a):
        u.addr = a
        self.cur = a + u.size
        self.units.append(u)


def pack(units, regions):
    # Best fit decreasing, keeping the near stubs first. Ties use the lower address.
    for u in sorted(units, key=lambda u: (u.cls != 'stub', -u.size, -u.align, u.name)):
        want = 'code' if u.cls == 'stub' else u.cls
        choices = [(r.hi - addr - u.size, r.lo, r, addr) for r in regions
                   if r.cls == want and (addr := r.fit(u)) is not None]
        if not choices:
            base.die(TOOL, f'{u.name}: no {want} range holds {u.size} bytes')
        _, _, region, addr = min(choices)
        region.put(u, addr)


def make_units(inputs, aligns):
    """inputs: [(sec, size, file)] of the pass-1 map."""
    groups, units, seen = {}, [], set()
    for sec, size, file in inputs:
        cls = section_class(sec)
        if cls is None:
            base.die(TOOL, 'section %s of %s: no memory class' % (sec, file))
        if cls == 'zero':
            base.die(TOOL, 'section %s of %s: zero data is not supported; take state from the '
                     'firmware heaps' % (sec, file))
        key = (file, sec)
        if key in seen:
            base.die(TOOL, 'section %s appears twice in %s' % (sec, file))
        seen.add(key)
        mem = (file, sec, size, aligns.get(file, sec))
        if sec.startswith('.text.zgroup.'):
            groups.setdefault('group ' + sec[len('.text.zgroup.'):], ('code', []))[1].append(mem)
        elif sec in BOUNDED:
            groups.setdefault(sec, ('data', []))[1].append(mem)
        else:
            units.append(Unit('%s(%s)' % (file, sec), cls, [mem]))
    for name, (cls, mems) in sorted(groups.items()):
        units.append(Unit(name, cls, mems))
    return units


# --- linker script ---------------------------------------------------------------

DISCARD = '    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }\n'
# The hook records: not loaded, so they cost no image byte; the linker still
# applies their relocations, and build/hooks.py reads them from the ELF.
INFO = '    .zhooks 0 (INFO) : { __zhooks_start = .; KEEP(*(.zhooks)) __zhooks_end = .; }\n'
CATCH = ('        *(.text .text.*)\n        *(.rodata .rodata.*)\n        *(.data .data.*)\n'
         '        KEEP(*(.zinfo))\n' +
         ''.join('        . = ALIGN(4);\n        __%s_start = .;\n        KEEP(*(%s))\n        __%s_end = .;\n'
                 % (v, k, v) for k, v in sorted(BOUNDED.items())))


CATCH_PACK = ('        *(.text .text.*)\n        *(.rodata .rodata.*)\n        *(.data .data.*)\n'
              '        KEEP(*(.zinfo))\n' + ''.join('        KEEP(*(%s))\n' % k for k in sorted(BOUNDED)))


HEADER = f'/* generated by build/place.py */\n__zoib_conf_version = 0x{base.VERSION};\n'


def write_pass1(out):
    lo, hi = base.LINK_RANGE
    s = HEADER
    s += 'MEMORY\n{\n    main (rwx) : ORIGIN = 0x%08x, LENGTH = 0x%08x\n}\n' % (lo, hi - lo)
    s += 'SECTIONS\n{\n' + INFO + '    .main 0x%08x : {\n%s        . = ALIGN(4);\n    } > main\n' % (lo, CATCH)
    s += '    .bss (NOLOAD) : { *(.bss .bss.* COMMON) } > main\n' + DISCARD + '}\n'
    os.makedirs(out, exist_ok=True)
    open(os.path.join(out, 'place.ld'), 'w').write(s)


def unit_ld(u):
    lines = []
    if u.name in BOUNDED:
        lines.append('        . = ALIGN(%d);' % u.align)
        lines.append('        __%s_start = .;' % BOUNDED[u.name])
    for f, sec, n, a in u.members:
        lines.append('        . = ALIGN(%d);' % a)
        lines.append('        KEEP(%s)' % ld_input(f, sec))
    if u.name in BOUNDED:
        lines.append('        __%s_end = .;' % BOUNDED[u.name])
    return lines


def write_pack(regions, out):
    s = HEADER + 'MEMORY\n{\n'
    for r in regions:
        s += '    %s (rwx) : ORIGIN = 0x%08x, LENGTH = 0x%08x\n' % (r.name, r.lo, r.hi - r.lo)
    s += '}\nSECTIONS\n{\n' + INFO
    for k, v in sorted(BOUNDED.items()):
        if not any(u.name == k for r in regions for u in r.units):
            s += '__%s_start = 0;\n__%s_end = 0;\n' % (v, v)
    # main last: its catch-all must not take the sections of other regions
    for r in sorted(regions, key=lambda r: r.name == 'main'):
        if not r.units and r.name != 'main':
            continue
        s += '    .%s 0x%08x : {\n' % (r.name, r.lo)
        for u in r.units:
            s += '\n'.join(unit_ld(u)) + '\n'
        if r.name == 'main':
            # catch-all: place.py verify fails if anything lands here unplanned
            s += CATCH_PACK
        s += '    } > %s\n' % r.name
    s += '    .bss (NOLOAD) : { *(.bss .bss.* COMMON) } > main\n' + DISCARD + '}\n'
    open(os.path.join(out, 'place.ld'), 'w').write(s)


# --- main --------------------------------------------------------------------------

def cmd_pack(a):
    mem = image.Memory(ldr.parse(base.verify_image(a.vendor, TOOL)))
    regions = [Region(f'f{i}', lo, hi, cls)
               for i, (lo, hi, cls) in enumerate(base.fragments(mem, TOOL))]
    inputs = [(sec, n, f) for sec, addr, n, f in read_map(a.map1)]
    units = make_units(inputs, Aligns())
    pack(units, regions)
    # The catch-all exists only to diagnose unplanned input sections.
    os.makedirs(a.out, exist_ok=True)
    write_pack([*regions, Region('main', *base.LINK_RANGE, 'any')], a.out)
    plan = {'version': base.VERSION,
            'regions': [{'name': r.name, 'lo': r.lo, 'hi': r.hi, 'cls': r.cls} for r in regions],
            'units': []}
    for r in regions:
        for u in r.units:
            a_ = u.addr
            mems = []
            for f, sec, n, al in u.members:
                a_ = align_up(a_, al)
                mems.append({'file': f, 'section': sec, 'addr': a_, 'size': n, 'align': al})
                a_ += n
            plan['units'].append({'name': u.name, 'region': r.name, 'addr': u.addr,
                                  'size': u.size, 'members': mems})
    with open(os.path.join(a.out, 'place.json'), 'w') as f:
        json.dump(plan, f, indent=1)


def cmd_verify(a):
    plan = json.load(open(a.json))
    got = {(f, s): (addr, n) for s, addr, n, f in read_map(a.map2)}
    errs = []
    planned = set()
    for u in plan['units']:
        for m in u['members']:
            k = (m['file'], m['section'])
            planned.add(k)
            if k not in got:
                errs.append('%s(%s): planned at %08x, not in the link' % (k[0], k[1], m['addr']))
            elif got[k] != (m['addr'], m['size']):
                errs.append('%s(%s): planned %08x+%d, linked %08x+%d' % (k[0], k[1], m['addr'], m['size'],
                                                                        got[k][0], got[k][1]))
    for k, (addr, n) in sorted(got.items()):
        if k not in planned:
            errs.append('%s(%s): linked at %08x+%d, not planned' % (k[0], k[1], addr, n))
    regs = {g['name']: g for g in plan['regions']}
    for u in plan['units']:
        g = regs[u['region']]
        if not (g['lo'] <= u['addr'] and u['addr'] + u['size'] <= g['hi']):
            errs.append('%s outside its region %s' % (u['name'], g['name']))
    if errs:
        base.die(TOOL, 'verify: the link differs from the plan:\n  ' + '\n  '.join(errs))
    print('place: verify: %d input sections at their planned addresses' % len(planned))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('cmd', choices=('pass1', 'pack', 'verify'))
    ap.add_argument('--vendor')
    ap.add_argument('--map1')
    ap.add_argument('--map2')
    ap.add_argument('--json')
    ap.add_argument('--out')
    a = ap.parse_args()
    if a.cmd == 'pass1':
        write_pass1(a.out)
    elif a.cmd == 'pack':
        cmd_pack(a)
    else:
        cmd_verify(a)


if __name__ == '__main__':
    main()
