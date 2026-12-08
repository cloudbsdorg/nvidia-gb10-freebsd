#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libnvrm_test.sh - the whole libnvrm suite (Track #2378, memory #2419), on a FRESH COPY
# of the STAGED content (checkout-index; after a commit that is the commit),
# built out of tree with base LLD.  Stage new files before running it.  No
# hardware and no loaded driver are needed: the fake backend and a scripted
# kernel stand in; the live proof is tests/libnvrm/boot_nvrm_info.sh in a test boot.
#
# Steps: toolchain; library and tool build (schema drift check in the build);
# core + fake unit tests at 100% line and branch coverage; RM backend tests
# against the scripted kernel; memory and VA (mem_test on the fake software
# GPU, rm_mem_test against a multi-session scripted kernel), each at 100%;
# Capsicum tests; JSON output of every mode
# validated against the schema; validator and gate mutants; frozen identifiers
# (reason ids, error codes, sources and capability names only grow); CLI behaviour;
# core lint and its plant; no Linux dependency; man pages; install layout.
#
# Every check prints "ok" or "FAIL"; the exit status is the number of failures.
# Run: sh tests/libnvrm_test.sh        (OGKM=... to point at the NVIDIA headers)

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
GB10=${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}
TAG=$(awk '$1 == "ogkm_tag" { print $2 }' "$REPO/SOURCES")
OGKM=${OGKM:-$GB10/sources/open-gpu-kernel-modules-$TAG}
SYSDIR=${SYSDIR:-/usr/src/sys}
mkdir -p "$GB10/tmp" || exit 1
W=$(mktemp -d "$GB10/tmp/libnvrm-test.XXXXXXXX") || exit 1
trap 'rm -rf "$W"' EXIT INT TERM
unset NVRM_BACKEND NVRM_FAKE_PROFILE NVRM_FAKE_FAIL NVRM_TEST_SKIP NVRM_TEST_ONLY

PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
# covgate FILE...: the coverage gate over an llvm-cov export on stdin.  An empty
# export (llvm-cov missing, or it failed: its messages are in $W/cov.err) is a
# FAIL line that says so, not a Python traceback.
covgate() {
	_cg=$(cat)
	if [ -z "$_cg" ]; then
		echo "FAIL coverage tool: no coverage export (llvm-profdata or llvm-cov failed or is missing; llvm-cov is $(command -v llvm-cov || echo 'not found') $(llvm-cov --version 2>/dev/null | sed -n 's/.*LLVM version //p' | sed -n 1p)): $(tail -c 400 "$W/cov.err" 2> /dev/null | tr '\n' ' ')"
		return 3
	fi
	printf '%s' "$_cg" | python3 -I "$T/coverage_gate.py" "$@"
}
# expect NAME RC WANT: rc captured by the caller on its own line before.
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}

[ -d "$OGKM/src/common/sdk/nvidia/inc" ] || {
	echo "libnvrm_test: NVIDIA headers not found at $OGKM (run scripts/fetch-sources.sh)" >&2
	exit 99
}
if [ ! -f "$SYSDIR/sys/param.h" ]; then
	bad "kernel header check: $SYSDIR is not a FreeBSD sys tree; set SYSDIR=..."
	exit 1
fi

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


# The concerns of this suite, one file each, in the order they run.
. "$HERE/libnvrm/suite/01_fresh_copy_toolchain_and_build.sh"
. "$HERE/libnvrm/suite/02_unit_tests_with_coverage.sh"
. "$HERE/libnvrm/suite/03_source_mutants.sh"
. "$HERE/libnvrm/suite/04_json_modes_against_the_schema.sh"
. "$HERE/libnvrm/suite/05_frozen_identifiers.sh"
. "$HERE/libnvrm/suite/06_cli.sh"
. "$HERE/libnvrm/suite/07_testboot_proof_script.sh"
. "$HERE/libnvrm/suite/08_boot_proof_against_the_board.sh"
. "$HERE/libnvrm/suite/09_core_lint_and_no_linux.sh"
. "$HERE/libnvrm/suite/10_header_version_symbols_and_registries.sh"
. "$HERE/libnvrm/suite/11_man_pages.sh"
. "$HERE/libnvrm/suite/12_docs_promise_the_code.sh"
. "$HERE/libnvrm/suite/13_install_layout.sh"
