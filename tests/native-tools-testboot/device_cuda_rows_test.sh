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
. "$kit/guard.sh"
sed -n '/^device_build_ok()/,/^}/p; /^device_cuda_rows()/,/^}/p' "$rc" > "$work/functions"
grep -q '^device_build_ok()' "$work/functions" || { echo 'FAIL missing device_build_ok'; exit 1; }
# the record of the build (device-build.tsv) of the programs in $MODS: the full commit and the hash of each device program
write_build_record() { # write_build_record COMMIT
    { printf 'commit\t%s\n' "$1"
      for _p in "$MODS"/device_*; do
          printf '%s\t%s\n' "$(sha256 -q "$_p")" "${_p##*/}"
      done
      if [ -f "$MODS/device-cuda-rows.txt" ]; then printf '%s\t%s\n' "$(sha256 -q "$MODS/device-cuda-rows.txt")" device-cuda-rows.txt; fi; } > "$MODS/device-build.tsv"
}
FULL_COMMIT=0123456789abcdef0123456789abcdef01234567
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
# no record of the build: the row fails at once and no program runs (a run of programs the repository cannot show is no evidence)
rm -f "$MODS/device-build.tsv" "$OUT/status"
device_cuda_rows && { echo 'FAIL a run without a build record is accepted'; exit 1; }
grep -qx 'device-cuda-rows fail' "$OUT/status"
test ! -e "$OUT/device_pass.out" && test ! -e "$OUT/device-build.tsv"
echo 'ok a run without the record of the build is refused and runs nothing'
# a record of a short commit, a hash that is not the program's, and a program the record does not name correctly
write_build_record abc123
rm -f "$OUT/status"
device_cuda_rows && { echo 'FAIL a record with a short commit is accepted'; exit 1; }
write_build_record "$FULL_COMMIT"
printf '%064d\tdevice_pass\n' 0 >> "$MODS/device-build.tsv"
rm -f "$OUT/status"
device_cuda_rows && { echo 'FAIL a record that names a program twice is accepted'; exit 1; }
write_build_record "$FULL_COMMIT"
awk -F'\t' 'BEGIN { OFS = FS } $2 == "device_pass" { $1 = sprintf("%064d", 0) } { print }' "$MODS/device-build.tsv" > "$work/rec" && cp "$work/rec" "$MODS/device-build.tsv"
rm -f "$OUT/status"
device_cuda_rows && { echo 'FAIL a record whose hash is not the program is accepted'; exit 1; }
test ! -e "$OUT/device_pass.out"
echo 'ok a record with a short commit, a doubled name or a hash that is not the program is refused and runs nothing'
# a record cut off in its last line (no newline at the end): the last program's hash is the wrong one and is still compared, and the record is refused
cut_record() { # cut_record: the last line has the wrong hash and no newline
    write_build_record "$FULL_COMMIT"
    { sed '$d' "$MODS/device-build.tsv"; printf '%064d\t%s' 0 "$(tail -n 1 "$MODS/device-build.tsv" | cut -f2)"; } > "$work/rec" && cp "$work/rec" "$MODS/device-build.tsv"
}
cut_record
rm -f "$OUT/status"
device_cuda_rows && { echo 'FAIL a record whose last line has no newline and a wrong hash is accepted'; exit 1; }
test ! -e "$OUT/device_pass.out" && test ! -e "$OUT/device_last.out" || { echo 'FAIL a program ran on a record whose last line has a wrong hash'; exit 1; }
write_build_record "$FULL_COMMIT"
printf '%s' "$(cat "$MODS/device-build.tsv")" > "$work/rec" && cp "$work/rec" "$MODS/device-build.tsv"
rm -f "$OUT/status"
device_cuda_rows && { echo 'FAIL a record that is cut off (no newline at the end) is accepted, whatever its hashes'; exit 1; }
test ! -e "$OUT/device_pass.out" && test ! -e "$OUT/device_last.out" || { echo 'FAIL a program ran on a record that is cut off'; exit 1; }
echo 'ok a record cut off in its last line is refused, with the right hashes and with a wrong one'
# the staged files and the record are one set: a program or a library that is staged and not recorded, and a program that is recorded and not
# staged, are refused by the row (and nothing runs) and by the stage and clone check
for case in extra-program extra-library ghost-program; do
    write_build_record "$FULL_COMMIT"
    rm -f "$MODS/device_extra" "$MODS/libnvrm.so.1" "$OUT/status"
    case $case in
    extra-program) printf '#!/bin/sh\nexit 0\n' > "$MODS/device_extra"; chmod +x "$MODS/device_extra" ;;
    extra-library) echo lib > "$MODS/libnvrm.so.1" ;;
    ghost-program) printf '%064d\tdevice_ghost\n' 7 >> "$MODS/device-build.tsv" ;;
    esac
    device_cuda_rows && { echo "FAIL a stage with $case against the record is accepted"; exit 1; }
    test ! -e "$OUT/device_pass.out" && test ! -e "$OUT/device_last.out" || { echo "FAIL a program ran with $case against the record"; exit 1; }
    if guard_device_build "$MODS" > /dev/null; then echo "FAIL guard_device_build accepts $case"; exit 1; fi
    rm -f "$MODS/device_extra" "$MODS/libnvrm.so.1"
done
echo 'ok a staged file the record does not name, and a recorded program that is not staged, are refused by the row, the stage and the clone'
write_build_record "$FULL_COMMIT"
write_build_record "$FULL_COMMIT"
write_build_record "$FULL_COMMIT"
rm -f "$OUT/status"
device_cuda_rows || :
grep -qx 'device-cuda-rows fail' "$OUT/status"
test "$(sed -n 1p "$OUT/device-build.tsv")" = "commit	$FULL_COMMIT"
grep -q "^$(sha256 -q "$MODS/device_pass")	device_pass$" "$OUT/device-build.tsv"
cmp "$MODS/device-cuda-rows.txt" "$OUT/device-cuda-rows.txt"
echo 'ok the results carry the full commit, the hash of each program and the manifest that ran'
cut -f1,2 "$OUT/device-cuda-rows.tsv" > "$work/actual"
printf 'driver_api-0001\tpass\nruntime_api-0002\tfail\ncublas-0003\tfail\nptx-0004\tpass\n' | diff -u - "$work/actual"
test ! -e "$OUT/forbidden"
grep -q 'verified device_last' "$OUT/device_last.out"
echo 'ok timeout and hash failure preserve subsequent coverage evidence'
cut_record
if guard_device_build "$MODS" > /dev/null; then echo 'FAIL guard_device_build accepts a last line with no newline and a wrong hash'; exit 1; fi
write_build_record "$FULL_COMMIT"
printf '%s' "$(cat "$MODS/device-build.tsv")" > "$work/rec" && cp "$work/rec" "$MODS/device-build.tsv"
if guard_device_build "$MODS" > /dev/null; then echo 'FAIL guard_device_build accepts a record that is cut off'; exit 1; fi
write_build_record "$FULL_COMMIT"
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
write_build_record "$FULL_COMMIT"
device_cuda_rows
printf 'add\nsub\nhints\n' | diff -u - "$OUT/calls"
test "$(wc -l < "$OUT/device-cuda-rows.tsv")" -eq 4
for script in make-be.sh check-be.sh; do
    grep '^OPTIONAL=' "$kit/$script" | grep -q 'device_math'
done
echo 'ok distinct arguments run independently and shared cases run once'
. "$kit/guard.sh"
# the stage and the clone check the record of the build too
write_build_record "$FULL_COMMIT"
guard_device_build "$MODS" > /dev/null
write_build_record abc123
if guard_device_build "$MODS" > /dev/null; then echo 'FAIL guard_device_build accepts a short commit'; exit 1; fi
rm -f "$MODS/device-build.tsv"
if guard_device_build "$MODS" > /dev/null; then echo 'FAIL guard_device_build accepts a missing record'; exit 1; fi
write_build_record "$FULL_COMMIT"
awk -F'\t' 'BEGIN { OFS = FS } $2 == "device_math" { $1 = sprintf("%064d", 0) } { print }' "$MODS/device-build.tsv" > "$work/rec" && cp "$work/rec" "$MODS/device-build.tsv"
if guard_device_build "$MODS" > /dev/null; then echo 'FAIL guard_device_build accepts a hash that is not the program'; exit 1; fi
for script in make-be.sh check-be.sh; do
    grep '^OPTIONAL=' "$kit/$script" | grep -q 'device-build.tsv'
    grep -q 'guard_device_build ' "$kit/$script"
done
echo 'ok stage and clone check the record of the build against the staged programs'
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
# a staged compiler: the record of its build (compiler-build.tsv) and the pin
pinned=1111111111111111111111111111111111111111
printf 'openmesa\t%s\n' "$pinned" > "$work/compiler-pin.tsv"
printf '\177ELF compiler\n' > "$MODS/nvptx-compile"
chmod +x "$MODS/nvptx-compile"
write_compiler_record() { # write_compiler_record COMMIT
    sh "$kit/device/compiler-record.sh" "$MODS/nvptx-compile" "$1"
    write_build_record "$FULL_COMMIT"
    { sed -n 1p "$MODS/device-build.tsv"; printf 'openmesa\t%s\n' "$1"; sed -n '2,$p' "$MODS/device-build.tsv"
      printf '%s\tnvptx-compile\n' "$(sha256 -q "$MODS/nvptx-compile")"; } > "$work/rec"
    cp "$work/rec" "$MODS/device-build.tsv"
}
write_compiler_record "$pinned"
guard_device_build "$MODS" "$work/compiler-pin.tsv" > /dev/null
rm -f "$MODS/compiler-build.tsv"
if guard_device_build "$MODS" "$work/compiler-pin.tsv" > /dev/null; then echo 'FAIL guard_device_build accepts a compiler with no record of its build'; exit 1; fi
write_compiler_record 2222222222222222222222222222222222222222
if guard_device_build "$MODS" "$work/compiler-pin.tsv" > /dev/null; then echo 'FAIL guard_device_build accepts a compiler of another commit than the pin'; exit 1; fi
write_compiler_record "$pinned"
if guard_device_build "$MODS" "$work/no-pin.tsv" > /dev/null; then echo 'FAIL guard_device_build accepts a compiler when there is no pin'; exit 1; fi
sed '2d' "$MODS/device-build.tsv" > "$work/rec" && cp "$work/rec" "$MODS/device-build.tsv"
if guard_device_build "$MODS" "$work/compiler-pin.tsv" > /dev/null; then echo 'FAIL guard_device_build accepts a build record that does not name the compiler commit'; exit 1; fi
# the row: it runs only with a record that names the compiler and ties it to the binary
printf 'ptx-0043 device_math add\n' > "$MODS/device-cuda-rows.txt"
write_compiler_record "$pinned"
rm -f "$OUT/status"
hash_ok() { return 0; }
device_cuda_rows
test -f "$OUT/compiler-build.tsv"
printf '\177ELF changed\n' > "$MODS/nvptx-compile"
rm -f "$OUT/status"
if device_build_ok; then echo 'FAIL device_build_ok accepts a compiler that is not the recorded binary'; exit 1; fi
write_compiler_record "$pinned"
rm -f "$MODS/compiler-build.tsv"
if device_build_ok; then echo 'FAIL device_build_ok accepts a compiler with no record of its build'; exit 1; fi
for script in make-be.sh check-be.sh; do
    grep '^OPTIONAL=' "$kit/$script" | grep -q 'compiler-build.tsv'
    grep -q 'compiler-pin.tsv' "$kit/$script"
done
echo 'ok a staged compiler needs the record of its build and the commit of the pin: stage, clone and row refuse the others'
# an exercise that says it is of another generation (it ends with 77, device_target.h) is skipped by name: the table says skipped, nothing fails
cat > "$MODS/device_gen" <<'PROBE'
#!/bin/sh
echo "SKIPPED hints: it needs sm_90 (griddepcontrol); the target of this card is sm_86"
exit 77
PROBE
chmod +x "$MODS/device_gen"
echo "ptx-0009 device_gen" > "$MODS/device-cuda-rows.txt"
rm -f "$MODS/nvptx-compile" "$MODS/compiler-build.tsv"
write_build_record "$FULL_COMMIT"
rm -f "$OUT/status" "$OUT/device-cuda-rows.tsv"
device_cuda_rows
grep -q "^ptx-0009	skipped	device_gen.out$" "$OUT/device-cuda-rows.tsv"
grep -qx 'device-cuda-rows pass' "$OUT/status"
echo 'ok a program that ends with 77 is a skipped row, not a failed one'
