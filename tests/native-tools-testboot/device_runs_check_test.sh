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
	# a row that carries the evidence of the run (not excluded), and one of them whose output no other row has
	# and that the log names: the checks below break these
	rows=$(python3 - "$runs/$run.tsv" "$runs/$run.excluded" "$runs/$run.log" <<'EOF'
import os, re, sys
table, excluded, log = sys.argv[1:4]
skip = {line.split("\t")[0] for line in open(excluded)} if os.path.exists(excluded) else set()
rows = [line.rstrip("\n").split("\t") for line in open(table)]
rows = [r for r in rows if r[0] not in skip and r[1] == "pass"]
logged = {m.group(2) for m in (re.match(r"^running (\S+) for (\S+)$", l) for l in open(log)) if m}
count = {}
for row_id, _result, out in rows:
    count[out] = count.get(out, 0) + 1
unique = next(r[0] for r in rows if count[r[2]] == 1 and r[0] in logged)
print(rows[0][0], unique)
EOF
)
	first_row=${rows% *}
	unique_row=${rows#* }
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

# a pass for a row the inventory marks missing
fresh
python3 - "$work/t/docs/coverage/native-cuda.jsonl" "$first_row" <<'EOF'
import json, sys
path, row_id = sys.argv[1:3]
rows = [json.loads(line) for line in open(path)]
for row in rows:
    if row.get("id") == row_id:
        row["status"] = "missing"
open(path, "w").write("".join(json.dumps(row) + "\n" for row in rows))
EOF
if check; then bad "a pass for a row the inventory marks missing is accepted"; else ok "a pass for a row the inventory marks missing is refused"; fi

# an output of the table that the log never ran (the only line of its program)
fresh
grep -v " for $unique_row\$" "$runs/$run.log" >"$work/log" && cp "$work/log" "$runs/$run.log"
if check; then bad "an output of the table that the log never ran is accepted"; else ok "an output of the table that the log never ran is refused"; fi

# the header lists a row that carries the evidence of a run as unproven
fresh
python3 - "$work/t/docs/coverage/native-cuda.jsonl" "$first_row" <<'EOF'
import json, sys
path, row_id = sys.argv[1:3]
rows = [json.loads(line) for line in open(path)]
rows[0]["device_unproven_rows"].append(row_id)
open(path, "w").write("".join(json.dumps(row) + "\n" for row in rows))
EOF
if check; then bad "a header that lists a proven row as unproven is accepted"; else ok "a header that lists a proven row as unproven is refused"; fi

# an exclusion cannot hide a result that is not a pass
fresh
sed 's/^ptx-0137\tpass\t/ptx-0137\tfail\t/' "$runs/$run.tsv" >"$work/tsv" && cp "$work/tsv" "$runs/$run.tsv"
printf 'ptx-0137\tno reason\n' >>"$runs/$run.excluded"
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

echo "device_runs_check_test: $passed passed, $failed failed"
[ "$failed" -eq 0 ]
