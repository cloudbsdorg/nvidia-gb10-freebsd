#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# common.sh - the machinery every step shares: the messages, the paths, the test hooks, the root method and the tool table.

die() {
	printf 'make.sh: %s\n' "$*" >&2
	exit 1
}

note() {
	printf 'make.sh: %s\n' "$*"
}

yes_set() {
	[ "${MK_YES:-0}" = 1 ] || [ "${MK_ASSUME_YES:-0}" = 1 ]
}

# ask QUESTION: return 0 when the user answers yes, or when YES=1.  Without
# a terminal and without YES=1 the answer is no.
ask() {
	if yes_set; then
		return 0
	fi
	if [ ! -t 0 ]; then
		note "$1"
		note "no terminal to ask on: refusing; rerun with YES=1 if you mean it"
		return 1
	fi
	printf '%s [y/N] ' "$1"
	read -r _ans || return 1
	case $_ans in
	y|Y|yes|YES|Yes) return 0 ;;
	esac
	return 1
}

# --- paths ----------------------------------------------------------------

# work_path: the absolute work root, resolved without creating anything.
work_path() {
	_w=${MK_WORK:-}
	[ -n "$_w" ] || _w=$repo/work
	case $_w in
	/*) ;;
	*) _w=$(pwd -P)/$_w ;;
	esac
	[ "$_w" != / ] || die "WORK must not be /"
	# an existing WORK is named by its real path, so the trees derived
	# from it (WORK/src, WORK/drm-kmod) match what fetch-trees.sh checks
	if [ -d "$_w" ]; then
		_w=$(CDPATH= cd -- "$_w" && pwd -P)
	fi
	printf '%s\n' "$_w"
}

# ensure_work: create WORK (mode 755) when it does not exist; an existing
# WORK must be this user's and not writable by group or other (it holds the
# sources the build trusts, and build and clean remove WORK/build and
# WORK/stage).  An existing directory's mode is never changed.
ensure_work() {
	if [ ! -e "$WORK" ]; then
		mkdir -p -m 755 -- "$WORK"
	fi
	[ -d "$WORK" ] && [ ! -L "$WORK" ] || die "WORK $WORK is not a directory"
	_st=$(stat -f '%u %Lp' "$WORK")
	[ "${_st%% *}" = "$(id -u)" ] || die "refusing WORK $WORK: owned by uid ${_st%% *}, not $(id -u)"
	[ $((0${_st##* } & 022)) = 0 ] || die "refusing WORK $WORK: writable by group or other (mode ${_st##* })"
	WORK=$(CDPATH= cd -- "$WORK" && pwd -P)
	mkdir -p -- "$WORK/tmp"
}

# has_newline STRING: does STRING contain a newline?  Counting the
# newlines of printf '%s' tells: a command substitution would eat a
# trailing one, and a mark such as '@' put in its place would refuse any
# path that merely has that character in it.
has_newline() {
	[ "$(printf '%s' "$1" | wc -l | tr -d ' ')" != 0 ]
}

prefix() {
	_p=${MK_PREFIX:-}
	[ -n "$_p" ] || _p=/usr/local
	case $_p in
	/*) ;;
	*) die "PREFIX must be an absolute path: $_p" ;;
	esac
	# The next steps of an install travel one command per line, and a path
	# with a newline in it would become two of them.  It is refused here,
	# before any command is built from it.
	has_newline "$_p" && die "PREFIX must not contain a newline: $(printf '%s' "$_p" | tr '\n' ' ')"
	printf '%s\n' "$_p"
}

destdir() {
	_d=${MK_DESTDIR:-}
	case $_d in
	''|/*) ;;
	*) die "DESTDIR must be an absolute path: $_d" ;;
	esac
	# The same reason as in prefix(): a newline would split a line of the
	# summary into two.
	has_newline "$_d" && die "DESTDIR must not contain a newline: $(printf '%s' "$_d" | tr '\n' ' ')"
	printf '%s\n' "$_d"
}

running_osreldate() {
	sysctl -n kern.osreldate 2>/dev/null || true
}

os_version_of() {
	tree_version "$1"
}

# tree_fits SYSDIR: the one version rule (scripts/lib.sh tree_fits_osrel;
# fetch-trees.sh uses the same function) against the running kernel.
tree_fits() {
	tree_fits_osrel "$1" "$(running_osreldate)"
}

# The kernel tree: MK_SYSDIR, else /usr/src/sys when it fits the running
# kernel, else WORK/src/sys (make install-prereqs fetches it there).
resolve_sysdir() {
	if [ -n "${MK_SYSDIR:-}" ]; then
		printf '%s\n' "$MK_SYSDIR"
	elif tree_fits /usr/src/sys && [ -d /usr/src/include ]; then
		printf '%s\n' /usr/src/sys
	else
		printf '%s\n' "$WORK/src/sys"
	fi
}

setup() {
	WORK=$(work_path)
	PREFIX=$(prefix)
	DESTDIR=$(destdir)
	SYSDIR=$(resolve_sysdir)
	BSDSRCTOP=${MK_BSDSRCTOP:-$(dirname -- "$SYSDIR")}
	DRMKMODDIR=${MK_DRMKMODDIR:-$WORK/drm-kmod}
	TREE=$WORK/build/tree
	STAGE=$WORK/stage
	LIBOBJ=$WORK/build/libnvrm-obj
	DRMOBJ=$WORK/build/drm-obj
	# The record of what linked each module: the sha256 of the artifact
	# and the absolute path of the linker that linked it.  lld_check reads
	# it, so a module is checked against the linker that produced it and
	# never against the linker the host happens to have.
	lld_provenance=$WORK/build/lld-provenance
	GB10_WORK=$WORK
	TMPDIR=$WORK/tmp
	export GB10_WORK TMPDIR SYSDIR BSDSRCTOP DRMKMODDIR
	ogkm_tag=$(awk '$1 == "ogkm_tag" { print $2 }' "$repo/SOURCES")
	tarball=$WORK/sources/$(awk '$1 == "nvidia_freebsd_url" { n = split($2, p, "/"); print p[n] }' "$repo/SOURCES")
	ogkm_dir=$WORK/sources/open-gpu-kernel-modules-$ogkm_tag
	licence_ok=$WORK/sources/nvidia-licence.accepted
	MANIFEST=$DESTDIR$STATEDIR/installed.manifest
}

# mk_hook NAME FIXED [DEST]: the value of test hook NAME (see the header), or
# FIXED when it is not set.  A set hook is refused (return 1) when this
# process runs as root, or while installing (_installing=1) with an empty
# DEST (default: DESTDIR): a hook never takes effect where it could run as
# root or write the live system.
_installing=0
# licence_run: the command named in a licence fix.  make preflight shows what
# install-prereqs needs; do_install sets it to make install, the command run.
licence_run='make install-prereqs'
# licence_settings: the settings that change where the install goes, as they
# would be typed on the command line.  Empty for a command that installs
# nothing (make install-prereqs); do_install and do_preflight fill it in.
licence_settings=
mk_hook() {
	_mh_name=$1
	eval "_mh_val=\${$_mh_name:-}"
	if [ "${GB10_TEST_HOOKS:-0}" = 1 ] && [ -n "$_mh_val" ]; then
		if [ "$(id -u)" = 0 ]; then
			echo "make.sh: refusing test hook $_mh_name: running as root" >&2
			return 1
		fi
		if [ "${_root_steps:-0}" = 1 ]; then
			echo "make.sh: refusing test hook $_mh_name: this step runs as root on the live system" >&2
			return 1
		fi
		if [ "$_installing" = 1 ] && [ -z "${3-${DESTDIR:-}}" ]; then
			echo "make.sh: refusing test hook $_mh_name: installing without a DESTDIR" >&2
			return 1
		fi
	fi
	test_hook make.sh "$_mh_name" "$2"
}

# HookOS: the operating system this run reports: the value of the
# GB10_TEST_OS hook when the test hooks are on and the hook is accepted,
# else the running system.  hookarch: the same for the architecture
# (GB10_TEST_ARCH, else uname -p).  A hook value is one word of
# [A-Za-z0-9_./-]; anything else is ignored and the running system is
# reported.  The hook is read on every call, so each call says on stderr
# that it is in use.
HookOS() {
	_ho=$(uname -s)
	if [ "${GB10_TEST_HOOKS:-0}" = 1 ]; then
		_ho=$(mk_hook GB10_TEST_OS "$_ho") || _ho=$(uname -s)
	fi
	case $_ho in
	'' | *[!A-Za-z0-9_./-]*) _ho=$(uname -s) ;;
	esac
	printf '%s' "$_ho"
}

hookarch() {
	_ha=$(uname -p 2>/dev/null || uname -m)
	if [ "${GB10_TEST_HOOKS:-0}" = 1 ]; then
		_ha=$(mk_hook GB10_TEST_ARCH "$_ha") || _ha=$(uname -p 2>/dev/null || uname -m)
	fi
	case $_ha in
	'' | *[!A-Za-z0-9_./-]*) _ha=$(uname -p 2>/dev/null || uname -m) ;;
	esac
	printf '%s' "$_ha"
}

# --- root -----------------------------------------------------------------

# root_method: how this user becomes root: root, doas (a doas.conf rule
# permits this user), sudo, su (on a terminal, for a member of wheel; su
# asks for the root password) or none.
root_method() {
	# test hook (GB10_TEST_HOOKS=1 only): pin the answer
	_rm_hook=$(mk_hook GB10_TEST_ROOT_METHOD "") || _rm_hook=
	case $_rm_hook in
	root|doas|sudo|su|none) echo "$_rm_hook"; return 0 ;;
	esac
	if [ "$(id -u)" = 0 ]; then
		echo root
	elif command -v doas >/dev/null 2>&1 && [ -r /usr/local/etc/doas.conf ] \
	    && [ "$(doas -C /usr/local/etc/doas.conf sh 2>/dev/null | cut -d ' ' -f 1)" = permit ]; then
		echo doas
	elif command -v sudo >/dev/null 2>&1; then
		echo sudo
	elif [ -t 0 ] && id -Gn | tr ' ' '\n' | grep -qx wheel; then
		echo su
	else
		echo none
	fi
}

# destdir_user_owned: 0 when DESTDIR is set and this user may write it as
# themselves: it exists and is this user's real directory, or it does not
# exist yet and the nearest existing parent is this user's.  A DESTDIR owned
# by anyone else (root's, say) needs root, whoever runs make.
destdir_user_owned() {
	[ -n "$DESTDIR" ] || return 1
	[ "$(id -u)" != 0 ] || return 1
	_du=$DESTDIR
	while [ ! -e "$_du" ] && [ ! -L "$_du" ] && [ "$_du" != / ]; do
		_du=$(dirname -- "$_du")
	done
	[ -d "$_du" ] && [ ! -L "$_du" ] || return 1
	[ "$(stat -f '%u' "$_du")" = "$(id -u)" ]
}

# as_root CMD...: run CMD as root, the way root_method names.
as_root() {
	case $(root_method) in
	root) "$@" ;;
	doas) doas "$@" ;;
	sudo) sudo "$@" ;;
	su)
		note "neither doas nor sudo is set up: asking su for the root password"
		# root's shell is sh(1) on FreeBSD 14 and later; the arguments
		# reach it as "$0" "$@", each one word, never re-split
		su root -c 'exec "$0" "$@"' "$@"
		;;
	*) die "this step needs root: set up doas or sudo for $(id -un), or run make as root" ;;
	esac
}

# --- the tool table -------------------------------------------------------

# tool_table: "command source" per line; source is a package name, or base
# for a base-system command (a stock install has it; nothing to install).
tool_table() {
	printf '%s\n' "cc base" "fetch base" "sha256 base" "tar base" "kldxref base" \
	    "mandoc base" "readelf base" "pciconf base" "git git" "gmake gmake"
}

pkgs_needed() {
	# The hook notices (accepted or refused) go to stderr as the header says.
	_pk_hook=$(mk_hook GB10_TEST_PKG_NEEDED "") || _pk_hook=
	_pk_fail=$(mk_hook GB10_TEST_PKG_FAIL "") || _pk_fail=
	if [ -n "$_pk_fail" ]; then
		printf 'pkg query failed: %s\n' "$_pk_fail" >&2
		return 1
	fi
	# The table is read first, in its own substitution, so that its failure
	# is seen: a table that cannot be read, is empty or has a line without a
	# source is a failed query, never "nothing needed".
	if ! _pk_tab=$(tool_table) || [ -z "$_pk_tab" ]; then
		printf 'pkg query failed: the tool table could not be read\n' >&2
		return 1
	fi
	_pk_list=
	while read -r _t _src; do
		if [ -z "$_t" ] || [ -z "$_src" ]; then
			printf 'pkg query failed: a tool table line has no source\n' >&2
			return 1
		fi
		[ "$_src" = base ] && continue
		command -v "$_t" >/dev/null 2>&1 || _pk_list="$_pk_list$_src
"
	done <<EOT
$_pk_tab
EOT
	[ -z "$_pk_list" ] || printf '%s' "$_pk_list"
	[ -z "$_pk_hook" ] || printf '%s\n' "$_pk_hook"
	return 0
}

# pkgs_needed_list: the packages pkgs_needed names, sorted, on one line.
# The status says whether the query worked.  On failure (status 1) stdout is
# the reason and not a list, so a caller must test the status before it uses
# stdout.  Hook notices stay on stderr: they are passed on, and never become
# part of a list or a reason.  The query is asked twice (a handful of
# command -v probes) so that stderr can be read apart from stdout.
pkgs_needed_list() {
	_pnl_rc=0
	_pnl=$(pkgs_needed 2>/dev/null) || _pnl_rc=1
	_pnl_err=$(pkgs_needed 2>&1 >/dev/null) || :
	printf '%s\n' "$_pnl_err" | grep 'test hook' >&2 || :
	if [ "$_pnl_rc" = 1 ]; then
		_pnl=$(printf '%s\n' "$_pnl_err" | grep -v 'test hook' | awk 'NF' | paste -sd ' ' -) || :
		[ -n "$_pnl" ] || _pnl='the query failed'
		printf '%s\n' "$_pnl"
		return 1
	fi
	printf '%s\n' "$_pnl" | awk 'NF' | sort -u | paste -sd ' ' -
}

# One failure, one blocker: the name, reason and fix of "pkg could not say
# which packages are missing" are written here and nowhere else.
pkg_blocker_name=packages
pkg_blocker_fix="fix pkg (pkg bootstrap), then run again"
pkg_blocker_reason() {
	printf 'could not ask pkg which packages are missing: %s' "$1"
}
