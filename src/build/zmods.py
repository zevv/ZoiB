#!/usr/bin/env python3
"""Validate module descriptors and isolate each module's DSP as one unit."""
from __future__ import annotations

import argparse, re, struct
from dataclasses import dataclass
from pathlib import Path
from typing import TYPE_CHECKING

import hooks
import image

if TYPE_CHECKING:
    from zpk import Package

FW = Path(__file__).resolve().parents[1]
_ZMOD = {k: int(v, 0) for k, v in re.findall(r'^#define ZMOD_(\w+) +(0x[0-9a-f]+|[0-9]+)\b',
                                            (FW / 'firmware/include/zmod.h').read_text(), re.M)}
ZMOD_SIZE, ZMOD_MAGIC, MAX_FID, MAX_OPTS, MAX_VALUES = (
    _ZMOD[k] for k in ('SIZE', 'MAGIC', 'MAX_FID', 'MAX_OPTS', 'MAX_VALUES'))


class ZmodError(Exception):
    pass


def records(elf, vendor_id):
    """[(fid, name, nopts, addr)] of the .zmods table; ZmodError on a bad table."""
    try:
        lo, hi = elf.sym('_zmods_start'), elf.sym('_zmods_end')
    except KeyError:
        return []
    if (hi - lo) % ZMOD_SIZE:
        raise ZmodError('.zmods: %d bytes, not a multiple of %d' % (hi - lo, ZMOD_SIZE))
    out, seen, errs = [], {}, []
    for a in range(lo, hi, ZMOD_SIZE):
        r = hooks.elf_read(elf, a, ZMOD_SIZE)
        vid, cat, flag, vnopts, name_p = struct.unpack_from('<BBBBI', r, 0)
        magic, fid, nopts = struct.unpack_from('<III', r, image.DESC_SIZE)
        name = cstr(elf, name_p)
        where = 'sub-module %r at %08x' % (name, a)
        if magic != ZMOD_MAGIC:
            errs.append('%s: bad magic %08x' % (where, magic))
            continue
        if fid > MAX_FID:
            errs.append(f'{where}: function id {fid} above {MAX_FID} (opt[7] = raw id)')
        if fid in seen:
            errs.append('%s: function id %d is also used by %r' % (where, fid, seen[fid]))
        seen[fid] = name
        if vid != vendor_id:
            errs.append('%s: vendor id %d, not %d' % (where, vid, vendor_id))
        if nopts > MAX_OPTS or vnopts != nopts:
            errs.append(f'{where}: {nopts} options (vendor count {vnopts}); '
                        f'at most {MAX_OPTS} (opt[7] holds the function id)')
        out.append((fid, name, nopts, a))
    if errs:
        raise ZmodError('\n  '.join(errs))
    return sorted(out)


def cstr(elf, a):
    b = b''
    while len(b) < 64:
        c = hooks.elf_read(elf, a + len(b), 1)
        if not c or c == b'\0':
            break
        b += c
    return b.decode('ascii', 'replace')


@dataclass(frozen=True)
class Option:
    name: str
    help: str
    default: int
    values: tuple[str, ...]


@dataclass(frozen=True)
class Jack:
    name: str
    help: str
    direction: str
    kind: str
    when: int | None
    mask: int


@dataclass(frozen=True)
class Module:
    fid: int
    name: str
    help: str
    options: tuple[Option, ...]
    jacks: tuple[Jack, ...]
    category: int

    def __post_init__(self):
        seen_audio_out = False
        for i, jack in enumerate(self.jacks):
            if jack.kind == 'audio' and jack.direction == 'out':
                seen_audio_out = True
            elif seen_audio_out:
                raise ValueError(f'{self.name}: jack[{i}] {jack.name!r} must precede audio outputs')


def validate_module(pkg: Package) -> Module:
    """Check a selected module target's wire contract and linked Blackfin descriptor.

    Pointer words are zero on disk. Follow their ABS32 records into the
    file-backed DATA; BSS cannot supply descriptor fields or table entries.
    """
    import base
    import zpk

    m = pkg.metadata.manifest
    target = zpk.module_target(m.name)
    if (m.name, m.kind) != (target.name, target.kind) or m.provides or pkg.hooks:
        raise ValueError(f'{m.name}: not a module')
    module = target.filename
    if pkg.metadata.init is None or not any(i.name == 'ZMOD' for i in m.requires):
        raise ValueError(f'{module}: module requires zoib_init and a ZMOD import')

    body, desc = pkg.raw[pkg.metadata.body_offset:], pkg.data_offset
    start = desc + ZMOD_SIZE
    if start > len(body) or body[desc] != base.layout.ZOIB_ID:
        raise ValueError(f'{module}: missing module descriptor')
    magic, fid, opts = struct.unpack_from('<III', body, desc + image.DESC_SIZE)
    if fid > MAX_FID:
        raise ValueError(f'{module}: module function id above {MAX_FID}')
    if opts > MAX_OPTS:
        raise ValueError(f'{module}: module descriptor allows at most {MAX_OPTS} options')
    if magic != ZMOD_MAGIC or opts != body[desc + 3]:
        raise ValueError(f'{module}: invalid module descriptor')
    refs = {at: target for kind, at, target in pkg.fixups if kind == zpk.C['ABS32']}
    process = refs.get(desc + 0x78, desc)
    if process & 1 or process >= desc:
        raise ValueError(f'{module}: missing module process callback')

    def label(at, field, optional=False):
        if optional and at not in refs:
            return ''
        target = refs.get(at, -1)
        end = body.find(b'\0', target) if target >= start else -1
        if end < 0:
            raise ValueError(f'{module}: missing or invalid {field}')
        if not optional and not body[target:end].strip():
            raise ValueError(f'{module}: empty {field}')
        return body[target:end].decode('utf-8')

    def table(at, count, stride, field):
        if not count:
            return ()
        base = refs.get(at, -1)
        end = base + count * stride
        if base < start or base % 4 or end > len(body):
            raise ValueError(f'{module}: missing or truncated {field} table')
        return range(base, end, stride)

    name = label(desc + 4, 'module name')
    help_text = label(desc + 0x4c, 'module help', optional=True)
    if body[desc + 1] > 4:
        raise ValueError(f'{module}: invalid module category')

    options = []
    for i, opt in enumerate(table(desc + 0x68, body[desc + 3], 76, 'option')):
        opt_name = label(opt, f'option[{i}].name')
        opt_help = label(opt + 4, f'option[{i}].help', optional=True)
        count, default = body[opt + 8:opt + 10]
        if not 1 <= count <= MAX_VALUES:
            raise ValueError(f'{module}: option[{i}] needs 1..{MAX_VALUES} values')
        if default >= count:
            raise ValueError(f'{module}: option[{i}].def {default} outside 0..{count - 1}')
        values = tuple(label(opt + 12 + 4 * v, f'option[{i}].values[{v}]') for v in range(count))
        options.append(Option(opt_name, opt_help, default, values))

    jacks = []
    njacks, = struct.unpack_from('<I', body, desc + 0x70)
    for i, jack in enumerate(table(desc + 0x6c, njacks, 12, 'jack')):
        jack_name = label(jack + 4, f'jack[{i}].name')
        jack_help = label(jack + 8, f'jack[{i}].help', optional=True)
        direction, kind, when, mask = body[jack:jack + 4]
        if direction > 1 or kind > 1:
            raise ValueError(f'{module}: jack[{i}] has invalid direction or type')
        if not mask and when:
            raise ValueError(f'{module}: jack[{i}].when set without a mask')
        if mask and when >= len(options):
            raise ValueError(f'{module}: jack[{i}].when refers to missing option[{when}]')
        if mask and mask >> len(options[when].values):
            raise ValueError(f'{module}: jack[{i}].mask {mask:#x} selects undeclared option[{when}] values')
        jacks.append(Jack(jack_name, jack_help, 'in' if direction else 'out',
                          'audio' if kind else 'cv', when if mask else None, mask))

    # The spec's metric slice holds exactly the package's instance metrics.
    nmetrics, = struct.unpack_from('<I', body, desc + 0x88)
    table = pkg.metadata.metrics
    first, rest = divmod(refs.get(desc + 0x84, -1) - table, zpk.METRIC.size)
    if nmetrics and (first < 0 or rest or first + nmetrics > pkg.metadata.nmetric):
        raise ValueError(f'{module}: module metrics outside the package metric table')
    owned = set(range(first, first + nmetrics)) if nmetrics else set()
    if owned != {i for i, m in enumerate(pkg.metrics) if m.scope == zpk.INSTANCE_SCOPE}:
        raise ValueError(f'{module}: instance metrics must be the module spec metrics')
    return Module(fid, name, help_text, tuple(options), tuple(jacks), body[desc + 1])


def check_inputs(obj: Path, root: Path):
    # Use the compiler's actual dependencies, including transitive headers.
    rule = obj.with_suffix('.d').read_text().replace('\\\n', ' ').splitlines()[0]
    target, _, inputs = rule.partition(':')
    paths = [Path(p).resolve() for p in inputs.split()]
    if target != str(obj) or not paths or not paths[0].is_relative_to(root):
        raise ValueError(f'{obj}: expected a source under {root}')
    allowed = (root, FW / 'firmware/include', FW / 'firmware/lib', FW / 'shared')
    for path in paths[1:]:
        if path.parent == FW / '.obj/resident' and path.name in ('fwsyms.h', 'fwlayout.h'):
            continue
        if path.suffix not in ('.h', '.hh') or not any(path.is_relative_to(d) for d in allowed):
            raise ValueError(f'{obj}: not a module or shared header: {path}')


# Stock names that a module's DSP references beyond MODULE_IO (zmod_io.h).
# Keep each list to the real use.
STOCK_EXCEPTIONS = {
    'conv': {'fw_free', 'memset'},
    'nam': {'fw_free', 'memset'},
}


def isolate(root: Path, dsp: list[Path], support: list[Path]):
    import base, syms
    root = root.resolve()
    stock = {'_' + name for name in base.FIRMWARE}
    external = set(stock)
    for path in support:
        external.update(name for name, (_, _, section) in image.Elf(path).symbols.items() if section)
    allowed = external - stock
    allowed.update('_' + name for name in syms.MODULE_IO | STOCK_EXCEPTIONS.get(root.name, set()))
    references = set()
    defined = set()
    descriptor_bytes = 0
    for path in dsp:
        check_inputs(path, root)
        elf = image.Elf(path)
        for sec in elf.sections:
            if sec[5] and sec[2] & 3 == 3:  # SHF_WRITE | SHF_ALLOC
                raise ValueError(f'{path}: writable DSP data in {elf.secname(sec)}; use instance state')
            if elf.secname(sec) == '.zmods':
                descriptor_bytes += sec[5]
        for name, (_, _, section) in elf.symbols.items():
            if section == 0xfff2:  # SHN_COMMON
                raise ValueError(f'{path}: writable common symbol {name}')
            if section:
                if name in external:
                    raise ValueError(f'{path}: overrides external symbol {name}')
                defined.add(name)
            else:
                references.add(name)
    if descriptor_bytes != ZMOD_SIZE:
        raise ValueError(f'{root}: expected exactly one module descriptor')
    if missing := (references - defined - allowed) & stock:
        raise ValueError(f'{root}: stock references outside MODULE_IO and STOCK_EXCEPTIONS: '
                         f'{", ".join(sorted(name[1:] for name in missing))}')
    if missing := references - defined - allowed:
        raise ValueError(f'{root}: references outside this module: {", ".join(sorted(missing))}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--dsp', type=Path, nargs='+', required=True)
    parser.add_argument('--allow', type=Path, nargs='*', default=[])
    args = parser.parse_args()
    try:
        isolate(args.root, args.dsp, args.allow)
    except (OSError, ValueError, IndexError, struct.error) as error:
        parser.exit(1, f'zmods: {error}\n')
