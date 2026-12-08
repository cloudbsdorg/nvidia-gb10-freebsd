#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_summary_test.sh - tests/app-compat/summary.py, the reader of the application
# compatibility results (Track #2375): the JSONL lines of the runner and the matrix
# (tests/app-compat/matrix.tsv) become one table, and every cell says whether the result is
# the one the matrix expects.  No program is run and no module is needed.
#   (a) a run whose cells all match: PASS, exit 0, one row per application, the table fits one screen
#   (b) unexpected success (a refused cell that works), unexpected refusal (a cell that should
#       work and was refused), a crash and a hang in a refused cell, an error and a console that
#       was not restored: each is unexpected, exit 1, FAIL, and the line names the kind
#   (c) a missing package: INCOMPLETE, exit 3; with an unexpected cell as well: exit 1
#   (d) a matrix application with no result: not-run, INCOMPLETE, exit 3
#   (e) a cell the matrix says is n/a, skipped: expected
#   (f) refused input, exit 2, naming the line: not JSON, unknown outcome, unknown application,
#       unknown identity, a duplicate cell, a wrong schema name, a missing field, a wrong
#       type; a missing results file; a missing matrix
#   (g) --json parses, validates against schema/app-compat-summary-1.schema.json, and its
#       counts and verdict match the table
#   (h) the matrix check refuses: a row with the wrong number of fields, an unknown expected
#       word, an unknown exercise, an unknown signal kind, a duplicate name, an empty field
#   (i) the real matrix passes the check and covers the applications the work asks for
#   (j) the result sample validates against schema/app-compat-result-3.schema.json, and both
#       schemas are registered in schema/samples.json with a fixture that exists
#   (k) every file of the kit is at most 500 lines
# Run: sh tests/app_compat_summary_test.sh   (no root; scratch under TMPDIR or tmp/)

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
KIT=$REPO/tests/app-compat
SUMMARY=$KIT/summary.py
FIXMATRIX=$REPO/tests/fixtures/app-compat/matrix.tsv
VALIDATE=$REPO/tests/libnvrm/schema_validate.py
LINE_CAP=500
TAB=$(printf '\t')

base=${TMPDIR:-$REPO/tmp}
mkdir -p "$base" || exit 99
W=$(mktemp -d "$base/app-compat-summary.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT
trap 'exit 130' INT TERM

# The tally is a file: the helpers also run on the right side of a pipe, in a subshell, where a
# shell counter would be lost.
TALLY=$W/tally
: > "$TALLY"
ok() { echo ok >> "$TALLY"; printf 'ok   %s\n' "$1"; }
bad() { echo bad >> "$TALLY"; printf 'FAIL %s\n' "$1"; }
expect_rc() { if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi; }
expect_in() { # NAME FILE PATTERN
	if grep -Eq -e "$3" "$2"; then ok "$1"; else bad "$1 (no line matches: $3)"; fi
}

# cellkey APP IDENTITY: the text that names one cell in a result line (the one place that spells it)
cellkey() { printf '"app":"%s","identity":"%s"' "$1" "$2"; }

# res APP IDENTITY OUTCOME [CONSOLE] [SCHEMA]: one result line
res() {
	printf '{"schema":"%s","schema_version":"3.0","schema_version_major":3,"schema_version_minor":0,"schema_version_patch":0,%s,"user":"u","outcome":"%s","exit":0,"signal":0,"seconds":1,"timeout_seconds":60,"signal_value":"","detail":"d-%s-%s","console":"%s","driver_version":"580.119.02","driver_version_major":580,"driver_version_minor":119,"driver_version_patch":2,"driver_version_available":1,"driver_packages":"nvidia-driver-580.119.02","seat_policy":"absent","refused_by":"none","nvidia_drm_loaded":false}\n' \
	    "${5:-app-compat-result/3}" "$(cellkey "$1" "$2")" "$3" "$1" "$2" "${4:-restored}"
}

# the cells the fixture matrix expects, read from its own columns (n/a is skipped)
good() {
	awk -F "$TAB" '!/^#/ && NF >= 10 { print $1, "session", $8; print $1, "ungranted", $9; print $1, "root", $10 }' "$FIXMATRIX" |
	    while read -r _a _i _o; do
		[ "$_o" != "n/a" ] || _o=skipped
		res "$_a" "$_i" "$_o"
	    done
}
# drop APP IDENTITY: the lines of stdin without that cell
drop() { grep -v -F "$(cellkey "$1" "$2")"; }

run_sum() { # NAME INPUT [ARGS...]: output in $W/NAME.out, rc in $W/NAME.rc
	_n=$1
	_in=$2
	shift 2
	python3 -I "$SUMMARY" --matrix "$FIXMATRIX" "$@" "$_in" > "$W/$_n.out" 2> "$W/$_n.err"
	echo $? > "$W/$_n.rc"
}
rc_of() { cat "$W/$1.rc"; }

# expect_verdict NAME WORD: the last line of the output is WORD, and no other verdict word is a line of it
expect_verdict() {
	if [ "$(tail -n 1 "$W/$1.out")" = "$2" ] && [ "$(grep -c -x -e PASS -e FAIL -e INCOMPLETE "$W/$1.out")" -eq 1 ]; then
		ok "$1: the last line is $2, the only verdict"
	else
		bad "$1: the last line is not the only verdict $2: $(tail -n 1 "$W/$1.out")"
	fi
}

# (a) all expected
good > "$W/good.jsonl"
run_sum a "$W/good.jsonl"
expect_rc "a: all cells expected exits 0" "$(rc_of a)" 0
expect_verdict a PASS
for app in xorg vkinfo shot seat; do
	expect_in "a: row for $app" "$W/a.out" "^$app "
done
if [ "$(wc -l < "$W/a.out")" -le 24 ]; then ok "a: the table fits one screen"; else bad "a: the table is longer than 24 lines"; fi

# (b) unexpected cells
unexpected() { # NAME APP IDENTITY OUTCOME KIND [CONSOLE]
	good | drop "$2" "$3" > "$W/$1.jsonl"
	res "$2" "$3" "$4" "${6:-restored}" >> "$W/$1.jsonl"
	run_sum "$1" "$W/$1.jsonl"
	expect_rc "b: $1 exits 1" "$(rc_of "$1")" 1
	expect_verdict "$1" FAIL
	if [ "$(grep -c '^unexpected:' "$W/$1.out")" -eq 1 ]; then ok "b: $1 flags exactly one cell"; else bad "b: $1 does not flag exactly one cell"; fi
	expect_in "b: $1 lists the cell with its kind $5" "$W/$1.out" "^unexpected: $2 as $3: .*\\($5\\)"
}
unexpected b-success xorg ungranted works unexpected-success
unexpected b-refusal xorg session refused unexpected-refusal
unexpected b-crash shot ungranted crash crash
unexpected b-hang xorg ungranted hang hang
unexpected b-error vkinfo root error error
unexpected b-silent vkinfo session failed mismatch
unexpected b-nosignal vkinfo session nosignal mismatch
unexpected b-console xorg ungranted refused console-not-restored failed
unexpected b-console-works xorg session works console-not-restored failed

# (c) missing packages
good | drop shot session > "$W/c.jsonl"
res shot session missing >> "$W/c.jsonl"
run_sum c "$W/c.jsonl"
expect_rc "c: a missing package is incomplete, exit 3" "$(rc_of c)" 3
expect_verdict c INCOMPLETE
expect_in "c: the table marks the cell missing" "$W/c.out" '^shot .*missing --'
good | drop shot session | drop xorg ungranted > "$W/c3.jsonl"
res shot session missing >> "$W/c3.jsonl"
res xorg ungranted works >> "$W/c3.jsonl"
run_sum c3 "$W/c3.jsonl"
expect_rc "c: missing and unexpected together exits 1" "$(rc_of c3)" 1

# (d) a matrix application with no result
good | grep -v -F '"app":"vkinfo"' > "$W/d.jsonl"
run_sum d "$W/d.jsonl"
expect_rc "d: an application with no result is incomplete, exit 3" "$(rc_of d)" 3
expect_verdict d INCOMPLETE
expect_in "d: the table says not-run" "$W/d.out" '^vkinfo .*not-run --'

# (e) n/a is skipped and expected
expect_in "e: the skipped n/a cell is expected" "$W/a.out" '^seat .*skipped'

# (f) refused input
bad_input() { # NAME PATTERN (the lines of the file come from stdin)
	cat > "$W/in.jsonl"
	run_sum "$1" "$W/in.jsonl"
	expect_rc "f: $1 exits 2" "$(rc_of "$1")" 2
	expect_in "f: $1 says why" "$W/$1.err" "line [0-9]+: .*$2"
}
printf 'not json at all\n' | bad_input f-json 'not JSON'
res xorg session melted | bad_input f-outcome 'unknown outcome .melted'
res nosuchapp session works | bad_input f-app 'application .nosuchapp. is not in the matrix'
res xorg wizard works | bad_input f-identity 'unknown identity .wizard'
{ res xorg session works; res xorg session works; } | bad_input f-dup 'duplicate result'
res xorg session works restored wrong/1 | bad_input f-schema 'schema must be app-compat-result/3'
res xorg session works | sed 's/"user":"u",//' | bad_input f-field 'field user is missing'
res xorg session works | sed 's/"exit":0/"exit":"zero"/' | bad_input f-type 'field exit is missing or not an integer'
res xorg session works restored | sed 's/"schema_version_major":3/"schema_version_major":1/' | bad_input f-major 'schema_version_major must be 3'
res xorg session works | sed 's/"timeout_seconds":60/"timeout_seconds":0/' | bad_input f-range 'field timeout_seconds must be at least 1'
res xorg session works | sed 's/"seconds":1,/"seconds":-5,/' | bad_input f-negative 'field seconds must be at least 0'
res xorg session works | sed 's/"schema_version_major":3/"schema_version_major":true/' | bad_input f-bool 'schema_version_major must be 3'
res xorg session works | sed 's/"schema_version_minor":0/"schema_version_minor":"x"/' | bad_input f-minor 'schema_version_minor must be one of'
res xorg session works | sed 's/"refused_by":"none",//' | bad_input f-refby 'refused_by must be one of'
res xorg session works | res xorg session works | sed 's/"driver_version":"580.119.02",//' | bad_input f-nodrv 'field driver_version is missing'
res xorg session works | sed 's/"driver_version_major":580/"driver_version_major":-1/' | bad_input f-drvneg 'field driver_version_major must be at least 0'
res xorg session works | sed 's/"seat_policy":"absent"/"seat_policy":"maybe"/' | bad_input f-policy "unknown seat_policy .maybe"
res xorg session works | sed 's/"driver_version_available":1/"driver_version_available":2/' | bad_input f-avail 'driver_version_available must be 0 or 1'
res xorg session works | sed 's/"nvidia_drm_loaded":false/"nvidia_drm_loaded":"no"/' | bad_input f-drm 'field nvidia_drm_loaded is missing or not a boolean'
python3 -I "$SUMMARY" --matrix "$FIXMATRIX" "$W/nonexistent.jsonl" > "$W/f-nores.out" 2> "$W/f-nores.err"
expect_rc "f: a missing results file exits 2" $? 2
python3 -I "$SUMMARY" --matrix "$W/nonexistent.tsv" "$W/good.jsonl" > "$W/f-nomat.out" 2> "$W/f-nomat.err"
expect_rc "f: a missing matrix exits 2" $? 2

# --help and the usage line
python3 -I "$SUMMARY" --help > "$W/help.out" 2> "$W/help.err"
expect_rc "f: --help exits 0" $? 0
expect_in "f: --help prints the usage" "$W/help.out" '^usage: summary.py '
python3 -I "$SUMMARY" > "$W/usage.out" 2> "$W/usage.err"
expect_rc "f: no arguments exit 2" $? 2
expect_in "f: and print the usage line" "$W/usage.err" '^usage: summary.py '

# (g) --json
run_sum g "$W/c3.jsonl" --json
expect_rc "g: --json keeps the exit status of the table (1)" "$(rc_of g)" 1
if python3 -I "$VALIDATE" "$REPO/schema/app-compat-summary-1.schema.json" "$W/g.out" > "$W/g.v" 2>&1; then
	ok "g: --json validates against app-compat-summary-1.schema.json"
else
	bad "g: --json does not validate: $(head -3 "$W/g.v" | tr '\n' ' ')"
fi
run_sum g2 "$W/d.jsonl" --json
if python3 -I "$VALIDATE" "$REPO/schema/app-compat-summary-1.schema.json" "$W/g2.out" > "$W/g2.v" 2>&1; then
	ok "g: --json with not-run cells validates against the schema"
else
	bad "g: --json with not-run cells does not validate: $(head -3 "$W/g2.v" | tr '\n' ' ')"
fi
if python3 -I - "$W/g.out" <<'PYEOF'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["verdict"] == "fail", d["verdict"]
assert d["schema"] == "app-compat-summary/1"
assert (d["schema_version_major"], d["schema_version_minor"], d["schema_version_patch"]) == (1, 0, 0)
assert d["counts"]["unexpected"] == 1 and d["counts"]["missing"] == 1, d["counts"]
assert d["counts"]["expected"] == 9 and d["counts"]["skipped"] == 1, d["counts"]
names = [r["app"] for r in d["rows"]]
assert names == ["xorg", "vkinfo", "shot", "seat"], names
assert len(d["unexpected"]) == 1 and d["unexpected"][0]["kind"] == "unexpected-success"
PYEOF
then ok "g: the JSON counts, rows and the unexpected list match the table"; else bad "g: the JSON contents are wrong"; fi

# (h) the matrix check
check_matrix() { # NAME PATTERN (the matrix comes from stdin)
	cat > "$W/in.tsv"
	python3 -I "$SUMMARY" --check-matrix "$W/in.tsv" > "$W/$1.out" 2> "$W/$1.err"
	expect_rc "h: $1 exits 2" $? 2
	expect_in "h: $1 says why" "$W/$1.err" "line [0-9]+: .*$2"
}
ROW="x${TAB}pkg${TAB}prog${TAB}vulkan${TAB}prog${TAB}exit${TAB}-${TAB}works${TAB}works${TAB}works${TAB}driver${TAB}note"
printf '%s\n' "$ROW" > "$W/ok.tsv"
python3 -I "$SUMMARY" --check-matrix "$W/ok.tsv" > "$W/h-ok.out" 2>&1
expect_rc "h: a valid one-row matrix passes" $? 0
printf 'x\tpkg\tprog\n' | check_matrix h-fields '12 tab separated fields are needed; this line has 3'
printf '%s\n' "$ROW" | sed 's/works\(.*\)works\(.*\)works/works\1sometimes\2works/' | check_matrix h-expected 'expected word .sometimes. for ungranted'
printf '%s\n' "$ROW" | sed 's/vulkan/telepathy/' | check_matrix h-exercise 'unknown exercise .telepathy'
printf '%s\n' "$ROW" | sed 's/exit/vibes/' | check_matrix h-kind 'unknown signal kind .vibes'
{ printf '%s\n' "$ROW"; printf '%s\n' "$ROW"; } | check_matrix h-dup 'duplicate name .x'
printf '%s\n' "$ROW" | sed 's/vulkan/vulkan,vulkan/' | check_matrix h-dupex "duplicate exercise .vulkan"
printf '%s\n' "$ROW" | sed "s/pkg${TAB}prog${TAB}vulkan/pkg${TAB}${TAB}vulkan/" | check_matrix h-empty 'an empty field'
printf '%s\n' "$ROW" | sed "s/pkg${TAB}prog${TAB}vulkan/pkg${TAB}prog${TAB}vulkan${TAB}extra/" | check_matrix h-extra '12 tab separated fields are needed; this line has 13'
printf '%s\n' "$ROW" | sed "s/^x${TAB}/bad name${TAB}/" | check_matrix h-name 'the name .bad name. must be'
printf '%s\n' "$ROW" | sed "s/${TAB}driver${TAB}note/${TAB}maybe${TAB}note/" | check_matrix h-refusal "the refusal must be 'driver' or 'host:REGEX'"
printf '%s\n' "$ROW" | sed "s/${TAB}driver${TAB}note/${TAB}host:Only console users${TAB}note/" | check_matrix h-unanchored 'anchored regular expression'
printf '%s\n' "$ROW" | sed "s/${TAB}driver${TAB}note/${TAB}host:^(unclosed${TAB}note/" | check_matrix h-badre 'not a regular expression'
printf '%s\n' "$ROW" | sed "s/${TAB}driver${TAB}note/${TAB}host:^Only console users${TAB}note/" > "$W/okhost.tsv"
python3 -I "$SUMMARY" --check-matrix "$W/okhost.tsv" > "$W/h-okhost.out" 2>&1
expect_rc "h: a row with an anchored host rule is sound" $? 0
printf '%s\n' "x${TAB}pkg${TAB}prog${TAB}vulkan${TAB}prog${TAB}frames${TAB}norm${TAB}works${TAB}works${TAB}works${TAB}driver${TAB}n" | check_matrix h-frames 'frames signal needs REGEX:MINIMUM'

# (i) the real matrix
python3 -I "$SUMMARY" --check-matrix "$KIT/matrix.tsv" > "$W/i.out" 2>&1
expect_rc "i: tests/app-compat/matrix.tsv passes the matrix check" $? 0
for app in xorg-nvidia sway-wayland vt-return; do
	if grep -q "^$app$TAB" "$KIT/matrix.tsv"; then ok "i: the matrix has $app"; else bad "i: the matrix has no row $app"; fi
done
for ex in kms-modeset atomic-commit cursor drm-master seat-session screen-capture; do
	if awk -F "$TAB" -v ex="$ex" '!/^#/ && NF > 3 { n = split($4, a, ","); for (i = 1; i <= n; i++) if (a[i] == ex) f = 1 } END { exit f ? 0 : 1 }' "$KIT/matrix.tsv"; then
		ok "i: some row exercises $ex"
	else
		bad "i: no row exercises $ex"
	fi
done

# (j) schemas and samples
good > "$W/j.jsonl"
if python3 -I "$VALIDATE" "$REPO/schema/app-compat-result-3.schema.json" "$W/j.jsonl" > "$W/j.v" 2>&1; then
	ok "j: result lines validate against app-compat-result-3.schema.json"
else
	bad "j: result lines do not validate: $(head -3 "$W/j.v" | tr '\n' ' ')"
fi
res xorg session melted > "$W/j-bad.jsonl"
if python3 -I "$VALIDATE" "$REPO/schema/app-compat-result-3.schema.json" "$W/j-bad.jsonl" > "$W/j-bad.v" 2>&1; then
	bad "j: an unknown outcome validates"
else
	ok "j: an unknown outcome is refused by the result schema"
fi
for s in app-compat-result-3 app-compat-summary-1; do
	if python3 -I - "$REPO" "$s" <<'PYEOF'
import json, os, sys
repo, name = sys.argv[1:3]
rows = [r for r in json.load(open(os.path.join(repo, "schema/samples.json")))["samples"] if r["schema"] == "schema/%s.schema.json" % name]
assert len(rows) == 1, rows
assert os.path.isfile(os.path.join(repo, rows[0]["fixture"])), rows[0]
PYEOF
	then ok "j: $s is registered with an existing fixture"; else bad "j: $s is not registered in schema/samples.json"; fi
done

# the vocabulary of the schemas is the vocabulary of summary.py
if python3 -I - "$SUMMARY" "$REPO" <<'PYEOF'
import importlib.util, json, os, sys
spec = importlib.util.spec_from_file_location("summary", sys.argv[1])
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)
res = json.load(open(os.path.join(sys.argv[2], "schema/app-compat-result-3.schema.json")))["properties"]
summ = json.load(open(os.path.join(sys.argv[2], "schema/app-compat-summary-1.schema.json")))
cell = summ["$defs"]["cell"]["properties"]
unexp = summ["properties"]["unexpected"]["items"]["properties"]
assert tuple(res["outcome"]["enum"]) == m.OUTCOMES
assert tuple(res["identity"]["enum"]) == m.IDENTITIES
assert tuple(res["console"]["enum"]) == m.CONSOLE_STATES
assert tuple(res["seat_policy"]["enum"]) == m.SEAT_POLICIES
assert tuple(res["driver_version_available"]["enum"]) == m.AVAILABLE_VALUES
assert tuple(cell["console"]["enum"]) == m.CONSOLE_STATES
assert tuple(cell["state"]["enum"]) == m.STATES
assert tuple(cell["expected"]["enum"]) == m.EXPECTED_WORDS
assert tuple(unexp["expected"]["enum"]) == m.EXPECTED_WORDS
assert tuple(unexp["kind"]["enum"]) == m.KINDS
assert tuple(unexp["identity"]["enum"]) == m.IDENTITIES
assert tuple(summ["properties"]["counts"]["required"]) == m.STATES
assert tuple(summ["properties"]["verdict"]["enum"]) == (m.VERDICT_PASS, m.VERDICT_FAIL, m.VERDICT_INCOMPLETE)
assert res["schema"]["const"] == m.RESULT_SCHEMA and summ["properties"]["schema"]["const"] == m.SUMMARY_SCHEMA
assert (res["schema_version"]["const"], res["schema_version_major"]["const"], res["schema_version_minor"]["const"],
        res["schema_version_patch"]["const"]) == (m.RESULT_SCHEMA_VERSION, m.RESULT_SCHEMA_MAJOR, m.RESULT_SCHEMA_MINOR, m.SCHEMA_PATCH)
sp = summ["properties"]
assert (sp["schema_version"]["const"], sp["schema_version_major"]["const"], sp["schema_version_minor"]["const"],
        sp["schema_version_patch"]["const"]) == (m.SCHEMA_VERSION, m.SCHEMA_MAJOR, m.SCHEMA_MINOR, m.SCHEMA_PATCH)
PYEOF
then ok "j: the enums and versions of both schemas are the vocabulary of summary.py"; else bad "j: a schema and summary.py disagree on the vocabulary"; fi

# (k) size cap
over=
for f in "$KIT"/* "$KIT"/steps/* "$KIT"/lib/* "$KIT"/drivers/* "$REPO"/tests/app_compat_*_test.sh "$REPO"/tests/lib/app_compat_*.sh; do
	[ -f "$f" ] || continue
	n=$(wc -l < "$f")
	[ "$n" -le "$LINE_CAP" ] || over="$over $f($n)"
done
if [ -z "$over" ]; then ok "k: every file of the kit is at most $LINE_CAP lines"; else bad "k: over $LINE_CAP lines:$over"; fi

PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'app-compat summary: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]
