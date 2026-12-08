#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# linux_bridge_kit_test.sh - the one-shot test-boot kit of Track #2363
# (tests/linux-bridge-testboot): summarize.sh verdicts, the make-be.sh dry run
# and its refusals, and the structure of the recorder (phase A before the
# Linuxulator loads, the veto row, reverse unload). No bectl, no kldload.
set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
export PATH
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
KIT=$HERE/linux-bridge-testboot
WORK=${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}
mkdir -p "$WORK/tmp"
TMPD=$(mktemp -d "$WORK/tmp/linux_bridge_kit_test.XXXXXXXX") || exit 1
fails=0
fail() { echo "FAIL: $*" >&2; fails=$((fails + 1)); }
pass() { echo "PASS: $*"; }

# ---- (guard) no path reaches /sbin/shutdown during host tests
# G1: these sentinels and the override precede every kit read or run. The PATH
# sentinel turns a bare shutdown into a harmless, visible failure. The stub's
# child is a copy of sleep named shutdown, so dm_confirm checks its exact pid.
SENT=$TMPD/sent
SENT2=$TMPD/sent2
GUARD=$TMPD/guard
mkdir -p "$SENT" "$SENT2" "$GUARD/child"
cat > "$SENT/shutdown" <<'EOF'
#!/bin/sh
printf 'REACHED %s %s\n' "$0" "$*" >> "${SENT:?}/hits"
exit 99
EOF
cat > "$SENT2/real-shutdown" <<'EOF'
#!/bin/sh
printf 'REAL REACHED %s %s\n' "$0" "$*" >> "${SENT2:?}/hits"
exit 99
EOF
cp /bin/sleep "$GUARD/child/shutdown"
cat > "$GUARD/shutdown-stub" <<'EOF'
#!/bin/sh
printf '%s\n' "$*" >> "${LB_STUB_LOG:?}"
"$LB_STUB_CHILD" 300 &
_dm_pid=$!
printf '%s\n' "$_dm_pid" >> "${LB_STUB_PIDLOG:?}"
_dm_i=0
_dm_c=
while [ "$_dm_i" -lt 2000 ]; do
	_dm_c=$(ps -o comm= -p "$_dm_pid" 2> /dev/null | tr -d ' ')
	[ "$_dm_c" = shutdown ] && break
	_dm_i=$((_dm_i + 1))
done
if [ "$_dm_c" != shutdown ]; then
	kill "$_dm_pid" 2> /dev/null
	exit 1
fi
printf 'shutdown: [pid %s]\n' "$_dm_pid"
exit 0
EOF
chmod 755 "$SENT/shutdown" "$SENT2/real-shutdown" "$GUARD/shutdown-stub"
LB_STUB_CHILD=$GUARD/child/shutdown
LB_STUB_LOG=$GUARD/stub.args
LB_STUB_PIDLOG=$GUARD/stub.pids
linux_bridge_testboot_shutdown=$GUARD/shutdown-stub
export SENT SENT2 LB_STUB_CHILD LB_STUB_LOG LB_STUB_PIDLOG linux_bridge_testboot_shutdown
PATH=$SENT:$PATH
export PATH
GUARD_EXTRA_PIDS=
own_shutdown_pid() {
	case ${1:-} in ''|*[!0-9]*) return 1 ;; esac
	[ "$(ps -o uid= -o comm= -p "$1" 2> /dev/null | tr -d ' ')" = "$(id -u)shutdown" ]
}
cleanup() {
	if [ -f "$LB_STUB_PIDLOG" ]; then
		while IFS= read -r _pid; do
			if own_shutdown_pid "$_pid"; then kill "$_pid" 2> /dev/null || :; fi
		done < "$LB_STUB_PIDLOG"
	fi
	for _pid in $GUARD_EXTRA_PIDS; do
		if own_shutdown_pid "$_pid"; then kill "$_pid" 2> /dev/null || :; fi
	done
	GUARD_EXTRA_PIDS=
	rm -rf "$TMPD"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
trap 'exit 129' HUP

# The concerns of this suite, one file each, in the order they run.
. "$HERE/linux_bridge_kit/suite/01_summarize_and_recorder.sh"
. "$HERE/linux_bridge_kit/suite/02_guard_checks.sh"
. "$HERE/linux_bridge_kit/suite/03_nvkms_probe.sh"
. "$HERE/linux_bridge_kit/suite/04_make_be_for_real.sh"
