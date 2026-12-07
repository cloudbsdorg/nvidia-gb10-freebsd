#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# seat_drm_host_test.sh - Track #2375: the real-host script and the test-boot
# kit of the DRM seat check are well formed.  They are written here and run on
# a test boot, never on this host: this test checks that every script parses,
# the probe builds with the strict flags, answers -h and a missing node the way
# its manual page says, the manual page lints, the summary reads a good run, a
# run that died and a run that skipped the host run, and the kit lists the
# files it installs.
#
# Run: sh tests/seat_drm_host_test.sh
set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd)
. "$REPO/scripts/lib.sh"
WORK=${GB10_WORK:-$REPO/work}
ver=$(sources_get "$REPO/SOURCES" ogkm_tag) || { echo "FAIL: no ogkm_tag in SOURCES"; exit 1; }
PRISTINE=$WORK/sources/NVIDIA-FreeBSD-x86_64-$ver/src
LIBDRM=/usr/local/include/libdrm
HOST=$TESTSDIR/seat-drm-host
KIT=$TESTSDIR/seat-drm-testboot

mkdir -p "${TMPDIR:-$REPO/tmp}"
T=$(mktemp -d "${TMPDIR:-$REPO/tmp}/seat-drm-host.XXXXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT HUP INT QUIT TERM

passed=0
failed=0
ok() { echo "ok   $1"; passed=$((passed + 1)); }
bad() { echo "FAIL $1"; failed=$((failed + 1)); }

for f in "$HOST/run.sh" "$KIT/seat_drm_testboot" "$KIT/make-be.sh" "$KIT/summarize.sh" "$KIT/bare-shutdown-check.sh"; do
	if sh -n "$f" 2>/dev/null; then ok "$(basename "$f") parses"; else bad "$(basename "$f") does not parse"; fi
done

# the probe, with the strict flags the run script uses
mkdir -p "$T/inc/drm"
printf '#include <drm.h>\n' > "$T/inc/drm/drm.h"
if cc -Wall -Wextra -Werror -I "$T/inc" -I "$LIBDRM" -I "$PRISTINE/nvidia-drm" -o "$T/probe" "$HOST/drm_seat_probe.c" 2> "$T/cc.err"; then
	ok "drm_seat_probe builds with -Wall -Wextra -Werror"
else
	bad "drm_seat_probe does not build: $(head -2 "$T/cc.err" | tr '\n' ' ')"
fi
if [ -x "$T/probe" ]; then
	"$T/probe" -h > "$T/help.out" 2>&1; rc=$?
	[ "$rc" -eq 0 ] && grep -q 'commands:' "$T/help.out" && ok "-h prints the commands and exits 0" || bad "-h answered exit $rc"
	for c in set-master setcrtc atomic-test cursor setgamma obj-setproperty crc getfb mmap-fb probe enumerate; do
		grep -q -- "$c" "$T/help.out" || bad "-h does not list $c"
		grep -q -- "$c" "$HOST/drm_seat_probe.8" || bad "the manual page does not list $c"
	done
	"$T/probe" -n "$T/no-such-node" setcrtc > /dev/null 2>&1; rc=$?
	[ "$rc" -eq 3 ] && ok "a missing node exits 3" || bad "a missing node exited $rc, not 3"
	"$T/probe" -n "$T/no-such-node" set-master nonsense > /dev/null 2>&1; rc=$?
	[ "$rc" -eq 2 ] && ok "an unknown command exits 2 before the node is opened" || bad "an unknown command exited $rc, not 2"
	"$T/probe" > /dev/null 2>&1; rc=$?
	[ "$rc" -eq 2 ] && ok "no command exits 2" || bad "no command exited $rc, not 2"
fi
if mandoc -T lint "$HOST/drm_seat_probe.8" 2>&1 | grep -v STYLE | grep -q .; then bad "mandoc finds a warning in drm_seat_probe.8"; else ok "mandoc -T lint is clean for drm_seat_probe.8"; fi

# every command the probe has is in the schema, and the other way round
_schema=$(tr -d '\n ' < "$KIT/seat-drm-probe.schema.json")
for c in set-master setcrtc atomic-test cursor setgamma obj-setproperty crc getfb mmap-fb probe enumerate; do
	case $_schema in *"\"$c\""*) ;; *) bad "the schema does not list $c" ;; esac
done

_results=$(tr -d '\n ' < "$KIT/seat-drm-results.schema.json")
for w in '"row"' '"result"' '"detail"' '"running"'; do
	case $_results in *"$w"*) ;; *) bad "the results schema lacks $w" ;; esac
done
case $(tr -d '\n ' < "$KIT/seat_drm_testboot") in *seat-drm-results.schema.json*) ok "the recorder names the results schema" ;; *) bad "the recorder does not name the results schema" ;; esac

# the summary
good=$T/good.jsonl
printf '%s\n' '{"row":"stack","result":"pass","detail":"x"}' '{"row":"host-run","result":"running","detail":"x"}' '{"row":"host-run","result":"pass","detail":"x"}' '{"row":"done","result":"info","detail":"x"}' > "$good"
sh "$KIT/summarize.sh" "$good" > /dev/null; [ $? -eq 0 ] && ok "a finished run with a passed host run is a PASS" || bad "a good run is not a PASS"
printf '%s\n' '{"row":"host-run","result":"running","detail":"x"}' > "$T/died.jsonl"
sh "$KIT/summarize.sh" "$T/died.jsonl" > /dev/null; [ $? -eq 1 ] && ok "a run that died in the host run is a FAIL" || bad "a dead run is not a FAIL"
printf '%s\n' '{"row":"host-run","result":"fail","detail":"x"}' '{"row":"done","result":"info","detail":"x"}' > "$T/fail.jsonl"
sh "$KIT/summarize.sh" "$T/fail.jsonl" > /dev/null; [ $? -eq 1 ] && ok "a failed host run is a FAIL" || bad "a failed host run is not a FAIL"
printf '%s\n' '{"row":"host-run","result":"skip","detail":"x"}' '{"row":"done","result":"info","detail":"x"}' > "$T/skip.jsonl"
printf '%s\n' '{"row":"host-run","result":"skip","detail":"no run.sh at X"}' '{"row":"done","result":"info","detail":"x"}' > "$T/skip.jsonl"
_o=$(sh "$KIT/summarize.sh" "$T/skip.jsonl"); _rc=$?
[ "$_rc" -eq 3 ] && ok "a skipped host run is INCOMPLETE" || bad "a skipped host run is not INCOMPLETE"
case $_o in *"no run.sh at X"*"run the test boot again"*) ok "the summary names the cause and the next step" ;; *) bad "the summary does not name the cause and the next step: $_o" ;; esac
: > "$T/empty.jsonl"
sh "$KIT/summarize.sh" "$T/empty.jsonl" > /dev/null; [ $? -eq 1 ] && ok "no rows is a FAIL" || bad "no rows is not a FAIL"

# the kit installs only files it carries, and never a bare shutdown
for f in seat_drm_testboot summarize.sh bare-shutdown-check.sh KIT-COMMIT make-be.sh; do
	[ -f "$KIT/$f" ] || bad "the kit lacks $f"
done
. "$KIT/bare-shutdown-check.sh"
if [ -z "$(bare_shutdown_lines "$KIT/seat_drm_testboot")" ]; then ok "the rc script calls shutdown only through its guarded variable"; else bad "the rc script has a bare shutdown call"; fi
# the run script names every refused command the design lists
for c in set-master setcrtc atomic-test cursor setgamma obj-setproperty crc getfb; do
	grep -q "$c" "$HOST/run.sh" || bad "run.sh does not send $c"
done
grep -q 'through DRM' "$HOST/run.sh" && ok "run.sh reads the 'through DRM' refusal line" || bad "run.sh does not read the refusal line"

if [ "$failed" -ne 0 ]; then
	echo "seat_drm_host_test.sh: FAIL ($failed failures, $passed ok)"
	exit 1
fi
echo "seat_drm_host_test.sh: PASS ($passed checks)"
