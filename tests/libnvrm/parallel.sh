#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

objects=$T/objects.py

# Each worker owns its output and counters. Check wait as well as the
# counters so even a signal after the last check cannot look like success.
pending=
launching_worker=0
interrupted=
reap_interval=.01

interrupt_parts()
{
	interrupted=1
	# A signal can arrive between starting a worker and saving its group ID.
	[ "$launching_worker" -ne 0 ] || exit 1
}

# end_group PGID: end what is left of a worker's group after the worker is reaped.
end_group()
{
	while kill -KILL -- "-$1" 2>/dev/null; do sleep "$reap_interval"; done
}

cleanup_parts()
{
	trap '' HUP INT TERM
	local job pgid
	for job in $pending; do
		kill -KILL -- "-${job#*:}" 2>/dev/null
	done
	for job in $pending; do
		pgid=${job#*:}
		wait "$pgid" 2>/dev/null
		end_group "$pgid"
	done
	rm -rf "$W"
}

trap_parts()
{
	trap cleanup_parts EXIT
	trap interrupt_parts HUP INT TERM
}

part()
{
	launching_worker=1
	# FreeBSD sh gives each background job its own process group in monitor mode.
	set -m
	(
		PASS=0 FAIL=0
		label=$1
		if [ "$#" -gt 1 ]; then shift; fi
		"$@"
		printf '%d %d\n' "$PASS" "$FAIL" >"$W/$label.count"
	) >"$W/$1.results" 2>&1 &
	pending="$pending $1:$!"
	set +m
	launching_worker=0
	[ -z "$interrupted" ] || exit 1
	set -- $pending
	if [ "$#" -ge "$MUTANT_JOBS" ]; then finish_parts; fi
}

finish_parts()
{
	local job name status passed failed
	for job in $pending; do
		name=${job%:*}
		wait "${job#*:}"
		status=$?
		# A worker that died can leave its own commands behind.
		[ "$status" -eq 0 ] || end_group "${job#*:}"
		cat "$W/$name.results"
		if [ "$status" -ne 0 ] || ! read -r passed failed <"$W/$name.count" ||
		    [ $((passed + failed)) -eq 0 ]; then
			bad "$name: no result (rc=$status)"
		else
			PASS=$((PASS + passed))
			FAIL=$((FAIL + failed))
		fi
	done
	pending=
}

# libfiles DIR: the library's files under DIR, one path per line: its C files and
# headers, in any subdirectory (the sources sit in chips/<family>/ and platform/<arch>/),
# but not the public headers, the tools or the nvrm-info source.  The exclusions are relative
# to DIR, so a DIR that has a tool component in its own path is not emptied.
# libsrc DIR: the C files.  libcopy FROM TO: the whole library directory, tree and all, for
# the mutants (a source includes its headers by relative path).  libfind DIR FILE: the path
# of FILE under DIR, FILE being a path under DIR (it has a /) or a basename that exactly one
# file has; rc 1 when there is none, rc 2 when several have it.
libfiles() {
	(cd "$1" && find . \( -name '*.c' -o -name '*.h' \) -not -path './include/*' \
	    -not -path './tool/*' -not -path './nvrm-info/*' -not -path './gpu-smi/*' \
	    -not -name nvrm-info.c | sort | sed "s|^\./|$1/|")
}
libsrc() {
	libfiles "$1" | grep '\.c$' | grep -v '/nvrm_fake_profile_none\.c$'
	printf '%s\n' "$T/fixtures/nvrm_fake_profiles.c"
}
libcopy() {
	cp -R "$1/." "$2/" || return 1
}
libfind() {
	case "$2" in
	*/*) [ -f "$1/$2" ] && { printf '%s\n' "$1/$2"; return 0; }; return 1 ;;
	esac
	_hits=$(libfiles "$1" | awk -v want="/$2" '{ n = length($0) - length(want) + 1; if (n > 0 && substr($0, n) == want) print }')
	case "$_hits" in
	'') return 1 ;;
	*"
"*) return 2 ;;
	esac
	printf '%s\n' "$_hits"
}

prepare() {
	local set_name=$1
	shift
	python3 -I "$objects" prepare "$W/$set_name" "$MUTANT_JOBS" $CINC "$@" -- $LIBSRC >"$W/$set_name.log" 2>&1 ||
	    { bad "$set_name library build"; head "$W/$set_name.log"; }
}

mutant_flags() {
	printf '%s\n' "-pthread -I$1 -I$1/include -I$T -I$T/fixtures -I$L/../cuda-native/fatbin -std=gnu11 -w -DNVRM_TEST_FAIL_FAST -DNVRM_FAULT_INJECT -I$OGKM/src/common/sdk/nvidia/inc -I$OGKM/src/common/sdk/nvidia/inc/ctrl -I$OGKM/src/nvidia/arch/nvalloc/unix/include"
}

# mutant NAME FILE SED-EXPR TEST
mutant() {
	part "mutant-$1" run_mutant "$@"
}

mutant_deadline=300
kill_grace=1
run_mutant() {
	MD=$W/mutsrc.$1
	trap 'rm -rf "$MD"' EXIT
	changes=
	mkdir "$MD" && libcopy "$L" "$MD" || { bad "mutant $1: the library copy failed"; return; }
	# FILE: a path under the library or a unique basename; several joined by + (the edit
	# is made in each, and has to change each)
	for _f in $(printf '%s' "$2" | tr + ' '); do
		_p=$(libfind "$MD" "$_f"); _rc=$?
		case $_rc in
		1) bad "mutant $1: no file $_f in the library"; return ;;
		2) bad "mutant $1: several files are called $_f: name the path"; return ;;
		esac
		changes="$changes $L/${_p#"$MD"/}"
		sed -i .orig "$3" "$_p" || { bad "mutant $1: editing $_f failed"; return; }
		if cmp -s "$_p" "$_p.orig"; then bad "mutant $1: the edit did not apply to $_f"; return; fi
	done
	build_mutant "$1" "$4"
}
build_mutant() {
	# the managed session tests wrap the lock of the session
	case $2 in
	managed_test) link=-Wl,--wrap=pthread_mutex_lock ;;
	# the fake's engine-thread start is made to fail by the channel tests
	chan_test) link=-Wl,--wrap=pthread_create ;;
	*) link= ;;
	esac
	inputs=$(python3 -I "$objects" mutant "$W/fault" "$L" "$MD" "$T/$2.c" $changes) &&
	    cc $(mutant_flags "$MD") $link -o "$MD/t" $inputs >"$MD/cc.log" 2>&1 ||
	    { bad "mutant $1: does not compile"; return; }
	# Keep any core dump in this worker's private directory.
	cd "$MD" || { bad "mutant $1: missing directory"; return; }
	# A mutant that itself exits with status 124 through 127 still fails the suite.
	timeout -k "$kill_grace" "$mutant_deadline" ./t >/dev/null 2>&1
	case $? in
	0) bad "mutant SURVIVED: $1" ;;
	124|137) bad "mutant $1: timed out" ;;
	125|126|127) bad "mutant $1: could not run" ;;
	*) ok "mutant killed: $1" ;;
	esac
}
