#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# A device program of the test boot that fails a driver call says libcuda's reason with it: the name of the error alone ("LAUNCH_FAILED")
# once hid the sentence that named the refused reservation of the RM.  Every program of device/ that names the error of a failed call
# (cuGetErrorName) prints cudaNativeFailureReason() (declared in the SDK's cuda.h) on the failure path of its CHECK macro: the reason is
# printed on a line before the return that follows the test of the result.
# usage: sh device_reason_test.sh
set -eu
kit=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
fails=0
ok() { echo "ok   $1"; }
no() { echo "FAIL $1"; fails=$((fails + 1)); }
# check_file path: 0 when the file has a test of a result, a reason printed after it, and then a return; 1 otherwise (a file without
# any test of a result, or a return that comes before the reason, is a failure, never a pass)
check_file() {
	awk '/!= CUDA_SUCCESS\)/ { inb = 1; next }
	    inb && /cudaNativeFailureReason/ { found = 1 }
	    inb && /return/ { sawreturn = 1; if (found) done = 1; inb = 0 }
	    END { exit !(done) }' "$1"
}
for f in "$kit"/device/*.c "$kit"/device/*.h "$kit"/device/*.cc; do
	[ -f "$f" ] || continue
	grep -q 'cuGetErrorName' "$f" || continue
	if check_file "$f"; then
		ok "$(basename "$f"): a failed call prints the reason of libcuda"
	else
		no "$(basename "$f"): a failed call names the error and not its reason"
	fi
done
# the check itself, on its own function: a macro that prints the reason is accepted; one that names the error and returns, one without
# a test of the result, and one that prints the reason after the return are refused
t=$(mktemp -d "${TMPDIR:-/tmp}/reason.XXXXXX")
printf '#define CHECK(call) do { CUresult err = (call); cuGetErrorName(err, &name); \\\n\tif (err != CUDA_SUCCESS) { \\\n\t\tprintf("%%s", cudaNativeFailureReason()); \\\n\t\treturn (1); } \\\n} while (0)\n' > "$t/good.c"
printf '#define CHECK(call) do { CUresult err = (call); cuGetErrorName(err, &name); \\\n\tif (err != CUDA_SUCCESS) return (1); \\\n} while (0)\n' > "$t/bare.c"
printf '#define CHECK(call) do { CUresult err = (call); cuGetErrorName(err, &name); \\\n\tif (err) return (1); \\\n} while (0)\n' > "$t/notest.c"
printf '#define CHECK(call) do { CUresult err = (call); cuGetErrorName(err, &name); \\\n\tif (err != CUDA_SUCCESS) return (1); \\\n\tprintf("%%s", cudaNativeFailureReason()); } while (0)\n' > "$t/after.c"
if check_file "$t/good.c"; then ok "a macro that prints the reason before the return is accepted"; else no "a macro that prints the reason is refused"; fi
for p in bare notest after; do
	if check_file "$t/$p.c"; then no "plant $p: accepted"; else ok "plant $p: a macro that names the error and not the reason is refused"; fi
done
rm -rf "$t"
[ "$fails" -eq 0 ] && echo "device_reason_test: PASS" || echo "device_reason_test: $fails FAILED"
[ "$fails" -eq 0 ]
