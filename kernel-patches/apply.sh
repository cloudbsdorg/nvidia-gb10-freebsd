#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# apply.sh - apply the kernel patches in this directory to a FreeBSD source
# tree, in the order of the "series" file.
#
# Usage: sh apply.sh [-n] [-R] SRCDIR [PATCH ...]
#   SRCDIR   top of a FreeBSD source tree (the directory holding sys/).
#   PATCH    only these patches (entries of "series", <domain>/NN-<what>.diff);
#            default all.  To apply, name the first patches of the series; to
#            revert (-R), the top of the stack.
#   -n       dry run only: check every patch, change nothing.
#   -R       revert: take the patches out again, last one first.
#   -h       this help.
#
# The patches are a stack: a later one may change a file an earlier one
# adds.  So they are checked in order, on a scratch copy of the files they
# name, before the tree is touched: the ones that are already in the tree
# are found first (a patch that is in is reported and skipped, so running
# the script twice is harmless), then each of the others must apply to the
# result of the ones before it, with no fuzz and no rejected hunk.  If one
# does not, the script stops before it changes a single file and says which
# patch and which file.
#
# The script writes only the files the patches name inside SRCDIR, and a
# scratch directory .kernel-patches.XXXXXX that it removes when it ends: in
# SRCDIR, or in TMPDIR when that is set (so -n works on a tree that is
# read-only).  No backup (.orig) files, no reject (.rej) files, nothing in
# /tmp unless TMPDIR says so.  It needs
# patch(1) and nothing else; it does not need root.
#
# Exit status: 0 done (or nothing to do), 1 a patch does not apply or the
# tree is not usable, 2 usage error.

set -u

PATH=/usr/bin:/bin:/usr/sbin:/sbin
export PATH
LC_ALL=C
export LC_ALL

me=apply.sh
here=$(cd -- "$(dirname -- "$0")" && pwd) || exit 1
series=$here/series
scratch=

usage() {
	sed -n '/^# Usage:/,/^#   -h/p' "$0" | sed 's/^# \{0,1\}//'
}

die() {
	printf '%s: %s\n' "$me" "$*" >&2
	exit 1
}

cleanup() {
	[ -z "$scratch" ] || rm -rf -- "$scratch"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
trap 'exit 141' PIPE
trap 'exit 129' HUP

dry=0
reverse=0
while getopts nRh opt; do
	case $opt in
	n) dry=1 ;;
	R) reverse=1 ;;
	h) usage; exit 0 ;;
	*) usage >&2; exit 2 ;;
	esac
done
shift $((OPTIND - 1))
[ $# -ge 1 ] || { usage >&2; exit 2; }
src=$1
shift

command -v patch >/dev/null 2>&1 || die "patch(1) not found"
[ -f "$series" ] || die "no series file next to the script ($series)"
[ -d "$src" ] || die "$src: not a directory"
src=$(cd -- "$src" && pwd) || die "$src: cannot enter"
[ -f "$src/sys/conf/newvers.sh" ] && [ -f "$src/sys/sys/param.h" ] ||
    die "$src: not a FreeBSD source tree (no sys/conf/newvers.sh or sys/sys/param.h)"

# The patch names, in series order.
all=$(sed -e 's/#.*//' -e 's/[[:space:]]*$//' -e '/^$/d' "$series")
[ -n "$all" ] || die "series lists no patches"

if [ $# -gt 0 ]; then
	want=
	for p in "$@"; do
		printf '%s\n' "$all" | grep -qxF -- "$p" ||
		    die "$p: not in the series (see $series)"
		want="$want $p"
	done
	list=
	for p in $all; do
		case " $want " in
		*" $p "*) list="$list $p" ;;
		esac
	done
else
	list=$(printf '%s\n' "$all" | tr '\n' ' ')
fi

# Every path a patch names must stay inside the tree: relative, no "..".
for p in $list; do
	f=$here/$p
	[ -f "$f" ] || die "$p: listed in the series but missing"
	bad=$(sed -n -e 's/^--- \([^	]*\).*/\1/p' -e 's/^+++ \([^	]*\).*/\1/p' "$f" |
	    grep -v -e '^/dev/null$' |
	    sed 's|^[ab]/||' |
	    grep -e '^/' -e '^\.\./' -e '/\.\./' -e '^\.\.$' -e '/\.\.$')
	[ -z "$bad" ] || die "$p: refuses a path outside the tree: $bad"
done

# __FreeBSD_version of the tree, against the running kernel when this is
# FreeBSD.  A mismatch is a warning only: a tree for another machine is
# allowed, but it is usually a mistake.
tv=$(sed -n 's/^#define[[:space:]]*__FreeBSD_version[[:space:]]*\([0-9]*\).*/\1/p' \
    "$src/sys/sys/param.h")
printf '%s: tree %s (__FreeBSD_version %s)\n' "$me" "$src" "${tv:-unknown}"
if [ "$(uname -s)" = FreeBSD ]; then
	kv=$(uname -K)
	if [ "$kv" != "$tv" ]; then
		printf '%s: WARNING: the running kernel is %s (uname -K), the tree is %s;\n' \
		    "$me" "$kv" "${tv:-unknown}" >&2
		printf '%s: WARNING: a kernel built from this tree may not match your installed modules and world.\n' \
		    "$me" >&2
	fi
fi

# patch_in DIR FILE ARGS...: patch from the top of DIR, no backups, no
# fuzz, never interactive.  Prints patch's output; returns its status.
patch_in() {
	_d=$1
	_f=$2
	shift 2
	patch -d "$_d" -p1 -F 0 -f -r - -V none "$@" < "$_f" 2>&1
}

# clean OUT: 0 when patch said nothing about fuzz, a failure or a reversed
# patch.
clean() {
	! printf '%s\n' "$1" | grep -v '^|' | grep -qi -e 'fuzz' -e 'failed' -e 'reversed'
}

# paths FILE: the paths FILE changes or creates, one per line.
paths() {
	sed -n -e 's/^+++ b\/\([^	]*\).*/\1/p' "$1"
}

# new_files FILE: the paths FILE creates (its "--- /dev/null" entries).
new_files() {
	awk '/^--- \/dev\/null/ { n = 1; next }
	    n && /^\+\+\+ / { sub(/^\+\+\+ [ab]\//, ""); sub(/\t.*/, ""); print }
	    { n = 0 }' "$1"
}

# fresh DIR FILE: every file FILE creates is absent from DIR.  patch(1)
# would happily apply a new-file hunk on top of an existing file (empty
# context always matches), so this is checked by hand.
fresh() {
	for _n in $(new_files "$2"); do
		[ ! -e "$1/$_n" ] || return 1
	done
	return 0
}

# The whole series, in order: the state of the tree is read against all of
# it, whatever patches were named.
full=$(printf '%s\n' "$all" | tr '\n' ' ')

# gidx PATCH: the place of PATCH in the series, from 1.
gidx() {
	printf '%s\n' "$all" | grep -nxF -- "$1" | cut -d: -f1
}

# A scratch copy of every file the patches change that the tree already has.
# The patches are applied to this copy first, in order, so that a patch on
# top of another one is checked against the result of the first.  It is made
# under TMPDIR when that is set, else inside the tree; a tree that cannot be
# written is fine for -n when TMPDIR names a place that can.
scratch=$(mktemp -d "${TMPDIR:-$src}/.kernel-patches.XXXXXX") ||
    die "cannot make a scratch directory in ${TMPDIR:-$src} (set TMPDIR to a directory that can be written)"
mkscratch() {
	rm -rf -- "$scratch"
	mkdir -p -- "$scratch" || die "cannot make $scratch"
	for _mp in $full; do
		for _mn in $(paths "$here/$_mp"); do
			[ -f "$src/$_mn" ] || continue
			[ ! -e "$scratch/$_mn" ] || continue
			mkdir -p -- "$scratch/$(dirname "$_mn")" &&
			    cp -p -- "$src/$_mn" "$scratch/$_mn" || die "cannot copy $_mn"
		done
	done
}

# How many patches of the list are in the tree.  The patches are a stack, so
# the ones in are a prefix of the list: the last one that can be taken out of
# the tree as it is, is the last one in.
n=0
for p in $full; do n=$((n + 1)); done
in=0
i=$n
for p in $(printf '%s\n' $full | sed '1!G;h;$!d'); do
	if out=$(patch_in "$src" "$here/$p" -R --dry-run) && clean "$out"; then
		in=$i
		break
	fi
	i=$((i - 1))
done

# The patches 1..in must all come out, one after the other, on the scratch
# copy: a tree with only some of the earlier ones in is not a tree this
# script can work with.
mkscratch
partial=
if [ "$in" -gt 0 ]; then
	for p in $(printf '%s\n' $full | sed -n "1,${in}p" | sed '1!G;h;$!d'); do
		if ! out=$(patch_in "$scratch" "$here/$p" -R) || ! clean "$out"; then
			partial=$p
			break
		fi
	done
fi
if [ -n "$partial" ]; then
	printf '%s: %-46s IS ONLY PARTLY IN THE TREE\n' "$me" "$partial" >&2
	printf '%s: the tree has a later patch of the series, but this one cannot be taken out of it as it is;\n' "$me" >&2
	printf '%s: a patch was edited or applied by hand.  Put the tree back to a clean one (a fresh\n' "$me" >&2
	printf '%s: checkout or src.txz) and run again; -R cannot help while a patch is only partly in.\n' "$me" >&2
	printf '%s: stopped before changing anything in %s.\n' "$me" "$src" >&2
	exit 1
fi

if [ "$reverse" = 1 ]; then
	# Revert: the named patches that are in, last first.  They must be the
	# top of the stack: a patch cannot be taken out from under one that is
	# still in.
	todo=
	lo=0
	cnt=0
	for p in $list; do
		i=$(gidx "$p")
		if [ "$i" -gt "$in" ]; then
			printf '%s: %-46s not applied, nothing to revert\n' "$me" "$p"
		else
			printf '%s: %-46s dry run ok\n' "$me" "$p"
			todo="$p
$todo"
			cnt=$((cnt + 1))
			[ "$lo" -ne 0 ] || lo=$i
		fi
	done
	if [ "$cnt" -gt 0 ] && [ $((lo + cnt - 1)) -ne "$in" ]; then
		die "-R takes out the top of the stack: $in of $n patches are in, and the ones you named do not end at the top (name the patches above them too, or none to take all out)"
	fi
else
	# Apply: the patches not in, in order, each on the result of the ones
	# before it.  The scratch copy now holds the tree without the patches
	# that are in; put the real files back and go on from there.
	mkscratch
	todo=
	fail=0
	i=0
	nextgi=$((in + 1))
	for p in $list; do
		i=$(gidx "$p")
		if [ "$i" -le "$in" ]; then
			printf '%s: %-46s already applied, skipped\n' "$me" "$p"
			continue
		fi
		[ "$i" -eq "$nextgi" ] ||
		    die "$p: the patches before it in the series are not in the tree, and you did not name them"
		nextgi=$((nextgi + 1))
		out=
		if fresh "$scratch" "$here/$p" &&
		    out=$(patch_in "$scratch" "$here/$p" -N) && clean "$out"; then
			printf '%s: %-46s dry run ok\n' "$me" "$p"
			todo="$todo $p"
		else
			printf '%s: %-46s DOES NOT APPLY\n' "$me" "$p" >&2
			if ! fresh "$scratch" "$here/$p"; then
				for nf in $(new_files "$here/$p"); do
					[ ! -e "$scratch/$nf" ] ||
					    printf '    creates %s, which is already in the tree with other contents\n' "$nf" >&2
				done
			fi
			printf '%s\n' "$out" | grep -v '^|' | grep -i -e '^Patching file' -e 'failed' -e 'fuzz' \
			    -e "can't find" -e 'No file to patch' | sed "s/^/    /" >&2
			fail=1
			break
		fi
	done
	if [ "$fail" = 1 ]; then
		printf '%s: stopped before changing anything in %s.\n' "$me" "$src" >&2
		printf '%s: Check that the tree is a clean FreeBSD tree of a version listed in the series file\n' "$me" >&2
		if [ -d "$src/.git" ]; then
			printf '%s: (git -C %s status shows local changes),\n' "$me" "$src" >&2
		else
			printf '%s: (compare it with a freshly unpacked src.txz of the same version),\n' "$me" >&2
		fi
		printf '%s: then see "Troubleshooting" in %s/README.md.\n' "$me" "$here" >&2
		exit 1
	fi
fi

if [ "$dry" = 1 ]; then
	printf '%s: dry run: every patch checked, nothing changed\n' "$me"
	exit 0
fi
if [ -z "$todo" ]; then
	printf '%s: nothing to do\n' "$me"
	exit 0
fi

# Second pass: for real, in the same order.  The dry run passed, so a
# failure here means the tree changed under us; stop at once.
for p in $todo; do
	f=$here/$p
	if [ "$reverse" = 0 ]; then dir="-N"; else dir="-R"; fi
	if ! out=$(patch_in "$src" "$f" $dir); then
		printf '%s\n' "$out" >&2
		die "$p: failed after a clean dry run; the tree changed while this ran. The patches before it in this run are applied: take them out with sh $0 -R $src, then run again."
	fi
	if [ "$reverse" = 0 ]; then
		printf '%s: %-46s applied\n' "$me" "$p"
	else
		printf '%s: %-46s reverted\n' "$me" "$p"
		# a patch that created files leaves its empty directories behind
		for nf in $(new_files "$f"); do
			d=$(dirname "$nf")
			while [ "$d" != . ] && rmdir -- "$src/$d" 2>/dev/null; do
				d=$(dirname "$d")
			done
		done
	fi
done
printf '%s: done\n' "$me"
exit 0
