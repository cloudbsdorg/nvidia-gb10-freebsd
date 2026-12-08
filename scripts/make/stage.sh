#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# stage.sh - the staged tree of make install: the files, the manifest and the path checks.

# --- install / deinstall --------------------------------------------------

# stage_files ROOT: every file and symbolic link under ROOT, one path per
# line ("/boot/modules/nvidia.ko"), sorted.  The one list install, the
# manifest and deinstall all use.
stage_files() {
	(cd "$1" && find . \( -type f -o -type l \) | sed 's|^\.||' | sort)
}

# stage: lay every file out under STAGE exactly as it installs, modes set.
stage() {
	rm -rf -- "$STAGE"
	_m=$STAGE/boot/modules
	_p=$STAGE$PREFIX
	mkdir -p -- "$_m" "$_p/etc/rc.d" "$_p/etc/devd" "$_p/share/man/man4" "$_p/share/man/man3" \
	    "$_p/share/man/man7" "$_p/share/man/man8" "$_p/lib" "$_p/include/nvrm" \
	    "$_p/sbin" "$_p/share/nvrm/schema" "$_p/share/licenses/$name"
	for _ko in $(module_list); do
		install -m 555 -- "$TREE/$_ko" "$_m/"
	done
	for _pl in $PLATFORMS; do ${_pl}_platform_stage "$_m"; done
	if drm_wanted; then
		install -m 555 -- "$WORK/build/drm.ko" "$_m/drm.ko"
		install -m 555 -- "$WORK/build/dmabuf.ko" "$_m/dmabuf.ko"
	fi
	install -m 555 -- "$repo/rc.d/nvidia_linux" "$_p/etc/rc.d/nvidia_linux"
	install -m 444 -- "$repo/driver/platform/nvidia/gb10/devd/nvidia_gb10.conf" "$_p/etc/devd/nvidia_gb10.conf"
	for _man in "$repo"/man/*.4; do
		install -m 444 -- "$_man" "$_p/share/man/man4/"
	done
	install -m 444 -- "$WORK/sources/nvidia-license.txt" "$_p/share/licenses/$name/NVIDIA-LICENSE"
	install -m 444 -- "$repo/LICENSE" "$_p/share/licenses/$name/LICENSE"
	_l=$repo/lib/libnvrm
	install -m 444 -- "$LIBOBJ/lib/libnvrm.so.1" "$_p/lib/libnvrm.so.1"
	ln -s libnvrm.so.1 "$_p/lib/libnvrm.so"
	install -m 444 -- "$LIBOBJ/lib/libnvrm.a" "$_p/lib/libnvrm.a"
	install -m 444 -- "$_l/include/nvrm/nvrm.h" "$_p/include/nvrm/nvrm.h"
	install -m 444 -- "$_l/man/nvrm.3" "$_p/share/man/man3/nvrm.3"
	install -m 444 -- "$_l/man/nvrm.7" "$_p/share/man/man7/nvrm.7"
	# A failing make -V would leave the list empty inside a for word list,
	# where set -e does not fire: check it first.
	_funcs=$(MAKEOBJDIR="$LIBOBJ/lib" /usr/bin/make -C "$_l" -V NVRM_FUNCS OGKM="$ogkm_dir") \
	    || die "stage: make -V NVRM_FUNCS failed in $_l"
	[ -n "$_funcs" ] || die "stage: NVRM_FUNCS is empty in $_l/Makefile"
	for _f in $_funcs; do
		ln -s nvrm.3 "$_p/share/man/man3/$_f.3"
	done
	install -m 555 -- "$LIBOBJ/info/nvrm-info" "$_p/sbin/nvrm-info"
	install -m 444 -- "$_l/nvrm-info/nvrm-info.8" "$_p/share/man/man8/nvrm-info.8"
	install -m 444 -- "$_l/schema/nvrm-info-1.schema.json" "$_p/share/nvrm/schema/"
	install -m 555 -- "$LIBOBJ/gpusmi/gpu-smi" "$_p/sbin/gpu-smi"
	install -m 444 -- "$_l/gpu-smi/gpu-smi.8" "$_p/share/man/man8/gpu-smi.8"
	install -m 444 -- "$_l/schema/gpu-smi-v1.schema.json" "$_p/share/nvrm/schema/"
}

# allowed_path PATH PREFIX: the fixed set of paths make install may write.
# The root install step checks every staged path against it, so a file
# planted in the user-owned stage never lands as root.
allowed_path() {
	_ap=$1
	_pp=$2
	case $_ap in
	/boot/modules/drm.ko|/boot/modules/dmabuf.ko) return 0 ;;
	/boot/modules/*)
		# the modules we install, and nothing else
		install_module_list | grep -qxF -- "$_ap"
		return ;;
	esac
	case ${_ap#"$_pp"} in
	"$_ap") return 1 ;;
	/etc/rc.d/nvidia_linux|/etc/devd/nvidia_gb10.conf|/lib/libnvrm.so.1|/lib/libnvrm.so|/lib/libnvrm.a|\
	/include/nvrm/nvrm.h|/sbin/nvrm-info|/sbin/gpu-smi|/share/man/man7/nvrm.7|/share/man/man8/nvrm-info.8|\
	/share/man/man8/gpu-smi.8|\
	/share/nvrm/schema/nvrm-info-1.schema.json|/share/nvrm/schema/gpu-smi-v1.schema.json|\
	/share/licenses/$name/NVIDIA-LICENSE|/share/licenses/$name/LICENSE)
		return 0 ;;
	/share/man/man4/nvidia*.4|/share/man/man4/gb10smmu.4|/share/man/man4/vt_share.4|/share/man/man3/nvrm*.3)
		case ${_ap##*/} in
		*[!A-Za-z0-9_.-]*) return 1 ;;
		esac
		return 0 ;;
	esac
	return 1
}

# manifest_line ROOT PATH: the manifest line of ROOT/PATH as it is on disk:
#   path MODE owner:group SHA256    a file
#   path link -> TARGET             a symbolic link
#   path dir                        a directory install created
#   path pending SHA256|->TARGET    a file being written (before the copy)
manifest_line() {
	if [ -L "$1$2" ]; then
		printf '%s link -> %s\n' "$2" "$(readlink "$1$2")"
	else
		printf '%s %s %s %s\n' "$2" "$(stat -f '%Lp %Su:%Sg' "$1$2")" "$(sha256 -q "$1$2")"
	fi
}

# pending_line ROOT PATH: the pending line of a staged file.
pending_line() {
	if [ -L "$1$2" ]; then
		printf '%s pending ->%s\n' "$2" "$(readlink "$1$2")"
	else
		printf '%s pending %s\n' "$2" "$(sha256 -q "$1$2")"
	fi
}

# path_ok PATH: an absolute manifest path with no . or .. component.
path_ok() {
	case $1 in
	/*) ;;
	*) return 1 ;;
	esac
	case "$1/" in
	*/./*|*/../*|*//*) return 1 ;;
	esac
	return 0
}

# safe_parents ROOT PATH [user]: every existing directory from ROOT (or /)
# down to the parent of ROOT/PATH is a real directory, not a symbolic link,
# and (as root, without "user") owned by root, so a user cannot redirect a
# root write or remove through a directory they control.
safe_parents() {
	_sr=$1
	_sp=$(dirname -- "$2")
	_acc=$_sr
	[ -n "$_acc" ] || _acc=/
	for _c in $(printf '%s\n' "$_sp" | tr '/' ' '); do
		_acc=${_acc%/}/$_c
		[ -e "$_acc" ] || [ -L "$_acc" ] || return 0
		[ -d "$_acc" ] && [ ! -L "$_acc" ] || return 1
		[ "${3:-}" = user ] || [ "$(stat -f '%u' "$_acc")" = 0 ] || return 1
	done
	return 0
}

# line_matches ROOT LINE: ROOT holds what the manifest LINE records (a file
# line or a pending line: the same sha256 or link target).
line_matches() {
	_r=$1
	set -- $2
	[ -e "$_r$1" ] || [ -L "$_r$1" ] || return 1
	case $2 in
	link) [ -L "$_r$1" ] && [ "$(readlink "$_r$1")" = "$4" ] ;;
	dir) return 1 ;;
	pending)
		case $3 in
		-\>*) [ -L "$_r$1" ] && [ "->$(readlink "$_r$1")" = "$3" ] ;;
		*) [ -f "$_r$1" ] && [ ! -L "$_r$1" ] && [ "$(sha256 -q "$_r$1")" = "$3" ] ;;
		esac
		;;
	*) [ -f "$_r$1" ] && [ ! -L "$_r$1" ] && [ "$4" != - ] && [ "$(sha256 -q "$_r$1")" = "$4" ] ;;
	esac
}

# still_ours ROOT MANIFEST PATH: some line of MANIFEST for PATH (an earlier
# install's, or this install's pending one) matches what ROOT holds.
still_ours() {
	_so=1
	_lines=$(awk -v p="$3" '$1 == p && $2 != "dir"' "$2")
	[ -n "$_lines" ] || return 1
	while read -r _ln; do
		if line_matches "$1" "$_ln"; then
			_so=0
			break
		fi
	done <<EOF
$_lines
EOF
	return "$_so"
}

# One install report feeds all three output modes.  Blockers and installed
# paths are collected once; English, JSON and JSONL never invent separate
# explanations or file lists.
install_blockers=
install_records=
# Blocker fields are joined with "|", so a field holding a path with "|" would
# split the record, and a newline would start another one.  Fields are stored
# escaped (esc_bytes blk: backslash, pipe, newline, carriage return and every
# other control character) and unescaped when rendered; any byte round-trips.
blk_esc() {
	printf '%s' "$1" | esc_bytes blk
}
blk_unesc() {
	printf '%s' "$1" | esc_bytes unblk
}
