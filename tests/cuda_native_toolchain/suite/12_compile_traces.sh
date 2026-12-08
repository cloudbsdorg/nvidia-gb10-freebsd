#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_toolchain_test.sh, part 12 of 18: compile traces
# Sourced by cuda_native_toolchain_test.sh; not a program of its own.
#


# full_obj TAG [clang CUDA options...]: compile launch_main.cu completely and
# capture both tool stubs' JSONL records in TAG.trace.
full_obj()
{
	_full_tag=$1
	shift
	: >"$W/$_full_tag.trace"
	PATH="$SDK/bin:$PATH" CUDA_NATIVE_TRACE="$W/$_full_tag.trace" \
	    "$CXX" -O2 -Werror -x cuda --cuda-path="$SDK" "$@" \
	    -c "$K/launch_main.cu" -o "$W/$_full_tag.o" \
	    >"$W/$_full_tag.log" 2>&1
}

full_obj full120 --cuda-gpu-arch=sm_120
expect_rc "launch_main: full compile for sm_120" $? 0
full_obj fullg -g --cuda-gpu-arch=sm_120
expect_rc "launch_main: full -g compile for sm_120" $? 0
container_magic=$(printf '\020\377\020\255')
[ -f "$W/full120.o" ] && grep -q -a -F "$container_magic" "$W/full120.o" &&
    ! grep -q -a -F 'NVFATBIN-STUB-1' "$W/full120.o"
expect_rc "the full object embeds the cuda-native fatbin container, not the old NV-prefixed magic" $? 0
full_obj full121 --cuda-gpu-arch=sm_121
expect_rc "launch_main: full compile for sm_121" $? 0
full_obj fulltwo --cuda-gpu-arch=sm_120 --cuda-gpu-arch=sm_121
expect_rc "launch_main: one full compile for sm_120 and sm_121" $? 0
full_obj fulllegacy --no-offload-new-driver --cuda-gpu-arch=sm_120
expect_rc "launch_main: full compile with the old driver keeps ELF and PTX" $? 0

# check_trace TAG PT_COUNT ARCHES MEMBERS KINDS: split mixed JSONL by tool,
# prove the observed call/member/architecture sequence, then validate each
# record with the repository's deliberately small JSON Schema validator.
check_trace()
{
	_ct_tag=$1
	python3 -I - "$W/$_ct_tag.trace" "$W/$_ct_tag.ptxas" "$W/$_ct_tag.fatbin" \
	    "$2" "$3" "$4" "$5" <<'PY'
import json, sys
trace, pt_name, fb_name = sys.argv[1:4]
pt_count = int(sys.argv[4])
arches = sys.argv[5].split(",")
members = int(sys.argv[6])
kinds = sys.argv[7].split(",")
with open(trace, encoding="utf-8") as f:
    records = [json.loads(line) for line in f if line.strip()]
pt = [r for r in records if r.get("tool") == "nvptxas"]
fb = [r for r in records if r.get("tool") == "nvfatbin"]
assert len(records) == len(pt) + len(fb)
assert all(r.get("schema") == 1 and "version" not in r for r in records)
assert len(pt) == pt_count and len(fb) == 1
assert [r["arch"] for r in pt] == arches
assert len(fb[0]["images"]) == members
assert [i["sm"] for i in fb[0]["images"]] == [int(a[3:]) for a in arches for _ in kinds]
assert [i["kind"] for i in fb[0]["images"]] == kinds * len(arches)
assert [i["arch"] for i in fb[0]["images"]] == [a for a in arches for _ in kinds]
assert all(set(i) == {"kind", "sm", "arch", "file"} for i in fb[0]["images"])
for name, selected in ((pt_name, pt), (fb_name, fb)):
    with open(name, "w", encoding="utf-8") as f:
        for record in selected:
            f.write(json.dumps(record, separators=(",", ":")) + "\n")
PY
	rc=$?
	expect_rc "$_ct_tag trace has the expected tools, architectures and image members" $rc 0
	if [ $rc -eq 0 ]; then
		python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
		    "$SCHEMAS/nvptxas-trace-1.schema.json" "$W/$_ct_tag.ptxas" >"$W/$_ct_tag.ptxas.schema" 2>&1
		expect_rc "$_ct_tag ptxas records validate against their schema" $? 0
		python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
		    "$SCHEMAS/nvfatbin-trace-1.schema.json" "$W/$_ct_tag.fatbin" >"$W/$_ct_tag.fatbin.schema" 2>&1
		expect_rc "$_ct_tag fatbinary records validate against their schema" $? 0
	else
		bad "$_ct_tag trace schemas not run after a malformed trace"
		bad "$_ct_tag trace semantic failure also denies schema passes"
	fi
}
check_trace full120 1 sm_120 1 elf
check_trace full121 1 sm_121 1 elf
check_trace fulltwo 2 sm_120,sm_121 2 elf
check_trace fulllegacy 1 sm_120 2 elf,ptx
