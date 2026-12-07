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
#   (j) the result sample validates against schema/app-compat-result-1.schema.json, and both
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
trap 'rm -rf "$W"' EXIT INT TERM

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

# res APP IDENTITY OUTCOME [CONSOLE] [SCHEMA]: one result line
res() {
	printf '{"schema":"%s","schema_version":"1.0","schema_version_major":1,"schema_version_minor":0,"schema_version_patch":0,"app":"%s","identity":"%s","user":"u","outcome":"%s","exit":0,"signal":0,"seconds":1,"timeout_seconds":60,"signal_value":"","detail":"d-%s-%s","console":"%s"}\n' \
	    "${5:-app-compat-result/1}" "$1" "$2" "$3" "$1" "$2" "${4:-restored}"
}

# the cells that match the fixture matrix
good() {
	res xorg session works
	res xorg ungranted refused
	res xorg root works
	res vkinfo session works
	res vkinfo ungranted works
	res vkinfo root works
	res shot session works
	res shot ungranted refused
	res shot root works
	res seat session works
	res seat ungranted skipped
	res seat root works
}

run_sum() { # NAME INPUT [ARGS...]: output in $W/NAME.out, rc in $W/NAME.rc
	_n=$1
	_in=$2
	shift 2
	python3 -I "$SUMMARY" --matrix "$FIXMATRIX" "$@" "$_in" > "$W/$_n.out" 2> "$W/$_n.err"
	echo $? > "$W/$_n.rc"
}
rc_of() { cat "$W/$1.rc"; }

# (a) all expected
good > "$W/good.jsonl"
run_sum a "$W/good.jsonl"
expect_rc "a: all cells expected exits 0" "$(rc_of a)" 0
expect_in "a: last line is PASS" "$W/a.out" '^PASS$'
for app in xorg vkinfo shot seat; do
	expect_in "a: row for $app" "$W/a.out" "^$app "
done
if [ "$(wc -l < "$W/a.out")" -le 24 ]; then ok "a: the table fits one screen"; else bad "a: the table is longer than 24 lines"; fi

# (b) unexpected cells
unexpected() { # NAME APP IDENTITY OUTCOME KIND [CONSOLE]
	good | grep -v "\"app\":\"$2\",\"identity\":\"$3\"" > "$W/$1.jsonl"
	res "$2" "$3" "$4" "${6:-restored}" >> "$W/$1.jsonl"
	run_sum "$1" "$W/$1.jsonl"
	expect_rc "b: $1 exits 1" "$(rc_of "$1")" 1
	expect_in "b: $1 ends in FAIL" "$W/$1.out" '^FAIL$'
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

# (c) missing packages
good | grep -v '"app":"shot","identity":"session"' > "$W/c.jsonl"
res shot session missing >> "$W/c.jsonl"
run_sum c "$W/c.jsonl"
expect_rc "c: a missing package is incomplete, exit 3" "$(rc_of c)" 3
expect_in "c: ends in INCOMPLETE" "$W/c.out" '^INCOMPLETE$'
expect_in "c: the table marks the cell missing" "$W/c.out" 'missing'
cp "$W/c.jsonl" "$W/c2.jsonl"
res xorg ungranted works >> "$W/c2.jsonl"
grep -v '"app":"xorg","identity":"ungranted","user":"u","outcome":"refused"' "$W/c2.jsonl" > "$W/c3.jsonl"
run_sum c3 "$W/c3.jsonl"
expect_rc "c: missing and unexpected together exits 1" "$(rc_of c3)" 1

# (d) a matrix application with no result
good | grep -v '"app":"vkinfo"' > "$W/d.jsonl"
run_sum d "$W/d.jsonl"
expect_rc "d: an application with no result is incomplete, exit 3" "$(rc_of d)" 3
expect_in "d: the table says not-run" "$W/d.out" 'not-run'

# (e) n/a is skipped and expected
expect_in "e: the skipped n/a cell is expected" "$W/a.out" '^seat .*skipped'

# (f) refused input
bad_input() { # NAME PATTERN (the lines of the file come from stdin)
	cat > "$W/$1.jsonl"
	run_sum "$1" "$W/$1.jsonl"
	expect_rc "f: $1 exits 2" "$(rc_of "$1")" 2
	expect_in "f: $1 says why" "$W/$1.err" "$2"
}
printf 'not json at all\n' | bad_input f-json 'line 1'
res xorg session melted | bad_input f-outcome 'outcome'
res nosuchapp session works | bad_input f-app 'nosuchapp'
res xorg wizard works | bad_input f-identity 'identity'
{ res xorg session works; res xorg session works; } | bad_input f-dup 'duplicate'
res xorg session works restored wrong/1 | bad_input f-schema 'schema'
res xorg session works | sed 's/"user":"u",//' | bad_input f-field 'user'
res xorg session works | sed 's/"exit":0/"exit":"zero"/' | bad_input f-type 'exit'
res xorg session works restored | sed 's/"schema_version_major":1/"schema_version_major":2/' | bad_input f-major 'schema_version_major'
python3 -I "$SUMMARY" --matrix "$FIXMATRIX" "$W/nonexistent.jsonl" > "$W/f-nores.out" 2> "$W/f-nores.err"
expect_rc "f: a missing results file exits 2" $? 2
python3 -I "$SUMMARY" --matrix "$W/nonexistent.tsv" "$W/good.jsonl" > "$W/f-nomat.out" 2> "$W/f-nomat.err"
expect_rc "f: a missing matrix exits 2" $? 2

# (g) --json
run_sum g "$W/c3.jsonl" --json
expect_rc "g: --json keeps the exit status of the table (1)" "$(rc_of g)" 1
if python3 -I "$VALIDATE" "$REPO/schema/app-compat-summary-1.schema.json" "$W/g.out" > "$W/g.v" 2>&1; then
	ok "g: --json validates against app-compat-summary-1.schema.json"
else
	bad "g: --json does not validate: $(head -3 "$W/g.v" | tr '\n' ' ')"
fi
if python3 -I - "$W/g.out" <<'PYEOF'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["verdict"] == "fail", d["verdict"]
assert d["schema"] == "app-compat-summary/1"
assert (d["schema_version_major"], d["schema_version_minor"], d["schema_version_patch"]) == (1, 0, 0)
assert d["counts"]["unexpected"] == 1 and d["counts"]["missing"] == 1, d["counts"]
assert d["counts"]["expected"] == 10, d["counts"]
names = [r["app"] for r in d["rows"]]
assert names == ["xorg", "vkinfo", "shot", "seat"], names
assert len(d["unexpected"]) == 1 and d["unexpected"][0]["kind"] == "unexpected-success"
PYEOF
then ok "g: the JSON counts, rows and the unexpected list match the table"; else bad "g: the JSON contents are wrong"; fi

# (h) the matrix check
check_matrix() { # NAME PATTERN (the matrix comes from stdin)
	cat > "$W/$1.tsv"
	python3 -I "$SUMMARY" --check-matrix "$W/$1.tsv" > "$W/$1.out" 2> "$W/$1.err"
	expect_rc "h: $1 exits 2" $? 2
	expect_in "h: $1 says why" "$W/$1.err" "$2"
}
ROW="x${TAB}pkg${TAB}prog${TAB}vulkan${TAB}prog${TAB}exit${TAB}-${TAB}works${TAB}works${TAB}works${TAB}note"
printf '%s\n' "$ROW" > "$W/h-ok.tsv"
python3 -I "$SUMMARY" --check-matrix "$W/h-ok.tsv" > "$W/h-ok.out" 2>&1
expect_rc "h: a valid one-row matrix passes" $? 0
printf 'x\tpkg\tprog\n' | check_matrix h-fields 'line 1.*fields'
printf '%s\n' "$ROW" | sed 's/works\(.*\)works\(.*\)works/works\1sometimes\2works/' | check_matrix h-expected 'expected'
printf '%s\n' "$ROW" | sed 's/vulkan/telepathy/' | check_matrix h-exercise 'exercise'
printf '%s\n' "$ROW" | sed 's/exit/vibes/' | check_matrix h-kind 'signal'
{ printf '%s\n' "$ROW"; printf '%s\n' "$ROW"; } | check_matrix h-dup 'duplicate'
printf '%s\n' "$ROW" | sed "s/pkg${TAB}prog${TAB}vulkan/pkg${TAB}${TAB}vulkan/" | check_matrix h-empty 'empty'
printf '%s\n' "$ROW" | sed "s/pkg${TAB}prog${TAB}vulkan/pkg${TAB}prog${TAB}vulkan${TAB}extra/" | check_matrix h-extra 'fields'
printf '%s\n' "$ROW" | sed "s/^x${TAB}/bad name${TAB}/" | check_matrix h-name 'name'
printf '%s\n' "x${TAB}pkg${TAB}prog${TAB}vulkan${TAB}prog${TAB}frames${TAB}norm${TAB}works${TAB}works${TAB}works${TAB}n" | check_matrix h-frames 'frames'

# (i) the real matrix
python3 -I "$SUMMARY" --check-matrix "$KIT/matrix.tsv" > "$W/i.out" 2>&1
expect_rc "i: tests/app-compat/matrix.tsv passes the matrix check" $? 0
for app in xorg-nvidia sway-wayland kmscube modetest-list modetest-modeset glxinfo glxgears vkcube vkcube-display \
    vulkaninfo mpv-hwdec chromium-gpu firefox-gpu cuda-native grim-capture seatd-session vt-switch; do
	if grep -q "^$app$TAB" "$KIT/matrix.tsv"; then ok "i: the matrix has $app"; else bad "i: the matrix has no row $app"; fi
done
for ex in kms-modeset atomic-commit page-flip cursor gamma vulkan cuda video-decode screen-capture drm-master prime-export; do
	if awk -F "$TAB" -v ex="$ex" '!/^#/ && NF > 3 { n = split($4, a, ","); for (i = 1; i <= n; i++) if (a[i] == ex) f = 1 } END { exit f ? 0 : 1 }' "$KIT/matrix.tsv"; then
		ok "i: some row exercises $ex"
	else
		bad "i: no row exercises $ex"
	fi
done

# (j) schemas and samples
good > "$W/j.jsonl"
if python3 -I "$VALIDATE" "$REPO/schema/app-compat-result-1.schema.json" "$W/j.jsonl" > "$W/j.v" 2>&1; then
	ok "j: result lines validate against app-compat-result-1.schema.json"
else
	bad "j: result lines do not validate: $(head -3 "$W/j.v" | tr '\n' ' ')"
fi
res xorg session melted > "$W/j-bad.jsonl"
if python3 -I "$VALIDATE" "$REPO/schema/app-compat-result-1.schema.json" "$W/j-bad.jsonl" > "$W/j-bad.v" 2>&1; then
	bad "j: an unknown outcome validates"
else
	ok "j: an unknown outcome is refused by the result schema"
fi
for s in app-compat-result-1 app-compat-summary-1; do
	if python3 -I - "$REPO" "$s" <<'PYEOF'
import json, os, sys
repo, name = sys.argv[1:3]
rows = [r for r in json.load(open(os.path.join(repo, "schema/samples.json")))["samples"] if r["schema"] == "schema/%s.schema.json" % name]
assert len(rows) == 1, rows
assert os.path.isfile(os.path.join(repo, rows[0]["fixture"])), rows[0]
PYEOF
	then ok "j: $s is registered with an existing fixture"; else bad "j: $s is not registered in schema/samples.json"; fi
done

# (k) size cap
over=
for f in "$KIT"/* "$KIT"/steps/*; do
	[ -f "$f" ] || continue
	n=$(wc -l < "$f")
	[ "$n" -le "$LINE_CAP" ] || over="$over $f($n)"
done
if [ -z "$over" ]; then ok "k: every file of the kit is at most $LINE_CAP lines"; else bad "k: over $LINE_CAP lines:$over"; fi

PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'app-compat summary: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]
