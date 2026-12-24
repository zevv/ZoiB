"""Load the stock firmware contract selected by the top-level Makefile."""
import hashlib
import os
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
LINK_RANGE = (0x03a00000, 0x04000000)  # temporary address space of the sizing link


def die(tool, message):
    sys.exit(f'{tool}: {message}')


VERSION = os.environ.get('FW_VERSION', '')
if not re.fullmatch(r'[0-9]{4}', VERSION):
    die('base', 'expected a four-digit FW_VERSION from Make')
DISPLAY_VERSION = f'{int(VERSION[:2])}.{VERSION[2:]}'
FILENAME = f'eezo{VERSION}.bin'
FW_DIR = ROOT / 'firmware/fw' / VERSION
if not (FW_DIR / 'layout.py').is_file():
    die('base', f'missing firmware definitions: {FW_DIR}/layout.py')
sys.path.insert(0, str(FW_DIR))
import layout

if layout.VERSION != VERSION:
    die(layout.__file__, 'firmware version mismatch')


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def verify_image(path, tool):
    try:
        raw = Path(path).read_bytes()
    except OSError as error:
        die(tool, error)
    if len(raw) != layout.SIZE or sha256(raw) != layout.SHA256:
        die(tool, f'base image mismatch: {path}\n  expected {FILENAME}, {layout.SIZE} bytes, sha256 {layout.SHA256}'
                  f'\n  found {len(raw)} bytes, sha256 {sha256(raw)}')
    return raw


def fragments(mem, tool):
    digest = hashlib.sha256()
    for lo, hi, _ in layout.RANGES:
        data = mem.read(lo, hi - lo)
        if data is None:
            die(tool, f'unloaded resident range {lo:08x}..{hi:08x}')
        digest.update(data)
    if digest.hexdigest() != layout.RANGES_SHA256:
        die(tool, 'resident range mismatch')
    return layout.RANGES


def symbols():
    path = FW_DIR / 'fw.sym'
    lines = [line.strip() for line in path.read_text().splitlines()
             if line.strip() and not line.lstrip().startswith('#')]
    if not lines or lines[0] != f'version {VERSION}':
        die(path, 'firmware version mismatch')
    declarations = {}
    for line in lines[1:]:
        name, address, decl = line.split(None, 2)
        if (not re.fullmatch(r'[A-Za-z_]\w*', name) or name in declarations
                or not re.fullmatch(r'0x[0-9a-f]{8}', address) or decl.count('@') != 1):
            die(path, f'invalid or duplicate symbol: {line}')
        declarations[name] = (int(address, 16), decl)
    return declarations


SYMBOLS = symbols()
FIRMWARE = {name: address for name, (address, _) in SYMBOLS.items()}
LOOKUP_SITE = FIRMWARE['fw_hook_lookup']
# ENTRY trampolines replay P1.L and P1.H loads of the stock stack limit.
stack = FIRMWARE['fw_stack_limit']
ENTRY_WORDS = ((stack & 0xffff) << 16 | 0xe109, (stack & 0xffff0000) | 0xe149)
variant = (ROOT / 'shared/zmod_variant.h').read_text()
if not re.search(rf'^#define ZMOD_ZOIB_ID\s+{layout.ZOIB_ID}$', variant, re.M):
    die('base', 'module ID does not match the resident layout')


if __name__ == '__main__':
    # Validate even on incremental builds (a replaced input can have an older mtime).
    path = Path(sys.argv[1])
    if not path.is_file():
        die('base', f'Missing original ZOIA {DISPLAY_VERSION} firmware. Place {FILENAME} in the project root '
                    f'or set VENDOR=/path/to/{FILENAME}')
    verify_image(path, 'base')
