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

fresh
if check; then ok "the checker passes on the copy of the tree"; else bad "the checker fails on the copy: $(tail -1 "$work/out")"; fi

fresh
sed '$d' "$runs/$run.log" >"$work/log" && cp "$work/log" "$runs/$run.log"
if check; then bad "a log without its last line is accepted"; else ok "a log without its last line is refused"; fi

fresh
sed '$s/of [0-9]*/of 1/' "$runs/$run.log" >"$work/log" && cp "$work/log" "$runs/$run.log"
if check; then bad "a log that counts another number of rows is accepted"; else ok "a log that counts another number of rows is refused"; fi

fresh
sed '1s/ for .*/ for no_such-0001/' "$runs/$run.log" >"$work/log" && cp "$work/log" "$runs/$run.log"
if check; then bad "a log that runs a row the table does not have is accepted"; else ok "a log that runs a row the table does not have is refused"; fi

fresh
sed '1s/^running [^ ]* /running device_other /' "$runs/$run.log" >"$work/log" && cp "$work/log" "$runs/$run.log"
if check; then bad "a log that runs another program than the table names is accepted"; else ok "a log that runs another program than the table names is refused"; fi

fresh
rm "$runs/$run.log"
if check; then bad "a run without its log is accepted"; else ok "a run without its log is refused"; fi

# the two numbers: passes reported by an old run, and passes proven by a run of committed code, printed apart
fresh
check
if grep -q 'reported by an old run: [0-9]* rows; proven by a run of committed code: [0-9]* rows' "$work/out"; then
	ok "the checker prints the passes reported by an old run and those proven by a run of committed code, apart"
else
	bad "the checker does not print the two numbers apart: $(head -1 "$work/out")"
fi
# a run marked reported has a sentence that says so: unmarking the run makes the evidence of its rows wrong
fresh
sed 's/\treported$//' "$runs/runs.tsv" >"$work/runs.tsv" && cp "$work/runs.tsv" "$runs/runs.tsv"
if check; then bad "a run that is not marked reported is accepted with evidence that says it was reported"; else ok "evidence that says a run was reported is refused when the run is not marked reported"; fi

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
if check; then bad "a pass for a row the inventory marks missing is accepted"; else ok "a pass for a row the inventory marks missing is refused"; fi

# an output of the table that the log never ran (device_math sign, the only line of its output)
fresh
grep -v ' for ptx-0032$' "$runs/$run.log" >"$work/log" && cp "$work/log" "$runs/$run.log"
if check; then bad "an output of the table that the log never ran is accepted"; else ok "an output of the table that the log never ran is refused"; fi

# the header lists a row that carries the evidence of a run as unproven
fresh
python3 - "$work/t/docs/coverage/native-cuda.jsonl" "$runs/$run.tsv" <<'EOF'
import json, sys
path, table = sys.argv[1:3]
row_id = open(table).readline().split("\t")[0]
rows = [json.loads(line) for line in open(path)]
rows[0]["device_unproven_rows"].append(row_id)
open(path, "w").write("".join(json.dumps(row) + "\n" for row in rows))
EOF
if check; then bad "a header that lists a proven row as unproven is accepted"; else ok "a header that lists a proven row as unproven is refused"; fi

# an exclusion cannot hide a result that is not a pass
fresh
sed 's/^ptx-0032\tpass\t/ptx-0032\tfail\t/' "$runs/$run.tsv" >"$work/tsv" && cp "$work/tsv" "$runs/$run.tsv"
printf 'ptx-0032\tno reason\n' >>"$runs/$run.excluded"
if check; then bad "an exclusion over a failed result is accepted"; else ok "an exclusion over a failed result is refused"; fi

# the header leaves out a covered-untested row that no run proves
fresh
python3 - "$work/t/docs/coverage/native-cuda.jsonl" <<'EOF'
import json, sys
path = sys.argv[1]
rows = [json.loads(line) for line in open(path)]
rows[0]["device_unproven_rows"].remove("runtime_api-0043")
open(path, "w").write("".join(json.dumps(row) + "\n" for row in rows))
EOF
if check; then bad "a header that leaves out an unproven row is accepted"; else ok "a header that leaves out an unproven row is refused"; fi

# runs.tsv out of the order of the runs
fresh
printf '%s\n' "20261201-old	2026-12-01	GB10	nvidia-native-tools-test-20261201-1	0000000000000000000000000000000000000000" >>"$runs/runs.tsv"
cp "$runs/$run.tsv" "$runs/20261201-old.tsv"
cp "$runs/$run.log" "$runs/20261201-old.log"
if check; then bad "a run listed after a later one is accepted"; else ok "a run listed after a later one is refused"; fi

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
if sh "$here/build_guard_test.sh" >"$work/build-guard.out" 2>&1; then
	ok "the build of the device programs is refused on a tree with an uncommitted or untracked source, and records the commit and the hashes (build_guard_test.sh)"
else
	bad "build_guard_test.sh failed: $(grep -m1 FAIL "$work/build-guard.out")"
fi

# the verdict of trap_reference.cu, the program that is to settle the error code of trap and brkpt under NVIDIA's CUDA
if cc -std=gnu11 -Wall -Wextra -Werror -I"$here/device" "$here/device/trap_reference_test.c" -o "$work/trap_reference_test" 2>"$work/trap-reference.log" &&
    "$work/trap_reference_test" >"$work/trap-reference.out" 2>&1; then
	ok "trap_reference.cu judges a refused launch, a control that completes and a trap that fires as it should (device/trap_reference_test.c)"
else
	bad "device/trap_reference_test.c: $(grep -m1 'FAIL\|error' "$work/trap-reference.out" "$work/trap-reference.log")"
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
