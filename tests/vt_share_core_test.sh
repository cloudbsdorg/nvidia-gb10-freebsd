#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# Build and run the user-space vt_share core tests, then validate the JSON
# documents against the draft 2020-12 schema.
#
# Run: sh tests/vt_share_core_test.sh

set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd)
mkdir -p "${TMPDIR:-$REPO/tmp}"
T=$(mktemp -d "${TMPDIR:-$REPO/tmp}/vt-share-core-test.XXXXXXXX")
trap 'rm -rf "$T"' EXIT HUP INT QUIT TERM
rc=0
ok() { echo "ok   $*"; }
bad() { echo "FAIL $*"; rc=1; }

if cc -std=c99 -Wall -Wextra -Werror -pedantic \
    -I "$REPO/src/vt-share" -o "$T/vt_share_core_test" \
    -I "$REPO/tests" "$REPO"/tests/vt_share_core_test*.c "$REPO/tests/vt_share_test_util.c" \
    "$REPO"/src/vt-share/vt_share_[a-z]*.c \
    -lsbuf >"$T/cc.out" 2>&1; then
	ok "C99 build with warnings as errors"
else
	bad "C99 build"
	sed -n '1,240p' "$T/cc.out"
	exit 1
fi

if "$T/vt_share_core_test" "$T/status.json" "$T/escaped.json"; then
	ok "core behavior and independent blit oracle"
else
	bad "core behavior and independent blit oracle"
fi

validate_json() {
	python3 -I - "$REPO/schema/vt-share-status-1.schema.json" "$1" \
	    "$(sed -n 's/^#define VSC_CANVAS_MAX_WIDTH[[:space:]]*//p' "$REPO/src/vt-share/vt_share_core.h")" \
	    "$(sed -n 's/^#define VSC_CANVAS_MAX_HEIGHT[[:space:]]*//p' "$REPO/src/vt-share/vt_share_core.h")" <<'PY'
import json
import sys

schema_path, document_path = sys.argv[1:3]
with open(schema_path, "r", encoding="utf-8") as stream:
    schema = json.load(stream)
with open(document_path, "r", encoding="utf-8") as stream:
    document = json.load(stream)

try:
    import jsonschema
except ImportError:
    jsonschema = None

if jsonschema is not None:
    jsonschema.Draft202012Validator.check_schema(schema)
    jsonschema.Draft202012Validator(schema).validate(document)
else:
    def require(condition, message):
        if not condition:
            raise ValueError(message)

    require(isinstance(document, dict), "status is not an object")
    required = {
        "schema": str,
        "version": dict,
        "abi": int,
        "mode": str,
        "primary": (str, type(None)),
        "scale": str,
        "canvas": (dict, type(None)),
        "outputs": list,
    }
    for key, expected in required.items():
        require(key in document, "missing top-level key " + key)
        require(isinstance(document[key], expected), "wrong top-level type " + key)
    require(document["schema"] == "vt-share-status-1", "wrong schema identifier")
    for key in ("string", "major", "minor", "patch"):
        require(key in document["version"], "missing version key " + key)
    require(isinstance(document["version"]["string"], str), "version string type")
    for key in ("major", "minor", "patch"):
        require(isinstance(document["version"][key], int), "version integer type")
    output_states = ("live", "parked", "retired", "absent", "failed", "no-head", "idle", None)
    canvas_max_w, canvas_max_h = int(sys.argv[3]), int(sys.argv[4])
    output_keys = {
        "id", "provider", "state", "selected", "primary", "width",
        "height", "bpp", "scale", "offset", "memattr", "verified", "reason",
    }
    for index, output in enumerate(document["outputs"]):
        require(isinstance(output, dict), "output is not an object")
        require(output_keys <= set(output), "missing output keys at index " + str(index))
        require(isinstance(output["id"], str), "output id type")
        require(isinstance(output["provider"], (str, type(None))), "provider type")
        require(isinstance(output["selected"], bool), "selected type")
        require(isinstance(output["primary"], bool), "primary output type")
        require(isinstance(output["verified"], bool), "verified type")
        require(isinstance(output["reason"], (str, type(None))), "reason type")
        require(output["state"] in output_states, "unknown output state")
        require(output["bpp"] in (16, 24, 32, None), "unknown bpp")
    require(document["mode"] in ("all", "primary", "list"), "unknown mode")
    if document["canvas"] is not None:
        require(0 <= document["canvas"]["width"] <= canvas_max_w, "canvas width bound")
        require(0 <= document["canvas"]["height"] <= canvas_max_h, "canvas height bound")
    print("skip full schema validation: jsonschema not installed")
PY
}

for document in "$T/status.json" "$T/escaped.json"; do
	if [ -f "$document" ] && validate_json "$document"; then
		ok "JSON parses and validates: ${document##*/}"
	else
		bad "JSON parses and validates: ${document##*/}"
	fi
done

# The registered sample is the document a fresh run produces, and it validates.
if cmp -s "$REPO/tests/fixtures/vt-share-status.json" "$T/status.json"; then
	ok "registered sample matches a fresh run"
else
	bad "registered sample tests/fixtures/vt-share-status.json differs from a fresh run"
fi
if validate_json "$REPO/tests/fixtures/vt-share-status.json" >/dev/null 2>&1; then
	ok "registered sample validates"
else
	bad "registered sample does not validate"
fi
if grep -q '"schema": "schema/vt-share-status-1.schema.json", "fixture": "tests/fixtures/vt-share-status.json"' \
    "$REPO/schema/samples.json"; then
	ok "sample is registered in schema/samples.json"
else
	bad "sample is not registered in schema/samples.json"
fi

# Negative: documents the schema must refuse.
python3 -I - "$T/status.json" "$T" <<'PY'
import json, sys
doc = json.load(open(sys.argv[1]))
out = sys.argv[2]
def write(name, d):
    json.dump(d, open(out + "/bad-" + name + ".json", "w"))
d = json.loads(json.dumps(doc)); del d["outputs"]; write("no-outputs", d)
d = json.loads(json.dumps(doc)); d["schema"] = "vt-share-status-2"; write("wrong-schema", d)
d = json.loads(json.dumps(doc)); d["version"]["major"] = "1"; write("version-type", d)
d = json.loads(json.dumps(doc)); d["outputs"][0]["selected"] = 1; write("selected-type", d)
d = json.loads(json.dumps(doc)); d["outputs"][0]["bpp"] = 17; write("bpp-value", d)
d = json.loads(json.dumps(doc)); d["outputs"][0]["state"] = "bogus"; write("state-value", d)
d = json.loads(json.dumps(doc)); d["canvas"]["width"] = 4097; write("canvas-width", d)
d = json.loads(json.dumps(doc)); d["canvas"]["height"] = 2401; write("canvas-height", d)
PY
for name in no-outputs wrong-schema version-type selected-type bpp-value state-value canvas-width canvas-height; do
	if validate_json "$T/bad-$name.json" >/dev/null 2>&1; then
		bad "schema accepted a bad document: $name"
	else
		ok "schema refuses a bad document: $name"
	fi
done

if [ "$rc" -eq 0 ]; then
	ok "vt_share core test suite"
else
	echo "FAIL vt_share core test suite"
fi
exit "$rc"
