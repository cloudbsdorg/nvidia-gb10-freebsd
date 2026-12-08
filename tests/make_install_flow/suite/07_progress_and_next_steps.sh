#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make_install_flow_test.sh, part 7 of 18: progress and next steps
# Sourced by make_install_flow_test.sh; not a program of its own.
#

# Progress lines carry a phase word; the outcome line is install: installed.
_prog_all=$(grep -c '^install: ' "$S/installed.out")
_prog_phased=$(grep -cE '^install: (prerequisites|build|staging|copying) ' "$S/installed.out")
if ! grep -qx 'install: done' "$S/installed.out" \
    && grep -qx 'install: copying done' "$S/installed.out" \
    && grep -qx 'install: installed' "$S/installed.out" \
    && [ "$_prog_all" -eq $((_prog_phased + 1)) ]; then
	ok "every progress line names its phase and the outcome line is install: installed"
else
	bad "progress wording: $(grep '^install: ' "$S/installed.out" | tr '\n' ' ')"
fi
FWK=hw.nvidia.registry.EnableGpuFirmware=1
oldifs=$IFS
IFS='|'
for _pair in "root|kenv $FWK|kldload nvidia-drm" "doas|doas kenv $FWK|doas kldload nvidia-drm" \
    "sudo|sudo kenv $FWK|sudo kldload nvidia-drm" "su|su root -c 'kenv $FWK'|su root -c 'kldload nvidia-drm'" \
    "none|kenv $FWK|kldload nvidia-drm"; do
	set -- $_pair
	_m=$1
	_fw=$2
	_kl=$3
	IFS=$oldifs
	env GB10_TEST_HOOKS=1 GB10_TEST_ROOT_METHOD=$_m MK_DESTDIR= sh "$repo/scripts/make.sh" _next-steps 2>/dev/null > "$S/next-$_m.out"
	if [ "$(sed -n 1p "$S/next-$_m.out")" = "$_fw" ] && [ "$(sed -n 2p "$S/next-$_m.out")" = "$_kl" ] \
	    && [ "$(sed -n 3,4p "$S/next-$_m.out" | tr '\n' '|')" = 'kldstat|nvrm-info --json|' ]; then
		ok "next steps ($_m): the firmware command, then kldload, each one a command"
	else
		bad "next steps ($_m): $(tr '\n' '|' < "$S/next-$_m.out") (want [$_fw] then [$_kl])"
	fi
	IFS='|'
done
IFS=$oldifs
_note=$(env GB10_TEST_HOOKS=1 GB10_TEST_ROOT_METHOD=doas MK_DESTDIR= sh "$repo/scripts/make.sh" _next-note 2>/dev/null)
if printf '%s\n' "$_note" | grep -q 'make configure YES=1' \
    && printf '%s\n' "$_note" | grep -q 'firmware setting and the module load'; then
	ok "a live install says make configure YES=1 loads the driver at boot"
else
	bad "no boot-load note: [$_note]"
fi
if ! grep -q 'EnableGpuFirmware\|make configure' "$S/installed.out"; then
	ok "a DESTDIR install has no firmware or load step"
else
	bad "DESTDIR install mentions the firmware setting"
fi
