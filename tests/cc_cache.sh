#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cc_cache.sh - the compiler of a test suite whose programs hold the sources of
# a library.  Installed as "cc" in front of PATH by the suite (see par_frame.sh).
#
# Every test program of such a suite is built from the sources of the library
# and one test, so the same sources are needed again for each program and each
# mutant.  This compiler makes an object of a source of the library once for
# each set of flags and uses it from then on: the key of an object is the
# compiler itself (its path, its version text and the checksum of its file), the
# flags of the compile (the include directories by the content of their
# headers) and the text of the source after the preprocessor, which holds every
# header it reads.  Another compiler, or the same one after an upgrade, never
# gets the objects of the old one.  A mutant that changes one file makes one
# object, the others are the ones every program uses.  A command with no source
# of the library, or with -c, -E or -S, runs the real compiler as it is.
# Several suites may use one directory at the same time: an object is written
# under another name and moved into place, and a suite takes a hard link to the
# objects it uses, so that the removal of an old object (par_frame.sh) never
# takes one away from a link that is running.
#   CC_CACHE_REAL     the real compiler
#   CC_CACHE_DIR      the directory of the objects
#   CC_CACHE_NAMES    the names of the sources of the library, blanks around each
#   CC_CACHE_SKIP     a directory whose sources are never taken for the library's
#   CC_CACHE_FANOUT   how many objects are made at the same time
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin

# --cc-cache-prune MAX_MB: keep the directory of the objects near that size.  The
# objects used longest ago go first; one younger than the grace is never taken
# (a run that has just made it may not have linked it yet), so the directory can
# stand above the size while runs are active; what a killed
# compile left behind goes when it is stale.  Run by par_frame.sh at the start
# and the end of a run on a directory that was named, never on a private one.
#   CC_CACHE_GRACE_SECONDS, CC_CACHE_STALE_MINUTES   the two ages
CACHE_GRACE_SECONDS_DEFAULT=300
CACHE_STALE_MINUTES_DEFAULT=60
if [ "${1:-}" = --cc-cache-prune ]; then
	: "${CC_CACHE_DIR:?}"
	case ${2:-} in ''|*[!0-9]*) echo "cc_cache: --cc-cache-prune MAX_MB" >&2; exit 2 ;; esac
	_grace=${CC_CACHE_GRACE_SECONDS:-$CACHE_GRACE_SECONDS_DEFAULT}
	_stale=${CC_CACHE_STALE_MINUTES:-$CACHE_STALE_MINUTES_DEFAULT}
	find "$CC_CACHE_DIR" -maxdepth 1 -name '*.tmp' -type f -mmin +"$_stale" -exec rm -f {} + 2>/dev/null
	find "$CC_CACHE_DIR" -maxdepth 1 -name 'key.*' -type d -mmin +"$_stale" -exec rm -rf {} + 2>/dev/null
	find "$CC_CACHE_DIR" -maxdepth 1 -name '*.o' -type f -exec stat -f '%m %z %N' {} + 2>/dev/null |
	    sort -n |
	    awk -v max=$(( $2 * 1048576 )) -v limit=$(( `date +%s` - _grace )) '
		{ t[NR] = $1; s[NR] = $2; $1 = $2 = ""; sub(/^  */, ""); f[NR] = $0; total += s[NR] }
		END { for (i = 1; i <= NR && total > max && t[i] <= limit; i++) { print f[i]; total -= s[i] } }' |
	    while IFS= read -r _old; do rm -f -- "$_old"; done
	exit 0
fi
: "${CC_CACHE_REAL:?}" "${CC_CACHE_DIR:?}"

plain=0
for a in "$@"; do
	case $a in
	*" "*|*"	"*|-c|-E|-S) plain=1 ;;
	esac
done
is_lib_source() {
	case $1 in
	*.c) ;;
	*) return 1 ;;
	esac
	case $1 in "${CC_CACHE_SKIP:-/nonexistent}"/*) return 1 ;; esac
	n=$(basename "$1")
	case "${CC_CACHE_NAMES:-}" in *" $n "*) return 0 ;; esac
	return 1
}
if [ "$plain" -eq 0 ]; then
	for a in "$@"; do
		if is_lib_source "$a"; then plain=2; break; fi
	done
fi
[ "$plain" -eq 2 ] || exec "$CC_CACHE_REAL" "$@"

# The identity of the compiler: path, version text and the checksum of the file.
# The checksum of a large binary is made once for each (path, size, time) and
# kept next to the objects.
compiler_id() {
	_real=`command -v "$CC_CACHE_REAL"` || _real=$CC_CACHE_REAL
	_real=`realpath "$_real" 2>/dev/null || echo "$_real"`
	_st=`stat -f '%z %m' "$_real" 2>/dev/null || stat -c '%s %Y' "$_real" 2>/dev/null`
	_stamp=$CC_CACHE_DIR/cc-id.`printf '%s %s' "$_real" "$_st" | sha256`
	if [ -f "$_stamp" ]; then cat "$_stamp"; return; fi
	_id=`{ printf '%s\n' "$_real"; "$_real" --version 2>&1; sha256 <"$_real"; } | sha256`
	printf '%s\n' "$_id" >"$_stamp.$$.tmp" && mv "$_stamp.$$.tmp" "$_stamp"
	printf '%s\n' "$_id"
}
srcs= other= flags= link= out= dirs=
while [ $# -gt 0 ]; do
	case $1 in
	-o) out=$2; shift ;;
	-l*|-L*|-Wl,*|-shared|-static|-rdynamic|-pie) link="$link $1" ;;
	-I*) dirs="$dirs ${1#-I}"; flags="$flags $1" ;;
	*.c)
		if is_lib_source "$1"; then srcs="$srcs $1"; else other="$other $1"; fi ;;
	*) flags="$flags $1" ;;
	esac
	shift
done
key0=$(for a in $flags; do case $a in -I*) ;; *) echo "$a" ;; esac; done)
fan=${CC_CACHE_FANOUT:-1}
# The key of an object: the flags of the compile (the directories of the headers
# are not among them) and the text of the source after the preprocessor, which
# holds every header it reads, whatever directory it was found in.
kd=$(mktemp -d "$CC_CACHE_DIR/key.XXXXXXXX") || exit 99
trap 'rm -rf "$kd"' EXIT
i=0 n=0 pids=
for s in $srcs; do
	i=$((i + 1))
	# The text is made into a file first and its status is read before it is hashed:
	# a source that no longer preprocesses must not be given the object it had.
	( if "$CC_CACHE_REAL" $flags -E -P "$s" >"$kd/$i.i" 2>"$kd/$i.err"; then
		sha256 <"$kd/$i.i" >"$kd/$i"
	else
		: >"$kd/$i.bad"
	fi ) &
	pids="$pids $!"
	n=$((n + 1))
	if [ "$n" -ge "$fan" ]; then
		for p in $pids; do wait "$p"; done
		n=0 pids=
	fi
done
for p in $pids; do wait "$p"; done
i=0
for s in $srcs; do
	i=$((i + 1))
	if [ -f "$kd/$i.bad" ]; then
		echo "cc_cache: $s does not preprocess; no object is used for it" >&2
		cat "$kd/$i.err" >&2
		exit 1
	fi
done
objs= todo= i=0
flagkey=$({ compiler_id; printf '%s\n' "$key0"; } | sha256)
for s in $srcs; do
	i=$((i + 1))
	k=$(cat "$kd/$i")
	o=$CC_CACHE_DIR/$flagkey-$k-$(basename "$s").o
	objs="$objs $kd/$i.o"
	# a hit is touched, so that the oldest objects are the ones to remove, and
	# linked, so that it stays whatever happens to the name
	if [ -f "$o" ] && ln "$o" "$kd/$i.o" 2>/dev/null; then
		touch "$o" 2>/dev/null
	else
		todo="$todo $i:$o:$s"
	fi
done
n=0 bad=0 pids=
for t in $todo; do
	i=${t%%:*} r=${t#*:}
	o=${r%%:*} s=${r#*:}
	(
	    "$CC_CACHE_REAL" $flags -c "$s" -o "$o.$$.$i.tmp" &&
	        ln "$o.$$.$i.tmp" "$kd/$i.o" && mv "$o.$$.$i.tmp" "$o"
	) &
	pids="$pids $!"
	n=$((n + 1))
	if [ "$n" -ge "$fan" ]; then
		for p in $pids; do wait "$p" || bad=1; done
		n=0 pids=
	fi
done
for p in $pids; do wait "$p" || bad=1; done
[ "$bad" -eq 0 ] || exit 1
if [ -n "$out" ]; then
	"$CC_CACHE_REAL" $flags $other $objs $link -o "$out"
else
	"$CC_CACHE_REAL" $flags $other $objs $link
fi
exit $?
