#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_toolchain_test.sh, part 13 of 18: fatbin payloads
# Sourced by cuda_native_toolchain_test.sh; not a program of its own.
#


# Direct tool checks pin the placeholder headers, unchanged payload after the
# separator, both image payloads, exact member metadata and diagnostics.
printf '.target sm_120\n// PTX payload\n.visible .entry ptx_marker() { ret; }\n' >"$W/direct.ptx"
CUDA_NATIVE_TRACE="$W/direct-ptxas.trace" "$SDK/bin/ptxas" -m64 -O3 \
    --gpu-name sm_120 --output-file "$W/direct.o" "$W/direct.ptx" >"$W/direct-ptxas.out" 2>&1
rc=$?
direct_sha=$(/sbin/sha256 -q "$W/direct.ptx")
sed -n '1,4p' "$W/direct.o" >"$W/direct.header" 2>/dev/null
sed '1,4d' "$W/direct.o" >"$W/direct.payload" 2>/dev/null
printf 'CUDA-NATIVE-STUB-CUBIN 1\narch=sm_120\nptx-sha256=%s\n---\n' "$direct_sha" >"$W/direct.expected-header"
[ $rc -eq 0 ] && cmp -s "$W/direct.expected-header" "$W/direct.header" &&
    cmp -s "$W/direct.ptx" "$W/direct.payload" && ! cmp -s "$W/direct.ptx" "$W/direct.o"
expect_rc "ptxas writes its cubin placeholder and preserves the PTX after ---" $? 0
sed 's/^\.target sm_120$/.target sm_120, debug/' "$W/direct.ptx" >"$W/debug-target.ptx"
"$SDK/bin/ptxas" -m64 -g --dont-merge-basicblocks --return-at-end \
    --gpu-name sm_120 --output-file "$W/debug-target.o" "$W/debug-target.ptx" \
    >"$W/debug-target.out" 2>"$W/debug-target.err"
rc=$?
[ $rc -eq 0 ] && grep -qx 'arch=sm_120' "$W/debug-target.o"
expect_rc "ptxas accepts clang's debug options and a .target debug suffix" $? 0
{
	printf '.target sm_120, debug\n'
	printf '.target sm_120\n'
} >"$W/two-targets.ptx"
"$SDK/bin/ptxas" -m64 --gpu-name sm_120 --output-file "$W/two-targets.o" \
    "$W/two-targets.ptx" >"$W/two-targets.out" 2>"$W/two-targets.err"
rc=$?
[ $rc -eq 1 ] && grep -q 'multiple .target lines' "$W/two-targets.err" &&
    [ ! -e "$W/two-targets.o" ]
expect_rc "ptxas counts a suffixed .target when refusing multiple targets" $? 0
sed 's/^\.target sm_120$/.target sm_121/' "$W/direct.ptx" >"$W/mismatch.ptx"
"$SDK/bin/ptxas" -m64 --gpu-name sm_120 --output-file "$W/mismatch.o" "$W/mismatch.ptx" \
    >"$W/mismatch.out" 2>"$W/mismatch.err"
rc=$?
[ $rc -eq 1 ] && grep -q 'sm_120' "$W/mismatch.err" && grep -q 'sm_121' "$W/mismatch.err" &&
    [ ! -e "$W/mismatch.o" ]
expect_rc "ptxas refuses a .target that differs from --gpu-name and names both" $? 0
# A cubin member must be one of our own cubins: a foreign binary is refused
# and never bundled.
printf 'ELF_PAYLOAD\n' >"$W/direct.elf"
"$SDK/bin/fatbinary" -64 --create "$W/foreign.fatbin" \
    --image3=kind=elf,sm=120,file="$W/direct.elf" \
    >"$W/foreign.out" 2>"$W/foreign.err"
rc=$?
[ $rc -eq 1 ] && [ ! -e "$W/foreign.fatbin" ] &&
    grep -q 'not a cuda-native cubin' "$W/foreign.err"
expect_rc "fatbinary refuses a foreign binary instead of bundling it" $? 0
CUDA_NATIVE_TRACE="$W/direct-fatbin.trace" "$SDK/bin/fatbinary" -64 \
    --create "$W/direct.fatbin" --image3=kind=elf,sm=120,file="$W/direct.o" \
    --image3=kind=ptx,sm=120,file="$W/direct.ptx" >"$W/direct-fatbin.out" 2>&1
rc=$?
[ $rc -eq 0 ] && [ -s "$W/direct.fatbin" ]
expect_rc "fatbinary writes a container for the cubin and the PTX" $? 0
"$SDK/bin/cuda-objdump" --json "$W/direct.fatbin" >"$W/direct.json" 2>&1
rc=$?
[ $rc -eq 0 ]
expect_rc "cuda-objdump reads the container fatbinary wrote" $rc 0
python3 -I - "$W/direct.json" "$W/direct.o" "$W/direct.ptx" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    doc = json.load(f)
members = doc["members"]
assert len(members) == 2, members
assert [m["kind"] for m in members] == ["cubin", "ptx"], members
assert [m["arch"] for m in members] == ["sm_120", "sm_120"], members
assert [m["format"] for m in members] == ["nvcubin/1", "ptx"], members
sizes = [len(open(path, "rb").read()) for path in sys.argv[2:]]
assert [m["size"] for m in members] == sizes, (members, sizes)
assert all(len(m["sha256"]) == 64 for m in members), members
PY
expect_rc "the container keeps both members with their sizes and hashes" $? 0
# A trace that cannot be written is a failure after the container is in
# place: the container stays, and the run ends with a diagnostic.
CUDA_NATIVE_TRACE="$W/no-such-directory/trace" "$SDK/bin/nvfatbin" -64 \
    --create "$W/trace-failed.fatbin" \
    --image3=kind=ptx,sm=120,file="$W/direct.ptx" \
    >"$W/trace-failed.out" 2>"$W/trace-failed.err"
rc=$?
[ $rc -eq 1 ] && [ -s "$W/trace-failed.fatbin" ] &&
    grep -q 'cannot append trace' "$W/trace-failed.err"
expect_rc "a trace that cannot be written leaves the container in place" $? 0
"$SDK/bin/cuda-objdump" --extract 0 "$W/direct-extracted.o" "$W/direct.fatbin" \
    >"$W/direct-extract.out" 2>&1
rc=$?
[ $rc -eq 0 ] && cmp -s "$W/direct.o" "$W/direct-extracted.o"
expect_rc "the container gives the cubin member back byte for byte" $? 0
cat "$CN"/fatbin/cnfatbin*.c >"$W/cnfatbin-all.c"
python3 -I - "$CN/fatbin/nvfatbin.c" "$W/cnfatbin-all.c" <<'PY'
import sys
nvfatbin = open(sys.argv[1], encoding="utf-8").read()
cnfatbin = open(sys.argv[2], encoding="utf-8").read()
# One read per image, and the hash is taken over the bytes that are stored.
assert nvfatbin.count("read_file(images[i].file") == 1, nvfatbin.count("read_file(images[i].file")
assert "cnfatbin_sha256_hex(inputs[i].data, inputs[i].size" in cnfatbin
assert "memcpy(out + members[i].image_offset, inputs[i].data" in cnfatbin
PY
expect_rc "fatbinary reads each image once and hashes the bytes it stores" $? 0
"$SDK/bin/ptxas" --version --json >"$W/ptxas-alias-version.json"
"$SDK/bin/fatbinary" --version --json >"$W/fatbinary-alias-version.json"
python3 -I - "$W/direct-ptxas.trace" "$W/direct-fatbin.trace" \
    "$W/ptxas-alias-version.json" "$W/fatbinary-alias-version.json" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    pt = [json.loads(line) for line in f if line.strip()]
with open(sys.argv[2], encoding="utf-8") as f:
    fb = [json.loads(line) for line in f if line.strip()]
with open(sys.argv[3], encoding="utf-8") as f:
    pt_version = json.load(f)
with open(sys.argv[4], encoding="utf-8") as f:
    fb_version = json.load(f)
assert len(pt) == 1 and len(fb) == 1
assert pt[0]["tool"] == pt_version["tool"] == "nvptxas"
assert fb[0]["tool"] == fb_version["tool"] == "nvfatbin"
assert pt[0]["schema"] == fb[0]["schema"] == 1
assert "version" not in pt[0] and "version" not in fb[0]
PY
expect_rc "each alias's trace tool matches its version JSON and uses schema 1" $? 0
