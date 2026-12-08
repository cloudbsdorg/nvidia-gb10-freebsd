#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# Native CUDA C1.4a (Track #2428).  Build and test a FRESH COPY OF THE INDEX,
# never the working tree.  Stage every new file and every edit before running.
# TMPDIR must name an existing scratch directory; never use the system /tmp.

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
case $TMPDIR in
/*) ;;
*) echo "libcuda_test: TMPDIR must be absolute" >&2; exit 99 ;;
esac
W=$(mktemp -d "$TMPDIR/libcuda-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM
unset CUDA_NATIVE_BACKEND CUDA_NATIVE_FAKE_PROFILE CUDA_VISIBLE_DEVICES
unset CUDA_NATIVE_FAKE_ENUM_DELAY_MS CUDA_NATIVE_FAKE_UUID_ERROR
unset CUDA_NATIVE_FAKE_UNSUPPORTED_COOPERATIVE

PASS=0
FAIL=0
SKIP=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
skip() { SKIP=$((SKIP + 1)); printf 'skip %s\n' "$1"; }
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}
run_case() {	# run_case NAME COMMAND [ARG ...]; retain output in the transcript
	_name=$1
	shift
	"$@" >"$W/case.out" 2>&1
	_rc=$?
	cat "$W/case.out"
	expect_rc "$_name" "$_rc" 0
}
# suite_files DIR: the files of this suite in the copy DIR: the runner and
# the parts it sources.  A check that reads the source of the suite reads
# all of it.
suite_files() {
	printf '%s\n' "$1/tests/libcuda_test.sh" "$1/tests/libcuda/suite"/*.sh
}

map_exports() {	# map_exports VERSION_MAP; one exported symbol per line
	awk '/^CUDA_1\.0 \{/{inside=1;next} /^\};/{inside=0}
	    inside && $1 ~ /^[A-Za-z_][A-Za-z0-9_]*;$/ { sub(/;$/, "", $1); print $1 }' "$1"
}


# The concerns of this suite, one file each, in the order they run.
. "$HERE/libcuda/suite/01_fresh_copy_and_base_toolchain.sh"
. "$HERE/libcuda/suite/02_bsd_make_builds.sh"
. "$HERE/libcuda/suite/03_c_c_and_version_oracles.sh"
. "$HERE/libcuda/suite/04_the_native_provider_against_libnvrm.sh"
. "$HERE/libcuda/suite/05_assertion_level_source_mutants.sh"
. "$HERE/libcuda/suite/06_cli_text_json_json_lines_and_schema.sh"
. "$HERE/libcuda/suite/07_validator_mutants_wrong_data_and_unknown_keywords_must_be_refused.sh"
. "$HERE/libcuda/suite/08_manuals_source_hygiene_and_licence_provenance.sh"
. "$HERE/libcuda/suite/09_the_table_of_the_control_code_points.sh"
. "$HERE/libcuda/suite/10_the_bounds_of_the_escaping.sh"
. "$HERE/libcuda/suite/11_the_count_of_the_profiles_of_the_fake_provider.sh"
. "$HERE/libcuda/suite/12_the_child_of_the_stress_case.sh"
. "$HERE/libcuda/suite/13_a_provider_that_cannot_select.sh"
. "$HERE/libcuda/suite/14_guards_of_the_nvrm_provider_negative_tests.sh"
