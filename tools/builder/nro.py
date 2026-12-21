"""The Switch's homebrew file format: an ELF made into an NRO, with its NACP (name, author, version).

Written from the format as switchbrew documents it, so that building needs no devkitPro tools. Gives the same bytes as
devkitPro's elf2nro and nacptool for what the port uses (no RomFS).
"""

import struct

PAGE = 0x1000


def _page(n):
    return (n + PAGE - 1) & ~(PAGE - 1)


def make_nacp(name, author, version):
    nacp = bytearray(0x4000)
    for i in range(12):  # the languages; all the same
        base = i * 0x300
        nacp[base:base + 0x1FF] = name.encode()[:0x1FF].ljust(0x1FF, b"\0")
        nacp[base + 0x200:base + 0x2FF] = author.encode()[:0xFF].ljust(0xFF, b"\0")
    struct.pack_into("<I", nacp, 0x3024, 0x100)
    struct.pack_into("<I", nacp, 0x302C, 0xBFF)
    struct.pack_into("<I", nacp, 0x3034, 0x10000)
    nacp[0x3040:0x3060] = bytes([0x0C, 0xFF, 0xFF, 0x0A, 0xFF, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x0D, 0x0D]) + b"\xFF" * 20
    nacp[0x3060:0x306F] = version.encode()[:0xF].ljust(0xF, b"\0")
    struct.pack_into("<I", nacp, 0x3080, 0x3E00000)
    struct.pack_into("<I", nacp, 0x3088, 0x180000)
    struct.pack_into("<I", nacp, 0x30F0, 0x102)
    return bytes(nacp)


def elf_to_nro(elf, nacp=None, icon=b""):
    """elf: the bytes of the linked program; icon: a 256x256 JPEG for the Homebrew Menu, or none. Returns the NRO."""
    if elf[:4] != b"\x7fELF" or struct.unpack_from("<H", elf, 0x12)[0] != 183:
        raise ValueError("not an AArch64 ELF")
    phoff, shoff = struct.unpack_from("<QQ", elf, 0x20)
    phentsize, phnum, shentsize, shnum = struct.unpack_from("<HHHH", elf, 0x36)
    phdrs = [struct.unpack_from("<IIQQQQQQ", elf, phoff + i * phentsize) for i in range(phnum)]
    loads = [p for p in phdrs if p[0] == 1]  # PT_LOAD: code, read only data, data
    if len(loads) < 3:
        raise ValueError("expected three loadable segments")
    segments, size = [], 0
    for _, _, offset, vaddr, _, filesz, _, _ in loads[:3]:
        segments.append((vaddr, _page(filesz), elf[offset:offset + filesz]))
        size = _page(size + _page(filesz))
    last = loads[2]
    bss = max(0, last[6] - _page(last[5]))  # memsz beyond the data in the file
    bss = _page(bss) if bss else 0

    build_id = b"\0" * 0x20
    for i in range(shnum):
        sh_type, _, _, sh_offset = struct.unpack_from("<IQQQ", elf, shoff + i * shentsize + 4)
        if sh_type != 7:  # SHT_NOTE
            continue
        namesz, descsz, ntype = struct.unpack_from("<III", elf, sh_offset)
        if ntype == 3 and namesz == 4 and elf[sh_offset + 12:sh_offset + 16] == b"GNU\0":  # NT_GNU_BUILD_ID
            build_id = elf[sh_offset + 16:sh_offset + 16 + min(descsz, 0x20)].ljust(0x20, b"\0")

    out = bytearray(max(v + s for v, s, _ in segments))
    for vaddr, seg_size, data in segments:
        out[vaddr:vaddr + len(data)] = data
    header = b"NRO0" + struct.pack("<III", 0, size, 0)
    header += b"".join(struct.pack("<II", v, s) for v, s, _ in segments)
    header += struct.pack("<II", bss, 0) + build_id + b"\0" * 0x20
    out[0x10:0x10 + len(header)] = header
    if nacp is None:
        return bytes(out)
    out = out[:size].ljust(size, b"\0")
    icon_at = 0x38 if icon else 0
    assets = b"ASET" + struct.pack("<I", 0) + struct.pack("<QQ", icon_at, len(icon))
    assets += struct.pack("<QQ", 0x38 + len(icon), len(nacp)) + struct.pack("<QQ", 0, 0)
    return bytes(out) + assets + icon + nacp


if __name__ == "__main__":
    import sys
    elf_path, nro_path, name, author, version = sys.argv[1:6]
    with open(elf_path, "rb") as f:
        nro = elf_to_nro(f.read(), make_nacp(name, author, version))
    with open(nro_path, "wb") as f:
        f.write(nro)
