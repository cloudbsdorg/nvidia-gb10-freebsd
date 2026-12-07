#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# kapi_table_test.sh - the NVKMS KAPI function table has one layout on both
# sides of the module boundary (Track #2228, docs/PRIME-IMPORT.md).
#
# nvidia-modeset.ko fills struct NvKmsKapiFunctionsTable and nvidia-drm.ko
# calls through it.  Each module is built from its own copy of the header
# that declares the table: the open source's
# src/nvidia-modeset/kapi/interface/nvkms-kapi.h (build/ogkm, patched by
# patches/ogkm) and the FreeBSD package's src/common/inc/nvkms-kapi.h
# (build/tree, patched by patches/).  The driver's version-string check does
# not notice a layout change, so a mismatch between the copies is a call
# through the wrong pointer.  This test applies the repository's patches to
# the pristine sources and checks:
#
#   (a) the two patched copies are byte-identical;
#   (b) a probe compiled against each copy prints the same sizeof of the
#       table and the same offsetof of every member;
#   (c) getSystemMemoryHandleFromPageArray retains its offset, setConsoleOwner and the new
#       members cbsdSeatAllowed and cbsdSeatWatch (Track #2375) follow it, the last one last; the table is
#       filled with both (nvKmsKapiGetFunctionsTableInternal).  Mixing an old
#       module with a new one is still unsafe: a new nvidia-modeset.ko fills
#       pointers beyond the table of an old nvidia-drm.ko, an old
#       nvidia-modeset.ko leaves the members NULL (nvidia-drm checks that).
#       Both modules ship together;
#   (d) controls: the pristine copies lack the members; a planted layout
#       mismatch (a member inserted before the others in one copy) makes
#       (a) and (b) fail;
#   (e) the pairing handshake, in both directions (docs/PRIME-IMPORT.md, the
#       review of a00964c): the two modules refuse each other unless they are
#       the same build.  Layer 1 is the kld version, MODULE_VERSION(
#       nvidia_modeset, N) against MODULE_DEPEND(nvidia_drm, nvidia_modeset,
#       N, N, N), which kldload checks before any code runs.  Layer 2 is the
#       table's version string, which carries NVKMS_KAPI_CBSD_LAYOUT on both
#       sides and which nvidia-modeset compares before it writes any member.
#       The real source expressions are extracted and evaluated: new/new
#       pairs, an old nvidia-modeset with a new nvidia-drm and a new
#       nvidia-modeset with an old nvidia-drm are refused at both layers;
#       planted mismatches in each module make the new/new check fail.
#
# Run: sh tests/kapi_table_test.sh      Exit 0 when every check passes.

set -u
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
. "$repo/tests/kapi_table_lib.sh"

if [ "$patched" -eq 1 ]; then
	if cmp -s "$TMPD/ogkm/$OGKM_H" "$TMPD/tree/$TREE_H"; then
		ok "the two copies of the table header are byte-identical"
	else
		bad "the two copies of the table header differ"
	fi
	if probe "$TMPD/ogkm/$OGKM_H" "$TMPD/pa" && probe "$TMPD/tree/$TREE_H" "$TMPD/pb"; then
		if cmp -s "$TMPD/pa.out" "$TMPD/pb.out"; then
			ok "both copies give the same sizeof and offsetof of every member ($(wc -l < "$TMPD/pa.out" | tr -d ' ') lines)"
		else
			bad "the copies disagree on the table layout"
		fi
		tail5=$(members "$TMPD/ogkm/$OGKM_H" | tail -5 | tr '\n' ' ')
		if [ "$tail5" = "getSystemMemoryHandleFromPageArray setConsoleOwner cbsdSeatAllowed cbsdSeatWatch cbsdSeatEpoch " ]; then
			ok "cbsdSeatEpoch is last, then cbsdSeatWatch, cbsdSeatAllowed, setConsoleOwner and getSystemMemoryHandleFromPageArray before it"
		else
			bad "the last five members are '$tail5', not getSystemMemoryHandleFromPageArray setConsoleOwner cbsdSeatAllowed cbsdSeatWatch cbsdSeatEpoch"
		fi
		want=$(members "$TMPD/ogkm/$OGKM_H" | grep -c '^getSystemMemoryHandleFromPageArray$')
		[ "$want" -eq 1 ] && ok "getSystemMemoryHandleFromPageArray is declared exactly once" || bad "getSystemMemoryHandleFromPageArray is declared $want times"
		want=$(members "$TMPD/ogkm/$OGKM_H" | grep -c '^setConsoleOwner$')
		[ "$want" -eq 1 ] && ok "setConsoleOwner is declared exactly once" || bad "setConsoleOwner is declared $want times"
		want=$(members "$TMPD/ogkm/$OGKM_H" | grep -c '^cbsdSeatAllowed$')
		[ "$want" -eq 1 ] && ok "cbsdSeatAllowed is declared exactly once" || bad "cbsdSeatAllowed is declared $want times"
		want=$(members "$TMPD/ogkm/$OGKM_H" | grep -c '^cbsdSeatWatch$')
		[ "$want" -eq 1 ] && ok "cbsdSeatWatch is declared exactly once" || bad "cbsdSeatWatch is declared $want times"
		want=$(members "$TMPD/ogkm/$OGKM_H" | grep -c '^cbsdSeatEpoch$')
		[ "$want" -eq 1 ] && ok "cbsdSeatEpoch is declared exactly once" || bad "cbsdSeatEpoch is declared $want times"
	else
		bad "the layout probe does not compile: $(head -3 "$TMPD/pa.err" "$TMPD/pb.err" 2>/dev/null | tr '\n' ' ')"
	fi
	if tr '\n' ' ' < "$TMPD/ogkm/$OGKM_C" | grep -Eq 'funcsTable->getSystemMemoryHandleFromPageArray[[:space:]]*=[[:space:]]*GetSystemMemoryHandleFromPageArray;'; then
		ok "nvKmsKapiGetFunctionsTableInternal() fills getSystemMemoryHandleFromPageArray"
	else
		bad "nvKmsKapiGetFunctionsTableInternal() does not fill getSystemMemoryHandleFromPageArray"
	fi
	if tr '\n' ' ' < "$TMPD/ogkm/$OGKM_C" | grep -Eq 'funcsTable->setConsoleOwner[[:space:]]*=[[:space:]]*SetConsoleOwner;'; then
		ok "nvKmsKapiGetFunctionsTableInternal() fills setConsoleOwner"
	else
		bad "nvKmsKapiGetFunctionsTableInternal() does not fill setConsoleOwner"
	fi
	if tr '\n' ' ' < "$TMPD/ogkm/$OGKM_C" | grep -Eq 'funcsTable->cbsdSeatAllowed[[:space:]]*=[[:space:]]*CbsdSeatAllowed;'; then
		ok "nvKmsKapiGetFunctionsTableInternal() fills cbsdSeatAllowed"
	else
		bad "nvKmsKapiGetFunctionsTableInternal() does not fill cbsdSeatAllowed"
	fi
	if tr '\n' ' ' < "$TMPD/ogkm/$OGKM_C" | grep -Eq 'funcsTable->cbsdSeatEpoch[[:space:]]*=[[:space:]]*CbsdSeatEpoch;'; then
		ok "nvKmsKapiGetFunctionsTableInternal() fills cbsdSeatEpoch"
	else
		bad "nvKmsKapiGetFunctionsTableInternal() does not fill cbsdSeatEpoch"
	fi
	if tr '\n' ' ' < "$TMPD/ogkm/$OGKM_C" | grep -Eq 'funcsTable->cbsdSeatWatch[[:space:]]*=[[:space:]]*CbsdSeatWatch;'; then
		ok "nvKmsKapiGetFunctionsTableInternal() fills cbsdSeatWatch"
	else
		bad "nvKmsKapiGetFunctionsTableInternal() does not fill cbsdSeatWatch"
	fi
	# (c2) CbsdSeatAllowed(): the function is cut out of the patched core and
	# compiled against a stub of the OS hook, which records what it is asked.
	# Each operation of the KAPI maps to its own operation of the OS layer,
	# and a value outside the enum is refused without asking.
	OSH_REL=src/nvidia-modeset/os-interface/include/nvidia-modeset-os-interface.h
	mkdir -p "$TMPD/seatmap"
	cp "$OGKMSRC/$OSH_REL" "$TMPD/seatmap/osif.h"
	mkdir -p "$TMPD/seatmap/osp/$(dirname "$OSH_REL")"
	cp "$OGKMSRC/$OSH_REL" "$TMPD/seatmap/osp/$OSH_REL"
	if apply_one "$repo/patches/ogkm/patch-zz-2375-seat-owner_src_nvidia-modeset_os-interface_include_nvidia-modeset-os-interface.h" "$TMPD/seatmap/osp" ogkm-os-interface; then
		awk '/^enum NvKmsCbsdSeatOp \{/,/^\};/' "$TMPD/seatmap/osp/$OSH_REL" > "$TMPD/seatmap/ops.inc"
	fi
	# seatmap_run <kapi.c>: 0 when the mapping is right
	seatmap_run() {
		awk '/^static NvBool CbsdSeatAllowed\(/,/^}/' "$1" > "$TMPD/seatmap/fn.inc"
		[ -s "$TMPD/seatmap/fn.inc" ] && [ -s "$TMPD/seatmap/ops.inc" ] || return 2
		cat > "$TMPD/seatmap/probe.c" <<'PROBE'
#include <stdio.h>
#include "nvkms-kapi.h"
#include "ops.inc"
static int asked;
static unsigned int asked_op;
NvBool nvkms_cbsd_seat_allowed(NvU32 op) { asked++; asked_op = op; return NV_TRUE; }
#include "fn.inc"
static int failures;
static void
expect(enum NvKmsKapiCbsdSeatOp op, unsigned int want, const char *name)
{
	asked = 0;
	if (!CbsdSeatAllowed(op) || asked != 1 || asked_op != want) {
		printf("FAIL %s maps to %u (asked %d times)\n", name, asked_op, asked);
		failures++;
	}
}
static void
refused(int op, const char *name)
{
	asked = 0;
	if (CbsdSeatAllowed((enum NvKmsKapiCbsdSeatOp)op) || asked != 0) {
		printf("FAIL %s is not refused without asking\n", name);
		failures++;
	}
}
int
main(void)
{
	expect(NVKMS_KAPI_CBSD_SEAT_OP_MASTER, NV_SEAT_OP_DRM_MASTER, "MASTER");
	expect(NVKMS_KAPI_CBSD_SEAT_OP_DISPLAY_WRITE, NV_SEAT_OP_DRM_DISPLAY_WRITE, "DISPLAY_WRITE");
	expect(NVKMS_KAPI_CBSD_SEAT_OP_DELEGATE, NV_SEAT_OP_DRM_DELEGATE, "DELEGATE");
	expect(NVKMS_KAPI_CBSD_SEAT_OP_SCANOUT_READ, NV_SEAT_OP_DRM_SCANOUT_READ, "SCANOUT_READ");
	refused(NVKMS_KAPI_CBSD_SEAT_OP_COUNT, "COUNT");
	refused(-1, "-1");
	refused(1000, "1000");
	if (failures == 0)
		printf("mapping ok\n");
	return failures != 0;
}
PROBE
		cp "$TMPD/ogkm/$OGKM_H" "$TMPD/seatmap/nvkms-kapi.h"
		cc -std=gnu11 -w -I"$TMPD/seatmap" -I"$PRISTINE/common/inc" -o "$TMPD/seatmap/probe" "$TMPD/seatmap/probe.c" 2> "$TMPD/seatmap/err" || return 2
		"$TMPD/seatmap/probe" > "$TMPD/seatmap/out" 2>&1
	}
	seatmap_run "$TMPD/ogkm/$OGKM_C"; r=$?
	[ "$r" -eq 0 ] && ok "CbsdSeatAllowed maps each KAPI operation to its own OS operation and refuses an unknown one" \
	    || bad "CbsdSeatAllowed does not map the operations right (rc $r: $(head -3 "$TMPD/seatmap/out" "$TMPD/seatmap/err" 2>/dev/null | tr '\n' ' '))"
	seatmap_mutant() {
		sed -e "$2" "$TMPD/ogkm/$OGKM_C" > "$TMPD/seatmap/mut.c"
		if cmp -s "$TMPD/ogkm/$OGKM_C" "$TMPD/seatmap/mut.c"; then bad "control: seat mapping mutant $1 changed nothing"; return; fi
		seatmap_run "$TMPD/seatmap/mut.c"; _r=$?
		[ "$_r" -eq 1 ] && ok "control: seat mapping mutant $1 is caught" || bad "control: seat mapping mutant $1 passed (rc $_r)"
	}
	seatmap_mutant "DELEGATE and SCANOUT_READ swapped" \
	    's/return nvkms_cbsd_seat_allowed(NV_SEAT_OP_DRM_DELEGATE)/return nvkms_cbsd_seat_allowed(NV_SEAT_OP_DRM_SCANOUT_READ)/'
	seatmap_mutant "an unknown value is allowed" \
	    '/^static NvBool CbsdSeatAllowed(/,/^}/s/^    return NV_FALSE;/    return NV_TRUE;/'
	seatmap_mutant "the master is asked as a display write" \
	    's/nvkms_cbsd_seat_allowed(NV_SEAT_OP_DRM_MASTER)/nvkms_cbsd_seat_allowed(NV_SEAT_OP_DRM_DISPLAY_WRITE)/'
fi

# --- controls ------------------------------------------------------------
if [ "$(members "$TMPD/pristine/ogkm.h" | grep -c '^getSystemMemoryHandleFromPageArray$')" -eq 0 ] \
    && [ "$(members "$TMPD/pristine/tree.h" | grep -c '^getSystemMemoryHandleFromPageArray$')" -eq 0 ] \
    && [ "$(members "$TMPD/pristine/ogkm.h" | grep -c '^setConsoleOwner$')" -eq 0 ] \
    && [ "$(members "$TMPD/pristine/tree.h" | grep -c '^setConsoleOwner$')" -eq 0 ]; then
	ok "control: the pristine copies lack both added members (the test can see the defects)"
else
	bad "control: a pristine copy already has an added member"
fi

# planted mismatch: a member inserted at the start of one copy.
if [ "$patched" -eq 1 ]; then
	awk '{ print }
	     /^struct NvKmsKapiFunctionsTable \{/ { print "    void (*plantedMismatch)(void);" }' \
	    "$TMPD/tree/$TREE_H" > "$TMPD/planted.h"
	if cmp -s "$TMPD/ogkm/$OGKM_H" "$TMPD/planted.h"; then
		bad "control: the planted header equals the original (stale test)"
	else
		ok "control: a planted mismatch is seen by the byte comparison"
	fi
	if probe "$TMPD/planted.h" "$TMPD/pc" && ! cmp -s "$TMPD/pa.out" "$TMPD/pc.out"; then
		ok "control: a planted layout mismatch is seen by the probe"
	else
		bad "control: a planted layout mismatch passed the probe"
	fi
fi

# planted: the seat member is not the last one (the two names swapped)
if [ "$patched" -eq 1 ]; then
	sed -e 's/(\*cbsdSeatAllowed)/(*PLANTEDSWAP)/' -e 's/(\*cbsdSeatEpoch)/(*cbsdSeatAllowed)/' \
	    -e 's/(\*PLANTEDSWAP)/(*cbsdSeatEpoch)/' "$TMPD/ogkm/$OGKM_H" > "$TMPD/notlast.h"
	if [ "$(members "$TMPD/notlast.h" | tail -1)" = cbsdSeatEpoch ]; then
		bad "control: the seat member moved and is still seen as last"
	else
		ok "control: a seat member that is not last is caught by the last-member check"
	fi
fi

# planted: the two earliest members swap places (the order of every member is the layout)
if [ "$patched" -eq 1 ]; then
	sed -e 's/(\*getSystemMemoryHandleFromPageArray)/(*PLANTEDSWAP)/' -e 's/(\*setConsoleOwner)/(*getSystemMemoryHandleFromPageArray)/' \
	    -e 's/(\*PLANTEDSWAP)/(*setConsoleOwner)/' "$TMPD/ogkm/$OGKM_H" > "$TMPD/swapped.h"
	if [ "$(members "$TMPD/swapped.h" | tail -5 | tr '\n' ' ')" = "getSystemMemoryHandleFromPageArray setConsoleOwner cbsdSeatAllowed cbsdSeatWatch cbsdSeatEpoch " ]; then
		bad "control: two swapped members are still seen in order"
	else
		ok "control: two swapped members are caught by the order check"
	fi
fi

# every duplicate-scan switch-off of a patch has its switch-on (the twin headers
# switch the scan off around the copy that is the point); the two twins carry one
# pair each, and a copy without its closing marker is seen.  The marker words are
# built here so that this file carries no marker of its own.
_cpd=CPD
cpd_unbalanced() {
	_off=$(grep -Fc "/* $_cpd-O""FF" "$1")
	_on=$(grep -Fc "/* $_cpd-O""N */" "$1")
	[ "$_off" -ne "$_on" ]
}
_cpd_pairs=0
for _p in "$repo"/patches/*.h "$repo"/patches/ogkm/*.h; do
	[ -f "$_p" ] || continue
	if cpd_unbalanced "$_p"; then
		bad "$(basename "$_p") has unequal numbers of scan switch-offs and switch-ons"
	fi
	_cpd_pairs=$((_cpd_pairs + $(grep -Fc "/* $_cpd-O""FF" "$_p")))
done
[ "$_cpd_pairs" -eq 2 ] && ok "the two twin header patches carry one scan switch-off and switch-on pair each" || bad "the twin header patches carry $_cpd_pairs scan switch-offs, not 2"
sed "/$_cpd-O""N/d" "$repo/patches/patch-common_inc_nvkms-kapi.h" > "$TMPD/cpd-stripped.h"
cpd_unbalanced "$TMPD/cpd-stripped.h" && ok "control: a patch without its switch-on is seen" || bad "control: a patch without its switch-on passes"

echo "passed: $passed failed: $failed"
[ "$failed" -eq 0 ]
