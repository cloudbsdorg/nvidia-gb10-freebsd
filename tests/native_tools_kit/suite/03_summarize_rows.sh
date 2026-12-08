#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# native_tools_kit_test.sh, part 3 of 8: summarize rows
# Sourced by native_tools_kit_test.sh; not a program of its own.
#

# (d) summarize.py
SUMM="/usr/local/bin/python3 -I $KIT/summarize.py"
VALID="/usr/local/bin/python3 -I $repo/tests/libnvrm/schema_validate.py $KIT/native-tools-summary.schema.json"
rowf() { /usr/local/bin/python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print([r[sys.argv[3]] for r in d["rows"] if r["name"]==sys.argv[2]][0])' "$1" "$2" "$3" 2> /dev/null; }
planned=$($SUMM --planned)
[ "$(echo $planned | wc -w | tr -d ' ')" = 42 ] && ok "summarize --planned lists the 42 planned rows" || no "summarize --planned lists $(echo $planned | wc -w) rows"
mkrun() {	# mkrun <dir> <status of the static rows>
	mkdir -p "$1"; : > "$1/results.jsonl"
	for _r in $planned; do
		case $_r in
		done) _s=info ;;
		uvm-* | prime-import | render-uapi) _s=$2 ;;
		*) _s=pass ;;
		esac
		printf '{"row":"%s","status":"%s","detail":"d"}\n' "$_r" "$_s" >> "$1/results.jsonl"
	done
}
oneline() { /usr/local/bin/python3 -I -c 'import json,sys; print(json.dumps(json.load(open(sys.argv[1]))))' "$1"; }
mkrun "$T/r1" needs-linux; $SUMM "$T/r1" > "$T/r1.out"; expect 3 $? "summarize: a run with needs-linux rows is incomplete"
[ "$(tail -1 "$T/r1.out")" = INCOMPLETE ] && ok "summarize: the last line is INCOMPLETE" || no "summarize: last line $(tail -1 "$T/r1.out")"
oneline "$T/r1/summary.json" > "$T/r1.l"; $VALID "$T/r1.l" > /dev/null; expect 0 $? "summarize: summary.json validates against the schema"
/usr/local/bin/python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); n=[r["name"] for r in d["rows"]]; sys.exit(0 if all(n.count(p) == 1 for p in d["planned"]) and d["planned"] == sys.argv[2].split() else 1)' "$T/r1/summary.json" "$planned" && ok "summarize: every planned row appears exactly once" || no "summarize: the planned rows are not each present once"
grep -q '"native_verdict": "pass"' "$T/r1/summary.json" && ok "summarize: native_verdict is pass" || no "summarize: native_verdict is not pass"
sed 's/"status": "needs-linux"/"status": "skipped"/' "$T/r1.l" > "$T/r1.bad"; $VALID "$T/r1.bad" > /dev/null 2>&1; expect 1 $? "schema: a wrong status is refused"
mkrun "$T/r8" info; $SUMM "$T/r8" > /dev/null; expect 1 $? "summarize: a planned check that records info is not a pass"
mkrun "$T/r9" pass; grep -v '"row":"env-after"' "$T/r9/results.jsonl" | sed 's/"row":"nvrm-info","status":"pass"/"row":"nvrm-info","status":"info"/' > "$T/r9/x"; mv "$T/r9/x" "$T/r9/results.jsonl"
$SUMM "$T/r9" > /dev/null; [ "$(rowf "$T/r9/summary.json" env-after status)" = not-run ] && ok "summarize: a row missing after a planned info row (now an error) is not-run" || no "summarize: env-after is $(rowf "$T/r9/summary.json" env-after status)"
mkrun "$T/r10" pass; chmod 0555 "$T/r10"; $SUMM "$T/r10" > /dev/null 2>&1; expect 4 $? "summarize: a run it cannot write summary.json into exits 4, not a verdict"; chmod 0755 "$T/r10"
mkrun "$T/r2" pass; $SUMM "$T/r2" > /dev/null; expect 0 $? "summarize: a fully passing run is pass"
mkrun "$T/r3" not-available; printf '{"row":"nvrm-info","status":"fail","detail":"x"}\n' >> "$T/r3/results.jsonl"; $SUMM "$T/r3" > /dev/null; expect 1 $? "summarize: a failed row is fail"
mkrun "$T/r4" pass; grep -v '"row":"done"' "$T/r4/results.jsonl" > "$T/r4/x"; mv "$T/r4/x" "$T/r4/results.jsonl"; $SUMM "$T/r4" > /dev/null; expect 1 $? "summarize: a missing done row is fail"
mkrun "$T/r5" pass; printf '{"row":"nvrm-info","status":"running","detail":"x"}\n' >> "$T/r5/results.jsonl"; $SUMM "$T/r5" > /dev/null; expect 1 $? "summarize: a row left running fails the run"
rowf "$T/r5/summary.json" nvrm-info detail | grep -q 'stopped in this step' && ok "summarize: the running row says the run stopped there" || no "summarize: the running row is not explained"
mkdir -p "$T/r7"; printf '{"row":"deadman","status":"pass","detail":"d"}\n{"row":"preloaded","status":"fail","detail":"nvidia is loaded"}\n{"row":"done","status":"info","detail":"d"}\n' > "$T/r7/results.jsonl"
$SUMM "$T/r7" > /dev/null; [ "$(rowf "$T/r7/summary.json" load-nvidia status)" = not-run ] && ok "summarize: after a failed row that is not planned (preloaded), a missing row is not-run" || no "summarize: load-nvidia is $(rowf "$T/r7/summary.json" load-nvidia status) after preloaded failed"
mkrun "$T/r6" pass; grep -v '"row":"gpu-verify"' "$T/r6/results.jsonl" > "$T/r6/x"; mv "$T/r6/x" "$T/r6/results.jsonl"; $SUMM "$T/r6" > /dev/null; expect 1 $? "summarize: a planned row missing with no earlier failure fails"
[ "$(rowf "$T/r6/summary.json" gpu-verify status)" = error ] && ok "summarize: the missing row is an error" || no "summarize: the missing row is not an error"

# (d2) the S2 memory row of the rc one-shot: the row function itself, driven with a fixture
sed -n '/^row()/,/^}/p; /^s2_memory_row()/,/^}/p' "$KIT/nvidia_native_tools_testboot" > "$T/s2.sh"
if [ -s "$T/s2.sh" ]; then
	s2case() {	# s2case <line of results.txt> [content of mem_probe.txt]
		rm -rf "$T/s2"; mkdir -p "$T/s2/nvrm-info"
		printf '%s\n' "$1" > "$T/s2/nvrm-info/results.txt"
		if [ -n "${2:-}" ]; then printf '%s\n' "$2" > "$T/s2/nvrm-info/mem_probe.txt"; fi
		OUT=$T/s2
		( . "$T/s2.sh"; s2_memory_row ) > "$T/s2.out" 2>&1
	}
	s2summary() {	# the row the one-shot wrote, read through summarize.py like any other run
		rm -rf "$T/s2run"; mkdir -p "$T/s2run"
		mkrun "$T/s2run" pass
		grep -v '"row":"nvrm-s2-memory"' "$T/s2run/results.jsonl" > "$T/s2run/x"
		cat "$T/s2/results.jsonl" >> "$T/s2run/x"
		mv "$T/s2run/x" "$T/s2run/results.jsonl"
		$SUMM "$T/s2run" > "$T/s2run.out" 2>&1
	}
	s2case 'PASS mem_probe: every memory step passed on every GPU' 'PASS gpu 0 (0000:01:00.0) client_open: ok
PASS gpu 0 (0000:01:00.0) nothing_left: ok'
	s2summary
	_s2s=$(rowf "$T/s2run/summary.json" nvrm-s2-memory status)
	[ "$_s2s" = pass ] && ok "the S2 memory row: a probe that passed every step is a pass" || no "the S2 memory row: the pass fixture gave $_s2s"
	_s2d=$(rowf "$T/s2run/summary.json" nvrm-s2-memory detail)
	printf '%s' "$_s2d" | grep -q '2 GPU' && ok "the S2 memory row: the detail counts the GPUs the probe measured" || no "the S2 memory row: the detail does not count the GPUs: $_s2d"
	s2case 'FAIL mem_probe exited 3 (nvrm-info/mem_probe.txt)'
	s2summary
	_s2s=$(rowf "$T/s2run/summary.json" nvrm-s2-memory status)
	[ "$_s2s" = fail ] && ok "the S2 memory row: a probe that failed is a fail" || no "the S2 memory row: the fail fixture gave $_s2s"
	_s2d=$(rowf "$T/s2run/summary.json" nvrm-s2-memory detail)
	printf '%s' "$_s2d" | grep -q 'FAIL mem_probe exited 3' && ok "the S2 memory row: the detail holds the FAIL line" || no "the S2 memory row: the detail does not hold the FAIL line: $_s2d"
else
	no "the S2 memory row: the row function of the rc script could not be read"
fi

# (d3) the S3 channel row of the rc one-shot: the row function itself, driven with a fixture
sed -n '/^row()/,/^}/p; /^s3_channel_row()/,/^}/p' "$KIT/nvidia_native_tools_testboot" > "$T/s3.sh"
if [ -s "$T/s3.sh" ]; then
	s3case() {	# s3case <line of results.txt> [content of chan_probe.txt]
		rm -rf "$T/s3"; mkdir -p "$T/s3/nvrm-info"
		printf '%s\n' "$1" > "$T/s3/nvrm-info/results.txt"
		if [ -n "${2:-}" ]; then printf '%s\n' "$2" > "$T/s3/nvrm-info/chan_probe.txt"; fi
		OUT=$T/s3
		( . "$T/s3.sh"; s3_channel_row ) > "$T/s3.out" 2>&1
	}
	s3summary() {	# the row the one-shot wrote, read through summarize.py like any other run
		rm -rf "$T/s3run"; mkdir -p "$T/s3run"
		mkrun "$T/s3run" pass
		grep -v '"row":"nvrm-s3-channel"' "$T/s3run/results.jsonl" > "$T/s3run/x"
		cat "$T/s3/results.jsonl" >> "$T/s3run/x"
		mv "$T/s3run/x" "$T/s3run/results.jsonl"
		$SUMM "$T/s3run" > "$T/s3run.out" 2>&1
	}
	# every step passed: the row is a pass and the detail holds the latency and the stress
	s3case 'PASS chan_probe: every channel step passed on every GPU' 'INFO gpu 0 (0000:01:00.0) latency_ns: p50 6000 ns, p99 6400 ns, max 9000 ns
PASS gpu 0 (0000:01:00.0) stress: done 100000/100000 in 3 s, every wait returned 0
PASS gpu 0 (0000:01:00.0) isolation: the second channel died (state dead, error 31, gp_get 0, gp_put 2, submitted 1, completed 0)'
	s3summary
	_s3s=$(rowf "$T/s3run/summary.json" nvrm-s3-channel status)
	[ "$_s3s" = pass ] && ok "the S3 channel row: a probe that passed every step is a pass" || no "the S3 channel row: the pass fixture gave $_s3s"
	_s3d=$(rowf "$T/s3run/summary.json" nvrm-s3-channel detail)
	printf '%s' "$_s3d" | grep -q 'p50 6000 ns' && ok "the S3 channel row: the detail holds the latency line" || no "the S3 channel row: the detail does not hold the latency line: $_s3d"
	printf '%s' "$_s3d" | grep -q 'done 100000/100000' && ok "the S3 channel row: the detail holds the stress line" || no "the S3 channel row: the detail does not hold the stress line: $_s3d"
	# a FAIL line of the probe: the row is a fail and the detail holds it
	s3case 'FAIL chan_probe exited 1 (nvrm-info/chan_probe.txt)' 'FAIL gpu 0 (0000:01:00.0) release: wait: the channel is dead (state dead, error 31)'
	s3summary
	_s3s=$(rowf "$T/s3run/summary.json" nvrm-s3-channel status)
	[ "$_s3s" = fail ] && ok "the S3 channel row: a probe that failed is a fail" || no "the S3 channel row: the fail fixture gave $_s3s"
	_s3d=$(rowf "$T/s3run/summary.json" nvrm-s3-channel detail)
	printf '%s' "$_s3d" | grep -q 'FAIL gpu 0' && ok "the S3 channel row: the detail holds the FAIL line" || no "the S3 channel row: the detail does not hold the FAIL line: $_s3d"
	# a channel that timed out: the row is a fail and the status is in the detail
	s3case 'FAIL chan_probe exited 1 (nvrm-info/chan_probe.txt)' 'FAIL gpu 0 (0000:01:00.0) isolation: the second channel is alive (state alive, error 0, gp_get 0, gp_put 2, submitted 1, completed 0)'
	s3summary
	_s3s=$(rowf "$T/s3run/summary.json" nvrm-s3-channel status)
	_s3d=$(rowf "$T/s3run/summary.json" nvrm-s3-channel detail)
	if [ "$_s3s" = fail ] && printf '%s' "$_s3d" | grep -q 'state alive'; then ok "the S3 channel row: a channel that did not die is a fail and the detail holds its status"
	else no "the S3 channel row: the timeout fixture gave $_s3s: $_s3d"; fi
else
	no "the S3 channel row: the row function of the rc script could not be read"
fi

# (d4) the S4 launch row of the rc one-shot: the row function itself, driven with a fixture
sed -n '/^row()/,/^}/p; /^s4_launch_row()/,/^}/p' "$KIT/nvidia_native_tools_testboot" > "$T/s4.sh"
if [ -s "$T/s4.sh" ]; then
	s4case() {	# s4case <line of results.txt> [content of launch_probe.txt]
		rm -rf "$T/s4"; mkdir -p "$T/s4/nvrm-info"
		if [ -n "${1:-}" ]; then printf '%s\n' "$1" > "$T/s4/nvrm-info/results.txt"; fi
		if [ -n "${2:-}" ]; then printf '%s\n' "$2" > "$T/s4/nvrm-info/launch_probe.txt"; fi
		OUT=$T/s4
		( . "$T/s4.sh"; s4_launch_row ) > "$T/s4.out" 2>&1
	}
	s4summary() {	# the row the one-shot wrote, read through summarize.py like any other run
		rm -rf "$T/s4run"; mkdir -p "$T/s4run"
		mkrun "$T/s4run" pass
		grep -v '"row":"nvrm-s4-launch"' "$T/s4run/results.jsonl" > "$T/s4run/x"
		cat "$T/s4/results.jsonl" >> "$T/s4run/x"
		mv "$T/s4run/x" "$T/s4run/results.jsonl"
		$SUMM "$T/s4run" > "$T/s4run.out" 2>&1
	}
	# every step passed: the row is a pass and the detail holds both launches and the latency
	s4case 'PASS launch_probe: every launch step passed on every GPU' 'PASS gpu 0 (0000:01:00.0 10de:2d04) launch_sys: the program in system memory: the GPU wrote 0xc0def00d to 0x1e040 after the wait returned
PASS gpu 0 (0000:01:00.0 10de:2d04) launch_vid: the program in video memory: the GPU wrote 0xc0def00d to 0x1e040 after the wait returned
INFO gpu 0 (0000:01:00.0 10de:2d04) latency_ns: p50 9000 ns, p99 9400 ns, max 12000 ns (launch, wait and read back)'
	s4summary
	_s4s=$(rowf "$T/s4run/summary.json" nvrm-s4-launch status)
	[ "$_s4s" = pass ] && ok "the S4 launch row: a probe that passed every step is a pass" || no "the S4 launch row: the pass fixture gave $_s4s"
	_s4d=$(rowf "$T/s4run/summary.json" nvrm-s4-launch detail)
	printf '%s' "$_s4d" | grep -q 'launch_sys: the program in system memory' && ok "the S4 launch row: the detail holds the launch_sys line" || no "the S4 launch row: the detail does not hold the launch_sys line: $_s4d"
	printf '%s' "$_s4d" | grep -q 'launch_vid: the program in video memory' && ok "the S4 launch row: the detail holds the launch_vid line" || no "the S4 launch row: the detail does not hold the launch_vid line: $_s4d"
	printf '%s' "$_s4d" | grep -q 'p50 9000 ns' && ok "the S4 launch row: the detail holds the latency line" || no "the S4 launch row: the detail does not hold the latency line: $_s4d"
	# a FAIL line of the probe: the row is a fail and the detail holds it with its reason
	s4case 'FAIL launch_probe exited 1 (nvrm-info/launch_probe.txt)' 'FAIL gpu 0 (0000:01:00.0 10de:2d04) launch_sys: the wait for point 1 returned, but the word at 0x1e040 holds 0xdeadbeef, not 0xc0def00d (it was reset to 0xdeadbeef): the kernel ran and wrote nothing, or did not run; state alive, error 0'
	s4summary
	_s4s=$(rowf "$T/s4run/summary.json" nvrm-s4-launch status)
	[ "$_s4s" = fail ] && ok "the S4 launch row: a probe that failed is a fail" || no "the S4 launch row: the fail fixture gave $_s4s"
	_s4d=$(rowf "$T/s4run/summary.json" nvrm-s4-launch detail)
	printf '%s' "$_s4d" | grep -q 'FAIL gpu 0' && printf '%s' "$_s4d" | grep -q 'holds 0xdeadbeef, not 0xc0def00d' && ok "the S4 launch row: the detail holds the FAIL line and its reason" || no "the S4 launch row: the detail does not hold the FAIL line: $_s4d"
	# a probe that did not write its file: the FAIL lines of results.txt are the detail
	s4case 'FAIL launch_probe: timed out after 120 s'
	s4summary
	_s4s=$(rowf "$T/s4run/summary.json" nvrm-s4-launch status)
	_s4d=$(rowf "$T/s4run/summary.json" nvrm-s4-launch detail)
	if [ "$_s4s" = fail ] && printf '%s' "$_s4d" | grep -q 'timed out after 120 s'; then ok "the S4 launch row: a probe that timed out is a fail and the detail says so"
	else no "the S4 launch row: the timeout fixture gave $_s4s: $_s4d"; fi
	# neither a FAIL line nor a probe file: the row names what is missing
	s4case 'PASS something else'
	s4summary
	_s4d=$(rowf "$T/s4run/summary.json" nvrm-s4-launch detail)
	if [ "$(rowf "$T/s4run/summary.json" nvrm-s4-launch status)" = fail ] && printf '%s' "$_s4d" | grep -q 'launch_probe.txt missing'; then ok "the S4 launch row: no probe file and no FAIL line is a fail that says the file is missing"
	else no "the S4 launch row: the missing-file fixture gave: $_s4d"; fi
	# the same with a probe file that holds no FAIL line
	s4case 'PASS something else' 'INFO backend rm, 1 GPU(s)'
	s4summary
	_s4d=$(rowf "$T/s4run/summary.json" nvrm-s4-launch detail)
	if [ "$(rowf "$T/s4run/summary.json" nvrm-s4-launch status)" = fail ] && printf '%s' "$_s4d" | grep -q 'launch_probe did not pass'; then ok "the S4 launch row: a probe file with no FAIL line and no PASS summary is a fail"
	else no "the S4 launch row: the no-FAIL fixture gave: $_s4d"; fi
	# no results.txt at all
	s4case ''
	rm -f "$T/s4/nvrm-info/results.txt"
	( OUT=$T/s4; . "$T/s4.sh"; s4_launch_row ) > "$T/s4.out" 2>&1
	grep -q '"row":"nvrm-s4-launch","status":"fail","detail":"launch_probe.txt missing: boot_nvrm_info.sh wrote no results.txt"' "$T/s4/results.jsonl" && ok "the S4 launch row: no results.txt is a fail that says boot_nvrm_info.sh wrote none" || no "the S4 launch row: no results.txt gave: $(cat "$T/s4/results.jsonl" 2> /dev/null)"
else
	no "the S4 launch row: the row function of the rc script could not be read"
fi

# (d5) the cuda-native-launch row of the rc one-shot: cuda_launch_missing, cuda_launch_eval and cuda_launch_row driven
# with fixtures (a stand-in probe and compiler: FreeBSD ELF copies of sh, so the hash and the trace guard see real files)
sed -n '/^row()/,/^}/p; /^running()/,/^}/p; /^hash_ok()/,/^}/p; /^cuda_launch_missing()/,/^}/p; /^cuda_launch_eval()/,/^}/p; /^cuda_launch_row()/,/^}/p; /^uvm_num_why()/,/^}/p; /^probe_timeout_init()/,/^}/p; /^pt_refused()/,/^}/p' "$KIT/nvidia_native_tools_testboot" > "$T/cl.sh"
if [ -s "$T/cl.sh" ] && grep -q '^cuda_launch_eval()' "$T/cl.sh" && grep -q '^cuda_launch_row()' "$T/cl.sh"; then
	PROBE_OK='PASS driver cuInit: cuInit returned CUDA_SUCCESS
PASS saxpy compile: /mods/nvptx-compile --sm 120 made 391 bytes of NVPTXIMG 1 (4.5 ms)
PASS saxpy launch: cuLaunchKernel accepted 4096 blocks of 256 threads (0.2 ms)
PASS saxpy verify: all 1048576 elements equal fmaf(1.5, in[i], -0.25)
PASS revblock launch: cuLaunchKernel accepted 4096 blocks of 256 threads (0.2 ms)
PASS revblock verify: all 1048576 elements are their block reversed through shared memory
SUMMARY: 6 passed, 0 failed, 0 not run (device NVIDIA GeForce RTX 5060 Ti)'
	clcase() {	# clcase <name> <probe exit> <trace status> <delta status> <probe output> [execs]
		rm -rf "$T/cl-$1"; mkdir -p "$T/cl-$1"
		printf '%s\n' "$5" > "$T/cl-$1/cuda-native-launch.out"
		printf '%s\n' "${6:-pass /mods/cuda_launch_probe is a FreeBSD-branded ELF
pass /mods/nvptx-compile is a FreeBSD-branded ELF}" > "$T/cl-$1/cuda-native-launch.execs"
		( OUT=$T/cl-$1; nvidia_native_tools_testboot_probe_timeout=120; . "$T/cl.sh"; probe_timeout_init
		  cuda_launch_eval "$2" "x trace line" "$3" "x delta line" "$4" ) > "$T/cl-$1.out" 2>&1
	}
	clrow() { rowf "$T/clrun-$1/summary.json" cuda-native-launch "$2"; }
	clsummary() {	# clsummary <name>: read the row through summarize.py like any other run
		rm -rf "$T/clrun-$1"; mkdir -p "$T/clrun-$1"
		mkrun "$T/clrun-$1" pass
		grep -v '"row":"cuda-native-launch"' "$T/clrun-$1/results.jsonl" > "$T/clrun-$1/x"
		cat "$T/cl-$1/results.jsonl" >> "$T/clrun-$1/x"
		mv "$T/clrun-$1/x" "$T/clrun-$1/results.jsonl"
		$SUMM "$T/clrun-$1" > "$T/clrun-$1.out" 2>&1
	}
	clwant() {	# clwant <name> <status> <detail pattern> <what>
		clsummary "$1"
		if [ "$(clrow "$1" status)" = "$2" ] && clrow "$1" detail | grep -q -- "$3"; then ok "the cuda-native-launch row: $4"
		else no "the cuda-native-launch row: $4 (status $(clrow "$1" status): $(clrow "$1" detail))"; fi
	}
	clcase pass 0 0 0 "$PROBE_OK"
	clwant pass pass 'saxpy verify: all 1048576 elements' "a probe that passed every step, with the compiler run and a clean trace, is a pass"
	# every error path of the row is driven to its own fail
	clcase rc1 1 0 0 "$PROBE_OK"
	clwant rc1 fail 'the probe exited 1' "a probe that exits 1 is a fail even when every line says PASS"
	clcase timeout 124 0 0 "$PROBE_OK"
	clwant timeout fail 'stopped after 120 s' "a probe that timed out is a fail that says so"
	clcase failline 1 0 0 'PASS saxpy launch: cuLaunchKernel accepted 4096 blocks of 256 threads
FAIL saxpy verify: 17 of 1048576 elements wrong, the first at 99: got 0, want 148.25
PASS revblock verify: all 1048576 elements are their block reversed through shared memory'
	clwant failline fail 'FAIL saxpy verify: 17 of 1048576 elements wrong' "a wrong element is a fail and the detail holds the FAIL line with its reason"
	clcase notrun 0 0 0 'PASS saxpy launch: x
NOTRUN saxpy verify: this backend runs no kernel (--launch-only): the launch was accepted, the data was not checked
NOTRUN revblock verify: this backend runs no kernel (--launch-only): the launch was accepted, the data was not checked'
	clwant notrun fail 'step(s) not run' "a launch whose data was not checked (NOTRUN) is a fail, never a pass"
	clcase noverify 0 0 0 'PASS saxpy launch: cuLaunchKernel accepted 4096 blocks of 256 threads
PASS saxpy verify: all 1048576 elements equal fmaf(1.5, in[i], -0.25)'
	clwant noverify fail 'no PASS line for the check of the data of revblock' "a probe that never checked the second kernel is a fail"
	clcase nopass 0 0 0 ''
	clwant nopass fail 'no PASS line at all' "an empty probe output is a fail"
	clcase trace 0 1 0 "$PROBE_OK"
	clwant trace fail 'exec check: ' "a trace that finds a file that is not FreeBSD-branded is a fail"
	clcase delta 0 0 1 "$PROBE_OK"
	clwant delta fail 'module check: ' "a module that appeared during the run is a fail"
	clcase nocomp 0 0 0 "$PROBE_OK" 'pass /mods/cuda_launch_probe is a FreeBSD-branded ELF'
	clwant nocomp fail 'no exec of nvptx-compile' "a trace that shows no exec of the compiler is a fail"
	# cuda_launch_row: the files the stage must carry
	MODS_CL=$T/cl-mods
	# a timeout(1) that records its arguments and then runs the real one: what reaches it is what the row asked for
	mkdir -p "$T/cl-stubs"
	printf '#!/bin/sh\necho "$*" >> "$TIMEOUT_LOG"\nexec /usr/bin/timeout "$@"\n' > "$T/cl-stubs/timeout"; chmod 0755 "$T/cl-stubs/timeout"
	clrowrun() {	# clrowrun <name> <files to stage>: run the whole row against a stage of stand-ins
		rm -rf "$T/cl-$1" "$MODS_CL"; mkdir -p "$T/cl-$1" "$MODS_CL"
		: > "$T/cl-$1/SHA256.txt"
		for _f in $2; do
			cp /bin/sh "$MODS_CL/$_f"; chmod 755 "$MODS_CL/$_f"
			printf 'SHA256 (%s) = %s\n' "$_f" "$(sha256 -q "$MODS_CL/$_f")" >> "$T/cl-$1/SHA256.txt"
		done
		rm -f "$T/cl-$1.timeout"
		( OUT=$T/cl-$1; MODS=$MODS_CL; KIT=$T/cl-$1; nvidia_native_tools_testboot_probe_timeout=${CL_PT-5}
		  PATH=$T/cl-stubs:$PATH; TIMEOUT_LOG=$T/cl-$1.timeout; export PATH TIMEOUT_LOG
		  [ -z "${CL_ENVPT:-}" ] || { PT=$CL_ENVPT; export PT; }
		  . "$T/cl.sh"; [ -n "${CL_NOINIT:-}" ] || probe_timeout_init; cuda_launch_row ) > "$T/cl-$1.out" 2>&1
	}
	clrowrun none ''
	clwant none fail 'does not carry libcuda.so.1 cuda_launch_probe nvptx-compile' "no native CUDA file staged: a fail that names all three, not a skip"
	clrowrun nocompiler 'libcuda.so.1 cuda_launch_probe'
	clwant nocompiler fail 'does not carry nvptx-compile' "the compiler missing: a fail that names it"
	clrowrun noprobe 'libcuda.so.1 nvptx-compile'
	clwant noprobe fail 'does not carry cuda_launch_probe' "the probe missing: a fail that names it"
	clrowrun nolib 'cuda_launch_probe nvptx-compile'
	clwant nolib fail 'does not carry libcuda.so.1' "the library missing: a fail that names it"
	clrowrun badhash 'libcuda.so.1 cuda_launch_probe nvptx-compile'
	printf 'x' >> "$MODS_CL/nvptx-compile"
	( OUT=$T/cl-badhash; rm -f "$OUT/results.jsonl"; MODS=$MODS_CL; KIT=$T/cl-badhash; nvidia_native_tools_testboot_probe_timeout=5
	  . "$T/cl.sh"; probe_timeout_init; cuda_launch_row ) > "$T/cl-badhash.out" 2>&1
	clwant badhash fail 'nvptx-compile is missing or not the hash of' "a staged compiler that is not the hash of the list is a fail"
	# the deadline is validated once, and the row runs the program under the validated value only: a value that timeout(1)
	# reads as "no limit" (0, 00, 0s, 0.0, nan), or that is not a plain number in range, fails the row and the program is
	# not started.  The control: the same stage with a good value starts it (the row has its output file).
	CL_PT=5; clrowrun ptgood 'libcuda.so.1 cuda_launch_probe nvptx-compile'; unset CL_PT
	[ -e "$T/cl-ptgood/cuda-native-launch.out" ] && grep -q -- '^-k 5 5 .*cuda_launch_probe' "$T/cl-ptgood.timeout" && ok "the cuda-native-launch row: with a good deadline (5) the program is started under timeout -k 5 5 (control of the deadline tests)" || no "the cuda-native-launch row: with a good deadline the program was not started: $(cat "$T/cl-ptgood.out" 2> /dev/null)"
	# the range is inclusive: 1 and 86400 are good deadlines and reach timeout(1) as written
	for _v in 1 86400; do
		CL_PT=$_v; clrowrun "ptb$_v" 'libcuda.so.1 cuda_launch_probe nvptx-compile'; unset CL_PT
		[ -e "$T/cl-ptb$_v/cuda-native-launch.out" ] && grep -q -- "^-k 5 $_v .*cuda_launch_probe" "$T/cl-ptb$_v.timeout" && ok "the cuda-native-launch row: a deadline of $_v (an end of the range) is accepted and reaches timeout -k 5 $_v" || no "the cuda-native-launch row: a deadline of $_v was not accepted: $(cat "$T/cl-ptb$_v.timeout" 2> /dev/null)"
	done
	# a PT that is only in the environment (the init never ran) is not a checked deadline: the row fails closed
	CL_ENVPT=0; CL_NOINIT=1; clrowrun ptenv 'libcuda.so.1 cuda_launch_probe nvptx-compile'; unset CL_ENVPT CL_NOINIT
	clwant ptenv fail 'the program is not started' "a deadline that was never checked (PT=0 in the environment, no init) fails the row"
	[ ! -s "$T/cl-ptenv.timeout" ] && ok "the cuda-native-launch row: with an unchecked PT=0 timeout is never called" || no "the cuda-native-launch row: timeout was called with an unchecked PT: $(cat "$T/cl-ptenv.timeout")"
	_clpt=0
	for _v in 0 00 0s 0.0 nan -1 '' 86401 9223372036854775808 18446744073709551617; do
		_clpt=$((_clpt + 1))
		CL_PT=$_v; clrowrun "pt$_clpt" 'libcuda.so.1 cuda_launch_probe nvptx-compile'; unset CL_PT
		case $_v in 00) _pp='has a leading zero' ;; 0 | 86401 | 9223372036854775808 | 18446744073709551617) _pp='is out of range' ;; *) _pp='is not a number' ;; esac
		clwant "pt$_clpt" fail "$_pp.*the program is not started" "a deadline of '$_v' fails the row, for the reason that probe_timeout_init found ($_pp)"
		[ ! -e "$T/cl-pt$_clpt/cuda-native-launch.out" ] && [ ! -s "$T/cl-pt$_clpt.timeout" ] && ok "the cuda-native-launch row: with a deadline of '$_v' the program is not started" || no "the cuda-native-launch row: with a deadline of '$_v' the program was started (no deadline, or a deadline of the shell's reading)"
	done
else
	no "the cuda-native-launch row: the row functions of the rc script could not be read"
fi

# (b2) guard_nvk_stage (make-be.sh -K): a staged NVK build is checked file by file
nvkdir=$T/nvkstage
mknvk() {	# mknvk <dir>: a build of FreeBSD ELF stand-ins and its hash list
	rm -rf "$1"; mkdir -p "$1/lib" "$1/bin"
	cp /bin/sh "$1/lib/libvulkan_nvk_nvrm.so"; cp /bin/sh "$1/lib/libnvrm.so.1"; cp /bin/sh "$1/bin/nvk-nvrm-compute"; cp /bin/sh "$1/bin/nvk-nvrm-probe"
	chmod u+w "$1"/lib/* "$1"/bin/*
	: > "$1/SHA256.txt"
	for _nf in lib/libvulkan_nvk_nvrm.so lib/libnvrm.so.1 bin/nvk-nvrm-compute bin/nvk-nvrm-probe; do
		printf 'SHA256 (%s) = %s\n' "$_nf" "$(sha256 -q "$1/$_nf")" >> "$1/SHA256.txt"
	done
}
mknvk "$nvkdir"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 0 ] && [ "$(printf '%s\n' "$_nl" | grep -c .)" = 4 ] && ok "guard_nvk_stage: a build whose files equal their hashes passes and lists its files" || no "guard_nvk_stage: the good build gave $_ns: $_nl"
mknvk "$nvkdir"; printf 'x' >> "$nvkdir/bin/nvk-nvrm-compute"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'bin/nvk-nvrm-compute differs from the list' && ok "guard_nvk_stage: a file that differs from its hash fails and is named" || no "guard_nvk_stage: the changed file gave $_ns: $_nl"
mknvk "$nvkdir"; rm "$nvkdir/lib/libnvrm.so.1"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'missing .*libnvrm.so.1' && ok "guard_nvk_stage: a listed file that is missing fails" || no "guard_nvk_stage: the missing file gave $_ns: $_nl"
mknvk "$nvkdir"; grep -v 'nvk-nvrm-compute' "$nvkdir/SHA256.txt" > "$nvkdir/x"; mv "$nvkdir/x" "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'does not list bin/nvk-nvrm-compute' && ok "guard_nvk_stage: a list without the compute probe fails" || no "guard_nvk_stage: the short list gave $_ns: $_nl"
mknvk "$nvkdir"; grep -v 'nvk-nvrm-probe' "$nvkdir/SHA256.txt" > "$nvkdir/x"; mv "$nvkdir/x" "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'does not list bin/nvk-nvrm-probe' && ok "guard_nvk_stage: a list without the device probe fails" || no "guard_nvk_stage: the list without the probe gave $_ns: $_nl"
mknvk "$nvkdir"; printf 'SHA256 (../escape) = %s\n' "$(sha256 -q /bin/sh)" >> "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'must be relative and stay inside' && ok "guard_nvk_stage: a path that leaves the build is refused" || no "guard_nvk_stage: the escaping path gave $_ns: $_nl"
mknvk "$nvkdir"; printf 'SHA256 (/etc/passwd) = %s\n' "$(sha256 -q /bin/sh)" >> "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'must be relative' && ok "guard_nvk_stage: an absolute path is refused" || no "guard_nvk_stage: the absolute path gave $_ns: $_nl"
mknvk "$nvkdir"; printf 'SHA256 (lib/short) = abc\n' >> "$nvkdir/SHA256.txt"; : > "$nvkdir/lib/short"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'no single full sha256' && ok "guard_nvk_stage: a hash that is not 64 hex digits is refused" || no "guard_nvk_stage: the short hash gave $_ns: $_nl"
mknvk "$nvkdir"; printf '#!/bin/sh\n' > "$nvkdir/lib/libnvrm.so.1"; printf 'x\n' > "$nvkdir/lib/libnvrm.so.1"
sed "s|^SHA256 (lib/libnvrm.so.1) = .*|SHA256 (lib/libnvrm.so.1) = $(sha256 -q "$nvkdir/lib/libnvrm.so.1")|" "$nvkdir/SHA256.txt" > "$nvkdir/x"; mv "$nvkdir/x" "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'neither an ELF nor a #! script\|not an ELF' && ok "guard_nvk_stage: a file that is not an ELF is refused" || no "guard_nvk_stage: the text file gave $_ns: $_nl"
# a name with a glob character is read as it is, never expanded against the working directory
mknvk "$nvkdir"; printf 'SHA256 (*) = %s\n' "$(sha256 -q /bin/sh)" >> "$nvkdir/SHA256.txt"
_nl=$(cd "$T" && guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'missing .*/\*$' && ok "guard_nvk_stage: a glob character in a name is read as it is (the file named * is missing)" || no "guard_nvk_stage: the glob name gave $_ns: $_nl"
# a listed file that is a symbolic link out of the build, and a listed file under a directory that is one
mknvk "$nvkdir"; rm "$nvkdir/lib/libnvrm.so.1"; ln -s /bin/sh "$nvkdir/lib/libnvrm.so.1"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'outside the build' && ok "guard_nvk_stage: a file that is a symbolic link out of the build is refused" || no "guard_nvk_stage: the linked file gave $_ns: $_nl"
mknvk "$nvkdir"; mkdir -p "$T/nvkoutside"; cp /bin/sh "$T/nvkoutside/extra"; ln -s "$T/nvkoutside" "$nvkdir/link"
printf 'SHA256 (link/extra) = %s\n' "$(sha256 -q "$T/nvkoutside/extra")" >> "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q 'outside the build' && ok "guard_nvk_stage: a path under a directory that is a symbolic link out of the build is refused" || no "guard_nvk_stage: the linked directory gave $_ns: $_nl"
mknvk "$nvkdir"; : > "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && ok "guard_nvk_stage: an empty hash list fails" || no "guard_nvk_stage: the empty list gave $_ns: $_nl"
rm -rf "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 2 ] && ok "guard_nvk_stage: no hash list is an error" || no "guard_nvk_stage: no list gave $_ns: $_nl"
mknvk "$nvkdir"; cp "$T/echo-linux" "$nvkdir/lib/libnvrm.so.1"; chmod u+w "$nvkdir/lib/libnvrm.so.1"
sed "s|^SHA256 (lib/libnvrm.so.1) = .*|SHA256 (lib/libnvrm.so.1) = $(sha256 -q "$nvkdir/lib/libnvrm.so.1")|" "$nvkdir/SHA256.txt" > "$nvkdir/x"; mv "$nvkdir/x" "$nvkdir/SHA256.txt"
_nl=$(guard_nvk_stage "$nvkdir"); _ns=$?
[ "$_ns" = 1 ] && printf '%s' "$_nl" | grep -q "brand 'Linux'" && ok "guard_nvk_stage: a Linux-branded file is refused" || no "guard_nvk_stage: the Linux file gave $_ns: $_nl"

# (d4) the NVK row of the rc one-shot (Track #2379): the row function itself, driven with a fixture of results.txt
sed -n '/^row()/,/^}/p; /^nvk_vulkan_row()/,/^}/p' "$KIT/nvidia_native_tools_testboot" > "$T/nvk.sh"
if [ -s "$T/nvk.sh" ]; then
	nvkcase() {	# nvkcase <lines of results.txt>
		rm -rf "$T/nvk"; mkdir -p "$T/nvk/nvrm-info"
		printf '%s\n' "$1" > "$T/nvk/nvrm-info/results.txt"
		OUT=$T/nvk
		( . "$T/nvk.sh"; nvk_vulkan_row ) > "$T/nvk.out" 2>&1
	}
	nvksummary() {
		rm -rf "$T/nvkrun"; mkdir -p "$T/nvkrun"
		mkrun "$T/nvkrun" pass
		grep -v '"row":"nvk-nvrm-vulkan"' "$T/nvkrun/results.jsonl" > "$T/nvkrun/x"
		cat "$T/nvk/results.jsonl" >> "$T/nvkrun/x"
		mv "$T/nvkrun/x" "$T/nvkrun/results.jsonl"
		$SUMM "$T/nvkrun" > "$T/nvkrun.out" 2>&1
	}
	nvkcase 'PASS nvk: vulkaninfo --summary lists NVIDIA GeForce RTX 5060 Ti (NVK GB206)
PASS nvk: the device probe made a device
PASS nvk: the compute dispatch wrote the buffer (23 steps)'
	nvksummary
	_ns=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan status); _nd=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan detail)
	if [ "$_ns" = pass ] && printf '%s' "$_nd" | grep -q 'compute dispatch wrote the buffer'; then ok "the NVK row: vulkaninfo and the dispatch passed is a pass and the detail holds both"
	else no "the NVK row: the pass fixture gave $_ns: $_nd"; fi
	nvkcase 'PASS nvk: vulkaninfo --summary lists NVIDIA GeForce RTX 5060 Ti (NVK GB206)
FAIL nvk: the compute dispatch exited 1: step vkQueueSubmit returned VK_ERROR_DEVICE_LOST (-4): the submit failed (GPFIFO ring, channel or sync) driver log: MESA: error: nvk-nvrm: GPFIFO submit: the channel is dead (channel_lost);'
	nvksummary
	_ns=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan status); _nd=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan detail)
	if [ "$_ns" = fail ] && printf '%s' "$_nd" | grep -q 'step vkQueueSubmit returned VK_ERROR_DEVICE_LOST' && printf '%s' "$_nd" | grep -q 'channel_lost'; then ok "the NVK row: a failed dispatch is a fail and the detail holds the step, the VkResult and the driver log"
	else no "the NVK row: the fail fixture gave $_ns: $_nd"; fi
	nvkcase 'FAIL nvk: vulkaninfo --summary exited 255: MESA: error: nvk-nvrm: cannot open an RM client: the RM refused the call (rm_refused);'
	nvksummary
	_ns=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan status); _nd=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan detail)
	if [ "$_ns" = fail ] && printf '%s' "$_nd" | grep -q 'cannot open an RM client'; then ok "the NVK row: a vulkaninfo that failed is a fail with the driver's reason"
	else no "the NVK row: the vulkaninfo fixture gave $_ns: $_nd"; fi
	# the dispatch and vulkaninfo passed but the device probe did not report: not a pass (the row needs all three)
	nvkcase 'PASS nvk: vulkaninfo --summary lists NVIDIA GeForce RTX 5060 Ti (NVK GB206)
PASS nvk: the compute dispatch wrote the buffer (23 steps)'
	nvksummary
	_ns=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan status)
	[ "$_ns" = fail ] && ok "the NVK row: without the device probe's PASS line the row is a fail" || no "the NVK row: no device probe line gave $_ns"
	# a PASS of one step and nothing for the other: not a pass
	nvkcase 'PASS nvk: vulkaninfo --summary lists NVIDIA GeForce RTX 5060 Ti (NVK GB206)'
	nvksummary
	_ns=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan status)
	[ "$_ns" = fail ] && ok "the NVK row: a run that reports only one of the two steps is a fail" || no "the NVK row: the half run gave $_ns"
	nvkcase 'INFO nvk not run: BOOT_NVK_DIR is not set (no NVK build staged)'
	nvksummary
	_ns=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan status)
	[ "$_ns" = not-available ] && ok "the NVK row: no staged build is not-available (the run reads incomplete, never pass)" || no "the NVK row: no staged build gave $_ns"
	# nothing at all from boot_nvrm_info.sh: a fail
	rm -rf "$T/nvk"; mkdir -p "$T/nvk/nvrm-info"; OUT=$T/nvk
	( . "$T/nvk.sh"; nvk_vulkan_row ) > "$T/nvk.out" 2>&1
	nvksummary
	_ns=$(rowf "$T/nvkrun/summary.json" nvk-nvrm-vulkan status)
	[ "$_ns" = fail ] && ok "the NVK row: no results.txt is a fail" || no "the NVK row: no results.txt gave $_ns"
else
	no "the NVK row: the row function of the rc script could not be read"
fi

