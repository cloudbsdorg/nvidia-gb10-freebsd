#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# The compiler's card programs in the recorder (ptx_card_row): what run.sh's exit status becomes, and that the driver's own
# results never get a failed row from it.  The recorder's function is cut out of the file and run with a run.sh of ours
# in the tar, a manifest written by build-manifest.py --compiler and files that are only bytes.  No device, no GPU.
# usage: sh ptx_card_row_test.sh TMPDIR
set -u
kit=$(dirname "$0")
T=$(mktemp -d "${1:?usage: sh ptx_card_row_test.sh TMPDIR}/ptxcard.XXXXXXXX")
trap 'rm -rf "$T"' EXIT
fails=0
COMMIT=0123456789abcdef0123456789abcdef01234567
check() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: got '$2', wanted '$3'"; fails=$((fails + 1)); fi; }
sed -n '/^ptx_card_row()/,/^}/p;/^row()/,/^}/p;/^uvm_num_why()/,/^}/p' "$kit/nvidia_native_tools_testboot" > "$T/fn.sh"
# one_row FUNCTIONFILE EXIT [SLEEP] [DAMAGE-FILE]: the first words of the row the function wrote, a status of the run directory
one_row() {
	d=$T/run.$2.${3:-0}.${4:-none}${5:+.$5}${6+.d$6}; rm -rf "$d"; mkdir -p "$d/mods" "$d/out" "$d/tar"
	for f in nvptx-compile nvptx_card_runner libcuda.so.1 libnvrm.so.1; do printf 'bytes of %s\n' "$f" > "$d/mods/$f"; done
	/usr/local/bin/python3 -I "$kit/build-manifest.py" --compiler "$d/mods" "$COMMIT" > "$d/mods/compiler-manifest.json"
	{ [ "${3:-0}" = 0 ] || echo "sleep $3"; echo "mkdir -p \"\$8\"; echo report > \"\$8/report.txt\"; echo '30 programs'; exit $2"; } > "$d/tar/run.sh"
	tar -cf "$d/mods/ptx-card.tar" -C "$d/tar" run.sh
	printf '{"found":{"vendor":"0x10DE","device":"0x2D04","bus_id":"pci13:1:0:0"}}' > "$d/out/gpu-verify.json"
	[ -z "${4:-}" ] || printf 'x' >> "$d/mods/$4"
	[ "${5:-}" != nogpu ] || rm -f "$d/out/gpu-verify.json"
	(
		. "$1"
		MODS=$d/mods OUT=$d/out PT_OK=1
		nvidia_native_tools_testboot_ptx_card_timeout=${6-600}
		[ "${3:-0}" = 0 ] || nvidia_native_tools_testboot_ptx_card_timeout=1
		running() { :; }
		hash_ok() { [ -f "$MODS/$1" ]; }
		ptx_card_row > /dev/null 2>&1
		echo $? > "$d/status"
	)
	sed -n 's/.*"row":"ptx-card-result","status":"\([a-z-]*\)","detail":"\([a-z]*\).*/\1 \2/p' "$d/out/results.jsonl" 2> /dev/null | tail -n 1
}
check "run.sh exit 0 is info: pass" "$(one_row "$T/fn.sh" 0)" "info pass"
check "run.sh exit 1 is info: fail" "$(one_row "$T/fn.sh" 1)" "info fail"
check "run.sh exit 3 is info: incomplete" "$(one_row "$T/fn.sh" 3)" "info incomplete"
check "run.sh exit 2 is info: fail" "$(one_row "$T/fn.sh" 2)" "info fail"
check "a run that outlasts the deadline is info: fail" "$(one_row "$T/fn.sh" 0 30)" "info fail"
# the compiler directory gets its own evidence, the driver's rows never fail because of it
[ "$(cat "$T/run.0.0.none/out/ptx-card/build.json" 2> /dev/null | tr -d ' ')" = "$(cat "$T/run.0.0.none/mods/compiler-manifest.json" | tr -d ' ')" ] && echo "ok   the compiler directory has build.json equal to the manifest" || { echo "FAIL the compiler directory has no build.json equal to the manifest"; fails=$((fails + 1)); }
/usr/local/bin/python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); assert d["tip"]==sys.argv[2] and d["pci_id"]=="10de:2d04" and d["card"]=="pci13:1:0:0" and d["end"] and d["begin"] and d["host"] and d["kernel"] and d["command"]' "$T/run.0.0.none/out/ptx-card/run.json" "$COMMIT" 2> /dev/null && echo "ok   run.json has the compiler tip, the card, the times" || { echo "FAIL run.json of the compiler directory is incomplete"; fails=$((fails + 1)); }
bad=$(cat "$T"/run.*/out/results.jsonl | grep -c '"status":"\(fail\|error\|not-available\|not-run\)"')
check "no row of the driver's results is ever a fail, an error or a skip because of the compiler programs" "$bad" 0
# a changed program is not started and the directory gets no build.json
for damaged in nvptx-compile nvptx_card_runner libcuda.so.1 libnvrm.so.1; do
	r=$(one_row "$T/fn.sh" 0 0 "$damaged")
	check "a changed $damaged is refused: an info row, no build.json, run.sh not started" "$r $(ls "$T/run.0.0.$damaged/out/ptx-card" 2> /dev/null | wc -l | tr -d ' ')" "info not 0"
done
# a record that is incomplete is not a pass, whatever the programs did
check "every program matched but the card record is incomplete is info: incomplete" "$(one_row "$T/fn.sh" 0 0 '' nogpu)" "info incomplete"
check "an incomplete record returns 3, with the text of its own" "$(cat "$T/run.0.0.none.nogpu/status") $(grep -c 'every card program matched the host model, but' "$T/run.0.0.none.nogpu/out/results.jsonl")" "3 1"
check "a complete record returns 0" "$(one_row "$T/fn.sh" 0 > /dev/null; cat "$T/run.0.0.none/status")" 0
check "a failed program stays a fail when the record is incomplete too" "$(one_row "$T/fn.sh" 1 0 '' nogpu)" "info fail"
# the deadline is checked like the others: nothing starts under 0, 00, 0s, nan, a word or a number out of range
for deadline in 0 00 0s nan 0.5 soon 86401 1000000 ''; do
	r=$(one_row "$T/fn.sh" 0 0 '' '' "$deadline")
	check "a deadline of '$deadline' starts no card program" "$r $(ls "$T/run.0.0.none.d$deadline/out/ptx-card" 2> /dev/null | wc -l | tr -d ' ')" "info not 0"
done
# the planted fault: exit 1 read as a pass
sed 's/^\t1) row ptx-card-result info "fail:/\t1) row ptx-card-result info "pass:/' "$T/fn.sh" > "$T/mut.sh"
[ "$(one_row "$T/mut.sh" 1)" = "info pass" ] && echo "ok   the planted fault (exit 1 is a pass) is seen" || { echo "FAIL the planted fault was not seen"; fails=$((fails + 1)); }
[ "$fails" -eq 0 ]
