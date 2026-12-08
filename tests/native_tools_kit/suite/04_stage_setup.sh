#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# native_tools_kit_test.sh, part 4 of 8: stage setup
# Sourced by native_tools_kit_test.sh; not a program of its own.
#

# (e) make-be.sh with the hooks and a fake clone.  The stage belongs to this run, not to a previous build.
stage_error=
stage_file() {
	[ -s "$1" ] || { stage_error="$stage_error missing:$1"; return; }
	cp "$1" "$STAGE/${1##*/}" || stage_error="$stage_error copy:$1"
}
stage_step() {
	_ss_step=$1; shift
	if "$@" > "$T/$_ss_step.log" 2>&1; then return 0; fi
	_ss_keep=$WORK/tmp/nvnt-kit-failed-$_ss_step.log
	if cp "$T/$_ss_step.log" "$_ss_keep"; then
		echo "stage build step $_ss_step failed; log kept at $_ss_keep" >&2
	else
		echo "stage build step $_ss_step failed; could not keep a copy of its log at $_ss_keep" >&2
	fi
	return 1
}
stage_hashes() {
	_sh_out=$1
	: > "$_sh_out" || { echo "cannot write the stage hash list $_sh_out"; return 1; }
	for _sh_f in nvidia.ko nvidia-modeset.ko nvidia_gsp_ga10x_fw.ko nvrm-info libnvrm.so.1 mem_probe chan_probe launch_probe; do
		_sh_hash=$(sha256 -q "$STAGE/$_sh_f" 2> /dev/null); _sh_s=$?
		[ "$_sh_s" = 0 ] || { echo "sha256 failed for $STAGE/$_sh_f (exit $_sh_s)"; return 1; }
		[ -n "$_sh_hash" ] || { echo "sha256 printed nothing for $STAGE/$_sh_f"; return 1; }
		printf 'SHA256 (%s) = %s\n' "$_sh_f" "$_sh_hash" >> "$_sh_out" || { echo "cannot append $_sh_f to $_sh_out"; return 1; }
	done
}
mkdir -p "$STAGE"
if [ -n "${NVNT_STAGE:-}" ]; then
	for _f in nvidia.ko nvidia-modeset.ko nvidia_gsp_ga10x_fw.ko nvrm-info libnvrm.so.1 mem_probe chan_probe launch_probe; do stage_file "$NVNT_STAGE/$_f"; done
else
	# A prepared build/tree may predate the checkout.  Prepare and build this checkout in scratch instead; only the
	# expensive, already-built RM core objects and the pinned sources come from GB10_WORK.
	BW=$T/module-build
	if ! (
		mkdir -p "$BW/build" "$BW/logs" "$BW/tmp" &&
		ln -s "$WORK/sources" "$BW/sources" &&
		_nt_arch=$(uname -p)
		case $_nt_arch in
		x86_64) _nt_arch=amd64 ;;
		arm64) _nt_arch=aarch64 ;;
		esac
		cp "$WORK/build/nv-kernel-gb10.o" "$WORK/build/nv-modeset-kernel-${_nt_arch}.o" "$BW/build/" &&
		stage_step prepare-tree env GB10_WORK="$BW" TMPDIR="$BW/tmp" sh "$repo/scripts/prepare-tree.sh" &&
		stage_step build-nvidia env -u NV_CORE_LINUX_COMPAT -u NVKMS_CORE_LINUX_COMPAT GB10_WORK="$BW" TMPDIR="$BW/tmp" sh "$repo/scripts/build-shim.sh" &&
		stage_step build-firmware env GB10_WORK="$BW" TMPDIR="$BW/tmp" sh "$repo/scripts/build-firmware.sh" &&
		stage_step build-modeset env -u NV_CORE_LINUX_COMPAT -u NVKMS_CORE_LINUX_COMPAT GB10_WORK="$BW" TMPDIR="$BW/tmp" sh "$repo/scripts/build-shim.sh" --module=nvidia-modeset
	); then
		stage_error="$stage_error module-build-failed"
	else
		stage_file "$BW/build/tree/nvidia/nvidia.ko"
		stage_file "$BW/build/tree/nvidia-modeset/nvidia-modeset.ko"
		stage_file "$BW/build/tree/firmware/gsp_ga10x/nvidia_gsp_ga10x_fw.ko"
	fi
	_tag=$(awk '$1 == "ogkm_tag" { print $2; exit }' "$repo/SOURCES")
	_ogkm=$WORK/sources/open-gpu-kernel-modules-$_tag
	if [ ! -d "$_ogkm" ]; then
		stage_error="$stage_error missing:$_ogkm"
	else
		mkdir -p "$T/obj/lib" "$T/obj/info"
		if ! stage_step libnvrm-build env MAKEOBJDIR="$T/obj/lib" OGKM="$_ogkm" /usr/bin/make -C "$repo/lib/libnvrm"; then
			stage_error="$stage_error libnvrm-build-failed"
		elif ! stage_step nvrm-info-build env MAKEOBJDIR="$T/obj/info" LIBNVRM_OBJ="$T/obj/lib" /usr/bin/make -C "$repo/lib/libnvrm/nvrm-info"; then
			stage_error="$stage_error nvrm-info-build-failed"
		else
			stage_file "$T/obj/lib/libnvrm.so.1"
			stage_file "$T/obj/info/nvrm-info"
		fi
		# the probes of the S2 and S3 rows, built against the library that was just built: the same line as the suite's
		if ! stage_step probes sh "$repo/tests/libnvrm/build-probes.sh" "$T/obj/lib" "$STAGE"; then
			stage_error="$stage_error probes-build-failed"
		fi
	fi
fi
if [ -z "$stage_error" ]; then
	_sh_msg=$(stage_hashes "$SHAFILE") || stage_error="$stage_error $_sh_msg"
fi
if [ -z "$stage_error" ]; then
	mkdir -p "$T/sha256-fail"; printf '#!/bin/sh\nexit 1\n' > "$T/sha256-fail/sha256"; chmod 0755 "$T/sha256-fail/sha256"
	_sh_msg=$(PATH="$T/sha256-fail:$PATH" stage_hashes "$T/SHA256.fail"); _sh_s=$?
	expect 1 $_sh_s "the stage hash builder fails when sha256 fails"
	printf '%s\n' "$_sh_msg" | grep -q "sha256 failed for $STAGE/nvidia.ko" && ok "the stage hash failure names the file" || no "the stage hash failure is not clear: $_sh_msg"
	printf '#!/bin/sh\nexit 0\n' > "$T/sha256-fail/sha256"
	_sh_msg=$(PATH="$T/sha256-fail:$PATH" stage_hashes "$T/SHA256.empty"); _sh_s=$?
	expect 1 $_sh_s "the stage hash builder fails when sha256 prints nothing"
	printf '%s\n' "$_sh_msg" | grep -q "sha256 printed nothing for $STAGE/nvidia.ko" && ok "the empty stage hash failure names the file" || no "the empty stage hash failure is not clear: $_sh_msg"
fi
