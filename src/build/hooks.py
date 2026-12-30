"""Read linked .zhooks declarations and verify the shared resident/ZPK forms."""
import struct
from typing import NamedTuple

from wire import HookKind, STACK_LOADS, trampoline

OP_CALL, OP_JUMPL = 0xe3, 0xe2


def enc_pcrel24(op, site, target):
    distance = target - site
    if distance & 1 or not -(1 << 24) <= distance < (1 << 24):
        return None
    offset = (distance >> 1) & 0xffffff
    return struct.pack('<HH', (op << 8) | (offset >> 16), offset & 0xffff)


RECORD = struct.Struct('<6I')
REC = RECORD.size


class HookError(ValueError):
    pass


class Hook(NamedTuple):
    idx: int
    kind: int
    site: int
    expect: int
    ours: int
    stub: int
    orig: int


def elf_read(elf, addr, n):
    for sec in elf.sections:
        start, size = sec[3], sec[5]
        if sec[1] == 1 and sec[2] & 2 and start <= addr and addr + n <= start + size:
            offset = sec[4] + addr - start
            return elf.raw[offset:offset + n]
    return None


def read_records(elf):
    sections = [s for s in elf.sections if elf.secname(s) == '.zhooks']
    if not sections:
        return []
    if len(sections) != 1 or sections[0][2] & 2 or sections[0][5] % REC:
        raise HookError('invalid .zhooks section')
    sec, = sections
    data = elf.raw[sec[4]:sec[4] + sec[5]]
    return [Hook(i, *words) for i, words in enumerate(RECORD.iter_unpack(data))]


def verify(h, elf, mem):
    # Callers restrict the permitted sites: the resident has two fixed CALLs,
    # and zpk.check_target requires the exact site set for each package role.
    if h.site & 3 or elf_read(elf, h.ours, 2) is None:
        raise HookError(f'invalid hook site or target at {h.site:08x}')
    if h.kind == HookKind.CALL:
        op = OP_CALL
        old = enc_pcrel24(op, h.site, h.expect)
        if h.orig or old is None or mem.read(h.site, 4) != old:
            raise HookError(f'unexpected CALL at {h.site:08x}')
    elif h.kind == HookKind.ENTRY:
        op = OP_JUMPL
        code = mem.read(h.site, 12)
        # The trampoline borrows P2; the resumed code must overwrite it first.
        if (h.site != h.expect or not code or code[:8] != STACK_LOADS
                or int.from_bytes(code[8:], 'little') & 0xfc07ffff != 0x6802ac09):
            raise HookError(f'unexpected ENTRY at {h.site:08x}')
        want = trampoline(h.site)
        if elf_read(elf, h.orig, len(want)) != want:
            raise HookError(f'invalid trampoline at {h.orig:08x}')
    else:
        raise HookError(f'unsupported hook kind {h.kind}')
    branch = enc_pcrel24(op, h.site, h.ours)
    if not branch:
        raise HookError(f'hook target out of reach at {h.site:08x}')
    return branch
