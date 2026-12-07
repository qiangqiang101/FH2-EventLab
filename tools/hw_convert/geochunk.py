# FH2 track packages (GeoChunkN.minizip with its ChunkMapN.dat): a copy of one with entries added.
#
# The layout (worked out on GeoChunk5, every entry unpacked identical to ForzaTech Studio's):
#   0x00 "PGZP", u32 100, u32 0x20, u32 entries, u32 folders (1), u32 files per chunk (0x200), u32 sub-chunks (1), u32 1
#   0x20 the sub-chunk: u32 0, u32 entries, u64 where the data starts (from the file's start)
#   0x30 12 bytes an entry: u32 its data's offset (from the data's start, a multiple of 4), u32 its size unpacked,
#        u8 8 (zlib), u8 the pad bytes after its data (0-3) << 6, u16 its folder (0)
#   then the data: each entry a zlib stream, padded to 4 bytes; the file padded to 0x1000.
# ChunkMapN.dat: a u32 id an entry; a texture's part is 0x05000000 | slot << 4 | part (slot: its number in the track's
# texture table, tp+0xF790; part 0 the smallest sizes).
import struct
import zlib


def read(path):
    b = open(path, "rb").read()
    assert b[:4] == b"PGZP", path
    n = struct.unpack_from("<I", b, 0x24)[0]
    start = struct.unpack_from("<Q", b, 0x28)[0]
    ents = [struct.unpack_from("<IIBBH", b, 0x30 + i * 12) for i in range(n)]
    return b, start, ents


def add_entries(src, src_map, dst, dst_map, new):
    """new: [(id, bytes unpacked)] -> dst, dst_map: the original's entries as they were (their data copied byte for
    byte), then the new ones."""
    b, start, ents = read(src)
    n = len(ents)
    last_off, last_us, last_m, last_pad, last_par = ents[-1]
    # the original data, to the end of its last stream (rounded to 4)
    tail = b[start + last_off:]
    d = zlib.decompressobj()
    d.decompress(tail)
    last_len = len(tail) - len(d.unused_data)
    last_gap = (-last_len) & 3
    block = bytearray(b[start:start + last_off + last_len]) + bytes(last_gap)
    ents[-1] = (last_off, last_us, last_m, last_gap << 6, last_par)
    for _, data in new:
        c = zlib.compressobj(9, zlib.DEFLATED, 12)   # as the game's own (a 4 KB window: header 48 xx)
        z = c.compress(data) + c.flush()
        gap = (-len(z)) & 3
        ents.append((len(block), len(data), 8, gap << 6, 0))
        block += z + bytes(gap)
    total = len(ents)
    head = bytearray(b[:0x30])
    struct.pack_into("<I", head, 0x0C, total)
    struct.pack_into("<I", head, 0x24, total)
    data_start = (0x30 + total * 12 + 0x3F) & ~0x3F
    struct.pack_into("<Q", head, 0x28, data_start)
    out = head + b"".join(struct.pack("<IIBBH", *e) for e in ents)
    out += bytes(data_start - len(out)) + block
    out += bytes((-len(out)) & 0xFFF)
    open(dst, "wb").write(out)
    ids = open(src_map, "rb").read()
    assert len(ids) == n * 4, "ChunkMap and package disagree"
    open(dst_map, "wb").write(ids + b"".join(struct.pack("<I", i) for i, _ in new))
    # check: every entry unpacks, the originals as they were
    b2, start2, ents2 = read(dst)
    for i, (off, us, m, pad, par) in enumerate(ents2):
        got = zlib.decompressobj().decompress(b2[start2 + off:])
        want = zlib.decompressobj().decompress(b[start + ents[i][0]:]) if i < n else new[i - n][1]
        assert len(got) == us and got == want, f"entry {i} doesn't read back"
    return total
