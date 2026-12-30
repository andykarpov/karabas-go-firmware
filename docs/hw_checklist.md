# Hardware checklist

[Русская версия](hw_checklist.ru.md)

What to check on a board before a risky change goes in: the rewrite (`docs/rewrite_plan.md`), a library bump, storage or USB work. Not every PR needs all of it: run the sections that the change can reach, and the **Smoke** section always.

Set `debug=1` in `karabas.ini` and keep a terminal on the USB serial port: most items are confirmed in the log. Mark the board in each run: **G** Karabas Go, **M** Mini, **MG** Mini G. Items for one board only say so.

## Smoke

- [ ] The board boots into the BOOT core, its menu (drawn by the core) lists the cores.
- [ ] The log: `USB host: N hardware spinlocks free`, no `PIO programs did not load`, no `Last boot hung / panicked / halted`.
- [ ] `DIAG` every 10 s: core1 loops non-zero, `usb sof 1000/s` with a max gap of about 1000 us, `disc` / `own` / `ovf` 0, no task low on stack.
- [ ] A USB keyboard behind the hub works in the boot menu; a core loads and returns to BOOT (Ctrl+Alt+Backspace).

## Cores

- [ ] BOOT core with RPC (`Link v2: RPC version ...` in the log): the menu is drawn by the core, the firmware OSD stays closed; the core list (CORES SCAN / ITEM), long names, the `core_sort` order; a chosen core starts (`RPC: the boot menu starts ...`).
- [ ] A `boot.kg` without RPC (an older one): the firmware shows `This boot.kg is too old` with its build; BTN2 makes the card a USB drive, a new `boot.kg` copied there starts after the eject.
- [ ] An OSD core (tsconf): loads, its ROMs arrive (`ROM ... ms` with the link mode in the log), Win+Esc opens and closes the OSD.
- [ ] A FILELOADER core (NES): the file list, a game loads, the last file is remembered (`/config/<id>.ini`).
- [x] A FILELOADER core with menu items (Mini G, NES, 2026-11-01): Tab / O open the core menu, Esc on its main page goes back to the files (the cursor on the same file, the game is not loaded again), an F item hotkey opens the menu, Menu+Esc opens the files again.
- [ ] A link v2 core (`Link v2: core answered in ...` in the log, no `Link v2: N v1 frames not sent`).
- [ ] The bitmap OSD of a link v2 core: a core menu (check boxes, an option list, sub-pages) with Setup / About at its end, the dialogs (toast, progress, boxes) and About.
- [ ] A `.kg` without the v2 bitstream of the board (or a `.kg1`) is not in the core list.
- [ ] A core with its own `spi_freq`.
- [ ] The heaviest core (nanomig): loads, Kickstart autoload (`FL` item with `autoload`), runs.
- [ ] Autoload (`[autoload]`): the boot menu counts down and starts the core once after power on, a key stops it; back in the menu by Ctrl+Alt+Backspace there is no countdown.
- [ ] Ctrl+Alt+Backspace (joy Start+X) goes back to BOOT without an MCU reboot and without autoload (the USB devices behind the hub stay mounted, the log shows no new boot), also from inside the OSD; held, it does not go off again in BOOT; in BOOT it reboots the MCU.
- [ ] UKNC Run SAV: with `RT11BASE.DSK` (or `BASERT11.DSK`) in `/mc0511-media`, a `.SAV` boots RT-11 and runs (log `Run SAV: name as NAME.SAV`, `RT11SAV.DSK` in FDD0); a second run keeps the disk before it as `RT11OLD.DSK`; without the template the OSD shows `No RT11BASE.DSK` and nothing changes.

## OSD

- [ ] Switches change the core at once, are saved into `/config/<id>.ini` and come back after a reload.
- [ ] Hotkeys of OSD items (Ctrl+Alt+Del of tsconf).
- [x] The key of a `Menu+key` hotkey does not reach the machine (Mini G, RK core, Specialist, 2026-11-08: `Menu+M` shows no `M` in the Monitor, also when Menu is released first; the switch still changes; F12 still resets). Ctrl+Alt+Del: same path as F12, not tried.
- [ ] A tree menu (nanomig): Enter / Right open a `►` page, Esc goes back, the cursor is kept per page, the path in the title row; a `show_if` item appears and an `enable_if` item turns grey with its switch; a hotkey of an item on another page opens that page. A flat core (tsconf) looks as before.
- [ ] Long lists: the scrollbar in the last column of the file browser (a slot per page) and the core menu (a thumb at most half the track); no scrollbar and no empty column when the list fits; the core menu scrolls with the cursor.
- [ ] `F` / `FL` browsers list the dirs (cyan, ending with `/`) and only the files with the item's extensions (in the header instead of the clock).
- [ ] `F` slots: mount, eject, the browser starts in the dir of the last image (disk 2 after disk 1), Esc to the slot's own dir.
- [ ] The file mounter reads and writes (a disk image written by the core keeps its data after a reload).
- [ ] `.sav` (NES with `CAPS_BK`): created in `saves/`, kept after another game, another core, the reboot hotkey.
- [ ] `FL` ioctl loader: the file is sent, the log CRC-32 matches the file on a PC.
- [ ] **G:** physical floppy: `[ Physical DF0 ]` / `DF1` in an `F` slot with `physical`, the core reads the drive.

## Storage

- [ ] SD card FAT32 and exFAT: the lists, long names, opening by id.
- [ ] `karabas.ini` missing: defaults, the first save from the Setup of the boot menu creates it. An invalid line (79 chars or more): `karabas.ini is invalid`, defaults.
- [ ] A save from the Setup of the boot menu (RPC CFG SET) only writes the changed keys (`karabas.new` then rename), the comments stay.
- [ ] MSC (`msc` button action or `AT+KARABAS=msc`): the msc screen on the OSD over the boot menu (the menu gets busy for CFG / CORES / HID meanwhile), the card on the PC, read / write speed, eject reboots (Linux eject, Windows "Safely Remove").
- [ ] MSC with the second card (`msc2`, BTN2 held 2 s in BOOT): "SD Card 2" on the PC, eject; no card: the screen says so, reboot after 5 s.
- [ ] `AT+KARABAS=sd2test` (BOOT core): reads at 4..24 MHz, 24 MHz may fail.
- [ ] No I/O errors in `journalctl -k` during MSC.

## Input

- [ ] USB keyboard and mouse, directly and behind a hub; the mouse in the boot menu.
- [ ] A low-speed device behind the hub (cheap gamepad, old keyboard): `own` stays 0.
- [ ] HID gamepads: with a `drivers/*.ini` and without one (the auto map); the two joystick ports keep their pads.
- [ ] Setup > Map USB gamepad (core OSD) and Setup > Gamepad of the boot menu (RPC HID): learn, save the ini, forget.
- [ ] XInput pad (8BitDo M30).
- [ ] PS/2 keyboard.
- [ ] **G:** Sega joysticks.
- [ ] On-board buttons: the actions of `core.btn` (press and hold), `bootsel`, `msc`, `msc2`.
- [ ] Keys are not lost under load (a core loading, the boot menu redrawing, debug log on).

## Printer

- [ ] USB printer (Epson LX-300): a page from a core prints whole, no repeated or lost lines (bulk OUT).

## Time and network

- [ ] RTC: Setup RTC of a core OSD and the Clock page of the boot menu (RPC SYS TIME_SET) set the date and time, kept over a power cycle.
- [ ] The RTC of the cores: MC146818A (profi: the CP/M time keeps the binary mode of register B after a core reload, no reset to 2012; pcxt: the DOS time) in BCD with an erased EEPROM (register B 02h), DS1307 (next), ZX Evolution (tsconf), MSM6242B (nanomig: the Workbench clock).
- [ ] Time zone `tz`: the Clock page of the boot menu, saved in `karabas.ini`.
- [ ] NTP sync of the boot menu (the core on the ESP uart) sets the RTC.
- [ ] Wi-Fi in the Setup of the boot menu (the core drives the ESP itself): status, scan, password, join, Forget; the CTS flow control (`AT+UART_DEF`).
- [ ] Wi-Fi: Upgrade module (`AT+CIUPDATE`) and Reset module (`AT+RESTORE`) with the progress bar.

## Serial bridge

- [ ] CDC 1 (`-if02`): the host's bytes reach the core UART and back, byte for byte, no AT, no log.
- [ ] CDC 0 (`-if00`): `AT+KARABAS=` lines answered, other bytes do not reach the core.
- [ ] `AT+KARABAS=list`, `version`, `boot` (BOOTSEL), `msc`, `msc2`, `esp` / `uart` (BOOT core: the ESP AT console and back).
- [ ] `AT+KARABAS=key:menu+esc` opens the OSD, `key:esc` closes it; `type:dir` + `key:enter` in a core; `hold:alt` / `release`. (Mini G 2026-10-31: boot menu, PC XT OSD and file browser, Ctrl+Alt+Del driven this way.)
- [ ] `AT+KARABAS=state` in the boot core and in a core; `load:<id>` from the boot core and from a running core, `load:boot`; `reset`.
- [ ] `AT+KARABAS=osd`, `osd:<item>=<value>` (the value stays after a reload), a trigger; `mount:<item>:<path>` / `eject:<item>` (the OSD shows the image).
- [ ] `AT+KARABAS=mouse:`, `click` in a core and in the boot menu; `pad:0:up` in a core; `sync` answers after the input ended; `debug:1` / `debug:0`.
- [ ] **G rev C**: `Rev C: ESP32 UART on GPIO26 / GPIO27 (USB CDC 2)` and `ESP32 UART: pio0 sm ...` in the log; `-if04` ("Karabas ESP32 serial") appears, MSC still mounts; the ESP32 boot log comes at 115200 (also the one sent before the terminal opened, up to 4 KB), typed bytes reach its console, another speed follows the terminal; a core load after it has no `No free PIO state machine for the bitstream loader`; the DIAG free heap ~16 KB lower.
- [ ] **G rev A/B**: no `Rev C` line, two CDCs (`-if00`, `-if02`) and MSC as before.
- [ ] A USB-UART adapter (FTDI, CP210x, CH34x, CDC ACM) on the USB host: `USB UART mounted` in the log, the core UART goes to it both ways at 115200 (tsconf ZiFi) and at the EVO RS232 speed; CDC 0 keeps the log and `AT+KARABAS=`; unplugged, the core UART goes back to CDC 1; a second adapter is ignored.

## Displays

- [ ] The boot menu takes its look from `[ft812]` (colors, time, date, char, start sound, key click, mouse speed); a change in its Setup is saved and comes back after a reload.
- [ ] The boot menu starts in the video mode of `[ft812] video_mode` (640x480 without it); Setup > Display > Video mode switches to the other mode, Keep keeps it, without Keep it goes back after 15 s; the monitor takes both modes.
- [ ] **MG:** a core that drives the FT812 itself starts its picture after the boot menu (the firmware resets the FT812 before it).
- [ ] LED matrix: `core` (the boot scroll, core meters), `scroll`, `effect` (clock, drive with the image slots), `image`, `blank`; `[matrix]` brightness and the clock / meter look; the icon in BOOTSEL and MSC; the progress bar while a core loads.
- [ ] OLED.

## Karabas Notebook

Nothing here was run yet. In this order, the panel cable not connected before the last item.

- [ ] First start from a bench supply with a current limit, without the battery: the supplies, then `AT+KARABAS=version` says board 4.
- [ ] `AT+KARABAS=state`: `expander=1`, `battery=1`; `in` changes with each side button, the headphones and the adapter.
- [ ] A `.kg` without the notebook board is refused; the boot menu and the board test show their picture on HDMI, with sound and in DVI only mode (the pairs are inverted in the core).
- [ ] Volume and brightness: steps, the repeat of a held button, the popup, the levels after a restart.
- [ ] Headphones in: the speakers go silent, the volume is that of the headphones; out: back.
- [ ] The power button: a short press switches off, in the menu, in a core, while a core loads, in USB drive mode; the notebook starts again with the same button.
- [ ] The panel supply and the backlight without the panel: the boot menu has caps bit 12, so J21 gets 3.3 V and J22 the backlight voltage as soon as it runs. Measure both, then ring out the cable (`docs/panel-cable-check.md` of karabas-notebook-pcb) before the panel is connected.
- [ ] The panel: the boot menu in 640 x 480 and 800 x 600, the board test; no flicker, no shifted colours, a clean gradient.

## Diagnostics

- [ ] About shows the FPGA build and the firmware build; `AT+KARABAS=version`.
- [ ] `debug=0`: no log, nothing slower, the log buffer freed (DIAG free heap 8 KB more). `debug=1`: the boot log is kept until a terminal opens the port; `AT+KARABAS=debug:1` / `debug:0` take and free the buffer.
- [ ] A CDC flood (a heavy log) with keys typed: no hang, no reset of the port.
- [ ] The watchdog (`debug=1`, `[setup] watchdog=1`): a hang reboots and the next boot logs `Last boot hung: ...`.

## Baseline

Measured on master before the rewrite, to compare against: 2026-10-27, master 3d1d797 (Pico-PIO-USB 0.7.3), Mini G, `debug=1`, the same SD cards.

| What | How | Value |
|---|---|---|
| Firmware size | `arm-none-eabi-size` of the minig elf | 618296 text, 12032 data, 140840 bss (3d1d797) |
| Boot to the BOOT core | the USB disconnect of the reboot to `Core type: Boot` in the log | ~1.6 s (after an MSC eject) |
| BOOT core bitstream | `Elapsed time` in the log | 504..506 ms (693096 bytes) |
| nanomig load | bitstream + ROMs + Kickstart | bitstream 619 ms (746600 bytes); Kickstart 512 KB in 1117 ms (burst); the core runs ~2.6 s after the choice. Booting from a 14 GB HDF: ~700 sector reads in 10 s, the longest wait 4.9 ms |
| File loader | a NES game, ms and KB/s in the log | NES bitstream 605 ms; a 256 KB game in 1093 ms (burst); `.sav` mounted |
| MSC SD1 read / write | `dd` with `iflag=direct` / `oflag=direct`, exFAT 32 GB | read 469 kB/s (64 MB), write 399 kB/s (32 MB) |
| MSC SD2 read | the same with `msc2`, mounted read-only (no writes to the second card) | read 375 kB/s (25 MB) |
| `DIAG` | loops per core, max gaps, heap, the lowest stacks, SOF | BOOT core, FT browser idle: core0 ~2200 loops/s, max gap 10..15 ms; core1 ~85000, max gap ~440 us; heap free 50080; stack free APP 3523, USB 1745, USBD 942, INPUT 817, MATRIX 902, OLED 928 words; SOF 1000/s, max gap ~1015 us, max frame ~210 us (low-speed pad behind the hub) |
| Host resets of the USB device port | `reset full-speed USB device` in `journalctl -k` | already there with `debug=1` before the rewrite: from a few to 200+ an hour, also once while nanomig booted from its HDF |
