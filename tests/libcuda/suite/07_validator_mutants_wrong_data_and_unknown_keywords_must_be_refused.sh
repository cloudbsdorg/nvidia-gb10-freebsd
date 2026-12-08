#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcuda_test.sh, part 7 of 14: validator mutants: wrong data and unknown keywords must be refused
# Sourced by libcuda_test.sh; not a program of its own.
#

# ---- validator mutants: wrong data and unknown keywords must be refused ---
python3 -I - "$W/gb206.json" "$SCHEMA" "$W" <<'PY'
import copy, json, sys
good = json.load(open(sys.argv[1]))
schema = json.load(open(sys.argv[2]))
w = sys.argv[3]
def dump(name, value):
    open(w + "/invalid-" + name + ".json", "w").write(json.dumps(value) + "\n")
m = copy.deepcopy(good); del m["devices"][0]["name"]; dump("missing", m)
m = copy.deepcopy(good); m["devices"][0]["extra"] = 1; dump("extra", m)
m = copy.deepcopy(good); m["devices"][0]["attributes"]["warp_size"] = "32"; dump("type", m)
m = copy.deepcopy(good); m["devices"][0]["attributes"]["warp_size"] = -1; dump("negative", m)
m = copy.deepcopy(good); m["schema"] = "cuda-native-info/2"; dump("schema", m)
m = copy.deepcopy(good); m["kind"] = "not-a-kind"; dump("kind", m)
s = copy.deepcopy(schema); s["unsupportedKeyword"] = True
json.dump(s, open(w + "/unsupported.schema.json", "w"))
open(w + "/not-json.json", "w").write("{not JSON}\n")
open(w + "/no-values.json", "w").write("\n")
PY
for mutant in missing extra type negative schema kind; do
	$VAL "$W/invalid-$mutant.json" >/dev/null 2>&1
	rc=$?
	if [ "$rc" -eq 1 ]; then ok "validator refused data mutant: $mutant"; else bad "validator accepted data mutant: $mutant (rc=$rc)"; fi
done
python3 -I "$SRC/tests/libnvrm/schema_validate.py" "$W/unsupported.schema.json" "$W/gb206.json" >"$W/keyword.out" 2>&1
rc=$?
if [ "$rc" -eq 1 ] && grep -q 'does not support keyword unsupportedKeyword' "$W/keyword.out"; then
	ok "validator refuses an unsupported schema keyword"
else
	bad "validator accepted or crashed on an unsupported keyword (rc=$rc)"
fi
python3 -I "$SRC/tests/libnvrm/schema_validate.py" "$SCHEMA" "$W/not-json.json" >/dev/null 2>&1
rc=$?
expect_rc "validator refuses malformed JSON" "$rc" 1
python3 -I "$SRC/tests/libnvrm/schema_validate.py" "$SCHEMA" "$W/no-values.json" >/dev/null 2>&1
rc=$?
expect_rc "validator refuses an empty input stream" "$rc" 1
python3 -I "$SRC/tests/libnvrm/schema_validate.py" >/dev/null 2>&1
rc=$?
expect_rc "validator usage error is 2" "$rc" 2

