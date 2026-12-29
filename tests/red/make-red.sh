#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# make-red.sh - make red: the red set of the libraries (run.sh) and the red
# set of the PTX compiler (run-ptx.sh).  The last line says which of the two
# ran.  The PTX set needs a built compiler (RED_PTX_COMPILER, or
# CUDA_NATIVE_PTX_COMPILER); without one this ends with 2 and says what to
# set, never with 0: a run that left half of the set out is not a pass.
#   exit 0  both sets ran and every entry is red for its reason
#   exit 1  an entry now passes or is red for another reason
#   exit 2  an error, or the PTX set did not run
# TMPDIR names a scratch directory (default: work/tmp of the tree).

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/../.." && pwd)
if [ -z "${TMPDIR:-}" ]; then
	TMPDIR=$REPO/work/tmp
	mkdir -p "$TMPDIR" || exit 2
	export TMPDIR
fi

sh "$HERE/run.sh"
libs=$?
ptx=skipped
COMPILER=${RED_PTX_COMPILER:-${CUDA_NATIVE_PTX_COMPILER:-}}
if [ -n "$COMPILER" ] && [ -x "$COMPILER" ]; then
	sh "$HERE/run-ptx.sh"
	ptx=$?
fi

worst=$libs
if [ "$ptx" = skipped ]; then
	[ "$worst" -ge 2 ] || worst=2
	echo "make red: the library set ran (exit $libs); the PTX set did NOT run: set RED_PTX_COMPILER to nvptx-compile"
else
	[ "$ptx" -le "$worst" ] || worst=$ptx
	echo "make red: the library set ran (exit $libs) and the PTX set ran (exit $ptx)"
fi
exit "$worst"
