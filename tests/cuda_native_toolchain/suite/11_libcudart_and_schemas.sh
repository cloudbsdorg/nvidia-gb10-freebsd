#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_toolchain_test.sh, part 11 of 18: libcudart and schemas
# Sourced by cuda_native_toolchain_test.sh; not a program of its own.
#


[ -f "$SDK/lib64/libcudart.so.13" ] && [ -L "$SDK/lib64/libcudart.so" ] &&
    [ "$(readlink "$SDK/lib64/libcudart.so")" = libcudart.so.13 ]
expect_rc "mksdk.sh builds libcudart.so.13 and its relative linker symlink" $? 0
grep -Fq -- '-fuse-ld=lld' "$CN/mksdk.sh"
expect_rc "mksdk.sh explicitly selects the LLD linker for libcudart" $? 0
"$LLVM/bin/llvm-readelf" -p .comment "$SDK/lib64/libcudart.so.13" >"$W/cudart.comment" 2>&1
rc=$?
[ $rc -eq 0 ] && grep -q 'LLD' "$W/cudart.comment"
expect_rc "libcudart's .comment identifies the LLD linker" $? 0
diff -r "$CN/schema" "$SCHEMAS" >"$W/schemas.diff" 2>&1
expect_rc "the complete schema directory is installed unchanged" $? 0

# A newly added schema must be checked and installed without editing a second
# list.  Recursive comparison notices both a missing and an extra installed file.
cp -R "$CN" "$W/cn-extra-schema"
cat >"$W/cn-extra-schema/schema/extra-1.schema.json" <<'JSON'
{
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "urn:cloudbsd:cuda-native:schema:extra/1",
  "type": "object"
}
JSON
sh "$W/cn-extra-schema/mksdk.sh" "$W/sdk-extra-schema" >"$W/extra-schema.log" 2>&1
build_rc=$?
diff -r "$W/cn-extra-schema/schema" "$W/sdk-extra-schema/share/cuda-native/schema" \
    >"$W/extra-schema.diff" 2>&1
rc=$?
[ "$build_rc" -eq 0 ] && [ "$rc" -eq 0 ]
expect_rc "mutant: an extra source schema is installed and recursively compared" $? 0
python3 -I - "$SDK/version.json" "$CN/sdk/include/cuda.h" <<'PY'
import json, re, sys
with open(sys.argv[1], encoding="utf-8") as f:
    doc = json.load(f)
with open(sys.argv[2], encoding="utf-8") as f:
    text = f.read()
def macro(name):
    return int(re.search(r"^#define %s ([0-9]+)$" % name, text, re.M).group(1))
api = macro("CUDA_VERSION")
rel = macro("CUDA_NATIVE_VERSION")
api_version = "%d.%d.%d" % (api // 1000, api % 1000 // 10, 0)
rel_version = "%d.%d.%d" % (rel // 10000, rel % 10000 // 100, rel % 100)
assert doc == {"cuda": {"name": "cuda-native", "version": api_version},
               "cuda_native": {"version": rel_version, "track": "2380"}}
PY
expect_rc "version.json agrees with CUDA_VERSION and CUDA_NATIVE_VERSION" $? 0
