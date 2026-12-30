#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# native_cuda_coverage_test.sh - tests for the native CUDA coverage inventory
# (docs/coverage/native-cuda.jsonl, schema/native-cuda-coverage-3.schema.json)
# and its tool tools/coverage-report.
#
# Cases:
#   (a) the real file passes --check: every row has a known status, every
#       covered-tested row names tests, every repo test exists and holds the
#       test it names, no row twice
#   (b) the counts of the tool equal the rows of the file, per status
#   (c) each planted bad row is refused with exactly its one rule:
#       status removed, unknown status, covered row without a test, covered
#       row naming a test that does not exist, covered row naming a test the
#       file it names does not hold (a name in a comment, in an assertion
#       or in a heredoc), covered row naming a test whose body never names
#       the entry point (an empty body, a string, a block that is never
#       compiled), duplicated row, duplicated id, area without a section
#       record, line that is not JSON, field of the wrong type, second
#       header, test outside the tree without a branch
#   (d) --json, --jsonl and --consumer give parseable, filtered output that
#       validates against schema/coverage-report-2.schema.json, and the
#       split of the covered rows adds up
#   (e) usage errors exit 2, the man page lints, --help names every option
#   (f) the split of the covered rows follows the name check and counts a
#       mixed row once, and a generic name is refused with the reason and
#       the remedy
#
# TMPDIR must name an existing scratch directory; never the system /tmp.

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
TOOL=$REPO/tools/coverage-report
DATA=$REPO/docs/coverage/native-cuda.jsonl
SCHEMA=$REPO/schema/native-cuda-coverage-3.schema.json
OUT_SCHEMA=$REPO/schema/coverage-report-2.schema.json
MAN=$REPO/man/coverage-report.1
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
W=$(mktemp -d "$TMPDIR/native-cuda-coverage-test.XXXXXXXX") || exit 1

PASSED=0
FAILED=0

# cleanup - remove exactly this run's scratch directory.
# Time:  O(files created by this test).
# Space: O(1).
cleanup() {
	rm -rf "$W"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

ok() {
	PASSED=$((PASSED + 1))
	printf 'ok   %s\n' "$1"
}

fail() {
	FAILED=$((FAILED + 1))
	printf 'FAIL %s\n' "$1"
}

# The planting program: PLANT MODE IN OUT writes a copy of the file with one
# defect.  Rows are chosen by property, never by line number.
cat > "$W/plant.py" <<'EOF'
import json, sys

mode, src, dst = sys.argv[1:4]
recs = [json.loads(l) for l in open(src)]


def first(pred):
    return next(r for r in recs if r.get("record") == "item" and pred(r))


def repo_covered(r):
    return r["status"] == "covered-tested" and any(t["scope"] == "repo" for t in r["tests"])


raw = None


def set_repo(r, path, name):
    """Point every repo-scope test of the row at one file and one name."""
    for t in r["tests"]:
        if t["scope"] == "repo":
            t["path"] = path
            t["name"] = name


if mode == "no-status":
    del first(lambda r: True)["status"]
elif mode == "unknown-status":
    first(lambda r: True)["status"] = "mostly-done"
elif mode == "covered-no-test":
    first(repo_covered)["tests"] = []
elif mode == "test-not-found":
    first(repo_covered)["tests"][0]["path"] = "tests/no_such_test_anywhere.sh"
elif mode == "test-name-not-found":
    r = first(repo_covered)
    for t in r["tests"]:
        if t["scope"] == "repo":
            t["name"] = "no_such_test_in_this_file"
            break
elif mode == "test-name-in-comment":
    set_repo(first(repo_covered), "tests/fixtures/coverage-name.c",
             "comment_only_name")
elif mode == "test-name-in-assert":
    set_repo(first(repo_covered), "tests/fixtures/coverage-name.c",
             "assert_only_name")
elif mode == "test-name-generic":
    set_repo(first(repo_covered), "tests/fixtures/coverage-name.c", "main")
elif mode == "test-name-ok":
    r = first(repo_covered)
    set_repo(r, "tests/fixtures/coverage-name.c", "real_test_name")
    r["item"] = "cuFixtureSymbol"
elif mode == "test-name-same-line-brace":
    r = first(repo_covered)
    set_repo(r, "tests/fixtures/coverage-name.c", "same_line_brace")
    r["item"] = "cuFixtureSymbol"
elif mode == "test-body-missing":
    r = first(repo_covered)
    set_repo(r, "tests/fixtures/coverage-name.c", "empty_body_name")
    r["item"] = "cuFixtureSymbol"
elif mode == "test-body-in-string":
    r = first(repo_covered)
    set_repo(r, "tests/fixtures/coverage-name.c", "string_body_name")
    r["item"] = "cuFixtureSymbol"
elif mode == "test-body-inactive":
    r = first(repo_covered)
    set_repo(r, "tests/fixtures/coverage-name.c", "inactive_body_name")
    r["item"] = "cuFixtureSymbol"
elif mode in ("test-body-elif", "test-body-elif-live", "test-body-paren",
              "test-body-elif-taken", "test-body-hex", "test-body-octal",
              "test-body-line-comment", "test-body-block-comment",
              "test-body-comment-inside", "test-body-line-comment-live"):
    r = first(repo_covered)
    name = {"test-body-elif": "elif_dead_body_name",
            "test-body-elif-live": "elif_live_body_name",
            "test-body-paren": "paren_dead_body_name",
            "test-body-elif-taken": "elif_taken_body_name",
            "test-body-hex": "hex_dead_body_name",
            "test-body-octal": "octal_dead_body_name",
            "test-body-line-comment": "line_comment_dead_body_name",
            "test-body-block-comment": "block_comment_dead_body_name",
            "test-body-comment-inside": "comment_inside_dead_body_name",
            "test-body-line-comment-live": "line_comment_live_body_name"}[mode]
    set_repo(r, "tests/fixtures/coverage-name.c", name)
    r["item"] = "cuFixtureSymbol"
elif mode == "test-body-cublas":
    r = first(lambda r: r["area"] == "cublas" and repo_covered(r))
    set_repo(r, "tests/fixtures/coverage-name.c", "empty_body_name")
    r["item"] = "cublasSgemm"
elif mode == "test-name-shell-if":
    r = first(repo_covered)
    set_repo(r, "tests/fixtures/coverage-name.sh",
             "the label of a check in a condition")
    r["item"] = "cuFixtureSymbol"
elif mode == "test-name-quoted-label":
    r = first(repo_covered)
    set_repo(r, "tests/fixtures/coverage-name.sh",
             "the label of a quoted word")
    r["item"] = "cuFixtureSymbol"
elif mode == "test-name-in-heredoc":
    r = first(repo_covered)
    set_repo(r, "tests/fixtures/coverage-name.sh", "heredoc_only_name")
    r["item"] = "cuFixtureSymbol"
elif mode == "test-name-shell-ok":
    r = first(repo_covered)
    set_repo(r, "tests/fixtures/coverage-name.sh",
             "the label of a real check")
    r["item"] = "cuFixtureSymbol"
elif mode == "test-body-global":
    r = first(repo_covered)
    set_repo(r, "tests/fixtures/coverage-name.c", "empty_body_then_global")
    r["item"] = "cuFixtureSymbol"
elif mode == "test-name-unmatched-paren":
    r = first(repo_covered)
    set_repo(r, "tests/fixtures/coverage-name.c", "unmatched_paren")
    r["item"] = "cuFixtureSymbol"
elif mode == "test-name-keyword":
    r = first(repo_covered)
    set_repo(r, "tests/fixtures/coverage-name.c", "while")
    r["item"] = "cuFixtureSymbol"
elif mode == "test-name-macro-end":
    r = first(repo_covered)
    set_repo(r, "tests/fixtures/coverage-name.c", "COVERAGE_END")
    r["item"] = "cuFixtureSymbol"
elif mode == "test-name-shell-keyword":
    r = first(repo_covered)
    set_repo(r, "tests/fixtures/coverage-name.sh", "default")
    r["item"] = "cuFixtureSymbol"
elif mode == "test-name-bash-keyword":
    r = first(repo_covered)
    set_repo(r, "tests/fixtures/coverage-name.bash", "default")
    r["item"] = "cuFixtureSymbol"
elif mode in ("test-path-null", "test-path-number"):
    r = first(repo_covered)
    t = next(t for t in r["tests"] if t["scope"] == "repo")
    t["path"] = None if mode == "test-path-null" else 42
elif mode == "tests-scalar":
    first(repo_covered)["tests"] = 42
elif mode == "duplicate-unproven-id":
    head = next(x for x in recs if x.get("record") == "header")
    head["device_unproven_rows"].append(head["device_unproven_rows"][0])
elif mode == "missing-implemented":
    first(lambda r: repo_covered(r) and r.get("exported") is True
          and r.get("implementation"))["status"] = "missing"
elif mode == "test-name-not-fixed":
    set_repo(first(repo_covered), "tests/fixtures/coverage-name.sh",
             "case $kind $spelling: the compiler gets $expected")
elif mode == "note-no-test":
    r = first(repo_covered)
    r["notes"] = (r.get("notes") or "") + "; no test names it"
elif mode == "untested-has-test":
    r = first(lambda r: r["status"] == "implemented-untested")
    r["tests"] = []
    r["notes"] = "fatbin_reader_test.c"
elif mode in ("stream-refusal-stale", "stream-refusal-ok"):
    r = first(repo_covered)
    r["notes"] = "exported; only the default stream (NULL) is accepted"
    r["implementation"] = ("lib/libcudart" if mode == "stream-refusal-stale"
                           else "tests/fixtures/coverage-stream.c")
elif mode == "test-mixed-scope":
    r = first(repo_covered)
    r["tests"].append({"scope": "unmerged-branch",
                       "path": "tests/other_cublas_test.sh",
                       "branch": "agent/2432-cublas-subset",
                       "name": "a case of another tree", "checked": False})
elif mode == "test-path-outside":
    r = first(repo_covered)
    for t in r["tests"]:
        if t["scope"] == "repo":
            t["path"] = "../../etc/passwd"
            break
elif mode == "untested-test-missing":
    r = first(lambda r: r["status"] == "covered-untested")
    for t in r["tests"]:
        if t["scope"] == "repo":
            t["path"] = "tests/fixtures/coverage-name-none.c"
            break
elif mode == "status-unproven":
    r = first(lambda r: r["status"] == "covered-untested")
    r["status"] = "covered-tested"
elif mode == "unproven-list-missing":
    r = first(lambda r: r["status"] == "covered-untested")
    head = next(x for x in recs if x.get("record") == "header")
    head["device_unproven_rows"] = [i for i in head["device_unproven_rows"]
                                    if i != r["id"]]
elif mode == "status-listed-wrong":
    r = first(lambda r: r["status"] == "covered-untested")
    r["status"] = "implemented-untested"
elif mode == "evidence-stale":
    r = first(lambda r: r["status"] == "covered-untested")
    other = first(lambda r: r["status"] == "covered-tested"
                  and r.get("evidence"))
    r["evidence"] = other.get("evidence")
elif mode == "id-unknown":
    head = next(x for x in recs if x.get("record") == "header")
    head["device_unproven_rows"] = head["device_unproven_rows"] + \
        ["driver_api-9999"]
elif mode == "status-no-repo-test":
    r = first(lambda r: r["status"] == "covered-untested")
    for t in r["tests"]:
        if t.get("scope") == "repo":
            t["scope"] = "openmesa"
            t["branch"] = "agent/2433-llama-native"
elif mode == "listed-no-status":
    r = first(lambda r: r["status"] == "covered-untested")
    del r["status"]
elif mode == "status-two-defects":
    r = first(lambda r: r["status"] == "covered-untested")
    other = first(lambda r: r["status"] == "covered-tested"
                  and r.get("evidence"))
    r["evidence"] = other.get("evidence")
    for t in r["tests"]:
        if t.get("scope") == "repo":
            t["scope"] = "openmesa"
            t["branch"] = "agent/2433-llama-native"
elif mode == "duplicate-row":
    row = dict(first(lambda r: True))
    row["id"] = "ptx-9999"
    recs.append(row)
elif mode == "duplicate-id":
    row = dict(first(lambda r: True))
    row["item"] = "a different item"
    recs.append(row)
elif mode == "no-section":
    row = dict(first(lambda r: True))
    row["id"] = "ptx-9999"
    row["item"] = "a different item"
    row["area"] = "ptx"
    recs[:] = [r for r in recs if not (r.get("record") == "section" and r["area"] == "ptx")]
    recs.append(row)
elif mode == "not-json":
    raw = "{this is not json\n"
elif mode == "wrong-type":
    first(lambda r: True)["consumers"] = "llama.cpp"
elif mode == "unhashable":
    r = first(lambda r: True)
    r["id"], r["area"], r["item"] = ["x"], {"y": 1}, ["z"]
elif mode == "second-header":
    recs.append(dict(recs[0]))
elif mode == "branch-missing":
    r = first(lambda r: r["status"] == "covered-tested" and any(
        t["scope"] != "repo" for t in r["tests"]))
    for t in r["tests"]:
        t.pop("branch", None)
else:
    sys.exit("unknown mode " + mode)
with open(dst, "w") as f:
    for r in recs:
        f.write(json.dumps(r) + "\n")
    if raw:
        f.write(raw)
EOF

# rules_are WANT FILE - run --check --json and succeed when the rules
# reported are exactly [WANT] and the exit status is 1.
# Time:  O(rows).
# Space: O(rows).
rules_are() {
	python3 -I "$TOOL" --check --json --file "$2" > "$W/out.json" 2> "$W/err"
	_rc=$?
	[ "$_rc" -eq 1 ] || return 1
	python3 -I -c '
import json, sys
d = json.load(open(sys.argv[1]))
fields = {
    "status-unproven": "device_unproven_rows",
    "status-unlisted": "device_unproven_rows",
    "status-listed-wrong": "status",
    "evidence-stale": "evidence",
    "id-unknown": "device_unproven_rows",
    "status-no-repo-test": "tests",
}
for v in d["check"]["violations"]:
    field = fields.get(v["rule"])
    assert not field or field in v["message"], v
got = sorted({v["rule"] for v in d["check"]["violations"]})
assert got == sorted(sys.argv[2].split(",")), got
assert d["check"]["status"] == "violations"
' "$W/out.json" "$1"
}

# Check the native driver symbols using the same parser as the library.
if awk -f "$REPO/lib/libcuda/version_map.awk" "$REPO/lib/libcuda/Version.map" \
    > "$W/driver-exports" && python3 - "$DATA" "$W/driver-exports" <<'PY'
import json
import sys

with open(sys.argv[2]) as symbols:
    exports = set(symbols.read().splitlines())
if not exports:
    sys.exit("empty driver export list")
# The library's own extensions are no rows of the CUDA interface.  The six
# legacy entry points have no row yet: the list of them only gets shorter (an
# export of the list that goes away or gets its row is no failure), a new
# export without a row is refused.
OWN_PREFIX = "cudaNative"
NO_ROW_YET = {"cuFuncSetBlockShape", "cuFuncSetSharedSize",
              "cuMipmappedArrayGetLevel", "cuParamSetf", "cuParamSeti",
              "cuParamSetv"}
stale = []
rows = set()
with open(sys.argv[1]) as inventory:
    for row in map(json.loads, inventory):
        if row.get("area") != "driver_api":
            continue
        rows.add(row.get("item"))
        if row.get("item") not in exports:
            continue
        if not row["exported"] or row["status"] == "missing":
            stale.append(row["item"])
if stale:
    sys.exit("unrecorded driver exports: " + ", ".join(stale))
unrecorded = {e for e in exports if e not in rows and
              not e.startswith(OWN_PREFIX)}
if unrecorded - NO_ROW_YET:
    sys.exit("exports with no row: " +
             ", ".join(sorted(unrecorded - NO_ROW_YET)) +
             " (the known ones: " + ", ".join(sorted(NO_ROW_YET)) + ")")
PY
then
	ok "driver inventory reflects the library exports"
else
	fail "driver inventory reflects the library exports"
fi
# rules_none FILE - run --check --json and succeed when nothing is wrong.
# Time:  O(rows).
# Space: O(rows).
rules_none() {
	python3 -I "$TOOL" --check --json --file "$1" > "$W/out.json" 2> "$W/err"
	_rc=$?
	[ "$_rc" -eq 0 ] || return 1
	python3 -I -c '
import json, sys
d = json.load(open(sys.argv[1]))
assert d["check"]["status"] == "ok", d["check"]["violations"]
' "$W/out.json"
}

# (a) the real file passes.
python3 -I "$TOOL" --check > "$W/real.out" 2>&1
RC=$?
if [ "$RC" -eq 0 ] && grep -q '^check: ok$' "$W/real.out"; then
	ok "(a) the real inventory passes --check"
else
	fail "(a) the real inventory fails --check (rc=$RC)"
	sed -n 1,20p "$W/real.out"
fi

# (b) counts equal the rows, per status.
python3 -I "$TOOL" --json > "$W/counts.json" 2> "$W/err"
if python3 -I -c '
import json, sys
d = json.load(open(sys.argv[1]))
rows = [json.loads(l) for l in open(sys.argv[2])]
items = [r for r in rows if r["record"] == "item"]
import re
by_id = {r["id"]:r for r in items}
for item in items:
    for date in re.findall(r"\d{4}-\d{2}-\d{2}", item.get("evidence") or "", re.ASCII):
        assert date <= rows[0]["audit_date"], item["id"]
    if item["status"] == "covered-tested":
        assert not any(t.get("path","").endswith("fake_cublas.c") for t in item["tests"])
    if "cublaslt_refuse.c" in item.get("notes",""):
        assert item["status"] == "missing"
for api, feature in (("runtime_api-0113","features-0019"), ("runtime_api-0116","features-0021")):
    assert by_id[api]["exported"] == by_id[feature]["exported"] == True
    assert by_id[api]["status"] == by_id[feature]["status"]
t = d["counts"]["total"]
assert t["rows"] == len(items) > 0, (t, len(items))
for s in json.load(open(sys.argv[3]))["$defs"]["status"]["enum"]:
    assert t[s] == sum(1 for r in items if r["status"] == s), s
assert sum(a["rows"] for a in d["counts"]["areas"].values()) == len(items)
' "$W/counts.json" "$DATA" "$SCHEMA"; then
	ok "(b) the counts equal the rows of the file, per status"
else
	fail "(b) the counts differ from the rows of the file"
fi

# (b2) the rows no run on a device proves are the ones the header lists, and
# they carry no evidence: the run of the test boot predates the fix of the
# nvrm provider, and the NVML subset has never run on a device.
if python3 -I -c '
import json, sys
rows = [json.loads(l) for l in open(sys.argv[1])]
head = next(r for r in rows if r.get("record") == "header")
items = [r for r in rows if r["record"] == "item"]
listed = set(head["device_unproven_rows"])
untested = {r["id"] for r in items if r["status"] == "covered-untested"}
assert len(head["device_unproven_rows"]) == len(listed), "the list names a row twice"
assert listed == untested, (sorted(listed ^ untested))
for r in items:
    if r["status"] == "covered-untested":
        assert not r.get("evidence"), (r["id"], r.get("evidence"))
' "$DATA"; then
	ok "(b2) the header lists exactly the rows no run on a device proves, and none of them carries an evidence"
else
	fail "(b2) the header does not list the rows no run on a device proves, or one of them carries an evidence"
fi

# (c) each planted defect is refused with exactly its rule.
for CASE in "no-status status-missing" "unknown-status status-unknown" \
    "covered-no-test test-missing" "test-not-found test-not-found" \
    "test-name-not-found test-name-not-found" \
    "test-name-in-comment test-name-not-found" \
    "test-name-in-assert test-name-not-found" \
    "test-name-in-heredoc test-name-not-found" \
    "test-name-generic test-name-not-found" \
    "test-body-missing test-body-missing" \
    "test-body-in-string test-body-missing" \
    "test-body-inactive test-body-missing" \
    "test-body-elif test-body-missing" \
    "test-body-paren test-body-missing" \
    "test-body-elif-taken test-body-missing" \
    "test-body-hex test-body-missing" \
    "test-body-octal test-body-missing" \
    "test-body-line-comment test-body-missing" \
    "test-body-block-comment test-body-missing" \
    "test-body-comment-inside test-body-missing" \
    "test-body-cublas test-body-missing" \
    "test-name-quoted-label test-name-not-found" \
    "test-body-global test-body-missing" \
    "test-name-unmatched-paren test-name-not-found" \
    "test-name-keyword test-name-not-found" \
    "test-name-macro-end test-name-not-found" \
    "test-path-null schema-invalid,test-not-found" \
    "test-path-number schema-invalid,test-not-found" \
    "tests-scalar schema-invalid" \
    "duplicate-unproven-id schema-invalid" \
    "test-path-outside test-not-found" \
    "untested-test-missing test-not-found" \
    "status-unproven status-unproven" \
    "unproven-list-missing status-unlisted" \
    "status-listed-wrong status-listed-wrong" \
    "evidence-stale evidence-stale" \
    "id-unknown id-unknown" \
    "status-no-repo-test status-no-repo-test" \
    "status-two-defects evidence-stale,status-no-repo-test" \
    "listed-no-status status-missing" \
    "duplicate-row duplicate-row" "duplicate-id duplicate-id" \
    "no-section section-missing" "not-json line-not-json" \
    "wrong-type schema-invalid" "second-header header-count" \
    "branch-missing test-branch-missing" \
    "missing-implemented missing-implemented,missing-test-not-red,red-test-missing" \
    "test-name-not-fixed test-name-not-fixed" \
    "note-no-test note-no-test" \
    "untested-has-test untested-has-test" \
    "stream-refusal-stale stream-refusal-stale"; do
	set -- $CASE
	if ! python3 -I "$W/plant.py" "$1" "$DATA" "$W/bad-$1.jsonl" 2> "$W/err"; then
		fail "(c) $1: could not plant the defect"
		continue
	fi
	if rules_are "$2" "$W/bad-$1.jsonl"; then
		ok "(c) $1 is refused with exactly $2"
	else
		fail "(c) $1 is not refused with exactly $2"
		python3 -I "$TOOL" --check --file "$W/bad-$1.jsonl" | tail -3
	fi
done

# The names a file really holds are taken: a definition of the fixture, and a
# definition whose brace is on the line of its parameter list, are both
# accepted, and nothing is reported.
for CASE in "test-name-ok" "test-name-same-line-brace" "test-body-elif-live" "test-body-line-comment-live" "test-name-shell-if" "test-name-shell-ok" \
    "test-name-shell-keyword" "test-name-bash-keyword" "stream-refusal-ok"; do
	if ! python3 -I "$W/plant.py" "$CASE" "$DATA" "$W/ok-$CASE.jsonl" 2> "$W/err"; then
		fail "(c) $CASE: could not plant the row"
		continue
	fi
	if rules_none "$W/ok-$CASE.jsonl"; then
		ok "(c) $CASE is accepted"
	else
		fail "(c) $CASE is not accepted"
		python3 -I "$TOOL" --check --file "$W/ok-$CASE.jsonl" | tail -3
	fi
done

# A row whose key fields are lists or objects is a violation, never a crash:
# the tool exits 1 with a parseable document, not 1 with a traceback.
python3 -I "$W/plant.py" unhashable "$DATA" "$W/bad-unhashable.jsonl"
python3 -I "$TOOL" --check --json --file "$W/bad-unhashable.jsonl" > "$W/u.json" 2> "$W/u.err"
RC=$?
if [ "$RC" -eq 1 ] && [ ! -s "$W/u.err" ] && python3 -I -c '
import json, sys
d = json.load(open(sys.argv[1]))
assert d["check"]["status"] == "violations"
' "$W/u.json"; then
	ok "(c) a row with list or object key fields is refused without a crash"
else
	fail "(c) a row with list or object key fields crashes the tool (rc=$RC)"
fi

# (d) output forms.
python3 -I "$TOOL" --json > "$W/all.json" 2> "$W/err"
if python3 -I -c '
import json, sys, importlib.machinery, importlib.util
tool, outschema, path = sys.argv[1:4]
loader = importlib.machinery.SourceFileLoader("coverage_report", tool)
spec = importlib.util.spec_from_loader("coverage_report", loader)
m = importlib.util.module_from_spec(spec)
loader.exec_module(m)
schema = json.load(open(outschema))
doc = json.load(open(path))
assert m.validate(doc, schema, schema) == [], m.validate(doc, schema, schema)
t = doc["counts"]["total"]
assert t["verified"] + t["unverified"] == t["covered-tested"] + t["covered-untested"], t
' "$TOOL" "$OUT_SCHEMA" "$W/all.json"; then
	ok "(d) the whole file validates against the output schema and the split adds up"
else
	fail "(d) the whole file does not validate against the output schema"
fi
if python3 -I -B -c '
import json, re, runpy, sys
from pathlib import Path

tool, repo, man = sys.argv[1:4]
module = runpy.run_path(tool)
root = Path(repo)
fixtures = ((1, None, "coverage-report.json"), (2, 1, "coverage-report-2.json"))
for major, wrong_major, fixture in fixtures:
    schema = json.loads((root / "schema" / f"coverage-report-{major}.schema.json").read_text())
    report = json.loads((root / "tests" / "fixtures" / fixture).read_text())
    validate = module["validate"]
    assert validate(report, schema, schema) == []
    if wrong_major is None:  # the frozen version 1 schema is not narrowed: a narrowing needs a new major
        continue
    report["report_version"]["major"] = wrong_major
    errors = validate(report, schema, schema)
    assert any(error.startswith("$.report_version.major:") for error in errors), errors

assert "while" not in module["c_names"]("} while (0)\n")
rules = {value for name, value in module.items() if name.startswith("RULE_")}
documented = set(re.findall(r"^\.It Li ([-a-z]+)$", Path(man).read_text(), re.M))
assert rules == documented, (rules - documented, documented - rules)
' "$TOOL" "$REPO" "$MAN"; then
	ok "(d) report majors are enforced, literal macro ends are ignored and rules are documented"
else
	fail "(d) report major, literal macro end or rule documentation check"
fi
python3 -I "$TOOL" --json --consumer llama.cpp --status missing > "$W/c.json" 2> "$W/err"
if python3 -I -c '
import json, sys, importlib.machinery, importlib.util
tool, outschema, path = sys.argv[1:4]
loader = importlib.machinery.SourceFileLoader("coverage_report", tool)
spec = importlib.util.spec_from_loader("coverage_report", loader)
m = importlib.util.module_from_spec(spec)
loader.exec_module(m)
schema = json.load(open(outschema))
doc = json.load(open(path))
assert m.validate(doc, schema, schema) == [], m.validate(doc, schema, schema)
assert doc["rows"] and all("llama.cpp" in r["consumers"] and r["status"] == "missing" for r in doc["rows"])
rv = doc["report_version"]
assert [rv["major"], rv["minor"], rv["patch"]] == [int(x) for x in rv["string"].split(".")]
' "$TOOL" "$OUT_SCHEMA" "$W/c.json"; then
	ok "(d) --json --consumer is filtered and validates against the output schema"
else
	fail "(d) --json --consumer output is wrong"
fi
python3 -I "$TOOL" --jsonl --consumer vllm-pytorch --area runtime_api --check > "$W/c.jsonl" 2> "$W/err"
if python3 -I -c '
import json, sys
lines = [json.loads(l) for l in open(sys.argv[1])]
kinds = [r["record"] for r in lines]
assert kinds[0] == "header" and kinds[-1] == "end", kinds[:2]
rows = [r for r in lines if r["record"] == "row"]
assert rows and all(r["area"] == "runtime_api" and "vllm-pytorch" in r["consumers"] for r in rows)
assert lines[-1]["rows"] == len(rows) and lines[-1]["violations"] == 0
' "$W/c.jsonl"; then
	ok "(d) --jsonl lists header, area records, rows and an end record"
else
	fail "(d) --jsonl output is wrong"
fi
python3 -I "$TOOL" --consumer general --area ptx > "$W/c.txt" 2> "$W/err"
if [ $? -eq 0 ] && grep -q '^ptx-[0-9][0-9][0-9][0-9]	' "$W/c.txt"; then
	ok "(d) the text form lists the rows of a consumer"
else
	fail "(d) the text form does not list the rows"
fi

# (e) usage errors, help and the man page.
python3 -I "$TOOL" --consumer nobody > /dev/null 2> "$W/err"
RC1=$?
python3 -I "$TOOL" --no-such-option > /dev/null 2> "$W/err"
RC2=$?
python3 -I "$TOOL" --file "$W/does-not-exist.jsonl" > /dev/null 2> "$W/err"
RC3=$?
if [ "$RC1" -eq 2 ] && [ "$RC2" -eq 2 ] && [ "$RC3" -eq 2 ]; then
	ok "(e) a wrong consumer, a wrong option and a missing file exit 2"
else
	fail "(e) usage errors exit $RC1 $RC2 $RC3, want 2 2 2"
fi
HELP=$(python3 -I "$TOOL" --help)
MISSING=
for OPT in --file --schema --root --json --jsonl --missing --check --consumer --status --area; do
	case $HELP in *"$OPT"*) ;; *) MISSING="$MISSING $OPT" ;; esac
	grep -q -e "^\.\(It\|Op\) Fl ${OPT#-}\( \|\$\)" "$MAN" || MISSING="$MISSING man:$OPT"
done
if [ -z "$MISSING" ]; then
	ok "(e) --help and the man page name every option"
else
	fail "(e) not named:$MISSING"
fi
if command -v mandoc > /dev/null 2>&1 && [ -z "$(mandoc -T lint -W warning "$MAN" 2>&1)" ]; then
	ok "(e) the man page lints clean"
else
	fail "(e) the man page does not lint clean (or mandoc is missing)"
fi

# The schema file itself is JSON and its status values are the header's.
if python3 -I -c '
import json, sys
s = json.load(open(sys.argv[1]))
h = json.loads(open(sys.argv[2]).readline())
assert s["$defs"]["status"]["enum"] == h["status_values"]
assert [h["schema_version_major"], h["schema_version_minor"], h["schema_version_patch"]] == [int(x) for x in h["schema_version"].split(".")]
' "$SCHEMA" "$DATA"; then
	ok "the header's status values are the schema's and its version parts are numbers"
else
	fail "the header and the schema disagree"
fi

# The split of the covered rows: a row whose repo test names nothing is not
# verified, even when the check was not asked for.
python3 -I "$W/plant.py" test-name-not-found "$DATA" "$W/bad-split.jsonl" 2> "$W/err"
python3 -I "$TOOL" --json --file "$DATA" > "$W/real.json" 2> "$W/err"
python3 -I "$TOOL" --json --file "$W/bad-split.jsonl" > "$W/bad.json" 2> "$W/err"
if python3 -I -c '
import json, sys
real = json.load(open(sys.argv[1]))["counts"]["total"]
bad = json.load(open(sys.argv[2]))["counts"]["total"]
assert bad["verified"] == real["verified"] - 1, (real, bad)
assert bad["unverified"] == real["unverified"] + 1, (real, bad)
' "$W/real.json" "$W/bad.json"; then
	ok "(f) a row whose repo test names nothing is not counted as verified"
else
	fail "(f) the verified count does not follow the name check"
fi

# A row with a test of this tree and a test of another tree is counted once:
# the split of the covered rows is a partition.
python3 -I "$W/plant.py" test-mixed-scope "$DATA" "$W/mixed.jsonl" 2> "$W/err"
python3 -I "$TOOL" --json --file "$W/mixed.jsonl" > "$W/mixed.json" 2> "$W/err"
if python3 -I -c '
import json, sys
real = json.load(open(sys.argv[1]))["counts"]["total"]
mixed = json.load(open(sys.argv[2]))["counts"]["total"]
assert mixed["verified"] == real["verified"], (real, mixed)
assert mixed["unverified"] == real["unverified"], (real, mixed)
assert mixed["verified"] + mixed["unverified"] == mixed["covered-tested"] + mixed["covered-untested"], mixed
' "$W/real.json" "$W/mixed.json"; then
	ok "(f) a row with a test of this tree and one of another tree is counted once"
else
	fail "(f) a mixed row is counted twice"
fi

# A generic name is refused with the reason and the remedy.
python3 -I "$TOOL" --check --json --file "$W/bad-test-name-generic.jsonl" \
    > "$W/out.json" 2> "$W/err"
if python3 -I -c '
import json, sys
d = json.load(open(sys.argv[1]))
msgs = [v["message"] for v in d["check"]["violations"]]
assert any("too generic" in m for m in msgs), msgs
' "$W/out.json"; then
	ok "(f) a generic name is refused with the reason and the remedy"
else
	fail "(f) the refusal of a generic name does not say why"
fi

# Compare the published table with the inventory, including overlapping audiences.
if python3 -I "$TOOL" --missing > "$W/missing.md" &&
    cmp "$W/missing.md" "$REPO/docs/coverage/MISSING.md" &&
    python3 -I - "$DATA" "$W/missing.md" "$TOOL" <<'PY'
import json
import sys

rows = [json.loads(line) for line in open(sys.argv[1])]
missing = [r for r in rows if r.get("status") == "missing"]
table = [line.split("|") for line in open(sys.argv[2]) if line.startswith("| ")][1:]
assert sum(int(r[3]) for r in table) == len(missing)
for column, tag in enumerate(("llama.cpp", "vllm-pytorch", "general"), start=4):
    assert sum(int(r[column]) for r in table) == sum(tag in r["consumers"] for r in missing)
import runpy
priorities = runpy.run_path(sys.argv[3])["PRIORITIES"]
matched = [key for key in priorities if any(
    (r["area"], r["section"]) == key and "vllm-pytorch" in r["consumers"] for r in missing)]
assert [(r[1].strip(), r[2].strip()) for r in table[:len(matched)]] == matched
assert f"The first {len(matched)} groups" in open(sys.argv[2]).read()
assert all(r[7].strip() for r in table)
assert len({(r[1], r[2]) for r in table}) == len(table)
PY
then
	ok "missing groups reproduce inventory counts and consumer overlaps"
else
	fail "missing groups or published table differ from the inventory"
fi

printf 'passed: %s failed: %s\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ]
