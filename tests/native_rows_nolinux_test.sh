#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# native_rows_nolinux_test.sh - a native row of the native-tools test-boot kit fails when a Linux-layer kernel module is
# loaded when the row is written (Track #2371), proved on a fake kldstat, with no module loaded and no boot:
#   (a) guard_linux_loaded names the Linux-layer files and the Linux-layer module records of loaded files, and leaves the
#       records of the kernel file alone (the stock kernel holds usb_linux and lkpi_* records);
#   (b) row(): a pass row stays a pass on a clean listing; with linuxkpi.ko loaded it becomes a fail that names the
#       module and keeps what the row said; a row that did not pass is written as it is; a listing that cannot be read
#       makes a pass row an error, never a pass (kldstat that fails, that prints nothing, an awk that fails); a guard that
#       was read and lacks its function is an error too;
#   (c) a row written before guard.sh is read is written as it is.
#
# Run: TMPDIR=<scratch dir> sh tests/native_rows_nolinux_test.sh
# TMPDIR must name an existing scratch directory; the system /tmp is never used.

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
case $TMPDIR in
/*) ;;
*) echo "native_rows_nolinux_test: TMPDIR must be absolute" >&2; exit 99 ;;
esac
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
KIT=$repo/tests/native-tools-testboot
PYTHON=${PYTHON:-/usr/local/bin/python3}
[ -x "$PYTHON" ] || { echo "native_rows_nolinux_test: $PYTHON is not executable (set PYTHON)" >&2; exit 99; }
T=$(mktemp -d "$TMPDIR/native-rows-nolinux.XXXXXX") || exit 99
trap 'rm -rf "$T"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
no() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
expect() {	# expect <want> <got> <what>
	if [ "$1" = "$2" ]; then ok "$3"; else no "$3 (got $2, want $1)"; fi
}

# the listings: kldstat -v as the kernel prints it
cat > "$T/clean" <<'EOF'
Id Refs Address                Size Name
 1  164 0xffff000000200000  1d1f000 kernel
        Contains modules:
                Id Name
                 1 kernel
                 2 uhub/usb_linux
                 3 lkpi_iic/iicbus
 2    1 0xffff000001f00000   1a000 nvidia.ko
        Contains modules:
                Id Name
                 9 nvidia
EOF
{ cat "$T/clean"; cat <<'EOF'
 3    1 0xffff000002000000   9a000 linuxkpi.ko
        Contains modules:
                Id Name
                10 linuxkpi
EOF
} > "$T/linuxkpi"
{ cat "$T/clean"; cat <<'EOF'
 3    1 0xffff000002000000   9a000 innocent.ko
        Contains modules:
                Id Name
                10 lkpi_hidden_in_innocent
EOF
} > "$T/record"

. "$KIT/guard.sh"
expect "" "$(guard_linux_loaded "$T/clean")" "guard_linux_loaded: a clean listing names nothing (the kernel's own Linux-layer records are left alone)"
expect "linuxkpi.ko
linuxkpi.ko:linuxkpi" "$(guard_linux_loaded "$T/linuxkpi")" "guard_linux_loaded: linuxkpi.ko and its module record are named"
expect "innocent.ko:lkpi_hidden_in_innocent" "$(guard_linux_loaded "$T/record")" "guard_linux_loaded: a Linux-layer record inside a file with an innocent name is named with its file"

# the kldstat the rc one-shot reads: a fake first in the PATH of the row
mkdir -p "$T/clean-bin" "$T/linux-bin" "$T/broken-bin"
printf '#!/bin/sh\ncat %s\n' "$T/clean" > "$T/clean-bin/kldstat"
printf '#!/bin/sh\ncat %s\n' "$T/linuxkpi" > "$T/linux-bin/kldstat"
printf '#!/bin/sh\nexit 1\n' > "$T/broken-bin/kldstat"
chmod 755 "$T/clean-bin/kldstat" "$T/linux-bin/kldstat" "$T/broken-bin/kldstat"

RC=$KIT/nvidia_native_tools_testboot
sed -n '/^native_row_linux_loaded()/,/^}/p; /^row()/,/^}/p' "$RC" > "$T/row.sh"
grep -q '^native_row_linux_loaded()' "$T/row.sh" && ok "the rc one-shot has native_row_linux_loaded" || no "the rc one-shot has no native_row_linux_loaded"
OUT=$T/out; mkdir -p "$OUT"; export OUT

# rowline <bin dir> <status> <detail> [nolib]: the one line row() writes
rowline() {
	: > "$OUT/results.jsonl"
	( PATH="$1:$PATH"; . "$T/row.sh"
	  case ${4:-} in
	  nolib) unset -f guard_linux_loaded ;;
	  lost) unset -f guard_linux_loaded; ROW_GUARD_READ=1 ;;
	  *) . "$KIT/guard.sh"; ROW_GUARD_READ=1 ;;
	  esac
	  row probe "$2" "$3" > /dev/null )
	cat "$OUT/results.jsonl"
}
field() { printf '%s\n' "$1" | $PYTHON -I -c 'import json,sys; print(json.loads(sys.stdin.read())[sys.argv[1]])' "$2"; }

_l=$(rowline "$T/clean-bin" pass "it worked")
expect pass "$(field "$_l" status)" "a pass row on a clean listing stays a pass"
expect "it worked" "$(field "$_l" detail)" "and keeps its detail"
_l=$(rowline "$T/linux-bin" pass "it worked")
expect fail "$(field "$_l" status)" "a pass row with linuxkpi.ko loaded is a fail"
field "$_l" detail | grep -q 'a Linux-layer module is loaded when the native row is written (linuxkpi.ko linuxkpi.ko:linuxkpi)' && ok "the detail names the modules" || no "the detail is: $(field "$_l" detail)"
field "$_l" detail | grep -q 'it worked' && ok "the detail keeps what the row said" || no "the detail lost what the row said"
expect native "$(field "$_l" layer)" "the row keeps its native label (the failure is the finding)"
_l=$(rowline "$T/linux-bin" fail "it broke")
expect fail "$(field "$_l" status)" "a fail row stays a fail"
expect "it broke" "$(field "$_l" detail)" "and is written as it is"
_l=$(rowline "$T/linux-bin" info "a record")
expect info "$(field "$_l" status)" "an info row is written as it is (it is no result)"
_l=$(rowline "$T/broken-bin" pass "it worked")
expect error "$(field "$_l" status)" "a pass row with no readable module list is an error, never a pass"
field "$_l" detail | grep -q 'could not be checked' && ok "and the detail says the pass could not be checked" || no "the detail is: $(field "$_l" detail)"

# a listing that is empty, and an awk that fails, are errors too
mkdir -p "$T/empty-bin" "$T/awk-bin"
printf '#!/bin/sh\nexit 0\n' > "$T/empty-bin/kldstat"
printf '#!/bin/sh\ncat %s\n' "$T/clean" > "$T/awk-bin/kldstat"
printf '#!/bin/sh\nexit 2\n' > "$T/awk-bin/awk"
chmod 755 "$T/empty-bin/kldstat" "$T/awk-bin/kldstat" "$T/awk-bin/awk"
_l=$(rowline "$T/empty-bin" pass "it worked")
expect error "$(field "$_l" status)" "a kldstat that exits 0 and prints nothing makes a pass row an error"
_l=$(rowline "$T/awk-bin" pass "it worked")
expect error "$(field "$_l" status)" "an awk that fails makes a pass row an error, not a clean pass"
# a guard library that was read and lost its function
_l=$(rowline "$T/clean-bin" pass "it worked" lost)
expect error "$(field "$_l" status)" "a guard that was read and lacks guard_linux_loaded makes a pass row an error"
# a failing row keeps the listing that proved it
: > "$OUT/results.jsonl"
( PATH="$T/linux-bin:$PATH"; . "$T/row.sh"; . "$KIT/guard.sh"; ROW_GUARD_READ=1; row probe-x pass "it worked" > /dev/null )
[ -s "$OUT/row-guard-probe-x.kldstat" ] && grep -q linuxkpi "$OUT/row-guard-probe-x.kldstat" && ok "a failed row keeps its listing as row-guard-<row>.kldstat" || no "no listing was kept for the failed row"

# the real captures of the repository: the stock listing names nothing, the 2026-11-23 listing names the drm-kmod stack
expect "" "$(guard_linux_loaded "$repo/tests/data/native-tools-env-before-20261122T072752Z.kldstat")" "guard_linux_loaded: the real stock listing of 2026-11-22 names nothing"
_real=$(guard_linux_loaded "$repo/tests/data/native-tools-boot-20261123T013024Z/env-before.kldstat" | tr '\n' ' ')
for _n in amdgpu.ko drm.ko linuxkpi_video.ko dmabuf.ko lindebugfs.ko ttm.ko; do
	case " $_real" in *" $_n "*) ok "guard_linux_loaded: the real listing of 2026-11-23 names $_n" ;; *) no "guard_linux_loaded: the real listing of 2026-11-23 lacks $_n" ;; esac
done
# a listing with no kernel line is of a layout the parser does not know: an error
mkdir -p "$T/nokernel-bin"
printf '#!/bin/sh\necho "a b c d e"\n' > "$T/nokernel-bin/kldstat"
chmod 755 "$T/nokernel-bin/kldstat"
_l=$(rowline "$T/nokernel-bin" pass "it worked")
expect error "$(field "$_l" status)" "a listing with no kernel line makes a pass row an error"
# the wiring: the one-shot sets ROW_GUARD_READ right after it reads guard.sh
grep -q '\. "\$KIT/guard.sh"; ROW_GUARD_READ=1' "$RC" && ok "run_body sets ROW_GUARD_READ on the line that reads guard.sh" || no "run_body does not set ROW_GUARD_READ after reading guard.sh"

# (c) before guard.sh is read there is no guard: the row is written as it is
_l=$(rowline "$T/linux-bin" pass "it worked" nolib)
expect pass "$(field "$_l" status)" "a row written before guard.sh is read is written as it is"

printf '\n%s passed, %s failed\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ]
