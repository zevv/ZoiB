"""ZPK v4 wire format and build-time validation."""
from dataclasses import dataclass
from enum import IntEnum
from typing import NamedTuple
import re
import struct
import zlib

import base

C = dict(MAGIC=0x024b505a, VERSION=4, INTERFACES_ABI=3,
         HOOK_SIZE=16, NO_TRAMP=0xffffffff, JUMP=0xfffffffe, POINTER=0xfffffffd,
         WORD32=0xfffffffc, WORD16=0xfffffffb, TRY16=0xfffffffa, JUMP_IF=0x80000000,
         CONTRACT_HEADER=88, INTERFACE_SIZE=12, HEADER=64,
         NAME_SIZE=8, KIND_SIZE=8, RECORD=12, METRIC=16,
         ALIGN=32, TEXT=1, DATA=2, ABS32=1, LUIMM16=2,
         HUIMM16=3, TRAMP_SIZE=18,
         MAGIC_OFFSET=0, VERSION_OFFSET=4, SIZE_OFFSET=8, IMAGE_SIZE_OFFSET=12,
         BUILD_OFFSET=16, BUILD_SIZE=16, SUM_OFFSET=32, NBLOCK_OFFSET=36,
         NFIX_OFFSET=40, NHOOK_OFFSET=44, NAME_OFFSET=48, ABI_OFFSET=56,
         PROVIDES_OFFSET=60, REQUIRES_OFFSET=62,
         KIND_OFFSET=64, INIT_OFFSET=72, RETIRE_OFFSET=76,
         METRICS_OFFSET=80, NMETRIC_OFFSET=84)
# The package arena ends at the start of ZBX (firmware/boot/zoib.h and firmware/boot/stage1.h).
SD_BASE, SD_LOAD_MIN, SD_END = 0xff0000, 0xef0000, 0x1000000
ARENA_BYTES = SD_BASE - SD_LOAD_MIN
_U32_MAX = 0xffffffff
HEADER = struct.Struct('<4I16s4I8sI2H')
DEP = struct.Struct('<8s')
CONTRACT = struct.Struct('<8sIIII')
# The fields of HEADER, then of CONTRACT, in wire order. C holds their offsets.
FIELDS = ('MAGIC', 'VERSION', 'SIZE', 'IMAGE_SIZE', 'BUILD', 'SUM', 'NBLOCK', 'NFIX',
          'NHOOK', 'NAME', 'ABI', 'PROVIDES', 'REQUIRES', 'KIND', 'INIT', 'RETIRE',
          'METRICS', 'NMETRIC')
INTERFACE = struct.Struct('<8sHH')
RECORD = struct.Struct('<3I')
# struct zmetric: name, format, scope, form, spare, target.
METRIC = struct.Struct('<8s4BI')
METRIC_VERSION, METRIC_UINT32 = 1, 1
PACKAGE_SCOPE, INSTANCE_SCOPE = 1, 2
VARIABLE_FORM, FUNCTION_FORM = 1, 2
HOOK = struct.Struct('<4I')
STACK_LOADS = struct.pack('<2I', *base.ENTRY_WORDS)


def canonical_name(name: str) -> str:
    if re.fullmatch(r'[A-Za-z0-9_-]{1,8}', name) is None:
        raise ValueError('invalid ZPK name %r' % name)
    return name.upper()


def wire_name(raw: bytes) -> str:
    name = raw.rstrip(b'\0').decode('ascii')
    if canonical_name(name) != name:
        raise ValueError('noncanonical ZPK wire name %r' % raw)
    return name


@dataclass(frozen=True)
class Interface:
    name: str
    version: int
    slots: int

    def __post_init__(self):
        object.__setattr__(self, 'name', canonical_name(self.name))
        if any(type(n) is not int or not 1 <= n <= 0xffff for n in (self.version, self.slots)):
            raise ValueError('invalid interface version or table size')


@dataclass(frozen=True)
class InterfaceManifest:
    """Runtime interface contract: kind is a label, not a dispatch key."""
    name: str
    kind: str
    provides: tuple[Interface, ...] = ()
    requires: tuple[Interface, ...] = ()

    def __post_init__(self):
        object.__setattr__(self, 'name', canonical_name(self.name))
        object.__setattr__(self, 'provides', tuple(self.provides))
        object.__setattr__(self, 'requires', tuple(self.requires))
        if len(self.provides) > 0xffff or len(self.requires) > 0xffff:
            raise ValueError('ZPK declaration count exceeds its u16 field')
        ids = self.provides + self.requires
        if (not isinstance(self.kind, str) or not re.fullmatch(r'[ -~]{1,8}', self.kind)
                or not all(isinstance(i, Interface) for i in ids) or len({i.name for i in ids}) != len(ids)):
            raise ValueError('invalid ZPK interface manifest')

    @property
    def filename(self):
        return self.name.lower() + '.zpk'


@dataclass(frozen=True)
class Metadata:
    manifest: InterfaceManifest
    build_id: bytes
    runtime_abi: int
    size: int
    image_size: int
    checksum: int
    nblock: int
    nfix: int
    nhook: int
    init: int | None = None
    retire: int | None = None
    metrics: int = 0
    nmetric: int = 0

    @property
    def records_offset(self):
        m = self.manifest
        return C['CONTRACT_HEADER'] + INTERFACE.size * (len(m.provides) + len(m.requires))

    @property
    def body_offset(self):
        return self.records_offset + RECORD.size * (self.nblock + self.nfix) + HOOK.size * self.nhook


def parse_metadata(prefix: bytes, total: int, build_id: bytes | None) -> Metadata:
    """Check only the header and contract, even if the whole file is available.

    ``total`` is the actual file length, not a destination capacity.
    """
    if type(total) is not int or not HEADER.size <= len(prefix) <= total <= _U32_MAX:
        raise ValueError('invalid ZPK prefix or file size')
    (magic, version, size, loaded, build, adler, blocks, fixes, active,
     name, abi, nprov, nreq) = HEADER.unpack_from(prefix)
    if (magic, version, size) != (C['MAGIC'], C['VERSION'], total):
        raise ValueError('invalid ZPK magic, format version or file size')
    if build_id is not None and build != build_id:
        raise ValueError('ZPK does not match the resident build')
    if abi != C['INTERFACES_ABI'] or not loaded or not 1 <= blocks <= 2:
        raise ValueError('invalid ZPK runtime ABI, record counts or image size')
    records = C['CONTRACT_HEADER'] + INTERFACE.size * (nprov + nreq)
    if records > len(prefix):
        raise ValueError('truncated ZPK interface contract')
    # The prefix may contain only the contract. Bound both record runs by
    # the actual file length before using the counts to compute offsets.
    remaining = total - records
    if fixes > remaining // RECORD.size - blocks:
        raise ValueError('truncated ZPK block or fixup records')
    remaining -= RECORD.size * (blocks + fixes)
    if active > remaining // HOOK.size:
        raise ValueError('truncated ZPK hook records')
    if remaining - HOOK.size * active > loaded:
        raise ValueError('invalid ZPK file-backed image size')
    label, init, retire, metrics, nmetric = CONTRACT.unpack_from(prefix, HEADER.size)
    if (nmetric and (metrics & 3 or metrics + METRIC.size * nmetric > loaded)) or (not nmetric and metrics):
        raise ValueError('invalid ZPK metric table extent')
    ids = tuple(Interface(wire_name(n), v, slots) for n, v, slots in
                INTERFACE.iter_unpack(prefix[C['CONTRACT_HEADER']:records]))
    manifest = InterfaceManifest(wire_name(name), label.rstrip(b'\0').decode('ascii'), ids[:nprov], ids[nprov:])
    return Metadata(manifest, build, abi, total, loaded, adler, blocks, fixes, active,
                    None if init == 0xffffffff else init, None if retire == 0xffffffff else retire,
                    metrics, nmetric)


def align(n):
    return (n + C['ALIGN'] - 1) & -C['ALIGN']


def fits(at, n, lo, size):
    return lo <= at and at + n <= lo + size


def value_bytes(kind, value):
    if kind == C['ABS32']:
        return struct.pack('<I', value)
    return struct.pack('<H', value >> 16 if kind == C['HUIMM16'] else value & 0xffff)


def checksum(raw):
    pos = C['SUM_OFFSET']
    return zlib.adler32(raw[pos + 4:], zlib.adler32(raw[:pos]))


class HookKind(IntEnum):
    # Linked declaration kinds. On the wire, ENTRY and JUMP_IF carry offsets.
    CALL = 1
    ENTRY = 3
    JUMP = 4
    POINTER = 5
    WORD32 = 6
    WORD16 = 7
    TRY16 = 8
    JUMP_IF = 9

    @property
    def literal(self):
        return self in (HookKind.WORD32, HookKind.WORD16, HookKind.TRY16)


_FIXED_HOOKS = {C[k.name]: k for k in (HookKind.JUMP, HookKind.POINTER, HookKind.WORD32,
                                       HookKind.WORD16, HookKind.TRY16)}
_FIXED_HOOKS[C['NO_TRAMP']] = HookKind.CALL


class Hook(NamedTuple):
    site: int
    expected: int
    target: int  # local TEXT offset or a literal replacement
    trampoline: int  # ENTRY trampoline offset or reserved tag

    @property
    def is_entry(self):
        return self.trampoline < C['JUMP_IF']

    @property
    def kind(self) -> HookKind:
        if self.is_entry:
            return HookKind.ENTRY
        return _FIXED_HOOKS.get(self.trampoline, HookKind.JUMP_IF)

    @property
    def handlers(self):
        if self.kind.literal:
            return ()
        if self.kind == HookKind.JUMP_IF:
            return self.target, self.trampoline - C['JUMP_IF']
        return (self.target,)


def trampoline(site):
    resume = site + 8
    return struct.pack('<HHHH', 0xe10a, resume & 0xffff, 0xe14a, resume >> 16) + STACK_LOADS + b'\x52\0'


@dataclass(frozen=True)
class Package:
    raw: bytes
    metadata: Metadata
    fixups: tuple[tuple[int, int, int], ...]
    data_offset: int
    hooks: tuple[Hook, ...]
    metrics: tuple['Metric', ...] = ()


class Metric(NamedTuple):
    name: str
    scope: int
    form: int
    word: int  # image offset of a relocated target, else the stored value


def parse_metrics(stored: bytes, meta: Metadata, fixups, text: int, data: int) -> tuple[Metric, ...]:
    """Only local pointers need relocation, not stock addresses or state offsets."""
    start, end = meta.metrics, meta.metrics + METRIC.size * meta.nmetric
    if meta.nmetric and (start < data or end > len(stored)):
        raise ValueError('ZPK metric table outside file-backed DATA')
    targets = {place: target for kind, place, target in fixups if start <= place < end}
    if any(kind != C['ABS32'] or (place - start) % METRIC.size != METRIC.size - 4
           for kind, place, _ in fixups if start <= place < end):
        raise ValueError('ZPK metric table relocation outside a record pointer')
    found = []
    for at in range(start, end, METRIC.size):
        raw, fmt, scope, form, spare, word = METRIC.unpack_from(stored, at)
        name = raw.rstrip(b'\0')
        if (re.fullmatch(rb'[A-Za-z0-9_]{1,8}', name) is None or raw[len(name):].strip(b'\0')):
            raise ValueError(f'invalid metric name {raw!r}')
        label = name.decode('ascii')
        target = targets.get(at + METRIC.size - 4)
        if fmt != METRIC_VERSION | METRIC_UINT32 << 4 or spare:
            raise ValueError(f'metric {label}: unknown version or type')
        if scope not in (PACKAGE_SCOPE, INSTANCE_SCOPE) or form not in (VARIABLE_FORM, FUNCTION_FORM):
            raise ValueError(f'metric {label}: invalid scope or form')
        if form == FUNCTION_FORM:
            if target is None or target & 1 or not fits(target, 2, 0, text):
                raise ValueError(f'metric {label}: function outside TEXT')
        elif scope == INSTANCE_SCOPE:
            if target is not None or word & 3:
                raise ValueError(f'metric {label}: invalid state offset')
        elif target is not None:
            if target & 3 or not fits(target, 4, data, meta.image_size - data):
                raise ValueError(f'metric {label}: variable outside DATA')
        elif not word or word & 3 or SD_LOAD_MIN <= word < SD_END:
            raise ValueError(f'metric {label}: invalid absolute address')
        if any(m.name == label for m in found):
            raise ValueError(f'duplicate metric {label}')
        found.append(Metric(label, scope, form, word if target is None else target))
    return tuple(found)


def check_base(at: int, size: int) -> None:
    if (type(at) is not int or type(size) is not int or at < 0 or at & (C['ALIGN'] - 1)
            or not 0 < size <= _U32_MAX - at):
        raise ValueError('invalid ZPK link/load base or image size')


def parse_package(raw: bytes, bid: bytes) -> Package:
    """Validate the serialized package before publication."""
    if len(raw) > ARENA_BYTES:
        raise ValueError('ZPK file exceeds the package arena')
    meta = parse_metadata(raw, len(raw), bid)
    manifest = meta.manifest
    if meta.image_size > ARENA_BYTES:
        raise ValueError(f'{manifest.filename}: image exceeds the package arena')
    if checksum(raw) != meta.checksum:
        raise ValueError(f'{manifest.filename}: checksum mismatch')
    start = meta.records_offset
    fixes = start + RECORD.size * meta.nblock
    hooks = fixes + RECORD.size * meta.nfix
    stored = raw[meta.body_offset:]
    size = meta.image_size
    end, last, text, data = 0, 0, 0, size
    for kind, off, n in RECORD.iter_unpack(raw[start:fixes]):
        if (not n or off != align(end) or off + n > size or kind <= last or
                kind not in (C['TEXT'], C['DATA']) or any(stored[end:off])):
            raise ValueError('invalid ZPK TEXT/DATA layout')
        if kind == C['TEXT']:
            if n & 1 or n > len(stored):
                raise ValueError('invalid or truncated ZPK TEXT')
            text = n
        else:
            data = off
        end, last = off + n, kind
    if end != size:
        raise ValueError('invalid ZPK image extent')

    # Each import binds one target pointer at the end of writable DATA.
    # Even zero-valued file bytes are not allowed in these slots.
    if manifest.requires:
        imports = size - 4 * len(manifest.requires)
        if imports & 3 or imports < data or imports < len(stored):
            raise ValueError('invalid ZPK import storage')

    trampolines = []
    n = C['TRAMP_SIZE']
    plans = tuple(Hook(*r) for r in HOOK.iter_unpack(raw[hooks:meta.body_offset]))
    end = base.layout.CODE_START
    for h in plans:
        half = h.kind in (HookKind.WORD16, HookKind.TRY16)
        span = 12 if h.is_entry else 2 if half else 4
        if (h.site < end or h.site % (2 if half else 4)
                or any(t & 1 or not fits(t, 2, 0, text) for t in h.handlers)):
            raise ValueError('invalid ZPK hook site or target')
        end = h.site + span
        if h.kind == HookKind.POINTER:
            if (h.site, h.expected) != tuple(base.FIRMWARE[k] for k in base.layout.CALLBACK):
                raise ValueError('invalid ZPK callback slot or target')
            continue
        if end > base.layout.CODE_END:
            raise ValueError('ZPK hook outside firmware code')
        if h.kind.literal:
            if h.target == h.expected or (half and (h.target | h.expected) > 0xffff):
                raise ValueError('invalid ZPK instruction replacement')
            continue
        if h.is_entry:
            orig = h.trampoline
            if (h.expected & 0xfc07ffff != 0x6802ac09 or orig & 1 or not fits(orig, n, 0, text)
                    or stored[orig:orig + n] != trampoline(h.site)
                    or any(orig <= t < orig + n for other in plans for t in other.handlers)
                    or any(abs(orig - other) < n for other in trampolines)):
                raise ValueError('invalid ZPK ENTRY guard or trampoline')
            trampolines.append(orig)
        elif h.kind != HookKind.CALL:
            if not h.expected:
                raise ValueError('missing ZPK jump guard')
        elif h.expected & 1 or not base.layout.CODE_START <= h.expected < base.layout.CODE_END:
            raise ValueError('invalid ZPK CALL destination')

    fixups = tuple(RECORD.iter_unpack(raw[fixes:hooks]))
    prev = 0
    for kind, place, target in fixups:
        if not (fits(target, 1, 0, text) or fits(target, 1, data, size - data)):
            raise ValueError('ZPK fixup target outside load blocks')
        if kind == C['ABS32']:
            span = place
            if place & 3 or place < data or place + 4 > len(stored) or any(stored[place:place + 4]):
                raise ValueError('invalid ZPK ABS32 fixup')
        elif kind in (C['LUIMM16'], C['HUIMM16']):
            span = place - 2
            op = 0xe100 if kind == C['LUIMM16'] else 0xe140
            if (place & 1 or not fits(span, 4, 0, text) or
                    struct.unpack_from('<H', stored, span)[0] & 0xffe0 != op or any(stored[place:place + 2])):
                raise ValueError('invalid ZPK Blackfin half-load fixup')
        else:
            raise ValueError('unknown ZPK fixup kind')
        if span < prev or any(span < start + n and start < span + 4 for start in trampolines):
            raise ValueError('overlapping or unordered ZPK fixups')
        prev = span + 4
    for entry, name in ((meta.init, 'initializer'), (meta.retire, 'retirement entry point')):
        if entry is not None and (entry & 1 or not fits(entry, 2, 0, text)):
            raise ValueError(f'invalid ZPK {name}')
    table_end = data + 4 * sum(i.slots for i in manifest.provides)
    callbacks = {place for k, place, target in fixups if k == C['ABS32'] and not target & 1
                 and fits(target, 2, 0, text)}
    if (manifest.provides and table_end > len(stored)) or any(p not in callbacks for p in range(data, table_end, 4)):
        raise ValueError('invalid ZPK interface table')
    metrics = parse_metrics(stored, meta, fixups, text, data)
    return Package(raw, meta, fixups, data, plans, metrics)
