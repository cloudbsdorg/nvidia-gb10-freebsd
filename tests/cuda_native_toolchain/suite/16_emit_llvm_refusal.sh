#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_toolchain_test.sh, part 16 of 18: emit llvm refusal
# Sourced by cuda_native_toolchain_test.sh; not a program of its own.
#


# clang's device image for an -emit-llvm compile is an LLVM IR file, and
# only our own cubins are bundled, so the compile fails.  The real
# fatbinary runs here: a stub would hide the limitation the manual
# documents.
"$CXX" -O0 -g0 -x cuda --cuda-path="$SDK" --cuda-gpu-arch=sm_120 \
    -S -emit-llvm "$K/vector_add.cu" -o "$W/registered.ll" \
    >"$W/registered.log" 2>&1
rc=$?
[ $rc -ne 0 ] && [ ! -e "$W/registered.ll" ] &&
    grep -q 'not a cuda-native cubin' "$W/registered.log" &&
    grep -q 'fatbinary command failed' "$W/registered.log"
expect_rc "the -emit-llvm compile is refused with the named message" $? 0
sed -n 1,3p "$W/registered.log"

# Pin the call graph behind the manual: main calls push then the generated
# device stub; that stub pops the configuration before calling the runtime.
"$CXX" -O0 -g0 -x cuda --cuda-path="$SDK" --cuda-gpu-arch=sm_120 \
    --cuda-host-only -S -emit-llvm "$K/launch_main.cu" -o "$W/launch-order.ll" \
    >"$W/launch-order.log" 2>&1
rc=$?
[ $rc -eq 0 ] && python3 -I - "$W/launch-order.ll" <<'PY'
import re, sys
with open(sys.argv[1], encoding="utf-8") as f:
    ir = f.read()
def body(name):
    match = re.search(r"^define [^\n]*@" + re.escape(name) + r"\([^\n]*\).*?^}", ir, re.M | re.S)
    assert match is not None, name
    return match.group(0)
def calls(text):
    return [name for line in text.splitlines() if " call " in line or line.lstrip().startswith("call ")
            for name in re.findall(r"@([A-Za-z0-9_]+)\(", line)]
main = [name for name in calls(body("main"))
        if name in ("__cudaPushCallConfiguration", "__cudaPopCallConfiguration",
                    "cudaLaunchKernel") or "__device_stub__vadd" in name]
stub_name = next(name for name in main if "__device_stub__vadd" in name)
stub = [name for name in calls(body(stub_name))
        if name in ("__cudaPopCallConfiguration", "cudaLaunchKernel")]
assert main[:2] == ["__cudaPushCallConfiguration", stub_name], main
assert stub == ["__cudaPopCallConfiguration", "cudaLaunchKernel"], stub
PY
expect_rc "IR pins push, generated device stub, pop, then cudaLaunchKernel" $? 0
