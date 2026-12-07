# clean_template.py <fh2 template.modelbin> <fh2 model with the texture.modelbin> <out.modelbin>
# The Temporary Road template (tools/hw_convert's) with its material made the generic
# _library\materials\pg\diff1norm1gloss1_vcmodulate (the shader the Temporary Road's festival_panelflooring uses,
# which tints by the vertex colour hw_convert sets from each part's FH3 material) with no textures of its own, given
# another FH2 model's diffuse, normal and gloss textures as shader parameters: under a near-white texture
# (GEN_OBJ_Wall_Rendered_Smooth's) the Hot Wheels pieces get clean plastic colours. (Parameters on festival_panelflooring
# itself did nothing in game: a material that names its textures keeps them.)
#
# A material block (MatI) holds a bundle of its own: MATI (the materialbin's path) and MTPR (2.0, the shader's
# parameters): u8 count, then each parameter: u8 type (2 a texture), u8 0, u32 name hash, u8 6, the path (a 7-bit
# varint length, then its bytes), u32 the path's hash; then 12 bytes (three u32s, kept as they are).
import struct, sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bundle import blobs_raw, write

DIFFUSE, NORMAL, GLOSS = 0x6DD98CD9, 0x90D92494, 0xC02E7A6E   # the parameters' name hashes (1842973913, 2430149780, 3224271470)
GENERIC = rb"Game:\Media\_library\materials\pg\diff1norm1gloss1_vcmodulate.materialbin"

def varint(n):
    out = bytearray()
    while True:
        b = n & 0x7F; n >>= 7
        out.append(b | (0x80 if n else 0))
        if not n: return bytes(out)

def params(mtpr):
    """[(bytes of one parameter, its name hash)], the trailer"""
    n = mtpr[0]; at = 1; out = []
    for _ in range(n):
        start = at; nh = struct.unpack_from('<I', mtpr, at + 2)[0]; at += 7
        ln = 0; shift = 0
        while True:
            c = mtpr[at]; at += 1; ln |= (c & 0x7F) << shift; shift += 7
            if not c & 0x80: break
        at += ln + 4
        out.append((mtpr[start:at], nh))
    return out, mtpr[at:]

def texture_param(name_hash, path, path_hash=None):
    """A texture parameter: type 2, 0, its name hash, 6, the path, the path's hash (CRC-32 of it in lower case, or the
    one given)"""
    import zlib
    return bytes([2, 0]) + struct.pack('<I', name_hash) + bytes([6]) + varint(len(path)) + path + struct.pack('<I', zlib.crc32(path.lower()) if path_hash is None else path_hash)

def material(bundle_bytes):
    for tag, ma, mi, metas, data in blobs_raw(bundle_bytes):
        if tag == b'ItaM': return data
    raise SystemExit('no material block')

def main():
    tpl, src, out = sys.argv[1:4]
    T = open(tpl, 'rb').read(); S = open(src, 'rb').read()
    src_params, _ = params([d for t, a, b, m, d in blobs_raw(material(S)) if t == b'RPTM'][0])
    diffuse = [p for p, nh in src_params if nh == DIFFUSE]
    if not diffuse: raise SystemExit('the source material has no diffuse texture')
    taken = [p for p, nh in src_params if nh in (DIFFUSE, NORMAL, GLOSS)]
    # --diffuse / --normal / --gloss <path>: that texture a file of the pack's own (src/packs.cpp, Media\_library\...)
    over = {DIFFUSE: "--diffuse", NORMAL: "--normal", GLOSS: "--gloss"}
    for nh, opt in over.items():
        if opt in sys.argv:
            # path, or path@hash: the map texture (by its hash) the pack's file stands in for (src/packs.cpp textures.txt)
            path, _, h = sys.argv[sys.argv.index(opt) + 1].partition('@')
            taken = [p for p in taken if struct.unpack_from('<I', p, 2)[0] != nh] + [texture_param(nh, path.encode(), int(h, 16) if h else None)]
    blobs = blobs_raw(T)
    for i, (tag, ma, mi, metas, data) in enumerate(blobs):
        if tag != b'ItaM': continue
        inner = blobs_raw(data)
        for j, (t2, a2, b2, m2, d2) in enumerate(inner):
            if t2 == b'ITAM':   # the materialbin's path: a 7-bit varint length, then the path
                inner[j] = (t2, a2, b2, m2, varint(len(GENERIC)) + GENERIC)
            if t2 != b'RPTM': continue
            own, trailer = params(d2)
            inner[j] = (t2, a2, b2, m2, bytes([len(taken)]) + b''.join(taken) + trailer)
        blobs[i] = (tag, ma, mi, metas, write(data[:6], inner))
    open(out, 'wb').write(write(T[:6], blobs))
    print(f'{out}: the material\'s diffuse is {diffuse[0][10:].split(b".swatchbin")[0][-60:].decode(errors="replace")}.swatchbin')


if __name__ == '__main__':
    main()
