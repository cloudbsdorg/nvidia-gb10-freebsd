#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# coverage_rules_test.sh - the rules of tools/coverage-report about the red
# set and the ids, each shown twice: a right red set passes the rule, a wrong
# one makes the rule fire, and only that rule.
#
# The comparison with the base (the list may only lose entries, an id keeps
# its item and its generation) is a function of the tree and of a base: the
# controls give the base as a directory (--base-dir) that the test writes, so
# no repository is made, nothing is committed or checked out.  The way
# through the version control tool (--limit-ref, the merge base) is tried on
# the real history of this repository, read only.
#   red-test-missing     a missing row with no entry and not on the list
#   red-list-stale       the list holds a row that has an entry (or is not missing)
#   red-list-grew        the list holds a row that the base does not list (the
#                        count is the same: a new row took an old one's place)
#   red-list-unreadable  the list is gone
#   red-entry-orphan     an entry for a row that is not missing
#   red-entry-mismatch   an entry whose function is not the row's
#   red-entry-duplicate  two entries for one row
#   red-ref-unreadable   a branch that is not there
#   missing-test-not-red a missing row that names a test outside the red set
#   id-changed           an id whose item or GPU generation differs from the base
#   duplicate-id         two rows with one id
# usage: sh tests/red/coverage_rules_test.sh   (TMPDIR names a scratch directory)

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/../.." && pwd)
: "${TMPDIR:?set TMPDIR to the scratch directory}"
W=$(mktemp -d "$TMPDIR/red-rules-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM
PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
skip() { printf 'skip %s\n' "$1"; }

TOOL=$REPO/tools/coverage-report
INV=docs/coverage/native-cuda.jsonl
R=$W/root	# the tree under test
B=$W/base	# the base: what the main branch holds

# reset: the tree and the base as they are in the repository
reset() {
	rm -rf "$R" "$B"
	mkdir -p "$R/docs/coverage" "$R/schema" "$R/tests/red" "$B/docs/coverage" "$B/tests/red"
	cp "$REPO/$INV" "$R/docs/coverage/"
	cp "$REPO/$INV" "$B/docs/coverage/"
	cp "$REPO/schema/"*.json "$R/schema/"
	cp "$REPO"/tests/red/*.tab "$REPO/tests/red/UNCOVERED" "$R/tests/red/"
	cp "$REPO/tests/red/UNCOVERED" "$B/tests/red/"
}

# EXTRA: the options of the call (the default is the base directory)
# rules: the rules of the red set and of the ids that the tool reports
# a tool that ends with 2, or whose answer cannot be read, is reported as
# tool-status-N, never as "no rule fired"
rules() {
	python3 -I "${CHECKER:-$TOOL}" --check --json --root "$R" --file "$R/$INV" \
	    ${EXTRA---base-dir "$B"} >"$W/out.json" 2>"$W/err"
	_rc=$?
	if [ "$_rc" -ge 2 ]; then
		echo "tool-status-$_rc"
		return
	fi
	python3 -I -c '
import json, sys
try:
    d = json.load(open(sys.argv[1]))
    viols = d["check"]["violations"]
except (OSError, ValueError, KeyError, TypeError):
    print("tool-unreadable")
    sys.exit(0)
for r in sorted({v["rule"] for v in viols
                 if v["rule"].startswith(("red-", "missing-test-not-red", "id-changed", "duplicate-id"))}):
    print(r)' "$W/out.json"
}
expect() {	# expect NAME WANTED-RULES(space separated, may be empty)
	_got=$(rules | tr '\n' ' ' | sed 's/ $//')
	if [ "$_got" = "$2" ]; then ok "$1"; else bad "$1 (rules: '$_got', wanted '$2')"; fi
}
# edit_rows FILE PYTHON-STATEMENTS: change the rows of an inventory (rows is the list)
edit_rows() {
	python3 -I - "$1" "$2" <<'EOF'
import json, sys
path, body = sys.argv[1:3]
rows = [json.loads(l) for l in open(path)]
exec(body)
open(path, "w").write("".join(json.dumps(r) + "\n" for r in rows))
EOF
}
first_listed() { grep -v '^#' "$R/tests/red/UNCOVERED" | sed -n '1p'; }
first_entry() { grep -h '^runtime_api-' "$R/tests/red/runtime_api.tab" | sed -n '1p' | cut -d'|' -f1 | tr -d ' '; }
code() {	# code COMMAND...: the exit status, the output in $W/out
	"$@" >"$W/out" 2>&1
	return $?
}

reset
expect "the red set of the tree breaks no rule" ""

reset
_id=$(first_listed)
grep -v "^$_id\$" "$R/tests/red/UNCOVERED" >"$W/u" && cp "$W/u" "$R/tests/red/UNCOVERED"
expect "a missing row that has no entry and is off the list is refused" "red-test-missing"

reset
_id=$(first_entry)
printf '%s\n' "$_id" >>"$R/tests/red/UNCOVERED"
expect "a row that has an entry and is on the list is refused" "red-list-grew red-list-stale"

# the count stays the same and a new row takes an old one's place
reset
_id=$(first_entry)
grep -v "^$_id " "$R/tests/red/runtime_api.tab" >"$W/t" && cp "$W/t" "$R/tests/red/runtime_api.tab"
printf '%s\n' "$_id" >>"$R/tests/red/UNCOVERED"
expect "a list that has a row the base does not list is refused" "red-list-grew"

reset
_id=$(first_entry)
grep -v "^$_id " "$R/tests/red/runtime_api.tab" >"$W/t" && cp "$W/t" "$R/tests/red/runtime_api.tab"
expect "an entry taken away leaves its row without a test: refused" "red-test-missing"

reset
sed 's/^runtime_api-0003 /runtime_api-0001 /' "$R/tests/red/runtime_api.tab" >"$W/t" && cp "$W/t" "$R/tests/red/runtime_api.tab"
expect "an entry for a row that is not missing is refused (and its own row lacks one)" "red-entry-orphan red-test-missing"

reset
sed 's/| cudaDeviceSetLimit |/| cudaDeviceGetLimit |/' "$R/tests/red/runtime_api.tab" >"$W/t" && cp "$W/t" "$R/tests/red/runtime_api.tab"
expect "an entry whose function is not the row's is refused" "red-entry-mismatch"

reset
printf 'runtime_api-0003 | cudaWrongName | symbol-absent | s | p | cudaWrongName(&x)==OK; x==1\n' >"$R/tests/red/aaa.tab"
expect "a second entry for a row is refused and judged" "red-entry-duplicate red-entry-mismatch"

reset
rm "$R/tests/red/UNCOVERED"
expect "a list that is gone is refused" "red-list-unreadable"

# tests that a missing row names
reset
edit_rows "$R/$INV" 'for r in rows:
    if r.get("id") == "runtime_api-0003":
        r["tests"] = [{"scope": "repo", "path": "tests/foo_test.sh", "checked": False, "name": "x"}]'
expect "a missing row that names a test that is not there is refused" "missing-test-not-red"
reset
edit_rows "$R/$INV" 'for r in rows:
    if r.get("id") == "runtime_api-0003":
        r["tests"] = [{"scope": "repo", "path": "tests/red/red_probe.c", "checked": False, "name": "x"}]'
expect "a file of the directory that is no table is not in the red set" "missing-test-not-red"
reset
cp "$REPO/tests/red/red_probe.c" "$R/tests/red/"
edit_rows "$R/$INV" 'for r in rows:
    if r.get("id") == "runtime_api-0003":
        r["tests"] = [{"scope": "repo", "path": "tests/red/runtime_api.tab", "checked": False, "name": "x"}]'
expect "a missing row that names its red table passes the rule" ""

# the ids against the base
reset
edit_rows "$R/$INV" 'for r in rows:
    if r.get("id") == "driver_api-0001":
        r["item"] = "cuGetErrorNameOther"'
expect "an id that changed its item is refused" "id-changed"
reset
edit_rows "$R/$INV" 'for r in rows:
    if r.get("id") == "driver_api-0001":
        r["item"] = r["item"].swapcase()'
expect "an id whose item changed only its letter case is accepted" ""
reset
edit_rows "$R/$INV" 'for r in rows:
    if r.get("id") == "arch_matrix-0001":
        r["min_sm"] = 80'
expect "an id that changed only min_sm is refused" "id-changed"
reset
edit_rows "$R/$INV" 'for r in rows:
    if r.get("id") == "arch_matrix-0001":
        r["arch_limits"] = "sm_80"'
expect "an id that changed only arch_limits is refused" "id-changed"
reset
edit_rows "$R/$INV" 'for r in rows:
    if r.get("id") == "arch_matrix-0001":
        r["notes"] = "a different note"'
expect "an id whose note changes keeps its place" ""
reset
edit_rows "$R/$INV" 'new = dict(next(r for r in rows if r.get("id") == "arch_matrix-0001"))
new["id"] = "arch_matrix-9999"
new["min_sm"] = 80
new["arch_limits"] = "sm_80"
rows.append(new)'
expect "a new id for a new target is accepted" ""
reset
edit_rows "$R/$INV" 'dup = dict(next(r for r in rows if r.get("id") == "driver_api-0001"))
dup["item"] = "cuSomethingElse"
rows.append(dup)'
expect "a second row with an id is refused (and the id's item differs)" "duplicate-id id-changed"

# the red set in a directory of another name (and one with pattern characters)
for dir in qa/red 'qa/red[1]'; do
	reset
	mkdir -p "$R/$dir" "$B/$dir"
	cp "$REPO"/tests/red/*.tab "$REPO/tests/red/UNCOVERED" "$R/$dir/"
	cp "$REPO/tests/red/UNCOVERED" "$B/$dir/"
	edit_rows "$R/$INV" "for r in rows:
    if r.get('id') == 'runtime_api-0003':
        r['tests'] = [{'scope': 'repo', 'path': '$dir/runtime_api.tab', 'checked': False, 'name': 'x'}]"
	EXTRA="--base-dir $B --red $R/$dir" expect "the red set in $dir is the one that is read" ""
done

# a checker that crashes is not "no rule fired": the harness says so
reset
printf "raise SystemExit(2)\n" >"$W/stub.py"
CHECKER=$W/stub.py
expect "a checker that ends with 2 is not taken for a clean run" "tool-status-2"
CHECKER=
reset
printf '{"record":"item","id":[]}\n' >"$B/$INV"
code python3 -I "$TOOL" --check --root "$R" --file "$R/$INV" --base-dir "$B"
_rc=$?
[ "$_rc" -eq 2 ] && ! grep -q Traceback "$W/out" && ok "a base row whose id is not text exits 2 without a traceback" ||
    bad "a base row whose id is not text exits 2 without a traceback (rc $_rc)"

# input that cannot be read is told with status 2, not a traceback
reset
printf '\377\376 not text\n' >"$R/tests/red/bad.tab"
code python3 -I "$TOOL" --check --root "$R" --file "$R/$INV" --base-dir "$B"
_rc=$?
[ "$_rc" -eq 2 ] && ! grep -q Traceback "$W/out" && ok "a table that is not text exits 2 without a traceback" ||
    bad "a table that is not text exits 2 without a traceback (rc $_rc)"
reset
echo 'not json' >"$B/$INV"
code python3 -I "$TOOL" --check --root "$R" --file "$R/$INV" --base-dir "$B"
_rc=$?
[ "$_rc" -eq 2 ] && ! grep -q Traceback "$W/out" && ok "a base inventory that is not JSON exits 2" ||
    bad "a base inventory that is not JSON exits 2 (rc $_rc)"

# ---- the way through the version control tool: the real history, read only
# a branch that is not there cannot be compared with: refused, not skipped
code python3 -I "$TOOL" --check --json --root "$REPO" --limit-ref nowhere
python3 -I -c '
import json, sys
d = json.load(open(sys.argv[1]))
sys.exit(0 if any(v["rule"] == "red-ref-unreadable" for v in d["check"]["violations"]) else 1)' "$W/out"
[ $? -eq 0 ] && ok "a limit ref that is not there is refused" || bad "a limit ref that is not there is refused"

# the base is the merge base, not the tip of the ref: for a branch whose tip is
# not where it parted from HEAD and whose inventory keys differ there, the
# rows are those of the merge base
python3 -I - "$TOOL" "$REPO" "$INV" >"$W/mb.out" 2>&1 <<'EOF'
import importlib.machinery, importlib.util, subprocess, sys
tool, root, rel = sys.argv[1:4]
loader = importlib.machinery.SourceFileLoader("cr", tool)
spec = importlib.util.spec_from_loader("cr", loader)
cr = importlib.util.module_from_spec(spec)
loader.exec_module(cr)
def run(*args):
    return subprocess.run(["git", "-C", root] + list(args), capture_output=True, text=True)
def at(rev):
    out = run("show", "%s:%s" % (rev, rel))
    return cr.rows_of(out.stdout, rev) if out.returncode == 0 else None
names = run("for-each-ref", "--format=%(refname:short)", "refs/heads", "refs/remotes").stdout.split()
for name in names:
    base = run("merge-base", "HEAD", name).stdout.split()
    tip = run("rev-parse", name).stdout.split()
    if not base or not tip or base[0] == tip[0]:
        continue
    rows_base, rows_tip = at(base[0]), at(tip[0])
    if rows_base is None or rows_tip is None or rows_base == rows_tip:
        continue
    label, listed, rows = cr.base_of_ref(root, name, rel, "tests/red/UNCOVERED")
    assert rows == rows_base, "the rows are not those of the merge base"
    assert rows != rows_tip, "the rows are those of the tip of the branch"
    print("tried " + name)
    break
else:
    print("no pair")
EOF
_rc=$?
if [ "$_rc" -ne 0 ]; then
	bad "the base is the merge base, not the tip of the ref: $(tail -2 "$W/mb.out" | tr '\n' ' ')"
elif grep -q "no pair" "$W/mb.out"; then
	skip "the merge base is taken: not tried, no real branch has other keys at its tip than at the merge base here"
else
	ok "the base is the merge base, not the tip of the ref ($(cat "$W/mb.out"))"
fi

echo "coverage_rules_test: $PASS passed, $FAIL failed"
[ "$FAIL" -eq 0 ]
