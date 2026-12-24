"""Validate and pack the fixed-address ZoiB SD executable."""
from pathlib import Path
import re
import struct
import zlib


def _header_constants(text, prefix):
    return {k: int(v, 0) for k, v in re.findall(rf'^#define {prefix}(\w+) +(0x[0-9a-f]+|[0-9]+)\b', text, re.M)}


# The assembler-safe numeric macros are also used by the stage1 linker.
_BOOT = Path(__file__).resolve().parents[1] / 'firmware/boot'
_LAYOUT = '\n'.join((_BOOT / name).read_text() for name in ('zoib.h', 'stage1.h'))
_CONSTANTS = _header_constants(_LAYOUT, 'ZOIB_')
PLAN_NODE_BYTES = _header_constants((_BOOT / 'zgraph.h').read_text(), 'ZGRAPH_')['NODE_BYTES']
BASE, CAPACITY, MAGIC, ABI, ZBX_SIZE, LOAD_ALIGN = (
    _CONSTANTS[k] for k in ('BASE', 'CAPACITY', 'MAGIC', 'ABI', 'ZBX_SIZE', 'LOAD_ALIGN'))
LOAD_MIN = _CONSTANTS['LOAD_MIN']
NODE_BYTES = _CONSTANTS['NODE_BYTES']
END = BASE + CAPACITY
HEADER = struct.Struct('<III16sI')
if HEADER.size != _CONSTANTS['HEADER']:
    raise ValueError('host and stage0 envelope sizes differ')


def load_base(elf):
    """Placement recorded by the trusted fixed link, not an SD input."""
    at, _, idx = elf.symbols['_zoib_load_base']
    if idx != 0xfff1 or not LOAD_MIN <= at < BASE or at % LOAD_ALIGN:
        raise ValueError('stage1 ZPK base outside the aligned destination partition')
    return at


def debug_relocation(elf, section):
    """Whether a relocation only describes host-side DWARF data."""
    target_idx = section[7]  # sh_info of a relocation section names its target section.
    if section[2] & 2 or not 0 < target_idx < len(elf.sections):
        return False
    target = elf.sections[target_idx]
    return target[1] == 1 and not target[2] & 2 and elf.secname(target).startswith('.debug_')


def linked_blob(elf, build_id, info):
    """The exact link, prefixed with its envelope."""
    if elf.type != 2 or elf.machine != 106:  # ET_EXEC, EM_BLACKFIN
        raise ValueError('stage1 must be a Blackfin executable')
    alloc = [s for s in elf.sections if s[2] & 2 and s[5]]
    if (sorted(elf.secname(s) for s in alloc) != ['.data', '.text'] or
            any(s[1] != 1 for s in alloc) or
            any(s[1] in (4, 9) and not debug_relocation(elf, s) for s in elf.sections) or
            any(s[5] and elf.secname(s) == '.zhooks' for s in elf.sections)):
        raise ValueError('stage1 must contain only initialized code/data and no load relocations or hooks')
    text, data = sorted(alloc, key=lambda s: s[3])
    start, end = text[3], data[3] + data[5]
    if (elf.secname(text) != '.text' or not text[2] & 4 or data[2] & 4 or
            start != BASE + HEADER.size or elf.entry != start or text[5] < 2 or
            elf.sym('zoib_stage1_start') != start or start + text[5] > data[3] or end > BASE + ZBX_SIZE):
        raise ValueError('stage1 sections or entry outside their fixed ranges')
    status, n, idx = elf.symbols['_zoib_stage1_status']
    if n != 4 or data != elf.sections[idx] or status % 4 or not data[3] <= status <= end - n:
        raise ValueError('stage1 status must be initialized data')
    if elf.sym('zoib_info') != info:
        raise ValueError('stage1 was not linked against this resident image')
    load_base(elf)
    body = bytearray(end - start)
    for s in (text, data):
        blob = elf.raw[s[4]:s[4] + s[5]]
        if len(blob) != s[5]:
            raise ValueError('truncated stage1 section')
        body[s[3] - start:s[3] - start + len(blob)] = blob
    header = HEADER.pack(MAGIC, ABI, end - BASE, build_id, 0)
    adler = zlib.adler32(body, zlib.adler32(header[:-4]))
    return header[:-4] + struct.pack('<I', adler) + body


def resident(mem, hookmap):
    info = int(hookmap['info'], 0)
    rec = mem.read(info, 64)
    if rec is None or rec[:8] != b'ZOIBFW1\0' or rec[48:].hex() != hookmap['build_id']:
        raise ValueError('resident build record does not match hook map')
    return info, rec[48:]
