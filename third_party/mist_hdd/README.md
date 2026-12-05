# mist_hdd: the IDE handler of mist-firmware

`hdd.c`, `hdd.h`, `hdd_internal.h`, `scsi.h` of https://github.com/mist-devel/mist-firmware, commit
e04a35d of 2026-11-25: the ATA commands of the IDE drives of Minimig (Jakub Bednarski and the MiST
authors). **GPL-3.0-or-later** (`LICENSE`, the header of `hdd.c`): the rest of the firmware is MIT,
a firmware binary with this directory is GPL-3.

The Amiga core nanomig-aga keeps the task file, the status and the sector fifo of the drive (`ide.v`
of Minimig); `hdd.c` runs the commands on an HDF file of the SD card over target 09 HDD of MCU link
v2 (`docs/link_v2.md` 5.10). Our changes are marked `karabas`:

- `hdd_port.h` (ours) replaces the MiST headers: the FPGA side (`EnableFpga()` / `SPI()` sequences,
  `GetFPGAStatus()`) is target 09 through `src/storage/ide_hdd.c`, the file is a plain FatFs `FIL`
  (MiST `IDXFile` without its cluster index), no QSPI, no direct SD to FPGA transfers;
- every wait for the FPGA has a timeout and ends the command; a `READ` checks the task file before
  each block after the first (`SameCommand`), so a new command after an Amiga reset is not fed the
  sectors of the old one;
- the ATAPI / CD-ROM / CD audio part is under `#if HDD_CDROM` (0: the core has no ATAPI). It is
  upstream as it is: to turn it on, take `cue_parser.c` and port its FPGA sites too (`WritePacket`,
  `ATA_Packet`, `cdrom_playaudio`, the CDDA poll of `HandleHDD`). With it off a `PACKET` and an
  `IDENTIFY PACKET DEVICE` end with ABRT (MiST answered a non-CD-ROM unit with no cause / 0x02);
- a failed SD read ends a `READ` / `READ VERIFY` with UNC (0x40, END|IRQ|ERR, before the data of
  the block, while the drive is BSY so `ide.v` takes the error register); MiST sent zero-padded data;
- `READ` / `WRITE MULTIPLE` before a `SET MULTIPLE MODE` end with ABRT (MiST looped on blocks of 0);
- `SendHDFCfg()` does nothing: target 09 has no `CMD_IDE_CFG_WR` (the drives of the core are fixed);
- no whole card / partition modes (`HDF_CARD*`);
- fixed-width integers where MiST relies on a 32-bit `long` (the RDB blocks, LBA), so the host tests
  run the same code;
- no growth of the file past its end, an error for a request past it (IDNF) or a failed write (a
  read-only file: ABRT at the end), a seek per written block, the file synced when the writes stop
  instead of after each block (`hdd_file_written()`);
- `sector_buffer` and `sd_image` are pointers the port sets only while a hard file is open (10 KB
  no other core needs), `GetHDFFileType()` takes its `FIL` from the heap for the check, the
  IDENTIFY model name is the file name without its directory (`hardfileTYPE.name` is the full
  path, 256 bytes).

Tests: `test/test_mist_hdd` (host, Unity).
