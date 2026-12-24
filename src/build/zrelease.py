"""Pedal admission policy and published file identities."""

from collections.abc import Mapping, Sequence
from graphlib import CycleError, TopologicalSorter
from heapq import heappop, heappush
from pathlib import Path
import struct

import image
import zoib
import zpk
import zabi

STAGE1 = 'stage1'


def _builtin_index(interfaces: Sequence[zpk.Interface], *, kind: str = '') -> dict[str, zpk.Interface]:
    by_name: dict[str, zpk.Interface] = {}
    for interface in interfaces:
        if interface.name in by_name:
            raise ValueError(f'duplicate {kind}builtin interface {interface.name}')
        by_name[interface.name] = interface
    return by_name


def _stage1_object(elf: image.Elf, name: str, size: int, sections: tuple[str, ...]) -> tuple[int, bytes]:
    addr, extent, index = elf.symbols.get('_' + name, (0, 0, 0))
    if 0 < index < len(elf.sections):
        section = elf.sections[index]
        start = addr - section[3]
        if (extent == size and addr % zpk.WORD == 0 and section[1] == zpk.PROGBITS and
                section[2] & 2 and elf.secname(section) in sections and 0 <= start <= section[5] - size):
            return addr, zpk.section_bytes(elf, section)[start:start + size]
    raise ValueError(f'stage1 {name} must have {size} initialized bytes in {" or ".join(sections)}')


def stage1_exports(path: Path, elf: image.Elf) -> tuple[zabi.Binding, ...]:
    """Verify the final built-in descriptors against ordered compiled tables."""
    exports = zabi.extract(path, import_range=None).exports
    interfaces = tuple(b.interface for b in exports)
    if 'INSTALL' not in _builtin_index(interfaces):
        raise ValueError('stage1 must export INSTALL')
    at, _ = _stage1_object(elf, 'zoib_exports', zpk.WORD * sum(i.slots for i in interfaces), ('.data',))
    expected = bytearray()
    for binding in exports:
        if binding.address != at:
            raise ValueError('stage1 zoib_exports must have contiguous compiled table addresses')
        interface = binding.interface
        expected += zpk.INTERFACE.pack(interface.name.encode('ascii'), interface.version, interface.slots)
        expected += struct.pack('<I', binding.address)
        at += zpk.WORD * interface.slots
    _, descriptors = _stage1_object(elf, 'zoib_builtins', len(expected), ('.text', '.data'))
    if descriptors != expected:
        raise ValueError('stage1 zoib_builtins does not match compiled zoib_exports')
    return exports


def _dependency_graph(packages: Mapping[str, zpk.Package], builtins: Sequence[zpk.Interface],
                      *, sd: bool) -> tuple[TopologicalSorter[str], dict[str, str]]:
    kind = 'SD ' if sd else ''
    providers = {name: (STAGE1, interface) for name, interface in _builtin_index(builtins, kind=kind).items()}
    for filename, pkg in packages.items():
        for interface in pkg.metadata.manifest.provides:
            prior = providers.get(interface.name)
            if prior is not None:
                raise ValueError(f'duplicate {kind}provider for {interface.name}: {prior[0]} and {filename}')
            providers[interface.name] = (filename, interface)
    graph = TopologicalSorter[str]()
    for filename, pkg in packages.items():
        graph.add(filename)
        for dep in pkg.metadata.manifest.requires:
            provider = providers.get(dep.name)
            if provider is None:
                raise ValueError(f'{filename}: missing {kind}interface {dep.name}')
            if provider[1] != dep:
                raise ValueError(f'{filename}: incompatible {kind}interface {dep.name} from {provider[0]} '
                                 f'(requires {dep}, provides {provider[1]})')
            if provider[0] != STAGE1:
                graph.add(filename, provider[0])
    try:
        graph.prepare()
    except CycleError as exc:
        cycle = ' -> '.join(exc.args[1])
        raise ValueError(f'circular {kind}package requirements: {cycle}') from exc
    return graph, {name: filename for name, (filename, _) in providers.items()}


def check_dependencies(packages: Mapping[str, zpk.Package], builtins: Sequence[zpk.Interface],
                       *, sd: bool = False) -> dict[str, str]:
    """Check identity closure and acyclic requirements for the release or SD subset."""
    _, providers = _dependency_graph(packages, builtins, sd=sd)
    return providers


def check_sd_arena(packages: Mapping[str, zpk.Package], builtins: Sequence[zpk.Interface],
                   lo: int, hi: int) -> None:
    """Reserve the transient SD plan, then admit packages in boot's ready-name order."""
    if type(lo) is not int or type(hi) is not int or not 0 <= lo <= hi:
        raise ValueError('invalid SD boot arena bounds')

    names = {filename: pkg.metadata.manifest.name for filename, pkg in packages.items()}
    if len(set(names.values())) != len(names):
        raise ValueError('duplicate SD package name')
    graph, _ = _dependency_graph(packages, builtins, sd=True)

    plan_size = 0
    for pkg in packages.values():
        meta = pkg.metadata
        # Every import reserves a slot, even for builtins or repeated providers.
        plan_size += zoib.PLAN_NODE_BYTES + meta.records_offset + zpk.WORD * len(meta.manifest.requires)
    if plan_size > hi - lo:
        raise ValueError(f'SD package set exceeds the boot arena: '
                         f'plan needs {plan_size} bytes, only {hi - lo} available')
    hi -= plan_size

    ready: list[tuple[str, str]] = []
    cursor = lo
    while graph:
        for filename in graph.get_ready():
            heappush(ready, (names[filename], filename))
        _, filename = heappop(ready)
        meta = packages[filename].metadata
        base = zpk.align(cursor + zoib.NODE_BYTES + meta.body_offset)
        cursor = base + meta.image_size
        if cursor > hi:
            raise ValueError(f'SD package set exceeds the boot arena: {filename} ends at {cursor:#x}, limit {hi:#x}')
        graph.done(filename)


def check_linked_bindings(packages: Mapping[str, zpk.Package], links: Mapping[str, zabi.Bindings],
                          builtins: tuple[zabi.Binding, ...]) -> dict[str, str]:
    """Verify compiled bindings and return the provider of each interface."""
    if packages.keys() != links.keys():
        raise ValueError('package set does not match the retained ELF set')
    for filename, pkg in packages.items():
        manifest = pkg.metadata.manifest
        link = links[filename]
        if (manifest.provides != tuple(b.interface for b in link.exports) or
                manifest.requires != tuple(b.interface for b in link.imports)):
            raise ValueError(f'{filename}: ordered package bindings do not match the retained ELF')
    providers = check_dependencies(packages, tuple(b.interface for b in builtins))
    exports = {b.interface.name: b for link in links.values() for b in link.exports}
    exports.update((b.interface.name, b) for b in builtins)
    for filename, link in links.items():
        for dep in link.imports:
            name = dep.interface.name
            try:
                zabi.verify_binding(exports[name], dep)
            except zabi.AbiError as exc:
                raise ValueError(f'{filename}: incompatible compiled ABI from {providers[name]}: {exc}') from exc
    return providers
