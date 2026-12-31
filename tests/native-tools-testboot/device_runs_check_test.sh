#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# device_runs_check_test.sh - device/coverage_test.py refuses the evidence of a
# run that its recorded table and log do not back.  The tree is copied to a
# scratch directory (the checker reads the tree it sits in), the checker passes
# on the copy, and each mutation of the copy must make it fail:
#   - the log lacks its last line, or ends with another count of rows;
#   - the log runs a row the table does not have, or with another program;
#   - the table names a row with a pass that the inventory marks missing;
#   - the run has no log.
# usage: sh device_runs_check_test.sh   (TMPDIR names a scratch directory)
# Exit 0: every check held; 1: one failed; 2: cannot run.
set -u

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
repo=$(CDPATH= cd -- "$here/../.." && pwd -P)
: "${TMPDIR:?set TMPDIR to the scratch directory}"
work=$(mktemp -d "$TMPDIR/device-runs-check.XXXXXXXX") || exit 2
trap 'rm -rf "$work"' EXIT
trap 'exit 130' INT TERM HUP
passed=0
failed=0
ok() { passed=$((passed + 1)); printf 'ok   %s\n' "$1"; }
bad() { failed=$((failed + 1)); printf 'FAIL %s\n' "$1"; }

# fresh copy of the pieces the checker reads
fresh() {
	rm -rf "$work/t"
	mkdir -p "$work/t/docs/coverage" "$work/t/tests"
	cp "$repo/docs/coverage/native-cuda.jsonl" "$work/t/docs/coverage/"
	cp -R "$repo/tests/native-tools-testboot" "$work/t/tests/"
	runs=$work/t/tests/native-tools-testboot/device/runs
	run=$(sed -n 1p "$runs/runs.tsv" | cut -f1)
}
check() { python3 "$work/t/tests/native-tools-testboot/device/coverage_test.py" >"$work/out" 2>&1; }

# refuses PATTERN WHAT: the checker must refuse the copy, and for the reason PATTERN names: a control that is refused for another reason
# than the one in its name proves nothing about it
refuses() {
	if check; then
		bad "$2: accepted"
	elif grep -q -- "$1" "$work/out"; then
		ok "$2"
	else
		bad "$2: refused for another reason: $(tail -1 "$work/out" | cut -c1-140)"
	fi
}

fresh
if check; then ok "the checker passes on the copy of the tree"; else bad "the checker fails on the copy: $(tail -1 "$work/out")"; fi

fresh
sed '$d' "$runs/$run.log" >"$work/log" && cp "$work/log" "$runs/$run.log"
refuses 'the log does not end with' "a log without its last line is refused"

fresh
sed '$s/of [0-9]*/of 1/' "$runs/$run.log" >"$work/log" && cp "$work/log" "$runs/$run.log"
refuses 'the log does not end with' "a log that counts another number of rows is refused"

fresh
sed '1s/ for .*/ for no_such-0001/' "$runs/$run.log" >"$work/log" && cp "$work/log" "$runs/$run.log"
refuses 'the table says None' "a log that runs a row the table does not have is refused"

# a row that the run skipped (its program ended with 77) is a row the log ran: the log check does not refuse the table for it
fresh
awk -F'\t' 'BEGIN { OFS = FS } NR == 1 { $2 = "skipped" } { print }' "$runs/$run.tsv" >"$work/tsv" && cp "$work/tsv" "$runs/$run.tsv"
check
if grep -q 'the log runs' "$work/out"; then
	bad "a skipped row is refused by the log check: $(grep -m1 'the log runs' "$work/out" | cut -c1-140)"
else
	ok "a row the run skipped is a row the log ran: the log check does not refuse it"
fi

fresh
sed '1s/^running [^ ]* /running device_other /' "$runs/$run.log" >"$work/log" && cp "$work/log" "$runs/$run.log"
refuses 'the log runs device_other' "a log that runs another program than the table names is refused"

fresh
rm "$runs/$run.log"
refuses 'a run without its log' "a run without its log is refused"

# the counts of the states are one line, and the README holds the same line
fresh
check
if grep -q '^Rows that a run names, by state: proven by a run of committed code [0-9]*; reported by an old run [0-9]*;' "$work/out"; then
	ok "the checker prints the counts of the states apart: proven, reported, never built, and the rest"
else
	bad "the checker does not print the counts of the states apart: $(head -1 "$work/out")"
fi
fresh
cp "$repo/README.md" "$work/t/README.md"
if check; then ok "the checker passes with the README of the tree"; else bad "the checker fails with the README of the tree: $(tail -1 "$work/out" | cut -c1-140)"; fi
sed 's/reported by an old run [0-9]*;/reported by an old run 1;/' "$work/t/README.md" > "$work/readme" && cp "$work/readme" "$work/t/README.md"
refuses 'README.md does not hold the counts' "a README with another number than the checker's is refused"
# a run marked reported has a sentence that says so: unmarking the run makes the evidence of its rows wrong
fresh
sed 's/\treported$//' "$runs/runs.tsv" >"$work/runs.tsv" && cp "$work/runs.tsv" "$runs/runs.tsv"
# the outputs of the run are kept (a run that is not reported has them), so that the evidence is the only thing that is wrong
mkdir -p "$runs/$run"
cut -f3 "$runs/$run.tsv" | sort -u | while read -r output; do printf 'it ran\nexit 0\n' > "$runs/$run/$output"; done
refuses 'expected device evidence' "evidence that says a run was reported is refused when the run is not marked reported"

# a pass for a row the inventory marks missing
fresh
python3 - "$work/t/docs/coverage/native-cuda.jsonl" "$runs/$run.tsv" <<'EOF'
import json, sys
path, table = sys.argv[1:3]
row_id = "ptx-0032"  # a row of the table that carries the evidence of the run (the first row of the table is not one of them any more)
rows = [json.loads(line) for line in open(path)]
for row in rows:
    if row.get("id") == row_id:
        row["status"] = "missing"
open(path, "w").write("".join(json.dumps(row) + "\n" for row in rows))
EOF
refuses 'marks missing' "a pass for a row the inventory marks missing is refused"

# an output of the table that the log never ran (device_math sign, the only line of its output)
fresh
grep -v ' for ptx-0032$' "$runs/$run.log" >"$work/log" && cp "$work/log" "$runs/$run.log"
refuses 'log never ran' "an output of the table that the log never ran is refused"

# the header lists a row that is covered-tested (the rows a run proves are covered in proof_agreement_test.py)
fresh
python3 - "$work/t/docs/coverage/native-cuda.jsonl" "$runs/$run.tsv" <<'EOF'
import json, sys
path, table = sys.argv[1:3]
row_id = open(table).readline().split("\t")[0]
rows = [json.loads(line) for line in open(path)]
rows[0]["device_unproven_rows"].append(row_id)
open(path, "w").write("".join(json.dumps(row) + "\n" for row in rows))
EOF
refuses 'listed in device_unproven_rows' "a header that lists a row that is not covered-untested is refused"

# an exclusion cannot hide a result that is not a pass
fresh
sed 's/^ptx-0032\tpass\t/ptx-0032\tfail\t/' "$runs/$run.tsv" >"$work/tsv" && cp "$work/tsv" "$runs/$run.tsv"
printf 'ptx-0032\tno reason\n' >>"$runs/$run.excluded"
refuses 'excluded, and the table says' "an exclusion over a failed result is refused"

# the header leaves out a covered-untested row that no run proves
fresh
python3 - "$work/t/docs/coverage/native-cuda.jsonl" <<'EOF'
import json, sys
path = sys.argv[1]
rows = [json.loads(line) for line in open(path)]
rows[0]["device_unproven_rows"].remove("runtime_api-0043")
open(path, "w").write("".join(json.dumps(row) + "\n" for row in rows))
EOF
refuses 'device_unproven_rows lacks' "a header that leaves out an unproven row is refused"

# runs.tsv out of the order of the runs
fresh
printf '%s\n' "20261201-old	2026-12-01	GB10	nvidia-native-tools-test-20261201-1	0000000000000000000000000000000000000000" >>"$runs/runs.tsv"
cp "$runs/$run.tsv" "$runs/20261201-old.tsv"
cp "$runs/$run.log" "$runs/20261201-old.log"
refuses 'comes after' "a run listed after a later one is refused"

# the pending text of an old evidence goes whatever its place
fresh
cd "$work/t/tests/native-tools-testboot/device" || exit 2
if python3 - <<'EOF'
import device_runs
sentence = "GB10 test boot (2026-12-22, BE b, kit commit 12345678), kit row device-cuda-rows: p passed (p.out)."
assert device_runs.host_part(sentence + " Pending GB206 run.") == ""
assert device_runs.host_part("Pending GB206 run.") == ""
assert device_runs.host_part("The checks that are pending stay a word.") == "The checks that are pending stay a word."
EOF
then ok "the pending text is removed after a sentence and at the start, and a word of host text stays"; else bad "the pending text is not removed as expected"; fi
cd "$here" || exit 2

# record_run.py promotes a row only on a run whose kit commit contains the last change of the code the row names
if python3 "$here/device/record_run_test.py" >"$work/record-run.out" 2>&1; then
	ok "record_run.py promotes only on a run that contains the change of the code of the row (device/record_run_test.py)"
else
	bad "device/record_run_test.py failed: $(grep FAIL "$work/record-run.out" | head -1)"
fi

# the guard of the build: a run on a card is recorded only for programs built from committed code, with their commit and hashes
sh "$here/build_guard_test.sh" >"$work/build-guard.out" 2>&1
case $? in
0) ok "the build of the device programs is refused on a tree with an uncommitted or untracked source, and records the commit and the hashes (build_guard_test.sh)" ;;
3) printf 'skip %s\n' "build_guard_test.sh: NVPTX_PINNED is not set, so its compiler cases were not run" ;;
*) bad "build_guard_test.sh failed: $(grep -m1 FAIL "$work/build-guard.out")" ;;
esac
# the card programs of the compiler alone (the older card run of the compiler, not the gate of a card): a named skip without openmesa's tests
sh "$here/compiler_record_test.sh" "$work" >"$work/compiler-record.out" 2>&1
case $? in
0) ok "the card programs of the compiler leave a directory that landctl card-run record accepts, and four broken ones that it refuses (compiler_record_test.sh)" ;;
3) printf 'skip %s\n' "compiler_record_test.sh: it needs CARD_DIR (tests/card of openmesa), NVPTX_COMPILE, LANDCTL (the kit of cloudbsdorg/openmesa) and a runner built from openmesa's tests; the compiler's own card run, not the gate of the RTX 3060" ;;
*) bad "compiler_record_test.sh failed: $(grep -m1 'FAIL' "$work/compiler-record.out")" ;;
esac
# the kit asks the compiler binary what it is (nvptx-compile --version): the pin, no changes, git (NVPTX_PINNED, NVPTX_MODIFIED, NVPTX_ARCHIVE, NVPTX_OLD)
sh "$here/compiler_version_test.sh" >"$work/compiler-version.out" 2>&1
case $? in
0) ok "the compiler is accepted only when the binary itself says it is the pinned commit, built from git with no changes (compiler_version_test.sh)" ;;
3) printf 'skip %s\n' "compiler_version_test.sh: a compiler binary was not given (NVPTX_PINNED, NVPTX_MODIFIED, NVPTX_ARCHIVE, NVPTX_OLD), so its cases were not run" ;;
*) bad "compiler_version_test.sh failed: $(grep -m1 FAIL "$work/compiler-version.out")" ;;
esac

# one decision, four readers: record_run.py, the header check, the README and the report agree on the state of each row
if python3 "$here/device/proof_agreement_test.py" > "$work/proof-agreement.out" 2>&1; then
	ok "the promotion, the header check, the counts of the README and the report read one state of each row (device/proof_agreement_test.py)"
else
	bad "device/proof_agreement_test.py failed: $(grep -m1 'FAIL' "$work/proof-agreement.out")"
fi

# the verdict of trap_reference.cu, the program that is to settle the error code of trap and brkpt under NVIDIA's CUDA
if cc -std=gnu11 -Wall -Wextra -Werror -I"$here/device" "$here/device/trap_reference_test.c" -o "$work/trap_reference_test" 2>"$work/trap-reference.log" &&
    "$work/trap_reference_test" >"$work/trap-reference.out" 2>&1; then
	ok "trap_reference.cu judges a refused launch, a control that completes and a trap that fires as it should (device/trap_reference_test.c)"
else
	bad "device/trap_reference_test.c: $(grep -m1 'FAIL\|error' "$work/trap-reference.out" "$work/trap-reference.log")"
fi

# failures: a failed row takes back the pass of an older run on the same card, another card's failure takes nothing back, and a run that
# ended early is read whole (device/record_run_failures_test.py)
if python3 "$here/device/record_run_failures_test.py" > "$work/record-run-failures.out" 2>&1; then
	ok "record_run.py records failures and an early end, and a failure takes back the pass of the same card only (device/record_run_failures_test.py)"
else
	bad "device/record_run_failures_test.py failed: $(grep -m1 'FAIL' "$work/record-run-failures.out")"
fi

# a run is recorded whole, with one record for each row and every output kept; a run whose outputs are not kept is refused (device/add_run.py)
if python3 "$here/device/add_run_test.py" > "$work/add-run.out" 2>&1; then
	ok "add_run.py adds a run with a record for each row and its outputs kept, and a run without its outputs is refused (device/add_run_test.py)"
else
	bad "device/add_run_test.py failed: $(grep -m1 'FAIL\|Error' "$work/add-run.out")"
fi

# the failure paths of the coherence exercises: one check of this suite; every sanitizer unavailable is a skip, not a pass
sh "$here/coherence_fault_test.sh" >"$work/coherence-fault.out" 2>&1
case $? in
0) ok "the failure paths of the coherence exercises hold nothing and leave no thread (coherence_fault_test.sh)" ;;
3) printf 'skip %s\n' "coherence_fault_test.sh: a sanitizer is not available here, so its checks were not run (see the output of the script)" ;;
*) bad "coherence_fault_test.sh failed: $(grep -m1 FAIL "$work/coherence-fault.out")" ;;
esac

# the words the scalar exercises compare: a kernel that writes its outputs and leaves the spare arrays alone passes, one that damages a word fails
if cc -std=gnu11 -Wall -Wextra -Werror -isystem "$repo/lib/cuda-native/sdk/include" -I"$here/device" "$here/device/scalar_words_test.c" \
    "$here/device/coherence_stand_in.c" -pthread -o "$work/scalar_words_test" 2> "$work/scalar-words.log" &&
    "$work/scalar_words_test" > "$work/scalar-words.out" 2>&1; then
	ok "the scalar exercises expect the spare arrays as uploaded, and a damaged word is seen (device/scalar_words_test.c)"
else
	bad "device/scalar_words_test.c: $(grep -m1 'FAIL\|error' "$work/scalar-words.out" "$work/scalar-words.log")"
fi

# the target of the PTX of the device programs: a card gets the highest target the compiler knows that it can run, and no program has a fixed one
sh "$here/device_target_test.sh" > "$work/device-target.out" 2>&1
case $? in
0) ok "the device programs build for the target of the card, and the compiler judges every exercise for every capability of the chip tables (device_target_test.sh)" ;;
3) printf 'skip %s\n' "$(grep -m1 '^skip' "$work/device-target.out" | sed 's/^skip //')" ;;
*) bad "device_target_test.sh: $(grep -m1 'FAIL' "$work/device-target.out")" ;;
esac

echo "device_runs_check_test: $passed passed, $failed failed"
[ "$failed" -eq 0 ]
