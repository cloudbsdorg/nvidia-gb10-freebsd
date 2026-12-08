#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libnvrm_test.sh, part 7 of 13: testboot proof script
# Sourced by libnvrm_test.sh; not a program of its own.
#

# ---- the test-boot proof script ------------------------------------------------
sh -n "$T/boot_nvrm_info.sh"; rc=$?
expect_rc "boot_nvrm_info.sh parses" $rc 0
# the memory probe of the boot kit, built against the library under test and
# run on the fake software GPU (on the test boot it runs on the driver)
cc -I"$L/include" -std=gnu11 -Wall -Wextra -Werror -o "$W/mem_probe" "$T/mem_probe.c" -L"$O/lib" -lnvrm -lthr >"$W/cc-probe.log" 2>&1
rc=$?
expect_rc "mem_probe builds against libnvrm (-Werror)" $rc 0
NVRM_BACKEND=fake NVRM_FAKE_PROFILE=discrete,unified "$W/mem_probe" >"$W/probe.out" 2>&1
rc=$?
expect_rc "mem_probe passes every step on two fake GPUs" $rc 0
_missing=
for g in 0 1; do for s in client_open vaspace va_reserve alloc_vram vram_info alloc_sysmem map_gpu_vram map_cpu_vram rw_vram map_gpu_sysmem map_cpu_sysmem rw_sysmem export second_client import read_import va_release nothing_left no_refused_release; do
	grep -q "^PASS gpu $g ([^)]*) $s: " "$W/probe.out" || _missing="$_missing gpu$g:$s"
done; done
[ -z "$_missing" ] && ! grep -q '^FAIL' "$W/probe.out"; rc=$?
expect_rc "mem_probe reports every step on each GPU as PASS${_missing:+ (missing:$_missing)}" $rc 0
[ $rc -eq 0 ] || sed -n 1,40p "$W/probe.out"
NVRM_BACKEND=fake NVRM_FAKE_FAIL=nogpu "$W/mem_probe" >"$W/probe-nogpu.out" 2>&1
rc=$?
if [ $rc -eq 101 ] && grep -q '^FAIL enumerate: no GPU' "$W/probe-nogpu.out"; then ok "mem_probe plant: no GPU is a FAIL (rc 101), never a pass"; else bad "mem_probe plant: no GPU gave rc=$rc"; fi

# the channel probe of the boot kit, built against the library under test and
# run on the fake software GPU (on the test boot it runs on the driver).  The
# RM backend of main has no channel backend yet, so this is the only place
# where the channel calls are exercised: the probe itself is the proof on the
# card.
cc -I"$L/include" -std=gnu11 -Wall -Wextra -Werror -o "$W/chan_probe" "$T/chan_probe.c" -L"$O/lib" -lnvrm -lthr >"$W/cc-chan.log" 2>&1
rc=$?
expect_rc "chan_probe builds against libnvrm (-Werror)" $rc 0
NVRM_BACKEND=fake NVRM_FAKE_PROFILE=discrete,unified "$W/chan_probe" >"$W/chan.out" 2>&1
rc=$?
expect_rc "chan_probe passes every step on two fake GPUs" $rc 0
_missing=
for g in 0 1; do for s in create release latency stress isolation cleanup; do
	grep -q "^PASS gpu $g ([^)]*) $s: " "$W/chan.out" || _missing="$_missing gpu$g:$s"
done; done
[ -z "$_missing" ] && ! grep -q '^FAIL' "$W/chan.out"; rc=$?
expect_rc "chan_probe reports every step on each GPU as PASS${_missing:+ (missing:$_missing)}" $rc 0
[ $rc -eq 0 ] || sed -n 1,40p "$W/chan.out"
grep -q '^INFO gpu 0 .* latency_ns: p50 .* ns, p99 .* ns, max .* ns' "$W/chan.out"; rc=$?
expect_rc "chan_probe reports the latency percentiles" $rc 0
# The probe asks for the channel's info: the structure it passes must be
# zeroed first, or the library refuses the size it finds there.
grep -q '^INFO gpu 0 .* chan_info: cls_gpfifo ' "$W/chan.out"; rc=$?
expect_rc "chan_probe reads the channel info (the structure is zeroed first)" $rc 0
grep -q '^PASS gpu 0 .* isolation: the second channel died' "$W/chan.out"; rc=$?
expect_rc "chan_probe kills the channel of the bad push" $rc 0
NVRM_BACKEND=fake NVRM_FAKE_FAIL=nogpu "$W/chan_probe" >"$W/chan-nogpu.out" 2>&1
rc=$?
if [ $rc -eq 101 ] && grep -q '^FAIL enumerate: no GPU' "$W/chan-nogpu.out"; then ok "chan_probe plant: no GPU is a FAIL (rc 101), never a pass"; else bad "chan_probe plant: no GPU gave rc=$rc"; fi
# The reason of a refused create must survive the diagnostic call: the probe
# prints the parameters the RM was given, and that call clears the client's
# message.  With the create refused, the probe must still report the reason
# of the refusal, not the message of the diagnostic call.
NVRM_BACKEND=fake NVRM_FAKE_FAIL=chancreate "$W/chan_probe" >"$W/chan-refused.out" 2>&1
rc=$?
if grep -q '^FAIL gpu 0 .* create: fake backend: the channel create failed (injected)' "$W/chan-refused.out"; then
	ok "chan_probe: the reason of a refused create survives the diagnostic call"
else
	bad "chan_probe: the reason of a refused create was lost: $(grep -m1 '^FAIL gpu 0 .* create' "$W/chan-refused.out")"
fi
# A failed wait names what it waited for (never an empty reason), and one
# failed wait does not stop the run: the stress and isolation steps still run.
NVRM_BACKEND=fake NVRM_FAKE_FAIL=stall BOOT_CHAN_WAIT_NS=100000000 "$W/chan_probe" >"$W/chan-stall.out" 2>&1
rc=$?
if grep -q '^FAIL gpu 0 .* latency: 1 of [0-9]* waits failed: submission [0-9]*: the wait failed (.*progress semaphore 0x[0-9a-f]* holds [0-9]*, the point waited for is [0-9]*.*gp_get [0-9]* gp_put [0-9]*' "$W/chan-stall.out"; then
	ok "chan_probe: a failed wait names the semaphore, the point, the value seen and the ring"
else
	bad "chan_probe: the failed wait has no full reason: $(grep -m1 'latency:' "$W/chan-stall.out")"
fi
if grep -q ' stress: ' "$W/chan-stall.out" && ! grep -q 'stress: not reached' "$W/chan-stall.out" && grep -q ' isolation: ' "$W/chan-stall.out" && ! grep -q 'isolation: not reached' "$W/chan-stall.out"; then
	ok "chan_probe: a failed latency wait still runs the stress and isolation steps"
else
	bad "chan_probe: the run stopped after the failed wait: $(grep -E 'stress|isolation' "$W/chan-stall.out")"
fi
if [ $rc -ne 0 ]; then ok "chan_probe: a failed wait still makes the probe exit non-zero"; else bad "chan_probe: a failed wait left the probe exit status 0"; fi
NVRM_BACKEND=fake NVRM_FAKE_PROFILE=discrete,unified "$W/chan_probe" --json >"$W/chan.json" 2>&1
rc=$?
expect_rc "chan_probe --json prints one document" $rc 0
python3 -I "$T/schema_validate.py" "$T/schema/chan-probe-1.schema.json" "$W/chan.json" >"$W/chan-schema.log" 2>&1
rc=$?
expect_rc "chan_probe --json validates against the schema" $rc 0
[ $rc -eq 0 ] || sed -n 1,20p "$W/chan-schema.log"
_gpus=$(python3 -I -c 'import json,sys; print(len(json.load(open(sys.argv[1]))["gpus"]))' "$W/chan.json" 2>/dev/null)
[ "$_gpus" = 2 ]; rc=$?
expect_rc "chan_probe --json holds one entry per GPU" $rc 0
# the launch probe of the boot kit, built against the library under test and run on the
# fake software GPU (on the test boot it runs on the driver): a kernel launched
# through the compute calls, its word read back
cc -I"$L/include" -std=gnu11 -Wall -Wextra -Werror -o "$W/launch_probe" "$T/launch_probe.c" -L"$O/lib" -lnvrm -lthr >"$W/cc-launch.log" 2>&1
rc=$?
expect_rc "launch_probe builds against libnvrm (-Werror)" $rc 0
NVRM_BACKEND=fake NVRM_FAKE_PROFILE=discrete,unified "$W/launch_probe" >"$W/launch.out" 2>&1
rc=$?
expect_rc "launch_probe passes every step on two fake GPUs" $rc 0
_missing=
for g in 0 1; do for s in create launch_sys launch_vid grid repeat bad cleanup; do
	grep -q "^PASS gpu $g ([^)]*) $s: " "$W/launch.out" || _missing="$_missing gpu$g:$s"
done; done
[ -z "$_missing" ] && ! grep -q '^FAIL' "$W/launch.out"; rc=$?
expect_rc "launch_probe reports every step on each GPU as PASS${_missing:+ (missing:$_missing)}" $rc 0
[ $rc -eq 0 ] || sed -n 1,40p "$W/launch.out"
grep -q '^INFO gpu 0 .* latency_ns: p50 .* ns, p99 .* ns, max .* ns' "$W/launch.out"; rc=$?
expect_rc "launch_probe reports the latency percentiles" $rc 0
grep -q '^INFO gpu 0 .* compute_info: class 0x[0-9a-f]* ([0-9]*) on subchannel 1, QMD 5.0 of 384 bytes' "$W/launch.out" && grep -q '^INFO gpu 0 .* qmd: code 0x[0-9a-f]*, constants at 0x[0-9a-f]* (slot 0), nonzero dwords' "$W/launch.out"; rc=$?
expect_rc "launch_probe tells the class, the QMD and its words" $rc 0
grep -q '^PASS gpu 0 .* bad: the channel of the launch at the unmapped 0x[0-9a-f]* died' "$W/launch.out"; rc=$?
expect_rc "launch_probe kills the channel of the bad launch and the other keeps launching" $rc 0
NVRM_BACKEND=fake NVRM_FAKE_FAIL=nogpu "$W/launch_probe" >"$W/launch-nogpu.out" 2>&1
rc=$?
if [ $rc -eq 101 ] && grep -q '^FAIL enumerate: no GPU' "$W/launch-nogpu.out"; then ok "launch_probe plant: no GPU is a FAIL (rc 101), never a pass"; else bad "launch_probe plant: no GPU gave rc=$rc"; fi
NVRM_BACKEND=fake NVRM_FAKE_FAIL=chancreate "$W/launch_probe" >"$W/launch-refused.out" 2>&1
rc=$?
if [ $rc -ne 0 ] && grep -q '^FAIL gpu 0 .* create: the compute queue: fake backend: the channel create failed (injected)' "$W/launch-refused.out" && grep -q '^FAIL gpu 0 .* launch_sys: not reached' "$W/launch-refused.out"; then
	ok "launch_probe: a refused create says why and the steps after it are not reached"
else
	bad "launch_probe: the refused create gave rc=$rc: $(grep -m2 '^FAIL gpu 0' "$W/launch-refused.out")"
fi
# a GPU that never finishes the work: the wait fails and says what it waited for, the
# state of the channel and where the QMD is; the probe exits non-zero and goes on
NVRM_BACKEND=fake NVRM_FAKE_FAIL=stall BOOT_LAUNCH_WAIT_NS=100000000 BOOT_LAUNCH_REPEAT=3 "$W/launch_probe" >"$W/launch-stall.out" 2>&1
rc=$?
if [ $rc -ne 0 ] && grep -q '^FAIL gpu 0 .* launch_vid: the wait for the launch failed (code [0-9]*: .*); state alive, error 0, gp_get [0-9]*, gp_put [0-9]*, submitted [0-9]*, completed [0-9]*' "$W/launch-stall.out"; then
	ok "launch_probe: a failed wait names the code, the queue's message and the channel's state"
else
	bad "launch_probe: the failed wait has no full reason (rc=$rc): $(grep -m1 'launch_vid' "$W/launch-stall.out")"
fi
grep -q ' cleanup: ' "$W/launch-stall.out" && ! grep -q 'cleanup: not reached' "$W/launch-stall.out"; rc=$?
expect_rc "launch_probe: a failed launch still runs the cleanup" $rc 0
BOOT_LAUNCH_REPEAT=7 NVRM_BACKEND=fake NVRM_FAKE_PROFILE=discrete "$W/launch_probe" >"$W/launch-r7.out" 2>&1
grep -q '^PASS gpu 0 .* repeat: 7 launches in a row' "$W/launch-r7.out"; rc=$?
expect_rc "launch_probe: BOOT_LAUNCH_REPEAT sets the number of launches" $rc 0
BOOT_LAUNCH_STEP_NS=1 NVRM_BACKEND=fake NVRM_FAKE_PROFILE=discrete "$W/launch_probe" >"$W/launch-step.out" 2>&1
rc=$?
if [ $rc -ne 0 ] && grep -q '^FAIL gpu 0 .* repeat: the step deadline of 1 ns passed after [0-9]* of [0-9]* launches' "$W/launch-step.out"; then ok "launch_probe: the step deadline stops the repeat and says how far it got"; else bad "launch_probe: the step deadline did not stop the repeat (rc=$rc)"; fi
"$W/launch_probe" --nonsense >"$W/launch-usage.out" 2>&1
rc=$?
expect_rc "launch_probe: an unknown argument is a usage error (rc 2)" $rc 2
NVRM_BACKEND=fake NVRM_FAKE_PROFILE=discrete,unified "$W/launch_probe" --json >"$W/launch.json" 2>&1
rc=$?
expect_rc "launch_probe --json prints one document" $rc 0
python3 -I "$T/schema_validate.py" "$T/schema/launch-probe-1.schema.json" "$W/launch.json" >"$W/launch-schema.log" 2>&1
rc=$?
expect_rc "launch_probe --json validates against the schema" $rc 0
[ $rc -eq 0 ] || sed -n 1,20p "$W/launch-schema.log"
_gpus=$(python3 -I -c 'import json,sys; print(len(json.load(open(sys.argv[1]))["gpus"]))' "$W/launch.json" 2>/dev/null)
[ "$_gpus" = 2 ]; rc=$?
expect_rc "launch_probe --json holds one entry per GPU" $rc 0
# more GPUs than the old fixed limit of 16: every one is probed and reported
_many=discrete; _k=1; while [ $_k -lt 20 ]; do _many="$_many,discrete"; _k=$((_k + 1)); done
BOOT_LAUNCH_REPEAT=2 NVRM_BACKEND=fake NVRM_FAKE_PROFILE=$_many "$W/launch_probe" --json >"$W/launch-many.json" 2>&1
rc=$?
_gpus=$(python3 -I -c 'import json,sys; print(len(json.load(open(sys.argv[1]))["gpus"]))' "$W/launch-many.json" 2>/dev/null)
[ $rc -eq 0 ] && [ "$_gpus" = 20 ]; rc=$?
expect_rc "launch_probe --json reports all 20 GPUs (no limit of 16)" $rc 0
# a probe with room for fewer GPUs than there are says so and fails
cc -I"$L/include" -std=gnu11 -Wall -Wextra -Werror -DMAX_GPUS=2 -o "$W/launch_probe_max2" "$T/launch_probe.c" -L"$O/lib" -lnvrm -lthr >"$W/cc-launch-max2.log" 2>&1
rc=$?
expect_rc "launch_probe builds with room for two GPUs" $rc 0
BOOT_LAUNCH_REPEAT=2 NVRM_BACKEND=fake NVRM_FAKE_PROFILE=discrete,discrete,discrete "$W/launch_probe_max2" >"$W/launch-max2.out" 2>&1
rc=$?
if [ $rc -ne 0 ] && grep -q '^FAIL probe: 3 GPUs enumerated, 2 probed: the other 1 were not covered' "$W/launch-max2.out"; then ok "launch_probe: GPUs beyond its room are a FAIL naming the count, never a quiet pass"; else bad "launch_probe: the truncation was silent or passed (rc=$rc)"; fi
mkdir -p "$W/bootm"
BOOT_MEM_PROBE="$W/mem_probe" BOOT_CHAN_PROBE="$W/chan_probe" BOOT_LAUNCH_PROBE="$W/launch_probe" NVRM_FAKE_PROFILE=discrete BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/bootm" "$INFO" "$SCHEMA" >/dev/null 2>&1
grep -q '^PASS mem_probe: every memory step passed on every GPU' "$W/bootm/results.txt" && grep -q '^PASS gpu 0 .* nothing_left' "$W/bootm/results.txt" && [ -s "$W/bootm/mem_probe.txt" ]; rc=$?
expect_rc "boot script: runs the memory probe and records its rows" $rc 0
grep -q '^PASS chan_probe: every channel step passed on every GPU' "$W/bootm/results.txt" && grep -q '^PASS gpu 0 .* isolation:' "$W/bootm/results.txt" && [ -s "$W/bootm/chan_probe.txt" ]; rc=$?
expect_rc "boot script: runs the channel probe and records its rows" $rc 0
# NVK step of the boot script (Track #2379): stand-ins for the staged build, the
# loader's vulkaninfo and the compute probe; every outcome has its row and its reason.
mkdir -p "$W/nvkstub/lib" "$W/nvkstub/bin"
: >"$W/nvkstub/lib/libvulkan_nvk_nvrm.so"
: >"$W/nvkstub/lib/libnvrm.so.1"
cat >"$W/nvkstub/vulkaninfo" <<'STUB'
#!/bin/sh
case "$NVKSTUB_VI" in
ok) printf 'GPU0:\n\tdeviceName         = NVIDIA Stub (NVK GB206)\n\tdriverName         = NVK (CloudBSD, libnvrm)\n'; exit 0 ;;
nonvk) printf 'GPU0:\n\tdeviceName         = llvmpipe\n\tdriverName         = llvmpipe\n'; exit 0 ;;
*) echo 'MESA: error: nvk-nvrm: cannot open an RM client: the RM refused the call (rm_refused)' >&2; echo 'ERROR at vulkaninfo.h:1909:vkCreateDevice failed with ERROR_INITIALIZATION_FAILED'; exit 255 ;;
esac
STUB
cat >"$W/nvkstub/bin/nvk-nvrm-compute" <<'STUB'
#!/bin/sh
[ "$NVKSTUB_CP" = empty ] && exit 0
echo '{"schema":"nvk-nvrm-compute/1","step":"vkCreateDevice","result":"VK_SUCCESS","code":0,"reason":""}'
case "$NVKSTUB_CP" in
ok) echo '{"schema":"nvk-nvrm-compute/1","step":"vkWaitForFences","result":"VK_SUCCESS","code":0,"reason":""}'; exit 0 ;;
empty) exit 0 ;;
mismatch) echo '{"schema":"nvk-nvrm-compute/1","mismatch":3,"got":0,"want":16}'; exit 0 ;;
wrong) echo '{"schema":"nvk-nvrm-compute/1","step":"verify","result":"VK_ERROR_UNKNOWN","code":-13,"reason":"the buffer does not hold 3 * i + 7"}'; echo '{"schema":"nvk-nvrm-compute/1","mismatch":0,"got":4008636142,"want":7}'; exit 3 ;;
*) echo '{"schema":"nvk-nvrm-compute/1","step":"vkQueueSubmit","result":"VK_ERROR_DEVICE_LOST","code":-4,"reason":"the submit failed (GPFIFO ring, channel or sync)"}'; echo 'MESA: error: nvk-nvrm: GPFIFO submit: the channel is dead (channel_lost)' >&2; exit 1 ;;
esac
STUB
cat >"$W/nvkstub/bin/nvk-nvrm-probe" <<'STUB'
#!/bin/sh
case "$NVKSTUB_PR" in
none) echo '{"schema":"nvk-nvrm-probe/1","driverID":"VK_DRIVER_ID_MESA_NVK"}'; exit 0 ;;
fail) echo '{"schema":"nvk-nvrm-probe/1","createDevice":"VK_ERROR_FEATURE_NOT_PRESENT"}'; exit 1 ;;
*) echo '{"schema":"nvk-nvrm-probe/1","driverID":"VK_DRIVER_ID_MESA_NVK","createDevice":"VK_SUCCESS"}'; exit 0 ;;
esac
STUB
chmod 0755 "$W/nvkstub/vulkaninfo" "$W/nvkstub/bin/nvk-nvrm-compute" "$W/nvkstub/bin/nvk-nvrm-probe"
nvkboot() {	# nvkboot DIR VI CP: the boot script with the stand-ins, rows in DIR/results.txt (NVKSTUB_PR: the device probe's mode)
	mkdir -p "$1"
	NVKSTUB_PR=${NVKSTUB_PR:-ok} NVKSTUB_VI=$2 NVKSTUB_CP=$3 BOOT_NVK_DIR="$W/nvkstub" BOOT_NVK_VULKANINFO="$W/nvkstub/vulkaninfo" \
	    BOOT_MEM_PROBE="$W/mem_probe" BOOT_CHAN_PROBE="$W/chan_probe" NVRM_FAKE_PROFILE=discrete BOOT_ALLOW_FAKE=1 \
	    NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$1" "$INFO" "$SCHEMA" >/dev/null 2>&1
}
nvkboot "$W/nvk-ok" ok ok
grep -q '^PASS nvk: vulkaninfo --summary lists NVIDIA Stub (NVK GB206)' "$W/nvk-ok/results.txt" && grep -q '^PASS nvk: the compute dispatch wrote the buffer' "$W/nvk-ok/results.txt" && ! grep -q '^FAIL nvk' "$W/nvk-ok/results.txt"; rc=$?
expect_rc "boot script NVK step: a working stand-in passes both rows" $rc 0
grep -q '^PASS nvk: the device probe made a device' "$W/nvk-ok/results.txt"; rc=$?
expect_rc "boot script NVK step: the device probe is run and its device is a PASS row" $rc 0
nvkboot "$W/nvk-empty" ok empty
grep -q '^FAIL nvk: the compute dispatch exited 0 but its output does not show the buffer written (0 steps passed' "$W/nvk-empty/results.txt" && ! grep -q '^PASS nvk: the compute dispatch' "$W/nvk-empty/results.txt"; rc=$?
expect_rc "boot script NVK step: a dispatch that exits 0 and prints nothing is not a pass" $rc 0
nvkboot "$W/nvk-mismatch" ok mismatch
grep -q '^FAIL nvk: the compute dispatch exited 0 but its output does not show the buffer written (1 steps passed, 0 failed, 1 mismatches)' "$W/nvk-mismatch/results.txt" && ! grep -q '^PASS nvk: the compute dispatch' "$W/nvk-mismatch/results.txt"; rc=$?
expect_rc "boot script NVK step: a dispatch that exits 0 with a mismatch is not a pass" $rc 0
NVKSTUB_PR=none nvkboot "$W/nvk-noprobe-dev" ok ok
grep -q '^FAIL nvk: the device probe exited 0:' "$W/nvk-noprobe-dev/results.txt" && ! grep -q '^PASS nvk: the device probe' "$W/nvk-noprobe-dev/results.txt"; rc=$?
expect_rc "boot script NVK step: a device probe that reports no device is a FAIL row" $rc 0
NVKSTUB_PR=fail nvkboot "$W/nvk-probefail" ok ok
grep -q '^FAIL nvk: the device probe exited 1: "createDevice":"VK_ERROR_FEATURE_NOT_PRESENT"' "$W/nvk-probefail/results.txt"; rc=$?
expect_rc "boot script NVK step: a failing device probe names its VkResult" $rc 0
mv "$W/nvkstub/bin/nvk-nvrm-probe" "$W/nvkstub/bin/nvk-nvrm-probe.away"
nvkboot "$W/nvk-noprobe" ok ok
mv "$W/nvkstub/bin/nvk-nvrm-probe.away" "$W/nvkstub/bin/nvk-nvrm-probe"
grep -q '^FAIL nvk: the staged build .* lacks: bin/nvk-nvrm-probe' "$W/nvk-noprobe/results.txt" && ! grep -q '^PASS nvk' "$W/nvk-noprobe/results.txt"; rc=$?
expect_rc "boot script NVK step: a staged build without the device probe fails and passes no row" $rc 0
# a directory name with a blank and an assignment in it stays one value of the one variable
mkdir -p "$W/nvk sp LD_PRELOAD=/nonexistent/evil.so"
cp -R "$W/nvkstub/." "$W/nvk sp LD_PRELOAD=/nonexistent/evil.so/"
mkdir -p "$W/nvk-sp"
NVKSTUB_VI=ok NVKSTUB_CP=ok BOOT_NVK_DIR="$W/nvk sp LD_PRELOAD=/nonexistent/evil.so" BOOT_NVK_VULKANINFO="$W/nvkstub/vulkaninfo" \
    BOOT_MEM_PROBE="$W/mem_probe" BOOT_CHAN_PROBE="$W/chan_probe" NVRM_FAKE_PROFILE=discrete BOOT_ALLOW_FAKE=1 \
    NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/nvk-sp" "$INFO" "$SCHEMA" >/dev/null 2>&1
grep -q '^PASS nvk: the compute dispatch wrote the buffer' "$W/nvk-sp/results.txt" && ! grep -q 'LD_PRELOAD' "$W/nvk-sp/nvk_compute.err" 2>/dev/null; rc=$?
expect_rc "boot script NVK step: a staged directory with a blank and an assignment in its name is one path, not an environment" $rc 0
# a probe whose --json run fails while the normal run passes is a FAIL, never the PASS summary
cat >"$W/jsonfail.sh" <<'STUB'
#!/bin/sh
case "$1" in --json) exit 1 ;; *) echo 'PASS gpu 0 (stub) step: ok'; exit 0 ;; esac
STUB
chmod 0755 "$W/jsonfail.sh"
for _jp in LAUNCH CHAN; do
	mkdir -p "$W/bootjf-$_jp"
	env "BOOT_${_jp}_PROBE=$W/jsonfail.sh" BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/bootjf-$_jp" "$INFO" "$SCHEMA" >/dev/null 2>&1
	_lbl=$(printf '%s' "$_jp" | tr 'A-Z' 'a-z')
	grep -q "^FAIL ${_lbl}_probe --json exited 1" "$W/bootjf-$_jp/results.txt" && ! grep -q "^PASS ${_lbl}_probe: every" "$W/bootjf-$_jp/results.txt"; rc=$?
	expect_rc "boot script: a ${_lbl}_probe whose --json run fails is a FAIL and the PASS summary is not written" $rc 0
done
nvkboot "$W/nvk-bad" bad lost
grep -q '^FAIL nvk: vulkaninfo --summary exited 255: .*cannot open an RM client: the RM refused the call' "$W/nvk-bad/results.txt"; rc=$?
expect_rc "boot script NVK step: a vulkaninfo that fails gives its exit status and the driver's reason" $rc 0
grep -q '^FAIL nvk: the compute dispatch exited 1: step vkQueueSubmit returned VK_ERROR_DEVICE_LOST (-4): the submit failed (GPFIFO ring, channel or sync) driver log: MESA: error: nvk-nvrm: GPFIFO submit: the channel is dead' "$W/nvk-bad/results.txt"; rc=$?
expect_rc "boot script NVK step: a failed dispatch names the step, the VkResult, the reason and the driver log" $rc 0
nvkboot "$W/nvk-nonvk" nonvk wrong
grep -q '^FAIL nvk: vulkaninfo --summary ran but lists no NVK device: .*llvmpipe' "$W/nvk-nonvk/results.txt"; rc=$?
expect_rc "boot script NVK step: another driver's device is not an NVK pass" $rc 0
grep -q '^FAIL nvk: the compute dispatch exited 3: step verify returned VK_ERROR_UNKNOWN (-13): the buffer does not hold 3 \* i + 7 {"schema":"nvk-nvrm-compute/1","mismatch":0' "$W/nvk-nonvk/results.txt"; rc=$?
expect_rc "boot script NVK step: a wrong buffer is a fail with the first mismatches" $rc 0
mkdir -p "$W/nvk-miss"
BOOT_NVK_DIR="$W/nvk-empty-dir" BOOT_MEM_PROBE="$W/mem_probe" BOOT_CHAN_PROBE="$W/chan_probe" NVRM_FAKE_PROFILE=discrete BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/nvk-miss" "$INFO" "$SCHEMA" >/dev/null 2>&1
grep -q '^FAIL nvk: the staged build .* lacks: lib/libvulkan_nvk_nvrm.so lib/libnvrm.so.1 bin/nvk-nvrm-compute bin/nvk-nvrm-probe (restage it' "$W/nvk-miss/results.txt"; rc=$?
expect_rc "boot script NVK step: a staged build with missing files is a fail naming them" $rc 0
grep -q '^INFO nvk not run: BOOT_NVK_DIR is not set' "$W/bootm/results.txt" && ! grep -q '^FAIL nvk' "$W/bootm/results.txt"; rc=$?
expect_rc "boot script NVK step: without a staged build the run says so and does not fail" $rc 0
python3 -I "$T/schema_validate.py" "$T/schema/chan-probe-1.schema.json" "$W/bootm/chan_probe.json" >"$W/bootm-chan-schema.log" 2>&1
rc=$?
expect_rc "boot script: the JSON document of the channel probe validates against the schema" $rc 0
grep -q '^PASS launch_probe: every launch step passed on every GPU' "$W/bootm/results.txt" && grep -q '^PASS gpu 0 .* launch_sys:' "$W/bootm/results.txt" && [ -s "$W/bootm/launch_probe.txt" ]; rc=$?
expect_rc "boot script: runs the launch probe and records its rows" $rc 0
python3 -I "$T/schema_validate.py" "$T/schema/launch-probe-1.schema.json" "$W/bootm/launch_probe.json" >"$W/bootm-launch-schema.log" 2>&1
rc=$?
expect_rc "boot script: the JSON document of the launch probe validates against the schema" $rc 0
mkdir -p "$W/boot"
BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/boot" "$INFO" "$SCHEMA" >/dev/null 2>&1
rc=$?
# against the fake backend and without the driver it must report the missing
# driver (FAIL lines) while still running every nvrm-info mode and the schema
grep -q '^== done rc=' "$W/boot/results.txt" && grep -q '^FAIL nvidia.ko is not loaded' "$W/boot/results.txt"
rc2=$?
expect_rc "boot script: records a result and notices the missing driver" $rc2 0
grep -q '^PASS --json validates against the schema' "$W/boot/results.txt" && grep -q '^PASS --jsonl validates against the schema' "$W/boot/results.txt"
rc=$?
expect_rc "boot script: validates --json and --jsonl against the schema" $rc 0
grep -q '^FAIL memory probe missing' "$W/boot/results.txt"; rc=$?
expect_rc "boot script: a kit without the memory probe FAILs" $rc 0
grep -q '^FAIL channel probe missing' "$W/boot/results.txt"; rc=$?
expect_rc "boot script: a kit without the channel probe FAILs" $rc 0
grep -q '^FAIL launch probe missing' "$W/boot/results.txt"; rc=$?
expect_rc "boot script: a kit without the launch probe FAILs" $rc 0
mkdir -p "$W/boots1"
BOOT_S1_ONLY=1 BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/boots1" "$INFO" "$SCHEMA" >/dev/null 2>&1
grep -q '^INFO memory probe not run: BOOT_S1_ONLY=1' "$W/boots1/results.txt" && ! grep -q '^FAIL memory probe' "$W/boots1/results.txt"; rc=$?
expect_rc "boot script: BOOT_S1_ONLY=1 records the opt-out instead" $rc 0
grep -q '^INFO channel probe not run: BOOT_S1_ONLY=1' "$W/boots1/results.txt" && ! grep -q '^FAIL channel probe' "$W/boots1/results.txt"; rc=$?
expect_rc "boot script: BOOT_S1_ONLY=1 records the opt-out of the channel probe too" $rc 0
grep -q '^INFO launch probe not run: BOOT_S1_ONLY=1' "$W/boots1/results.txt" && ! grep -q '^FAIL launch probe' "$W/boots1/results.txt"; rc=$?
expect_rc "boot script: BOOT_S1_ONLY=1 records the opt-out of the launch probe too" $rc 0
mkdir -p "$W/bootf"
BOOT_MEM_PROBE=/usr/bin/false BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/bootf" "$INFO" "$SCHEMA" >/dev/null 2>&1
grep -q "^FAIL mem_probe exited 1 ($W/bootf/mem_probe.txt)" "$W/bootf/results.txt"; rc=$?
expect_rc "boot script: a failing probe is a FAIL naming its output file" $rc 0
mkdir -p "$W/bootcf"
BOOT_CHAN_PROBE=/usr/bin/false BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/bootcf" "$INFO" "$SCHEMA" >/dev/null 2>&1
grep -q "^FAIL chan_probe exited 1 ($W/bootcf/chan_probe.txt)" "$W/bootcf/results.txt"; rc=$?
expect_rc "boot script: a failing channel probe is a FAIL naming its output file" $rc 0
mkdir -p "$W/bootlf"
BOOT_LAUNCH_PROBE=/usr/bin/false BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/bootlf" "$INFO" "$SCHEMA" >/dev/null 2>&1
grep -q "^FAIL launch_probe exited 1 ($W/bootlf/launch_probe.txt)" "$W/bootlf/results.txt"; rc=$?
expect_rc "boot script: a failing launch probe is a FAIL naming its output file" $rc 0
# a probe that waits for a GPU that will not answer must not hold the boot
# open: the row has a deadline of its own and says "timed out"
mkdir -p "$W/boott"
printf '#!/bin/sh\nsleep 3600\n' > "$W/hangprobe.sh"
chmod 0755 "$W/hangprobe.sh"
BOOT_MEM_PROBE="$W/hangprobe.sh" BOOT_PROBE_TIMEOUT=2 BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/boott" "$INFO" "$SCHEMA" >/dev/null 2>&1
grep -q '^FAIL mem_probe: timed out after 2 s' "$W/boott/results.txt"; rc=$?
expect_rc "boot script: a probe that waits for a GPU that will not answer is killed at the row deadline" $rc 0
mkdir -p "$W/bootct"
BOOT_CHAN_PROBE="$W/hangprobe.sh" BOOT_PROBE_TIMEOUT=2 BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/bootct" "$INFO" "$SCHEMA" >/dev/null 2>&1
grep -q '^FAIL chan_probe: timed out after 2 s' "$W/bootct/results.txt"; rc=$?
expect_rc "boot script: a channel probe that waits for a GPU that will not answer is killed at the row deadline" $rc 0
mkdir -p "$W/bootlt"
BOOT_LAUNCH_PROBE="$W/hangprobe.sh" BOOT_PROBE_TIMEOUT=2 BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/bootlt" "$INFO" "$SCHEMA" >/dev/null 2>&1
grep -q '^FAIL launch_probe: timed out after 2 s' "$W/bootlt/results.txt"; rc=$?
expect_rc "boot script: a launch probe that waits for a GPU that will not answer is killed at the row deadline" $rc 0
# a probe that ignores SIGTERM is killed by the -k escalation, and the row is
# still one failure and not two
mkdir -p "$W/bootk"
printf '#!/bin/sh\ntrap "" TERM\nsleep 3600\n' > "$W/stubborn.sh"
chmod 0755 "$W/stubborn.sh"
BOOT_MEM_PROBE="$W/stubborn.sh" BOOT_PROBE_TIMEOUT=1 BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/bootk" "$INFO" "$SCHEMA" >/dev/null 2>&1
grep -q '^FAIL mem_probe: timed out after 1 s' "$W/bootk/results.txt"; rc=$?
expect_rc "boot script: a probe that ignores SIGTERM is still killed at the row deadline" $rc 0
_n=$(grep -c '^FAIL mem_probe' "$W/bootk/results.txt")
expect_rc "boot script: a probe that timed out is one failure and not two" "$_n" 1
# a deadline of zero is no deadline at all: the row is refused, and the probe
# is not run without one
mkdir -p "$W/bootz"
BOOT_MEM_PROBE="$W/hangprobe.sh" BOOT_PROBE_TIMEOUT=0 BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/bootz" "$INFO" "$SCHEMA" >/dev/null 2>&1
grep -q '^FAIL BOOT_PROBE_TIMEOUT=.*is not a number of seconds greater than zero' "$W/bootz/results.txt"; rc=$?
expect_rc "boot script: a probe timeout of zero is refused: it is no deadline at all" $rc 0
grep -q '^FAIL mem_probe not run: the row has no deadline' "$W/bootz/results.txt"; rc=$?
expect_rc "boot script: a probe row without a deadline fails instead of running the probe" $rc 0
# a deadline with a leading zero is refused as well: the shell's arithmetic reads
# "08" as an octal constant, "08" is not a valid one, and "010" is the wrong
# number (10 written as octal is 8).  The row says the value has a leading
# zero; it does not claim the value is not a number of seconds.  "00" is
# refused as well: it is a leading zero, and the zero itself is not a number
# of seconds.
for _t in 08 09 010 00; do
	mkdir -p "$W/bootl$_t"
	BOOT_MEM_PROBE="$W/hangprobe.sh" BOOT_PROBE_TIMEOUT=$_t BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/bootl$_t" "$INFO" "$SCHEMA" >/dev/null 2>&1
	grep -q "^FAIL BOOT_PROBE_TIMEOUT='$_t' has a leading zero: write the seconds as a decimal number greater than zero without a leading zero" "$W/bootl$_t/results.txt"; rc=$?
	expect_rc "boot script: a probe timeout of $_t is refused with the leading-zero reason" $rc 0
	grep -q '^FAIL mem_probe not run: the row has no deadline' "$W/bootl$_t/results.txt"; rc=$?
	expect_rc "boot script: a probe row with a leading-zero timeout fails instead of running the probe" $rc 0
	! grep -q 'is not a number of seconds greater than zero' "$W/bootl$_t/results.txt"; rc=$?
	expect_rc "boot script: the leading-zero reason does not claim the value is not a number of seconds" $rc 0
done
# the channel stress and its seconds are numbers too: a leading zero is refused and the channel row is not run
for _v in 08 09 010 00; do
	mkdir -p "$W/bootc$_v"
	BOOT_CHAN_PROBE="$W/hangprobe.sh" BOOT_CHAN_STRESS=$_v BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/bootc$_v" "$INFO" "$SCHEMA" >/dev/null 2>&1
	grep -q "^FAIL chan_probe not run: BOOT_CHAN_STRESS='$_v' has a leading zero: write it without a leading zero" "$W/bootc$_v/results.txt"; rc=$?
	expect_rc "boot script: a channel stress of $_v is refused and the channel row is not run" $rc 0
	mkdir -p "$W/bootcs$_v"
	BOOT_CHAN_PROBE="$W/hangprobe.sh" BOOT_CHAN_STRESS_SECONDS=$_v BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/bootcs$_v" "$INFO" "$SCHEMA" >/dev/null 2>&1
	grep -q "^FAIL chan_probe not run: BOOT_CHAN_STRESS_SECONDS='$_v' has a leading zero: write it without a leading zero" "$W/bootcs$_v/results.txt"; rc=$?
	expect_rc "boot script: a channel stress of $_v seconds is refused and the channel row is not run" $rc 0
done
# a value that is not a number at all is refused as well, and it says so
mkdir -p "$W/bootcnan"
BOOT_CHAN_PROBE="$W/hangprobe.sh" BOOT_CHAN_STRESS=12k BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/bootcnan" "$INFO" "$SCHEMA" >/dev/null 2>&1
grep -q "^FAIL chan_probe not run: BOOT_CHAN_STRESS='12k' is not a number" "$W/bootcnan/results.txt"; rc=$?
expect_rc "boot script: a channel stress that is not a number is refused and the channel row is not run" $rc 0
# the refusal does not depend on the probe being there: a bad value that is only refused when the probe happens to
# exist is a value the kit accepts on a kit without the probe
for _v in 08 09; do
	mkdir -p "$W/bootcnp$_v"
	BOOT_CHAN_PROBE="$W/no-such-probe" BOOT_CHAN_STRESS=$_v BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/bootcnp$_v" "$INFO" "$SCHEMA" >/dev/null 2>&1
	grep -q "^FAIL chan_probe not run: BOOT_CHAN_STRESS='$_v' has a leading zero" "$W/bootcnp$_v/results.txt"; rc=$?
	expect_rc "boot script: a channel stress of $_v is refused even when the probe is not there" $rc 0
	mkdir -p "$W/bootcnps$_v"
	BOOT_CHAN_PROBE="$W/no-such-probe" BOOT_CHAN_STRESS_SECONDS=$_v BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/bootcnps$_v" "$INFO" "$SCHEMA" >/dev/null 2>&1
	grep -q "^FAIL chan_probe not run: BOOT_CHAN_STRESS_SECONDS='$_v' has a leading zero" "$W/bootcnps$_v/results.txt"; rc=$?
	expect_rc "boot script: a channel stress of $_v seconds is refused even when the probe is not there" $rc 0
done
grep -q '^PASS GPU 0 sm_count' "$W/boot/results.txt"; rc=$?
expect_rc "boot script: compares GPU values" $rc 0


# the version has one source: a header naming another version fails the build
M=$W/mut-version
mkdir -p "$M" && cp -R "$SRC/lib" "$M/lib" && cp "$SRC/SOURCES" "$M/SOURCES"
sed -i '' 's/NVRM_RM_VERSION		"[0-9.]*"/NVRM_RM_VERSION		"1.2.3"/' "$M/lib/libnvrm/include/nvrm/nvrm.h"
mkdir -p "$W/mv-lib"
(cd "$M/lib/libnvrm" && MAKEOBJDIR=$W/mv-lib OGKM=$OGKM make >"$W/mv.log" 2>&1); rc=$?
if [ $rc -ne 0 ] && grep -q 'NVRM_RM_VERSION 1.2.3' "$W/mv.log" && grep -q "ogkm_tag says $TAG" "$W/mv.log"; then ok "version plant: a header with another version fails the build"; else bad "version plant: build accepted it (rc=$rc)"; fi
M=$W/mut-nosources
mkdir -p "$M" && cp -R "$SRC/lib" "$M/lib"
mkdir -p "$W/mn-lib"
(cd "$M/lib/libnvrm" && MAKEOBJDIR=$W/mn-lib OGKM=$OGKM make >"$W/mn.log" 2>&1); rc=$?
if [ $rc -ne 0 ] && grep -q 'has no ogkm_tag line' "$W/mn.log"; then ok "version plant: a tree without SOURCES says so"; else bad "version plant: missing SOURCES not reported (rc=$rc)"; fi
# the unknown-flag guard and the old positional meaning are core_test cases
# boot script: a missing schema and a loaded linux kmod are FAILs, the fake backend is not a proof
mkdir -p "$W/boot2" "$W/boot3"
BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/boot2" "$INFO" "$W/no-such-schema.json" >/dev/null 2>&1
grep -q "^FAIL schema $W/no-such-schema.json does not exist" "$W/boot2/results.txt"; rc=$?
expect_rc "boot script: a schema argument that does not exist is a FAIL naming it" $rc 0
grep -q '^FAIL BOOT_ALLOW_FAKE is set' "$W/boot2/results.txt" && ! grep -q '^PASS nvrm-info used the rm backend' "$W/boot2/results.txt"; rc=$?
expect_rc "boot script: the fake backend is a FAIL and never a PASS for rm" $rc 0
printf '#!/bin/sh\necho "Id Refs Address Size Name"\necho " 1 5 0x0 0x0 linux64.ko"\n' >"$W/kldstub.sh"
BOOT_KLDSTAT="sh $W/kldstub.sh" BOOT_ALLOW_FAKE=1 NVRM_BACKEND=fake sh "$T/boot_nvrm_info.sh" "$W/boot3" "$INFO" "$SCHEMA" >/dev/null 2>&1
grep -q '^FAIL a Linux ABI kmod' "$W/boot3/results.txt"; rc=$?
expect_rc "boot script: a loaded linux kmod is a FAIL" $rc 0
# without BOOT_ALLOW_FAKE the stub is ignored: the record shows the real kldstat
mkdir -p "$W/boot4"
printf '#!/bin/sh\necho " 1 5 0x0 0x0 STUBMARK.ko"\n' >"$W/kldstub2.sh"
BOOT_KLDSTAT="sh $W/kldstub2.sh" sh "$T/boot_nvrm_info.sh" "$W/boot4" "$INFO" >/dev/null 2>&1
# the record must EXIST, name the kernel, and not hold the stub: a negated grep
# alone also passes when the script never wrote the file
kld_ignored() { [ -s "$1/kldstat.txt" ] && awk '{print $5}' "$1/kldstat.txt" | grep -qx kernel && ! grep -q STUBMARK "$1/kldstat.txt"; }
kld_ignored "$W/boot4"; rc=$?
expect_rc "boot script: BOOT_KLDSTAT is ignored unless BOOT_ALLOW_FAKE is set (the record exists and is the real kldstat)" $rc 0
# plant: a script that writes kldstat.log instead of kldstat.txt must fail the same check
mkdir -p "$W/bootp" "$W/bootp-out"
cp "$T"/* "$W/bootp"/ 2>/dev/null
sed -i '' 's/kldstat\.txt/kldstat.log/g' "$W/bootp/boot_nvrm_info.sh"
grep -q 'kldstat\.log' "$W/bootp/boot_nvrm_info.sh"; rc=$?
expect_rc "kldstat plant: the edit is in place" $rc 0
BOOT_KLDSTAT="sh $W/kldstub2.sh" sh "$W/bootp/boot_nvrm_info.sh" "$W/bootp-out" "$INFO" >/dev/null 2>&1
kld_ignored "$W/bootp-out"; rc=$?
if [ $rc -ne 0 ]; then ok "kldstat plant: a script that never writes kldstat.txt fails the check"; else bad "kldstat plant: the check passed on a missing record"; fi
grep -q '^PASS nvrm-info was built for the SOURCES ogkm_tag' "$W/boot/results.txt"; rc=$?
expect_rc "boot script: the built-for version is checked against SOURCES" $rc 0
[ -s "$W/boot4/schema.json" ]; rc=$?
expect_rc "boot script: with no schema argument it takes the schema nvrm-info prints" $rc 0

