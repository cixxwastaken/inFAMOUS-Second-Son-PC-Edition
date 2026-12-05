# SecondSonPC - unwraps a fake-signed (decrypted) PS4 SELF, such as the game's eboot.bin, into the plain ELF Ghidra
# opens. Reads the input, writes a new file; never changes the input.
# Usage: python -I self_to_elf.py <eboot.bin> <eboot.elf>
import struct
import sys

SELF_MAGIC = b"\x4f\x15\x3d\x1d"


def convert(src: str, dst: str) -> None:
    data = open(src, "rb").read()
    if data[:4] == b"\x7fELF":
        sys.exit("already an ELF: nothing to do")
    if data[:4] != SELF_MAGIC:
        sys.exit("not a SELF (magic %s)" % data[:4].hex())
    num_entries = struct.unpack_from("<H", data, 0x18)[0]
    elf_off = 0x20 + num_entries * 0x20
    if data[elf_off:elf_off + 4] != b"\x7fELF":
        sys.exit("no ELF header after the SELF entries")
    e_phoff, = struct.unpack_from("<Q", data, elf_off + 0x20)
    e_phentsize, e_phnum = struct.unpack_from("<HH", data, elf_off + 0x36)
    phdrs = []
    for i in range(e_phnum):
        p_type, p_flags, p_offset, p_vaddr, p_paddr, p_filesz = struct.unpack_from(
            "<IIQQQQ", data, elf_off + e_phoff + i * e_phentsize)
        phdrs.append((p_offset, p_filesz))
    size = max([o + s for o, s in phdrs] + [e_phoff + e_phnum * e_phentsize])
    out = bytearray(size)
    head = e_phoff + e_phnum * e_phentsize
    out[:head] = data[elf_off:elf_off + head]
    copied = 0
    for i in range(num_entries):
        props, offset, filesz, memsz = struct.unpack_from("<QQQQ", data, 0x20 + i * 0x20)
        if not (props >> 11) & 1:  # not a segment's data (signature, metadata)
            continue
        if (props >> 1) & 1 or (props >> 3) & 1:
            sys.exit("entry %d is encrypted or compressed: this SELF is not decrypted" % i)
        seg = (props >> 20) & 0xFFF
        p_offset, p_filesz = phdrs[seg]
        n = min(filesz, p_filesz)
        out[p_offset:p_offset + n] = data[offset:offset + n]
        copied += 1
    # no section headers in the output
    struct.pack_into("<Q", out, 0x28, 0)          # e_shoff
    struct.pack_into("<HHH", out, 0x3A, 0, 0, 0)  # e_shentsize, e_shnum, e_shstrndx
    # 0xFE10 (the PS4's position-independent executable) is a plain ET_DYN to Ghidra's own ELF loader
    if struct.unpack_from("<H", out, 0x10)[0] == 0xFE10:
        struct.pack_into("<H", out, 0x10, 3)
    open(dst, "wb").write(out)
    e_type, = struct.unpack_from("<H", out, 0x10)
    print("%s: %d segments copied, %d bytes, ELF type 0x%x" % (dst, copied, len(out), e_type))


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__ or "usage: self_to_elf.py <eboot.bin> <eboot.elf>")
    convert(sys.argv[1], sys.argv[2])
