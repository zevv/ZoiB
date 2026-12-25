"""Validate the linked pedal build before updating any deliverables."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
from tempfile import TemporaryDirectory

import base
import image
import ldr
import package_docs
import release
from zhost import HostError
import zoib
import zpk
import zmods
import zrelease

OUT = base.ROOT.parent / 'out'
CARD = OUT / 'sdcard'
BOOT = CARD / 'zoib'
EXTRAS = OUT / 'extras'
GUIDES = base.ROOT.parent / 'doc' / 'packages'


def package_links(root, modules):
    for target in (zpk.BOOTSTRAP, *zpk.SERVICE_TARGETS):
        yield target, root / (target.name.lower() + '.elf')
    for name in modules:
        yield zpk.module_target(name), root / 'modules' / (name + '.elf')


def update(path: Path, data: bytes, scratch: Path) -> None:
    if not path.is_symlink() and path.is_file() and path.stat().st_nlink == 1:
        with path.open('rb') as f:
            if f.read(len(data) + 1) == data:
                return
    candidate = scratch / path.name
    candidate.write_bytes(data)
    candidate.replace(path)


def publish_guides(pages: dict[str, bytes]):
    # Guides live alongside sources. Only replace or prune our own generated pages.
    if GUIDES.parent.is_symlink() or GUIDES.is_symlink():
        raise ValueError(f'{GUIDES}: refusing to follow a documentation directory link')
    GUIDES.mkdir(parents=True, exist_ok=True)
    old = set()
    for path in GUIDES.glob('*.md'):
        if not path.is_symlink() and path.is_file():
            with path.open('rb') as f:
                if f.readline() == package_docs.GENERATED.encode():
                    old.add(path.name)
                    continue
        if path.name in pages:
            raise ValueError(f'{path}: refusing to replace a non-generated guide')
    with TemporaryDirectory(dir=GUIDES) as tmp:
        for name, data in pages.items():
            update(GUIDES / name, data, Path(tmp))
        for name in old - pages.keys():
            (GUIDES / name).unlink()


def publish(a):
    hm = json.loads(a.hookmap.read_text())
    resident = a.image.read_bytes()
    if hm['version'] != base.VERSION or hm['sha256'] != base.sha256(resident):
        raise ValueError('resident image does not match the build record')
    zpk.check_scratch(base.layout.SCRATCH)
    mem = image.Memory(ldr.parse(resident))
    info, build_id = zoib.resident(mem, hm)
    linked = image.Elf(a.stage1)
    blob = zoib.linked_blob(linked, build_id, info)
    vendor = image.Memory(ldr.parse(base.verify_image(a.vendor, 'publish')))
    builtins = zrelease.stage1_exports(a.stage1, linked)
    packages, links, selected = {}, {}, {}
    artifacts, fids = {}, {}
    for target, elf in package_links(a.packages, a.modules):
        name = target.filename
        if name in packages:
            raise ValueError(f'8.3 package filename collision: {name}')
        artifact = zpk.linked_package(elf, mem, hm, vendor, target=target)
        packages[name] = artifact.package
        links[name] = artifact.bindings
        artifacts[elf.stem] = artifact
        if artifact.module is not None:
            fid = artifact.module.fid
            if fid in fids:
                raise ValueError(f'{name}: function id {fid} is also used by {fids[fid]}')
            fids[fid] = name
        if artifact.on_card:
            selected[name] = artifact.package
    providers = zrelease.check_linked_bindings(packages, links, builtins)
    zrelease.check_sd_arena(selected, tuple(b.interface for b in builtins), zoib.load_base(linked), zoib.BASE)

    if a.docs or a.release:
        pages = package_docs.render(artifacts, providers, set(a.pedal_only))
        if a.docs:
            publish_guides(pages)
    if not a.pedal:
        return

    files = {CARD / base.FILENAME: resident, BOOT / 'boot.zbx': blob}
    for path in CARD.glob('eezo[0-9][0-9][0-9][0-9].bin'):
        if path not in files:
            raise ValueError(f'{path}: remove the other firmware image before publishing')
    for name, pkg in packages.items():
        files[(BOOT if name in selected else EXTRAS) / name] = pkg.raw
    for directory in (BOOT, EXTRAS):
        directory.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=a.packages) as tmp:
        for path, data in files.items():
            update(path, data, Path(tmp))
        for directory in (BOOT, EXTRAS):
            for path in directory.glob('*.zpk'):
                if path not in files:
                    path.unlink()
    if a.release:
        portable = {pkg.module.fid for name, pkg in artifacts.items() if pkg.module and name not in a.pedal_only}
        archive = release.archive(files, pages, portable, *a.release, a.sdk)
        print(f'  ZIP      {archive.relative_to(base.ROOT.parent)}')
    else:
        print(f'publish: {len(selected)} SD packages, {len(packages) - len(selected)} extras')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('image', 'hookmap', 'stage1', 'packages', 'vendor'):
        parser.add_argument('--' + key, required=True, type=Path)
    parser.add_argument('--modules', nargs='+', required=True)
    parser.add_argument('--pedal', action='store_true')
    parser.add_argument('--docs', action='store_true')
    parser.add_argument('--release', nargs=3, type=Path, metavar=('NATIVE', 'CLI', 'WINDOWS'))
    parser.add_argument('--sdk', nargs='+', type=Path, metavar='SOURCE')
    parser.add_argument('--pedal-only', nargs='*', default=[])
    args = parser.parse_args()
    if args.release and (not args.pedal or not args.sdk):
        parser.error('--release requires --pedal and --sdk sources')
    if not args.pedal and not args.docs:
        parser.error('specify --pedal and/or --docs')
    try:
        publish(args)
    except (OSError, ValueError, KeyError, IndexError, struct.error, ldr.LdrError,
            HostError, zmods.ZmodError, subprocess.SubprocessError) as exc:
        parser.exit(1, f'publish: {exc}\n')
