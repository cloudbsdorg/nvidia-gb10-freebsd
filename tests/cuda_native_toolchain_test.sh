#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_toolchain_test.sh - the cuda-native SDK tree (Track #2380,
# stage C1.1 #2425), on a FRESH COPY of the STAGED content (checkout-index;
# after a commit that is the commit).  Stage new files before running it.
# No GPU and no driver are needed: it checks that clang 23 (ports llvm23)
# accepts our --cuda-path tree and emits PTX for sm_120 and sm_121.
#
# Steps:
# - provenance of every file and the man page lint; these need no LLVM;
# - mksdk.sh builds the tree, keeps a failed run from leaving anything, and
#   refuses bad output directories and an LLVM older than 23;
# - clang finds the installation and includes every header of the tree;
# - device PTX for sm_120, sm_121, sm_120a, sm_121a from two kernels, checked
#   for target, version, entry and instructions;
# - host objects, full compiles for one or two architectures, a linked launch
#   that returns cudaErrorNotSupported, and schema-validated tool traces;
# - mutants of the tree and of the sources that the checks must notice.
#
# Every check prints "ok", "FAIL" or "skip".  The summary counts all three.
# Exit status: the number of failures
# (at most 76, so it never reads as 77), 77 when LLVM 23 is missing and
# every check that ran passed (the checks that need LLVM were skipped), 99
# when the setup failed (no fresh copy).
# Run: sh tests/cuda_native_toolchain_test.sh
# Env: LLVM (default /usr/local/llvm23), TMPDIR (scratch, default /tmp).
# CUDA_NATIVE_TEST_CHILD=1 marks a child run, which never starts another.
# CUDA_NATIVE_TEST_REPO overrides REPO for a child run from the staged copy.

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=${CUDA_NATIVE_TEST_REPO:-$(CDPATH= cd -- "$HERE/.." && pwd)}
LLVM=${LLVM:-/usr/local/llvm23}
export LLVM
CXX=$LLVM/bin/clang++

W=$(mktemp -d "${TMPDIR:-/tmp}/cuda-native-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

PASS=0
FAIL=0
SKIP=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
# skip_check NAME: record and print a skip without counting it as a pass.
# Time: O(1).  Space: O(1).
skip_check() { SKIP=$((SKIP + 1)); printf 'skip %s\n' "$1"; }
# expect_rc NAME RC WANT: rc captured by the caller on its own line before.
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}
# suite_files DIR: the files of this suite in the copy DIR: the runner and
# the parts it sources.  A check that reads the source of the suite reads
# all of it.
suite_files() {
	printf '%s\n' "$1/tests/cuda_native_toolchain_test.sh" \
	    "$1/tests/cuda_native_toolchain/suite"/*.sh
}

finish() {
	printf '%d passed, %d failed, %d skipped\n' "$PASS" "$FAIL" "$SKIP"
	[ "$FAIL" -le 76 ] || FAIL=76
	exit "$FAIL"
}

# The concerns of this suite, one file each, in the order they run.
. "$HERE/cuda_native_toolchain/suite/01_fresh_copy.sh"
. "$HERE/cuda_native_toolchain/suite/02_provenance.sh"
. "$HERE/cuda_native_toolchain/suite/03_man_page.sh"
. "$HERE/cuda_native_toolchain/suite/04_llvm_decision.sh"
. "$HERE/cuda_native_toolchain/suite/05_mksdk.sh"
. "$HERE/cuda_native_toolchain/suite/06_compiles.sh"
. "$HERE/cuda_native_toolchain/suite/07_source_mutants.sh"
. "$HERE/cuda_native_toolchain/suite/08_accepted_options.sh"
. "$HERE/cuda_native_toolchain/suite/09_tool_versions.sh"
. "$HERE/cuda_native_toolchain/suite/10_placeholders.sh"
. "$HERE/cuda_native_toolchain/suite/11_libcudart_and_schemas.sh"
. "$HERE/cuda_native_toolchain/suite/12_compile_traces.sh"
. "$HERE/cuda_native_toolchain/suite/13_fatbin_payloads.sh"
. "$HERE/cuda_native_toolchain/suite/14_tool_options.sh"
. "$HERE/cuda_native_toolchain/suite/15_link_and_run.sh"
. "$HERE/cuda_native_toolchain/suite/16_emit_llvm_refusal.sh"
. "$HERE/cuda_native_toolchain/suite/17_fatbin_refusals.sh"
. "$HERE/cuda_native_toolchain/suite/18_runtime_state.sh"
