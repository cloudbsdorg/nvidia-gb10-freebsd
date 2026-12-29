#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# run.sh - the red set of the libraries: one test for every row of the CUDA
# coverage inventory (docs/coverage/native-cuda.jsonl) that says "missing".
#
# WHAT IT IS.  A missing row is a function, a form or a type the public
# documentation describes and this tree does not have yet.  Its red test is
# written now, from the documentation alone, and it must fail today for the
# reason that is recorded.  The normal suites stay green; this one passes
# only while every entry is red for its recorded reason.  When someone
# builds the function the entry says so ("now passes"), and the row moves to
# "covered" in the inventory, its entry moves out of the table.
#
# EXIT.  0: every entry is red for its recorded reason (or skipped with a
# stated reason).  1: an entry now passes, or is red for another reason than
# the recorded one.  2: an error: a table or contract that cannot be read, a
# library that does not build or open, a contract that cannot tell a right
# answer from a wrong one.  An entry that cannot be built is an error, never
# red.
#
# USAGE.  sh tests/red/run.sh [TABLE.tab ...]   (default: tests/red/*.tab)
#         TMPDIR must name an existing scratch directory.
#
# ADD A GROUP (a stranger needs this header only).
#  1. Make tests/red/<area>.tab.  Lines starting with # are comments.
#       @area  the area of the inventory (runtime_api, driver_api, ...)
#       @lib   the library the functions are looked up in
#              (libcudart.so.13 or libcuda.so.1)
#       @prelude  statements run before every contract (cuInit(0)==OK)
#     then one entry per line, six fields separated by |:
#       id | symbol | reason | section | promise | contract
#     id       the row of the inventory (runtime_api-0003).
#     symbol   the function the row is about.
#     reason   why it is red today, a code from a fixed list; the engine
#              reports the code it met and compares codes:
#                symbol-absent  the library does not export the function
#                not-supported  it is there and answers not-supported (801)
#                form-refused   the compiler refuses the PTX form
#                type-absent    the type or constant is not declared
#                effect-absent  the compiler accepts the form and it has no
#                               effect (a .maxnreg that does not cap the
#                               registers)
#              (the first two belong to this runner, the last three to the
#              compiler runner, tests/red/run-ptx.sh, which needs a built
#              compiler: RED_PTX_COMPILER).  make red runs both and says in
#              its last line which ran.  A row that cannot have a red test says why
#              in one sentence, and is not run:
#                no-known-path: <why>   nobody knows how to build it
#                needs-hardware: <why>  nothing about the row can be checked
#                  without the device: the call, its argument checks and what
#                  it submits to the fake backend can be, and then the row has
#                  a red test and no exemption.
#              The contract field of an exempt entry is a dash.
#     section  the section of the public documentation that describes it.
#     promise  one sentence of your own: what the documentation promises.
#     contract the judgement, a list of statements separated by ;
#       call:       name(arg, ...) == EXPECT
#                   arg: a number (k m g suffixes are powers of 1024), a
#                        constant (OK, INVALID_VALUE, NOT_SUPPORTED, ...
#                        see the table in red_probe.c), "text", &x (the
#                        address of the variable x, an output or a buffer of
#                        4096 bytes, zero at first), $x (the value of x).
#                   EXPECT: a number, a constant, * (any) or !0 (non-zero).
#       check:      x == N, x != N, x >= N, x <= N   (x:4 reads 4 bytes,
#                   x+8 starts at byte 8, x:4+8 both)
#       set:        set x:4+8 = N, or set x+32 = &y  (the address of y in a
#                   structure: a call that gets &x then writes y through it)
#     Variables are separate for every contract.  An output that is expected
#     to be zero must be set to something else first (set x = 99), or a
#     function that does nothing would satisfy the check.  Check each output
#     right after the call that writes it: the models answer call by call.
#     The contract has to call the function of its entry.  A name that has a
#     later version (cuCtxCreate_v2) is found by its first name.  Quotes
#     keep ; and & as text.  At most eight arguments, 64 checks.
#     The contract says what the function must return and leave once it
#     exists.  It must be sharp: it has to fail against a model that returns
#     success and does nothing, and against one that returns the right codes
#     and writes wrong values.  The engine checks that (--selftest) before
#     it looks at the library, and again in front of every entry in the
#     direct mode; a blunt contract is an error.
#  2. Take the ids out of the inventory's missing rows; tools/coverage-report
#     refuses a missing row that has no entry unless its id is in
#     tests/red/UNCOVERED, the list of rows that have neither an entry nor a
#     reason.  The list only loses entries against the main branch.  An
#     entry names the row's id and the row's function (the tool compares).
#  3. Run this script; fix what it reports; commit table and limit together.
# GENERATORS.  Rows that are alike (the twins of a stream-ordered function,
# the types of a library) are made by one template and a table, not by
# copies.  In a table:
#       @each K=V K=V K=V ...        the items: no blanks inside an item; V may
#                                    hold parts separated by / ({V1} {V2} ...)
#       an entry that uses {K} {V} {V1} {V2} {V3}
#       @end
#     The lines between @each and @end are repeated for every item.  The
#     expanded table is what the engine reads; an error names the line.

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/../.." && pwd)
: "${TMPDIR:?set TMPDIR to the scratch directory}"
W=$(mktemp -d "$TMPDIR/red-set.XXXXXXXX") || exit 2
trap 'rm -rf "$W"' EXIT INT TERM
unset CUDA_NATIVE_FAKE_PROFILE CUDA_VISIBLE_DEVICES
# the fake provider of libcuda: no card is needed, none is used
CUDA_NATIVE_BACKEND=fake
export CUDA_NATIVE_BACKEND

# RED_LIBDIR: a directory that already holds the libraries (the tests of
# the engine point it at a fixture); otherwise they are built here.
if [ -z "${RED_LIBDIR:-}" ]; then
	O=$W/obj
	mkdir -p "$O/libcuda" "$O/libcudart"
	(cd "$REPO/lib/libcuda" && MAKEOBJDIR="$O/libcuda" make CUDA_NATIVE_TESTING=yes) \
	    >"$W/build-libcuda.log" 2>&1 || {
		echo "error: libcuda does not build" >&2
		sed -n '1,30p' "$W/build-libcuda.log" >&2
		exit 2
	}
	(cd "$REPO/lib/libcudart" && MAKEOBJDIR="$O/libcudart" LIBCUDA_OBJ="$O/libcuda" make) \
	    >"$W/build-libcudart.log" 2>&1 || {
		echo "error: libcudart does not build" >&2
		sed -n '1,30p' "$W/build-libcudart.log" >&2
		exit 2
	}
	mkdir -p "$W/lib"
	cp "$O"/libcuda/libcuda.so.1 "$O"/libcudart/libcudart.so.13 "$W/lib/" || exit 2
	RED_LIBDIR=$W/lib
fi
# the libraries a library needs are looked up beside it
LD_LIBRARY_PATH=$RED_LIBDIR${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
export LD_LIBRARY_PATH

cc -std=gnu11 -Wall -Wextra -Werror -o "$W/red_probe" "$HERE/red_probe.c" -ldl || {
	echo "error: the engine does not build" >&2
	exit 2
}

if [ "$#" -eq 0 ]; then
	# every table but the one of the compiler (ptx.tab: run-ptx.sh)
	for _t in "$HERE"/*.tab; do
		[ "$(basename "$_t")" = ptx.tab ] || set -- "$@" "$_t"
	done
fi

# expand the generators of the tables into $W/tab
mkdir -p "$W/tab"
n=0
for t in "$@"; do
	n=$((n + 1))
	awk -f "$HERE/expand.awk" "$t" >"$W/tab/$n-$(basename "$t")" || {
		echo "error: $t: a generator cannot be expanded" >&2
		exit 2
	}
done
set -- "$W"/tab/*

"$W/red_probe" --selftest "$@" >"$W/selftest.out" 2>&1
rc=$?
grep -v '^selftest-ok' "$W/selftest.out"
[ "$rc" -eq 0 ] || { echo "error: a contract cannot tell right from wrong" >&2; exit 2; }
total=$(grep -c '^selftest-ok' "$W/selftest.out")

"$W/red_probe" "$RED_LIBDIR" "$@" >"$W/run.out" 2>&1
rc=$?
grep -v '^red-ok' "$W/run.out"
red=$(grep -c '^red-ok' "$W/run.out")
skipped=$(grep -c '^skipped' "$W/run.out")
echo "red set: $total entries, $red red for their reason, $skipped skipped, exit $rc"
exit "$rc"
