"""Build-only C ABI evidence from a final Blackfin C or C++ link with DWARF-4.

Use the matching GNU readelf. The final linker owns the import range; the
packer owns image offsets, fixups, and serialization. This module owns only
compiled table/storage evidence and same-build type comparison. It does not
verify implementations or infer ABI facts GCC does not emit. For example,
GCC's DWARF-4 can describe an ordinary and a packed single-member struct
identically despite different alignment. All contributors must use the
ordinary target C layout/calling convention; matching DWARF evidence does
not establish that precondition or prove full ABI compatibility.
"""

from dataclasses import dataclass, field
import os
from pathlib import Path
import re
import struct
import subprocess
from types import MappingProxyType
from typing import Mapping

from image import Elf
from wire import Interface


class AbiError(ValueError):
    """Missing, unsupported, or incompatible ABI evidence."""


_WORD = 4
_CPP = 0x04  # GCC emits DW_LANG_C_plus_plus for -std=c++20 -gdwarf-4.
_IMPORT_SECTION = '.zoib_imports'
_TAG = re.compile(r'zoib_([A-Z0-9_]+)_v([1-9][0-9]*)')
_DIE = re.compile(r'\s*<(\d+)><([0-9a-f]+)>: Abbrev Number: (\d+)(?: \(DW_TAG_(\w+)\))?')
_ATTR = re.compile(r'\s*<[0-9a-f]+>\s+DW_AT_(\w+)\s*:\s*(.*)')
_CONST = re.compile(r'\((?:data[1248]|[us]data|flag(?:_present)?)\) (-?(?:0x[0-9a-f]+|[0-9]+))(?:\s+\([^\n]*\))?')
_NAME = re.compile(r'(?:\(string\)|\(strp\) \(offset: (?:0|0x[0-9a-f]+)\):) (.+)')
_REF = re.compile(r'\(ref[1248]\) <0x([0-9a-f]+)>(?:,.*)?')
_ADDR = re.compile(r'\(exprloc\) 5 byte block: 3 (?:[0-9a-f]{1,2} ){3}[0-9a-f]{1,2}\s+\(DW_OP_addr: ([0-9a-f]+)\)')
_QUALIFIERS = frozenset({'const_type', 'volatile_type', 'restrict_type', 'atomic_type'})
_PROVENANCE = frozenset({'decl_file', 'decl_line', 'decl_column', 'sibling'})
_SYMBOL = struct.Struct('<IIIBBH')


@dataclass
class _Die:
    offset: int
    unit: int
    kind: str
    attrs: dict[str, str] = field(default_factory=dict)
    children: list['_Die'] = field(default_factory=list)

    def error(self, detail: str) -> AbiError:
        return AbiError(f'DWARF DIE 0x{self.offset:x} ({self.kind}): {detail}')

    def check(self, *allowed: str) -> None:
        if self.num('declaration', 0):
            raise self.error('incomplete declaration')
        extra = self.attrs.keys() - _PROVENANCE - {'declaration'} - set(allowed)
        if extra:
            raise self.error('unsupported evidence: ' + ', '.join('DW_AT_' + k for k in sorted(extra)))

    def num(self, key: str, default: int | None = None) -> int:
        if key not in self.attrs and default is not None:
            return default
        value = _CONST.fullmatch(self.attrs.get(key, ''))
        if value is None:
            raise self.error(f'missing or nonconstant DW_AT_{key}')
        text = value[1]
        return int(text, 16 if '0x' in text else 10)

    def name(self, key: str = 'name') -> str:
        if key not in self.attrs:
            return ''
        value = _NAME.fullmatch(self.attrs[key])
        if value is None:
            raise self.error(f'unsupported DW_AT_{key} string')
        return value[1]

    def ref(self, key: str = 'type', *, optional: bool = False) -> int | None:
        if optional and key not in self.attrs:
            return None
        value = _REF.fullmatch(self.attrs.get(key, ''))
        if value is None:
            raise self.error(f'missing or unsupported DW_AT_{key} reference')
        return int(value[1], 16)

    def align(self) -> int:
        if 'alignment' not in self.attrs:
            return 0  # no alignment evidence, not an inferred alignment
        n = self.num('alignment')
        if n <= 0 or n & (n - 1):
            raise self.error('invalid alignment')
        return n

    def leaf(self) -> None:
        if self.children:
            raise self.error('unexpected child DIE')


def _dwarf(path: Path) -> dict[int, _Die]:
    run = subprocess.run(['bfin-elf-readelf', '-W', '--debug-dump=no-follow-links', '--debug-dump=info', path],
                         env={**os.environ, 'LC_ALL': 'C'}, capture_output=True, text=True, check=False)
    if run.returncode or run.stderr:
        raise AbiError(f'readelf rejected DWARF: {run.stderr.strip() or run.returncode}')
    nodes: dict[int, _Die] = {}
    stack: list[_Die] = []
    header: list[str] = []
    current = None
    for line in run.stdout.splitlines():
        text = line.strip()
        if not text or text == 'Contents of the .debug_info section:':
            continue
        if text.startswith('Compilation Unit @ offset '):
            if header or len(stack) > 1:
                raise AbiError('unterminated DWARF compilation unit')
            stack.clear()
            current = None
            header = [text]
        elif header and text.startswith(('Length:', 'Version:', 'Abbrev Offset:', 'Pointer Size:')):
            if text.startswith('Version:') and text.split() != ['Version:', '4']:
                raise AbiError('expected 32-bit DWARF-4 C compilation units')
            header.append(text)
        elif match := _DIE.fullmatch(line):
            depth, off, abbr = int(match[1]), int(match[2], 16), int(match[3])
            kind = match[4]
            if not depth:
                if (kind != 'compile_unit' or not any(re.fullmatch(r'Version:\s+4', h) for h in header) or
                        not any(re.fullmatch(r'Pointer Size:\s+4', h) for h in header) or
                        not any(h.startswith('Length:') and h.endswith('(32-bit)') for h in header)):
                    raise AbiError('expected 32-bit DWARF-4 C compilation units with 4-byte pointers')
                header = []
            elif header or not stack or depth > len(stack):
                raise AbiError(f'invalid DWARF DIE nesting at 0x{off:x}')
            del stack[depth:]
            current = None
            if abbr:
                if not kind or off in nodes:
                    raise AbiError(f'invalid or duplicate DWARF DIE at 0x{off:x}')
                current = nodes[off] = _Die(off, stack[0].unit if stack else off, kind)
                if stack:
                    stack[-1].children.append(current)
                stack.append(current)
        elif match := _ATTR.fullmatch(line):
            if current is None or match[1] in current.attrs:
                raise AbiError(f'misplaced or duplicate DWARF attribute: {text}')
            current.attrs[match[1]] = match[2]
        else:
            raise AbiError(f'unrecognized DWARF evidence: {text}')
    if not nodes or header or len(stack) > 1:
        raise AbiError('missing or incomplete DWARF-4 .debug_info')
    return nodes


@dataclass(frozen=True)
class _Member:
    die: _Die
    offset: int  # bits
    width: int   # bits, including explicit bit width
    bitfield: bool

    def facts(self) -> tuple[object, ...]:
        return (self.die.name(), self.offset, self.width, self.bitfield,
                self.die.num('byte_size', 0), self.die.align())


@dataclass(frozen=True)
class _Shape:
    facts: tuple[object, ...]
    edges: tuple[tuple[str, int | None], ...] = ()


class _Types:
    def __init__(self, nodes: dict[int, _Die]):
        self.nodes = nodes
        self.sizes: dict[int, int] = {}
        self.shapes: dict[int | None, _Shape] = {None: _Shape(('void',))}

    def get(self, ref: int | None) -> _Die:
        if ref not in self.nodes:
            raise AbiError(f'missing DWARF type DIE {hex(ref) if ref is not None else "(void)"}')
        return self.nodes[ref]

    def follow(self, die: _Die, key: str = 'type', *, optional: bool = False) -> _Die | None:
        ref = die.ref(key, optional=optional)
        if ref is None:
            return None
        target = self.get(ref)
        if target.unit != die.unit:
            raise die.error(f'DW_AT_{key} leaves its compilation unit')
        return target

    def target(self, die: _Die, *, optional: bool = False) -> int | None:
        target = self.follow(die, optional=optional)
        return self.unwrap(target) if target is not None else None

    def unwrap(self, die: _Die, qualifiers: frozenset[str] = frozenset()) -> int | None:
        seen = set()
        while die.kind in qualifiers or (die.kind == 'typedef' and 'alignment' not in die.attrs):
            if die.offset in seen:
                raise die.error('cyclic type aliases/qualifiers')
            seen.add(die.offset)
            die.check('name', 'type')
            die.leaf()
            target = self.follow(die, optional=die.kind in _QUALIFIERS)
            if target is None:
                return None
            die = target
        return die.offset

    def size(self, ref: int | None, active: frozenset[int] = frozenset()) -> int:
        die = self.get(ref)
        if die.offset in self.sizes:
            return self.sizes[die.offset]
        if die.offset in active:
            raise die.error('cyclic object type')
        if die.kind in _QUALIFIERS or die.kind == 'typedef':
            n = self.size(self.target(die), active | {die.offset})
        elif die.kind == 'array_type':
            n = self.size(self.target(die), active | {die.offset})
            for count in self.dimensions(die):
                n *= count
            if die.num('byte_size', n) != n:
                raise die.error('array size disagrees with dimensions')
        else:
            n = die.num('byte_size')
        if not 0 < n <= 0xffffffff:
            raise die.error('invalid object size')
        self.sizes[die.offset] = n
        return n

    def dimensions(self, die: _Die) -> tuple[int, ...]:
        counts = []
        for dim in die.children:
            if dim.kind != 'subrange_type':
                raise dim.error('expected an array dimension')
            dim.check('type', 'lower_bound', 'upper_bound', 'count')
            dim.leaf()
            if not (dim.attrs.keys() & {'count', 'upper_bound'}):
                raise dim.error('flexible or dynamic array dimension lacks a static bound')
            index = self.get(self.target(dim))
            if index.kind != 'base_type' or index.num('encoding') not in (5, 6, 7, 8):
                raise dim.error('invalid array index type')
            if dim.num('lower_bound', 0) != 0 or ('count' in dim.attrs and 'upper_bound' in dim.attrs):
                raise dim.error('unsupported array bounds')
            count = dim.num('count') if 'count' in dim.attrs else dim.num('upper_bound') + 1
            if count <= 0:
                raise dim.error('unsupported empty array dimension')
            counts.append(count)
        if not counts:
            raise die.error('missing array dimensions')
        return tuple(counts)

    def check_tag(self, die: _Die, *allowed: str) -> None:
        # GCC gives a typedef of an anonymous aggregate/enum a C++ linkage
        # name. Verify it against the typedef; it is not a C tag or ABI fact.
        if 'linkage_name' in die.attrs and not die.name() and self.get(die.unit).num('language') == _CPP:
            link = die.name('linkage_name')
            if any(d.kind == 'typedef' and d.unit == die.unit and d.name() and
                   link == f'{len(d.name())}{d.name()}' and d.ref() == die.offset for d in self.nodes.values()):
                allowed += ('linkage_name',)
        die.check('name', 'byte_size', 'alignment', *allowed)

    def members(self, die: _Die) -> tuple[_Member, ...]:
        if die.kind not in ('structure_type', 'union_type'):
            raise die.error('expected a C struct or union')
        self.check_tag(die, 'export_symbols')
        size = self.size(die.offset) * 8
        members, names, end = [], set(), 0
        for m in die.children:
            # C++ nests an inline aggregate's type DIE beside its member.
            # Follow and validate that type via the member, not as extra storage.
            if (m.kind in ('structure_type', 'union_type') and not m.name() and
                    self.get(die.unit).num('language') == _CPP and
                    any(c.kind == 'member' and self.target(c) == m.offset for c in die.children)):
                continue
            if m.kind != 'member':
                raise m.error('expected a data member')
            m.check('name', 'type', 'alignment', 'data_member_location', 'byte_size',
                    'bit_size', 'bit_offset', 'data_bit_offset')
            m.leaf()
            target = self.target(m)
            n = self.size(target)
            name = m.name()
            bits = 'bit_size' in m.attrs
            default = 0 if die.kind == 'union_type' or 'data_bit_offset' in m.attrs else None
            at = m.num('data_member_location', default) * 8
            if bits:
                width = m.num('bit_size')
                if 'byte_size' in m.attrs and not 0 < m.num('byte_size') <= n:
                    raise m.error('invalid bitfield storage unit')
                if 'data_bit_offset' in m.attrs:
                    if 'bit_offset' in m.attrs or 'data_member_location' in m.attrs:
                        raise m.error('ambiguous bitfield position')
                    at = m.num('data_bit_offset')
                else:
                    high = m.num('bit_offset')
                    low = m.num('byte_size') * 8 - high - width
                    if high < 0 or low < 0:
                        raise m.error('invalid bitfield storage')
                    at += low  # DWARF-4 offset from the high end of a little-endian word
                if not 0 < width <= n * 8:
                    raise m.error('invalid bitfield width')
            else:
                if m.attrs.keys() & {'byte_size', 'bit_offset', 'data_bit_offset'}:
                    raise m.error('unexpected bitfield geometry')
                width = n * 8
            if (at < 0 or at + width > size or (die.kind == 'union_type' and at != 0) or
                    (die.kind == 'structure_type' and at < end)):
                raise m.error('member outside or overlapping its aggregate layout')
            if name in names or (not name and self.get(target).kind not in ('structure_type', 'union_type')):
                raise m.error('duplicate or missing member name')
            if name:
                names.add(name)
            end = at + width
            members.append(_Member(m, at, width, bits))
        if not members:
            raise die.error('empty or incomplete aggregate')
        return tuple(members)

    def describe(self, die: _Die) -> _Shape:
        k, a = die.kind, die.align()
        if k in ('structure_type', 'union_type'):
            members = self.members(die)
            facts = (k, die.name(), self.size(die.offset), a, tuple(m.facts() for m in members))
            edges = tuple((f'.{m.die.name() or f"<anonymous {i}>"}', self.target(m.die))
                          for i, m in enumerate(members))
            return _Shape(facts, edges)
        if k == 'enumeration_type':
            self.check_tag(die, 'type', 'encoding')
            size, encoding = self.size(die.offset), die.num('encoding')
            ref = self.target(die)
            underlying = self.get(ref)
            if (size not in (1, 2, 4, 8) or underlying.kind != 'base_type' or self.size(ref) != size or
                    underlying.num('encoding') != encoding or encoding not in (5, 6, 7, 8)):
                raise die.error('inconsistent enum representation')
            signed = encoding in (5, 6)
            limit = 1 << (size * 8 - signed)
            values = {}
            for item in die.children:
                item.check('name', 'const_value')
                item.leaf()
                name, value = item.name(), item.num('const_value')
                if (item.kind != 'enumerator' or not name or name in values or
                        not (-limit if signed else 0) <= value < limit):
                    raise item.error('invalid enum member')
                values[name] = value
            if not values:
                raise die.error('empty or incomplete enum')
            return _Shape((k, die.name(), size, encoding, a, tuple(sorted(values.items()))),
                          ((' enum base', ref),))
        if k == 'array_type':
            die.check('type', 'byte_size', 'alignment')
            return _Shape((k, self.size(die.offset), self.dimensions(die), a), ((' element', self.target(die)),))
        if k == 'subroutine_type':
            die.check('type', 'prototyped', 'calling_convention')
            # C++ has no unprototyped functions. GCC omits DW_AT_prototyped there.
            if die.num('prototyped', int(self.get(die.unit).num('language') == _CPP)) != 1:
                raise die.error('unprototyped function type')
            result = self.target(die, optional=True)
            if result is not None:
                self.object_parameter(result, die)
            params: list[tuple[str, int | None]] = [(' return', result)]
            varargs = False
            for index, param in enumerate(die.children):
                param.leaf()
                if param.kind == 'unspecified_parameters' and index > 0 and index == len(die.children) - 1:
                    param.check()
                    varargs = True
                elif param.kind == 'formal_parameter':
                    param.check('type', 'name')
                    ref = self.target(param)
                    self.object_parameter(ref, param)
                    params.append((f' arg {index + 1}', ref))
                else:
                    raise param.error('invalid function parameter list')
            return _Shape((k, die.num('calling_convention', 0), varargs), tuple(params))
        die.leaf()
        if k == 'base_type':
            die.check('name', 'byte_size', 'encoding', 'alignment')
            if not die.name() or die.num('encoding') not in (2, 3, 4, 5, 6, 7, 8):
                raise die.error('unsupported target scalar type')
            return _Shape((k, die.name(), self.size(die.offset), die.num('encoding'), a))
        if k == 'pointer_type':
            die.check('byte_size', 'type', 'alignment')
            if self.size(die.offset) != _WORD:
                raise die.error('not a 32-bit target pointer')
            return _Shape((k, _WORD, a), ((' pointee', self.target(die, optional=True)),))
        if k in _QUALIFIERS:
            quals = set()
            q = die
            while q.kind in _QUALIFIERS:
                q.check('type')
                q.leaf()
                if q.kind in quals:
                    raise q.error('duplicate or cyclic type qualifier')
                quals.add(q.kind)
                next_ref = self.target(q, optional=True)
                if next_ref is None:
                    break
                q = self.get(next_ref)
            return _Shape(('qualifiers', tuple(sorted(quals))), ((' qualified type', next_ref),))
        if k == 'typedef':  # only explicit alignment survives typedef normalization
            die.check('name', 'type', 'alignment')
            return _Shape((k, a), ((' aliased type', self.target(die)),))
        raise die.error('unsupported ABI type')

    def object_parameter(self, ref: int | None, die: _Die) -> None:
        root = self.get(self.unwrap(self.get(ref), _QUALIFIERS))
        if root.kind in ('array_type', 'subroutine_type'):
            raise die.error('function parameter/return is not a C object type')
        self.size(ref)

    def snapshot(self, root: int) -> dict[int | None, _Shape]:
        todo: list[int | None] = [root]
        result: dict[int | None, _Shape] = {}
        while todo:
            ref = todo.pop()
            if ref not in result:
                if ref not in self.shapes:
                    self.shapes[ref] = self.describe(self.get(ref))
                result[ref] = shape = self.shapes[ref]
                todo.extend(t for _, t in shape.edges)
        # A C recursive type needs both indirection and an aggregate tag.
        # Removing the outgoing edges of either must leave an acyclic graph.
        def acyclic(cut: tuple[str, ...], error: str) -> None:
            checked: set[int | None] = set()
            active: set[int | None] = set()

            def visit(ref: int | None) -> None:
                if ref in active:
                    raise self.get(ref).error(error)
                if ref in checked:
                    return
                active.add(ref)
                if result[ref].facts[0] not in cut:
                    for _, t in result[ref].edges:
                        visit(t)
                active.remove(ref)
                checked.add(ref)

            for ref in result:
                visit(ref)

        acyclic(('pointer_type',), 'cyclic by-value type')
        acyclic(('structure_type', 'union_type'), 'recursive type without an aggregate')
        return result


@dataclass(frozen=True, eq=False)
class Binding:
    interface: Interface
    address: int  # final linked address of the table (export) or pointer word (import)
    _root: int = field(repr=False)
    _shape: Mapping[int | None, _Shape] = field(repr=False)


@dataclass(frozen=True)
class Bindings:
    exports: tuple[Binding, ...]
    imports: tuple[Binding, ...]


def _table(types: _Types, die: _Die, address: int) -> Binding:
    name = _TAG.fullmatch(die.name())
    if name is None or die.kind != 'structure_type':
        raise die.error('expected struct zoib_<NAME>_v<version>')
    fields = types.members(die)
    for i, m in enumerate(fields):
        ptr = types.get(types.unwrap(types.get(types.target(m.die)), _QUALIFIERS))
        if (m.bitfield or not m.die.name() or m.offset != i * _WORD * 8 or m.width != _WORD * 8 or
                ptr.kind != 'pointer_type' or types.get(types.target(ptr)).kind != 'subroutine_type'):
            raise m.die.error('table slots must be contiguous named function pointers')
    if types.size(die.offset) != len(fields) * _WORD:
        raise die.error('table size does not match slots (padding)')
    try:
        interface = Interface(name[1], int(name[2]), len(fields))
    except ValueError as exc:
        raise die.error(f'unrepresentable interface tag or size: {die.name()}') from exc
    return Binding(interface, address, die.offset, MappingProxyType(types.snapshot(die.offset)))


def _import(types: _Types, ptr: _Die, address: int) -> Binding:
    if ptr.kind != 'pointer_type' or types.size(ptr.offset) != _WORD:
        raise ptr.error('expected a writable 32-bit import pointer')
    ptr.check('type', 'byte_size', 'alignment')
    ptr.leaf()
    if address % (ptr.align() or 1):
        raise ptr.error('import pointer violates its reported alignment')
    const = types.get(types.target(ptr))
    if const.kind != 'const_type':
        raise const.error('import must point to a const table')
    const.check('type')
    const.leaf()
    # The slot address is the pointer's storage, not the table's address.
    return _table(types, types.get(types.target(const)), address)


@dataclass(frozen=True)
class _Symbol:
    name: str
    at: int
    size: int
    section: int
    binding: int
    kind: int


def _symbols(elf: Elf) -> list[_Symbol]:
    # The shared ELF helper's name-keyed maps omit symbol types and collapse
    # same-named local objects; keep the individual final-link entries here.
    tables = [s for s in elf.sections if s[1] == 2]  # SHT_SYMTAB
    if len(tables) != 1:
        raise AbiError('ABI evidence requires one ELF symbol table')
    s = tables[0]
    if s[9] != _SYMBOL.size or s[5] % _SYMBOL.size or s[4] + s[5] > len(elf.raw):
        raise AbiError('malformed ELF symbol table')
    if not 0 < s[6] < len(elf.sections):
        raise AbiError('missing ELF symbol string table')
    strings = elf.sections[s[6]]
    if strings[1] != 3 or strings[4] + strings[5] > len(elf.raw):
        raise AbiError('malformed ELF symbol string table')
    names = elf.raw[strings[4]:strings[4] + strings[5]]
    result = []
    for n, at, size, info, _, sec in _SYMBOL.iter_unpack(elf.raw[s[4]:s[4] + s[5]]):
        if n and sec:
            end = names.find(b'\0', n)
            if end <= n:
                raise AbiError('invalid ELF symbol name')
            result.append(_Symbol(names[n:end].decode(), at, size, sec, info >> 4, info & 15))
    return result


def _storage(elf: Elf, obj: _Symbol, writable: bool) -> None:
    if obj.section >= len(elf.sections):
        raise AbiError(f'{obj.name}: object must have real linked storage')
    s = elf.sections[obj.section]
    flags, at, off, size = s[2:6]
    if (s[1] not in ((1, 8) if writable else (1,)) or not flags & 2 or flags & (4 | 0x400) or
            (writable and not flags & 1) or not obj.size or obj.at % _WORD or
            not at <= obj.at < obj.at + obj.size <= min(at + size, 1 << 32)):
        raise AbiError(f'{obj.name}: invalid linked object storage at 0x{obj.at:x}')
    if s[1] == 1:
        start = off + obj.at - at
        if start + obj.size > len(elf.raw):
            raise AbiError(f'{obj.name}: truncated linked storage')
        if writable and any(elf.raw[start:start + obj.size]):
            raise AbiError(f'{obj.name}: import storage is not zero-initialized')


def _variable(types: _Types, variables: dict[int, list[_Die]], obj: _Symbol) -> _Die:
    matches = []
    for die in variables.get(obj.at, ()):
        origin = types.follow(die, 'specification', optional=True) or die
        name = die.name() or origin.name()
        link = die.name('linkage_name') or origin.name('linkage_name') or '_' + name
        if link == obj.name:
            matches.append((die, origin))
    if len(matches) != 1:
        raise AbiError(f'{obj.name} at 0x{obj.at:x}: expected one DWARF variable definition, found {len(matches)}')
    die, origin = matches[0]
    if types.get(die.unit).num('language') not in (0x01, 0x02, _CPP, 0x0c, 0x1d, 0x2c):
        raise die.error('expected target C or C++ binding declaration')
    die.check('name', 'type', 'linkage_name', 'location', 'external', 'alignment', 'specification')
    die.leaf()
    if origin.kind != 'variable':
        raise origin.error('expected a variable specification')
    source = die if 'type' in die.attrs else origin
    ref = types.target(source)
    root = types.get(ref)
    if types.size(ref) != obj.size or any(obj.at % (d.align() or 1) for d in (die, origin, root)):
        raise die.error(f'layout of {obj.name} disagrees with ELF symbol size/alignment')
    return root


def _imports(elf: Elf, symbols: list[_Symbol], types: _Types, variables: dict[int, list[_Die]],
             bounds: tuple[int, int] | None) -> list[Binding]:
    sections = [(i, s) for i, s in enumerate(elf.sections) if elf.secname(s) == _IMPORT_SECTION]
    if bounds is None:
        if sections:
            raise AbiError(f'{_IMPORT_SECTION} present without linked import bounds')
        return []
    lo, hi = bounds
    if not 0 <= lo <= hi <= 1 << 32 or lo % _WORD or hi % _WORD:
        raise AbiError('invalid linked import range')
    if lo == hi and not sections:
        return []
    if len(sections) != 1 or sections[0][1][3] != lo or sections[0][1][5] != hi - lo:
        raise AbiError(f'linked import bounds must cover exactly {_IMPORT_SECTION}')
    section, _ = sections[0]
    imports: list[Binding] = []
    at = lo
    objects = (s for s in symbols if s.kind == 1)  # STT_OBJECT
    for obj in sorted((o for o in objects if lo < hi and o.at < hi and lo < o.at + max(o.size, 1)),
                      key=lambda o: o.at):
        if obj.at != at or obj.at + obj.size > hi:
            raise AbiError(f'{obj.name}: gap, overlap or object crossing import range at 0x{at:x}')
        if obj.section != section or obj.binding != 1:  # STB_GLOBAL
            raise AbiError(f'{obj.name}: expected a global object in {_IMPORT_SECTION}')
        _storage(elf, obj, True)
        die = _variable(types, variables, obj)
        if die.kind == 'structure_type':
            for m in types.members(die):
                if m.offset != (at - obj.at) * 8 or m.width != _WORD * 8 or m.bitfield or not m.die.name():
                    raise m.die.error('import fields must be named contiguous pointer words')
                if at % (m.die.align() or 1):
                    raise m.die.error('import pointer violates its reported alignment')
                imports.append(_import(types, types.get(types.target(m.die)), at))
                at += _WORD
        else:
            imports.append(_import(types, die, at))
            at += _WORD
        if at != obj.at + obj.size:
            raise die.error('import storage size does not match pointer words (padding)')
    if at != hi:
        raise AbiError(f'missing typed import storage from 0x{at:x} to 0x{hi:x}')
    return imports


def extract(path: str | Path, *, import_range: tuple[int, int] | None) -> Bindings:
    """Read ordered bindings with linked [start, end) addresses, or None for no section.

    The range must match `.zoib_imports`, if present. Each byte must belong
    to a global, typed, zeroed writable import object. An absent
    `_zoib_exports` symbol means no exports; when present it must have a
    matching DWARF definition. Missing DWARF is an error. Output addresses
    are not ZPK offsets.
    """
    path = Path(path).resolve()
    try:
        elf = Elf(path)
        if (elf.type, elf.machine, elf.raw[36:40]) != (2, 106, b'\0' * 4):
            raise AbiError('expected a final ordinary Blackfin executable ELF')
        debug = {elf.secname(s): s for s in elf.sections if elf.secname(s).startswith('.debug_')}
        if not {'.debug_info', '.debug_abbrev'} <= debug.keys():
            raise AbiError('missing DWARF-4 debug sections')
        if any(s[1] != 1 or s[2] & 2 or s[4] + s[5] > len(elf.raw) for s in debug.values()):
            raise AbiError('debug sections must be intact non-allocated file data')
        symbols = _symbols(elf)
        types = _Types(_dwarf(path))
        variables: dict[int, list[_Die]] = {}
        for d in types.nodes.values():
            if d.kind == 'variable' and (loc := _ADDR.fullmatch(d.attrs.get('location', ''))):
                variables.setdefault(int(loc[1], 16), []).append(d)
        exports = []
        designated = [s for s in symbols if s.name == '_zoib_exports']
        if designated:
            if len(designated) != 1 or (designated[0].binding, designated[0].kind) != (1, 1):  # global object
                raise AbiError('expected one global zoib_exports object')
            obj = designated[0]
            _storage(elf, obj, False)
            die = types.get(types.unwrap(_variable(types, variables, obj), _QUALIFIERS))
            if _TAG.fullmatch(die.name()):
                if obj.at % (die.align() or 1):
                    raise die.error('export table violates its reported alignment')
                exports.append(_table(types, die, obj.at))
            else:
                if die.kind != 'structure_type':
                    raise die.error('zoib_exports must be a table or struct of tables')
                at = obj.at
                for m in types.members(die):
                    if m.offset != (at - obj.at) * 8 or m.bitfield or not m.die.name():
                        raise m.die.error('export tables must be named and contiguous')
                    table = types.get(types.unwrap(types.get(types.target(m.die)), _QUALIFIERS))
                    if at % (m.die.align() or 1) or at % (table.align() or 1):
                        raise m.die.error('export table violates its reported alignment')
                    exports.append(_table(types, table, at))
                    at += m.width // 8
                if at != obj.at + obj.size:
                    raise die.error('padding in export aggregate')
        imports = _imports(elf, symbols, types, variables, import_range)
        names = set()
        for binding in exports + imports:
            name = binding.interface.name
            if name in names:
                raise AbiError(f'duplicate interface {name} in linked bindings')
            names.add(name)
        return Bindings(tuple(exports), tuple(imports))
    except (ValueError, OSError, IndexError, struct.error, RecursionError) as exc:
        raise AbiError(f'{path}: {exc}') from exc


def verify_binding(provider: Binding, consumer: Binding) -> None:
    """Reject divergent compiled interfaces, even when all manifest fields match."""
    if provider.interface != consumer.interface:
        raise AbiError(f'provider {provider.interface} does not match consumer {consumer.interface}')
    seen = set()
    pending = [(provider._root, consumer._root, provider.interface.name)]
    while pending:
        a, b, where = pending.pop()
        if (a, b) in seen:
            continue
        seen.add((a, b))
        x, y = provider._shape[a], consumer._shape[b]
        if x.facts != y.facts:
            raise AbiError(f'{where}: provider {x.facts!r} disagrees with consumer {y.facts!r}')
        if tuple(k for k, _ in x.edges) != tuple(k for k, _ in y.edges):
            raise AbiError(f'{where}: provider and consumer have different type members/parameters')
        pending.extend((p, q, where + edge) for (edge, p), (_, q) in reversed(tuple(zip(x.edges, y.edges))))
