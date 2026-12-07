#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# kapi_table_lib.sh - the setup the KAPI table tests share (sourced, not run): the pristine
# and patched copies of the table header and of the KAPI source, members and probe.
# The caller defines $repo before sourcing and runs its own summary.

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL


. "$repo/scripts/lib.sh"
WORK=${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}
ver=$(sources_get "$repo/SOURCES" ogkm_tag) || { echo "FAIL: no ogkm_tag in SOURCES"; exit 1; }
OGKMSRC=$WORK/sources/open-gpu-kernel-modules-$ver
PRISTINE=$WORK/sources/NVIDIA-FreeBSD-x86_64-$ver/src

mkdir -p "$repo/tmp"
TMPD=$(mktemp -d "$repo/tmp/kapi-table-test.XXXXXXXX") || exit 1
trap 'rm -rf -- "$TMPD"' EXIT INT TERM

passed=0
failed=0
ok() { echo "PASS: $1"; passed=$((passed + 1)); }
bad() { echo "FAIL: $1"; failed=$((failed + 1)); }

OGKM_H=src/nvidia-modeset/kapi/interface/nvkms-kapi.h
OGKM_C=src/nvidia-modeset/kapi/src/nvkms-kapi.c
TREE_H=common/inc/nvkms-kapi.h
for f in "$OGKMSRC/$OGKM_H" "$OGKMSRC/$OGKM_C" "$PRISTINE/$TREE_H"; do
	[ -f "$f" ] || { echo "FAIL: missing $f (run scripts/fetch-sources.sh)"; exit 1; }
done

# apply_one <patch> <dir> <what>: apply one patch; "" when there is none.
apply_one() {
	if [ ! -f "$1" ]; then
		echo "missing $1"
		return 1
	fi
	patch -d "$2" -p0 -E -s -i "$1" || { echo "$1 does not apply to $3"; return 1; }
}

mkdir -p "$TMPD/ogkm/$(dirname "$OGKM_H")" "$TMPD/ogkm/$(dirname "$OGKM_C")" "$TMPD/tree/common/inc"
cp "$OGKMSRC/$OGKM_H" "$TMPD/ogkm/$OGKM_H"
cp "$OGKMSRC/$OGKM_C" "$TMPD/ogkm/$OGKM_C"
cp "$PRISTINE/$TREE_H" "$TMPD/tree/$TREE_H"
mkdir -p "$TMPD/pristine"
cp "$OGKMSRC/$OGKM_H" "$TMPD/pristine/ogkm.h"
cp "$PRISTINE/$TREE_H" "$TMPD/pristine/tree.h"

patched=1
apply_one "$repo/patches/ogkm/patch-src_nvidia-modeset_kapi_interface_nvkms-kapi.h" "$TMPD/ogkm" ogkm-header || patched=0
apply_one "$repo/patches/ogkm/patch-src_nvidia-modeset_kapi_src_nvkms-kapi.c" "$TMPD/ogkm" ogkm-kapi || patched=0
apply_one "$repo/patches/patch-common_inc_nvkms-kapi.h" "$TMPD/tree" tree-header || patched=0
[ "$patched" -eq 1 ] && ok "the KAPI patches apply to the pristine sources" \
    || bad "the KAPI patches do not apply (see above)"

# members <header>: the function-pointer members of the table, in order
# (declared at four spaces of indent; the parameters are indented deeper).
members() {
	awk '/^struct NvKmsKapiFunctionsTable \{/ { on = 1; next }
	     on && /^\};/ { exit }
	     on { print }' "$1" | grep -E '^    [^ ]' | grep -Eo '\(\*[A-Za-z0-9_]+\)' | tr -d '(*)'
}

# probe <header> <out-prefix>: compile and run a program that prints the
# size of the table and the offset of every member.
probe() {
	_h=$1
	_p=$2
	mkdir -p "$_p.inc"
	cp "$_h" "$_p.inc/nvkms-kapi.h"
	{
		echo '#include <stddef.h>'
		echo '#include <stdio.h>'
		echo '#include "nvkms-kapi.h"'
		echo 'int main(void) {'
		echo '	printf("sizeof %zu\n", sizeof(struct NvKmsKapiFunctionsTable));'
		members "$_h" | while read -r _m; do
			echo "	printf(\"$_m %zu\\n\", offsetof(struct NvKmsKapiFunctionsTable, $_m));"
		done
		echo '	return 0; }'
	} > "$_p.c"
	cc -std=gnu11 -w -I"$_p.inc" -I"$PRISTINE/common/inc" -o "$_p.bin" "$_p.c" 2> "$_p.err" || return 1
	"$_p.bin" > "$_p.out"
}

