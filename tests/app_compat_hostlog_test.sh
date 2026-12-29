#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_hostlog_test.sh - the host log window of a cell (tests/app-compat/lib/hostlog.sh): the lines the
# system log and the kernel buffer gained while a cell ran are kept as host.log, and a cell that looked fine is a harness
# error when the window holds a seat daemon error, a DRM error, a PAM failure or the kernel saying a program of the row
# ended by a signal.  Fake logs, no root, no display.
#   (a) a clean window: works, host.log exists and is empty; lines logged before the cell are not in it
#   (b) each line kind (recorded on 2026-12-07 and 12-08; only hostname labels have been replaced): a harness error naming the line
#   (c) a signal of a program that is not in the row is not a failure of the row
#   (d) the kernel buffer is read too; -M names another log source; a cell that did not work is not changed
# Shared fixtures: tests/lib/app_compat_fakes.sh.
# Run: sh tests/app_compat_hostlog_test.sh   (as a normal user; scratch under TMPDIR or tmp/)

. "$(dirname -- "$0")/lib/app_compat_fakes.sh"

FK_HOSTLOG=$W/host-messages
FK_DMESG=$W/host-dmesg
APPC_HOST_LOG=$FK_HOSTLOG
export FK_HOSTLOG FK_DMESG APPC_HOST_LOG
fake dmesg 'cat "$FK_DMESG"'
# a program that logs one line (the text in FK_LINE) the way the host would, then prints the pass signal
fake fk-logs 'printf "%s\n" "$FK_LINE" >> "$FK_HOSTLOG"; echo ready'
fake fk-logs-kernel 'printf "%s\n" "$FK_LINE" >> "$FK_DMESG"; echo ready'
fake fk-fails 'printf "%s\n" "$FK_LINE" >> "$FK_HOSTLOG"; exit 1'
hl_run() { # NAME PROGRAM [RUN OPTIONS...]: one row of that program, the three identities
	_n=$1
	_p=$2
	shift 2
	export FK_LINE
	{ mrow "$_p" - "$_p" "$_p" line '^ready$' works works works; } > "$W/$_n.tsv"
	: > "$FK_HOSTLOG"
	: > "$FK_DMESG"
	echo "Dec  7 13:00:00 host old line from before: seatd[1]: [ERROR] not ours" >> "$FK_HOSTLOG"
	sh "$RUN" -u tester -S "$STAGE" -o "$W/$_n" -m "$W/$_n.tsv" -P "$W/probe" -C '' "$@" > "$W/$_n.out" 2> "$W/$_n.err" < /dev/null
	echo $? > "$W/$_n.rc"
}

FK_LINE='nothing of note' hl_run a1 fk-logs
expect_rc "a: a clean window is a run that passes" "$(rc_of a1)" 0
expect_outcome a1 fk-logs session works
[ -f "$W/a1/fk-logs.session/host.log" ] && ok "a: host.log is kept beside the cell" || bad "a: no host.log"
grep -q 'not ours' "$W/a1/fk-logs.session/host.log" && bad "a: a line from before the cell is in its window" || ok "a: and lines from before the cell are not in it"
expect_in "a: the window holds what the cell logged" "$W/a1/fk-logs.session/host.log" 'nothing of note'

# b: the lines of the hosts
while IFS='|' read -r kind line; do
	FK_LINE=$line hl_run "b-$kind" fk-logs
	expect_outcome "b-$kind" fk-logs session error
	expect_in "b: $kind: the detail names the host log line" "$W/b-$kind/results.jsonl" 'harness-error: the cell looked fine but the host logged'
done <<'EOT'
seatd|Dec  8 13:48:03 freebsd-desktop-a seatd[30951]: 427:01:02.410 [ERROR] [common/terminal.c:207] Could not set VT mode to disable process switching: Operation not permitted
drm|Dec  8 13:48:02 freebsd-desktop-a kernel: [drm ERROR :nv_drm_master_set] [nvidia-drm] [GPU ID 0x00000100] Failed to grab modeset ownership
pam|Dec  7 13:31:43 freebsd-desktop-b swaylock[58527]: in _pam_exec(): pam_sm_setcred: pam_get_authtok(): authentication token not available
EOT
FK_LINE='Dec  7 13:31:41 freebsd-desktop-b kernel: pid 47827 (fk-logs), jid 0, uid 1003: exited on signal 11 (no core dump - other error)' hl_run b-signal fk-logs
expect_outcome b-signal fk-logs root error
expect_in "b: a kernel line about a program of the row names it" "$W/b-signal/results.jsonl" 'exited on signal 11'
FK_LINE='Dec  7 13:31:41 freebsd-desktop-b kernel: pid 47827 (other-program), jid 0, uid 1003: exited on signal 11' hl_run c1 fk-logs
expect_outcome c1 fk-logs session works
# d: the kernel buffer, -M, and a cell that did not work
FK_LINE='[drm ERROR :nv_drm_master_set] Failed to grab modeset ownership' hl_run d1 fk-logs-kernel
expect_outcome d1 fk-logs-kernel session error
cat > "$W/mlog" <<'EOF2'
#!/bin/sh
cat "$FK_HOSTLOG" "$FK_ALT"
EOF2
chmod 755 "$W/mlog"
FK_ALT=$W/alt-log; : > "$FK_ALT"; export FK_ALT
fake fk-logs-alt 'printf "%s\n" "$FK_LINE" >> "$FK_ALT"; echo ready'
FK_LINE='Dec  8 1 host seatd[9]: [ERROR] from the other source' hl_run d2 fk-logs-alt -M "$W/mlog"
expect_outcome d2 fk-logs-alt session error
FK_LINE='Dec  8 1 host seatd[9]: [ERROR] the cell failed anyway' hl_run d3 fk-fails
expect_outcome d3 fk-fails session error
expect_not_in "d: a cell that did not work keeps its own detail" "$W/d3/results.jsonl" 'looked fine'
FK_LINE=x hl_run d4 fk-logs
APPC_HOST_LOG=$W/none sh "$RUN" -u tester -S "$STAGE" -o "$W/d4b" -m "$W/d4.tsv" -P "$W/probe" -C '' > "$W/d4b.out" 2>&1 < /dev/null
expect_in "d: a log that cannot be read is said, not taken for clean" "$W/d4b/results.jsonl" 'the host log was not read'

PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'app-compat hostlog: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]
