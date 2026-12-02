# DOS / 86Box runner scripts

Scripts for running DJGPP builds of `kek` (benchmarks, demo, template) under
86Box using a 32 MB FAT16 hard-disk image and a fixed FreeDOS 1.4 boot floppy.
The floppy only boots FreeDOS and calls `C:\AUTORUN.BAT`; executables, assets,
`CWSDPMI.EXE`, and output live on `C:`, so runs are not constrained to 1.44 MB.

## Files

| File | Purpose |
| --- | --- |
| `make_vm.sh` | Copies a base 86Box VM into a working directory, attaches `boot.img` and `hdd.img`, applies `KEY=VALUE` overrides to `86box.cfg` (e.g. CPU or `sndcard`), and builds `boot.img` |
| `make_hdd.sh` | Builds a 32 MB FAT16 HDD image (`63, 16, 65`) from a host directory tree, truncating names to uppercase 8.3 (failing on clashes) and installing the chainload MBR |
| `make_boot_floppy.sh` | Produces the fixed FreeDOS 1.4 boot floppy that runs `C:\AUTORUN.BAT` and optionally `FDAPM POWEROFF` if `C:\POWEROFF` exists |
| `mbr_chainload.S` | 62-byte 16-bit MBR assembled by `make_hdd.sh` so boards that boot `C:` first chainload the floppy (`A:`) |
| `run_vm.sh` | Launches 86Box, polls `RESULT.TXT` for a line starting with `done`, stops 86Box by PID, and prints `RESULT.TXT` |
| `ami471.nvr.hdd` | 128-byte CMOS image for the `ami471` 486 board (caches on, drive C = user type 47, `65/16/63`) |

## Prerequisites

Host tools: `86Box`, `mtools` (`mcopy`, `mmd`, `mdir`, `mdel`, `mtype`),
`dosfstools` (`mkfs.fat`), `util-linux` (`sfdisk`), GNU binutils (`as`, `ld`,
`objcopy`).

External files (not kept in this repository):
- DJGPP cross-toolchain (`cmake/toolchain-djgpp.cmake`, default `~/.local/share/kek-dos/root/usr`) and `CWSDPMI.EXE`
- Base 86Box VM directories (`86box.cfg` + `nvr/`, e.g. `~/.local/share/kek-dos/vm486`, `vm586`, `vmp2`)
- FreeDOS 1.4 Floppy Edition's `144m/x86BOOT.img`, placed at `${KEK_DOS_DIR:-~/.local/share/kek-dos}/x86BOOT.img` or passed via `FREEDOS_BOOT_IMG`
- 86Box ROMs, overridable via `KEK_86BOX_ROMS` (default `/usr/share/86Box/roms`)

## Usage

```sh
# 1. Make a working copy of a base VM (never run the originals)
scripts/dos/make_vm.sh ~/.local/share/kek-dos/vm486 /tmp/vm486dx4 \
  cpu_family=idx4 cpu_multi=3 cpu_speed=100000000

# 2. Pack a host directory into hdd.img
#    Put CWSDPMI.EXE, your EXE(s), assets, AUTORUN.BAT (writing C:\RESULT.TXT
#    ending with "done"), and an empty POWEROFF file for unattended runs
#    (omit POWEROFF for an interactive VM).
scripts/dos/make_hdd.sh /tmp/vm486dx4/hdd.img /tmp/run_dir

# 3. Boot, wait for "done" in RESULT.TXT, stop 86Box, and print the output
scripts/dos/run_vm.sh /tmp/vm486dx4 600
```

For audio testing, pass `sndcard=sb16` or `sndcard=sbprov2` to `make_vm.sh`.

## Notes and gotchas

- **Pentium boots `C:` first**: an HDD with an empty MBR hangs after POST, so
  `make_hdd.sh` installs `mbr_chainload.S` to hand off to `A:`.
- **`ami471` 486 board**: has no onboard IDE ("HDD controller failure") and
  does not auto-detect drives ("Invalid drive C:"). `make_vm.sh` adds
  `hdc_1 = ide_isa` and copies `ami471.nvr.hdd`.
- **`sfdisk` end CHS**: `sfdisk` writes the partition end CHS for 255 heads;
  `make_hdd.sh` patches it for 16 heads (`65/16/63`) so FreeDOS does not warn.
- **Shutdown**: 86Box ignores `SIGTERM` on these boards; `run_vm.sh` waits up
  to 5 s after `SIGTERM`, then sends `SIGKILL` once `RESULT.TXT` reports `done`.
