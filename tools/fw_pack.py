#!/usr/bin/env python3
"""The release files of a board from the bootloader and the program (lib/common/fw_slots.h):

  <out>.kgfw  the image of slot A: the header page (fw_hdr_t) and the program; the boot menu
              downloads it (Setup > Updates, RPC UPDATE FW_APPLY)
  <out>.uf2   all of the flash for BOOTSEL / kgff: the bootloader at 0, its boot info (the layout
              it copies by: the firmware stages updates only for it), the image in slot A, and a
              sector of zeros at slot B (no header there: no older update waits). Layout 2 fits
              in 2 MB (the 25Q16 of some boards)

  fw_pack.py --boot kg_boot.bin --app karabas_go.bin --hw 1 --version 26120501 --out build/karabas_go
"""
import argparse
import struct
import sys
import zlib

XIP_BASE = 0x10000000
BOOT_INFO = 0x00F000
SLOT_A = 0x010000
SLOT_B = 0x100000
SLOT_SIZE = 0x0F0000
HDR_SIZE = 0x100
LINK_ADDR = XIP_BASE + SLOT_A + HDR_SIZE
MAGIC = 0x5746474B
BOOT_MAGIC = 0x4C42474B
LAYOUT = 2

UF2_MAGIC0, UF2_MAGIC1, UF2_MAGIC_END = 0x0A324655, 0x9E5D5157, 0x0AB16F30
UF2_FLAG_FAMILY = 0x00002000
RP2040_FAMILY = 0xE48BFF56


def header(hw, version, prog):
    v = version.encode("ascii")[:15].ljust(16, b"\0")
    h = struct.pack("<IHBBIII16s", MAGIC, LAYOUT, hw, 0, LINK_ADDR, len(prog), zlib.crc32(prog), v)
    h += struct.pack("<I", zlib.crc32(h))
    return h.ljust(HDR_SIZE, b"\xff")


def uf2(pieces):
    """pieces: (flash offset of a sector, bytes); 256-byte blocks, one numbering for all. Every
    piece is filled up to whole 4 KB sectors: the bootrom erases a sector for each block of a
    sector it gets only in part (the bench, 2026-12-05: only the last page of each was left)"""
    blocks = []
    for ofs, data in pieces:
        assert ofs % 4096 == 0
        data = data + b"\xff" * (-len(data) % 4096)
        for i in range(0, len(data), 256):
            blocks.append((XIP_BASE + ofs + i, data[i:i + 256]))
    out = bytearray()
    for n, (addr, payload) in enumerate(blocks):
        out += struct.pack("<IIIIIIII", UF2_MAGIC0, UF2_MAGIC1, UF2_FLAG_FAMILY, addr, 256, n,
                           len(blocks), RP2040_FAMILY)
        out += payload.ljust(476, b"\0")
        out += struct.pack("<I", UF2_MAGIC_END)
    return bytes(out)


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--boot", required=True)
    a.add_argument("--app", required=True)
    a.add_argument("--hw", type=int, required=True)
    a.add_argument("--version", required=True)
    a.add_argument("--out", required=True)
    o = a.parse_args()
    boot = open(o.boot, "rb").read()
    prog = open(o.app, "rb").read()
    if len(boot) > BOOT_INFO:
        sys.exit(f"fw_pack: the bootloader is {len(boot)} bytes, the room is {BOOT_INFO}")
    if len(prog) > SLOT_SIZE - HDR_SIZE:
        sys.exit(f"fw_pack: the program is {len(prog)} bytes, the slot has {SLOT_SIZE - HDR_SIZE}")
    # the program linked for slot A (cmake/memmap_slot.ld): the reset vector inside it
    sp, reset = struct.unpack_from("<II", prog, 0)
    if not (LINK_ADDR < (reset & ~1) < LINK_ADDR + len(prog)) or not 0x20000000 <= sp <= 0x20042000:
        sys.exit(f"fw_pack: {o.app} is not linked at 0x{LINK_ADDR:08x} (reset 0x{reset:08x})")
    image = header(o.hw, o.version, prog) + prog
    open(o.out + ".kgfw", "wb").write(image)
    info = struct.pack("<IHH", BOOT_MAGIC, LAYOUT, 0xFFFF)
    open(o.out + ".uf2", "wb").write(uf2([(0, boot), (BOOT_INFO, info), (SLOT_A, image), (SLOT_B, bytes(4096))]))


if __name__ == "__main__":
    main()
