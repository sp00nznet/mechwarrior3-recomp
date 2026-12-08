#!/bin/bash
# tools/vm.sh <name> <secs> [host args...]: copy the farm build to the test VM,
# run it there muted under the machine's netlab lock (tools/vmrun.ps1), and
# fetch its log, the game's own logs and the screenshots into work/runs/.
#   tools/vm.sh boot 90 --watchdog 80 --shot 60 menu.bmp
# A --shot file is a bare name: it lands in the VM's run folder and comes back.
# NETLAB (the recomp-netlab checkout), VM (ssh target), BOX, VMDIR, GAME override.
# HEADLESS=1 runs it over ssh (session 0) instead of on the VM's desktop, where
# Direct3D finds no adapter.
set -e
name=$1 secs=$2; shift 2
NETLAB=${NETLAB:-/f/projects/tools/recomp-netlab}
VM=${VM:?set VM to the test VM, as user@host}
BOX=${BOX:-testbox3}
VMDIR=${VMDIR:-C:/netlab/mw3-run}
GAME=${GAME:-C:/netlab/mw3game}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BUILD=${BUILD:-$ROOT/build-farm-mw3/mw3.exe}
[ -f "$BUILD" ] || BUILD=$ROOT/build-farm/mw3.exe
OUT=$ROOT/work/runs; mkdir -p "$OUT"
args= sends=
for a in "$@"; do
  case $a in
    *.bmp|*.wav) a="$VMDIR/$a" ;;
    *.txt) [ -f "$a" ] && sends="$sends $a" && a="$VMDIR/$(basename "$a")" ;;   # a --script goes over
  esac
  args="$args $a"
done
printf '%s\n' "$args" > "$OUT/$name.args"
w=$(printf %s "$VMDIR" | tr / '\\')
timeout -k 5 60 ssh -o BatchMode=yes "$VM" "cmd /c if not exist $w mkdir $w" || true
timeout -k 5 120 scp -q "$BUILD" "$ROOT/tools/vmrun.ps1" "$OUT/$name.args" $sends "$VM:$VMDIR/"
for try in $(seq 15); do   # the box is shared: a busy lock is waited out 60 s at a time
  NETLAB_LOCK_TIMEOUT=60 timeout -k 10 $((secs + 90)) "$NETLAB/netlab" lock "$BOX" -- \
    ssh -o BatchMode=yes "$VM" "powershell -NoProfile -ExecutionPolicy Bypass -File $VMDIR/vmrun.ps1 -Name $name -Secs $secs -Game $GAME -Out $VMDIR${HEADLESS:+ -Headless}" \
    > "$OUT/$name.ssh.txt" 2>&1 || echo "[vm.sh] ssh/lock exit $?"
  grep -q "gave up waiting" "$OUT/$name.ssh.txt" || break
done
timeout -k 5 120 scp -q "$VM:$VMDIR/$name.log" "$VM:$VMDIR/$name.log.err" "$OUT/" || true
timeout -k 5 60 scp -q "$VM:$GAME/mech3.out" "$OUT/$name.mech3.out" || true
timeout -k 5 60 scp -q "$VM:$GAME/mech3.err" "$OUT/$name.mech3.err" || true
for s in $sends; do   # a script's shots land beside it
  for f in $(awk '$2 == "shot" || $2 == "screen" { print $3 }' "$s"); do timeout -k 5 120 scp -q "$VM:$VMDIR/$f" "$OUT/" || echo "[vm.sh] no $f"; done
done
for a in "$@"; do
  case $a in *.bmp|*.wav) timeout -k 5 120 scp -q "$VM:$VMDIR/$a" "$OUT/" || echo "[vm.sh] no $a" ;; esac
done
