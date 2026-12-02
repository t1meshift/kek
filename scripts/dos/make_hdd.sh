#!/bin/bash
# make_hdd.sh IMAGE DIR : a 32 MB FAT16 HDD image (63 sectors, 16 heads,
# 65 cylinders: hdd_01_parameters = 63, 16, 65, 0, ide) holding DIR's tree
# at C:\, with every name cut to 8.3 and upper-cased the way DOS without a
# long-file-name driver looks it up (grunt_atlas.kif -> GRUNT_AT.KIF).
# Put an AUTORUN.BAT in DIR: the boot floppy (make_boot_floppy.sh) runs it.
# A run that writes C:\RESULT.TXT ending in a "done" line is what
# run_vm.sh waits for.
set -e
SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
[ $# -eq 2 ] && [ -n "$1" ] && [ -d "$2" ] || { echo "usage: make_hdd.sh IMAGE DIR" >&2; exit 2; }
IMG="$1"; SRC="$2"
CYL=65; HEADS=16; SPT=63
TOTAL=$((CYL * HEADS * SPT))
WORK=$(mktemp -d); trap 'rm -rf "$WORK"' EXIT

rm -f "$IMG"
dd if=/dev/zero of="$IMG" bs=512 count=$TOTAL status=none
printf 'label: dos\nstart=63, type=6, bootable\n' | sfdisk -q "$IMG"
# sfdisk writes the end CHS for a 255-head geometry; FreeDOS warns when it
# does not match the BIOS's 16 heads. Last sector 65519 = C 64, H 15, S 63.
printf '\x0f\x3f\x40' | dd of="$IMG" bs=1 seek=451 conv=notrunc status=none
mkfs.fat -F 16 -n KEK -h $SPT --offset $SPT "$IMG" $(((TOTAL - SPT) / 2)) >/dev/null

as --32 -o "$WORK/mbr.o" "$SCRIPT_DIR/mbr_chainload.S"
ld -m elf_i386 -Ttext 0 -o "$WORK/mbr.elf" "$WORK/mbr.o"
objcopy -O binary -j .text "$WORK/mbr.elf" "$WORK/mbr.bin"
[ "$(stat -c%s "$WORK/mbr.bin")" -le 440 ] || { echo "MBR code too big" >&2; exit 1; }
dd if="$WORK/mbr.bin" of="$IMG" conv=notrunc status=none

export MTOOLS_SKIP_CHECK=1
H="$IMG@@$((SPT * 512))"
short() { local b="$1" n e; n="${b%.*}"; e=""; [ "$n" != "$b" ] && e="${b##*.}"
  n="${n:0:8}"; e="${e:0:3}"; [ -n "$e" ] && b="$n.$e" || b="$n"; printf '%s' "$b" | tr a-z A-Z; }
declare -A seen
copy() { # src_dir dos_dir
  local f s d
  for f in "$1"/*; do
    [ -e "$f" ] || continue
    s=$(short "$(basename "$f")"); d="$2/$s"
    if [ -n "${seen[$d]}" ]; then echo "8.3 clash: $f and ${seen[$d]} both become $d" >&2; exit 1; fi
    seen[$d]="$f"
    if [ -d "$f" ]; then mmd -i "$H" "::$d"; copy "$f" "$d"; else mcopy -i "$H" "$f" "::$d"; fi
  done
}
copy "$SRC" ""
mdir -/ -i "$H" :: | grep -vE '^$|Volume|Directory for' | head -40
