#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcublas_stage_build_test.sh - the build of the stage: a plain `make` of libcublasLt and libcublas, with the defaults of the Makefiles
# (the four images 75 86 120 121, the scalar PTX) and the PTX compiler that the stage pins, from a CLEAN EXPORT of the commit (git archive
# of HEAD, so no file of the working tree that is not committed is built), then tests/libcublas/native_images_test.py on the two libraries.
# Why: a change of a device kernel can compile to PTX and still be refused by the native compiler (cublaslt_narrow once was), and a host-only
# suite does not see that.
#
# Needs CUDA_NATIVE_SDK (the SDK tree of mksdk.sh) and CUDA_NATIVE_PTX_COMPILER (nvptx-compile).  Without them the test SKIPS BY NAME and ends
# 77; with CUDA_NATIVE_STAGE_REQUIRED=1 (the run before a card tip) a missing one is a FAILURE (exit 1), never a skip.
#
# CUDA_NATIVE_STAGE_TREE names another tree-ish than HEAD (for a staged change that is not yet committed).
#
# Run: CUDA_NATIVE_SDK=DIR CUDA_NATIVE_PTX_COMPILER=PATH sh tests/libcublas_stage_build_test.sh
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
PASS=0 FAIL=0 SKIP=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
finish() { printf '%d passed, %d failed, %d skipped\n' "$PASS" "$FAIL" "$SKIP"; [ "$FAIL" -le 76 ] || FAIL=76; exit "$FAIL"; }

missing=
[ -n "$CUDA_NATIVE_SDK" ] && [ -x "$CUDA_NATIVE_SDK/bin/cuda-native-clang" ] || missing="$missing CUDA_NATIVE_SDK (the SDK tree of mksdk.sh)"
[ -n "$CUDA_NATIVE_PTX_COMPILER" ] && [ -x "$CUDA_NATIVE_PTX_COMPILER" ] || missing="$missing CUDA_NATIVE_PTX_COMPILER (nvptx-compile)"
if [ -n "$missing" ]; then
	if [ "$CUDA_NATIVE_STAGE_REQUIRED" = 1 ]; then
		bad "the stage build cannot run, and this run requires it:$missing"
		finish
	fi
	echo "skip the stage build of libcublas and libcublasLt needs:$missing"
	echo "     (the run before a card tip sets CUDA_NATIVE_STAGE_REQUIRED=1, which turns this skip into a failure)"
	echo "0 passed, 0 failed, 1 skipped"
	exit 77
fi

SCRATCH=${TMPDIR:-$REPO/tmp}
mkdir -p "$SCRATCH" || exit 99
W=$(mktemp -d "$SCRATCH/libcublas-stage.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
mkdir "$W/src" "$W/lt" "$W/blas" "$W/payload"

TREE=${CUDA_NATIVE_STAGE_TREE:-HEAD}
git -C "$REPO" archive "$TREE" lib tests/libcublas | tar -x -C "$W/src"
[ $? -eq 0 ] && ok "the commit is exported clean (git archive $TREE: lib and tests/libcublas)" || { bad "git archive of $TREE failed"; finish; }

JOBS=${JOBS:-6}
export CUDA_NATIVE_SDK CUDA_NATIVE_PTX_COMPILER
env MAKEOBJDIR="$W/lt" make -C "$W/src/lib/libcublas/lt" -j "$JOBS" all >"$W/lt.log" 2>&1
rc=$?
[ $rc -eq 0 ] && ok "libcublasLt builds with the defaults of its Makefile" || { bad "libcublasLt does not build (rc=$rc)"; tail -20 "$W/lt.log"; finish; }
env MAKEOBJDIR="$W/blas" LT_OBJ="$W/lt" make -C "$W/src/lib/libcublas" -j "$JOBS" all >"$W/blas.log" 2>&1
rc=$?
[ $rc -eq 0 ] && ok "libcublas builds with the defaults of its Makefile" || { bad "libcublas does not build (rc=$rc)"; tail -20 "$W/blas.log"; finish; }
if grep -q "NOT the recipe of the stage" "$W/lt.log" "$W/blas.log"; then
	bad "the build says it is not the recipe of the stage: the default of CB_SCALAR_PTX is not the stage's"
else
	ok "the default build is the recipe of the stage (no 'not the recipe' notice)"
fi
cp "$W/blas/libcublas.so.13" "$W/lt/libcublasLt.so.13" "$W/payload/" 2>/dev/null
env -u CUDA_NATIVE_PTX_COMPILER python3 "$W/src/tests/libcublas/native_images_test.py" "$W/payload" >"$W/images.log" 2>&1
rc=$?
[ $rc -eq 0 ] && ok "native_images_test.py: the images of 75, 86, 120 and 121 are in both libraries" || { bad "native_images_test.py failed (rc=$rc)"; tail -20 "$W/images.log"; }
finish
