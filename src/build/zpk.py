"""Validate the retained Blackfin link and build a ZoiB package."""
from dataclasses import dataclass
from enum import Enum, auto
from pathlib import Path
import re
import struct

import base
import hooks
import image
import zabi
import zoib
import zmods

from wire import (C, HEADER, DEP, RECORD, METRIC, METRIC_VERSION, METRIC_UINT32, PACKAGE_SCOPE,
                  INSTANCE_SCOPE, HOOK, Hook, HookKind,
                  InterfaceManifest, Interface,
                  CONTRACT, FIELDS, INTERFACE, Package, parse_package, align, fits, value_bytes,
                  checksum, check_base, SD_BASE, SD_LOAD_MIN, SD_END, ARENA_BYTES)

FW = Path(__file__).resolve().parents[1]

MIDI_SITE = base.FIRMWARE['fw_midi_rx_byte']
GRID_SITE = base.FIRMWARE['fw_hook_grid_empty']


class Quality(Enum):
    GOOD = 1
    BAD = 2
    UGLY = 3


def package_quality(elf: image.Elf, filename: str) -> Quality:
    sections = [s for s in elf.sections if elf.secname(s) == '.zquality']
    if len(sections) != 1 or sections[0][5] != 4 or sections[0][2] & 2:
        raise ValueError(f'{filename}: expected one non-loaded quality record')
    try:
        return Quality(struct.unpack_from('<I', elf.raw, sections[0][4])[0])
    except ValueError:
        raise ValueError(f'{filename}: expected Quality::Good, Quality::Bad or Quality::Ugly') from None


class Role(Enum):
    MODULE = auto()
    MONITOR = auto()
    BOOTSTRAP = auto()
    PATCHMID = auto()
    PANEL = auto()
    SERVICE = auto()


@dataclass(frozen=True)
class Target:
    """Build policy and wire identity, independent of the linked interfaces."""

    name: str
    kind: str
    role: Role

    def __post_init__(self):
        identity = InterfaceManifest(self.name, self.kind)
        object.__setattr__(self, 'name', identity.name)
        if not isinstance(self.role, Role):
            raise ValueError(f'{self.name}: invalid ZPK build role')

    @property
    def filename(self) -> str:
        return self.name.lower() + '.zpk'


MONITOR = Target('MONITOR', 'midi', Role.MONITOR)
PANEL = Target('PANEL', 'panel', Role.PANEL)
SDMIDI = Target('SDMIDI', 'service', Role.SERVICE)
BOOTSTRAP = Target('ZBASE', 'system', Role.BOOTSTRAP)
PATCHMID = Target('PATCHMID', 'service', Role.PATCHMID)
SRAM = Target('SRAM', 'system', Role.SERVICE)
POWF = Target('POWF', 'system', Role.SERVICE)
UNITY = Target('UNITY', 'system', Role.SERVICE)
PLAN = Target('PLAN', 'system', Role.SERVICE)
SERVICE_TARGETS = (MONITOR, PANEL, SDMIDI, PATCHMID, SRAM, POWF, UNITY, PLAN)
# DEBUG is deferred; its name must not be re-used by a module.
_RESERVED_MODULE_NAMES = {'BOOTSTRAP', 'DEBUG', BOOTSTRAP.name, *(s.name for s in SERVICE_TARGETS)}


def logical_name(name):
    if re.fullmatch(r'[A-Za-z0-9_.+\-]{1,16}', name) is None:
        raise ValueError(f'invalid logical ZPK module name {name!r}')
    return name


def module_target(name: str) -> Target:
    """Use a deterministic SFN, not a VFAT alias. Collisions are errors."""
    logical_name(name)
    short = 'TRANSPRT' if name == 'transport' else re.sub(r'[.+]', '_', name).upper()[:8]
    if name.upper() in _RESERVED_MODULE_NAMES:
        raise ValueError(f'reserved package name {name!r}')
    if short in _RESERVED_MODULE_NAMES:
        raise ValueError(f'8.3 package filename collision: {name} -> {short.lower()}.zpk')
    return Target(short, 'module', Role.MODULE)


def header_constants(path, prefix):
    return {k: int(v, 0) for k, v in re.findall(rf'^#define {prefix}(\w+) +(0x[0-9a-f]+|[0-9]+)\b',
                                              path.read_text(), re.M)}


def field_offsets(*layouts):
    """Byte offset of each field of packed little-endian structs, end to end."""
    at, offsets = 0, []
    for layout in layouts:
        for count, code in re.findall(r'(\d*)([a-zA-Z])', layout.format[1:]):
            for field in [count + code] if code == 's' else [code] * int(count or 1):
                offsets.append(at)
                at += struct.calcsize('<' + field)
    return offsets


if (C != (header_constants(FW / 'shared/zpk/zpk.h', 'ZPK_') |
          header_constants(FW / 'firmware/zpk/load.h', 'ZPK_')) or
        header_constants(FW / 'firmware/include/zhook.h', 'ZHOOK_K_') != {k.name: k.value for k in HookKind} or
        (SD_BASE, SD_LOAD_MIN, SD_END, C['ALIGN']) != (zoib.BASE, zoib.LOAD_MIN, zoib.END, zoib.LOAD_ALIGN) or
        HEADER.size != C['HEADER'] or RECORD.size != C['RECORD'] or HOOK.size != C['HOOK_SIZE'] or
        HEADER.size + CONTRACT.size != C['CONTRACT_HEADER'] or INTERFACE.size != C['INTERFACE_SIZE'] or
        DEP.size != C['NAME_SIZE'] or C['BUILD_SIZE'] != C['SUM_OFFSET'] - C['BUILD_OFFSET'] or
        field_offsets(HEADER, CONTRACT) != [C[f + '_OFFSET'] for f in FIELDS] or
        METRIC.size != C['METRIC'] or
        header_constants(FW / 'firmware/include/zpackage.h', 'ZMETRIC_') !=
        dict(NAME_SIZE=DEP.size, SIZE=METRIC.size) or
        {k: header_constants(FW / 'shared/wire/metrics.h', 'ZMET_')[k] for k in
         ('VERSION', 'UINT32', 'PACKAGE', 'INSTANCE')} !=
        dict(VERSION=METRIC_VERSION, UINT32=METRIC_UINT32, PACKAGE=PACKAGE_SCOPE, INSTANCE=INSTANCE_SCOPE)):
    raise ValueError('host and stage1 ZPK layouts differ')


def check_target(pkg: Package, target: Target) -> zmods.Module | None:
    """Apply explicit build/release policy to a structurally validated package."""
    manifest = pkg.metadata.manifest
    if (manifest.name, manifest.kind) != (target.name, target.kind):
        raise ValueError(f'{target.filename}: package identity does not match the build target')
    role = target.role
    if role is not Role.MODULE and any(m.scope == INSTANCE_SCOPE for m in pkg.metrics):
        raise ValueError(f'{target.filename}: instance metrics outside a module spec')
    if role is Role.MODULE:
        return zmods.validate_module(pkg)
    if pkg.metadata.init is None and target not in (POWF, UNITY, PLAN):
        raise ValueError(f'{target.filename}: requires zoib_init')
    if role in (Role.MONITOR, Role.BOOTSTRAP):
        if not manifest.provides:
            raise ValueError(f'{target.filename}: requires typed provider exports')
    elif manifest.provides:
        raise ValueError(f'{target.filename}: unexpected provider exports')
    if role is Role.MONITOR:
        if len(pkg.hooks) != 1 or pkg.hooks[0].site != MIDI_SITE or not pkg.hooks[0].is_entry:
            raise ValueError('MONITOR requires its guarded MIDI ENTRY')
    elif role is Role.BOOTSTRAP:
        sites = {(base.LOOKUP_SITE, HookKind.CALL), (GRID_SITE, HookKind.CALL),
                 (base.FIRMWARE['fw_hook_midi_message'], HookKind.CALL),
                 (base.FIRMWARE['fw_midi_thru_filter'], HookKind.ENTRY)}
        if {(h.site, h.kind) for h in pkg.hooks} != sites:
            raise ValueError('ZBASE requires lookup, grid and MIDI message CALLs and the MIDI thru ENTRY')
    elif role is Role.PATCHMID:
        sites = {base.FIRMWARE[name] for name in ('fw_inst_free', 'fw_graph_tick')}
        if len(pkg.hooks) != 2 or any(not h.is_entry for h in pkg.hooks) or {h.site for h in pkg.hooks} != sites:
            raise ValueError('PATCHMID requires both guarded ENTRY hooks')
    elif role is Role.PANEL:
        if (len(pkg.hooks) != 1 or pkg.hooks[0].kind != HookKind.CALL or
                pkg.hooks[0].site != base.FIRMWARE['fw_hook_i2c_first'] or
                pkg.hooks[0].expected != base.FIRMWARE['fw_i2c_start']):
            raise ValueError('PANEL requires the guarded first I2C transfer CALL')
    elif target == PLAN:
        sites = {(base.FIRMWARE[name], HookKind.ENTRY) for name in (
            'fw_cable_pass', 'fw_cable_maintain', 'fw_clear_graph', 'fw_insert_wire',
            'fw_jack_delete', 'fw_set_strength')}
        sites.add((base.FIRMWARE['fw_disconnect'], HookKind.JUMP))
        if {(h.site, h.kind) for h in pkg.hooks} != sites:
            raise ValueError('PLAN requires the mixer, maintenance and all invalidation hooks')
    elif target in (UNITY, POWF, SRAM):
        name = {UNITY: 'fw_hook_audio_gain', POWF: 'fw_powf', SRAM: 'fw_hook_heap_full'}[target]
        jump = HookKind.JUMP_IF if target == SRAM else HookKind.JUMP
        required = {(base.FIRMWARE[name], jump, base.layout.JUMP_GUARDS[name])}
        if target == POWF:
            slot, stock = base.layout.CALLBACK
            required.add((base.FIRMWARE[slot], HookKind.POINTER, base.FIRMWARE[stock]))
        # SRAM may be built without the optional jack-buffer instruction.
        if target == SRAM and len(pkg.hooks) == 2:
            old, new = base.layout.JACK_KIND
            required.add((base.FIRMWARE['fw_hook_jack_buffer_kind'], HookKind.TRY16, old))
            if any(h.kind == HookKind.TRY16 and h.target != new for h in pkg.hooks):
                raise ValueError('unexpected jack buffer kind')
        if {(h.site, h.kind, h.expected) for h in pkg.hooks} != required:
            raise ValueError(f'{target.filename}: unexpected firmware hook plan')
    elif pkg.hooks:
        raise ValueError(f'{target.filename}: unexpected hooks')


def check_scratch(area: dict, *, limit: int = SD_LOAD_MIN) -> None:
    """The published debugger area must end before the package arena."""
    fields = ('base', 'limit')
    expected = (zoib._CONSTANTS['DEBUG_SCRATCH'], limit)
    for key, want in zip(fields, expected):
        value = area.get(key)
        if isinstance(value, str):
            value = int(value, 0)
        if type(value) is not int or value != want:
            raise ValueError(f'debug area.{key} disagrees with the debug scratch bounds (expected {want:#x})')


RELA = struct.Struct('<IIi')
SYMBOL = struct.Struct('<IIIBBH')
FIXUP = {0x06: C['LUIMM16'], 0x07: C['HUIMM16'], 0x12: C['ABS32']}
PROGBITS, NOBITS = 1, 8  # ELF section types
ABS = 0xfff1  # SHN_ABS


def section_bytes(elf, sec):
    if sec[1] == NOBITS:
        raise ValueError('ELF section has no file bytes: %s' % elf.secname(sec))
    off, size = sec[4:6]
    if off + size > len(elf.raw):
        raise ValueError('truncated ELF section %s' % elf.secname(sec))
    return elf.raw[off:off + size]


IMPORT_SECTION = '.zoib_imports'
WORD = 4  # Blackfin data and function pointers, independent of host pointer size.


def allocated_sections(elf):
    if (elf.type, elf.machine, elf.raw[36:40]) != (2, 106, b'\0' * 4):
        raise ValueError('ZPK link is not an ordinary Blackfin executable')
    found = {}
    for i, sec in enumerate(elf.sections):
        name = elf.secname(sec)
        if not sec[5] or (not sec[2] & 2 and name != IMPORT_SECTION):
            continue
        if name not in ('.text', '.data', '.bss', IMPORT_SECTION) or name in found:
            raise ValueError('unexpected allocated section %s' % name)
        found[name] = i, sec
    return found


def blocks(elf, found, at):
    """Keep ELF section bounds for relocations, but merge writable sections on wire."""
    load, records, body_size, end = [], [], 0, 0
    for name, kind, flags, types, omitted in (('.text', C['TEXT'], 6, (PROGBITS,), False),
                                              ('.data', C['DATA'], 3, (PROGBITS,), False),
                                              ('.bss', C['DATA'], 3, (NOBITS,), True),
                                              (IMPORT_SECTION, C['DATA'], 3, (NOBITS, PROGBITS), True)):
        if name not in found:
            continue
        i, sec = found[name]
        off, size = sec[3] - at, sec[5]
        alignment = sec[8] or 1
        boundary = max(WORD, alignment) if name == IMPORT_SECTION else alignment
        merge_data = omitted and bool(records) and records[-1][0] == C['DATA']
        expected = ((end + boundary - 1) & -boundary) if merge_data else align(end)
        if (off != expected or sec[2] != flags or sec[1] not in types or
                alignment > C['ALIGN'] or alignment & (alignment - 1) or
                (kind == C['TEXT'] and size & 1)):
            raise ValueError('invalid layout of %s' % name)
        end = off + size
        if end > ARENA_BYTES:
            raise ValueError('ZPK image exceeds the package arena')
        if not omitted:
            body_size = end
        load.append((i, kind, off, size))
        if merge_data:
            start = records[-1][1]
            records[-1] = (kind, start, end - start)
        else:
            records.append((kind, off, size))
    if not load:
        raise ValueError('ZPK link has no code or writable data')
    check_base(at, end)
    return load, records, body_size, end


def needs_debug(elf):
    """Only a binding-free assembly link may lack DWARF altogether."""
    for symtab in (s for s in elf.sections if s[1] == 2):
        names = section_bytes(elf, elf.sections[symtab[6]])
        for n, _, _, info, _, _ in SYMBOL.iter_unpack(section_bytes(elf, symtab)):
            name = names[n:names.index(b'\0', n)]
            if name == b'_zoib_exports' or ((info & 15) == 4 and name.endswith((b'.c', b'.cc'))):  # STT_FILE
                return True
    return False


def _linked_bindings(elf_path, elf, found) -> zabi.Bindings:
    begin, end = (elf.symbols.get(name) for name in ('_zoib_import_begin', '_zoib_import_end'))
    if begin is None or end is None:
        raise ValueError('missing linked ZPK import bounds')
    lo, hi = begin[0], end[0]
    if hi < lo or (lo != hi and (lo | hi) % WORD):
        raise ValueError('invalid linked ZPK import bounds')
    if IMPORT_SECTION in found:
        _, sec = found[IMPORT_SECTION]
        if (sec[2] != 3 or sec[1] not in (NOBITS, PROGBITS) or (lo, hi - lo) != (sec[3], sec[5]) or
                any(other[3] + other[5] > lo for name, (_, other) in found.items() if name != IMPORT_SECTION)):
            raise ValueError('linked import bounds must cover exactly the writable .zoib_imports section')
        if sec[1] == PROGBITS and any(section_bytes(elf, sec)):
            raise ValueError('linked import storage is not zero-initialized')
    elif lo != hi:
        raise ValueError('linked import bounds require .zoib_imports storage')
    if lo == hi and not any(elf.secname(s) == '.debug_info' for s in elf.sections) and not needs_debug(elf):
        return zabi.Bindings((), ())
    # The linker can emit an explicitly empty output section; let the
    # extractor match it to the bounds as well.
    bounds = (lo, hi) if lo != hi or any(elf.secname(s) == IMPORT_SECTION for s in elf.sections) else None
    bindings = zabi.extract(elf_path, import_range=bounds)
    if len(bindings.imports) * WORD != hi - lo or any(b.address != lo + i * WORD
                                                      for i, b in enumerate(bindings.imports)):
        raise ValueError('typed imports do not fill the linked import bounds')
    if bindings.exports:
        size = WORD * sum(b.interface.slots for b in bindings.exports)
        index, data = found.get('.data', (None, None))
        if (data is None or data[1:3] != (PROGBITS, 3) or size > data[5] or
                elf.symbols.get('_zoib_exports') != (data[3], size, index)):
            raise ValueError('zoib_exports must start DATA and match the typed interface tables')
    return bindings


def relocations(elf, at, load, hook_index):
    """Extract actual S+A from retained ELF RELA; cross-check ld's encoded value."""
    by_index = {i: (kind, off, n) for i, kind, off, n in load}
    seen, meta, fixups = set(), {}, []
    for rel in elf.sections:
        if rel[1] not in (4, 9):  # SHT_RELA, SHT_REL
            continue
        i = rel[7]
        if i >= len(elf.sections) or rel[2] & 2:
            raise ValueError('unexpected relocation section %s' % elf.secname(rel))
        sec = elf.sections[i]
        if not sec[2] & 2 and elf.secname(sec).startswith('.debug_'):
            continue  # Non-allocated DWARF is evidence, never runtime relocation data.
        if rel[1] != 4 or rel[9] != RELA.size or (i not in by_index and i != hook_index) or i in seen:
            raise ValueError('unexpected relocation section %s' % elf.secname(rel))
        if sec[1] == NOBITS or elf.secname(sec) == IMPORT_SECTION:
            raise ValueError('relocation site in omitted writable storage')
        seen.add(i)
        spans = []
        symtab = elf.sections[rel[6]]
        if symtab[1] != 2 or symtab[9] != SYMBOL.size:
            raise ValueError('ZPK relocations require a symbol table')
        symbols = section_bytes(elf, symtab)
        linked = section_bytes(elf, sec)
        for addr, info, addend in RELA.iter_unpack(section_bytes(elf, rel)):
            kind = FIXUP.get(info & 0xff)
            if kind is None:
                raise ValueError('unsupported Blackfin relocation 0x%02x at 0x%08x' % (info & 0xff, addr))
            _, sym, _, _, _, shndx = SYMBOL.unpack_from(symbols, (info >> 8) * SYMBOL.size)
            value = sym + addend
            if shndx != ABS and shndx not in by_index:
                raise ValueError('unresolved or unsupported relocation symbol at 0x%08x' % addr)
            if not 0 <= value <= 0xffffffff:
                raise ValueError('relocation S+A outside 32 bits at 0x%08x' % addr)
            o = addr - sec[3]
            if kind == C['ABS32']:
                if (o & 3 or not fits(o, 4, 0, len(linked)) or
                        (i != hook_index and by_index[i][0] != C['DATA'])):
                    raise ValueError('ABS32 is not an aligned data word')
                start = o
            else:
                op = 0xe100 if kind == C['LUIMM16'] else 0xe140
                if (i == hook_index or by_index[i][0] != C['TEXT'] or o & 1 or
                        not fits(o - 2, 4, 0, len(linked)) or
                        struct.unpack_from('<H', linked, o - 2)[0] & 0xffe0 != op):
                    raise ValueError('immediate relocation does not name a Blackfin half-load')
                start = o - 2
            spans.append(start)
            patch = value_bytes(kind, value)
            if linked[o:o + len(patch)] != patch:
                raise ValueError('ELF relocation does not match final link at 0x%08x' % addr)
            if i == hook_index:
                meta[o] = shndx
            elif shndx != ABS:
                target = value - at
                if not any(fits(target, 1, lo, n) for _, _, lo, n in load):
                    raise ValueError('relative relocation target outside the load blocks')
                fixups.append((kind, addr - at, target))
        spans.sort()
        if any(a + 4 > b for a, b in zip(spans, spans[1:])):
            raise ValueError('overlapping ELF relocation sites')
    return sorted(fixups, key=lambda x: x[1]), meta


def hook_records(elf, at, load, meta, mem, vendor):
    """CALL guards include resident retargets; ENTRY requires the stock prologue."""
    records = hooks.read_records(elf)
    text = next((s for s in load if s[1] == C['TEXT']), None)
    if not text or not records:
        raise ValueError('missing ABI 3 hook records or TEXT')
    plans = []
    jumps = {base.FIRMWARE[k]: v for k, v in base.layout.JUMP_GUARDS.items()}
    for h in records:
        offset = h.idx * hooks.REC
        kind = HookKind(h.kind)
        if meta.get(offset + 4, ABS) != ABS or meta.get(offset + 8, ABS) != ABS:
            raise ValueError('hook site and guard must be absolute')
        if kind not in (HookKind.ENTRY, HookKind.JUMP_IF) and h.orig:
            raise ValueError('unexpected hook continuation')
        if kind.literal:
            width = 4 if kind == HookKind.WORD32 else 2
            if (offset + 12 in meta or (h.expect | h.ours) >= 1 << (8 * width) or
                    mem.read(h.site, width) != h.expect.to_bytes(width, 'little')):
                raise ValueError('invalid literal or unexpected original instruction')
            plans.append(Hook(h.site, h.expect, h.ours, C[kind.name]))
            continue
        if meta.get(offset + 12) != text[0] or not fits(h.ours - at, 2, 0, text[3]) or h.ours & 1:
            raise ValueError('hook requires a local TEXT handler')
        if kind in (HookKind.ENTRY, HookKind.JUMP_IF):
            if meta.get(offset + 20) != text[0] or not fits(h.orig - at, 2, 0, text[3]) or h.orig & 1:
                raise ValueError('hook requires a local TEXT continuation')
        if kind in (HookKind.CALL, HookKind.ENTRY):
            if meta.get(offset + 8) != ABS:
                raise ValueError('missing stock target relocation')
            hooks.verify(h, elf, mem)
            if kind == HookKind.CALL:
                guard, tag = h.expect, C['NO_TRAMP']
            else:
                if mem.read(h.site, 12) != vendor.read(h.site, 12):
                    raise ValueError('ENTRY requires unchanged vendor prologue')
                guard, = struct.unpack('<I', mem.read(h.site + 8, 4))
                tag = h.orig - at
        elif kind == HookKind.POINTER:
            guard, tag = h.expect, C['POINTER']  # initialized at runtime, checked by parse_package
        else:
            guard = jumps.get(h.site)
            if h.expect or not guard or mem.read(h.site, 4) != struct.pack('<I', guard):
                raise ValueError(f'unexpected jump site or instructions at {h.site:08x}')
            tag = C['JUMP'] if kind == HookKind.JUMP else C['JUMP_IF'] + h.orig - at
        plans.append(Hook(h.site, guard, h.ours - at, tag))
    return sorted(plans)


def metric_table(elf, found, at):
    """Return (image offset, record count) or (0, 0)."""
    begin, end = (elf.symbols.get(n, (None,))[0] for n in ('_zpk_metrics', '_zpk_metrics_end'))
    if begin is None or end is None or end < begin or (end - begin) % METRIC.size:
        raise ValueError('missing or invalid linked metric table bounds')
    if begin == end:
        return 0, 0
    _, data = found.get('.data', (None, None))
    if data is None or begin < data[3] or end > data[3] + data[5]:
        raise ValueError('metric table outside DATA')
    return begin - at, (end - begin) // METRIC.size


def text_entry(elf, found, name, at):
    if name not in elf.symbols:
        if name in elf.local_symbols:
            raise ValueError(f'{name[1:]} must be a global TEXT entry')
        return 0xffffffff
    addr, _, index = elf.symbols[name]
    text_index, text = found.get('.text', (None, None))
    if text is None or index != text_index or addr & 1 or not fits(addr, 2, at, text[5]):
        raise ValueError(f'{name[1:]} must name an aligned local TEXT entry')
    return addr - at


@dataclass(frozen=True)
class LinkedPackage:
    """A checked package and the ABI evidence from its retained ELF."""

    package: Package
    bindings: zabi.Bindings
    quality: Quality
    module: zmods.Module | None

    @property
    def on_card(self) -> bool:
        return self.quality is Quality.GOOD


def linked_package(elf_path, mem, hookmap, vendor, *, target: Target) -> LinkedPackage:
    """Reconstruct a package and return the compiler evidence used to encode it."""
    info, build_id = zoib.resident(mem, hookmap)
    elf = image.Elf(elf_path)
    at, _, section = elf.symbols['ZPK_BASE']
    if section != ABS:
        raise ValueError('ZPK_BASE must be an absolute linker symbol')
    found = allocated_sections(elf)
    load, blocks_on_wire, body_size, image_size = blocks(elf, found, at)
    hook_secs = [i for i, s in enumerate(elf.sections) if elf.secname(s) == '.zhooks']
    if len(hook_secs) > 1:
        raise ValueError('multiple .zhooks sections')
    fixups, meta = relocations(elf, at, load, hook_secs[0] if hook_secs else None)
    plans = hook_records(elf, at, load, meta, mem, vendor) if hook_secs else []
    records = blocks_on_wire + fixups
    bindings = _linked_bindings(elf_path, elf, found)
    manifest = InterfaceManifest(target.name, target.kind, tuple(b.interface for b in bindings.exports),
                                 tuple(b.interface for b in bindings.imports))
    if bindings.imports and bindings.imports[0].address != at + image_size - WORD * len(bindings.imports):
        raise ValueError('linked imports must occupy the final writable words of the ZPK image')
    if target.role is Role.MONITOR:
        if elf.symbols.get('_zoib_info', (None,))[0] != info:
            raise ValueError('MONITOR must link against this resident image')
    elif target.role is Role.MODULE:
        _, data = found.get('.data', (None, None))
        desc, end = (elf.symbols.get(n, (None,))[0] for n in ('_zpk_descriptors', 'zpk_descriptors_end'))
        if data is None or data[5] < zmods.ZMOD_SIZE or desc != data[3] or end != desc + zmods.ZMOD_SIZE:
            raise ValueError('expected exactly one module descriptor at DATA base')
    metrics, nmetric = metric_table(elf, found, at)
    init = text_entry(elf, found, '_zoib_init', at)
    retire = text_entry(elf, found, '_zoib_retire', at)
    interfaces = manifest.provides + manifest.requires
    size = (C['CONTRACT_HEADER'] + INTERFACE.size * len(interfaces) +
            RECORD.size * len(records) + HOOK.size * len(plans) + body_size)
    if size > ARENA_BYTES:
        raise ValueError('ZPK file exceeds the package arena')
    body = bytearray(body_size)
    for index, _, offset, extent in load:
        if offset < body_size:  # Omitted writable storage starts at or after this end.
            body[offset:offset + extent] = section_bytes(elf, elf.sections[index])
    for kind, place, _ in fixups:
        zero = value_bytes(kind, 0)
        body[place:place + len(zero)] = zero
    header = HEADER.pack(C['MAGIC'], C['VERSION'], size, image_size, build_id, 0,
                         len(blocks_on_wire), len(fixups), len(plans), manifest.name.encode('ascii'),
                         C['INTERFACES_ABI'], len(manifest.provides), len(manifest.requires))
    contract = CONTRACT.pack(manifest.kind.encode('ascii'), init, retire, metrics, nmetric)
    declarations = b''.join(INTERFACE.pack(i.name.encode('ascii'), i.version, i.slots) for i in interfaces)
    wire_records = b''.join(RECORD.pack(*r) for r in records) + b''.join(HOOK.pack(*h) for h in plans)
    wire = bytearray(header + contract + declarations + wire_records + body)
    struct.pack_into('<I', wire, C['SUM_OFFSET'], checksum(wire))
    pkg = parse_package(bytes(wire), build_id)
    return LinkedPackage(pkg, bindings, package_quality(elf, target.filename), check_target(pkg, target))
