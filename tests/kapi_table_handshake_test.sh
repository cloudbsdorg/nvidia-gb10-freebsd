#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# kapi_table_handshake_test.sh - the pairing handshake of nvidia-modeset.ko and
# nvidia-drm.ko (Track #2228, #2375): the kld versions, the layout tag and the
# mismatch refusals in both directions, with planted mismatches.  This is
# section (e) of kapi_table_test.sh, split out to keep both files short; the
# shared setup is tests/kapi_table_lib.sh.
#
# Run: sh tests/kapi_table_handshake_test.sh      Exit 0 when every check passes.

set -u
repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
. "$repo/tests/kapi_table_lib.sh"

# --- (e) the pairing handshake -----------------------------------------------
DRM_C=nvidia-drm/nvidia-drm.c
LKPI_C=nvidia-drm/nvidia-drm-freebsd-lkpi.c
MS_C=nvidia-modeset/nvidia-modeset-freebsd.c
# The mandatory patches, one per line in series order: the diff, then the
# files of the three-file tree it is applied to (apply_sections).
HS_PATCHES="freebsd/display/02-modeset-os-layer.diff $MS_C
freebsd/display/03-drm-os-layer.diff $DRM_C $LKPI_C
freebsd/display/04-enumerate-gpus.diff $MS_C
freebsd/owner/01-client-owner.diff $MS_C $LKPI_C"
. "$repo/tests/patch_lib.sh"

# Time: O(p), where p is the mandatory patch count.
# Space: O(1), besides the caller's patch path.
require_hs_patches() {
	_missing=0
	printf '%s\n' "$HS_PATCHES" | while read -r _p _rest; do
		[ -f "$1/$_p" ] || echo "FAIL: missing $_p"
	done > "$TMPD/hs-missing.log"
	if [ -s "$TMPD/hs-missing.log" ]; then
		cat "$TMPD/hs-missing.log"
		_missing=1
	fi
	return "$_missing"
}

for f in "$PRISTINE/$DRM_C" "$PRISTINE/$LKPI_C" "$PRISTINE/$MS_C"; do
	[ -f "$f" ] || { echo "FAIL: missing $f"; exit 1; }
done
mkdir -p "$TMPD/hs/new/nvidia-drm" "$TMPD/hs/new/nvidia-modeset" "$TMPD/hs/old/nvidia-drm" "$TMPD/hs/old/nvidia-modeset"
for f in $DRM_C $LKPI_C $MS_C; do
	cp "$PRISTINE/$f" "$TMPD/hs/new/$f"
	cp "$PRISTINE/$f" "$TMPD/hs/old/$f"
done
require_hs_patches "$repo/patches" || {
	patched=0
	bad "the mandatory handshake patch set is incomplete"
}
{
	_hs=$repo/patches/freebsd
	apply_sections "$_hs/display/02-modeset-os-layer.diff" "$TMPD/hs/new" "$MS_C" ||
		echo "FAIL: the mandatory patch display/02-modeset-os-layer.diff does not apply"
	apply_sections "$_hs/display/03-drm-os-layer.diff" "$TMPD/hs/new" "$DRM_C" "$LKPI_C" ||
		echo "FAIL: the mandatory patch display/03-drm-os-layer.diff does not apply"
	apply_sections "$_hs/display/04-enumerate-gpus.diff" "$TMPD/hs/new" "$MS_C" ||
		echo "FAIL: the mandatory patch display/04-enumerate-gpus.diff does not apply"
	apply_sections "$_hs/owner/01-client-owner.diff" "$TMPD/hs/new" "$MS_C" "$LKPI_C" ||
		echo "FAIL: the mandatory patch owner/01-client-owner.diff does not apply"
} > "$TMPD/hs/new.log"
if [ -s "$TMPD/hs/new.log" ]; then
	patched=0
	bad "$(head -n 1 "$TMPD/hs/new.log")"
fi
cp "$TMPD/ogkm/$OGKM_C" "$TMPD/hs/new/ms-kapi.c"
cp "$OGKMSRC/$OGKM_C" "$TMPD/hs/old/ms-kapi.c"

# versions <tree>: "<MODULE_VERSION> <dep vmin> <dep vpref> <dep vmax>" (the
# nvidia_modeset version, and what nvidia-drm depends on).
mod_version() {
	tr '\n' ' ' < "$1/$MS_C" | grep -Eo 'MODULE_VERSION\(nvidia_modeset,[[:space:]]*[0-9]+\)' | grep -Eo '[0-9]+' | tail -1
}
mod_dep() {
	tr '\n' ' ' < "$1/$LKPI_C" | grep -Eo 'MODULE_DEPEND\(nvidia_drm,[[:space:]]*nvidia_modeset,[[:space:]]*[0-9]+,[[:space:]]*[0-9]+,[[:space:]]*[0-9]+\)' | grep -Eo '[0-9]+' | tr '\n' ' '
}
# kld_loads <modeset tree> <drm tree>: 0 when kldload would accept the pair.
kld_loads() {
	_v=$(mod_version "$1")
	set -- $(mod_dep "$2")
	[ -n "${_v:-}" ] && [ $# -eq 3 ] && [ "$_v" -ge "$1" ] && [ "$_v" -le "$3" ]
}
# dep_exact <tree>: nvidia-drm asks for exactly one nvidia-modeset version
dep_exact() {
	set -- $(mod_dep "$1")
	[ $# -eq 3 ] && [ "$1" -eq "$2" ] && [ "$2" -eq "$3" ]
}
# the two string expressions the table handshake compares
drm_expr() {
	sed -n 's/^[[:space:]]*\.versionString[[:space:]]*=[[:space:]]*\(.*\),[[:space:]]*$/\1/p' "$1/$DRM_C"
}
ms_expr() {
	# grep, not a greedy sed over the whole file as one line: that is quadratic
	tr '\n' ' ' < "$1" | grep -Eo 'nvkms_strcmp\(funcsTable->versionString,[^)]*\)[[:space:]]*!=[[:space:]]*0' | head -1 | sed -e 's/^nvkms_strcmp(funcsTable->versionString,[[:space:]]*//' -e 's/)[[:space:]]*!=[[:space:]]*0$//'
}
# table_accepts <drm tree> <modeset kapi.c> <header>: does nvidia-modeset
# accept the table nvidia-drm presents?  The two expressions are compiled
# against the header and compared with strcmp, as nvkms_strcmp does.
table_accepts() {
	_d=$(drm_expr "$1")
	_m=$(ms_expr "$2")
	[ -n "$_d" ] && [ -n "$_m" ] || return 2
	mkdir -p "$TMPD/hs/inc"
	cp "$3" "$TMPD/hs/inc/nvkms-kapi.h"
	cat > "$TMPD/hs/probe.c" <<PROBE
#include <string.h>
#include "nvkms-kapi.h"
#define NV_VERSION_STRING "580.178.04"
int main(void) { return strcmp($_d, $_m) == 0 ? 0 : 1; }
PROBE
	cc -std=gnu11 -w -I"$TMPD/hs/inc" -I"$PRISTINE/common/inc" -o "$TMPD/hs/probe" "$TMPD/hs/probe.c" 2> "$TMPD/hs/probe.err" || return 2
	"$TMPD/hs/probe"
}

if [ "$patched" -eq 1 ]; then
	NEWH=$TMPD/tree/$TREE_H
	table_accepts "$TMPD/hs/new" "$TMPD/hs/new/ms-kapi.c" "$NEWH"; r=$?
	[ "$r" -eq 0 ] && ok "table handshake: a new nvidia-modeset accepts a new nvidia-drm" || bad "table handshake: new/new refused (rc $r: $(head -2 "$TMPD/hs/probe.err" 2>/dev/null | tr '\n' ' '))"
	table_accepts "$TMPD/hs/old" "$TMPD/hs/new/ms-kapi.c" "$NEWH"; r=$?
	[ "$r" -eq 1 ] && ok "table handshake: a new nvidia-modeset refuses an old nvidia-drm, before it writes a member" || bad "table handshake: new modeset / old drm not refused (rc $r)"
	table_accepts "$TMPD/hs/new" "$TMPD/hs/old/ms-kapi.c" "$NEWH"; r=$?
	[ "$r" -eq 1 ] && ok "table handshake: an old nvidia-modeset refuses a new nvidia-drm" || bad "table handshake: old modeset / new drm not refused (rc $r)"
	kld_loads "$TMPD/hs/new" "$TMPD/hs/new" && ok "kld versions: the new pair loads ($(mod_version "$TMPD/hs/new"), depends $(mod_dep "$TMPD/hs/new"))" || bad "kld versions: the new pair does not load"
	kld_loads "$TMPD/hs/new" "$TMPD/hs/old" && bad "kld versions: a new nvidia-modeset loads under an old nvidia-drm" || ok "kld versions: a new nvidia-modeset is refused by an old nvidia-drm"
	kld_loads "$TMPD/hs/old" "$TMPD/hs/new" && bad "kld versions: an old nvidia-modeset loads under a new nvidia-drm" || ok "kld versions: an old nvidia-modeset is refused by a new nvidia-drm"
	tag_matches() {
		_tn=$(grep -o 'NVKMS_KAPI_CBSD_LAYOUT "+cbsd-kapi\.[0-9]*"' "$1" | grep -o '[0-9]*"$' | tr -d '"')
		[ -n "$_tn" ] && [ "$_tn" = "$(mod_version "$TMPD/hs/new")" ]
	}
	tag_matches "$NEWH" && ok "the layout tag number ($(mod_version "$TMPD/hs/new")) is the nvidia_modeset kld version" || bad "the layout tag number and the nvidia_modeset kld version '$(mod_version "$TMPD/hs/new")' do not move together"
	# the layout number now in force, and the one before it, for the planted
	# mismatches below: a bump of the layout needs no edit of this test
	cur=$(mod_version "$TMPD/hs/new")
	prev=$((cur - 1))
	sed "s/+cbsd-kapi\.$cur\"/+cbsd-kapi.$prev\"/" "$NEWH" > "$TMPD/tag-old.h"
	cmp -s "$NEWH" "$TMPD/tag-old.h" && bad "control: the tag mutant changed nothing (the tag is not +cbsd-kapi.$cur)" || { tag_matches "$TMPD/tag-old.h" && bad "control: a layout tag that is not bumped passes" || ok "control: a layout tag that is not bumped is caught"; }
	dep_exact "$TMPD/hs/new" && ok "kld versions: nvidia-drm asks for exactly one nvidia-modeset version" || bad "kld versions: nvidia-drm accepts a range of nvidia-modeset versions ($(mod_dep "$TMPD/hs/new"))"
	[ "$(mod_dep "$TMPD/hs/new")" = "$cur $cur $cur " ] \
	    && ok "the current KAPI layout uses nvidia_modeset version $cur and dependency $cur, $cur, $cur" \
	    || bad "the current KAPI layout does not use nvidia_modeset version $cur throughout (found MODULE_VERSION $(mod_version "$TMPD/hs/new"), MODULE_DEPEND $(mod_dep "$TMPD/hs/new"))"
	# every other module that depends on nvidia_modeset follows the version
	_cdep=$(tr '\n' ' ' < "$repo/src/nvidia-console/nvidia_console.c" | grep -Eo 'MODULE_DEPEND\(nvidia_console,[[:space:]]*nvidia_modeset,[[:space:]]*[0-9]+,[[:space:]]*[0-9]+,[[:space:]]*[0-9]+\)' | grep -Eo '[0-9]+' | tr '\n' ' ')
	[ "$_cdep" = "$cur $cur $cur " ] \
	    && ok "nvidia_console depends on exactly nvidia_modeset version $cur" \
	    || bad "nvidia_console depends on nvidia_modeset '$_cdep', not $cur $cur $cur"
	sed "s/nvidia_modeset, $cur, $cur, $cur/nvidia_modeset, $prev, $prev, $prev/" "$repo/src/nvidia-console/nvidia_console.c" | cmp -s - "$repo/src/nvidia-console/nvidia_console.c" \
	    && bad "control: the nvidia_console dependency mutant changed nothing"
	_cdep=$(sed "s/nvidia_modeset, $cur, $cur, $cur/nvidia_modeset, $prev, $prev, $prev/" "$repo/src/nvidia-console/nvidia_console.c" | tr '\n' ' ' | grep -Eo 'MODULE_DEPEND\(nvidia_console,[[:space:]]*nvidia_modeset,[[:space:]]*[0-9]+,[[:space:]]*[0-9]+,[[:space:]]*[0-9]+\)' | grep -Eo '[0-9]+' | tr '\n' ' ')
	[ "$_cdep" = "$cur $cur $cur " ] \
	    && bad "control: a stale nvidia_console dependency passes" \
	    || ok "control: a stale nvidia_console dependency is caught"
	# The patches are a series now: the order is the one in patches/freebsd/series,
	# not the lexical order of file names, so the version patch must be listed
	# after the display patches it is written on.
	_pos() { series_list "$repo/patches/freebsd" | grep -nxF -- "$1" | cut -d: -f1; }
	_own=$(_pos owner/01-client-owner.diff)
	_ok=1
	for _p in display/02-modeset-os-layer.diff display/03-drm-os-layer.diff display/04-enumerate-gpus.diff; do
		_q=$(_pos "$_p")
		{ [ -n "$_own" ] && [ -n "$_q" ] && [ "$_q" -lt "$_own" ]; } || _ok=0
	done
	if [ "$_ok" -eq 1 ] && [ "$(mod_version "$TMPD/hs/new")" = "$cur" ]; then
		ok "the series applies the version patch after the display patches and yields nvidia_modeset version $cur"
	else
		bad "the series does not apply the version patch after the display patches (owner at ${_own:-none})"
	fi
	tr '\n' ' ' < "$TMPD/hs/new/$DRM_C" | grep -Eq 'Version mismatch.*cbsd-kapi.*same build' \
	    && ok "the version-mismatch message explains the layout suffix and the fix" \
	    || bad "the version-mismatch message of nvidia-drm does not explain the +cbsd-kapi suffix and say to install the three modules from one build"

	# planted mismatches: each must make the new/new pairing fail
	planted() {
		# planted <name> <file in hs/new> <sed> <kind: table|kld>
		_t="$TMPD/hs/p-$1"
		rm -rf "$_t"; cp -R "$TMPD/hs/new" "$_t"
		sed -e "$3" "$TMPD/hs/new/$2" > "$_t/$2"
		if cmp -s "$TMPD/hs/new/$2" "$_t/$2"; then bad "control $1: the planted change changed nothing (stale test)"; return; fi
		case $4 in
		table) table_accepts "$_t" "$_t/ms-kapi.c" "$NEWH"; _r=$? ;;
		kld) if kld_loads "$_t" "$_t" && dep_exact "$_t"; then _r=0; else _r=1; fi ;;
		fill) if tr '\n' ' ' < "$_t/ms-kapi.c" | grep -Eq 'funcsTable->setConsoleOwner[[:space:]]*=[[:space:]]*SetConsoleOwner;'; then _r=0; else _r=1; fi ;;
		fillseat) if tr '\n' ' ' < "$_t/ms-kapi.c" | grep -Eq 'funcsTable->cbsdSeatAllowed[[:space:]]*=[[:space:]]*CbsdSeatAllowed;'; then _r=0; else _r=1; fi ;;
		fillwatch) if tr '\n' ' ' < "$_t/ms-kapi.c" | grep -Eq 'funcsTable->cbsdSeatWatch[[:space:]]*=[[:space:]]*CbsdSeatWatch;'; then _r=0; else _r=1; fi ;;
		fillepoch) if tr '\n' ' ' < "$_t/ms-kapi.c" | grep -Eq 'funcsTable->cbsdSeatEpoch[[:space:]]*=[[:space:]]*CbsdSeatEpoch;'; then _r=0; else _r=1; fi ;;
		esac
		[ "$_r" -ne 0 ] && ok "control: planted mismatch $1 breaks the pairing" || bad "control: planted mismatch $1 passed"
	}
	planted drm-without-tag nvidia-drm/nvidia-drm.c 's/NV_VERSION_STRING NVKMS_KAPI_CBSD_LAYOUT,/NV_VERSION_STRING,/' table
	planted modeset-without-tag ms-kapi.c 's/NV_VERSION_STRING NVKMS_KAPI_CBSD_LAYOUT) != 0/NV_VERSION_STRING) != 0/' table
	planted modeset-version-1 nvidia-modeset/nvidia-modeset-freebsd.c "s/MODULE_VERSION(nvidia_modeset, $cur)/MODULE_VERSION(nvidia_modeset, 1)/" kld
	planted modeset-version-2 nvidia-modeset/nvidia-modeset-freebsd.c "s/MODULE_VERSION(nvidia_modeset, $cur)/MODULE_VERSION(nvidia_modeset, 2)/" kld
	planted modeset-version-previous nvidia-modeset/nvidia-modeset-freebsd.c "s/MODULE_VERSION(nvidia_modeset, $cur)/MODULE_VERSION(nvidia_modeset, $prev)/" kld
	planted drm-depends-on-1 nvidia-drm/nvidia-drm-freebsd-lkpi.c "s/nvidia_modeset, $cur, $cur, $cur/nvidia_modeset, 1, 1, 1/" kld
	planted drm-depends-on-range nvidia-drm/nvidia-drm-freebsd-lkpi.c "s/nvidia_modeset, $cur, $cur, $cur/nvidia_modeset, 1, $cur, $cur/" kld
	planted modeset-without-console-owner-fill ms-kapi.c '/funcsTable->setConsoleOwner = SetConsoleOwner;/d' fill
	planted modeset-without-seat-fill ms-kapi.c '/funcsTable->cbsdSeatAllowed = CbsdSeatAllowed;/d' fillseat
	planted modeset-without-watch-fill ms-kapi.c '/funcsTable->cbsdSeatWatch = CbsdSeatWatch;/d' fillwatch
	planted modeset-without-epoch-fill ms-kapi.c '/funcsTable->cbsdSeatEpoch = CbsdSeatEpoch;/d' fillepoch
	planted drm-depends-on-previous nvidia-drm/nvidia-drm-freebsd-lkpi.c "s/nvidia_modeset, $cur, $cur, $cur/nvidia_modeset, $prev, $prev, $prev/" kld
fi

cp -R "$repo/patches" "$TMPD/patches-missing-control"
rm "$TMPD/patches-missing-control/freebsd/display/03-drm-os-layer.diff"
if require_hs_patches "$TMPD/patches-missing-control"; then
	bad "control: removing freebsd/display/03-drm-os-layer.diff was not detected"
else
	ok "control: removing freebsd/display/03-drm-os-layer.diff fails the mandatory-patch check"
fi

echo "passed: $passed failed: $failed"
[ "$failed" -eq 0 ]
