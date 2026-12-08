#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# pageimport_test.sh - fake-driven userland test of
# driver/core/pageimport/nv_pageimport.h, the pure core of the cross-GPU
# buffer import (PRIME, Track #2228, docs/PRIME-IMPORT.md).
#
# The header turns a foreign buffer's scatter list into the array of
# vm_page pointers the RM's page-array descriptor wants, wires the pages
# for the RM, and backs the SGT entry points of the OS layer.  It has no
# kernel includes, so this test compiles it with a fake VM (an array of
# fake pages with a wire count and a "is managed RAM" flag) and checks:
#
#   (a) scatter-list to page-array conversion: whole pages (one entry,
#       several entries, an entry that spans several pages is expanded
#       page by page), a partial page, a non-zero offset, a page that is
#       not managed RAM (the first page, a later page of a multi-page
#       entry, a missing page pointer: the VRAM case), an empty list, an
#       empty size, a size over the KAPI's 32-bit limit, a size that
#       disagrees with the entries (both ways), a length sum that would
#       wrap, a too-small output array, bad arguments;
#   (b) wire and unwire balance: every wire count is back at its start
#       after the RM's teardown (the model of os_unlock_user_pages: one
#       unwire per page of the array); a wire that fails halfway leaves
#       no page wired; two registrations of one buffer wire twice and
#       unwire twice; an unwire of a page that is not wired is caught by
#       the fake;
#   (c) the SGT path (nv_dma_import_sgt, nv_register_sgt,
#       nv_unregister_sgt, nv_dma_release_sgt): a descriptor with a wrong
#       magic, a page count that disagrees with the RM's, or no pages is
#       refused; a registration fills EVERY physical address of the
#       output array, and a refused or failed one leaves it untouched
#       (the old nv_register_sgt returned success with nothing filled);
#       the hold/release of the owner is balanced on the success path,
#       on a registration that fails, and on a failure after a
#       registration.
#
# Controls: the same program is run against mutants of the header (no
# overflow check, no unwire, no rollback of a failed wire, a register
# that fills nothing, a release that is never called, ...); every mutant
# must fail it.  A control that passes means the test cannot see the
# defect.
#
# Run: sh tests/pageimport_test.sh
# Exit 0 and a final PASS line when every check passes; 1 otherwise.

set -u
ulimit -c 0

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd)
WORK=${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}
mkdir -p "$WORK/tmp"
export TMPDIR="$WORK/tmp"
HEADER=$REPO/driver/core/pageimport/nv_pageimport.h

TESTROOT=$(mktemp -d "$WORK/tmp/pageimport-test.XXXXXXXX") || exit 1
cleanup() { rm -rf "$TESTROOT"; }
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

PASSED=0
FAILED=0
ok() { PASSED=$((PASSED + 1)); printf 'ok   %s\n' "$1"; }
fail() { FAILED=$((FAILED + 1)); printf 'FAIL %s\n' "$1"; }

if [ ! -f "$HEADER" ]; then
	fail "missing core header: $HEADER"
	echo "pageimport_test: FAIL (passed $PASSED, failed $FAILED)"
	exit 1
fi


# The concerns of this suite, one file each, in the order they run.
. "$REPO/tests/pageimport/suite/01_test_program.sh"
. "$REPO/tests/pageimport/suite/02_controls.sh"
. "$REPO/tests/pageimport/suite/03_coverage_gate.sh"
