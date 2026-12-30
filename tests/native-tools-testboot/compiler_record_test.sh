#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) 2026 REVYTECH, Inc.
#
# compiler_record_test.sh - the compiler's card programs, started by the kit, leave a directory (ptx-card) that
# `landctl card-run record cloudbsdorg/openmesa TIP DIR` accepts, and four broken ones that it refuses: a failed program,
# a missing program, a program or library whose hash is not in the manifest, another tip.  The programs are the real ones
# (the compiler's tests/card, made by the real nvptx-compile and compared by its card_compare.py), started by the recorder's
# own ptx_card_row.  This is a FAKE run: the runner that would execute them on the card is a script that writes the expected
# words as the output (the compiler's own stand-in of the card computes nothing on purpose).  Nothing is posted.
#
# usage: CARD_DIR=<tests/card> NVPTX_COMPILE=<nvptx-compile> LANDCTL=<landctl> [COMPILER_TIP=<40 digits>] \
#            sh compiler_record_test.sh TMPDIR
# Without those variables the test prints a skip line and ends 3 (skipped, not passed).
set -u
KIT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
T=$(mktemp -d "${1:?usage: see the head of this file}/crecord.XXXXXXXX") || exit 2
trap 'rm -rf "$T"' EXIT
PYTHON=/usr/local/bin/python3
fails=0
ok() { echo "ok   $*"; }
no() { echo "FAIL $*"; fails=$((fails + 1)); }
for _v in CARD_DIR NVPTX_COMPILE LANDCTL; do
	eval "_x=\${$_v:-}"
	[ -n "$_x" ] && [ -e "$_x" ] || { echo "skip $_v is not set or does not exist: the compiler record part did not run"; exit 3; }
done
TIP=${COMPILER_TIP:-89abcdef0123456789abcdef0123456789abcdef}
FILES="run.sh card_compare.py card_fmt.py card_fref.py card_gen.py card_prog.py card_progs_float.py card_progs_int.py card_progs_mem.py card_progs_params.py"
sed -n '/^ptx_card_row()/,/^}/p;/^row()/,/^}/p' "$KIT/nvidia_native_tools_testboot" > "$T/fn.sh"

# stage DIR: what the recorder finds in the clone: the compiler, the runner, the stand-in as libcuda.so.1, a library, the tar and the manifest
stage() {
	rm -rf "$1"; mkdir -p "$1/mods" "$1/out"
	cp "$NVPTX_COMPILE" "$1/mods/nvptx-compile"; chmod 755 "$1/mods/nvptx-compile"
	# the fake card: for every program of programs.txt the expected words are the output and the status is "ran"
	cat > "$1/mods/nvptx_card_runner" <<'FAKE'
#!/bin/sh
for _last; do :; done
while read -r _n; do cp "$_last/$_n.exp" "$_last/$_n.got" && echo ran > "$_last/$_n.status"; done < "$_last/programs.txt"
FAKE
	chmod 755 "$1/mods/nvptx_card_runner"
	printf 'a stand-in for the library\n' > "$1/mods/libcuda.so.1"; printf 'a stand-in for the RM library\n' > "$1/mods/libnvrm.so.1"
	( cd "$CARD_DIR" && tar -cf "$1/mods/ptx-card.tar" $FILES )
	"$PYTHON" -I "$KIT/build-manifest.py" --compiler "$1/mods" "$TIP" > "$1/mods/compiler-manifest.json" || return 1
	printf '{"found":{"vendor":"0x10de","device":"0x2d04","bus_id":"pci13:1:0:0"}}' > "$1/out/gpu-verify.json"
}
start() {	# start DIR: run the recorder's function on the stage
	(
		. "$T/fn.sh"
		MODS=$1/mods OUT=$1/out PT_OK=1 nvidia_native_tools_testboot_ptx_card_timeout=900
		running() { :; }
		hash_ok() { [ -f "$MODS/$1" ]; }
		ptx_card_row > /dev/null 2>&1
	)
}
record() { "$LANDCTL" card-run record cloudbsdorg/openmesa "$2" "$1" > "$1.record" 2> "$1.err"; }

stage "$T/good" && start "$T/good"
grep -q '"row":"ptx-card-result","status":"info","detail":"pass' "$T/good/out/results.jsonl" && ok "the real card programs made by the real compiler and compared by the real comparator passed (fake card)" || no "the card programs did not pass: $(tail -n 3 "$T/good/out/ptx-card.out" 2> /dev/null | tr '\n' ';')"
D=$T/good/out/ptx-card
ls "$D/build.json" "$D/run.json" "$D/report.json" "$D/programs.txt" > /dev/null 2>&1 && ok "the compiler directory holds build.json, run.json, report.json and programs.txt" || no "the compiler directory lacks one of its files"
record "$D" "$TIP" && ok "landctl card-run record accepts the compiler directory" || no "landctl card-run record refused the compiler directory: $(cat "$D.err")"
"$PYTHON" -I -c 'import json,sys; d=json.load(open(sys.argv[1]))["record"]; b=d["build"]; assert d["tip"]==sys.argv[2]==b["tip"] and d["repo"]=="cloudbsdorg/openmesa" and set(b)>={"compiler","runner","libraries"} and d["pci_id"]=="10de:2d04" and len(d["rows"])>=30' "$D.record" "$TIP" 2> /dev/null && ok "the record names the repository, the tip, the card, the hashes of compiler, runner and libraries and every program" || no "the record is incomplete"
cat "$T/good/out/results.jsonl" | grep -q '"status":"\(fail\|error\|not-available\)"' && no "the driver's results hold a failed row because of the compiler programs" || ok "the driver's results hold no failed row from the compiler programs"

# a program that failed
cp -R "$D" "$T/failed"
"$PYTHON" -I -c 'import json,sys; p=sys.argv[1]+"/report.json"; d=json.load(open(p)); r=d["results"][0]; r["state"]="FAIL"; r["failed_words"]=1; d["summary"]["PASS"]-=1; d["summary"]["FAIL"]=d["summary"].get("FAIL",0)+1; json.dump(d,open(p,"w"))' "$T/failed" 2> /dev/null
record "$T/failed" "$TIP" && no "a directory with a failed program was accepted" || ok "a directory with a failed program is refused"
# a program that is missing from the report (the plan, programs.txt, names it)
cp -R "$D" "$T/missing"
"$PYTHON" -I -c 'import json,sys; p=sys.argv[1]+"/report.json"; d=json.load(open(p)); gone=d["results"].pop(); d["summary"]["PASS"]-=1; json.dump(d,open(p,"w"))' "$T/missing" 2> /dev/null
record "$T/missing" "$TIP" && no "a directory with a missing program was accepted" || ok "a directory with a missing program is refused"
# a program whose file is gone
cp -R "$D" "$T/nofile"; rm "$T/nofile/$(head -n 1 "$D/programs.txt").got"
record "$T/nofile" "$TIP" && no "a directory with a missing output file was accepted" || ok "a directory with a missing output file is refused"
# another tip
record "$D" "ffffffffffffffffffffffffffffffffffffffff" && no "a record for another tip was accepted" || ok "a record for another tip is refused"
# a hash that is not in the manifest: the stage is damaged after the builder measured it; the kit makes no build.json and does not run
for damaged in nvptx-compile nvptx_card_runner libcuda.so.1 libnvrm.so.1; do
	stage "$T/bad-$damaged" && printf 'x' >> "$T/bad-$damaged/mods/$damaged" && start "$T/bad-$damaged"
	[ ! -e "$T/bad-$damaged/out/ptx-card/build.json" ] && record "$T/bad-$damaged/out/ptx-card" "$TIP" && no "a changed $damaged was accepted" || ok "a changed $damaged leaves no directory that can be recorded"
done
[ "$fails" -eq 0 ]
