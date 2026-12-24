"""Blackfin boot stream with 16-byte little-endian block headers."""
import struct

F_FILL, F_INIT, F_IGNORE, F_FIRST = 0x100, 0x800, 0x1000, 0x4000


class Block:
    __slots__ = ('flags', 'dma', 'addr', 'count', 'arg', 'data', 'tag')

    def __init__(self, flags, dma, addr, count, arg, data=b'', tag=''):
        self.flags, self.dma, self.addr, self.count, self.arg = flags, dma, addr, count, arg
        self.data = bytes(data)
        self.tag = tag            # free text, for example 'zoib'; not stored in the LDR

    def has_payload(self):
        return not (self.flags & F_FILL)

    def memory(self):
        """Bytes that this block writes to memory, or None (IGNORE, empty)."""
        if self.flags & F_IGNORE or self.count == 0:
            return None
        if self.flags & F_FILL:
            return struct.pack('<I', self.arg) * (self.count // 4) + \
                struct.pack('<I', self.arg)[:self.count % 4]
        return self.data


class LdrError(Exception):
    pass


def header(code_wo_csum, addr, count, arg):
    h = bytearray(struct.pack('<IIII', code_wo_csum, addr, count, arg))
    x = 0
    for b in h:
        x ^= b
    h[2] = x          # byte 2 = bits 23..16 of code; it was 0 before
    return bytes(h)


def parse(raw):
    blocks, o = [], 0
    while o < len(raw):
        if o + 16 > len(raw):
            raise LdrError('truncated header at 0x%x' % o)
        code, addr, count, arg = struct.unpack_from('<IIII', raw, o)
        if code >> 24 != 0xAD:
            raise LdrError('bad header signature at 0x%x: %08x' % (o, code))
        x = 0
        for b in raw[o:o + 16]:
            x ^= b
        if x:
            raise LdrError('bad header checksum at 0x%x' % o)
        flags, dma = code & 0xfff0, code & 0xf
        o += 16
        if flags & F_FILL:
            data = b''
        else:
            if o + count > len(raw):
                raise LdrError('truncated payload at 0x%x' % o)
            data = raw[o:o + count]
            o += count
        blocks.append(Block(flags, dma, addr, count, arg, data))
    return blocks


def dxe_args(blocks):
    """Return {index: arg} for each FIRST|IGNORE block, computed from the layout."""
    sizes = [16 + (len(b.data) if b.has_payload() else 0) for b in blocks]
    firsts = [i for i, b in enumerate(blocks) if b.flags & F_FIRST]
    out = {}
    for k, i in enumerate(firsts):
        if not blocks[i].flags & F_IGNORE:
            continue
        end = firsts[k + 1] if k + 1 < len(firsts) else len(blocks)
        out[i] = sum(sizes[i + 1:end]) + (sizes[i] - 16)
    return out


def build(blocks):
    args = dxe_args(blocks)
    out = bytearray()
    for i, b in enumerate(blocks):
        if b.flags & ~0xfff0 or b.dma & ~0xf:
            raise LdrError('block %d: bad flags or dma code' % i)
        if b.has_payload() and len(b.data) != b.count:
            raise LdrError('block %d: count %d != payload %d' % (i, b.count, len(b.data)))
        arg = args.get(i, b.arg)
        b.arg = arg
        out += header(0xAD000000 | b.flags | b.dma, b.addr, b.count, arg)
        if b.has_payload():
            out += b.data
    return bytes(out)
