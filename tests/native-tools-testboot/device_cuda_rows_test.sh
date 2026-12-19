#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
set -eu
kit=tests/native-tools-testboot
rc=$kit/nvidia_native_tools_testboot
work=$(mktemp -d "${TMPDIR:?}/device-rows.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
MODS=$work/mods
OUT=$work/out
mkdir "$MODS" "$OUT"
sed -n '/^device_cuda_rows()/,/^}/p' "$rc" > "$work/functions"
grep -q '^device_cuda_rows()' "$work/functions" || { echo 'FAIL missing device_cuda_rows'; exit 1; }
awk '/^[[:space:]]+cuda_launch_row [|]/{launch=NR}
    /^[[:space:]]+device_cuda_rows [|][|] :/{rows=NR}
    END {exit !(launch && rows > launch)}' "$rc"
. "$work/functions"
row() { echo "$1 $2" >> "$OUT/status"; }
running() { :; }
hash_ok() { [ "$1" != device_bad_hash ]; }
pt_refused() { return 1; }
PT=1
for name in device_pass device_timeout device_bad_hash device_last; do
    cat > "$MODS/$name" <<'PROBE'
#!/bin/sh
[ "$CUDA_NATIVE_BACKEND" = nvrm ] || exit 1
[ "$CUBLAS_NATIVE_BACKEND" = device ] || exit 1
case $0 in
*timeout) exec sleep 10 ;;
*bad_hash) touch forbidden ;;
esac
echo "verified ${0##*/}"
PROBE
    chmod +x "$MODS/$name"
done
cat > "$MODS/device-cuda-rows.txt" <<'ROWS'
driver_api-0001 device_pass
runtime_api-0002 device_timeout
cublas-0003 device_bad_hash
ptx-0004 device_last
ROWS
device_cuda_rows || :
grep -qx 'device-cuda-rows fail' "$OUT/status"
cut -f1,2 "$OUT/device-cuda-rows.tsv" > "$work/actual"
printf 'driver_api-0001\tpass\nruntime_api-0002\tfail\ncublas-0003\tfail\nptx-0004\tpass\n' | diff -u - "$work/actual"
test ! -e "$OUT/forbidden"
grep -q 'verified device_last' "$OUT/device_last.out"
echo 'ok timeout and hash failure preserve subsequent coverage evidence'
for script in make-be.sh check-be.sh; do
    grep '^OPTIONAL=' "$kit/$script" | grep -q 'device-cuda-rows.txt'
    grep 'nvptx-compile.*_.*=0*555' "$kit/$script" | grep -q device_
done
cat > "$MODS/device_math" <<'PROBE'
#!/bin/sh
echo "$1" >> calls
PROBE
chmod +x "$MODS/device_math"
cat > "$MODS/device-cuda-rows.txt" <<'ROWS'
ptx-0043 device_math add
ptx-0044 device_math sub
ptx-0080 device_math hints
ptx-0081 device_math hints
ROWS
device_cuda_rows
printf 'add\nsub\nhints\n' | diff -u - "$OUT/calls"
test "$(wc -l < "$OUT/device-cuda-rows.tsv")" -eq 4
for script in make-be.sh check-be.sh; do
    grep '^OPTIONAL=' "$kit/$script" | grep -q 'device_math'
done
echo 'ok distinct arguments run independently and shared cases run once'
. "$kit/guard.sh"
guard_device_manifest "$MODS" "device_math"
for invalid in 'ptx-0043 ../device_math' 'ptx-0043 device_unknown' 'ptx-0043 device_math --bad' 'ptx-0043 device_math add extra'; do
    echo "$invalid" > "$MODS/device-cuda-rows.txt"
    if guard_device_manifest "$MODS" "device_math"; then exit 1; fi
done
printf 'ptx-0043 device_math\nptx-0043 device_math\n' > "$MODS/device-cuda-rows.txt"
if guard_device_manifest "$MODS" "device_math"; then exit 1; fi
for script in make-be.sh check-be.sh; do
    grep -q 'guard_device_manifest ' "$kit/$script"
done
echo 'ok stage and clone validate the checked text manifest separately from ELF probes'
