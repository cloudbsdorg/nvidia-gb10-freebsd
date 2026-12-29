#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) 2026 REVYTECH, Inc.
#
# build_manifest_test.sh - a run of the test-boot kit is only worth a card record when the files it ran are the files the
# builder measured.  The builder writes build-manifest.json (build-manifest.py: the full source tip and the SHA-256 of every
# module, library and the compiler); the recorder compares the staged files with it before anything runs and writes the
# row build-manifest:  pass (a commit tip, every file equal), info (a staged tree: it says so and can never become a
# record), fail (no manifest, a changed file, a file the manifest does not name).  A failed row fails the run.
# The last part runs `landctl card-run record` (only record: nothing is posted) on a fake run and on four broken ones.
#
# usage: sh build_manifest_test.sh TMPDIR        (LANDCTL=/path/to/landctl names the checker; without it that part is skipped)
set -u
KIT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$KIT/../.." && pwd)
T=$(mktemp -d "${1:?usage: sh build_manifest_test.sh TMPDIR}/bmanifest.XXXXXXXX") || exit 2
trap 'rm -rf "$T"' EXIT
PYTHON=${PYTHON:-/usr/local/bin/python3}
LANDCTL=${LANDCTL:-landctl-not-set}
COMMIT=0123456789abcdef0123456789abcdef01234567
GOOD_PCI=10de:2d04
fails=0
ok() { echo "ok   $*"; }
no() { echo "FAIL $*"; fails=$((fails + 1)); }
check() { if [ "$2" = "$3" ]; then ok "$1"; else no "$1: got '$2', wanted '$3'"; fi; }

# the recorder's own row() and the two functions under test, cut out of the recorder
sed -n '/^row()/,/^}/p;/^build_manifest_row()/,/^}/p;/^run_metadata_row()/,/^}/p' "$KIT/nvidia_native_tools_testboot" > "$T/functions.sh"
for _fn in row build_manifest_row run_metadata_row; do
	grep -q "^$_fn()" "$T/functions.sh" && ok "the recorder defines $_fn" || no "the recorder defines no $_fn"
done

# stage MODS: the files a payload carries (a module in a subdirectory too), a manifest for TIP written by the builder tool
stage() {	# stage DIR TIP
	rm -rf "$1"; mkdir -p "$1/uvm"
	for _f in nvidia.ko nvidia-modeset.ko nvidia_gsp_ga10x_fw.ko uvm/nvidia-uvm.ko libnvrm.so.1 libcuda.so.1 libcublas.so.13 nvptx-compile nvrm-info; do
		printf 'bytes of %s\n' "$_f" > "$1/$_f"
	done
	"$PYTHON" -I "$KIT/build-manifest.py" "$1" "$2" > "$1/build-manifest.json" 2> "$T/writer.err" || { no "the builder tool wrote no manifest: $(cat "$T/writer.err")"; return 1; }
}
# run1 NAME: run the recorder's function build_manifest_row on the staged MODS and print its row and its status
run1() {	# run1 MODS OUT
	mkdir -p "$2"; : > "$2/results.jsonl"
	( . "$T/functions.sh"; MODS=$1 OUT=$2; build_manifest_row > /dev/null 2>&1; echo "status=$?" ) > "$2/status.txt"
	sed -n 's/.*"row":"build-manifest","status":"\([a-z]*\)".*/\1/p' "$2/results.jsonl" | tail -n 1
}

stage "$T/m1" "$COMMIT" && {
	check "a commit tip with every file equal is a pass" "$(run1 "$T/m1" "$T/o1")" pass
	[ "$(cat "$T/o1/build.json" 2> /dev/null)" = "$(cat "$T/m1/build-manifest.json")" ] && ok "build.json is the manifest" || no "build.json is not the manifest"
	"$PYTHON" -I -c 'import json,sys; d=json.load(open(sys.argv[1])); assert d["tip"]==sys.argv[2]; assert set(d)=={"tip","modules","libraries","compiler"}; assert set(d["modules"])=={"nvidia.ko","nvidia-modeset.ko","nvidia_gsp_ga10x_fw.ko","nvidia-uvm.ko"}; assert set(d["libraries"])=={"libnvrm.so.1","libcuda.so.1","libcublas.so.13"}' "$T/o1/build.json" "$COMMIT" 2> /dev/null && ok "the manifest names the modules (also in a subdirectory), the libraries, the compiler and the tip" || no "the manifest has the wrong roles or names"
}
mkdir -p "$T/o2"; : > "$T/o2/results.jsonl"
rm -rf "$T/m2"; mkdir "$T/m2"
check "no manifest is a fail" "$(run1 "$T/m2" "$T/o2")" fail
grep -q 'manifest' "$T/o2/results.jsonl" && ok "the failed row names the manifest" || no "the failed row does not name the manifest"
stage "$T/m3" "$COMMIT"; printf 'x' >> "$T/m3/nvidia.ko"
check "a module changed after the build is a fail" "$(run1 "$T/m3" "$T/o3")" fail
stage "$T/m4" "$COMMIT"; printf 'extra\n' > "$T/m4/libextra.so.1"
check "a library the manifest does not name is a fail" "$(run1 "$T/m4" "$T/o4")" fail
stage "$T/m5" "$COMMIT"; printf 'extra\n' > "$T/m5/uvm/nvidia-extra.ko"
check "a module the manifest does not name is a fail" "$(run1 "$T/m5" "$T/o5")" fail
stage "$T/m6" "$COMMIT"; rm "$T/m6/nvptx-compile"
check "a compiler the manifest names and the stage lacks is a fail" "$(run1 "$T/m6" "$T/o6")" fail
stage "$T/m7" "staged-tree-59d9eac13f1155d85d58eb426a293588053f7f84"
check "a payload from a staged tree is an info row" "$(run1 "$T/m7" "$T/o7")" info
grep -q 'staged' "$T/o7/results.jsonl" && grep -q 'never become a card record' "$T/o7/results.jsonl" && ok "the staged-tree row says it can never become a record" || no "the staged-tree row does not say so"

# the metadata after the run: pci_id and card from gpu-verify.json, the end time
mkdir -p "$T/o8"; cp "$T/o1/build.json" "$T/o8/"; : > "$T/o8/results.jsonl"
printf '{"tip":"%s","host":"h","kernel":"k","begin":"2026-12-28T20:00:00+00:00","skip_reasons":{},"command":"nvidia_native_tools_testboot"}' "$COMMIT" > "$T/o8/run.json"
printf '{"found":{"vendor":"0x10DE","device":"0x2D04","bus_id":"pci13:1:0:0"}}' > "$T/o8/gpu-verify.json"
( . "$T/functions.sh"; MODS=$T/m1 OUT=$T/o8; run_metadata_row > /dev/null 2>&1 )
"$PYTHON" -I -c 'import json,sys; d=json.load(open(sys.argv[1])); assert d["pci_id"]=="10de:2d04" and d["card"]=="pci13:1:0:0" and d["end"] and d["tip"]==sys.argv[2]' "$T/o8/run.json" "$COMMIT" 2> /dev/null && ok "run.json gets the lowercase vendor:device, the bus id and the end time" || no "run.json is not completed from gpu-verify.json"
mkdir -p "$T/o9"; : > "$T/o9/results.jsonl"; cp "$T/o8/run.json" "$T/o9/run.json"
( . "$T/functions.sh"; MODS=$T/m1 OUT=$T/o9; run_metadata_row > /dev/null 2>&1 )
grep -q '"row":"run-metadata","status":"fail"' "$T/o9/results.jsonl" && ok "a run that never found the card has a failed run-metadata row" || no "no failed run-metadata row without gpu-verify.json"

# the planted fault: a verifier that accepts every stage must be seen
sed 's/if build != dict(actual, tip=build\["tip"\]):/if False:/' "$T/functions.sh" > "$T/mutant.sh"
[ -n "$(cmp -s "$T/mutant.sh" "$T/functions.sh" || echo changed)" ] || no "the mutant is the original: the planted fault did not apply"
( cp "$T/functions.sh" "$T/functions.keep"; cp "$T/mutant.sh" "$T/functions.sh"; echo "$(run1 "$T/m3" "$T/o10")" > "$T/mutant.result"; cp "$T/functions.keep" "$T/functions.sh" )
[ "$(cat "$T/mutant.result")" = fail ] && no "the planted fault (a verifier that accepts every stage) was not seen" || ok "the planted fault (a verifier that accepts every stage) is seen"

# the card record: `landctl card-run record` on a fake run (nothing is posted)
if [ -x "$LANDCTL" ]; then
	FIX=$REPO/tests/data/native-tools-summary-default/pass
	fake() {	# fake DIR MODS TIP: a passing run of the fixture plus the evidence the recorder writes
		rm -rf "$1"; mkdir -p "$1"; cp "$FIX/results.jsonl" "$1/results.jsonl"
		printf '{"found":{"vendor":"0x10de","device":"0x2d04","bus_id":"pci13:1:0:0"}}' > "$1/gpu-verify.json"
		( . "$T/functions.sh"; MODS=$2 OUT=$1; build_manifest_row > /dev/null 2>&1; run_metadata_row > /dev/null 2>&1 )
		"$PYTHON" -I "$KIT/summarize.py" "$1" > /dev/null 2>&1
		rm -f "$1/gpu-verify.json"
	}
	record() { "$LANDCTL" card-run record cloudbsdorg/nvidia-gb10-freebsd "$2" "$1" > "$1.record" 2> "$1.err"; }
	fake "$T/f1" "$T/m1" "$COMMIT"
	record "$T/f1" "$COMMIT" && ok "landctl card-run record accepts the fake run" || no "landctl card-run record refused the fake run: $(cat "$T/f1.err")"
	"$PYTHON" -I -c 'import json,sys; d=json.load(open(sys.argv[1]))["record"]; assert d["tip"]==sys.argv[2] and d["build"]["tip"]==sys.argv[2] and d["pci_id"]=="10de:2d04" and set(d["build"])=={"tip","modules","libraries","compiler"}' "$T/f1.record" "$COMMIT" 2> /dev/null && ok "the record carries the tip, the card and the build hashes" || no "the record lacks the tip, the card or the build hashes"
	record "$T/f1" "ffffffffffffffffffffffffffffffffffffffff" && no "a record for another tip was accepted" || ok "a record for another tip is refused"
	fake "$T/f2" "$T/m2" "$COMMIT"
	record "$T/f2" "$COMMIT" && no "a run without a manifest was accepted" || ok "a run without a manifest is refused"
	fake "$T/f3" "$T/m3" "$COMMIT"
	record "$T/f3" "$COMMIT" && no "a run with a changed module was accepted" || ok "a run with a changed module is refused"
	fake "$T/f4" "$T/m4" "$COMMIT"
	record "$T/f4" "$COMMIT" && no "a run with a library the manifest does not name was accepted" || ok "a run with a library the manifest does not name is refused"
	fake "$T/f5" "$T/m7" "staged-tree-59d9eac13f1155d85d58eb426a293588053f7f84"
	record "$T/f5" "$COMMIT" && no "a run from a staged tree was accepted" || ok "a run from a staged tree is refused"
	grep -q '"verdict": "fail"' "$T/f3/summary.json" && ok "the run with a changed module ends as failed (summary verdict fail)" || no "the run with a changed module does not end as failed"
else
	echo "skip landctl is not at $LANDCTL: the card record part did not run (set LANDCTL)"
fi
[ "$fails" -eq 0 ]
