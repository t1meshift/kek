#!/bin/bash
# make_vm.sh SRC_VM DST_VM [KEY=VALUE ...] : a working copy of a base 86Box VM
# (never run the originals: their CMOS is set by hand) that boots boot.img and
# has hdd.img as the primary master. KEY=VALUE pairs replace lines of 86box.cfg,
# e.g. for a 486DX4-100 on the 486 board:
#   scripts/dos/make_vm.sh ~/.local/share/kek-dos/vm486 /tmp/vm486dx4 \
#     cpu_family=idx4 cpu_multi=3 cpu_speed=100000000
# A sound card: sndcard=sb16 (A220 I5 D1 H5 by default) or sndcard=sbprov2.
# Then: make_hdd.sh DST_VM/hdd.img DIR, and run_vm.sh DST_VM or open it.
set -e
SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
[ $# -ge 2 ] || { echo "usage: make_vm.sh SRC_VM DST_VM [KEY=VALUE ...]" >&2; exit 2; }
SRC="$1"; DST="$2"; shift 2
[ -f "$SRC/86box.cfg" ] || { echo "usage: make_vm.sh SRC_VM DST_VM [KEY=VALUE ...]" >&2; exit 2; }
rm -rf "$DST"; mkdir -p "$DST"
cp "$SRC/86box.cfg" "$DST/"
if [ -d "$SRC/nvr" ]; then
  cp -r "$SRC/nvr" "$DST/"
else
  mkdir -p "$DST/nvr"
fi
CFG="$DST/86box.cfg"
sed -i 's/^fdd_01_fn = .*/fdd_01_fn = boot.img/' "$CFG"
sed -i '/^\[Hard disks\]/,/^$/d' "$CFG"
printf '\n[Hard disks]\nhdd_01_parameters = 63, 16, 65, 0, ide\nhdd_01_fn = hdd.img\nhdd_01_ide_channel = 0:0\n' >> "$CFG"
# The 486 board (ami471, AMI BIOS 1993) has no IDE of its own and does not
# detect disks: it needs an ISA IDE card (else "HDD controller failure") and
# a CMOS with drive C as user type 47, 65/16/63 (else "Invalid drive C:").
# ami471.nvr.hdd is vm486's CMOS (caches on) with that drive written in.
if grep -q '^machine = ami471$' "$CFG"; then
  sed -i '/^\[Storage controllers\]/,/^$/d' "$CFG"
  printf '\n[Storage controllers]\nhdc_1 = ide_isa\n' >> "$CFG"
  cp "$SCRIPT_DIR/ami471.nvr.hdd" "$DST/nvr/ami471.nvr"
fi
for kv in "$@"; do
  key="${kv%%=*}"; val="${kv#*=}"
  if [ "$key" = sndcard ]; then
    sed -i '/^\[Sound\]/,/^$/d' "$CFG"
    printf '\n[Sound]\nsndcard = %s\n' "$val" >> "$CFG"
  elif grep -q "^$key = " "$CFG"; then
    sed -i "s|^$key = .*|$key = $val|" "$CFG"
  else
    echo "no '$key' in $CFG" >&2; exit 1
  fi
done
"$SCRIPT_DIR/make_boot_floppy.sh" "$DST/boot.img"
echo "$DST ready: put hdd.img there with make_hdd.sh"
