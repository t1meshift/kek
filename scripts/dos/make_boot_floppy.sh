#!/bin/bash
# make_boot_floppy.sh IMAGE [FREEDOS_BOOT_IMG] : a FreeDOS 1.4 boot floppy that
# does nothing but hand over to the HDD: C:, CD \, CALL AUTORUN.BAT, then
# FDAPM POWEROFF if the HDD has a file named POWEROFF (a measurement run; an
# interactive one leaves it out and stays at the prompt). The Pentium powers
# off; the 486 boards cannot, and FDAPM prints an invalid opcode there, which
# is harmless: run_vm.sh stops 86Box itself. Made once per VM and never
# rewritten: what a run does lives on the HDD (make_hdd.sh).
#
# Base image (FreeDOS 1.4 Floppy Edition's 144m/x86BOOT.img) is taken from
# arg 2, $FREEDOS_BOOT_IMG, or ${KEK_DOS_DIR:-$HOME/.local/share/kek-dos}/x86BOOT.img.
set -e
[ $# -ge 1 ] && [ $# -le 2 ] && [ -n "$1" ] || { echo "usage: make_boot_floppy.sh IMAGE [FREEDOS_BOOT_IMG]" >&2; exit 2; }
IMG="$1"
BOOT_IMG="${2:-${FREEDOS_BOOT_IMG:-${KEK_DOS_DIR:-$HOME/.local/share/kek-dos}/x86BOOT.img}}"
[ -f "$BOOT_IMG" ] || { echo "FreeDOS 1.4 boot floppy not found: $BOOT_IMG (place x86BOOT.img there or set FREEDOS_BOOT_IMG)" >&2; exit 1; }
cp "$BOOT_IMG" "$IMG"
chmod u+w "$IMG"
mdel -i "$IMG" ::SETUP.BAT 2>/dev/null || true
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
printf '!LASTDRIVE=Z\r\n!FILES=40\r\nSHELL=\\FREEDOS\\BIN\\COMMAND.COM \\FREEDOS\\BIN /E:2048 /P=\\FDAUTO.BAT\r\n' > "$T/fdconfig.sys"
printf '@ECHO OFF\r\nSET PATH=A:\\FREEDOS\\BIN\r\nC:\r\nCD \\\r\nIF EXIST C:\\AUTORUN.BAT CALL C:\\AUTORUN.BAT\r\nIF EXIST C:\\POWEROFF FDAPM POWEROFF\r\n' > "$T/fdauto.bat"
mcopy -o -i "$IMG" "$T/fdconfig.sys" ::FDCONFIG.SYS
mcopy -o -i "$IMG" "$T/fdauto.bat" ::FDAUTO.BAT
