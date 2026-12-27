#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Hardware test plan for an isolated test boot. The lab observer must read
# kernel counters independently of the victim. "snapshot" emits stable totals
# (RM clients, handles, channels, GPU mappings and bytes held on device 0).
# "queued PID" succeeds only with a submitted, incomplete fence for that PID
# and logs the fence, channel and outstanding allocations. "drained PID"
# waits for all its resources to disappear, logging any survivors.
set -eu
if [ "$#" -ne 1 ] || [ "$1" != --kill-on-real-gpu ] ||
    [ ! -c /dev/nvidiactl ] || [ ! -c /dev/nvidia0 ]; then
	echo "requires --kill-on-real-gpu and NVIDIA control and device nodes" >&2
	exit 1
fi
export CUDA_NATIVE_BACKEND=nvrm NVRM_BACKEND=rm
unset CUDA_VISIBLE_DEVICES
observer=${RM_OBSERVER:?provide the test boot RM counter observer}
log=$(mktemp -d "${TMPDIR:?}/kill-queued.XXXXXXXX")
echo "records in $log"
nvrm-info --json > "$log/device.json"
cuda_launch_probe --device 0 --json > "$log/warmup.json"
"$observer" snapshot > "$log/before"
# Keep the victim a direct child. Never signal a PID found by name.
cuda_launch_probe --device 0 --json > "$log/victim.json" 2>&1 &
victim=$!
echo "$victim" > "$log/pid"
observer_timeout=30
if ! timeout "$observer_timeout" "$observer" queued "$victim" > "$log/queued" 2>&1; then
	echo "no outstanding fence confirmed" >&2
	wait "$victim" || exit 1
	exit 1
fi
procstat -f "$victim" > "$log/files"
procstat -v "$victim" > "$log/maps"
# A short probe may already have finished while procstat ran.
"$observer" queued "$victim" >> "$log/queued" 2>&1
kill -KILL "$victim"
status=0
wait "$victim" || status=$?
echo "$status" > "$log/status"
[ "$(kill -l "$status")" = KILL ]
timeout "$observer_timeout" "$observer" drained "$victim" > "$log/drained" 2>&1
"$observer" snapshot > "$log/after"
diff -u "$log/before" "$log/after"
cuda_launch_probe --device 0 --json > "$log/recovery.json"
