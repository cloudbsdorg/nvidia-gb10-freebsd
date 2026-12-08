#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_toolchain_test.sh, part 3 of 18: man page
# Sourced by cuda_native_toolchain_test.sh; not a program of its own.
#


# ---- man page (no LLVM needed) ---------------------------------------------
MAN=$CN/man/cuda-native-toolchain.7
# The man page states the failure cap of finish(); keep them the same.
cap=$(sed -n 's/^	\[ "\$FAIL" -le \([0-9]*\) \] || FAIL=\1$/\1/p' "$SRC/tests/cuda_native_toolchain_test.sh")
[ -n "$cap" ] && [ "$cap" -lt 77 ] && grep -q "capped at $cap" "$MAN" &&
    grep -q "^# (at most $cap," "$SRC/tests/cuda_native_toolchain_test.sh"
expect_rc "the man page and test header state the failure cap of this test (${cap:-none})" $? 0
mandoc -T lint -W warning "$MAN" >"$W/mandoc.out" 2>&1
rc=$?
[ $rc -eq 0 ] && [ ! -s "$W/mandoc.out" ]
expect_rc "cuda-native-toolchain.7 is mandoc -T lint -W warning clean" $? 0
[ -s "$W/mandoc.out" ] && sed -n 1,10p "$W/mandoc.out"
python3 -I - "$CN/man/libcudart-stub.3" <<'PY'
import sys
with open(sys.argv[1], encoding="utf-8") as f:
    text = f.read()
paragraph = text.split("For a kernel launch written", 1)[1].split(".Pp", 1)[0]
words = ("__cudaPushCallConfiguration", "device stub",
         "__cudaPopCallConfiguration", "cudaLaunchKernel")
positions = [paragraph.find(word) for word in words]
assert all(pos >= 0 for pos in positions)
assert positions == sorted(positions) and len(set(positions)) == len(positions)
PY
expect_rc "libcudart-stub.3 documents push, device stub, pop, then launch" $? 0
python3 -I - "$MAN" <<'PY'
import sys
with open(sys.argv[1], encoding="utf-8") as f:
    text = f.read()
synopsis = text.split(".Nm clang++", 2)[2].split(".Sh DESCRIPTION", 1)[0]
for option in (".Fl L Ns Ar outdir/lib64", ".Fl l Ns Cm cudart",
               ".Fl Wl,-rpath, Ns Qq $PWD/ Ns Ar outdir/lib64"):
    assert option in synopsis, option
PY
expect_rc "the full-link SYNOPSIS supplies library path, libcudart and rpath" $? 0
grep -q '^\.Op Fl m64$' "$CN/man/nvptxas.1"
expect_rc "nvptxas(1) marks -m64 as an optional compatibility flag" $? 0
grep -q '^\.Op Fl 64$' "$CN/man/nvfatbin.1"
expect_rc "nvfatbin(1) marks -64 as an optional compatibility flag" $? 0
! grep -q 'schema-checked' "$MAN" && grep -q 'events that conform to' "$MAN"
expect_rc "the runtime manual says trace events conform to, not are checked by, a schema" $? 0
