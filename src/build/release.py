"""Archive the admitted build, not whatever happens to be in out/."""
from pathlib import Path
import re
import stat
import subprocess
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

import base
import catalog
import manual
from zmods import Module
from zhost import Host

ROOT = base.ROOT.parent
OUT = ROOT / 'out'


def version() -> str:
    major = base.layout.RESIDENT_REVISION
    if not (ROOT / '.git').exists():
        return f'R{major}-local'
    name = subprocess.check_output(
        ['git', '--no-optional-locks', 'describe', '--tags', '--always', '--dirty',
         '--match', 'v[0-9]*.[0-9]*.[0-9]*'], cwd=ROOT, text=True).strip()
    tag = re.fullmatch(r'v([1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)(?:-\d+-g[0-9a-f]+)?(?:-dirty)?', name)
    if tag:
        if int(tag[1]) != major:
            raise ValueError(f'{name} does not match resident R{major}')
    elif not re.fullmatch(r'[0-9a-f]+(?:-dirty)?', name):
        raise ValueError(f'invalid release version: {name!r}')
    return name


def read(path: Path) -> bytes:
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode) or info.st_nlink != 1 or not info.st_size:
        raise ValueError(f'{path}: expected a nonempty regular file, not a link')
    return path.read_bytes()


def checked_catalog(modules: dict[str, Module], pedal_only: set[str], native: Path, cli: Path, reader: Path) -> bytes:
    refs = catalog.references(reader)
    compiled = read(reader.with_name('custom.inc'))
    readmes = [base.ROOT / 'firmware/packages/module' / name / 'README.md' for name in modules]
    if compiled != catalog.render(refs, readmes):
        raise ValueError('stale patch reference; rebuild custom.inc')
    if sorted(refs) != sorted(m.fid for m in modules.values()):
        raise ValueError('patch reference and pedal module IDs differ')
    for module in modules.values():
        if refs[module.fid].module != module:
            raise ValueError(f'FID {module.fid}: patch reference and pedal declarations differ')

    # The native runner supports only the portable subset. Check its actual
    # descriptors and initialized knobs, not just its list of FIDs.
    portable = {m.fid: m for name, m in modules.items() if name not in pedal_only}
    listing = subprocess.check_output([cli, 'live', 'list'], text=True)
    ids = sorted(map(int, re.findall(r'^(\d+) ', listing, re.M)))
    host = Host(native)
    if ids != sorted(portable) or host.modules() != tuple(portable[i] for i in sorted(portable)):
        raise ValueError('native DSP, CLI and pedal module registries differ')
    for fid, module in portable.items():
        for i, jack in enumerate(module.jacks):
            if jack.direction == 'in' and jack.kind == 'cv' and host.default_knob(module, i) != refs[fid].knobs[i].initial:
                raise ValueError(f'FID {fid} jack {i}: native default differs from declaration')
    return compiled


def archive(pedal: dict[Path, bytes], pages: dict[str, bytes], modules: dict[str, Module], pedal_only: set[str],
            native: Path, cli: Path, windows: Path, reader: Path, sources: list[Path]) -> Path:
    files = {path.relative_to(OUT): data for path, data in pedal.items()}
    if base.sha256(files[Path('sdcard') / base.FILENAME]) != base.layout.RESIDENT_SHA256:
        raise ValueError('release flash SHA-256 differs from the pinned resident image')
    for path, data in pedal.items():
        if read(path) != data:
            raise ValueError(f'{path}: changed since admission')
    files[Path('zoib')] = read(cli)
    files[Path('zoib.exe')] = read(windows)
    files[Path('sdk/Makefile')] = read(base.ROOT / 'host/libzoib/sdk.mk')
    files[Path('sdk/include/zoib.h')] = read(base.ROOT / 'host/libzoib/include/zoib.h')
    files[Path('sdk/include/zoib_result.h')] = read(base.ROOT / 'shared/zoib_result.h')
    files[Path('sdk/include/zoibpatch.h')] = read(base.ROOT / 'host/libzoibpatch/include/zoibpatch.h')
    files[Path('sdk/include/zoibpatch_group.h')] = read(base.ROOT / 'shared/zoibpatch_group.h')
    files[Path('sdk/host/libzoibpatch/custom.inc')] = checked_catalog(modules, pedal_only, native, cli, reader)
    files[Path('sdk/host/libzoibpatch/stock.inc')] = (
        f'#define ZOIB_FW_VERSION 0x{base.VERSION}\n'.encode() + read(base.FW_DIR / 'stock.inc'))
    for path in sources:
        if ('..' in path.parts or not path.parts or path.parts[0] not in ('host', 'shared') or
                (path.name not in ('Makefile', 'exports.map') and path.suffix not in ('.cc', '.h', '.hh'))):
            raise ValueError(f'{path}: invalid SDK source path')
        files[Path('sdk') / path] = read(base.ROOT / path)

    # Stray files in a distribution tree indicate a stale or mixed build.
    for tree in ('sdcard', 'extras'):
        for path in (OUT / tree).rglob('*'):
            if path.is_symlink() or (not path.is_dir() and path.relative_to(OUT) not in files):
                raise ValueError(f'{path}: unexpected deliverable')

    for path in ('README.md', 'doc/README.md', 'doc/BUILDING.md'):
        files[Path(path)] = read(ROOT / path)
    guide = Path('doc/zoib.md')
    files[guide] = manual.render(cli, read(ROOT / guide))
    for name, data in pages.items():
        files[Path('doc/packages') / name] = data

    directory = ROOT / 'release'
    if directory.is_symlink():
        raise ValueError(f'{directory}: refusing to follow release directory link')
    destination = directory / f'zoib-{version()}.zip'
    directory.mkdir(exist_ok=True)
    with TemporaryDirectory(dir=directory) as tmp:
        candidate = Path(tmp) / destination.name
        with ZipFile(candidate, 'w') as bundle:
            for path, data in sorted(files.items()):
                # Fixed timestamps and modes make repeated archives identical.
                entry = ZipInfo(f'{destination.stem}/{path}')
                entry.external_attr = (0o100755 if path == Path('zoib') else 0o100644) << 16
                bundle.writestr(entry, data, compress_type=ZIP_DEFLATED)
        candidate.replace(destination)
    return destination
