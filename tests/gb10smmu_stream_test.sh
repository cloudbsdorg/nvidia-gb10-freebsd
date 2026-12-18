#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# gb10smmu_stream_test.sh - the stream table sizing and the stream ID of the
# GPU, over an IORT with one PCI mapping of 0-0xffff and no reserved memory
# (the shape the first GB10 boot logged).
set -eu
root=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
src=$root/driver/platform/nvidia/gb10/smmu
work=$(mktemp -d "${TMPDIR:-$root/tmp}/stream.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
# The test carries a copy of the softc fields the functions it exercises
# read.  They must keep their names and types in the real one, or the copy
# would pass while the module changed.
for f in 'uint32_t[[:space:]]*gpu_sid;' 'uint32_t[[:space:]]*gpu_rid;' \
    'u_int[[:space:]]*strtab_log2;' 'int[[:space:]]*mode[,;]'; do
	grep -Eq "^[[:space:]]*$f" "$src/gb10smmu_priv.h" || {
		echo "FAIL gb10smmu_priv.h no longer holds $f" >&2
		exit 1
	}
done
# The functions the fixture runs, from the module's own sources.  Each must
# be defined once, extracted, and found in the extraction: a reformatted
# function would extract nothing and the fixture would pass without it.
FNS='iort_adopt gb10smmu_check_facts sid_bits strtab_bytes gb10smmu_size_strtab sid_is_gpu'
for fn in $FNS; do
	n=$(grep -c "^$fn(" "$src"/*.c | awk -F: '{s += $2} END {print s}')
	[ "$n" -eq 1 ] || {
		echo "FAIL $fn is defined $n times in $src" >&2
		exit 1
	}
done
for fn in $FNS; do
	awk -v fn="$fn" 'index($0, fn "(") == 1 { print prev; body=1 }
	    body { print } body && /^}/ { exit } { prev=$0 }' "$src"/*.c
done > "$work/stream.inc"
for fn in $FNS; do
	grep -q "^$fn(" "$work/stream.inc" || {
		echo "FAIL $fn was not extracted into stream.inc" >&2
		exit 1
	}
done
/usr/bin/cc -Wall -Wextra -Wno-unused-parameter -I"${SYSDIR:-/usr/src/sys}" \
    -I"$src" -I"$work" "$root/tests/gb10smmu_stream_test.c" \
    "$src/gb10smmu_iort.c" "$src/gb10smmu_iort_ranges.c" \
    "$src/gb10smmu_iort_nodes.c" -o "$work/stream"
# The test catches the driver's own output in a file beside it.
(cd "$work" && ./stream)
