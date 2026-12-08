#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcuda_test.sh, part 5 of 14: assertion-level source mutants
# Sourced by libcuda_test.sh; not a program of its own.
#

# ---- assertion-level source mutants --------------------------------------
mutant() {	# mutant NAME FILE SED-EXPR VISIBILITY(- for unset) MODE [ARGS ...]
	_name=$1
	_file=$2
	_expr=$3
	_visibility=$4
	_mode=$5
	shift 5
	# MUTANT_PROFILE selects the provider device list of the mutant run.
	_profile=${MUTANT_PROFILE:-gb206,gb10}
	_md=$W/mutant.$_name
	mkdir -p "$_md"
	libcuda_copy "$_md"/ && cp "$L"/*.h "$_md"/
	if [ ! -f "$_md/$_file" ]; then
		bad "mutant $_name: $_file is not a source of the library"
		return
	fi
	cp "$_md/$_file" "$_md/$_file.orig"
	sed -i '' "$_expr" "$_md/$_file"
	if cmp -s "$_md/$_file" "$_md/$_file.orig"; then
		bad "mutant $_name: the source edit did not apply"
		return
	fi
	cc -std=gnu11 -w -pthread -I"$W" -I"$O/lib" -I"$_md" -I"$SDK" -I"$T" \
	    -I"$NVRM_INC" \
	    "$T"/api_test*.c "$T/t_counters.c" \
	    "$_md"/*.c -o "$_md/api_test" >"$_md/build.log" 2>&1
	if [ "$?" -ne 0 ]; then
		bad "mutant $_name: does not compile (not an assertion oracle)"
		return
	fi
	if [ "$_visibility" = - ]; then
		env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$_profile" \
		    "$_md/api_test" "$_mode" "$@" >"$_md/run.log" 2>&1
	else
		env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$_profile" \
		    CUDA_VISIBLE_DEVICES="$_visibility" "$_md/api_test" "$_mode" "$@" \
		    >"$_md/run.log" 2>&1
	fi
	_rc=$?
	if [ "$_rc" -ne 0 ] && grep -q '^FAIL ' "$_md/run.log"; then
		ok "mutant killed by assertions: $_name"
		tail -n 1 "$_md/run.log"
	else
		bad "mutant SURVIVED or did not fail by assertion: $_name (rc=$_rc)"
	fi
}
mutant fake-sm-count cuda_fake_profiles.c 's/\.multiprocessors = 36/.multiprocessors = 35/' \
    - profiles
mutant context-set-current cuda_core.c \
    's/return (cuda_registry_current_set(ctx));/return (CUDA_ERROR_INVALID_CONTEXT);/' \
    - threads
mutant visibility-invalid-index cuda_registry_device.c \
    's/if (value < registry\.physical_count)/if (1)/; s/\*physical_index = value;/*physical_index = value >= registry.physical_count ? 1 : value;/' \
    0,999,1 order "cuda-native fake GB206"
# The device limit is a real error: without the overflow return the 65th valid
# visible device would be accepted, and this mutant must be killed.
MUTANT_PROFILE="$profiles65"
mutant visibility-overflow cuda_registry_device.c \
    's/if (registry\.visible_count == CUDA_NATIVE_MAX_DEVICES)/if (0)/' \
    "$visibility65" bad-visibility
# The version rule of the legacy proc-address row is checked by behaviour: a
# lookup below the introduction version returns the four-argument form and a
# lookup at it the five-argument one.  A mutant with the wrong threshold must
# be killed by that lookup, which the source checks of an earlier round
# could not do: the comment keeps the number either way.
mutant proc-version-threshold cuda_core.c \
    's/#define CU_GET_PROC_ADDRESS_V2_MIN_VERSION 12000/#define CU_GET_PROC_ADDRESS_V2_MIN_VERSION 13000/' \
    - proc-version
MUTANT_PROFILE="gb206,gb10"
if suite_files "$SRC" | xargs grep -n '"\$TMPDIR/mutant' >"$W/mutant-paths.out"; then
	cat "$W/mutant-paths.out"
	bad "mutant logs stay inside the private per-mutant directory"
else
	ok "mutant logs stay inside the private per-mutant directory"
fi

