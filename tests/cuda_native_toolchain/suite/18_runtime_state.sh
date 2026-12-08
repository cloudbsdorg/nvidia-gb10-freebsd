#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_toolchain_test.sh, part 18 of 18: runtime state
# Sourced by cuda_native_toolchain_test.sh; not a program of its own.
#


# Reordering the handle away from offset zero must break the stub build.
cp -R "$CN" "$W/cn-handle-order"
sed -i '' '/^[[:space:]]*void \*handle;$/d' "$W/cn-handle-order/libcudart-stub/cudart_stub.c"
sed -i '' '/^[[:space:]]*char \*\*kernel_names;$/i\
	void *handle;
' "$W/cn-handle-order/libcudart-stub/cudart_stub.c"
sh "$W/cn-handle-order/mksdk.sh" "$W/sdk-handle-order" >"$W/handle-order.log" 2>&1
rc=$?
[ $rc -ne 0 ] && grep -q 'handle must be first' "$W/handle-order.log"
expect_rc "mutant: moving the fatbin handle away from offset zero fails the build" $? 0

# Registration storage must be observable or needed to release other storage;
# fields that are only assigned give callers and tests a false impression.
python3 -I - "$CN/libcudart-stub/cudart_stub.c" <<'PY'
import sys
with open(sys.argv[1], encoding="utf-8") as f:
    source = f.read()
record = source.split("struct cuda_native_fatbin_record {", 1)[1].split("};", 1)[0]
assert "size_t members;" not in record
for dead in ("wrapper_version", "variables", "managed_variables", "surfaces",
             "textures", "ended", "last_error"):
    assert dead not in source, dead
PY
expect_rc "the runtime retains no write-only registration or last-error state" $? 0
! grep -Eq 'retained as the last error|per-fatbin counts|wrapper version|marks the record complete' \
    "$CN/man/libcudart-stub.3"
expect_rc "the runtime manual does not promise write-only state" $? 0

# Required mutants: a tool that silently produces no output must stop clang;
# a runtime that claims a successful launch must make launch_main fail.
M=$(mutant nooutput) || finish
printf '#!/bin/sh\nexit 0\n' >"$M/bin/ptxas"
chmod +x "$M/bin/ptxas"
PATH="$M/bin:$PATH" "$CXX" -x cuda --cuda-path="$M" --cuda-gpu-arch=sm_120 \
    -c "$K/vector_add.cu" -o "$W/m-nooutput.o" >"$W/m-nooutput.log" 2>&1
rc=$?
[ $rc -ne 0 ] && [ ! -e "$W/m-nooutput.o" ]
expect_rc "mutant: ptxas exiting 0 without output cannot produce a host object" $? 0

cp -R "$CN" "$W/cn-launch0"
sed -i '' 's/return CUDA_NATIVE_ERROR_NOT_SUPPORTED;/return 0;/' "$W/cn-launch0/libcudart-stub/cudart_stub.c"
launch0_run=99
if sh "$W/cn-launch0/mksdk.sh" "$W/sdk-launch0" >"$W/launch0-mksdk.log" 2>&1; then
	if PATH="$W/sdk-launch0/bin:$PATH" "$CXX" -x cuda --cuda-path="$W/sdk-launch0" \
	    --cuda-gpu-arch=sm_120 "$K/launch_main.cu" -L"$W/sdk-launch0/lib64" \
	    -Wl,-rpath,"$W/sdk-launch0/lib64" -lcudart -fuse-ld=lld \
	    -o "$W/launch0" >"$W/launch0.log" 2>&1; then
		"$W/launch0" >"$W/launch0.out" 2>&1
		launch0_run=$?
	fi
fi
[ $launch0_run -eq 1 ] && grep -qx 'launch=0' "$W/launch0.out"
expect_rc "mutant: changing the launch result to success is caught by the run test" $? 0

# All three new manual pages, including the runtime ABI caveats, stay clean.
# Time: O(number of new man pages).  Space: O(lint output).
for man in nvptxas.1 nvfatbin.1 nvfatbin.5 cuda-objdump.1 libcudart-stub.3; do
	mandoc -T lint -W warning "$CN/man/$man" >"$W/$man.mandoc" 2>&1
	rc=$?
	[ $rc -eq 0 ] && [ ! -s "$W/$man.mandoc" ]
	expect_rc "$man is mandoc -T lint -W warning clean" $? 0
done
! grep -Eq '^\.(Dt CUDART-STUB|Nm cudart-stub|Xr cudart-stub)' "$CN"/man/*.1 \
    "$CN"/man/*.3 "$CN"/man/cuda-native-toolchain.7
expect_rc "manual names and SEE ALSO references use libcudart-stub, never cudart-stub" $? 0

finish
