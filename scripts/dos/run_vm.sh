#!/bin/bash
# run_vm.sh VMDIR [TIMEOUT_S] : boots the VM, waits for "done" in RESULT.TXT,
# stops 86Box by its own PID, prints RESULT.TXT.
#
# Set KEK_86BOX_ROMS to override the 86Box ROMs directory.
[ $# -ge 1 ] && [ -f "$1/86box.cfg" ] || { echo "usage: run_vm.sh VMDIR [TIMEOUT_S]" >&2; exit 2; }
VM="$1"; LIMIT="${2:-1800}"
ROMS="${KEK_86BOX_ROMS:-/usr/share/86Box/roms}"
# A VM made by make_vm.sh keeps RESULT.TXT on its HDD (C:\); the older
# floppy-only VMs keep it on bench.img (A:\).
if [ -f "$VM/hdd.img" ]; then SRC="$VM/hdd.img@@32256"; export MTOOLS_SKIP_CHECK=1; else SRC="$VM/bench.img"; fi
86Box -N -R "$ROMS" -P "$VM" -L "$VM/86box.log" "$VM/86box.cfg" >"$VM/stdout.log" 2>&1 &
PID=$!
t=0; status="timeout"
while [ $t -lt "$LIMIT" ]; do
  if ! kill -0 $PID 2>/dev/null; then status="86Box exited"; break; fi
  if mtype -i "$SRC" ::RESULT.TXT 2>/dev/null | tr -d '\r' | grep -q '^done'; then status="done"; break; fi
  sleep 5; t=$((t+5))
done
kill $PID 2>/dev/null
# 86Box does not exit on SIGTERM (on the 486 it sits at the DOS prompt, on the Pentium it suspends).
for i in 1 2 3 4 5; do kill -0 $PID 2>/dev/null || break; sleep 1; done
kill -9 $PID 2>/dev/null
wait $PID 2>/dev/null
echo "== $status after ${t}s"
mtype -i "$SRC" ::RESULT.TXT 2>/dev/null | tr -d '\r'
