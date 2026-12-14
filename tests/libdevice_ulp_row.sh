#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libdevice_ulp_row.sh - the libdevice-ulp row of the test boot (Track #2433,
# S4b).  Builds tests/cuda-native/libdevice_ulp_device.cu with the SDK's nvcc,
# runs it on the GPU and prints the row for the kit's recorder, then the rows
# the program printed:
#
#   libdevice-ulp ok <rows> rows, max <ulp> ulp
#   libdevice-ulp failed <reason>
#
# "max" is the largest max_ulp over the rows that state one.  A function above
# its bound, a build that fails, or a run that cannot use a device is a failed
# row with its reason, never a skipped success; the per-function rows (and the
# tail of a failed build's log) follow it.  The exit status is 0 in every case
# of a run, so one failed row cannot stop the kit's other rows, and 2 for a
# usage error.
#
#   sh tests/libdevice_ulp_row.sh [--sdk DIR] [--work DIR] [--arch smNN] [--help]
#
# --arch is the architecture the program is built for (default sm_120, or
# CUDA_NATIVE_ARCH); a GPU of another architecture fails the run with CUDA error
# 209 and the row says so.  A run is only "ok" when the program exits 0, prints
# at least one row, no row is FAIL and its own "N rows, M failed" line agrees
# with the rows counted here.
#
# --work DIR must exist (the build and the logs go there and stay); without it
# a scratch directory is made and removed.
# Env: CUDA_NATIVE_SDK (the SDK tree, default /usr/local/cuda-native),
# CUDA_NATIVE_ARCH, TMPDIR.

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
SDK=${CUDA_NATIVE_SDK:-/usr/local/cuda-native}
ARCH=${CUDA_NATIVE_ARCH:-sm_120}
WORK=
# The exit status of libdevice_ulp_device for a CUDA runtime error (see its --help).
RUNTIME_ERROR=101
LOG_TAIL_LINES=8

usage() {
	echo "usage: sh $0 [--sdk DIR] [--work DIR] [--arch smNN] [--help]"
	echo "  builds and runs the device half of the libdevice ULP suite and prints the libdevice-ulp row"
	echo "  --work DIR must exist; the build and its logs stay there"
	echo "  --arch smNN is the GPU architecture to build for (default sm_120, env CUDA_NATIVE_ARCH)"
}

usage_error() {
	echo "libdevice_ulp_row: $*" >&2
	usage >&2
	exit 2
}

while [ $# -gt 0 ]; do
	case $1 in
	--help | -h) usage; exit 0 ;;
	--sdk | --work | --arch)
		[ $# -ge 2 ] || usage_error "$1 needs a value"
		case $2 in
		-*) usage_error "$1 needs a value, not $2" ;;
		esac
		case $1 in
		--sdk) SDK=$2 ;;
		--work) WORK=$2 ;;
		*) ARCH=$2 ;;
		esac
		shift 2
		;;
	*) usage_error "unknown argument: $1" ;;
	esac
done

SCRATCH=
if [ -z "$WORK" ]; then
	SCRATCH=$(mktemp -d "${TMPDIR:-/tmp}/libdevice-ulp.XXXXXXXX") || usage_error "no scratch directory in ${TMPDIR:-/tmp}"
	WORK=$SCRATCH
	trap 'rm -rf "$SCRATCH"' EXIT
elif [ ! -d "$WORK" ]; then
	usage_error "work directory does not exist: $WORK; create it or omit --work"
fi

# fail REASON [LOG [all]]: prints the failed row, then the tail of LOG (all of
# it for "all": the rows of a failed run), and ends the run (exit 0).
fail() {
	echo "libdevice-ulp failed $1"
	if [ -n "${2:-}" ] && [ -s "$2" ]; then
		if [ "${3:-}" = all ]; then cat "$2"; else tail -n "$LOG_TAIL_LINES" "$2"; fi
	fi
	exit 0
}

[ -x "$SDK/bin/nvcc" ] || fail "no nvcc at $SDK/bin/nvcc (set --sdk or CUDA_NATIVE_SDK)"
case $ARCH in
sm_) usage_error "--arch must look like sm_120, not $ARCH" ;;
sm_*[!0-9]*) usage_error "--arch must look like sm_120, not $ARCH" ;;
sm_*) ;;
*) usage_error "--arch must look like sm_120, not $ARCH" ;;
esac
"$SDK/bin/nvcc" -O2 -std=c++17 -arch="$ARCH" -I"$HERE/cuda-native" -o "$WORK/libdevice_ulp_device" \
    "$HERE/cuda-native/libdevice_ulp_device.cu" >"$WORK/build.log" 2>&1 ||
    fail "the build failed (log: $WORK/build.log, command: $SDK/bin/nvcc -O2 -std=c++17 -arch=$ARCH -I$HERE/cuda-native libdevice_ulp_device.cu)" "$WORK/build.log"
"$WORK/libdevice_ulp_device" >"$WORK/rows.log" 2>&1
rc=$?
if grep -q 'CUDA error 209' "$WORK/rows.log"; then
	fail "no kernel image for this GPU: the program was built for $ARCH; pass --arch smNN for the GPU (error 209)" "$WORK/rows.log" all
elif [ $rc -eq $RUNTIME_ERROR ]; then
	fail "the device run hit a CUDA runtime error (is a GPU visible, and is there memory?): $(grep -m1 'CUDA error' "$WORK/rows.log")" "$WORK/rows.log" all
elif [ $rc -ne 0 ]; then
	fail "$rc function rows above their bound (or the run failed; status $rc)" "$WORK/rows.log" all
fi
rows=$(grep -c -E '^(ok|FAIL) ' "$WORK/rows.log")
failed_rows=$(grep -c -E '^FAIL ' "$WORK/rows.log")
summary=$(grep -E '^[0-9]+ rows, [0-9]+ failed$' "$WORK/rows.log" | tail -n 1)
[ "$rows" -gt 0 ] || fail "the device program ran and printed no rows" "$WORK/rows.log" all
[ "$failed_rows" -eq 0 ] || fail "$failed_rows function rows above their bound although the program exited 0" "$WORK/rows.log" all
[ "$summary" = "$rows rows, 0 failed" ] || fail "the program's own count (\"$summary\") does not match the $rows rows it printed" "$WORK/rows.log" all
max=$(sed -n 's/.* max_ulp=\([0-9.]*\) .*/\1/p' "$WORK/rows.log" | sort -g | tail -n 1)
echo "libdevice-ulp ok $rows rows, max ${max:-0} ulp"
cat "$WORK/rows.log"
exit 0
