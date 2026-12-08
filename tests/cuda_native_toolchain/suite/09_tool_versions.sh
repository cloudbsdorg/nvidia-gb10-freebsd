#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# cuda_native_toolchain_test.sh, part 9 of 18: tool versions
# Sourced by cuda_native_toolchain_test.sh; not a program of its own.
#

# Text and JSON versions have one source and one strict schema.
# Time: O(number of canonical tools).  Space: O(version JSON).
for tool in nvptxas nvfatbin; do
	"$SDK/bin/$tool" --version >"$W/$tool-version.out" 2>"$W/$tool-version.err"
	rc=$?
	[ $rc -eq 0 ] && grep -Fqx "$tool (cuda-native) $native_version stub" "$W/$tool-version.out" &&
	    [ ! -s "$W/$tool-version.err" ]
	expect_rc "$tool --version prints the cuda.h version" $? 0
	"$SDK/bin/$tool" --version --json >"$W/$tool-version.json" 2>"$W/$tool-version-json.err"
	rc=$?
	[ $rc -eq 0 ] && [ ! -s "$W/$tool-version-json.err" ]
	expect_rc "$tool --version --json exits 0 without diagnostics" $? 0
	python3 -I "$SRC/tests/libnvrm/schema_validate.py" \
	    "$SCHEMAS/cuda-native-tool-1.schema.json" "$W/$tool-version.json" \
	    >"$W/$tool-version.schema" 2>&1
	expect_rc "$tool --version --json validates against cuda-native-tool-1" $? 0
	python3 -I - "$W/$tool-version.json" "$tool" "$native_version" <<'PY'
import json, sys
with open(sys.argv[1], encoding="utf-8") as f:
    doc = json.load(f)
major, minor, patch = (int(part) for part in sys.argv[3].split("."))
assert doc == {"tool": sys.argv[2], "version": sys.argv[3],
               "version_major": major, "version_minor": minor,
               "version_patch": patch, "stub": True, "track": "2427"}
PY
	expect_rc "$tool JSON names its tool, four version fields, stub and track" $? 0
done
