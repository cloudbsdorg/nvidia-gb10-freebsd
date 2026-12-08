#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_toolchain_test.sh, part 15 of 18: link and run
# Sourced by cuda_native_toolchain_test.sh; not a program of its own.
#


# Link through the unversioned symlink, run the host program, and inspect the
# runtime's exports.  The program itself fails if a launch ever claims success.
: >"$W/link.trace"
PATH="$SDK/bin:$PATH" CUDA_NATIVE_TRACE="$W/link.trace" \
    "$CXX" -O2 -Werror -x cuda --cuda-path="$SDK" --cuda-gpu-arch=sm_120 \
    "$K/launch_main.cu" -L"$SDK/lib64" -Wl,-rpath,"$SDK/lib64" -lcudart \
    -fuse-ld=lld -o "$W/launch_main" >"$W/link.log" 2>&1
expect_rc "launch_main: full CUDA compile and link against libcudart" $? 0
"$W/launch_main" >"$W/launch.out" 2>"$W/launch.err"
rc=$?
[ $rc -eq 0 ] && grep -qx 'launch=801' "$W/launch.out" && [ ! -s "$W/launch.err" ]
expect_rc "the linked program runs and every launch reports cudaErrorNotSupported (801)" $? 0
# The same options as the manual's full-link SYNOPSIS, with its placeholders
# replaced by this test's SDK, source and output.
"$CXX" -x cuda --cuda-path="$SDK" --cuda-gpu-arch=sm_120 \
    "$K/launch_main.cu" -L"$SDK/lib64" -lcudart -Wl,-rpath,"$SDK/lib64" \
    -o "$W/synopsis-main" >"$W/synopsis-link.log" 2>&1 &&
    "$W/synopsis-main" >"$W/synopsis-run.out" 2>"$W/synopsis-run.err"
rc=$?
[ $rc -eq 0 ] && grep -qx 'launch=801' "$W/synopsis-run.out" && [ ! -s "$W/synopsis-run.err" ]
expect_rc "a binary linked with the SYNOPSIS options starts and returns launch=801" $? 0
python3 -I - "$CN/man/libcudart-stub.3" "$CN/man/cuda-native-toolchain.7" "$SRC/README.md" <<'PY'
import sys
with open(sys.argv[1], encoding="utf-8") as f:
    runtime = f.read()
with open(sys.argv[2], encoding="utf-8") as f:
    toolchain = f.read()
with open(sys.argv[3], encoding="utf-8") as f:
    readme = f.read()
assert '-Wl,-rpath,"$PWD/obj/cuda-native/lib64"' in runtime
assert '.Fl Wl,-rpath, Ns Qq $PWD/ Ns Ar outdir/lib64' in toolchain
assert '-Wl,-rpath,obj/' not in runtime
assert '.Fl Wl,-rpath, Ns Ar outdir/lib64' not in toolchain
assert '-Wl,-rpath,obj/' not in readme
PY
expect_rc "every documented RUNPATH is absolute" $? 0
python3 -I - "$SRC/README.md" <<'PY'
import sys
from pathlib import Path
rows = [line for line in Path(sys.argv[1]).read_text(encoding="utf-8").splitlines()
        if line.startswith("| CUDA, native |")]
assert len(rows) == 1, rows
row = rows[0]
assert "not started" not in row, row
for text in ("in progress", "full compile and link work with stubs",
             "`cudaErrorNotSupported` (801)", "no GPU execution yet"):
    assert text in row, (text, row)
assert "in progress (" not in row, row
assert "Track" not in row, row
PY
expect_rc "README native CUDA status says in progress without a milestone code" $? 0
mkdir -p "$W/manual-example/obj" "$W/manual-example/elsewhere"
cp -R "$SDK" "$W/manual-example/obj/cuda-native"
(
    cd "$W/manual-example" && "$CXX" -x cuda --cuda-path=obj/cuda-native \
        --cuda-gpu-arch=sm_120 "$K/launch_main.cu" -Lobj/cuda-native/lib64 \
        -Wl,-rpath,"$PWD/obj/cuda-native/lib64" -lcudart -o manual-main
) >"$W/manual-example-link.log" 2>&1 &&
    (cd "$W/manual-example/elsewhere" && "$W/manual-example/manual-main") \
    >"$W/manual-example-run.out" 2>"$W/manual-example-run.err"
rc=$?
"$LLVM/bin/llvm-readelf" -d "$W/manual-example/manual-main" >"$W/manual-example.dynamic" 2>&1
python3 -I - "$W/manual-example.dynamic" <<'PY'
import sys
with open(sys.argv[1], encoding="utf-8") as f:
    lines = [line for line in f if "(RUNPATH)" in line or "(RPATH)" in line]
assert lines
for line in lines:
    path = line.rsplit("[", 1)[1].split("]", 1)[0]
    assert path.startswith("/") or path.startswith("$ORIGIN"), path
PY
check_rc=$?
[ $rc -eq 0 ] && grep -qx 'launch=801' "$W/manual-example-run.out" &&
    [ ! -s "$W/manual-example-run.err" ] && [ $check_rc -eq 0 ]
expect_rc "the absolute-RUNPATH example links and runs from another directory" $? 0
CUDA_NATIVE_STUB_TRACE=1 "$W/launch_main" >"$W/launch-trace.out" 2>"$W/launch-trace.jsonl"
rc=$?
[ $rc -eq 0 ] && grep -qx 'launch=801' "$W/launch-trace.out" && [ -s "$W/launch-trace.jsonl" ]
expect_rc "CUDA_NATIVE_STUB_TRACE=1 keeps the launch result and writes runtime JSONL" $? 0
python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
    "$SCHEMAS/cuda-native-stub-trace-1.schema.json" "$W/launch-trace.jsonl" \
    >"$W/launch-trace.schema" 2>&1
expect_rc "every runtime trace line validates against cuda-native-stub-trace-1" $? 0
CUDA_NATIVE_STUB_TRACE="$W/runtime-path.jsonl" "$W/launch_main" \
    >"$W/runtime-path.out" 2>"$W/runtime-path.err"
rc=$?
[ $rc -eq 0 ] && grep -qx 'launch=801' "$W/runtime-path.out" &&
    [ ! -s "$W/runtime-path.err" ] && [ -s "$W/runtime-path.jsonl" ]
expect_rc "CUDA_NATIVE_STUB_TRACE accepts a path and leaves stderr clean" $? 0
python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
    "$SCHEMAS/cuda-native-stub-trace-1.schema.json" "$W/runtime-path.jsonl" \
    >"$W/runtime-path.schema" 2>&1
expect_rc "runtime JSONL written to a path validates against the trace schema" $? 0
CUDA_NATIVE_STUB_TRACE="$W/no-such-trace-dir/trace.jsonl" "$W/launch_main" \
    >"$W/unwritable-trace.out" 2>"$W/unwritable-trace.err"
rc=$?
[ $rc -eq 0 ] && grep -qx 'launch=801' "$W/unwritable-trace.out" &&
    [ "$(wc -l <"$W/unwritable-trace.err")" -eq 1 ] &&
    grep -Fq 'libcudart-stub: cannot open trace file ' "$W/unwritable-trace.err" &&
    grep -Fq 'tracing is disabled' "$W/unwritable-trace.err" &&
    grep -Fq 'CUDA_NATIVE_STUB_TRACE' "$W/unwritable-trace.err" &&
    grep -Fq 'writable path or unset it' "$W/unwritable-trace.err" &&
    [ ! -e "$W/no-such-trace-dir/trace.jsonl" ]
expect_rc "an unwritable trace states its consequence, variable and recovery once" $? 0

# Interpose issetugid at compile time; no set-id executable or root is needed.
cat >"$W/trace_setid.c" <<'EOF'
/* Copyright (c) 2026 REVYTECH, Inc. */
/* SPDX-License-Identifier: BSD-2-Clause */
#include <unistd.h>
static int
fake_issetugid(void)
{
	return 1;
}
#define issetugid fake_issetugid
#include "cudart_stub.c"
int
main(int argc, char **argv)
{
	FILE *stream;

	if (argc != 2 || fake_issetugid() != 1)
		return 2;
	if (setenv("CUDA_NATIVE_STUB_TRACE", argv[1], 1) != 0)
		return 2;
	stream = trace_open();
	if (stream != NULL) {
		if (stream != stderr)
			fclose(stream);
		return 1;
	}
	return access(argv[1], F_OK) == -1 ? 0 : 1;
}
EOF
"$LLVM/bin/clang" -std=c11 -Wall -Wextra -Werror -I"$CN/libcudart-stub" \
    "$W/trace_setid.c" "$CN"/fatbin/cnfatbin*.c -lmd \
    -o "$W/trace_setid" >"$W/trace-setid-build.log" 2>&1 &&
    "$W/trace_setid" "$W/setid-must-not-exist.jsonl" \
    >"$W/trace-setid.out" 2>"$W/trace-setid.err"
rc=$?
[ $rc -eq 0 ] && [ ! -e "$W/setid-must-not-exist.jsonl" ] &&
    [ ! -s "$W/trace-setid.out" ] && [ ! -s "$W/trace-setid.err" ]
expect_rc "an issetugid test hook suppresses CUDA_NATIVE_STUB_TRACE and creates no file" $? 0

# Force only the registration calloc to fail; no resource exhaustion is needed.
cat >"$W/register_oom.c" <<'EOF'
/* Copyright (c) 2026 REVYTECH, Inc. */
/* SPDX-License-Identifier: BSD-2-Clause */
#include <stdlib.h>
#include <string.h>
static void *
fake_calloc(size_t count, size_t size)
{
	(void)count;
	(void)size;
	return NULL;
}
#define calloc fake_calloc
#include "cudart_stub.c"
int
main(void)
{
	static const char ptx[] = ".target sm_120\n";
	struct cnfatbin_input input;
	struct cuda_native_fatbin_wrapper wrapper = {
		CUDA_NATIVE_FATBIN_WRAPPER_MAGIC, 1, NULL, NULL
	};
	uint8_t *buffer = NULL;
	size_t size = 0;

	memset(&input, 0, sizeof(input));
	input.kind = CNFATBIN_KIND_PTX;
	input.sm = 120;
	input.data = (const uint8_t *)ptx;
	input.size = sizeof(ptx) - 1;
	if (cnfatbin_write(&input, 1, &buffer, &size) != CNFATBIN_OK)
		return 1;
	wrapper.data = buffer;
#if defined(CNFATBIN_HAVE_MAPPING_HOOK)
	if (cnfatbin_register_mapping(buffer, size) != 0)
		return 1;
#endif
	return __cudaRegisterFatBinary(&wrapper) == NULL ? 0 : 1;
}
EOF
"$LLVM/bin/clang" -std=c11 -Wall -Wextra -Werror -I"$CN/libcudart-stub" \
    "$W/register_oom.c" "$CN"/fatbin/cnfatbin*.c -lmd \
    -o "$W/register_oom" >"$W/register-oom-build.log" 2>&1 &&
    "$W/register_oom" >"$W/register-oom.out" 2>"$W/register-oom.err"
rc=$?
[ $rc -eq 0 ] && [ ! -s "$W/register-oom.out" ] &&
    grep -Fqx 'libcudart-stub: cannot allocate a fatbin registration: host memory exhausted' \
    "$W/register-oom.err" &&
    ! grep -Eq 'freeing|raising|rerunning|rebuild|--cuda-path' "$W/register-oom.err"
expect_rc "a registration allocation failure states only host-memory exhaustion" $? 0
python3 -I - "$W/launch-trace.jsonl" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    records = [json.loads(line) for line in f if line.strip()]
def events(name):
    return [r for r in records if r.get("event") == name]
registered = events("register_fatbin")
functions = events("register_function")
launches = events("launch")
assert len(registered) == 1 and registered[0]["members"] == 1
assert len(functions) == 1 and "vadd" in functions[0]["name"]
assert len(launches) == 2 and all(r["status"] == 801 for r in launches)
assert len(events("register_fatbin_end")) == 1
unregistered = events("unregister_function")
assert len(unregistered) == 1 and "vadd" in unregistered[0]["name"]
assert len(events("unregister_fatbin")) == 1
assert len(records) == 7
PY
expect_rc "runtime trace records one one-member fatbin, vadd, end/unregister and two 801 launches" $? 0
"$LLVM/bin/llvm-readelf" -d "$W/launch_main" >"$W/launch.dynamic" 2>&1
grep -q 'NEEDED.*libcudart.so.13' "$W/launch.dynamic"
expect_rc "the executable needs libcudart.so.13" $? 0
"$LLVM/bin/llvm-nm" -D --defined-only "$SDK/lib64/libcudart.so.13" >"$W/cudart.nm" 2>&1
rc=$?
# Time: O(number of required runtime symbols x nm output).  Space: O(nm output).
for sym in cudaLaunchKernel __cudaPushCallConfiguration __cudaPopCallConfiguration \
    __cudaRegisterFatBinary __cudaRegisterFatBinaryEnd __cudaUnregisterFatBinary \
    __cudaRegisterFunction __cudaRegisterVar __cudaRegisterManagedVar \
    __cudaRegisterSurface __cudaRegisterTexture; do
	grep -Eq "[[:space:]]$sym$" "$W/cudart.nm" || rc=1
done
expect_rc "libcudart exports every launch and registration symbol clang emits" $rc 0
