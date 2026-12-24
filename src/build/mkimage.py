"""Install the linked resident into the pinned firmware image without changing its size."""
import argparse
import hashlib
import json
from pathlib import Path
import struct

import base
import hooks
import image
import ldr
import zmods

MAGIC = b'ZOIBFW1\0'
CONFIG = base.layout.CONFIG
STOCK_TITLE = base.layout.STOCK_TITLE
TITLE = f'{base.DISPLAY_VERSION} ZoiB R{base.layout.RESIDENT_REVISION}\0'.encode('ascii').ljust(len(STOCK_TITLE), b'\0')


def write(blocks, mem, addr, data):
    hit = mem.find(addr, len(data))
    if hit is None or not blocks[hit[2]].has_payload():
        raise ValueError(f'no file-backed block at {addr:08x} for {len(data)} bytes')
    lo, _, i, _ = hit
    offset = addr - lo
    block = blocks[i]
    block.data = block.data[:offset] + data + block.data[offset + len(data):]


def resident(elf, mem, plan):
    ranges = base.fragments(mem, 'mkimage')
    if (plan['version'] != base.VERSION or
            tuple((g['lo'], g['hi'], g['cls']) for g in plan['regions']) != ranges):
        raise ValueError('placement does not match the firmware layout')
    zmods.records(elf, base.layout.ZOIB_ID)
    # Use sections, not segments: a segment can span gaps between ranges.
    for sec in elf.sections:
        if not sec[2] & 2 or not sec[5]:
            continue
        start, size = sec[3], sec[5]
        if sec[1] != 1 or not any(lo <= start and start + size <= hi for lo, hi, _ in ranges):
            raise ValueError(f'{elf.secname(sec)} outside resident storage')
        data = elf.raw[sec[4]:sec[4] + size]
        if len(data) != size:
            raise ValueError('truncated resident section')
        yield start, data

    fw = base.FIRMWARE
    expected = {(base.LOOKUP_SITE, fw['fw_mock_site'], elf.sym('zoib_null_get')),
                (fw['fw_hook_sd_ready'], fw['fw_sd_ready'], elf.sym('zoib_sd_ready'))}
    records = hooks.read_records(elf)
    if len(records) != 2 or {(h.site, h.expect, h.ours) for h in records if h.kind == 1} != expected:
        raise ValueError('resident must guard the lookup and SD ready calls')
    for h in records:
        yield h.site, hooks.verify(h, elf, mem)
    if mem.read(CONFIG, len(STOCK_TITLE)) != STOCK_TITLE or len(TITLE) != len(STOCK_TITLE):
        raise ValueError('invalid Config title patch')
    yield CONFIG, TITLE


def build(a):
    raw = base.verify_image(a.vendor, 'mkimage')
    blocks = ldr.parse(raw)
    if ldr.build(blocks) != raw:
        raise ValueError('base image does not round-trip')
    mem = image.Memory(blocks)
    elf = image.Elf(a.elf)
    end = 0
    for addr, data in sorted(resident(elf, mem, json.loads(a.place.read_text()))):
        if addr < end:
            raise ValueError(f'overlapping writes at {addr:08x}')
        write(blocks, mem, addr, data)
        end = addr + len(data)

    info = elf.sym('zoib_info')
    prefix = MAGIC + base.VERSION.encode('ascii').ljust(8, b'\0')
    record = hooks.elf_read(elf, info, 64)
    if not record or record[:16] != prefix:
        raise ValueError('bad resident build record')
    # The identifier covers the entire image with its own field zeroed.
    prefix += bytes.fromhex(base.layout.SHA256)
    write(blocks, mem, info, prefix + bytes(16))
    bid = hashlib.sha256(ldr.build(blocks)).digest()[:16]
    write(blocks, mem, info, prefix + bid)
    output = ldr.build(blocks)
    if len(output) != len(raw) or ldr.build(ldr.parse(output)) != output:
        raise ValueError('invalid output layout')
    receipt = {'version': base.VERSION, 'build_id': bid.hex(), 'info': hex(info), 'sha256': base.sha256(output)}
    a.out.write_bytes(output)
    a.hookmap.write_text(json.dumps(receipt, indent=2) + '\n')
    a.defs.write_text(''.join(f'_{name} = 0x{elf.sym(name):08x};\n'
                              for name in ('zoib_info', 'zoib_null_get')))
    print(f"mkimage: {a.out.name} ({len(output)} bytes, sha256 {receipt['sha256']})")


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ('vendor', 'place', 'elf', 'out', 'hookmap', 'defs'):
        parser.add_argument('--' + option, required=True, type=Path)
    try:
        build(parser.parse_args())
    except (OSError, KeyError, ValueError, struct.error, ldr.LdrError, zmods.ZmodError) as error:
        parser.exit(1, f'mkimage: {error}\n')
