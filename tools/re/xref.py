"""Small RE helpers for forza_durango_release_final.exe (FH2, 24 Nov 2015 build).

  python xref.py <exe> str  <text>           find an ASCII/UTF-16 string and the code that LEAs it
  python xref.py <exe> dis  <rva> [count]    disassemble count instructions at an RVA
  python xref.py <exe> calls <rva>           list RIP-relative refs / calls *to* an RVA

RVAs are offsets from the image base (0x140000000).
"""
import struct
import sys

import capstone
import pefile

BASE = 0x140000000


class Image:
    def __init__(self, path):
        self.pe = pefile.PE(path, fast_load=True)
        self.data = self.pe.get_memory_mapped_image()
        text = next(s for s in self.pe.sections if s.Name.rstrip(b"\0") == b".text")
        self.text_lo = text.VirtualAddress
        self.text_hi = text.VirtualAddress + text.Misc_VirtualSize
        self.md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)

    def find_all(self, needle):
        out, i = [], self.data.find(needle)
        while i >= 0:
            out.append(i)
            i = self.data.find(needle, i + 1)
        return out

    def rip_refs(self, target):
        """Every lea/mov/call/jmp whose rip-relative disp32 lands on target (rva)."""
        d, hits = self.data, []
        for off in range(self.text_lo, self.text_hi - 4):
            # a disp32 at off; the instruction ends at off+4 (+imm bytes, rare for lea/call)
            rel = struct.unpack_from("<i", d, off)[0]
            if off + 4 + rel == target:
                hits.append(off)
        return hits

    def dis(self, rva, count=40):
        code = self.data[rva:rva + count * 15]
        for n, ins in enumerate(self.md.disasm(code, BASE + rva)):
            if n >= count:
                break
            print(f"{ins.address - BASE:#09x}  {ins.bytes.hex():<24} {ins.mnemonic} {ins.op_str}")

    def owner(self, site, back=0x400):
        """The instruction that starts just before a disp32 at `site` (tries 2..7 bytes back)."""
        for k in range(2, 8):
            start = site - k
            for ins in self.md.disasm(self.data[start:start + 16], BASE + start):
                if ins.address - BASE + ins.size in (site + 4, site + 5, site + 8):
                    return ins
                break
        return None


def main():
    img = Image(sys.argv[1])
    cmd = sys.argv[2]
    if cmd == "str":
        text = sys.argv[3]
        for enc, needle in (("ascii", text.encode() + b"\0"), ("utf16", text.encode("utf-16-le") + b"\0\0")):
            for at in img.find_all(needle):
                print(f"{enc} string at {at:#x}")
                for site in img.rip_refs(at):
                    ins = img.owner(site)
                    desc = f"{ins.mnemonic} {ins.op_str}" if ins else "?"
                    print(f"   ref at {site:#x}: {desc}")
    elif cmd == "dis":
        img.dis(int(sys.argv[3], 16), int(sys.argv[4]) if len(sys.argv) > 4 else 40)
    elif cmd == "calls":
        t = int(sys.argv[3], 16)
        for site in img.rip_refs(t):
            ins = img.owner(site)
            print(f"{site:#x}: {ins.mnemonic + ' ' + ins.op_str if ins else '?'}")


if __name__ == "__main__":
    main()
