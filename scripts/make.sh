#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# make.sh - the logic behind the root Makefile (skill
# project-makefile-contract).  The Makefile passes its switches as MK_*
# variables and one target name; this script does the work in sh(1), so the
# Makefile stays portable between bmake and GNU make.  It is written for any
# user on a stock FreeBSD arm64 or amd64 install: nothing on the machine is
# assumed beyond the base system.
#
# Usage: sh scripts/make.sh TARGET
#   preflight [--json] [--purpose NAME]
#                    report what is missing (--json or MK_JSON=1: the JSON
#                    contract, schema/make-preflight-2.schema.json); exit 1
#                    when something is missing.  Each NVIDIA display device
#                    also gets a support verdict (nvidia.ko attaches to
#                    GA10x (RTX 30) and later only); a card below that is
#                    reported, never counted as missing
#   install-prereqs  install the missing packages (pkg), fetch the NVIDIA
#                    sources (showing the NVIDIA licence first), the FreeBSD
#                    source tree of the running kernel and drm-kmod
#   configure        show the boot configuration change (loader.conf and
#                    rc.conf), back the files up, ask, apply
#   build            build every module, drm.ko and dmabuf.ko when no other
#                    drm.ko is installed, libnvrm and nvrm-info; every
#                    module must be one LLD linked, and the build refuses
#                    one it cannot prove that of
#   test             run the repository unit tests; a test that skips says
#                    so, and one that exits 77 without saying so fails
#   install          block before writing when a prerequisite cannot be fixed;
#                    otherwise ask once, up front, for everything that runs as
#                    root (YES=1 answers; no terminal and no YES=1 is a
#                    blocker), then install prerequisites, build if needed,
#                    stage, then install; English, JSON=1 or JSONL=1 output.
#                    Outcome: installed, blocked, or interrupted (a signal
#                    during the install step: exit 1, and the rollback result
#                    is stated, never assumed)
#   deinstall        remove exactly what install wrote and what configure set
#   test-install     the stock-install end-to-end run (tests/install-e2e)
#   clean            remove WORK/build and WORK/stage (keeps the downloads)
#
# Environment (set by the Makefile; all optional):
#   MK_WORK       downloads and build; default <repo>/work
#   MK_PREFIX     user-space install root; default /usr/local
#   MK_DESTDIR    staging root for install, configure and deinstall
#   MK_SYSDIR MK_BSDSRCTOP MK_DRMKMODDIR   trees to use instead of the
#                 detected or fetched ones
#   MK_YES MK_ASSUME_YES   1: do not ask (never accepts a licence)
#   MK_ACCEPT_NVIDIA_LICENSE  1: accept NVIDIA's driver licence
#   MK_ACCEPT_ALL_LICENSES    1: accept every licence the install meets
#   MK_JSON       1: preflight or install prints one JSON summary object
#   MK_JSONL      1: install prints one JSON object per event, then a summary;
#                 with MK_JSON=1 as well, JSONL wins and one line on stderr
#                 says JSON=1 is ignored
#   MK_PURPOSE    the Makefile REPO_PURPOSE, echoed by preflight
#
# Kernel modules install to $DESTDIR/boot/modules, everything else under
# $DESTDIR$PREFIX.  install records every file it wrote (path, mode, owner,
# sha256) and every directory it created in
# $DESTDIR/var/db/nvidia-gb10-freebsd/installed.manifest; deinstall removes
# those and nothing else.  Nothing uses /tmp.
#
# Test hooks.  Each one needs GB10_TEST_HOOKS=1 and is refused (nothing in
# use, a message on stderr) when the effective uid is 0, while installing
# when there is no DESTDIR, and always in the package step (install-prereqs),
# which runs as root on the live system whatever DESTDIR says: there
# GB10_TEST_PKG_NEEDED stops the run.  A hook value is one word of
# [A-Za-z0-9_./-].  An accepted hook says so on stderr, and so does a refused
# one (pkgs_needed_list passes those notices on; they are never part of a
# package list or a failure reason).  Only the tests set them:
#   GB10_TEST_OS            the operating system the run reports, instead of
#                           the one uname -s names
#   GB10_TEST_ARCH          the architecture the run reports, instead of the
#                           one uname -p names
#   GB10_TEST_ROOT_METHOD   root, doas, sudo, su or none: the root method
#   GB10_TEST_PKG_NEEDED    a package name added to the packages to install
#   GB10_TEST_PKG_FAIL      one word: the package query fails with that reason
#   GB10_TEST_INSTALL       the program that writes each file, instead of
#                           /usr/bin/install
#   GB10_TEST_KLDXREF       the program run instead of /usr/sbin/kldxref
#   GB10_TEST_LN            the program that writes a staged link, instead of
#                           /bin/ln
#   GB10_TEST_MKTEMP        the program that names a temporary neighbour,
#                           instead of /usr/bin/mktemp
#   GB10_TEST_PCICONF       the program that lists the PCI devices (the GB10
#                           probe and preflight), instead of /usr/sbin/pciconf
#   GB10_TEST_SYSCTL        the program preflight runs instead of sysctl to ask
#                           a loaded nvidia.ko about its GPUs
#   GB10_TEST_MACHINE_ARCH  the machine architecture (amd64, aarch64) preflight
#                           uses for the GSP image check, instead of uname -p
#
# Exit status: 0 done, 1 failed or something is missing, 2 usage.

set -eu

# Base tools first: /usr/local/bin may hold GNU ld, which links a .ko that
# builds but does not load (skill freebsd-kmod-base-toolchain).
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/sbin:/usr/local/bin
LC_ALL=C
LD=/usr/bin/ld
OBJCOPY=/usr/bin/objcopy
export PATH LC_ALL LD OBJCOPY

repo=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)
name=nvidia-gb10-freebsd
# lib.sh holds the version rule fetch-trees.sh uses too (tree_version,
# tree_fits_osrel); sourcing it only defines functions
. "$repo/scripts/lib.sh"
STATEDIR=/var/db/$name

# The JSON contract of make preflight: schema/make-preflight-2.schema.json.
# The version of the document is published three ways, so no consumer has to
# parse the string: the string, and the two integers.  Keep the three in
# step with the schema file (tests/preflight_support_test.sh checks that).
PREFLIGHT_SCHEMA_VERSION=2.0
PREFLIGHT_SCHEMA_MAJOR=2
PREFLIGHT_SCHEMA_MINOR=0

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

# --- preflight ------------------------------------------------------------

# Items are kept as lines "name|state|reason|fix" in $items.
items=
add_item() {
	items="$items$1|$2|$3|$4
"
}

# esc_bytes MODE: stdin in, stdout out, one byte at a time (od(1) hands awk(1)
# every byte as hex, so no byte value is special and no placeholder byte
# exists).  This is the only byte decoder and the only escape table.  A byte
# of 0x80 or more is never touched: valid UTF-8 stays as it is.
#   MODE json  backslash, quote, and every control character 0x00-0x1f and
#              0x7f as a JSON escape (\n \r \t \b \f, or \u00XX).
#   MODE blk   backslash as \\, "|" as \p, newline as \n, carriage return as
#              \r, "$" as \$, "`" as \`, every other control character
#              0x00-0x1f and 0x7f as \xHH.  A dollar sign and a backtick
#              are escaped as well: a record holds data the user typed (a
#              PREFIX), and no shell that reads a record may expand it.
#   MODE unblk the inverse of blk: any byte round-trips.
# The escapes the two encodings share (92 10 13) are written once, below.
esc_bytes() {
	LC_ALL=C od -An -v -tx1 | LC_ALL=C awk -v mode="$1" '
	function hv(c) { return index("0123456789abcdef", tolower(c)) - 1 }
	BEGIN {
		# the table: byte code and the letter after the backslash; the
		# first three are shared by json and blk
		ncode = split("92 10 13", code, " "); split("\\ n r", letter, " ")
		if (mode == "json") {
			split("34 9 8 12", xcode, " "); split("\" t b f", xletter, " ")
		} else {
			# the pipe, the dollar sign and the backtick: a record
			# that carries one of them raw would be split by the
			# reader, or expanded by any shell that reads it
			split("124 36 96", xcode, " ")
			split("p", xletter, " ")
			xletter[2] = "$"
			xletter[3] = "`"
		}
		for (k = 1; k in xcode; k++) { ncode++; code[ncode] = xcode[k]; letter[ncode] = xletter[k] }
		for (k = 1; k <= ncode; k++) { enc[code[k]] = letter[k]; dec[letter[k]] = code[k] }
		st = 0
	}
	{
		for (i = 1; i <= NF; i++) {
			h = $i
			n = hv(substr(h, 1, 1)) * 16 + hv(substr(h, 2, 1))
			if (mode == "unblk") {
				if (st == 0) {
					if (n == 92) st = 1
					else printf "%c", n
				} else if (st == 1) {
					st = 0
					c = sprintf("%c", n)
					if (c == "x") st = 2
					else if (c in dec) printf "%c", dec[c]
					else printf "%c", n
				} else if (st == 2) {
					hi = hv(sprintf("%c", n)); st = 3
				} else {
					printf "%c", hi * 16 + hv(sprintf("%c", n))
					st = 0
				}
			} else if (n in enc) printf "\\%s", enc[n]
			else if (n < 32 || n == 127) {
				if (mode == "json") printf "\\u00%s", h
				else printf "\\x%s", h
			} else printf "%c", n
		}
	}'
}

json_str() {
	printf '%s' "$1" | esc_bytes json
}

# nvidia_devices: one line "selector vendor device class" per NVIDIA display
# device pciconf(8) reports (vendor 0x10de, class 0x03); never a guessed
# device node.  Fails when pciconf itself fails.
nvidia_devices() {
	_pci=$("$_pciconf" -l 2>/dev/null) || return 1
	printf '%s\n' "$_pci" | awk '
		{
			sel = $1; sub(/:$/, "", sel); v = ""; d = ""; c = ""
			for (i = 2; i <= NF; i++) {
				if ($i ~ /^vendor=/) v = substr($i, 8)
				else if ($i ~ /^device=/) d = substr($i, 8)
				else if ($i ~ /^class=/) c = substr($i, 7)
			}
			if (v == "0x10de" && c ~ /^0x03/) print sel, v, d, c
		}'
}

# --- GPU support verdicts (Track #2457) ----------------------------------
#
# nvidia.ko attaches to GA10x (RTX 30) and later only.  preflight
# says, for each NVIDIA display device, whether the driver will take it.
# When nvidia.ko is loaded the kernel decides (what it attached, what it
# refused: hw.nvidia.flagged); otherwise the chip name pciconf -lv gives is
# looked up in the table of driver/core/archfloor/nv_arch_floor.h, which this
# reads with awk: the values live in that one file and nowhere else.  Missing
# the GPU is never a missing item: the build needs none.

arch_floor_header() {
	printf '%s\n' "$repo/driver/core/archfloor/nv_arch_floor.h"
}

# arch_floor_table CHIP MACHINE: with no chip, the architecture table of the
# header, one record per line:
#   floor <value> <name> <label>
#   arch  <value> <name> <chip key>
#   fw    <architecture> <implementation> <chip> <image> <machines>
# and with a chip the verdict for it: "state|architecture|reason".
# This is the one program that reads the header: a value is 0x and one or two
# hexadecimal digits, the numbers are compared as numbers, and anything
# malformed prints nothing and fails.  Every caller then fails closed: no
# verdict at all, and no floor.
arch_floor_table() {
	[ -r "$(arch_floor_header)" ] || return 1
	awk -v chip="${1:-}" -v machine="${2:-}" '
	function hexnum(s,   i, c, v, d) {
		if (s !~ /^0x[0-9a-fA-F]{1,2}$/) return -1
		d = 0
		for (i = 3; i <= length(s); i++) {
			c = tolower(substr(s, i, 1))
			# the value of the digit: a number, not a difference of
			# two strings (awk reads a non-numeric string as 0, so
			# "b" - "a" is 0 and every digit from b to f would be
			# read as ten)
			v = index("0123456789abcdef", c) - 1
			if (v < 0) return -1
			d = d * 16 + v
		}
		return d
	}
	function quoted(s) {
		if (match(s, /"[^"]*"/) == 0) return ""
		return substr(s, RSTART + 1, RLENGTH - 2)
	}
	function unquoted(s) {
		if (s !~ /^"[^"]*"$/) return ""
		return substr(s, 2, length(s) - 2)
	}
	function bad(what) {
		printf "the architecture table is malformed: %s\n", what > "/dev/stderr"
		malformed = 1
	}
	function machine_in(list, m,   n, f, i) {
		n = split(list, f, "[ \t]+")
		for (i = 1; i <= n; i++)
			if (f[i] == m) return 1
		return 0
	}
	function chip_matches(c, row,   rest) {
		if (substr(c, 1, length(row)) != row) return 0
		rest = substr(c, length(row) + 1, 1)
		return (rest !~ /^[0-9]$/)
	}
	$1 == "#define" && $2 == "NV_ARCH_FLOOR_MIN_ARCHITECTURE" {
		fv = hexnum($3)
		if (fv < 0) {
			bad("the floor value")
		} else {
			floor = fv
		}
		havefloor = 1
	}
	$1 == "#define" && $2 == "NV_ARCH_FLOOR_MIN_ARCHITECTURE_NAME" {
		fname = quoted($0)
		if (fname == "") bad("the floor name")
	}
	$1 == "#define" && $2 == "NV_ARCH_FLOOR_MIN_ARCHITECTURE_LABEL" {
		flabel = quoted($0)
		if (flabel == "") bad("the floor label")
	}
	$1 == "#define" && $2 == "NV_ARCH_FLOOR_ARCH_COUNT" {
		acount = $3 + 0
		if (acount < 1) bad("the number of architecture rows")
	}
	$1 == "#define" && $2 == "NV_ARCH_FLOOR_FIRMWARE_COUNT" {
		fwcount = $3 + 0
		if (fwcount < 0) bad("the number of firmware rows")
	}
	# A comment says what a row is; it is not a row.
	/^[ \t]*\*/ { next }
	# A macro definition names the row macro; it is not a row either.
	/^#define/ { next }
	# A line that starts with the row macro is a row, indented or not: a
	# row that is not indented, one with a space after the macro name and
	# one whose fields are wrong are all rows the reader did not
	# understand, and the reader says so instead of dropping the row and
	# answering about a table it did not read.  A line that only has the
	# letters ROW inside (a word, a name, a comment) is not a row; a row
	# whose macro name is misspelt is not seen here and is caught by the
	# count of rows the header declares.
	/^[ \t]*ROW[ \t]*\(/ {
		line = $0
		if (line !~ /^[ \t]+ROW\(/) {
			bad("a row that is not an indented row")
			next
		}
		sub(/^[ \t]+ROW\(/, "", line)
		if (match(line, /\)/) == 0) {
			bad("a row without a closing parenthesis")
			next
		}
		line = substr(line, 1, RSTART - 1)
		n = split(line, a, ",[ \t]*")
		if (n == 3) {
			v = hexnum(a[1]); nm = unquoted(a[2]); pre = unquoted(a[3])
			if (v < 0 || nm == "" || pre == "") {
				bad("an architecture row")
				next
			}
			narch++
			archval[narch] = v; archname[narch] = nm; archpre[narch] = pre
			for (j = 1; j < narch; j++)
				if (archpre[j] == pre) {
					bad("two architecture rows with the chip key " pre)
					next
				}
		} else if (n == 5) {
			av = hexnum(a[1]); iv = hexnum(a[2])
			ch = unquoted(a[3]); im = unquoted(a[4]); mac = unquoted(a[5])
			if (av < 0 || iv < 0 || ch == "" || im == "" || mac == "") {
				bad("a firmware row")
				next
			}
			nfw++
			fwarch[nfw] = av; fwimpl[nfw] = iv; fwchip[nfw] = ch
			fwimage[nfw] = im; fwmach[nfw] = mac
		} else {
			bad("a row with the wrong number of fields")
		}
	}
	END {
		if (malformed) exit 1
		if (!havefloor || floor < 0 || fname == "" || flabel == "") {
			bad("the floor, its name or its label")
			exit 1
		}
		if (narch == 0) {
			bad("no architecture row")
			exit 1
		}
		# The number of rows has to be the number the header declares: a
		# row the reader did not understand fails the read instead of
		# making the table shorter.
		if (narch != acount) {
			bad("the number of architecture rows is " narch ", the header declares " acount)
			exit 1
		}
		if (nfw != fwcount) {
			bad("the number of firmware rows is " nfw ", the header declares " fwcount)
			exit 1
		}
		if (chip == "") {
			printf "floor %d %s %s\n", floor, fname, flabel
			for (i = 1; i <= narch; i++)
				printf "arch %d %s %s\n", archval[i], archname[i], archpre[i]
			for (i = 1; i <= nfw; i++)
				printf "fw %d %d %s %s %s\n", fwarch[i], fwimpl[i], fwchip[i], \
			    fwimage[i], fwmach[i]
			exit 0
		}
		if (chip !~ /^[A-Z][A-Z][0-9][0-9]/) {
			print "unknown||no chip name in the PCI device name; nvidia.ko decides when it probes"
			exit 0
		}
		# The chip key is the first four characters of the chip name
		# (GM10, GM20, GV11, ...): the key tells the families apart,
		# which the two-letter prefix cannot.
		p = substr(chip, 1, 4); best = -1; an = ""
		for (i = 1; i <= narch; i++)
			if (archpre[i] == p && archval[i] > best) {
				best = archval[i]; an = archname[i]
			}
		if (best < 0) {
			print "unknown||unknown chip " chip "; nvidia.ko decides when it probes"
			exit 0
		}
		# Every name in the table is a chip family; the value column
		# carries the name of the row the chip belongs to.
		if (best < floor) {
			print "below-floor|" an "|" chip " belongs to the " an \
			    " chip family; this driver supports " flabel " and later"
			exit 0
		}
		for (j = 1; j <= nfw; j++)
			if (chip_matches(chip, fwchip[j]) && !machine_in(fwmach[j], machine)) {
				print "no-firmware|" an "|" chip " belongs to the " \
				    an " chip family and needs the " fwimage[j] \
				    " firmware; only the " fwmach[j] " build carries it"
				exit 0
			}
		print "supported|" an "|" chip " belongs to the " an " chip family"
		exit 0
	}
	' "$(arch_floor_header)"
}

# floor_from_header: "value|name" of the floor the header declares; fails when
# the header cannot be read or does not declare one.
floor_from_header() {
	_t=$(arch_floor_table) || return 1
	_f=$(printf '%s\n' "$_t" | awk '$1 == "floor" { print $2 "|" $3; exit }')
	[ -n "$_f" ] || return 1
	printf '%s\n' "$_f"
}

# arch_floor_families: the chip family names the header's table has, one per
# line.  The header is the one source of the names.
arch_floor_families() {
	_t=$(arch_floor_table) || return 1
	printf '%s\n' "$_t" | awk '$1 == "arch" { print $3 }'
}

# chip_family_name NAME: NAME as a chip family of the header's table.  Prints
# nothing when NAME is not one of them.
#
# A nvidia.ko older than this build answers hw.nvidia.min_architecture_name
# with the marketing name of the generation ("Ampere").  The names this build
# publishes are chip families, so a document that carried the old name would
# be a document its own schema rejects.  The old names that name exactly one
# chip family are translated here; the ones that name two ("Volta" was GV10x
# or GV11x, "Maxwell" GM10x or GM20x, "Blackwell" GB10x or GB20x) are
# refused: the name is left out rather than guessed.
chip_family_name() {
	_n=$1
	[ -n "$_n" ] || return 0
	for _f in $(arch_floor_families); do
		if [ "$_f" = "$_n" ]; then
			printf '%s\n' "$_n"
			return 0
		fi
	done
	case $_n in
	Ampere) printf 'GA10x\n' ;;
	Turing) printf 'TU10x\n' ;;
	Pascal) printf 'GP10x\n' ;;
	Ada) printf 'AD10x\n' ;;
	Hopper) printf 'GH100\n' ;;
	*) return 0 ;;
	esac
}

# pci_vendors_support CHIP MACHINE: "state|architecture|reason" from the chip
# name (first word of the pciconf device name, for example TU104) and the
# header's tables.  A GSP image this build lacks is no-firmware.
pci_vendors_support() {
	if ! _t=$(arch_floor_table "$1" "$2"); then
		printf 'unknown||the architecture table is unreadable; nvidia.ko decides when it probes\n'
		return 0
	fi
	printf '%s\n' "$_t"
}

# sel_location SELECTOR: the PCI location of a pciconf selector such as
# vgapci1@pci0:13:0:0: the part after the @, in the decimal form pciconf
# prints.  Prints nothing for any other shape.
sel_location() {
	printf '%s\n' "$1" | awk '
	{
		s = $0; if (!sub(/^[^@]*@/, "", s)) exit
		if (s !~ /^pci[0-9]+:[0-9]+:[0-9]+:[0-9]+$/) exit
		print s
	}'
}

# sel_chip SELECTOR PCICONF-LV-OUTPUT: the first word of the device name pciconf
# -lv gives that selector (GB206 for 'GB206 [GeForce RTX 5060 Ti]'); nothing
# when there is none.
sel_chip() {
	printf '%s\n' "$2" | awk -v sel="$1:" -v q="'" '
	/^[^ \t]/ { inblk = ($1 == sel); next }
	inblk && /^[ \t]+device[ \t]*=/ {
		s = substr($0, index($0, q) + 1); s = substr(s, 1, index(s, q) - 1)
		split(s, w, " "); print w[1]; exit
	}'
}

# kernel_support VGAPCI LOCATION KERNEL-DEV KERNEL-REFUSED KERNEL-REFUSED-COUNT:
# "state|reason" from what nvidia.ko says about this device, which it decides
# itself.  KERNEL-DEV is "sysctl dev.nvidia" output (the attached nvidia
# children), KERNEL-REFUSED the text of hw.nvidia.flagged, and
# KERNEL-REFUSED-COUNT the value of hw.nvidia.flagged_count.
# The line of hw.nvidia.flagged is "<pciconf selector> <parent name>
# <device id> <keyword> <message>": the keyword is the fourth field, and it
# is the only thing this build accepts; anything else is "unknown" with the
# kernel's own message as the reason.
kernel_support() {
	# The verdict of the floor comes first: a GPU the floor refuses is in
	# hw.nvidia.flagged whether or not the refusal was enforced (while
	# hw.nvidia.enforce_floor is 0 the driver reports it and lets the
	# device attach), and a GPU the floor refuses is not a supported GPU
	# even when it attached.
	if [ -n "$2" ]; then
		_ks_ref=$(printf '%s\n' "$4" | awk -v loc="$2" '
		$1 == loc && NF >= 5 {
			m = $0; sub(/^[^ ]+ [^ ]+ [^ ]+ [^ ]+ /, "", m)
			print $4 "|" m; exit
		}')
		if [ -n "$_ks_ref" ]; then
			case ${_ks_ref%%|*} in
			below-floor|no-firmware|unknown|not-responding|unreadable)
				printf '%s\n' "$_ks_ref"
				;;
			*)
				printf 'unknown|%s\n' "${_ks_ref#*|}"
				;;
			esac
			return 0
		fi
	fi
	_ks_att=$(printf '%s\n' "$3" | awk -v v="$1" '
	$1 ~ /^dev\.nvidia\.[0-9]+\.%parent:$/ && $2 == v { print "yes"; exit }')
	if [ "$_ks_att" = yes ]; then
		printf 'supported|nvidia.ko attached to it\n'
		return 0
	fi
	# The kernel refused more GPUs than it lists: it says so, and the
	# number is the size of the list (NV_ARCH_FLOOR_MAX_REFUSED).
	_ks_lines=$(printf '%s\n' "$4" | grep -c . || true)
	case $5 in
	''|*[!0-9]*) ;;
	*)
		if [ "$5" -gt "$_ks_lines" ]; then
			printf 'unknown|nvidia.ko refused more GPUs than hw.nvidia.flagged lists (16); see dmesg for %s: nvidia:\n' "$1"
			return 0
		fi
		;;
	esac
	printf 'unknown|nvidia.ko has neither attached nor refused it; see dmesg | grep %s\n' "$1"
}

# gpu_support_text STATE: the verdict of a device, without the reason: the
# reason goes on the line under it.
gpu_support_text() {
	case $1 in
	supported) printf 'present, supported' ;;
	below-floor) printf 'present, below the supported floor' ;;
	no-firmware) printf 'present, cannot attach' ;;
	not-responding|unreadable) printf 'present, not attaching' ;;
	*) printf 'present, support unknown' ;;
	esac
}

# foreign_drm DESTDIR: 0 when DESTDIR/boot/modules/drm.ko exists and our
# manifest does not list it (someone else's drm-kmod is installed).
foreign_drm() {
	[ -f "$1/boot/modules/drm.ko" ] || return 1
	[ -f "$1$STATEDIR/installed.manifest" ] && awk '$1 == "/boot/modules/drm.ko"' "$1$STATEDIR/installed.manifest" | grep -q . && return 1
	return 0
}

# mcfg_is_altra: yes, no or unknown.  The ACPI MCFG table names an Ampere
# Altra (OEM ID Ampere, OEM table ID starting with Altra: the rule the
# driver and the kernel patches use).  Reading it needs /dev/mem, so a
# normal user gets unknown.
mcfg_is_altra() {
	_t=$(acpidump -t 2>/dev/null) || { echo unknown; return 0; }
	printf '%s\n' "$_t" | awk '
		/MCFG: Length/ { m = 1; next }
		m && /OEM ID=/ { id = $0; sub(/.*OEM ID=/, "", id) }
		m && /OEM Table ID=/ { t = $0; sub(/.*OEM Table ID=/, "", t); m = 0 }
		END { if (id ~ /^Ampere/ && t ~ /^Altra/) print "yes"; else print "no" }'
}

# kernel_patch_items: the kernel changes in kernel-patches/ (users apply
# them; make install never patches or rebuilds a kernel).  They are
# reported as warn: the build and install work without them.
#   hw.platform.quirks           the platform quirk registry (the first patch)
#   machdep.align_fixup          the arm64 kernel alignment fixup (Altra)
#   the Altra PCIe ECAM quirk    Altra only
kernel_patch_items() {
	_kp="see kernel-patches/README.md"
	[ "$(uname -p 2>/dev/null)" = aarch64 ] || return 0
	_altra=$(mcfg_is_altra)
	if sysctl -n hw.platform.quirks >/dev/null 2>&1; then
		add_item "kernel:platform-quirks" ok "hw.platform.quirks present" ""
	elif [ "$_altra" = no ]; then
		add_item "kernel:platform-quirks" ok "not needed: the ACPI MCFG table names no Ampere Altra" ""
	else
		add_item "kernel:platform-quirks" warn "no hw.platform.quirks; the platform quirk registry is needed on an Ampere Altra (MCFG says altra=$_altra)" "$_kp"
	fi
	if sysctl -n machdep.align_fixup >/dev/null 2>&1; then
		add_item "kernel:align-fixup" ok "machdep.align_fixup present" ""
	elif [ "$_altra" = no ]; then
		add_item "kernel:align-fixup" ok "not needed: the ACPI MCFG table names no Ampere Altra" ""
	else
		add_item "kernel:align-fixup" warn "no machdep.align_fixup; needed on an Ampere Altra (MCFG says altra=$_altra)" "$_kp"
	fi
	case $_altra in
	yes) add_item "kernel:altra" warn "an Ampere Altra (ACPI MCFG): it needs the platform quirk kernel patches (PCIe ECAM reads, forced device mappings, alignment fixup)" "$_kp" ;;
	no) add_item "kernel:altra" ok "not an Ampere Altra (ACPI MCFG)" "" ;;
	*) add_item "kernel:altra" warn "cannot read the ACPI MCFG table as $(id -un), so it is not known whether this is an Ampere Altra; an Altra needs the platform quirk patches" "$_kp; check with: doas acpidump -t | grep -A 8 MCFG" ;;
	esac
}

# gpu_support_rows: fill $_devrows, one line per NVIDIA display device,
# "selector|vendor|device|class|state|architecture|source|reason" (the reason
# escaped as blk_esc does), and $_minarch ("value|name|source").  Nothing here
# can fail preflight: a device nobody can classify is "unknown".
gpu_support_rows() {
	_devrows=
	_minarch=
	_k_on=0
	_nvmin=$("$_sysctl" -n hw.nvidia.min_architecture 2>/dev/null) || _nvmin=
	case $_nvmin in
	''|*[!0-9]*) ;;
	*) _k_on=1 ;;
	esac
	if [ "$_k_on" = 1 ]; then
		_nvname=$("$_sysctl" -n hw.nvidia.min_architecture_name 2>/dev/null) || _nvname=
		# a kernel older than this build answers with the marketing
		# name of the generation: the document must carry a chip
		# family, so the name is translated (chip_family_name) and
		# an ambiguous one is left out.
		_nvfamily=$(chip_family_name "$_nvname")
		_minarch="$_nvmin|$_nvfamily|kernel"
		_k_dev=$("$_sysctl" dev.nvidia 2>/dev/null) || _k_dev=
		# hw.nvidia.flagged; a kernel older than this build calls it refused
		_k_ref=$("$_sysctl" -n hw.nvidia.flagged 2>/dev/null) ||
		    _k_ref=$("$_sysctl" -n hw.nvidia.refused 2>/dev/null) || _k_ref=
		_k_count=$("$_sysctl" -n hw.nvidia.flagged_count 2>/dev/null) ||
		    _k_count=$("$_sysctl" -n hw.nvidia.refused_count 2>/dev/null) || _k_count=
	elif _fl=$(floor_from_header); then
		_minarch="$_fl|header"
	fi
	[ -n "$_devs" ] || return 0
	_pcv=$("$_pciconf" -lv 2>/dev/null) || _pcv=
	while read -r _sel _v _d _c; do
		[ -n "$_sel" ] || continue
		_loc=$(sel_location "$_sel")
		_chip=$(sel_chip "$_sel" "$_pcv")
		_ps=$(pci_vendors_support "$_chip" "$_machine") || _ps='unknown||no verdict'
		_parch=${_ps#*|}
		_parch=${_parch%%|*}
		if [ "$_k_on" = 1 ]; then
			_ksp=$(kernel_support "${_sel%%@*}" "$_loc" "$_k_dev" "$_k_ref" "$_k_count")
			_st=${_ksp%%|*}
			_rs=${_ksp#*|}
			_src=kernel
		else
			_st=${_ps%%|*}
			_rs=${_ps#*|*|}
			_src=pci_vendors
		fi
		_devrows="$_devrows$_sel|$_v|$_d|$_c|$_st|$_parch|$_src|$(blk_esc "$_rs")
"
	done <<EOF
$_devs
EOF
}

collect_preflight() {
	setup
	items=
	_pciconf=$(mk_hook GB10_TEST_PCICONF pciconf) || _pciconf=pciconf
	_sysctl=$(mk_hook GB10_TEST_SYSCTL sysctl) || _sysctl=sysctl
	_os=$(HookOS)
	_arch=$(hookarch)
	_machine=$(mk_hook GB10_TEST_MACHINE_ARCH "$_arch") || _machine=$_arch
	_run=$(running_osreldate)
	if [ "$_os" = FreeBSD ] && { [ "$_arch" = aarch64 ] || [ "$_arch" = amd64 ]; }; then
		add_item platform ok "FreeBSD $(uname -r) $_arch" ""
	else
		add_item platform missing "$_os $_arch: this repository builds the FreeBSD driver for aarch64 and amd64" "run this on FreeBSD aarch64 or amd64"
	fi
	if ! _tt=$(tool_table) || [ -z "$_tt" ]; then
		add_item tools missing "the tool table could not be read" "fix scripts/make.sh: tool_table must name the tools this install needs"
		_tt=
	fi
	while read -r _t _src; do
		[ -n "$_t" ] || continue
		if command -v "$_t" >/dev/null 2>&1; then
			add_item "tool:$_t" ok "$(command -v "$_t")" ""
		elif [ "$_src" = base ]; then
			add_item "tool:$_t" missing "not on PATH: part of the FreeBSD base system" "reinstall the base system component that holds $_t"
		else
			add_item "tool:$_t" missing "not on PATH" "make install-prereqs (pkg $_src)"
		fi
	done <<EOF
$_tt
EOF
	if /usr/bin/ld --version 2>/dev/null | grep -q LLD; then
		add_item "tool:ld" ok "/usr/bin/ld is LLD" ""
	else
		add_item "tool:ld" missing "/usr/bin/ld is not LLD: a module linked by GNU ld does not load" "restore the base system linker (/usr/bin/ld from the base toolchain)"
	fi
	if [ -f "$tarball" ] && [ -d "$ogkm_dir" ]; then
		add_item sources ok "$WORK/sources" ""
	else
		add_item sources missing "NVIDIA sources not fetched into $WORK/sources" "make install-prereqs"
	fi
	if licence_current; then
		add_item licence ok "NVIDIA driver licence $(sed -n 2p "$licence_ok")" ""
	elif [ -f "$licence_ok" ] && [ -f "$tarball" ]; then
		# The acceptance on record is for another licence text: it is not
		# an acceptance of the licence now required, so the install stays
		# blocked.  The reason names both: the licence now required and
		# the one the record names.
		_lnow=$(licence_text_hash) || _lnow=
		_lold=$(sed -n 1p "$licence_ok" 2>/dev/null || true)
		add_item licence missing "the NVIDIA driver licence in the tarball changed since it was accepted; the licence now required is $(licence_identity "$_lnow"); the acceptance on record is for sha256:$_lold$(licence_alternatives)" "$(licence_fix)"
	elif [ -n "$(licence_setting)" ]; then
		add_item licence warn "NVIDIA driver licence: $(licence_setting) is set; $licence_run records the acceptance" "$licence_run$licence_settings $(licence_setting)"
	else
		add_item licence missing "NVIDIA's terms ask you to read and accept the driver licence before install; YES=1 alone does not accept it$(licence_alternatives)" "$(licence_fix)"
	fi
	_have=$(os_version_of "$SYSDIR")
	if tree_fits "$SYSDIR"; then
		add_item sysdir ok "$SYSDIR (__FreeBSD_version $_have, kernel $_run)" ""
	elif [ -n "$_have" ]; then
		add_item sysdir missing "$SYSDIR is __FreeBSD_version $_have, the running kernel is $_run" "make install-prereqs, or SYSDIR= a tree of the running kernel"
	else
		add_item sysdir missing "no kernel sources at $SYSDIR" "make install-prereqs"
	fi
	if [ -d "$BSDSRCTOP/include" ] && [ -d "$BSDSRCTOP/sys" ]; then
		add_item bsdsrctop ok "$BSDSRCTOP" ""
	else
		add_item bsdsrctop missing "no FreeBSD source top (include/ and sys/) at $BSDSRCTOP" "make install-prereqs, or BSDSRCTOP="
	fi
	if [ -f "$DRMKMODDIR/linuxkpi_version.mk" ]; then
		add_item drmkmoddir ok "$DRMKMODDIR" ""
	else
		add_item drmkmoddir missing "no drm-kmod sources at $DRMKMODDIR" "make install-prereqs, or DRMKMODDIR= the tree of the installed drm.ko"
	fi
	if foreign_drm "$DESTDIR"; then
		add_item drm.ko ok "$DESTDIR/boot/modules/drm.ko is installed by someone else: nvidia-drm builds against DRMKMODDIR, which must be its source" ""
	elif [ "$_arch" = amd64 ]; then
		add_item drm.ko missing "no drm.ko in $DESTDIR/boot/modules: on amd64 the DRM module comes from FreeBSD's drm-kmod packages, not from this repository" "pkg install drm-kmod (FreeBSD's drm-kmod packages provide drm.ko and dmabuf.ko)"
	else
		add_item drm.ko ok "make install installs drm.ko and dmabuf.ko built from $DRMKMODDIR (FreeBSD's drm-kmod packages are amd64-only)" ""
	fi
	kernel_patch_items
	# A failed package query is a missing item whatever the root method.
	_pkq_failed=0
	if ! _rootpk=$(pkgs_needed_list); then
		add_item "$pkg_blocker_name" missing "$(pkg_blocker_reason "$_rootpk")" "$pkg_blocker_fix"
		_pkq_failed=1
		_rootpk=
	fi
	_rm=$(root_method)
	case $_rm in
	none)
		# Packages (and the pkg bootstrap) always install as root, whoever
		# owns DESTDIR: a missing root method is then a blocker up front.
		_root_fix="pkg install doas, then a permit line for $(id -un) in /usr/local/etc/doas.conf"
		if [ "$_pkq_failed" = 1 ]; then
			: # the packages item above already says why
		elif [ -n "$_rootpk" ] && [ "$(id -u)" != 0 ]; then
			add_item root missing "packages must be installed as root ($_rootpk), and there is no doas rule or sudo for $(id -un)" "$_root_fix"
		elif destdir_user_owned; then
			add_item root ok "no root helper needed for a user-owned DESTDIR install" ""
		elif [ -n "$DESTDIR" ]; then
			add_item root missing "DESTDIR $DESTDIR is not owned by $(id -un): installing there needs root, and there is no doas rule or sudo for $(id -un)" "$_root_fix, or use a DESTDIR you own"
		else
			add_item root missing "no doas rule or sudo for $(id -un), and su needs a terminal and membership of wheel" "$_root_fix"
		fi
		;;
	su) add_item root ok "su (asks for the root password)" "" ;;
	*) add_item root ok "$_rm" "" ;;
	esac
	# pciconf failing is "could not look", never "no device"; it is
	# reported, and it does not fail preflight (the build needs no GPU)
	_pcierr=0
	_devs=$(nvidia_devices) || _pcierr=1
	gpu_support_rows
	if [ "$_pcierr" = 1 ]; then
		_device="device check unavailable"
	elif [ -n "$_devs" ]; then
		_device="NVIDIA device present"
	else
		_device="no NVIDIA device"
	fi
	_missing=$(printf '%s' "$items" | awk -F'|' '$2 == "missing"' | wc -l | tr -d ' ')
}

# render_preflight renders only what collect_preflight found.  Keeping collection
# separate lets make install inspect the same items without printing a second,
# incompatible report in its JSON and JSONL modes.
render_preflight() {
	if [ "${MK_JSON:-0}" = 1 ]; then
		printf '{\n  "schema_version": "%s", "schema_major": %s, "schema_minor": %s,\n  "tool": "preflight",\n' \
		    "$PREFLIGHT_SCHEMA_VERSION" "$PREFLIGHT_SCHEMA_MAJOR" "$PREFLIGHT_SCHEMA_MINOR"
		printf '  "purpose": "%s",\n' "$(json_str "${MK_PURPOSE:-application}")"
		printf '  "metadata": {"os": "%s", "arch": "%s", "release": "%s", "osreldate": "%s", "work": "%s"},\n' \
		    "$(json_str "$_os")" "$(json_str "$_arch")" "$(json_str "$(uname -r)")" "$(json_str "$_run")" "$(json_str "$WORK")"
		printf '  "status": ['
		_i=0
		printf '%s' "$items" | while IFS='|' read -r _n _s _r _f; do
			[ "$_i" = 0 ] || printf ','
			printf '\n    {"index": %s, "name": "%s", "state": "%s", "available": %s, "reason": "%s", "fix": "%s"}' \
			    "$_i" "$(json_str "$_n")" "$_s" "$([ "$_s" = ok ] && echo true || echo false)" \
			    "$(json_str "$_r")" "$(json_str "$_f")"
			_i=$((_i + 1))
		done
		printf '\n  ],\n  "items": ['
		_i=0
		printf '%s' "$_devrows" | while IFS='|' read -r _sel _v _d _c _st _ar _src _rs; do
			[ -n "$_sel" ] || continue
			[ "$_i" = 0 ] || printf ','
			if [ -n "$_ar" ]; then _arj="\"$(json_str "$_ar")\""; else _arj=null; fi
			printf '\n    {"index": %s, "selector": "%s", "vendor": "%s", "device": "%s", "class": "%s", "support": {"state": "%s", "architecture": %s, "source": "%s", "reason": "%s"}}' \
			    "$_i" "$(json_str "$_sel")" "$_v" "$_d" "$_c" "$_st" "$_arj" "$_src" \
			    "$(json_str "$(blk_unesc "$_rs")")"
			_i=$((_i + 1))
		done
		printf '\n  ],\n'
		if [ -n "$_minarch" ]; then
			IFS='|' read -r _mv _mn _ms <<EOF
$_minarch
EOF
			if [ -n "$_mn" ]; then
				_mnj="\"$(json_str "$_mn")\""
			else
				_mnj=null
			fi
			printf '  "min_architecture": {"value": %s, "name": %s, "source": "%s"},\n' \
			    "$_mv" "$_mnj" "$_ms"
		else
			printf '  "min_architecture": {"value": null, "name": null, "source": "unavailable"},\n'
		fi
		printf '  "device": "%s",\n  "missing": %s\n}\n' "$_device" "$_missing"
	else
		printf 'preflight: purpose=%s os=%s arch=%s work=%s\n' "${MK_PURPOSE:-application}" "$_os" "$_arch" "$WORK"
		printf '%s' "$items" | while IFS='|' read -r _n _s _r _f; do
			if [ "$_s" = ok ]; then
				printf 'ok    %s: %s\n' "$_n" "$_r"
			elif [ "$_s" = warn ]; then
				printf 'warn  %s: %s%s\n' "$_n" "$_r" "${_f:+ ($_f)}"
			else
				printf 'miss  %s: %s%s\n' "$_n" "$_r" "${_f:+ (fix: $_f)}"
			fi
		done
		if [ -n "$_devrows" ]; then
			printf '%s' "$_devrows" | while IFS='|' read -r _sel _v _d _c _st _ar _src _rs; do
				[ -n "$_sel" ] || continue
				printf 'gpu   %s %s %s %s: %s\n' "$_sel" "$_v" "$_d" "$_c" \
				    "$(gpu_support_text "$_st")"
				printf '      %s\n' "$(blk_unesc "$_rs")"
			done
		fi
		if [ "$_pcierr" = 1 ]; then
			printf 'gpu   %s: pciconf -l failed (the build and install need no GPU)\n' "$_device"
		else
			printf 'gpu   %s (the build and install need no GPU)\n' "$_device"
		fi
		printf 'preflight: %s missing\n' "$_missing"
	fi
	[ "$_missing" = 0 ]
}

do_preflight() {
	# The licence fix of this view names install-prereqs, but it keeps the
	# settings that change where the install goes, like every other fix.
	licence_settings=$(install_settings)
	collect_preflight
	render_preflight
}

# --- install-prereqs ------------------------------------------------------

# licence_explain: why we ask, and how to answer without a terminal.
licence_explain() {
	cat <<EOF
make.sh: NVIDIA's driver licence must be accepted before this install uses NVIDIA's
make.sh: files (the GSP firmware and the driver sources come from NVIDIA's driver
make.sh: tarball).  NVIDIA's terms ask everyone who installs the driver to read and
make.sh: agree to them first, so we cannot accept them for you, and YES=1 alone does
make.sh: not do it.  The licence is in $1
make.sh: To accept it:
make.sh:   on a terminal: run make install-prereqs without YES=1 and answer the question;
make.sh:   or add ACCEPT_NVIDIA_LICENSE=1 (this licence only), for example
make.sh:     make install-prereqs YES=1 ACCEPT_NVIDIA_LICENSE=1
make.sh:   or add ACCEPT_ALL_LICENSES=1: you accept every licence this install meets
make.sh:   (today the NVIDIA driver licence is the only one) and it never asks.
EOF
}

licence_setting() {
	if [ "${MK_ACCEPT_ALL_LICENSES:-0}" = 1 ]; then
		echo ACCEPT_ALL_LICENSES=1
	elif [ "${MK_ACCEPT_NVIDIA_LICENSE:-0}" = 1 ]; then
		echo ACCEPT_NVIDIA_LICENSE=1
	fi
}

# install_settings: the settings the user gave that change where the install
# goes, as they would be typed on the command line, shell-quoted so the line
# can be pasted.  A PREFIX of /usr/local is the default: it changes nothing,
# so it is left out.
install_settings() {
	_is=
	if [ -n "${MK_DESTDIR:-}" ]; then
		_is="$_is DESTDIR=$(sh_quote "$MK_DESTDIR")"
	fi
	if [ -n "${MK_PREFIX:-}" ] && [ "$MK_PREFIX" != /usr/local ]; then
		_is="$_is PREFIX=$(sh_quote "$MK_PREFIX")"
	fi
	printf '%s' "$_is"
}

# licence_fix: the fix for a licence that is not accepted: one command, the
# one the user ran with the accept setting and the settings that change
# where the install goes, so the line the user pastes is the one they ran.
# The other ways to accept the licence are prose (licence_alternatives), not
# part of the command: the fix is a command that can be pasted as it stands.
# The command accepts the licence the blocker named: the one in the tarball
# now, which the blocker names with its hash (licence_identity).  It never
# accepts an older licence: the acceptance it records is the one for the
# licence now required, never the one an older record carried (show_licence).
licence_fix() {
	printf '%s%s ACCEPT_NVIDIA_LICENSE=1' "$licence_run" "$licence_settings"
}

# licence_alternatives: the other ways to accept the licence, as prose for
# the reason of the licence item: accept every licence this install meets,
# or read the licence and answer the question on a terminal.  Both name the
# command the user ran with the settings that change where the install goes,
# so following one installs where the install was going to install.
licence_alternatives() {
	printf '; to accept every licence instead run %s ACCEPT_ALL_LICENSES=1, or run %s on a terminal and answer the licence question' \
	    "$licence_run$licence_settings" "$licence_run$licence_settings"
}

# licence_name: the name of NVIDIA's driver licence.  A licence is named by
# its name and by the hash of its text (licence_identity): the text is the
# version of the licence, so a new text is a new licence.
licence_name() {
	printf '%s\n' "NVIDIA driver licence"
}

# licence_text_hash: the sha256 of the licence text in the tarball now, or
# nothing when there is no tarball yet.  It is the version of the licence
# text: a new tarball can bring a new text, which is a new licence.
licence_text_hash() {
	[ -f "$tarball" ] || return 1
	_lth=$(basename "$tarball" .tar.xz)
	tar -xOf "$tarball" "$_lth/doc/license.txt" 2>/dev/null | sha256 -q
}

# licence_identity HASH: the identity of a licence: its name and the hash of
# its text.  Two licences are the same licence only when both parts are the
# same, so an acceptance of another text is never carried over to this one.
# Without a hash the name is all there is to say.
licence_identity() {
	if [ -n "$1" ]; then
		printf '%s sha256:%s' "$(licence_name)" "$1"
	else
		printf '%s' "$(licence_name)"
	fi
}

# licence_current: 0 when the recorded acceptance is for the licence in
# the tarball now in WORK/sources (a new tarball brings a new licence text,
# which must be accepted again).  The record names the licence it accepted
# by the hash of its text, so a record for another text is not an acceptance
# of this one.
licence_current() {
	[ -f "$licence_ok" ] && [ -f "$tarball" ] || return 1
	_now=$(licence_text_hash) || return 1
	[ "$(sed -n 1p "$licence_ok")" = "$_now" ]
}

# show_licence: NVIDIA's driver licence (doc/license.txt of the fetched
# tarball) must be accepted before the build uses NVIDIA's files (skill
# firmware-shipping-policy: the GSP firmware is fetched, not shipped, and
# the licence asks to be read and agreed first).  Accepted by
# ACCEPT_NVIDIA_LICENSE=1 or ACCEPT_ALL_LICENSES=1, or by answering on a
# terminal after it is shown; YES=1 alone never accepts it.  The acceptance
# is recorded with the licence's sha256, so a changed licence asks again.
show_licence() {
	_lic=$WORK/sources/nvidia-license.txt
	_top=$(basename "$tarball" .tar.xz)
	tar -xOf "$tarball" "$_top/doc/license.txt" > "$_lic.new" || die "cannot read $_top/doc/license.txt from $tarball"
	mv -f -- "$_lic.new" "$_lic"
	_sum=$(sha256 -q "$_lic")
	if [ -f "$licence_ok" ] && [ "$(sed -n 1p "$licence_ok")" = "$_sum" ]; then
		note "NVIDIA driver licence: accepted earlier ($_lic)"
		return 0
	fi
	# The acceptance on record, when there is one, is for another licence
	# text: it is never carried over to this one, and the note says which
	# licence the record named and which one is required now.
	_old=$(sed -n 1p "$licence_ok" 2>/dev/null || true)
	_set=$(licence_setting)
	if [ -n "$_set" ]; then
		# The record names the licence it accepted: the hash of its text
		# and, with it, the identity of the licence.
		printf '%s\n%s\n%s\n' "$_sum" "accepted by $_set" "$(licence_identity "$_sum")" > "$licence_ok"
		if [ -n "$_old" ]; then
			note "NVIDIA driver licence ($_lic) accepted by $_set; the acceptance on record was for sha256:$_old, and the licence now required is $(licence_identity "$_sum")"
		else
			note "NVIDIA driver licence ($_lic) accepted by $_set"
		fi
		return 0
	fi
	if yes_set || [ ! -t 0 ]; then
		licence_explain "$_lic" >&2
		die "stopped: the NVIDIA driver licence is not accepted yet; the licence now required is $(licence_identity "$_sum")"
	fi
	# The explanation and the question go to the terminal itself: the
	# standard streams of a make install phase are captured in a log the
	# user would not see until the phase ended.  install_run_phase hands
	# over the real standard output (fd 3) and standard error (fd 4).
	_lic_answer=
	if [ -t 3 ]; then
		licence_ask_terminal "$_lic" >&3
	elif [ -t 4 ]; then
		licence_ask_terminal "$_lic" >&4
	elif ( : > /dev/tty ) 2>/dev/null; then
		licence_ask_terminal "$_lic" > /dev/tty
	else
		licence_ask_terminal "$_lic"
	fi
	case $_lic_answer in
	y|Y|yes|YES|Yes) ;;
	*)
		licence_explain "$_lic" >&2
		die "the NVIDIA driver licence was not accepted; nothing NVIDIA ships is used; the licence now required is $(licence_identity "$_sum")"
		;;
	esac
	# The record names the licence it accepted, like the setting does.
	printf '%s\n%s\n%s\n' "$_sum" "accepted on a terminal by $(id -un)" "$(licence_identity "$_sum")" > "$licence_ok"
	return 0
}

# licence_ask_terminal LICENCE: show why we ask, the licence, and the question
# on this function's standard output (the caller points it at the terminal);
# the answer is left in _lic_answer.  It runs in the calling shell.
licence_ask_terminal() {
	licence_explain "$1"
	printf 'Press Enter to read the licence.' && read -r _x
	${PAGER:-more} "$1" || true
	printf 'Do you accept the NVIDIA driver licence? [yes/no] '
	read -r _lic_answer || _lic_answer=
}

do_install_prereqs() {
	_auto=${1:-}
	setup
	# The package step runs as root on the live system, whatever DESTDIR is:
	# no test hook takes effect here, and the one that names a package stops
	# the run before anything is asked or installed.
	if [ "${GB10_TEST_HOOKS:-0}" = 1 ] && [ -n "${GB10_TEST_PKG_NEEDED:-}" ]; then
		die "refusing test hook GB10_TEST_PKG_NEEDED: the package step runs as root on the live system"
	fi
	_root_steps=1
	ensure_work
	_need=$(pkgs_needed_list) || die "$(pkg_blocker_reason "$_need")"
	if [ -n "$_need" ]; then
		note "packages to install: $_need"
		# The one-command install has already asked for the installation by
		# being invoked.  Its automatic package step never accepts a licence;
		# show_licence below still requires its own explicit answer.
		if [ "$_auto" != auto ]; then
			ask "Install these packages with pkg(8) as root?" || die "packages not installed: $_need"
		fi
		if [ ! -x /usr/local/sbin/pkg ]; then
			note "pkg(8) is not bootstrapped yet: bootstrapping it first"
			as_root env ASSUME_ALWAYS_YES=yes /usr/sbin/pkg bootstrap -f
		fi
		# shellcheck disable=SC2086
		as_root env ASSUME_ALWAYS_YES=yes /usr/local/sbin/pkg install -y $_need
	else
		note "packages: all present"
	fi
	sh "$repo/scripts/fetch-sources.sh" "$WORK/sources"
	show_licence
	sh "$repo/scripts/fetch-trees.sh" --work "$WORK" --sysdir "$SYSDIR" --drmkmoddir "$DRMKMODDIR"
	if [ ! -d "$BSDSRCTOP/include" ]; then
		die "no FreeBSD source top at $BSDSRCTOP (include/ is missing): set BSDSRCTOP= to the tree SYSDIR lives in"
	fi
	note "install-prereqs: done; next: make install"
}

# --- configure ------------------------------------------------------------

# kv_get FILE KEY, kv_set FILE KEY VALUE, kv_unset FILE KEY: KEY="VALUE"
# lines in loader.conf(5) and rc.conf(5) syntax.  sysrc(8) refuses the
# dotted loader tunables, so both files are edited here: the new file is
# written next to the old one and moved into place.
kv_get() {
	[ -f "$1" ] || return 0
	awk -v k="$2" '
		index($0, k "=") == 1 { v = substr($0, length(k) + 2); sub(/[[:space:]]*#.*$/, "", v); gsub(/^"|"$/, "", v) }
		END { if (v != "") print v }' "$1"
}

kv_set() {
	awk -v k="$2" -v v="$3" '
		index($0, k "=") == 1 { if (!done) print k "=\"" v "\""; done = 1; next }
		{ print }
		END { if (!done) print k "=\"" v "\"" }' "$1" > "$1.new"
	chmod "$(stat -f '%Lp' "$1")" "$1.new"
	mv -f -- "$1.new" "$1"
}

kv_unset() {
	awk -v k="$2" 'index($0, k "=") != 1' "$1" > "$1.new"
	chmod "$(stat -f '%Lp' "$1")" "$1.new"
	mv -f -- "$1.new" "$1"
}

# The boot configuration: GSP firmware on in loader.conf (the open RM core
# runs the GPU through GSP), and nvidia_gb10_autoload in rc.conf, which the
# installed devd rule reads before it loads nvidia-drm when an NVIDIA
# display device appears.
#
# On arm64 the module of ours goes in as well: gb10smmu.ko has to answer
# the GPU's translation requests before the nvidia driver opens the
# device, and the mode it needs is required, so the loader configuration
# has to carry both.  It comes first: the loader loads the modules of the
# file in the order of the file, and the nvidia driver is loaded later, by
# devd.  The module is only loaded on a machine that has the GB10 GPU: it
# has nothing to program without it.  The same machine is offered the
# 4 MiB system-memory page size (the driver's own default is PAGE_SIZE on
# every card): it is the GB10's, so only a machine that has the GB10 is
# configured for it.
config_lines() {
	for _pl in $PLATFORMS; do ${_pl}_platform_loader; done
	printf '%s\n' "/boot/loader.conf hw.nvidia.registry.EnableGpuFirmware 1" \
	    "/etc/rc.conf nvidia_gb10_autoload YES"
}

do_configure() {
	setup
	_changes=
	_cl=$(config_lines)
	while read -r _f _k _v; do
		_cur=$(kv_get "$DESTDIR$_f" "$_k")
		[ "$_cur" = "$_v" ] && continue
		_changes="$_changes$_f $_k $_v
"
		printf 'proposed: %s: %s="%s" (now: %s)\n' "$DESTDIR$_f" "$_k" "$_v" "${_cur:-unset}"
	done <<EOF
$_cl
EOF
	if [ -z "$_changes" ]; then
		note "configure: nothing to configure (every setting is already in place)"
		return 0
	fi
	note "each file is backed up next to itself (.bak-<UTC time>) before the change"
	if [ -n "$DESTDIR" ] && [ "$(id -u)" != 0 ]; then
		ask "Apply these changes in $DESTDIR?" || die "configure: nothing changed"
		apply_config "$DESTDIR" user
	else
		ask "Apply these changes as root?" || die "configure: nothing changed"
		as_root sh "$repo/scripts/make.sh" _configure "$DESTDIR"
	fi
}

# apply_config DESTDIR [user]: back up, then set each config line with
# kv_set, and record in STATEDIR/configured what was set, so deinstall can
# put the file back exactly:
#   FILE KEY OLD-VALUE|unset new|old BACKUP|- SHA256-AFTER
# As root, every directory on the way to FILE must be a real root-owned
# directory (safe_parents), like the install's.
apply_config() {
	_d=$1
	_mode=${2:-root}
	[ "$_mode" = user ] || [ -z "$_d" ] || [ "$(stat -f '%u' "$_d")" = 0 ] || die "refusing DESTDIR $_d as root: not owned by root"
	_stamp=$(date -u +%Y%m%dT%H%M%SZ)
	[ -d "$_d$(dirname "$STATEDIR")" ] || die "configure: no directory $_d$(dirname "$STATEDIR")"
	safe_parents "$_d" "$STATEDIR/configured" "$_mode" || die "configure: refusing $_d$STATEDIR: a directory on the way is a symbolic link or not root's"
	if [ ! -d "$_d$STATEDIR" ]; then
		mkdir -p -- "$_d$STATEDIR"
		# configure made it: deinstall removes it when it is empty
		: > "$_d$STATEDIR/.made-by-configure"
	fi
	_cl=$(config_lines)
	while read -r _f _k _v; do
		_cur=$(kv_get "$_d$_f" "$_k")
		[ "$_cur" = "$_v" ] && continue
		[ -d "$(dirname -- "$_d$_f")" ] || die "configure: no directory $(dirname -- "$_d$_f")"
		safe_parents "$_d" "$_f" "$_mode" || die "configure: refusing $_d$_f: a directory on the way is a symbolic link or not root's"
		[ ! -L "$_d$_f" ] || die "configure: refusing $_d$_f: symbolic link"
		if [ -f "$_d$_f" ]; then
			_new=old
			_bak=$_f.bak-$_stamp
			cp -p -- "$_d$_f" "$_d$_bak"
		else
			_new=new
			_bak=-
			: > "$_d$_f"
		fi
		kv_set "$_d$_f" "$_k" "$_v"
		printf '%s %s %s %s %s %s\n' "$_f" "$_k" "${_cur:-unset}" "$_new" "$_bak" "$(sha256 -q "$_d$_f")" >> "$_d$STATEDIR/configured"
		note "configure: $_d$_f: $_k=\"$_v\" (backup ${_bak#-})"
	done <<EOF
$_cl
EOF
}

# unconfigure DESTDIR [user]: put back what configure changed.  When the
# file is still exactly what configure left (same sha256), the backup is
# moved back (or a file configure created is removed): the file is then
# byte for byte what it was.  When someone changed it since, only the key
# is put back (an unset key removed, an earlier value restored) and the
# backup is kept and reported.  The record and an empty STATEDIR that
# configure made go too.
unconfigure() {
	_d=$1
	_mode=${2:-root}
	[ -f "$_d$STATEDIR/configured" ] || return 0
	[ ! -L "$_d$STATEDIR/configured" ] || die "refusing $_d$STATEDIR/configured: symbolic link"
	# newest change first, so two changes to one file unwind in order
	_rec=$(sed -n '1!G;h;$p' "$_d$STATEDIR/configured")
	while read -r _f _k _old _new _bak _sum; do
		case $_f in
		/boot/loader.conf|/etc/rc.conf) ;;
		*) continue ;;
		esac
		case $_bak in
		-|"$_f".bak-[0-9]*Z) ;;
		*) continue ;;
		esac
		safe_parents "$_d" "$_f" "$_mode" || { note "deinstall: refusing $_d$_f: a directory on the way is a symbolic link or not root's"; continue; }
		[ -f "$_d$_f" ] && [ ! -L "$_d$_f" ] || continue
		_reason="changed since make configure"
		_backup_note=
		[ "$_bak" = - ] || _backup_note="; backup kept: $_d$_bak"
		if [ -n "$_sum" ] && [ "$(sha256 -q "$_d$_f")" = "$_sum" ]; then
			if [ "$_new" = new ]; then
				rm -f -- "$_d$_f"
				note "deinstall: removed $_d$_f (make configure created it)"
				continue
			elif [ -f "$_d$_bak" ] && [ ! -L "$_d$_bak" ]; then
				mv -f -- "$_d$_bak" "$_d$_f"
				note "deinstall: $_d$_f restored from $_d$_bak"
				continue
			fi
			_reason="unchanged, but backup $_d$_bak is missing or unsafe"
			_backup_note=
		fi
		if [ "$_old" = unset ]; then
			kv_unset "$_d$_f" "$_k"
		else
			kv_set "$_d$_f" "$_k" "$_old"
		fi
		note "deinstall: $_d$_f $_reason: only $_k put back (to $_old)$_backup_note"
	done <<EOF
$_rec
EOF
	rm -f -- "$_d$STATEDIR/configured"
	if [ -f "$_d$STATEDIR/.made-by-configure" ]; then
		rm -f -- "$_d$STATEDIR/.made-by-configure"
		# deinstall_manifest removes it once the manifest is gone too
		_statedir_ours=1
		rmdir -- "$_d$STATEDIR" 2>/dev/null || true
	fi
}

# --- build ----------------------------------------------------------------

LOGDIR=
step() {
	_label=$1
	shift
	_log=$LOGDIR/$_label.log
	note "build: $_label"
	_rc=0
	"$@" > "$_log" 2>&1 || _rc=$?
	[ "$_rc" = 0 ] && return 0
	tail -n 20 "$_log" >&2
	die "build step $_label failed (rc $_rc); log $_log"
}

# Modules: "label|tree path" in load order.  The build loop, the install
# list and the checks all read this one table.
module_table() {
	printf '%s\n' "firmware|firmware/gsp_ga10x/nvidia_gsp_ga10x_fw.ko" \
	    "nvidia|nvidia/nvidia.ko" "nvidia-modeset|nvidia-modeset/nvidia-modeset.ko" \
	    "nvidia-drm|nvidia-drm/nvidia-drm.ko" "nvidia-linux|nvidia-linux/nvidia_linux.ko" \
	    "nvidia-modeset-linux|nvidia-modeset-linux/nvidia_modeset_linux.ko"
}

module_list() {
	module_table | cut -d '|' -f 2
}

# The platforms this repository knows.  A platform is a directory under
# driver/platform/<vendor>/<product>/ with a platform.sh that defines the
# hooks <name>_platform_loader, _modules, _build, _built and _stage (see
# the one of the GB10); this is the only place make.sh names a platform,
# and a new platform adds one register_platform line here.
PLATFORMS=
register_platform() {	# register_platform NAME DIR-OF-PLATFORM.SH
	. "$repo/$2/platform.sh"
	PLATFORMS="$PLATFORMS $1"
}
register_platform gb10 driver/platform/nvidia/gb10

# Every module this repository installs, by the path it is installed at:
# the ones out of the NVIDIA tree, ours (gb10smmu.ko, arm64 only), and the
# DRM modules of ours (drm.ko and dmabuf.ko) when no other drm.ko is
# installed.  The install list, the staged file list, the manifest and the
# deinstall all read this one list.
install_module_list() {
	module_list | sed 's|.*/|/boot/modules/|'
	if drm_wanted; then
		printf '%s\n' "/boot/modules/drm.ko" "/boot/modules/dmabuf.ko"
	fi
	for _pl in $PLATFORMS; do ${_pl}_platform_modules; done
}

# drm_wanted: build and install our drm.ko and dmabuf.ko unless someone
# else's drm.ko is installed.  On amd64 we never build them: FreeBSD's
# drm-kmod packages provide the DRM module there.
drm_wanted() {
	drm_buildable || return 1
	! foreign_drm "${DESTDIR:-}"
}

# drm_buildable: does this architecture build our DRM modules?  The answer
# is the architecture alone.  Whether another drm.ko sits in the
# destination is known at install time and can differ from the build
# (a build for one DESTDIR, an install into another), so the build does
# not ask: it builds the modules wherever they are ours to build, and
# drm_wanted decides at install time whether they are installed.
drm_buildable() {
	[ "$(hookarch)" != amd64 ]
}

# lld_fix: the fix for a module the linker check refuses.  Every refusal
# names it: "not linked by LLD" on its own is a dead end, and the person
# who reads it has to know what to do next.
lld_fix() {
	printf '%s' "rebuild the module with the base toolchain: put /usr/bin ahead of /usr/local/bin in PATH (the base ld.lld is required) and run make build again"
}

# lld_linker: the absolute path of the linker this build links modules
# with, when that linker is LLD.  The base kernel build links a module
# with "ld" from PATH, so that is what is resolved, and the path is made
# absolute: the record below then names the linker that ran, not the one
# PATH happened to name.  A linker that does not report LLD is refused: a
# module linked by GNU ld does not load on FreeBSD 16.  The reason goes to
# stderr and the path to stdout, so a caller can say what was wrong.
lld_linker() {
	_llk=$(command -v ld 2>/dev/null || true)
	if [ -z "$_llk" ]; then
		printf '%s\n' "ld is not on PATH" >&2
		return 1
	fi
	case $_llk in
	/*) ;;
	*)
		printf '%s\n' "the linker $_llk is not an absolute path" >&2
		return 1
		;;
	esac
	if ! "$_llk" --version 2>/dev/null | head -n 1 | grep -q LLD; then
		printf '%s\n' "$_llk is not LLD: put /usr/bin ahead of /usr/local/bin in PATH (the base ld.lld is required) and run make build again" >&2
		return 1
	fi
	printf '%s\n' "$_llk"
}

# lld_record FILE: record that the linker this build links with linked
# FILE.  One line per artifact: the sha256 of the artifact and the
# absolute path of the linker that linked it.  The record is what ties an
# artifact to the linker that produced it, so a check never has to guess
# from the host what linked one file, and an artifact that this build did
# not link has no record.
#
# The linker is the one the build pinned before it linked anything (see
# do_build): the record names the linker that ran, not the one that happens
# to be on PATH when the record is written.
lld_record() {
	_lr_f=$1
	[ -n "${lld_provenance:-}" ] || die "the build has nowhere to record what linked $_lr_f"
	_lr_l=${lld_linker_path:-}
	[ -n "$_lr_l" ] || die "the build did not pin a linker for the module link: the linker has to be resolved before anything is linked (put /usr/bin ahead of /usr/local/bin in PATH, the base ld.lld is required) and run make build again"
	_lr_h=$(sha256 -q "$_lr_f") || die "cannot read $_lr_f"
	printf '%s %s\n' "$_lr_h" "$_lr_l" >> "$lld_provenance"
}

# lld_elf_kind ARCH: the readelf -h kind of a module built for ARCH.  The
# ELF type of a kernel module differs by architecture: amd64 modules are
# relocatable objects (ET_REL), arm64 modules are shared objects (ET_DYN; the
# stock /boot/kernel/zfs.ko on arm64 is one).  Any other architecture keeps
# the relocatable kind, as before.
lld_elf_kind() {
	_lek_rel='Relocatable file'
	_lek_dyn='Shared object file'
	case $1 in
	amd64 | x86_64) printf '%s' "$_lek_rel" ;;
	aarch64 | arm64) printf '%s' "$_lek_dyn" ;;
	*) printf '%s' "$_lek_rel" ;;
	esac
}

# lld_check FILE [ARCH]: fail the build unless FILE is a module LLD linked.
# FILE must be a readable ELF module of the kind ARCH uses (default: the
# build's architecture, lld_elf_kind) and its .comment must not name another
# linker.  The proof that LLD linked it is either the linker's own
# "Linker: LLD" line in the .comment, or the build's record: a record that
# covers this exact file (its sha256) and names a linker that is still there
# and still reports LLD.
#
# A file that cannot be read, or that is not an ELF module of the kind the
# architecture uses, is refused: an unreadable or truncated file is not a
# module.  Every refusal names the fix (lld_fix) and, when the comment names
# another linker, names that linker too: the message the user reads is an
# action, not a dead end.
lld_check() {
	_lck_f=$1
	_lck_a=${2:-$(hookarch)}
	if [ ! -f "$_lck_f" ] || [ ! -r "$_lck_f" ]; then
		die "$_lck_f cannot be read: a module that cannot be read is not a module. $(lld_fix)"
	fi
	_lck_k=$(lld_elf_kind "$_lck_a")
	if ! readelf -h "$_lck_f" 2>/dev/null | grep -q "$_lck_k"; then
		die "$_lck_f is not an ELF module: readelf does not read it as a $_lck_k, which is what a $_lck_a module is. $(lld_fix)"
	fi
	_lck_c=$(readelf -p .comment "$_lck_f" 2>/dev/null || true)
	# The comment names the linker that did it when it names one at all:
	# the refusal says which linker it was, not only that it was not LLD.
	_lck_other=$(printf '%s\n' "$_lck_c" | grep -i -m1 'GNU ld\|GNU gold\|gold\|mold\|ld\.bfd\|BFD' 2>/dev/null | sed 's/^[[:space:]]*//' || true)
	if [ -n "$_lck_other" ]; then
		die "$_lck_f was not linked by LLD: its comment names another linker ($_lck_other). $(lld_fix)"
	fi
	# LLD writes "Linker: LLD <version>" into the .comment of what it links
	# (Mark's call, #2375: the stock arm64 modules and gb10smmu.ko carry no
	# build record).  The check guards against an accidental GNU ld link,
	# not against a forged file: a comment that names another linker is
	# refused above.
	if printf '%s\n' "$_lck_c" | grep -q 'Linker: LLD'; then
		return 0
	fi
	# The comment does not name the linker, so the build's record is the
	# evidence, and it is tied to this exact file.
	if [ -z "${lld_provenance:-}" ] || [ ! -f "$lld_provenance" ]; then
		die "$_lck_f was not linked by LLD: the build recorded no linker for it. $(lld_fix)"
	fi
	_lck_h=$(sha256 -q "$_lck_f") || die "cannot read $_lck_f"
	_lck_l=$(awk -v h="$_lck_h" '$1 == h { print $2; exit }' "$lld_provenance" 2>/dev/null || true)
	if [ -z "$_lck_l" ]; then
		die "$_lck_f was not linked by LLD: the build recorded no linker for it. $(lld_fix)"
	fi
	if [ ! -x "$_lck_l" ]; then
		die "$_lck_f was not linked by LLD: the recorded linker $_lck_l is not there. $(lld_fix)"
	fi
	if ! "$_lck_l" --version 2>/dev/null | head -n 1 | grep -q LLD; then
		die "$_lck_f was not linked by LLD: the recorded linker $_lck_l does not report LLD. $(lld_fix)"
	fi
	return 0
}

do_build() {
	setup
	ensure_work
	LOGDIR=$WORK/logs/make-build
	rm -rf -- "$LOGDIR"
	mkdir -p -- "$LOGDIR"
	# The linker every module is linked with: resolved once, before
	# anything is linked, and passed to every link below (LD=).  The
	# record the build writes names this linker, so the check can say
	# which linker linked a file instead of reading the host's linker
	# after the fact.
	lld_linker_path=$(lld_linker) \
	    || die "the module link needs LLD: put /usr/bin ahead of /usr/local/bin in PATH (the base ld.lld is required) and run make build again"
	export LD="$lld_linker_path"
	[ -f "$tarball" ] && [ -d "$ogkm_dir" ] || sh "$repo/scripts/fetch-sources.sh" "$WORK/sources"
	licence_current || die "the NVIDIA driver licence in $tarball has not been accepted: the licence now required is $(licence_identity "$(licence_text_hash || true)"): run make install-prereqs ACCEPT_NVIDIA_LICENSE=1 (or on a terminal)"
	tree_fits "$SYSDIR" || die "no kernel sources of the running kernel at $SYSDIR ($(os_version_of "$SYSDIR"), kernel $(running_osreldate)): run make install-prereqs"
	[ -d "$BSDSRCTOP/include" ] || die "no FreeBSD source top at $BSDSRCTOP: run make install-prereqs"
	[ -f "$DRMKMODDIR/linuxkpi_version.mk" ] || die "no drm-kmod sources at $DRMKMODDIR: run make install-prereqs"
	# Every build starts from an empty build directory: with an RM core
	# object left from an earlier build, shim pass 1 would link and the
	# exit-3 check below would mean nothing.
	rm -rf -- "$WORK/build"
	mkdir -p -- "$WORK/build"
	step prepare-tree sh "$repo/scripts/prepare-tree.sh"
	_mt=$(module_table)
	while IFS='|' read -r _label _ko; do
		case $_label in
		firmware)
			step firmware sh "$repo/scripts/build-firmware.sh"
			;;
		nvidia)
			step rmcore sh "$repo/scripts/build-rmcore.sh"
			# Pass 1 compiles the OS layer.  On aarch64 it must fail
			# at the link with exit 3 (no aarch64 RM core linked yet:
			# NVIDIA's prebuilt nv-kernel.o is an x86-64 object).  On
			# amd64 that prebuilt object is an amd64 object, so the
			# link may succeed (exit 0); that is only a compile check.
			# build-stubs.sh and the second shim pass below must run
			# either way, so the finished nvidia.ko is linked against
			# the open core (nv-kernel-gb10.o) and not left on the
			# prebuilt blob.
			_shim_arch=$(hookarch)
			if [ "$_shim_arch" = amd64 ]; then
				_shim_want='0 or 3'
			else
				_shim_want='3'
			fi
			note "build: shim pass 1 (expected exit $_shim_want)"
			_rc=0
			sh "$repo/scripts/build-shim.sh" > "$LOGDIR/shim-pass1.log" 2>&1 || _rc=$?
			# exit 3 is the aarch64 result and is allowed everywhere;
			# exit 0 is allowed on amd64 only.
			_shim_ok=0
			case $_shim_arch:$_rc in
			amd64:0 | *:3) _shim_ok=1 ;;
			esac
			[ "$_shim_ok" = 1 ] || { tail -n 20 "$LOGDIR/shim-pass1.log" >&2; die "shim pass 1 exited $_rc, not $_shim_want; log $LOGDIR/shim-pass1.log"; }
			step stubs sh "$repo/scripts/build-stubs.sh"
			step nvidia sh "$repo/scripts/build-shim.sh"
			;;
		nvidia-modeset)
			step rmcore-modeset sh "$repo/scripts/build-rmcore.sh" --core=nvidia-modeset
			step nvidia-modeset sh "$repo/scripts/build-shim.sh" --module=nvidia-modeset
			;;
		*)
			step "$_label" sh "$repo/scripts/build-shim.sh" --module="$_label"
			;;
		esac
	done <<EOF
$_mt
EOF
	build_drm
	build_libnvrm
	build_libnvkms
	for _ko in $(module_list); do
		[ -f "$TREE/$_ko" ] || die "missing after the build: $TREE/$_ko"
		lld_record "$TREE/$_ko"
		lld_check "$TREE/$_ko"
	done
	# The modules of the platforms, next to the other ones.
	for _pl in $PLATFORMS; do ${_pl}_platform_build; done
	# The console modules: vt_share.ko and nvidia_console.ko.  Built and
	# checked here, never loaded and not installed: the console backend
	# is switched on by a test boot, not by make install.
	step console sh "$repo/scripts/build-console.sh"
	for _ko in vt_share nvidia_console; do
		[ -s "$WORK/build/$_ko.ko" ] || die "missing after the build: $WORK/build/$_ko.ko"
		lld_check "$WORK/build/$_ko.ko"
	done
	build_stamp > "$WORK/build/stamp"
	note "build: OK (logs in $LOGDIR)"
}

# drm.ko and dmabuf.ko from DRMKMODDIR (only those two of drm-kmod: the
# GPU drivers in it are not needed), objects under WORK.  They are built
# only where drm_buildable says so (the architecture, never the
# destination: install decides with drm_wanted); otherwise the DRM modules already
# installed are used (FreeBSD's drm-kmod packages on amd64, or a drm.ko
# installed by someone else), so nothing is built, checked or copied here.
build_drm() {
	if ! drm_buildable; then
		note "build: the packaged drm.ko is used; drm.ko and dmabuf.ko are not built here"
		return 0
	fi
	[ -n "${lld_linker_path:-}" ] || die "no pinned linker for drm.ko. Put /usr/bin ahead of /usr/local/bin in PATH so the base ld.lld is found, then run make build again."
	mkdir -p -- "$DRMOBJ"
	step drm-obj env MAKEOBJDIRPREFIX="$DRMOBJ" /usr/bin/make -C "$DRMKMODDIR" \
	    LD="$lld_linker_path" SYSDIR="$SYSDIR" KMODS="dmabuf drm" WITHOUT_CTF=yes DEBUG_FLAGS= obj
	step drm env MAKEOBJDIRPREFIX="$DRMOBJ" /usr/bin/make -C "$DRMKMODDIR" \
	    LD="$lld_linker_path" SYSDIR="$SYSDIR" KMODS="dmabuf drm" WITHOUT_CTF=yes DEBUG_FLAGS= -j "$(sysctl -n hw.ncpu)" all
	for _k in drm dmabuf; do
		_f=$(find "$DRMOBJ" -name "$_k.ko" -type f | sed -n 1p)
		[ -n "$_f" ] || die "build: $_k.ko not found under $DRMOBJ"
		lld_record "$_f"
		lld_check "$_f"
		cp -- "$_f" "$WORK/build/$_k.ko"
	done
}

# libnvrm, nvrm-info and gpu-smi build with their objects under WORK
# (MAKEOBJDIR), so the checkout stays clean.
build_libnvrm() {
	rm -rf -- "$LIBOBJ"
	mkdir -p -- "$LIBOBJ/lib" "$LIBOBJ/info" "$LIBOBJ/gpusmi"
	step libnvrm env MAKEOBJDIR="$LIBOBJ/lib" OGKM="$ogkm_dir" /usr/bin/make -C "$repo/lib/libnvrm"
	step nvrm-info env MAKEOBJDIR="$LIBOBJ/info" LIBNVRM_OBJ="$LIBOBJ/lib" /usr/bin/make -C "$repo/lib/libnvrm/nvrm-info"
	step gpu-smi env MAKEOBJDIR="$LIBOBJ/gpusmi" LIBNVRM_OBJ="$LIBOBJ/lib" /usr/bin/make -C "$repo/lib/libnvrm/gpu-smi"
}

# libnvkms and nvkms-info build with their objects under WORK
# (MAKEOBJDIR), so the checkout stays clean.
build_libnvkms() {
	rm -rf -- "$LIBOBJ/nvkms" "$LIBOBJ/nvkmsinfo"
	mkdir -p -- "$LIBOBJ/nvkms" "$LIBOBJ/nvkmsinfo"
	step libnvkms env MAKEOBJDIR="$LIBOBJ/nvkms" OGKM="$ogkm_dir" \
	    LIBNVRM_OBJ="$LIBOBJ/lib" /usr/bin/make -C "$repo/lib/libnvkms"
	step nvkms-info env MAKEOBJDIR="$LIBOBJ/nvkmsinfo" \
	    LIBNVKMS_OBJ="$LIBOBJ/nvkms" LIBNVRM_OBJ="$LIBOBJ/lib" \
	    /usr/bin/make -C "$repo/lib/libnvkms/nvkms-info"
}

# Build stamp: what the modules were built from.  install rebuilds when it
# differs: another kernel tree or source top, other drm-kmod sources, new
# patches or scripts.
build_stamp() {
	printf 'sysdir %s %s\n' "$SYSDIR" "$(os_version_of "$SYSDIR")"
	printf 'bsdsrctop %s\n' "$BSDSRCTOP"
	_drm=
	[ -f "$DRMKMODDIR/linuxkpi_version.mk" ] && _drm=$(sha256 -q "$DRMKMODDIR/linuxkpi_version.mk")
	[ -d "$DRMKMODDIR/.git" ] && _drm="$_drm $(git -C "$DRMKMODDIR" rev-parse HEAD 2>/dev/null || true)"
	printf 'drmkmoddir %s %s\n' "$DRMKMODDIR" "$_drm"
	printf 'tree %s\n' "$(cd "$repo" && find SOURCES patches scripts src driver lib rc.d man -type f | sort | xargs sha256 -q | sha256 -q)"
}

# --- test -----------------------------------------------------------------

# test_skips: the tests that may skip themselves.  77 is the conventional
# skip status, but only a test that says it skipped may use it, and only
# one that is on this list: a test that exits 77 without saying why never
# ran its assertions, and that is a failure, not a skip.  A test that
# needs to skip is put on this list on purpose, so a new test cannot
# start hiding a failure behind a skip.
test_skips='abi_layout_test
cuda_native_fatbin_test
cuda_native_nvcc_test
cuda_native_toolchain_test
gpu_access_racct_test
nvidia_console_stack_test
build_console_test
kernel_patches_platform_test'

# test_skip_ok NAME LOG: 0 when the test NAME may skip and its log says
# that it did.  The skip line is the test's own: "skip" or "skip:" at the
# start of a line, with the reason after it.
test_skip_ok() {
	_tso_n=$1
	_tso_l=$2
	printf '%s\n' "$test_skips" | grep -qx "$_tso_n" || return 1
	grep -qE '^skip([:[:space:]]|$)' "$_tso_l" 2>/dev/null || return 1
	return 0
}

do_test() {
	setup
	ensure_work
	_d=$WORK/logs/make-test
	rm -rf -- "$_d"
	mkdir -p -- "$_d"
	_fail=0
	_n=0
	for _t in "$repo"/tests/*_test.sh; do
		_b=$(basename "$_t" .sh)
		_n=$((_n + 1))
		# The exit status is what counts.  77 is the conventional skip
		# status (autotools), and it is a skip only for a test that says
		# so: a test that exits 77 without saying it skipped never ran
		# its assertions, and that is a failure.  The status is captured
		# with "|| _rc=$?" because set -e would stop the run at the first
		# non-zero test.
		_rc=0
		(cd "$repo" && sh "$_t") > "$_d/$_b.log" 2>&1 || _rc=$?
		case $_rc in
		0)
			printf 'ok    %s\n' "$_b"
			;;
		77)
			if test_skip_ok "$_b" "$_d/$_b.log"; then
				printf 'skip  %s\n' "$_b"
			else
				printf 'FAIL  %s (exit 77 without an approved skip: only a test on the test_skips list of scripts/make.sh may skip, and it has to print its own skip line; add %s to that list or make the test pass; log %s)\n' "$_b" "$_b" "$_d/$_b.log"
				_fail=$((_fail + 1))
			fi
			;;
		*)
			printf 'FAIL  %s (log %s)\n' "$_b" "$_d/$_b.log"
			_fail=$((_fail + 1))
			;;
		esac
	done
	note "test: $_n run, $_fail failed"
	[ "$_fail" = 0 ]
}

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
	    "$_p/include/nvkms" "$_p/sbin" "$_p/share/nvrm/schema" \
	    "$_p/share/nvkms/schema" "$_p/share/licenses/$name"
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
	_k=$repo/lib/libnvkms
	install -m 444 -- "$LIBOBJ/nvkms/libnvkms.so.1" "$_p/lib/libnvkms.so.1"
	ln -s libnvkms.so.1 "$_p/lib/libnvkms.so"
	install -m 444 -- "$LIBOBJ/nvkms/libnvkms.a" "$_p/lib/libnvkms.a"
	for _h in "$_k"/include/nvkms/*.h; do
		install -m 444 -- "$_h" "$_p/include/nvkms/"
	done
	install -m 444 -- "$_k/man/nvkms.3" "$_p/share/man/man3/nvkms.3"
	install -m 444 -- "$_k/man/nvkms.7" "$_p/share/man/man7/nvkms.7"
	_kfuncs=$(nvkms_manual_aliases) || die "stage: could not read NVKMS manual aliases"
	[ -n "$_kfuncs" ] || die "stage: NVKMS manual alias list is empty"
	for _f in $_kfuncs; do
		ln -s nvkms.3 "$_p/share/man/man3/$_f.3"
	done
	install -m 555 -- "$LIBOBJ/nvkmsinfo/nvkms-info" "$_p/sbin/nvkms-info"
	install -m 444 -- "$_k/nvkms-info/nvkms-info.8" "$_p/share/man/man8/nvkms-info.8"
	install -m 444 -- "$_k/schema/nvkms-info-1.schema.json" \
	    "$_k/schema/nvkms-info-2.schema.json" "$_p/share/nvkms/schema/"
}

nvkms_manual_aliases() {
	awk -f "$repo/lib/libnvkms/manual_aliases.awk" "$repo/lib/libnvkms/Version.map"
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
	/lib/libnvkms.so.1|/lib/libnvkms.so|/lib/libnvkms.a|/include/nvkms/nvkms.h|\
	/include/nvkms/nvkms_info.h|/include/nvkms/nvkms_device.h|/include/nvkms/nvkms_json.h|\
	/sbin/nvkms-info|/share/man/man3/nvkms.3|/share/man/man7/nvkms.7|/share/man/man8/nvkms-info.8|\
	/share/nvkms/schema/nvkms-info-[12].schema.json|\
	/share/licenses/$name/NVIDIA-LICENSE|/share/licenses/$name/LICENSE)
		return 0 ;;
	/share/man/man3/nvkms_*.3)
		_alias=${_ap#"$_pp/share/man/man3/"}
		case $_alias in
		*[!A-Za-z0-9_.-]*) return 1 ;;
		esac
		nvkms_manual_aliases | grep -qxF -- "${_alias%.3}"
		return ;;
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
install_add_blocker() {
	install_blockers="$install_blockers$(blk_esc "$1")|$(blk_esc "$2")|$(blk_esc "$3")
"
}

# install_collect_blockers [remaining]: before prerequisites run, only items
# that install-prereqs cannot fix are blockers.  Afterwards every missing item
# is a blocker.  A licence without an accepting setting is immediately
# unfixable when there is no terminal on which to show and accept it.
install_collect_blockers() {
	_remaining=${1:-initial}
	_install_items=$items
	# stdin of the loop below is its here-document: look at it out here
	_have_tty=0
	[ ! -t 0 ] || _have_tty=1
	while IFS='|' read -r _n _s _r _f; do
		[ "$_s" = missing ] || continue
		if [ "$_remaining" != remaining ]; then
			case $_n in
			tool:git|tool:gmake|sources|sysdir|bsdsrctop|drmkmoddir) continue ;;
			licence)
				if [ -n "$(licence_setting)" ] || { ! yes_set && [ "$_have_tty" = 1 ]; }; then
					continue
				fi
				;;
			esac
		fi
		install_add_blocker "$_n" "$_r" "$_f"
	done <<EOF
$_install_items
EOF
}

# install_schema_version: the version of the machine-readable install
# contract this build emits.  It is the version of the schema that describes
# it (schema/make-install-2.schema.json), so a consumer that dispatches on
# schema_version finds the contract it has.  Version 2.1 adds the summary
# record's own discriminator (kind: summary) and the resume command of an
# interrupted install (resume); 2.0 is the same contract without them.
install_schema_version=2.1

# install_schema_fields: the JSON fields that name the install contract's
# version: the string and its parts as integers, so no consumer has to parse
# the string to compare it (skill versions-as-numbers).  One parser feeds
# both, so the string and the numbers cannot disagree.
install_schema_fields() {
	_isv=$install_schema_version
	case $_isv in
	''|*[!0-9.]*)
		printf '"schema_version":"%s","schema_version_major":0,"schema_version_minor":0' "$_isv"
		return 0
		;;
	esac
	_ismaj=${_isv%%.*}
	_ismin=${_isv#*.}
	[ "$_ismin" = "$_isv" ] && _ismin=0
	printf '"schema_version":"%s","schema_version_major":%s,"schema_version_minor":%s' \
	    "$_isv" "$_ismaj" "$_ismin"
}

# install_phase_word PHASE: the word a progress line carries.  A progress
# line always names its phase, so it never looks like the outcome line
# ("install: installed", "install: blocked").  Only the English line uses
# this word: the JSONL phase keeps the machine value it always had.
install_phase_word() {
	case $1 in
	prereqs) echo prerequisites ;;
	build) echo build ;;
	stage) echo staging ;;
	install) echo copying ;;
	*) echo "$1" ;;
	esac
}

install_progress() {
	if [ "${MK_JSONL:-0}" = 1 ]; then
		# The phase of a progress record is a machine value and it never
		# changes: a consumer that filters on phase == "install" keeps
		# seeing the copy phase.  The clearer word is for the English
		# line only.
		printf '{%s,"tool":"install","kind":"progress","phase":"%s","message":"%s"}\n' \
		    "$(install_schema_fields)" "$(json_str "$1")" "$(json_str "$2")"
	elif [ "${MK_JSON:-0}" != 1 ]; then
		printf 'install: %s %s\n' "$(install_phase_word "$1")" "$2"
	fi
}

install_outcome=blocked
install_logdir=
install_signalled=0
# install_next_records: the next steps as records, one per line: the label
# of the step, the command to run, whether the command needs a root shell
# and whether the boot-time load replaces it.  The command list, the
# indexes of the steps that need a root shell and the prose of the boot-load
# note all come from these records.
# install_next_cmds: the next steps of a good install, one command per line,
# each one fit to paste.  Empty for a staged install: the files are only
# staged there, so there is no step to run on this system.
# install_next_load: the steps the boot-load note replaces (empty when the
# install only staged files).
# install_next_staged: where the files are, when the install only staged
# them (the explanation is prose, it belongs in the note).
# install_next_root: the indexes of install_next_cmds that need a root
# shell: with no root tool those commands are printed bare.
# install_root_tool: the way this user becomes root, read once for a
# summary; "none" means this user has no root tool at all.
install_next_records=
install_next_cmds=
install_next_load=
install_next_staged=
install_next_root=
install_root_tool=none

# install_failure_blockers RC LOG: the blockers of a failed install step, and
# the outcome.  A status above 128 (a signal) or a signal the parent saw is
# "interrupted"; every other failure is "blocked".  What the rollback did is
# read from the step's own log ("rollback: restored", or one
# "rollback-failed PATH: WHY" line per path left alone), never assumed.
install_failure_blockers() {
	_ifr=$1
	_ifl=$2
	_what="install failed with exit $_ifr"
	install_outcome=blocked
	if [ "$_ifr" -gt 128 ] || [ "$install_signalled" = 1 ]; then
		install_outcome=interrupted
		_what="install interrupted (exit $_ifr)"
	fi
	_failed=$(sed -n 's/^rollback-failed //p' "$_ifl")
	if [ -n "$_failed" ]; then
		install_add_blocker install "$_what; the previous state was NOT fully restored (the paths are listed next); full output: $_ifl" "check the listed paths by hand, then rerun make install"
		while read -r _fl; do
			[ -n "$_fl" ] || continue
			install_add_blocker rollback "$_fl" "inspect it and restore or remove it by hand"
		done <<EOT
$_failed
EOT
	elif grep -q '^rollback: restored$' "$_ifl"; then
		install_add_blocker install "$_what; every replaced file and new file was restored; full output: $_ifl" "rerun make install"
	else
		install_add_blocker install "$_what; the rollback did not report, so the destination state is unknown; full output: $_ifl" "check the destination, run make deinstall, then rerun make install"
	fi
}

# install_root_method: the way this user becomes root, as one word.  Every
# value that is not a known tool means the same thing: this user has no root
# tool, so the commands are printed bare and the note says they run as root.
# One answer per summary, so the commands and the note cannot disagree.
install_root_method() {
	_irm=$(root_method)
	case $_irm in
	root|doas|sudo|su) printf '%s\n' "$_irm" ;;
	*) printf 'none\n' ;;
	esac
}

# root_cmd METHOD COMMAND: COMMAND as the root tool METHOD names would run
# it: bare as root, behind doas or sudo, inside su root -c.  With no root
# tool at all the command is printed bare as well: install_next_root_note
# says, on a line of its own, that root is who runs it.
root_cmd() {
	case $1 in
	root) printf '%s\n' "$2" ;;
	doas) printf 'doas %s\n' "$2" ;;
	sudo) printf 'sudo %s\n' "$2" ;;
	su) printf 'su root -c %s\n' "$(su_quote "$2")" ;;
	*) printf '%s\n' "$2" ;;
	esac
}

# su_quote COMMAND: COMMAND as the single-quoted word of su root -c '...'.
# Every single quote in it is escaped, so a command that holds one cannot
# break out of the quotes.
su_quote() {
	printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\\\''/g")"
}

# install_nvrm_command: the command that reads the installed driver back.
# With a PREFIX the tool is not on PATH unless the prefix is the default
# one, so the command names the installed path.  The path is one quoted
# word: a prefix with a space or a shell metacharacter in it names the
# tool that was installed and cannot become another command.
install_nvrm_command() {
	_inp=${PREFIX:-/usr/local}
	if [ "$_inp" != /usr/local ]; then
		printf '%s --json\n' "$(sh_quote "$_inp/sbin/nvrm-info")"
	else
		printf 'nvrm-info --json\n'
	fi
}

# install_next_add LABEL COMMAND ROOT-SHELL LOAD: one record of the next
# steps: what the step does (the label), the command to run, whether the
# command needs a root shell, and whether the boot-time load replaces it.
# The command list, the indexes of the steps that need a root shell and the
# prose of the boot-load note all come from these records, so none of them
# can disagree with the others.
install_next_add() {
	install_next_records="$install_next_records$1|$(blk_esc "$2")|$3|$4
"
}

# install_next_list OUTCOME: the next steps of a good install, one command per
# line, each one fit to paste, in install_next_cmds.  install_next_load names
# the steps the boot-load note replaces: it is empty when the install only
# staged files, because nothing was loaded then.  With a DESTDIR the files
# are only staged: nothing is loaded from there, and the checks of this
# system say nothing about that tree, so there is no next step and the
# explanation goes into the note.  Otherwise the firmware setting comes
# first, then the module is loaded, both with the root tool this user has.
# Only an installed install has next steps: a blocked install names its
# blocker and its fix, and an interrupted one names how to resume, so this
# function clears the next-step state for every other outcome and says so.
install_next_list() {
	_inl_outcome=$1
	install_next_records=
	install_next_cmds=
	install_next_load=
	install_next_staged=
	install_next_root=
	if [ "$_inl_outcome" != installed ]; then
		return 0
	fi
	install_root_tool=$(install_root_method)
	if [ -n "$DESTDIR" ]; then
		install_next_staged="the files are staged under $DESTDIR; nothing was loaded: install that tree on the target system to use it."
		return 0
	fi
	# With no root tool the two privileged commands are printed bare, so
	# the user has to run them in a root shell of their own.
	if [ "$install_root_tool" = none ]; then
		_inl_rs=root
	else
		_inl_rs=
	fi
	install_next_add 'the firmware setting' "$(root_cmd "$install_root_tool" 'kenv hw.nvidia.registry.EnableGpuFirmware=1')" "$_inl_rs" load
	install_next_add 'the module load' "$(root_cmd "$install_root_tool" 'kldload nvidia-drm')" "$_inl_rs" load
	install_next_add 'the module list' 'kldstat' '' ''
	install_next_add 'the driver report' "$(install_nvrm_command)" '' ''
	install_next_render
}

# install_next_render: the command list, the indexes of the steps that need
# a root shell and the prose of the boot-load note, all from the records.
# The index of a step is its place in the list, so a step that comes before
# the privileged ones moves them.
# The records are read as data: they are printed into a pipe and read back
# from it, never expanded by the shell.  A record holds a path the user
# typed (a PREFIX), and a path is not a command: a substitution in it has
# to reach the output as text, never to run.
install_next_render() {
	install_next_cmds=$(install_next_parse cmds)
	install_next_root=$(install_next_parse root)
	install_next_load=$(install_next_parse load)
}

# install_next_parse WHAT: one part of the next steps, read from the
# records: the commands (cmds), the indexes of the steps that need a root
# shell (root) or the labels of the steps the boot-time load replaces
# (load).  The records are printed into a pipe and read from it, so the
# shell never expands what they hold; the group after the pipe is the
# subshell that reads them, and it prints what it read.
install_next_parse() {
	printf '%s\n' "$install_next_records" | {
		_inp_cmds=
		_inp_root=
		_inp_lbls=
		_inp_i=0
		while IFS='|' read -r _inp_lbl _inp_cmd _inp_rs _inp_load; do
			[ -n "$_inp_lbl" ] || continue
			_inp_cmd=$(blk_unesc "$_inp_cmd")
			case $1 in
			cmds)
				if [ -z "$_inp_cmds" ]; then
					_inp_cmds=$_inp_cmd
				else
					_inp_cmds="$_inp_cmds
$_inp_cmd"
				fi
				;;
			root)
				if [ "$_inp_rs" = root ]; then
					if [ -z "$_inp_root" ]; then
						_inp_root=$_inp_i
					else
						_inp_root="$_inp_root
$_inp_i"
					fi
				fi
				;;
			load)
				if [ "$_inp_load" = load ]; then
					if [ -z "$_inp_lbls" ]; then
						_inp_lbls=$_inp_lbl
					else
						_inp_lbls="$_inp_lbls and $_inp_lbl"
					fi
				fi
				;;
			esac
			_inp_i=$((_inp_i + 1))
		done
		case $1 in
		cmds) printf '%s' "$_inp_cmds" ;;
		root) printf '%s' "$_inp_root" ;;
		load) printf '%s' "$_inp_lbls" ;;
		esac
	}
}

# install_next_steps: the next steps, one command per line.
install_next_steps() {
	install_next_list installed
	[ -n "$install_next_cmds" ] || return 0
	printf '%s\n' "$install_next_cmds"
}

# install_resume_command: the command that resumes an interrupted install:
# the same command, with the settings that change where the install goes, so
# the resumed install goes where the interrupted one was going.  One command,
# fit to paste.
install_resume_command() {
	_irc='make install'
	if [ -n "${DESTDIR:-}" ]; then
		_irc="$_irc DESTDIR=$(sh_quote "$DESTDIR")"
	fi
	if [ -n "${PREFIX:-}" ] && [ "$PREFIX" != /usr/local ]; then
		_irc="$_irc PREFIX=$(sh_quote "$PREFIX")"
	fi
	printf '%s' "$_irc"
}

# install_next_root_note: one English line before the next steps when this
# user has no root tool: the commands are printed bare, and this line says
# that root is who runs them, and how to become root.  It names a way the
# user can actually take: there is no root tool on this system, so opening a
# root shell is the administrator's job or the console's.
install_next_root_note() {
	[ -n "$install_next_load" ] || return 0
	[ "$install_root_tool" = none ] || return 0
	printf '%s run as root (this user has no doas, sudo or su): ask an administrator to run them as root, or open a root shell on the console and run them there.\n' "$install_next_load"
}

# install_next_note: one English line, printed after the next steps of a live
# install: the boot-time alternative to the steps install_next_load names.
install_next_note() {
	[ -n "$install_next_load" ] || return 0
	printf 'To load the driver at boot instead of %s, run make configure YES=1 once.\n' "$install_next_load"
}

# install_next_staged_note: one English line about a staged install: where
# the files are, and that nothing was loaded from them.
install_next_staged_note() {
	[ -n "$install_next_staged" ] || return 0
	printf '%s\n' "$install_next_staged"
}

# install_next_notes: the notes about the next steps, as one English string.
install_next_notes() {
	if [ -n "$install_next_staged" ]; then
		printf '%s' "$install_next_staged"
		return 0
	fi
	_n1=$(install_next_root_note)
	_n2=$(install_next_note)
	if [ -n "$_n1" ] && [ -n "$_n2" ]; then
		printf '%s %s' "$_n1" "$_n2"
	elif [ -n "$_n1" ]; then
		printf '%s' "$_n1"
	else
		printf '%s' "$_n2"
	fi
}

# install_root_plan PACKAGES: the steps this install runs as root, one per
# line, on stdout and nothing else; nothing when it needs no root at all.
# PACKAGES is the answer of a package query that worked (pkgs_needed_list);
# the caller asks first and stops on a failed query, so this cannot fail.
install_root_plan() {
	_pn=$1
	[ -z "$_pn" ] || printf 'install these packages with pkg(8): %s\n' "$_pn"
	if ! destdir_user_owned; then
		printf 'install the driver, libraries and tools into %s as root (owner root:wheel)\n' "${DESTDIR:-/}"
	fi
}

# install_confirm PLAN: the one question, asked before any root step.
install_confirm() {
	_q="These steps run as root, in this order:
$(printf '%s\n' "$1" | awk '{ printf "  %d. %s\n", NR, $0 }')
Go ahead? [y/N] "
	if [ "${MK_JSON:-0}" = 1 ] || [ "${MK_JSONL:-0}" = 1 ]; then
		printf '%s' "$_q" >&2
	else
		printf '%s' "$_q"
	fi
	read -r _ans || return 1
	case $_ans in
	y|Y|yes|YES|Yes) return 0 ;;
	esac
	return 1
}

# Run a phase in a new sh so its set -e and die paths stay active even though
# the parent captures its status.  Machine modes keep the log out of stdout;
# English shows exactly the same phase output after the phase ends.
install_run_phase() {
	_phase=$1
	_fix=$2
	shift 2
	# the log lives in this run's own private directory (install_logdir)
	_log=$install_logdir/$_phase.log
	install_progress "$_phase" started
	_rc=0
	# fd 3 and 4 keep the real standard output and error for a question that
	# must reach the terminal (the licence); the phase itself is captured.
	# The subshell traps the termination signals (a trap is not inherited by
	# the command it starts) so it waits for the phase, which rolls back.
	( trap : HUP INT TERM; "$@" ) 3>&1 4>&2 > "$_log" 2>&1 || _rc=$?
	if [ "${MK_JSON:-0}" != 1 ] && [ "${MK_JSONL:-0}" != 1 ]; then
		if [ "$_rc" = 0 ]; then cat "$_log"; else cat "$_log" >&2; fi
	fi
	if [ "$_rc" != 0 ]; then
		if [ "$_phase" = install ]; then
			install_failure_blockers "$_rc" "$_log"
		else
			install_add_blocker "$_phase" "$_phase failed with exit $_rc; full output: $_log" "$_fix"
		fi
		return 1
	fi
	install_progress "$_phase" done
}

install_collect_records() {
	install_records=
	_stage_list=$(stage_files "$STAGE")
	while read -r _f; do
		[ -n "$_f" ] || continue
		if [ -L "$STAGE$_f" ]; then _mode=link; else _mode=$(stat -f '%Lp' "$STAGE$_f"); fi
		install_records="$install_records$_f|$_mode
"
	done <<EOF
$_stage_list
EOF
}

install_summary() {
	_outcome=$1
	# The next steps and the notes about them come from one list, so the
	# note never depends on where a step sits in it.  Only an installed
	# install has next steps: a blocked install names its blocker and its
	# fix, and an interrupted one names how to resume it.
	install_next_list "$_outcome"
	if [ "${MK_JSON:-0}" = 1 ] || [ "${MK_JSONL:-0}" = 1 ]; then
		printf '{%s,"tool":"install","kind":"summary","outcome":"%s","blockers":[' "$(install_schema_fields)" "$_outcome"
		_i=0
		printf '%s' "$install_blockers" | while IFS='|' read -r _n _r _f; do
			_n=$(blk_unesc "$_n"); _r=$(blk_unesc "$_r"); _f=$(blk_unesc "$_f")
			[ "$_i" = 0 ] || printf ','
			printf '{"index":%s,"name":"%s","reason":"%s","fix":"%s"}' \
			    "$_i" "$(json_str "$_n")" "$(json_str "$_r")" "$(json_str "$_f")"
			_i=$((_i + 1))
		done
		printf '],"installed":['
		_i=0
		printf '%s' "$install_records" | while IFS='|' read -r _p _m; do
			[ -n "$_p" ] || continue
			[ "$_i" = 0 ] || printf ','
			printf '{"path":"%s","mode":"%s"}' "$(json_str "$_p")" "$(json_str "$_m")"
			_i=$((_i + 1))
		done
		printf '],"next":['
		if [ "$_outcome" = installed ]; then
			_i=0
			if [ -n "$install_next_cmds" ]; then
				printf '%s\n' "$install_next_cmds" | while read -r _ns; do
					[ "$_i" = 0 ] || printf ','
					printf '"%s"' "$(json_str "$_ns")"
					_i=$((_i + 1))
				done
			fi
			printf ']'
			# the steps that need a root shell: with no root tool they
			# are printed bare, so the user has to run them as root
			printf ',"requires_root_shell":['
			_i=0
			printf '%s\n' "$install_next_root" | while read -r _rx; do
				[ -n "$_rx" ] || continue
				[ "$_i" = 0 ] || printf ','
				printf '%s' "$_rx"
				_i=$((_i + 1))
			done
			printf ']'
			# the notes are English prose: they never go into "next",
			# whose entries are commands to run
			_note=$(install_next_notes)
			if [ -n "$_note" ]; then
				printf ',"note":"%s"' "$(json_str "$_note")"
			fi
			printf '}\n'
			return 0
		fi
		printf ']'
		# An interrupted install says how to resume it: one command, fit
		# to paste.  A blocked install has nothing to resume: its
		# blockers name their own fixes.
		if [ "$_outcome" = interrupted ]; then
			printf ',"resume":"%s"' "$(json_str "$(install_resume_command)")"
		fi
		printf '}\n'
		return 0
	fi
	printf '%s' "$install_blockers" | while IFS='|' read -r _n _r _f; do
		_n=$(blk_unesc "$_n"); _r=$(blk_unesc "$_r"); _f=$(blk_unesc "$_f")
		printf 'blocked %s: %s\n' "$_n" "$_r"
		[ -z "$_f" ] || printf 'fix: %s\n' "$_f"
	done
	if [ "$_outcome" = installed ]; then
		printf '%s' "$install_records" | while IFS='|' read -r _p _m; do
			[ -n "$_p" ] && printf 'installed %s %s\n' "$_p" "$_m"
		done
		install_next_root_note
		if [ -n "$install_next_cmds" ]; then
			printf '%s\n' "$install_next_cmds" | while read -r _ns; do
				printf 'next: %s\n' "$_ns"
			done
		fi
		install_next_note
		install_next_staged_note
	elif [ "$_outcome" = interrupted ]; then
		# An interrupted install says how to resume it: one command, fit
		# to paste.  A blocked install has nothing to resume: its
		# blockers name their own fixes.
		printf 'resume: %s\n' "$(install_resume_command)"
	fi
	printf 'install: %s\n' "$_outcome"
}

do_install() {
	_installing=1
	licence_run='make install'
	licence_settings=$(install_settings)
	install_blockers=
	install_records=
	install_outcome=blocked
	if [ "${MK_JSON:-0}" = 1 ] && [ "${MK_JSONL:-0}" = 1 ]; then
		printf 'make.sh: JSON=1 is ignored: JSONL=1 wins (one object per line)\n' >&2
		MK_JSON=0
	fi
	# Collection performs no writes.  In particular, an unaccepted licence or
	# an unusable platform cannot create WORK, STATEDIR or a destination file.
	collect_preflight
	install_collect_blockers
	if [ -n "$install_blockers" ]; then
		install_summary blocked
		return 1
	fi
	# One question, before any privileged step: everything that runs as root,
	# in order.  YES=1 answers it; without a terminal and without YES=1 it
	# is a blocker and nothing has been done.
	if ! _plan_pkgs=$(pkgs_needed_list); then
		install_add_blocker "$pkg_blocker_name" "$(pkg_blocker_reason "$_plan_pkgs")" "$pkg_blocker_fix"
		install_summary blocked
		return 1
	fi
	_plan=$(install_root_plan "$_plan_pkgs")
	if [ -n "$_plan" ] && ! yes_set; then
		if [ ! -t 0 ]; then
			install_add_blocker confirm "this install runs steps as root ($(printf '%s' "$_plan" | tr '\n' ';')) and there is no terminal to ask on" "run with YES=1 or on a terminal"
			install_summary blocked
			return 1
		fi
		if ! install_confirm "$_plan"; then
			install_add_blocker confirm "the root steps were not confirmed; nothing was done" "rerun on a terminal and answer yes, or add YES=1"
			install_summary blocked
			return 1
		fi
	fi
	ensure_work
	# Phase logs go in a fresh private directory made here, so a name planted
	# beforehand (a symbolic link, say) is never written through.
	for _lp in "$WORK/logs" "$WORK/logs/make-install"; do
		if [ -L "$_lp" ]; then
			install_add_blocker logs "$_lp is a symbolic link; refusing to write the phase logs through it" "remove the symbolic link"
			install_summary blocked
			return 1
		fi
		if [ ! -d "$_lp" ] && ! mkdir -m 755 -- "$_lp" 2>/dev/null; then
			install_add_blocker logs "cannot create the log directory $_lp" "make $WORK/logs writable by you"
			install_summary blocked
			return 1
		fi
	done
	if ! install_logdir=$(mktemp -d "$WORK/logs/make-install/run.XXXXXX" 2>/dev/null); then
		install_logdir=
		install_add_blocker logs "cannot create a private log directory in $WORK/logs/make-install" "make $WORK/logs writable by you"
		install_summary blocked
		return 1
	fi
	if ! install_run_phase prereqs "rerun make install after correcting the prerequisite error" \
	    sh "$repo/scripts/make.sh" _install-prereqs-auto; then
		install_summary blocked
		return 1
	fi
	collect_preflight
	install_collect_blockers remaining
	if [ -n "$install_blockers" ]; then
		install_summary blocked
		return 1
	fi
	_ok=1
	for _ko in $(module_list); do
		[ -f "$TREE/$_ko" ] || _ok=0
	done
	for _pl in $PLATFORMS; do ${_pl}_platform_built || _ok=0; done
	for _ko in vt_share nvidia_console; do
		[ -s "$WORK/build/$_ko.ko" ] || _ok=0
	done
	[ -f "$LIBOBJ/info/nvrm-info" ] || _ok=0
	[ -f "$LIBOBJ/gpusmi/gpu-smi" ] || _ok=0
	if [ "$_ok" = 1 ] && [ -f "$WORK/build/stamp" ] && [ "$(build_stamp)" = "$(cat "$WORK/build/stamp")" ]; then
		install_progress build "is current"
	else
		if ! install_run_phase build "rerun make install after correcting the build error" \
		    sh "$repo/scripts/make.sh" build; then
			install_summary blocked
			return 1
		fi
	fi
	if ! install_run_phase stage "rerun make install after correcting the staging error" \
	    sh "$repo/scripts/make.sh" _stage; then
		install_summary blocked
		return 1
	fi
	_n=$(stage_files "$STAGE" | wc -l | tr -d ' ')
	install_progress install "$_n files: modules to $DESTDIR/boot/modules, the rest under $DESTDIR$PREFIX"
	# The install step is the only one that may be cut short by a signal: this
	# process notes it, the step rolls itself back, and the outcome follows
	# what the step reports, never what was planned.
	install_signalled=0
	trap 'install_signalled=1' HUP INT TERM
	_irc=0
	if destdir_user_owned; then
		install_run_phase install "" \
		    sh "$repo/scripts/make.sh" _install-stage "$STAGE" "$DESTDIR" "$PREFIX" || _irc=1
	else
		install_run_phase install "" \
		    as_root sh "$repo/scripts/make.sh" _install-stage "$STAGE" "$DESTDIR" "$PREFIX" || _irc=1
	fi
	trap - HUP INT TERM
	if [ "$_irc" != 0 ]; then
		install_summary "$install_outcome"
		return 1
	fi
	install_collect_records
	install_summary installed
}

# migrate_manifest DESTDIR PREFIX [user|root]: commit 23c18da kept the
# manifest in PREFIX/share/nvidia-gb10-freebsd; it is moved to STATEDIR (its
# paths are absolute, only its own line changes), so deinstall and a reinstall
# still know the files that install wrote.  A root migration trusts only a
# root-owned manifest below root-owned, non-link directories, and every mode
# copies only paths install could have written.
migrate_manifest() {
	_d=$1
	_mp=${2:-/usr/local}
	_mode=${3:-root}
	_old=$_d$_mp/share/$name/installed.manifest
	_man=$_d$STATEDIR/installed.manifest
	[ -f "$_old" ] && [ ! -L "$_old" ] || return 0
	[ ! -e "$_man" ] && [ ! -L "$_man" ] || return 0
	if ! safe_parents "$_d" "$STATEDIR/installed.manifest" "$_mode"; then
		note "not migrating $_old: a destination directory is a symbolic link or not root's"
		return 1
	fi
	if [ "$_mode" = root ]; then
		if ! safe_parents "$_d" "$_mp/share/$name/installed.manifest" root \
		    || [ "$(stat -f '%u' "$_old")" != 0 ]; then
			note "not migrating $_old: not root's"
			return 1
		fi
	fi
	mkdir -p -- "$_d$STATEDIR"
	: > "$_man"
	printf '@prefix %s\n' "$_mp" >> "$_man"
	while read -r _f _rest; do
		[ -n "$_f" ] || continue
		case $_f in @*) continue ;; esac
		if [ "$_f" = "$_mp/share/$name/installed.manifest" ] || [ "$_f" = "$STATEDIR/installed.manifest" ]; then
			printf '%s%s%s\n' "$STATEDIR/installed.manifest" "${_rest:+ }" "$_rest" >> "$_man"
		elif [ "$_rest" = dir ]; then
			# Recreate only the directory records needed below; never copy
			# a directory path from an untrusted manifest verbatim.
			continue
		elif allowed_path "$_f" "$_mp"; then
			printf '%s%s%s\n' "$_f" "${_rest:+ }" "$_rest" >> "$_man"
		else
			note "refusing manifest path $_f: not a file make install writes"
		fi
	done < "$_old"
	# Preserve cleanup of directories an earlier install created, but only
	# when they are parents of an authorized path retained above.
	awk '$1 !~ /^@/ && $2 != "dir" { print $1 }' "$_man" | while read -r _f; do
		_dir=$(dirname -- "$_f")
		while [ "$_dir" != / ]; do
			if awk -v d="$_dir" '$1 == d && $2 == "dir" { found = 1 } END { exit !found }' "$_old"; then
				printf '%s dir\n' "$_dir"
			fi
			_dir=$(dirname -- "$_dir")
		done
	done | awk '!seen[$0]++' >> "$_man"
	printf '%s dir\n' "$STATEDIR" >> "$_man"
	rm -f -- "$_old"
	rmdir -- "$(dirname -- "$_old")" 2>/dev/null || true
	note "moved the manifest of an earlier install from $_old to $_man"
}

# install_stage STAGE DESTDIR PREFIX [user]
# Copy STAGE onto DESTDIR.  The stage (owned by the building user) is first
# copied with tar(1), which never follows a symbolic link, into a private
# directory created here, and everything is read from that copy, so the
# user cannot swap a file between the checks and the copy.  Every staged
# path must be in the fixed set allowed_path names, and every directory on
# the way must be a real directory (root-owned for a root install).  A file
# is replaced only when the manifest lists it AND it still holds what was
# written.  The manifest gets pending lines (with the sha256 about to be
# written) before the copy, so an interrupted install or upgrade can be
# rerun and deinstalled; at the end it is rewritten from the files on disk,
# and files of the previous install that this stage no longer has are
# removed when they are still ours.  With "user" (a non-root DESTDIR run)
# the files keep this user as owner.
# Transaction backups hold the original bytes, modes and link targets of
# every path this install can replace or remove.  The manifest and an old-place
# manifest are included, as is linker.hints (kldxref rewrites it last).
txn_backup() {
	_tb_path=$1
	if awk -v p="$_tb_path" '$3 == p { found = 1 } END { exit !found }' "$_txn_records"; then
		return 0
	fi
	_tb_dest=$_txn_root$_tb_path
	_tb_kind=absent
	if [ -L "$_tb_dest" ]; then
		_tb_kind=link
		readlink "$_tb_dest" > "$_txn_dir/$_txn_n.target" || die "cannot save the link at $_tb_dest"
	elif [ -e "$_tb_dest" ]; then
		[ -f "$_tb_dest" ] || die "refusing to replace $_tb_dest: not a file or symbolic link"
		_tb_kind=file
		cp -p -- "$_tb_dest" "$_txn_dir/$_txn_n.file" || die "cannot back up $_tb_dest"
	fi
	printf '%s %s %s\n' "$_txn_n" "$_tb_kind" "$_tb_path" >> "$_txn_records"
	_txn_n=$((_txn_n + 1))
}

# txn_state PATH: what PATH holds now, as one line: "A" nothing, "F:SHA256" a
# file, "L:TARGET" a symbolic link, "O" anything else, "U" unknown.  A failed
# read is never an empty hash or target: unknown must not compare as a match.
txn_state() {
	_ts=
	if [ -L "$1" ]; then
		if _ts=$(readlink "$1") && [ -n "$_ts" ]; then
			printf 'L:%s\n' "$_ts"
		else
			printf 'U\n'
		fi
	elif [ -f "$1" ]; then
		if _ts=$(sha256 -q "$1") && [ -n "$_ts" ]; then
			printf 'F:%s\n' "$_ts"
		else
			printf 'U\n'
		fi
	elif [ -e "$1" ]; then
		printf 'O\n'
	else
		printf 'A\n'
	fi
}

# txn_intend PATH STATE: record, before it is written, what this install is
# about to leave at PATH.  The rollback touches a path only when it holds
# its original state or one of these; anything else was changed by another
# process and is left alone and reported.
txn_intend() {
	printf '%s %s\n' "$1" "$2" >> "$_txn_intents"
}

# txn_orig_state N KIND: the state txn_backup saved as backup N, or U when
# the saved bytes or target cannot be read.  Only the explicit absent kind is A.
txn_orig_state() {
	_tos=
	case $2 in
	file)
		if _tos=$(sha256 -q "$_txn_dir/$1.file") && [ -n "$_tos" ]; then
			printf 'F:%s\n' "$_tos"
		else
			printf 'U\n'
		fi
		;;
	link)
		if _tos=$(cat "$_txn_dir/$1.target") && [ -n "$_tos" ]; then
			printf 'L:%s\n' "$_tos"
		else
			printf 'U\n'
		fi
		;;
	absent) printf 'A\n' ;;
	*) printf 'U\n' ;;
	esac
}

# txn_signal NUMBER: a signal during the install.  The exit status (128 plus
# the number) is how make install learns it was interrupted; the EXIT trap
# then rolls back.
txn_signal() {
	# While a temporary name is being created and recorded (_txn_defer=1) the
	# signal is only noted; the install step acts on it once the record is
	# written, so a rollback always knows the file this run created.
	if [ "${_txn_defer:-0}" = 1 ]; then
		_txn_pending=$((128 + $1))
		return 0
	fi
	exit $((128 + $1))
}

# txn_created PATH: record PATH as a path this run has just created (backup
# kind "absent"), without looking at it: txn_backup would see the file this
# run made and save it as an original.  Called only after the exclusive create
# of PATH succeeded.
txn_created() {
	printf '%s absent %s\n' "$_txn_n" "$1" >> "$_txn_records"
	_txn_n=$((_txn_n + 1))
}

# txn_rollback_fail PATH WHY [HINT]: a path the rollback left as it found it.
# The reason is never replaced: under a DESTDIR the kldxref advice for
# linker.hints names the staged boot/modules (_txn_root is empty for a live
# install), and is added to the real cause.
txn_rollback_fail() {
	_trf_why=$2
	if [ "$1" = /boot/modules/linker.hints ] && [ "${_txn_hints:-0}" = 1 ]; then
		_trf_why="$_trf_why; kldxref $_txn_root/boot/modules needs to run"
	fi
	[ -z "${3:-}" ] || _trf_why="$_trf_why; $3"
	printf 'rollback-failed %s: %s\n' "$1" "$_trf_why"
	_txn_failed=1
}

# sh_quote WORD: WORD as one single-quoted shell word, whatever it holds.
sh_quote() {
	printf "'%s'" "$(printf '%s' "$1" | sed "s/'/'\\\\''/g")"
}

# txn_keep_hint N KIND DEST: where the original of backup N is kept and how to
# put it back by hand; every path is quoted so the command can be pasted.
# Nothing for a path that did not exist.
txn_keep_hint() {
	_kh_q=$(sh_quote "$_txn_dir/$1.file")
	_kh_t=$(sh_quote "$_txn_dir/$1.target")
	_kh_d=$(sh_quote "$3")
	case $2 in
	file) printf 'the original is kept at %s; restore it by hand with: cp -p %s %s' "$_kh_q" "$_kh_q" "$_kh_d" ;;
	link) printf 'the original link target is kept in %s; restore it by hand with: ln -sfh "$(cat %s)" %s' "$_kh_t" "$_kh_t" "$_kh_d" ;;
	esac
}

# txn_put_back N KIND ORIG DEST: put the original of backup N at DEST without
# following a link at DEST and without touching DEST until the private copy of
# the original has been verified.  Prints the reason and fails when it cannot;
# a private restore file it cannot remove is named in that reason.
txn_put_back() {
	_tpb_n=$1
	_tpb_kind=$2
	_tpb_orig=$3
	_tpb_dest=$4
	if [ -d "$_tpb_dest" ] && [ ! -L "$_tpb_dest" ]; then
		printf 'the path is a directory now'
		return 1
	fi
	_tpb_tmp=$(mktemp "$_tpb_dest.rollback.XXXXXX" 2>/dev/null) || {
		printf 'could not create a private restore file'
		return 1
	}
	case $_tpb_kind in
	file) cp -p -- "$_txn_dir/$_tpb_n.file" "$_tpb_tmp" 2>/dev/null ;;
	link)
		_tpb_target=$(cat "$_txn_dir/$_tpb_n.target" 2>/dev/null) && [ -n "$_tpb_target" ] \
		    && ln -sf -- "$_tpb_target" "$_tpb_tmp" 2>/dev/null
		;;
	esac
	_tpb_rc=$?
	if [ "$_tpb_rc" != 0 ] || [ "$(txn_state "$_tpb_tmp")" != "$_tpb_orig" ]; then
		printf 'the private copy of the original did not verify'
		txn_put_back_clean
		return 1
	fi
	# -h: a link at DEST is replaced, never followed into its target.
	if ! mv -f -h -- "$_tpb_tmp" "$_tpb_dest" 2>/dev/null; then
		printf 'could not put the original back'
		txn_put_back_clean
		return 1
	fi
}
# txn_put_back_clean: remove the private restore file; say so when it stays.
txn_put_back_clean() {
	rm -f -- "$_tpb_tmp" 2>/dev/null && [ ! -e "$_tpb_tmp" ] && [ ! -L "$_tpb_tmp" ] \
	    || printf '; the private restore file %s is left' "$_tpb_tmp"
}

# EXIT is deliberate: die, an interrupted copy, a failed install(1), and a
# failed kldxref all take the same restoration path.  Restoration is best
# effort after an I/O error, but every path is attempted and the original
# failure status is retained.  A path is removed or restored only while it
# still holds what this run wrote (or its original, or a partial write of one
# of this run's own temporary files); otherwise it is left and printed as
# "rollback-failed PATH: WHY".  An original or its backup is never deleted
# before its restore is verified: when any path fails, the backups are kept,
# named, and the way to restore by hand is printed.  The last line says
# "rollback: restored" only when every path was put back.
txn_exit() {
	_txn_rc=$?
	trap '' HUP INT TERM
	trap - EXIT
	if [ "${_txn_active:-0}" = 1 ]; then
		[ "$_txn_rc" != 0 ] || _txn_rc=1
		_txn_failed=0
		note "install: failed; restoring every replaced file and removing new files"
		if [ -n "$_txn_records" ] && [ -f "$_txn_records" ]; then
			while read -r _tb_n _tb_kind _tb_path; do
				[ -n "$_tb_path" ] || continue
				_tb_dest=$_txn_root$_tb_path
				_tb_hint=$(txn_keep_hint "$_tb_n" "$_tb_kind" "$_tb_dest")
				case $_tb_kind in
				file|link|absent) ;;
				*)
					txn_rollback_fail "$_tb_path" "not restored: the backup record has an unknown kind: $_tb_kind"
					continue
					;;
				esac
				_tb_cur=$(txn_state "$_tb_dest")
				_tb_orig=$(txn_orig_state "$_tb_n" "$_tb_kind")
				if [ "$_tb_cur" = U ] || [ "$_tb_orig" = U ]; then
					txn_rollback_fail "$_tb_path" "not restored: its current or original state is unknown" "$_tb_hint"
					continue
				fi
				if [ "$_tb_cur" = "$_tb_orig" ]; then
					continue
				fi
				# Only a state this run recorded as its own write is ours.  An
				# unknown or unrecorded state, including a missing link, is
				# another process's change: never restored over.
				_tb_may_restore=0
				if grep -qxF -- "$_tb_path $_tb_cur" "$_txn_intents" 2>/dev/null; then
					_tb_may_restore=1
				elif [ "$_tb_kind" = absent ] && [ "${_tb_cur%%:*}" = F ] \
				    && grep -qxF -- "$_tb_path W" "$_txn_intents" 2>/dev/null; then
					# A temporary file this run created; an interrupted or failed
					# install(1) left it partly written.
					_tb_may_restore=1
				fi
				if [ "$_tb_may_restore" = 0 ]; then
					txn_rollback_fail "$_tb_path" "not restored: changed by another process since this install wrote it" "$_tb_hint"
					continue
				fi
				_tb_why=
				case $_tb_kind in
				absent)
					rm -f -- "$_tb_dest" 2>/dev/null || _tb_why="could not remove it"
					;;
				*)
					_tb_why=$(txn_put_back "$_tb_n" "$_tb_kind" "$_tb_orig" "$_tb_dest") || :
					;;
				esac
				if [ -n "$_tb_why" ]; then
					txn_rollback_fail "$_tb_path" "not restored: $_tb_why" "$_tb_hint"
					continue
				fi
				_tb_after=$(txn_state "$_tb_dest")
				if [ "$_tb_after" = U ]; then
					txn_rollback_fail "$_tb_path" "not restored: its state is unknown after the restore" "$_tb_hint"
				elif [ "$_tb_after" != "$_tb_orig" ]; then
					txn_rollback_fail "$_tb_path" "not restored: verification after the restore failed" "$_tb_hint"
				fi
			done < "$_txn_records"
		fi
		# The transaction lives below STATEDIR.  Remove it after the backups
		# have been used but before the new directories, or STATEDIR and its
		# new parents cannot be empty when their turn comes.  When any path
		# was not restored the backups are the only copy of its original:
		# keep them.  A failed removal is reported, never hidden by "restored".
		_txn_kept=0
		if [ "$_txn_failed" = 1 ]; then
			[ -z "$_w" ] || _txn_kept=1
			[ -z "$_w" ] || printf 'rollback: the original copies are kept in %s (one per path above); nothing in it is deleted\n' "$_txn_dir"
		elif [ -n "$_w" ] && { [ -e "$_w" ] || [ -L "$_w" ]; }; then
			if ! rm -rf -- "$_w" 2>/dev/null || [ -e "$_w" ] || [ -L "$_w" ]; then
				txn_rollback_fail "$_w" "could not remove the private transaction directory"
			fi
		fi
		_sorted_dirs=$(printf '%s\n' "$_newdirs" | awk 'NF' | sort -ru)
		while read -r _dir; do
			[ -n "$_dir" ] || continue
			[ -e "$_txn_root$_dir" ] || [ -L "$_txn_root$_dir" ] || continue
			# a directory holding the kept backups stays
			if [ "$_txn_kept" = 1 ]; then
				case $_w/ in
				"$_txn_root$_dir"/*) continue ;;
				esac
			fi
			rmdir -- "$_txn_root$_dir" 2>/dev/null \
			    || txn_rollback_fail "$_dir" "not removed: could not remove the directory this install created"
		done <<EOF
$_sorted_dirs
EOF
		[ "$_txn_failed" = 1 ] || printf 'rollback: restored\n'
	fi
	exit "$_txn_rc"
}

install_stage() {
	_installing=1
	_src=$1
	_d=$2
	_pfx=$3
	_mode=${4:-root}
	# The allow-list reads the DESTDIR to know whether somebody else's
	# drm.ko is in the way, so it has to be the one being installed into.
	DESTDIR=$_d
	_own="-o root -g wheel"
	[ "$_mode" = user ] && _own=
	_man=$_d$STATEDIR/installed.manifest
	if [ "$_mode" = root ] && [ -n "$_d" ]; then
		[ "$(stat -f '%u' "$_d")" = 0 ] || die "refusing DESTDIR $_d as root: not owned by root"
	fi
	safe_parents "$_d" "$STATEDIR/x" "$_mode" || die "refusing $_d$STATEDIR: a directory on the way is a symbolic link or not root's"
	_manifest_pfx=$_pfx
	if [ -e "$_man" ] || [ -L "$_man" ]; then
		[ ! -L "$_man" ] || die "refusing $_man: symbolic link"
		_recorded=$(awk '$1 == "@prefix" { print $2; exit }' "$_man")
		[ -z "$_recorded" ] || _manifest_pfx=$_recorded
		[ "$_manifest_pfx" = "$_pfx" ] \
		    || die "install: PREFIX $_pfx differs from the recorded $_manifest_pfx; make deinstall PREFIX=$_manifest_pfx first"
	fi
	_newdirs=
	_dir=$STATEDIR
	while [ "$_dir" != / ] && [ ! -d "$_d$_dir" ]; do
		_newdirs="$_dir
$_newdirs"
		_dir=$(dirname -- "$_dir")
	done
	# The rollback is armed before anything is created, so a failure at any
	# later point (including making the private directory) cannot leak it.
	_w=
	_txn_root=$_d
	_txn_dir=
	_txn_records=
	_txn_intents=
	_txn_hints=0
	_txn_defer=0
	_txn_pending=0
	_txn_n=0
	_txn_active=1
	trap txn_exit EXIT
	trap 'txn_signal 1' HUP
	trap 'txn_signal 2' INT
	trap 'txn_signal 15' TERM
	mkdir -p -- "$_d$STATEDIR"
	_w=$(mktemp -d "$_d$STATEDIR/.install.XXXXXX") || die "cannot create a private directory in $_d$STATEDIR"
	_txn_dir=$_w/backups
	_txn_records=$_w/backup.list
	_txn_intents=$_w/intents
	mkdir -- "$_txn_dir"
	: > "$_txn_records"
	: > "$_txn_intents"
	# Save manifests before migration, which is itself rolled back if any
	# later validation or copy fails.
	txn_backup "$STATEDIR/installed.manifest"
	_old_manifest=$_pfx/share/$name/installed.manifest
	if [ -f "$_d$_old_manifest" ] && [ ! -L "$_d$_old_manifest" ]; then
		txn_backup "$_old_manifest"
	fi
	txn_backup /boot/modules/linker.hints
	migrate_manifest "$_d" "$_pfx" "$_mode" \
	    || die "install: migration refused; remove the planted file or check its owner"
	# migration wrote the new manifest and removed the old-place one
	txn_intend "$STATEDIR/installed.manifest" "$(txn_state "$_man")"
	txn_intend "$_old_manifest" "$(txn_state "$_d$_old_manifest")"
	_s=$_w/stage
	mkdir -- "$_s"
	tar -C "$_src" -cf - . | tar -C "$_s" -xpf - || die "cannot copy the stage"
	stage_files "$_s" > "$_w/list"
	[ -s "$_w/list" ] || die "the stage $_src is empty"
	_prev=$_w/prev
	: > "$_prev"
	if [ -f "$_man" ]; then
		[ ! -L "$_man" ] || die "refusing $_man: symbolic link"
		cp -- "$_man" "$_prev"
	fi
	while read -r _f; do
		path_ok "$_f" && allowed_path "$_f" "$_pfx" || die "refusing staged path $_f: not a file make install writes"
		if [ -L "$_s$_f" ]; then
			case $(readlink "$_s$_f") in
			''|*/*|*[!A-Za-z0-9._-]*) die "refusing staged link $_f -> $(readlink "$_s$_f")" ;;
			esac
		fi
		safe_parents "$_d" "$_f" "$_mode" || die "refusing $_d$_f: a directory on the way is a symbolic link or not root's"
		if [ -e "$_d$_f" ] || [ -L "$_d$_f" ]; then
			awk -v p="$_f" '$1 == p' "$_prev" | grep -q . || die "refusing to replace $_d$_f: make install did not write it"
			still_ours "$_d" "$_prev" "$_f" || die "refusing to replace $_d$_f: it changed since make install wrote it"
		fi
		txn_backup "$_f"
	done < "$_w/list"
	# Save files which a smaller stage would remove before creating anything.
	_stale=$(awk '$1 !~ /^@/ && $2 != "dir" { print $1 }' "$_prev" | sort -u)
	while read -r _f; do
		[ -n "$_f" ] || continue
		[ "$_f" = "$STATEDIR/installed.manifest" ] && continue
		grep -qxF -- "$_f" "$_w/list" && continue
		path_ok "$_f" && allowed_path "$_f" "$_manifest_pfx" && safe_parents "$_d" "$_f" "$_mode" || continue
		txn_backup "$_f"
	done <<EOF
$_stale
EOF
	# Directories this install creates are recorded ("path dir").
	while read -r _f; do
		_dir=$(dirname -- "$_f")
		while [ "$_dir" != / ] && [ ! -d "$_d$_dir" ]; do
			_newdirs="$_newdirs
$_dir"
			_dir=$(dirname -- "$_dir")
		done
		mkdir -p -- "$(dirname -- "$_d$_f")"
	done < "$_w/list"
	# Pending manifest: the previous lines plus a pending line (with the
	# sha256 or link target about to be written) for every staged path.
	{
		printf '@prefix %s\n' "$_pfx"
		cat "$_prev"
		while read -r _f; do
			pending_line "$_s" "$_f"
		done < "$_w/list"
		printf '%s\n' "$_newdirs" | awk 'NF { print $0 " dir" }'
	} | awk '!seen[$0]++' > "$_man.new"
	txn_intend "$STATEDIR/installed.manifest" "$(txn_state "$_man.new")"
	mv -f -- "$_man.new" "$_man"
	_install=$(mk_hook GB10_TEST_INSTALL /usr/bin/install "$_d") || die "install: refused the install test hook"
	_ln=$(mk_hook GB10_TEST_LN /bin/ln "$_d") || die "install: refused the ln test hook"
	_mktemp=$(mk_hook GB10_TEST_MKTEMP /usr/bin/mktemp "$_d") || die "install: refused the mktemp test hook"
	while read -r _f; do
		# Every file is written to a temporary neighbour and moved into place,
		# so the path itself is replaced atomically and is never absent.  The
		# name is chosen first (mktemp -u, which creates nothing), then
		# created exclusively (set -C for a file, ln -s for a link).  Only
		# after this run's own create succeeded is the neighbour recorded as
		# this run's write: "W" (any content found there at rollback is this
		# run's partial write) for a file, the exact link state for a link.
		# A create that fails because another file holds the name leaves that
		# file untouched, unrecorded, and another name is tried.  A signal
		# between the create and the record is held until the record is
		# written (txn_signal).
		_tries=0
		_tmp=
		_lt=
		[ ! -L "$_s$_f" ] || _lt=$(readlink "$_s$_f")
		while [ -z "$_tmp" ]; do
			_tries=$((_tries + 1))
			[ "$_tries" -le 10 ] || die "install: no free temporary name next to $_d$_f after 10 tries"
			_cand=$("$_mktemp" -u "$_d$_f.new.XXXXXX") || die "install: cannot choose a temporary name next to $_d$_f"
			_txn_defer=1
			if [ -n "$_lt" ]; then
				"$_ln" -s -- "$_lt" "$_cand" 2>/dev/null && _created=1 || _created=0
			else
				( set -C; : > "$_cand" ) 2>/dev/null && _created=1 || _created=0
			fi
			if [ "$_created" = 1 ]; then
				txn_created "${_cand#"$_d"}"
				if [ -n "$_lt" ]; then
					txn_intend "${_cand#"$_d"}" "L:$_lt"
				else
					txn_intend "${_cand#"$_d"}" W
				fi
				_tmp=$_cand
			fi
			_txn_defer=0
			[ "$_txn_pending" = 0 ] || exit "$_txn_pending"
			if [ "$_created" = 0 ]; then
				# a taken name is tried again; any other failure is final
				[ -e "$_cand" ] || [ -L "$_cand" ] \
				    || die "install: cannot create a temporary file next to $_d$_f"
			fi
		done
		if [ -z "$_lt" ]; then
			# shellcheck disable=SC2086
			"$_install" $_own -m "$(stat -f '%Lp' "$_s$_f")" -- "$_s$_f" "$_tmp" \
			    || die "install: cannot write $_d$_f"
		fi
		txn_intend "$_f" "$(txn_state "$_s$_f")"
		mv -f -h -- "$_tmp" "$_d$_f" || die "install: cannot replace $_d$_f"
	done < "$_w/list"
	# Files of the previous install that this stage no longer has.
	while read -r _f; do
		[ -n "$_f" ] || continue
		[ "$_f" = "$STATEDIR/installed.manifest" ] && continue
		grep -qxF -- "$_f" "$_w/list" && continue
		if ! path_ok "$_f"; then
			note "install: refusing manifest path $_f"
			continue
		fi
		if ! allowed_path "$_f" "$_manifest_pfx"; then
			note "install: refusing manifest path $_f: not a file make install writes"
			continue
		fi
		safe_parents "$_d" "$_f" "$_mode" || continue
		if still_ours "$_d" "$_prev" "$_f"; then
			txn_intend "$_f" A
			rm -f -- "$_d$_f" || die "install: cannot remove the obsolete $_d$_f"
		fi
	done <<EOF
$_stale
EOF
	{
		printf '@prefix %s\n' "$_pfx"
		while read -r _f; do
			manifest_line "$_d" "$_f"
		done < "$_w/list"
		printf '%s 444 %s -\n' "$STATEDIR/installed.manifest" "$(stat -f '%Su:%Sg' "$_d$STATEDIR")"
		awk '$2 == "dir"' "$_prev"
		printf '%s\n' "$_newdirs" | awk 'NF { print $0 " dir" }'
	} | awk '!seen[$0]++' > "$_man.new"
	txn_intend "$STATEDIR/installed.manifest" "$(txn_state "$_man.new")"
	mv -f -- "$_man.new" "$_man"
	chmod 444 "$_man"
	# kldxref refreshes linker.hints; in a DESTDIR its failure (for example
	# a staging tree without other modules) is reported, not fatal.  A live
	# kldxref failure is an install failure and therefore rolls back too.
	_kldxref=$(mk_hook GB10_TEST_KLDXREF /usr/sbin/kldxref "$_d") || die "install: refused the kldxref test hook"
	_txn_hints=1
	if [ -z "$_d" ]; then
		if "$_kldxref" /boot/modules; then
			# Only a state observed after a successful kldxref is a write of
			# this run.  A failure or interrupt never adopts whatever it finds.
			txn_intend /boot/modules/linker.hints "$(txn_state "$_d/boot/modules/linker.hints")"
		else
			die "install: kldxref /boot/modules failed"
		fi
	else
		if "$_kldxref" "$_d/boot/modules"; then
			txn_intend /boot/modules/linker.hints "$(txn_state "$_d/boot/modules/linker.hints")"
		else
			note "kldxref $_d/boot/modules failed (DESTDIR staging)"
		fi
	fi
	_txn_hints=0
	_txn_active=0
	trap - EXIT HUP INT TERM
	rm -rf -- "$_w"
}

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

do_clean() {
	setup
	[ -d "$WORK" ] || { note "clean: nothing to clean ($WORK does not exist)"; return 0; }
	ensure_work
	rm -rf -- "$WORK/build" "$WORK/stage"
	note "clean: removed $WORK/build and $WORK/stage (downloads kept)"
}

# test-install: the stock-install test (tests/install-e2e/run.sh) for this
# repository.  E2E_REPO_URL is what the guest clones (a mirror the test
# host serves; the GitHub URL is the default for a real user), E2E_REF
# overrides the default checkout HEAD (the mirror must carry that commit),
# and E2E_OS, E2E_ARCH, E2E_BACKEND and E2E_SSH choose the machine.
do_test_install() {
	setup
	_url=${MK_E2E_REPO_URL:-}
	[ -n "$_url" ] || _url=$(git -C "$repo" remote get-url origin 2>/dev/null || echo https://github.com/cloudbsdorg/nvidia-gb10-freebsd.git)
	_ref=${MK_E2E_REF:-}
	[ -n "$_ref" ] || _ref=$(git -C "$repo" rev-parse HEAD) || die "test-install: cannot resolve checkout HEAD"
	# the architecture defaults to the running one, so the test runs
	# where make runs; MK_E2E_ARCH still names another one
	_arch=${MK_E2E_ARCH:-}
	[ -n "$_arch" ] || _arch=$(hookarch)
	set -- --repo-url "$_url" \
	    --installed-manifest "$STATEDIR/installed.manifest" \
	    --expected-manifest tests/install-e2e/expected.manifest --load nvidia-drm \
	    --os "${MK_E2E_OS:-16.0-CURRENT}" --arch "$_arch" --backend "${MK_E2E_BACKEND:-vmm}"
	set -- "$@" --ref "$_ref"
	[ -z "${MK_E2E_SSH:-}" ] || set -- "$@" --ssh "$MK_E2E_SSH"
	# the licence settings reach the guest's make install-prereqs only when
	# the person running the test gave them (make test-install
	# ACCEPT_NVIDIA_LICENSE=1); without them the guest stops at the licence
	[ "${MK_ACCEPT_NVIDIA_LICENSE:-0}" != 1 ] || set -- "$@" --make-arg ACCEPT_NVIDIA_LICENSE=1
	[ "${MK_ACCEPT_ALL_LICENSES:-0}" != 1 ] || set -- "$@" --make-arg ACCEPT_ALL_LICENSES=1
	sh "$repo/tests/install-e2e/run.sh" "$@"
}

target=${1:-}
case $target in
preflight)
	shift
	while [ $# -gt 0 ]; do
		case $1 in
		--json) MK_JSON=1 ;;
		--purpose)
			[ $# -ge 2 ] || { echo "make.sh: --purpose needs a value" >&2; exit 2; }
			MK_PURPOSE=$2
			shift
			;;
		*) echo "make.sh: preflight: unknown argument $1" >&2; exit 2 ;;
		esac
		shift
	done
	do_preflight
	;;
install-prereqs) do_install_prereqs ;;
_install-prereqs-auto) do_install_prereqs auto ;;
_stage)
	setup
	stage
	;;
configure) do_configure ;;
build) do_build ;;
test) do_test ;;
install) do_install ;;
deinstall) do_deinstall ;;
test-install) do_test_install ;;
clean) do_clean ;;
_install-stage)
	# as root: the install step of make install; as a user: only into a
	# DESTDIR, the files keeping this user as owner (the tests use this)
	[ $# = 4 ] || die "usage: make.sh _install-stage STAGE DESTDIR PREFIX"
	if [ "$(id -u)" = 0 ]; then
		install_stage "$2" "$3" "$4"
	elif [ -n "$3" ]; then
		install_stage "$2" "$3" "$4" user
	else
		die "_install-stage without a DESTDIR runs as root"
	fi
	;;
_deinstall)
	[ $# = 3 ] || die "usage: make.sh _deinstall DESTDIR PREFIX"
	[ "$(id -u)" = 0 ] || die "_deinstall runs as root"
	deinstall_manifest "$2" root "$3"
	;;
_configure)
	[ $# = 2 ] || die "usage: make.sh _configure DESTDIR"
	[ "$(id -u)" = 0 ] || die "_configure runs as root"
	apply_config "$2"
	;;
_module-list) module_list ;;
_install-module-list) DESTDIR=$(destdir); install_module_list ;;
_next-steps)
	setup
	install_next_steps
	;;
_next-note)
	setup
	install_next_list installed
	install_next_note
	;;
_licence)
	setup
	ensure_work
	show_licence
	;;
_build-stamp)
	setup
	build_stamp
	;;
*)
	printf 'usage: sh scripts/make.sh preflight|install-prereqs|configure|build|test|install|deinstall|test-install|clean\n' >&2
	exit 2
	;;
esac
