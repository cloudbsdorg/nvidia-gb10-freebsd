#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# deinstall.sh - remove exactly what install wrote and configure set.

# kernel module names (as kldstat -n takes them) of every module we install
module_names() {
	install_module_list | while read -r _ko; do
		basename "$_ko" .ko
	done
}

do_deinstall() {
	setup
	if [ ! -f "$MANIFEST" ] && [ ! -f "$DESTDIR$STATEDIR/configured" ] && [ ! -f "$DESTDIR$PREFIX/share/$name/installed.manifest" ]; then
		note "deinstall: nothing installed (no $MANIFEST)"
		return 0
	fi
	if [ -z "$DESTDIR" ]; then
		_ours=$(module_names)
		for _k in drm dmabuf; do
			[ -f "$MANIFEST" ] && awk -v p="/boot/modules/$_k.ko" '$1 == p' "$MANIFEST" | grep -q . && _ours="$_ours $_k"
		done
		for _k in $_ours; do
			if kldstat -q -n "$_k" 2>/dev/null; then
				die "deinstall: $_k is loaded; unload it first (or reboot)"
			fi
		done
	fi
	[ ! -f "$MANIFEST" ] || note "deinstall: removing the $(awk '$1 !~ /^@/ && $2 != "dir"' "$MANIFEST" | awk '{ print $1 }' | sort -u | wc -l | tr -d ' ') files listed in $MANIFEST"
	[ ! -f "$DESTDIR$STATEDIR/configured" ] || note "deinstall: and taking out what make configure set ($DESTDIR$STATEDIR/configured)"
	if [ -n "$DESTDIR" ] && [ "$(id -u)" != 0 ]; then
		ask "Remove them from $DESTDIR?" || die "deinstall: nothing removed"
		deinstall_manifest "$DESTDIR" user "$PREFIX"
	else
		ask "Remove them as root?" || die "deinstall: nothing removed"
		as_root sh "$repo/scripts/make.sh" _deinstall "$DESTDIR" "$PREFIX"
	fi
}

# deinstall_manifest DESTDIR [user|root [PREFIX]]: remove each manifest path that still
# holds what install wrote; a changed file is kept, reported, and left in a
# shortened manifest (exit 1).  Then the directories install created,
# deepest first, and what configure set.
deinstall_manifest() {
	_d=$1
	_mode=${2:-root}
	_pfx=${3:-/usr/local}
	if [ "$_mode" = root ] && [ -n "$_d" ]; then
		[ "$(stat -f '%u' "$_d")" = 0 ] || die "refusing DESTDIR $_d as root: not owned by root"
	fi
	_man=$_d$STATEDIR/installed.manifest
	unconfigure "$_d" "$_mode"
	migrate_manifest "$_d" "$_pfx" "$_mode" \
	    || die "deinstall: migration refused; remove the planted file or check its owner"
	[ ! -L "$_man" ] || die "refusing $_man: symbolic link"
	[ -f "$_man" ] || return 0
	safe_parents "$_d" "$STATEDIR/installed.manifest" "$_mode" || die "refusing $_man: a directory on the way is a symbolic link or not root's"
	_recorded=$(awk '$1 == "@prefix" { print $2; exit }' "$_man")
	[ -z "$_recorded" ] || _pfx=$_recorded
	_kept=$_man.kept
	: > "$_kept"
	awk '$1 !~ /^@/ && $2 != "dir" { print $1 }' "$_man" | sort -u | while read -r _f; do
		[ "$_f" = "$STATEDIR/installed.manifest" ] && continue
		if ! path_ok "$_f"; then
			note "deinstall: refusing manifest path $_f"
			continue
		fi
		if ! allowed_path "$_f" "$_pfx"; then
			note "deinstall: refusing manifest path $_f: not a file make install writes"
			continue
		fi
		if ! safe_parents "$_d" "$_f" "$_mode"; then
			note "deinstall: refusing $_d$_f: a directory on the way is a symbolic link or not root's"
			continue
		fi
		rm -f -- "$_d$_f.new"
		if [ ! -e "$_d$_f" ] && [ ! -L "$_d$_f" ]; then
			continue
		fi
		if still_ours "$_d" "$_man" "$_f"; then
			rm -f -- "$_d$_f"
		else
			note "deinstall: kept $_d$_f (changed since make install wrote it)"
			awk -v p="$_f" '$1 == p' "$_man" >> "$_kept"
		fi
	done
	_dirs=$(awk '$2 == "dir" { print $1 }' "$_man" | sort -r)
	_rc=0
	if [ -s "$_kept" ]; then
		# the kept files stay listed, with the directories, so a later
		# install or deinstall still knows them
		awk '$2 == "dir"' "$_man" >> "$_kept"
		printf '@prefix %s\n' "$_pfx" >> "$_kept"
		mv -f -- "$_kept" "$_man"
		chmod 444 "$_man"
		_rc=1
	else
		rm -f -- "$_kept" "$_man"
	fi
	printf '%s\n' "$_dirs" | while read -r _dir; do
		[ -n "$_dir" ] || continue
		path_ok "$_dir" && safe_parents "$_d" "$_dir/x" "$_mode" || continue
		rmdir -- "$_d$_dir" 2>/dev/null || note "deinstall: kept $_d$_dir (not empty)"
	done
	if [ -z "$_d" ]; then
		kldxref /boot/modules
	elif [ -d "$_d/boot/modules" ]; then
		kldxref "$_d/boot/modules" || note "kldxref $_d/boot/modules failed (DESTDIR staging)"
	fi
	[ "${_statedir_ours:-0}" = 1 ] && rmdir -- "$_d$STATEDIR" 2>/dev/null
	[ "$_rc" = 0 ] && note "deinstall: done" || note "deinstall: done, with changed files kept (listed in $_man)"
	return "$_rc"
}
