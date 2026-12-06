#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# gpu_smi_test.sh - the tool gpu-smi: every mode, the schema, the watch mode,
# the failure paths, the man page and the sample that is registered as the
# machine-output contract.  No hardware and no loaded driver are needed: the
# fake backend answers.
#
# Cases:
#   (a) the library and the tool build, and the committed schema is what the
#       tool generates (the build's drift check)
#   (b) --help prints the usage and names every option
#   (c) --json prints one document that validates against the schema
#   (d) --jsonl prints a header, a sample and an end record, and every one
#       of them validates
#   (e) --watch keeps printing samples and stops on a signal
#   (f) the usage errors exit 2
#   (g) a failure exits 1 and prints an error record
#   (h) the registered sample validates and matches a fresh run
#   (i) a document built from the recorded boot capture validates against
#       the schema: the schema takes the real card's identity
#   (j) the man page lints clean
#
# Run: sh tests/gpu_smi_test.sh   (TMPDIR must name a scratch directory)

: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
case $TMPDIR in
/*) ;;
*) echo "gpu_smi_test: TMPDIR must be absolute" >&2; exit 99 ;;
esac
W=$(mktemp -d "$TMPDIR/gpu-smi-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
GB10=${GB10_WORK:-$(CDPATH= cd -- "$HERE/.." && pwd -P)/work}
TAG=$(awk '$1 == "ogkm_tag" { print $2 }' "$REPO/SOURCES")
OGKM=${OGKM:-$GB10/sources/open-gpu-kernel-modules-$TAG}

PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}

if [ ! -d "$OGKM/src/common/sdk/nvidia/inc" ]; then
	echo "gpu_smi_test: NVIDIA headers not found at $OGKM" >&2
	exit 99
fi

# ---- build --------------------------------------------------------------
mkdir -p "$W/lib" "$W/smi"
(cd "$REPO/lib/libnvrm" && PATH=/usr/bin:/bin:$PATH MAKEOBJDIR="$W/lib" \
    OGKM="$OGKM" NVRM_FAKE_FIXTURES="$REPO/tests/libnvrm/fixtures/nvrm_fake_profiles.c" \
    make) >"$W/build-lib.log" 2>&1
rc=$?
expect_rc "libnvrm builds" $rc 0
if [ $rc -ne 0 ]; then sed -n 1,20p "$W/build-lib.log"; exit 1; fi
(cd "$REPO/lib/libnvrm/gpu-smi" && PATH=/usr/bin:/bin:$PATH \
    MAKEOBJDIR="$W/smi" LIBNVRM_OBJ="$W/lib" make) >"$W/build-smi.log" 2>&1
rc=$?
expect_rc "gpu-smi builds, and the committed schema is what it generates" $rc 0
if [ $rc -ne 0 ]; then sed -n 1,20p "$W/build-smi.log"; exit 1; fi

SMI=$W/smi/gpu-smi
SCHEMA=$REPO/lib/libnvrm/schema/gpu-smi-v1.schema.json
VAL="python3 -I $REPO/tests/libnvrm/schema_validate.py $SCHEMA"
export LD_LIBRARY_PATH=$W/lib
export NVRM_BACKEND=fake
export NVRM_FAKE_PROFILE=discrete

# ---- (b) the help -------------------------------------------------------
"$SMI" --help >"$W/help.out" 2>&1
rc=$?
expect_rc "--help exits 0" $rc 0
for word in "--json" "--jsonl" "--watch" "--interval" "--schema" "--backend"; do
	if grep -q -- "$word" "$W/help.out"; then
		ok "the help names $word"
	else
		bad "the help does not name $word"
	fi
done

# ---- (c) the document ----------------------------------------------------
"$SMI" --json >"$W/doc.json" 2>"$W/doc.err"
rc=$?
expect_rc "--json exits 0" $rc 0
if [ "$(wc -l <"$W/doc.json")" -eq 1 ]; then
	ok "--json prints one line"
else
	bad "--json prints $(wc -l <"$W/doc.json") lines, want 1"
fi
$VAL "$W/doc.json" >"$W/doc.val" 2>&1
rc=$?
expect_rc "the document validates against the schema" $rc 0
[ $rc -eq 0 ] || sed -n 1,5p "$W/doc.val"
if python3 -I - "$W/doc.json" <<'EOF'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["schema"] == "gpu-smi.v1", d["schema"]
assert d["schema_version"] == "1.0", d["schema_version"]
assert d["schema_version_major"] == 1 and d["schema_version_minor"] == 0, d
assert d["tool"] == "gpu-smi" and d["kind"] == "document", d
assert d["backend"] == "fake", d["backend"]
g = d["gpus"][0]
assert g["index"] == 0, g["index"]
assert g["uuid"]["available"] is True, g["uuid"]
for group, member in (("utilization", "graphics"), ("memory", "total"),
    ("clocks", "sm"), ("power", "draw"), ("temperature", "gpu"),
    ("ecc", "corrected"), ("xid", "last"), ("performance", "pstate")):
    v = g[group][member]
    assert v["available"] is True, (group, member, v)
    assert isinstance(v["value"], int), (group, member, v)
assert g["utilization"]["graphics"]["value"] == 37, g["utilization"]
assert g["memory"]["total"]["value"] == 17179869184, g["memory"]
assert g["processes"][0]["pid"] == 4242, g["processes"]
assert g["processes"][0]["engine"] == "graphics", g["processes"]
EOF
then ok "the document carries the schema, the versions and the values"; else bad "the document does not carry what it must"; fi

# ---- (d) the stream ------------------------------------------------------
"$SMI" --jsonl >"$W/stream.jsonl" 2>"$W/stream.err"
rc=$?
expect_rc "--jsonl exits 0" $rc 0
if [ "$(wc -l <"$W/stream.jsonl")" -eq 3 ]; then
	ok "--jsonl prints a header, a sample and an end record"
else
	bad "--jsonl prints $(wc -l <"$W/stream.jsonl") lines, want 3"
fi
$VAL "$W/stream.jsonl" >"$W/stream.val" 2>&1
rc=$?
expect_rc "every record of the stream validates against the schema" $rc 0
[ $rc -eq 0 ] || sed -n 1,5p "$W/stream.val"
if python3 -I - "$W/stream.jsonl" <<'EOF'
import json, sys
rows = [json.loads(l) for l in open(sys.argv[1]) if l.strip()]
assert [r["kind"] for r in rows] == ["header", "sample", "end"], [r["kind"] for r in rows]
assert rows[1]["sequence"] == 1, rows[1]["sequence"]
assert rows[2]["count"] == 1, rows[2]["count"]
EOF
then ok "the records are a header, a sample and an end, in that order"; else bad "the records are not what the contract says"; fi

# ---- (e) the watch mode --------------------------------------------------
"$SMI" --jsonl --watch --interval 1 >"$W/watch.jsonl" 2>"$W/watch.err" &
WPID=$!
sleep 3
kill -TERM $WPID 2>/dev/null
wait $WPID
rc=$?
expect_rc "the watch mode stops on a signal with status 0" $rc 0
n=$(grep -c '"kind":"sample"' "$W/watch.jsonl" 2>/dev/null || echo 0)
if [ "$n" -ge 2 ]; then
	ok "the watch mode printed $n sample records"
else
	bad "the watch mode printed $n sample records, want at least 2"
fi
$VAL "$W/watch.jsonl" >"$W/watch.val" 2>&1
rc=$?
expect_rc "every record of the watch stream validates against the schema" $rc 0

# ---- (f) the usage errors -------------------------------------------------
"$SMI" --json --jsonl >/dev/null 2>&1
expect_rc "two output modes are a usage error" $? 2
"$SMI" --schema --backend fake >/dev/null 2>&1
expect_rc "--schema with --backend is a usage error" $? 2
"$SMI" --watch >/dev/null 2>&1
expect_rc "--watch without --jsonl is a usage error" $? 2
"$SMI" --jsonl --interval 2 >/dev/null 2>&1
expect_rc "--interval without --watch is a usage error" $? 2
"$SMI" --interval 0 --jsonl --watch >/dev/null 2>&1
expect_rc "an interval of zero is a usage error" $? 2
"$SMI" --interval abc --jsonl --watch >/dev/null 2>&1
expect_rc "an interval that is not a number is a usage error" $? 2
"$SMI" --backend nope >/dev/null 2>&1
rc=$?
if [ "$rc" -eq 1 ]; then ok "an unknown backend is a failure"; else bad "an unknown backend exits $rc, want 1"; fi

# ---- (g) the failure ------------------------------------------------------
NVRM_BACKEND= "$SMI" --json >"$W/fail.json" 2>"$W/fail.err"
rc=$?
expect_rc "no backend is a failure" $rc 1
$VAL "$W/fail.json" >"$W/fail.val" 2>&1
rc=$?
expect_rc "the error record validates against the schema" $rc 0
if grep -q '"kind":"error"' "$W/fail.json"; then
	ok "the failure prints an error record"
else
	bad "the failure prints no error record"
fi

# A provider that fails to read the processes is a failure, never an empty
# list printed as success: no half record, an error record, status 1.
NVRM_FAKE_FAIL=processes "$SMI" --json >"$W/pfail.json" 2>"$W/pfail.err"
rc=$?
expect_rc "a provider failure in --json is a failure" $rc 1
if grep -q '"kind":"error"' "$W/pfail.json" && ! grep -q '"gpus"' "$W/pfail.json"; then
	ok "the --json failure is one error record and no half document"
else
	bad "the --json failure printed a document or no error record"
fi
$VAL "$W/pfail.json" >"$W/pfail.val" 2>&1
expect_rc "the provider failure record validates against the schema" $? 0
NVRM_FAKE_FAIL=processes "$SMI" --jsonl >"$W/pfail.jsonl" 2>"$W/pfail2.err"
rc=$?
expect_rc "a provider failure in --jsonl is a failure" $rc 1
if ! grep -q '"kind":"sample"' "$W/pfail.jsonl" && \
    ! grep -q '"kind":"end"' "$W/pfail.jsonl" && \
    grep -q '"kind":"error"' "$W/pfail.jsonl"; then
	ok "the --jsonl failure prints an error record, no sample and no end"
else
	bad "the --jsonl failure printed a sample, an end or no error record"
fi
NVRM_FAKE_FAIL=processes "$SMI" >"$W/pfail.txt" 2>"$W/pfail3.err"
rc=$?
expect_rc "a provider failure in text mode is a failure" $rc 1
if grep -q 'processes *unavailable' "$W/pfail.txt" && [ -s "$W/pfail3.err" ]; then
	ok "text mode says the processes are unavailable and explains on stderr"
else
	bad "text mode printed the failed process list as a success"
fi

# A provider that fails to read the statistics: no number of it is printed.
NVRM_FAKE_FAIL=monitor "$SMI" >"$W/mfail.txt" 2>"$W/mfail.err"
rc=$?
expect_rc "a statistics failure in text mode is a failure" $rc 1
if grep -q 'statistics *unavailable' "$W/mfail.txt" && \
    ! grep -q 'utilization' "$W/mfail.txt" && \
    ! grep -q 'processes *none' "$W/mfail.txt"; then
	ok "text mode prints no number and no empty process list for a failed read"
else
	bad "text mode printed numbers or an empty process list for a failed read"
fi
NVRM_FAKE_FAIL=monitor "$SMI" --json >"$W/mfail.json" 2>/dev/null
expect_rc "a statistics failure in --json is a failure" $? 1
grep -q '"kind":"error"' "$W/mfail.json"
expect_rc "a statistics failure in --json prints an error record" $? 0

# ---- (h) the registered sample --------------------------------------------
FIX=$REPO/tests/fixtures/gpu-smi.json
if [ -f "$FIX" ]; then
	ok "the registered sample is in the tree"
	$VAL "$FIX" >"$W/fix.val" 2>&1
	rc=$?
	expect_rc "the registered sample validates against the schema" $rc 0
	if python3 -I - "$FIX" "$W/doc.json" <<'EOF'
import json, sys
fix = json.load(open(sys.argv[1]))
doc = json.load(open(sys.argv[2]))
# The versions move with the library; everything else must not.
# The versions move with the library, except the schema version of the
# versions object: a stale one in the sample is what this line catches.
assert fix["versions"]["schema"] == doc["versions"]["schema"], \
    (fix["versions"]["schema"], doc["versions"]["schema"])
for d in (fix, doc):
    d.pop("versions", None)
assert fix == doc, "the registered sample is not what the tool prints now"
EOF
	then ok "the registered sample is what the tool prints now"; else bad "the registered sample has drifted"; fi
else
	bad "the registered sample is not in the tree"
fi
if grep -q '"schema": "schema/gpu-smi-1.schema.json"' \
    "$REPO/schema/samples.json" && \
    grep -q '"fixture": "tests/fixtures/gpu-smi.json"' "$REPO/schema/samples.json"; then
	ok "the sample is registered in schema/samples.json"
else
	bad "the sample is not registered in schema/samples.json"
fi
# The contract copy under schema/ is the library's schema, byte for byte.
if cmp -s "$REPO/schema/gpu-smi-1.schema.json" "$SCHEMA"; then
	ok "schema/gpu-smi-1.schema.json is the library schema"
else
	bad "schema/gpu-smi-1.schema.json differs from the library schema"
fi

# ---- (i) the recorded boot capture -----------------------------------------
CAP=$REPO/tests/data/nvrm-info-boot-20261122T095018Z/nvrm-info.json
if [ -f "$CAP" ]; then
	ok "the recorded boot capture is in the tree"
	cat >"$W/from-cap.py" <<'EOF'
import json, sys
cap = json.load(open(sys.argv[1]))
dev = cap["devices"][0]
g = {"index": dev["index"], "uuid": dev["identity"]["uuid"]}
for group, members in (("utilization", ("graphics", "memory", "video_encoder",
        "video_decoder")), ("memory", ("total", "used", "free")),
    ("clocks", ("sm", "memory", "video")), ("power", ("draw", "limit")),
    ("temperature", ("gpu", "memory")), ("ecc", ("corrected", "uncorrected")),
    ("xid", ("last", "count")), ("performance", ("pstate",))):
    g[group] = {m: {"available": False, "reason_id": "no_control",
        "reason": "the provider has no control that reports this value",
        "source": "rm"} for m in members}
g["processes"] = []
doc = {"schema": "gpu-smi.v1", "schema_version": "1.0",
    "schema_version_major": 1, "schema_version_minor": 0, "tool": "gpu-smi",
    "kind": "document", "backend": "rm",
    "built_for_rm_version": cap["built_for_rm_version"],
    "running_rm_version": cap["running_rm_version"],
    "versions": {"driver": {"available": True, "string": "580.178.04",
        "major": 580, "minor": 178, "patch": 4,
        "parts": [580, 178, 4], "source": "os"},
        "rm_api": {"available": True, "string": "580.178.04", "major": 580,
            "minor": 178, "patch": 4, "parts": [580, 178, 4], "source": "rm"},
        "built_for": {"available": True, "string": "580.178.04", "major": 580,
            "minor": 178, "patch": 4, "parts": [580, 178, 4], "source": "derived"},
        "library": {"available": True, "string": "2.2.0", "major": 2,
            "minor": 2, "patch": 0, "parts": [2, 2, 0], "source": "derived"},
        "library_symbols": {"available": True, "string": "NVRM_2.2",
            "major": 2, "minor": 2, "patch": 0, "parts": [2, 2, 0],
            "source": "derived"},
        "schema": {"available": True, "string": "1.0", "major": 1, "minor": 0,
            "patch": 0, "parts": [1, 0], "source": "derived"}},
    "gpus": [g]}
json.dump(doc, open(sys.argv[2], "w"))
EOF
	if python3 -I "$W/from-cap.py" "$CAP" "$W/from-cap.json" >"$W/cap.err" 2>&1; then
		$VAL "$W/from-cap.json" >"$W/cap.val" 2>&1
		rc=$?
		expect_rc "a document built from the recorded capture validates" $rc 0
		[ $rc -eq 0 ] || sed -n 1,5p "$W/cap.val"
	else
		bad "the document from the recorded capture could not be built"
	fi
else
	bad "the recorded boot capture is not in the tree"
fi

# ---- (k) the text output names its units ------------------------------------
"$SMI" >"$W/text.out" 2>&1
if grep -q 'memory total *[0-9]* bytes' "$W/text.out" && \
    grep -q 'utilization graphics *[0-9]* %' "$W/text.out"; then
	ok "the text output names the units"
else
	bad "the text output has numbers without units"
fi

# ---- (l) the library header is installed ------------------------------------
if grep -q 'pid 4242 .* 37 % busy' "$W/text.out"; then
	ok "the process line names its unit"
else
	bad "the process line has a number without a unit"
fi
"$SMI" --help 2>&1 | grep -q '^usage: gpu-smi \[--backend name\]'
expect_rc "the usage shows plain gpu-smi with --backend" $? 0

# Every header the library's man pages name is on the install list, and the
# file is there to install.
INCS=$(cd "$REPO/lib/libnvrm" && PATH=/usr/bin:/bin:$PATH make -V INCS 2>/dev/null)
for h in nvrm.h nvrm_version.h nvrm_chan.h nvrm_monitor.h; do
	case " $INCS " in
	*" include/nvrm/$h "*)
		if [ -f "$REPO/lib/libnvrm/include/nvrm/$h" ]; then
			ok "the install list has nvrm/$h and the file is there"
		else
			bad "nvrm/$h is on the install list and not in the tree"
		fi ;;
	*) bad "nvrm/$h is not on the install list (INCS)" ;;
	esac
done

# ---- (j) the man page ------------------------------------------------------
if command -v mandoc >/dev/null 2>&1; then
	mandoc -T lint -W warning "$REPO/lib/libnvrm/gpu-smi/gpu-smi.8" \
	    >"$W/man.out" 2>&1
	rc=$?
	expect_rc "the man page lints clean" $rc 0
	[ $rc -eq 0 ] || sed -n 1,10p "$W/man.out"
else
	echo "gpu_smi_test: mandoc is not installed; the man page is not linted"
fi

printf 'passed: %d failed: %d\n' "$PASS" "$FAIL"
[ "$FAIL" -eq 0 ] || exit 1
exit 0
