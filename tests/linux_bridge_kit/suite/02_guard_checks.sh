#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# linux_bridge_kit_test.sh, part 2 of 4: guard checks
# Sourced by linux_bridge_kit_test.sh; not a program of its own.
#

# G4: static checks cover the boot, root and BE conditions that an
# unprivileged runtime test cannot satisfy for the real program.
# It collects every failed rule in _gs_reason (separated by "; ").
gs_add() { _gs_reason="${_gs_reason:+$_gs_reason; }$1"; }
guard_static() {
	_gs=$1
	_gs_reason=
	_fn=$(sed -n '/^deadman_allowed()$/,/^}$/p' "$_gs")
	_dec=$(sed -n '/^dm_decide()$/,/^}$/p' "$_gs")
	[ -n "$_fn" ] || gs_add 'deadman_allowed is missing'
	[ -n "$_dec" ] || gs_add 'dm_decide is missing'
	_both=$(printf '%s\n%s\n' "$_fn" "$_dec")
	for _token in 'id -u' 'autoboot' 'rc_arg' 'rc_fast' 'linux_bridge_testboot_marker' 'linux_bridge_testboot_bectl' 'list -H' '$2 ~ /N/' 'dm_decide "'; do
		printf '%s\n' "$_both" | grep -qF -- "$_token" || gs_add "the guard lacks $_token"
	done
	printf '%s\n' "$_dec" | grep -qF '"$6" != "$5"' || gs_add 'the active BE is not compared with the marker'
	[ "$(grep -Fo '/sbin/shutdown' "$_gs" | wc -l | tr -d ' ')" = 1 ] || gs_add 'real path literal count is not 1'
	grep -qF 'linux_bridge_testboot_real_shutdown=/sbin/shutdown' "$_gs" || gs_add 'the literal is not in the fixed real-path assignment'
	[ "$(grep -Fc '"$linux_bridge_testboot_shutdown" -r ' "$_gs" | tr -d ' ')" = 1 ] || gs_add 'variable shutdown call count is not 1'
	grep -qF '"$linux_bridge_testboot_shutdown" -r "+$linux_bridge_testboot_deadman"' "$_gs" || gs_add 'the call has no deadman minutes'
	! grep -Eq 'pgrep|pkill' "$_gs" || gs_add 'pgrep/pkill remains'
	! has_bare_shutdown "$_gs" || gs_add 'a bare shutdown call remains'
	[ -z "$_gs_reason" ]
}
guard_static "$K" && pass "G4: one guarded quoted call, rc_fast and all refusal conditions, dm_decide, and no pgrep/pkill or bare shutdown" || fail "G4: the recorder's static dead-man guard is incomplete: $_gs_reason"

# G5/M1: removing the variable from the call must hit the PATH sentinel.
M1=$TMPD/mutant-m1
sed 's/"\$linux_bridge_testboot_shutdown" -r /shutdown -r /' "$K" > "$M1"
rm -f "$SENT/hits"
if [ "${PATH%%:*}" != "$SENT" ] || [ ! -x "$SENT/shutdown" ] || [ -u "$SENT/shutdown" ]; then
	fail "control: mutant M1 was not run: the PATH sentinel is not first in PATH with an executable shutdown"
elif ! cmp -s "$K" "$M1" && ! grep -qF '"$linux_bridge_testboot_shutdown" -r ' "$M1" && [ ! -e "$TMPD/bin/shutdown" ]; then
	mkdir -p "$TMPD/m1-run"
	RUN_DEADMAN=1
	run_kit "$TMPD/m1-run" "$M1" > "$TMPD/m1.out" || true
	if grep -q 'REACHED .*shutdown' "$SENT/hits" 2> /dev/null; then
		pass "control: mutant M1 is seen"
	else
		fail "control: mutant M1 (bare shutdown) did not hit the PATH sentinel"
	fi
else
	fail "control: mutant M1 did not differ, retained the quoted call, or had a shadowing fake"
fi
rm -f "$SENT/hits"
RUN_DEADMAN=0

# G5/M2: removing the refusal from the sentinel-substituted copy must hit the
# second sentinel. Do not run it unless G3 proved the real path is absent.
M2=$TMPD/mutant-m2
sed 's/if ! deadman_allowed; then/if false; then/' "$G3COPY" > "$M2"
if [ "$_g3safe" = 1 ] && ! cmp -s "$G3COPY" "$M2"; then
	mkdir -p "$TMPD/m2-run"
	RUN_DEADMAN=1
	RUN_UNSET_SHUTDOWN=1
	run_kit "$TMPD/m2-run" "$M2" > "$TMPD/m2.out" || true
	if grep -q 'REAL REACHED' "$SENT2/hits" 2> /dev/null; then
		pass "control: mutant M2 is seen"
	else
		fail "control: mutant M2 (guard removed) did not hit the real-path sentinel"
	fi
else
	fail "control: mutant M2 did not differ or its sentinel copy was unsafe"
fi
RUN_DEADMAN=0
RUN_UNSET_SHUTDOWN=0

# G5/M3: pattern cancellation is planted only as text; G4 must reject it.
M3=$TMPD/mutant-m3
sed '/^deadman_cancel()$/,/^}$/{
/^{$/a\
	pkill -f linux_bridge_testboot_deadman
}' "$K" > "$M3"
if ! cmp -s "$K" "$M3"; then
	if guard_static "$M3"; then
		fail "control: mutant M3 (pkill -f) passed G4"
	elif [ "$_gs_reason" = 'pgrep/pkill remains' ]; then
		pass "control: mutant M3 is seen ($_gs_reason)"
	else
		fail "control: mutant M3 failed G4 for more than the pkill rule: $_gs_reason"
	fi
else
	fail "control: mutant M3 did not differ from the recorder"
fi

# G5/M4: the call rewritten as an if-negated bare call, planted only as text. M4a replaces the
# call; M4b keeps it and adds the bare call, so only the bare-call rule may fire.
M4=$TMPD/mutant-m4
sed '/^[[:space:]]*"\$linux_bridge_testboot_shutdown" -r /c\
	if ! shutdown -r "+$N" "m"; then :; fi' "$K" > "$M4"
if ! cmp -s "$K" "$M4"; then
	if guard_static "$M4"; then
		fail "control: mutant M4 passed G4"
	else
		case $_gs_reason in
		*'a bare shutdown call remains'*) pass "control: mutant M4 is seen ($_gs_reason)" ;;
		*) fail "control: mutant M4 was not seen as a bare call: $_gs_reason" ;;
		esac
	fi
else
	fail "control: mutant M4 did not differ from the recorder"
fi
M4B=$TMPD/mutant-m4b
sed '/^[[:space:]]*"\$linux_bridge_testboot_shutdown" -r /a\
	if ! shutdown -r "+$N" "m"; then :; fi' "$K" > "$M4B"
if ! cmp -s "$K" "$M4B"; then
	if guard_static "$M4B"; then
		fail "control: mutant M4b passed G4"
	elif [ "$_gs_reason" = 'a bare shutdown call remains' ]; then
		pass "control: mutant M4b is seen (only the bare-call rule: $_gs_reason)"
	else
		fail "control: mutant M4b failed G4 for more than the bare-call rule: $_gs_reason"
	fi
else
	fail "control: mutant M4b did not differ from the recorder"
fi

# G5/M6, M7: a bare call hidden in quoted text, on a line of its own; planted only as text.
for _mx in M6 M7; do
	case $_mx in
	M6) _mline='sh -c "shutdown -r now"' ;;
	M7) _mline="eval 'shutdown -r now'" ;;
	esac
	{ cat "$K"; printf '%s\n' "$_mline"; } > "$TMPD/mutant-$_mx"
	if cmp -s "$K" "$TMPD/mutant-$_mx"; then
		fail "control: mutant $_mx did not differ from the recorder"
	elif guard_static "$TMPD/mutant-$_mx"; then
		fail "control: mutant $_mx passed G4"
	elif [ "$_gs_reason" = 'a bare shutdown call remains' ]; then
		pass "control: mutant $_mx is seen (only the bare-call rule: $_gs_reason)"
	else
		fail "control: mutant $_mx failed G4 for more than the bare-call rule: $_gs_reason"
	fi
done
# G2: a broken shared detector must be seen: with a copy whose function reports nothing, M1
# goes undetected, so the host test's own control would turn red.
mkdir -p "$TMPD/shared-mut"
sed 's/^bare_shutdown_lines()$/bare_shutdown_lines_orig()/' "$KIT/bare-shutdown-check.sh" > "$TMPD/shared-mut/bare-shutdown-check.sh"
printf 'bare_shutdown_lines() { :; }\n' >> "$TMPD/shared-mut/bare-shutdown-check.sh"
if cmp -s "$KIT/bare-shutdown-check.sh" "$TMPD/shared-mut/bare-shutdown-check.sh"; then
	fail "control: mutant shared-detector did not differ from the original"
elif [ -n "$(bare_shutdown_lines "$M1")" ] && [ -z "$(. "$TMPD/shared-mut/bare-shutdown-check.sh"; bare_shutdown_lines "$M1")" ]; then
	pass "control: mutant shared-detector is seen (the original flags M1, the mutant does not)"
else
	fail "control: mutant shared-detector survived"
fi

# F5: the detector sees a bare shutdown after every command prefix, and not comments, quoted
# text, the variable call or the assignment.
_bare_bad=
for _pre in '' 'if' 'if !' 'then' 'else' 'do' 'while' 'until' '!' '{' '(' ';' '&&' '||' '|' 'exec' 'command' 'nohup' 'time' 'x=1'; do
	printf '%s shutdown -r +1 x\n' "$_pre" > "$TMPD/bare.t"
	has_bare_shutdown "$TMPD/bare.t" || _bare_bad="$_bare_bad [$_pre]"
done
for _line in 'sh -c "shutdown -r now"' "eval 'shutdown -r now'" 'bash -c "x; shutdown now"' 'x=$(shutdown -h now)' 'env shutdown -p now' 'xargs shutdown -r'; do
	printf '%s\n' "$_line" > "$TMPD/bare.t"
	has_bare_shutdown "$TMPD/bare.t" || _bare_bad="$_bare_bad [$_line]"
done
[ -z "$_bare_bad" ] && pass "F5: the detector sees a bare shutdown after every command prefix and inside quoted sh -c and eval text" || fail "F5: the detector missed:$_bare_bad"
_bare_bad=
for _line in '# shutdown -r +1 x' '	# if shutdown -r +1' '"$linux_bridge_testboot_shutdown" -r "+1" "x"' 'row deadman fail "not calling shutdown: x"' "echo 'shutdown'" 'x=$linux_bridge_testboot_real_shutdown' 'linux_bridge_testboot_real_shutdown=/sbin/shutdown'; do
	printf '%s\n' "$_line" > "$TMPD/bare.t"
	if has_bare_shutdown "$TMPD/bare.t"; then _bare_bad="$_bare_bad [$_line]"; fi
done
[ -z "$_bare_bad" ] && pass "F5 control: comments, quoted text, the variable call and the assignment are not bare calls" || fail "F5: false positive:$_bare_bad"

# F3: dm_decide is a pure function; run it as a table, then plant mutants.
DD_ORIG=$TMPD/dm-decide.fn
sed -n '/^dm_decide()$/,/^}$/p' "$K" > "$DD_ORIG"
if [ -s "$DD_ORIG" ] && sh -n "$DD_ORIG"; then pass "F3: dm_decide is extracted from the recorder"; else fail "F3: could not extract dm_decide"; fi
dd_table() {	# dd_table FILE: prints the numbers of the table rows with a wrong result
	_dt_file=$1
	_dt_i=0
	_dt_wrong=
	while IFS='|' read -r _dt_u _dt_ab _dt_rf _dt_ra _dt_mk _dt_be _dt_want _dt_why; do
		_dt_i=$((_dt_i + 1))
		_dt_got=$( . "$_dt_file"; dm_decide "$_dt_u" "$_dt_ab" "$_dt_rf" "$_dt_ra" "$_dt_mk" "$_dt_be" > "$TMPD/dd.out" 2>&1; echo $? )
		_dt_msg=$(cat "$TMPD/dd.out")
		if [ "$_dt_got" != "$_dt_want" ]; then
			_dt_wrong="$_dt_wrong $_dt_i"
		elif [ -n "$_dt_why" ]; then
			case $_dt_msg in *"$_dt_why"*) ;; *) _dt_wrong="$_dt_wrong $_dt_i" ;; esac
		elif [ -n "$_dt_msg" ]; then
			_dt_wrong="$_dt_wrong $_dt_i"
		fi
	done <<'DDEOF'
0|yes|yes|start|m|m|0|
1001|yes|yes|start|m|m|1|uid 1001
1001|||stop|||1|uid 1001
0||yes|start|m|m|1|not an rc boot
0|no|yes|start|m|m|1|not an rc boot
0|yes||start|m|m|1|not an rc boot
0|yes|no|start|m|m|1|not an rc boot
0|yes|yes|stop|m|m|1|not an rc boot
0|yes|yes||m|m|1|not an rc boot
0|yes|yes|start||m|1|marker
0|yes|yes|start|m|other|1|does not match
0|yes|yes|start|m||1|no BE
DDEOF
	printf '%s' "$_dt_wrong"
}
_dd_wrong=$(dd_table "$DD_ORIG")
[ -z "$_dd_wrong" ] && pass "F3: dm_decide table: the all-true row returns 0 and every single-condition failure returns 1 with its reason" || fail "F3: dm_decide table has wrong rows:$_dd_wrong"
dd_mutant() {	# dd_mutant NAME SED-EXPRESSION
	if ! sed "$2" "$DD_ORIG" > "$TMPD/dd-$1.fn" || cmp -s "$DD_ORIG" "$TMPD/dd-$1.fn"; then
		fail "control: mutant dm_decide-$1 did not differ from the original"
		return 0
	fi
	_dm_w=$(dd_table "$TMPD/dd-$1.fn")
	if [ -n "$_dm_w" ]; then pass "control: mutant dm_decide-$1 is seen (wrong table rows:$_dm_w)"; else fail "control: mutant dm_decide-$1 survived the table"; fi
}
dd_mutant uid-dropped 's/if \[ "\$1" != 0 \]; then/if false; then/'
dd_mutant autoboot-flipped 's/\[ "\$2" != yes \]/[ "$2" = yes ]/'
dd_mutant rc_fast-dropped 's/ || \[ "\$3" != yes \]//'
dd_mutant be-compare-dropped 's/if \[ "\$6" != "\$5" \]; then/if false; then/'

# F4: a lock file refuses arming before the stub (or any shutdown) is called.
: > "$LB_STUB_LOG"
: > "$TMPD/no-shutdown-lock"
mkdir -p "$TMPD/guard-lock"
RUN_DEADMAN=1
run_kit "$TMPD/guard-lock" > "$TMPD/guard-lock.out" || true
RUN_DEADMAN=0
rm -f "$TMPD/no-shutdown-lock"
_lockres=$(latest_results "$TMPD/guard-lock")
if [ ! -s "$LB_STUB_LOG" ] && grep -q 'no-shutdown-lock exists; not calling shutdown; this boot is NOT protected against a hang' "$_lockres"; then
	pass "F4: the lock file refuses arming before any shutdown call and the row says the boot is not protected"
else
	fail "F4: the lock file did not stop the call or the row is wrong"
fi

# The normal stub follows the foreground protocol. A held return kills the
# recorded child only; a same-named decoy started by this test stays alive.
printf '#!/bin/sh\nexit 3\n' > "$TMPD/bin/testboot-return"
chmod 755 "$TMPD/bin/testboot-return"
: > "$LB_STUB_PIDLOG"
: > "$LB_STUB_LOG"
mkdir -p "$TMPD/guard-live"
"$LB_STUB_CHILD" 300 &
_decoy=$!
GUARD_EXTRA_PIDS="$GUARD_EXTRA_PIDS $_decoy"
_dm_i=0
while ! own_shutdown_pid "$_decoy" && [ "$_dm_i" -lt 10000 ]; do _dm_i=$((_dm_i + 1)); done
RUN_DEADMAN=1
run_kit "$TMPD/guard-live" > "$TMPD/guard-live.out" || true
RUN_DEADMAN=0
_armed=$(tail -1 "$LB_STUB_PIDLOG" 2> /dev/null)
case $_armed in ''|*[!0-9]*) fail "the foreground stub did not record a numeric child pid"; _armed= ;; esac
_liveres=$(latest_results "$TMPD/guard-live")
if [ -n "$_armed" ] && grep -q "stubbed shutdown.*pending as pid $_armed" "$_liveres" && grep -q '^-r +1 linux_bridge_testboot dead-man:' "$LB_STUB_LOG"; then
	pass "the foreground stub arms a confirmed exact-pid shutdown -r +1"
else
	fail "the foreground stub did not arm and confirm its exact child"
fi
if [ -z "$_armed" ]; then
	fail "exact-pid cancellation could not be checked"
elif own_shutdown_pid "$_armed"; then
	fail "deadman_cancel left the recorded pid alive"
	kill "$_armed" 2> /dev/null || :
elif grep -q "cancelled dead-man shutdown pid $_armed" "$_liveres"; then
	pass "deadman_cancel killed the exact recorded pid"
else
	fail "the recorded pid is gone without a successful exact-pid cancellation row"
fi
if [ -n "$_armed" ] && [ "$_armed" != "$_decoy" ] && own_shutdown_pid "$_decoy"; then
	pass "a same-named decoy is still alive after exact-pid cancellation"
else
	fail "the same-named decoy was killed or was not distinct"
fi
if own_shutdown_pid "$_decoy"; then kill "$_decoy" 2> /dev/null || :; fi
wait "$_decoy" 2> /dev/null || :
GUARD_EXTRA_PIDS=
[ "$(tail -n 1 "$_liveres" | cut -c1-13)" = '{"row":"done"' ] && pass "a held return keeps done last after the cancellation row" || fail "a held return no longer ends with done"
printf '#!/bin/sh\necho "$@" > "$TMPD/return.args"\nexit 0\n' > "$TMPD/bin/testboot-return"
chmod 755 "$TMPD/bin/testboot-return"
RUN_COPYOUT=$TMPD/copyout

run_kit "$TMPD/lr" > "$TMPD/run1.out" || true
ls "$TMPD"/lr/linux-bridge-20260101T000000Z.*/results.jsonl > /dev/null 2>&1 && pass "the run directory is a fresh mktemp directory beside the planted name" || fail "no fresh run directory: $(head -2 "$TMPD/run1.out")"
[ "$(cat "$TMPD/victim")" = victim ] && pass "a planted symlink under the log root was not written through" || fail "the recorder wrote through a planted symlink"
# plant: a recorder that names the run directory by the stamp alone writes through the planted link
sed 's|OUT=$(mktemp -d "$_lr/linux-bridge-$STAMP.XXXXXX") \|\| return 1|OUT=$_lr/linux-bridge-$STAMP; mkdir -p "$OUT"; ln -sf "$TMPD/victim" "$OUT/results.jsonl"|' "$K" > "$TMPD/mutk"
export TMPD
rm -rf "$TMPD/lr2"; mkdir -p "$TMPD/lr2"; chmod 755 "$TMPD/lr2"; echo victim > "$TMPD/victim2"
sed -i '' "s|\$TMPD/victim|$TMPD/victim2|" "$TMPD/mutk"
run_kit "$TMPD/lr2" "$TMPD/mutk" > /dev/null 2>&1 || true
[ "$(cat "$TMPD/victim2")" = victim ] && fail "plant: the stamp-named recorder did not write through (the check cannot fire)" || pass "plant: a stamp-named run directory writes through a planted link (the check can fire)"
# the start row the recorder really writes is what summarize.sh parses for the kit commit
_real=$(ls -d "$TMPD"/lr/linux-bridge-2026*.*/results.jsonl 2> /dev/null | tail -1)
{ grep '"row":"start"' "$_real"; grep -v '"row":"start"' "$TMPD/good.jsonl"; } > "$TMPD/realstart.jsonl"
sh "$KIT/summarize.sh" --kit abc123 --hashes "$TMPD/armed.sha256" "$TMPD/realstart.jsonl" > "$TMPD/realstart.out" 2>&1 && pass "summarize.sh reads the kit commit from the start row the recorder writes" || fail "summarize.sh does not parse the recorder's start row: $(grep "^FAIL" "$TMPD/realstart.out" | head -1)"
# the last step: results copied out, then testboot-return of the normal BE, and nothing after it
export TMPD
run_kit "$TMPD/lr" > "$TMPD/run2.out" || true
[ "$(cat "$TMPD/return.args" 2> /dev/null)" = normal-be ] && pass "the recorder ends with testboot-return NORMAL_BE" || fail "testboot-return was not called with the normal BE: [$(cat "$TMPD/return.args" 2> /dev/null)]"
ls "$TMPD"/copyout/linux-bridge-*/results.jsonl > /dev/null 2>&1 && pass "the run is copied out before the return" || fail "no copied-out results.jsonl"
_cl=$(grep -n 'copied the run to\|COULD NOT copy' "$TMPD/run2.out" | head -1 | cut -d: -f1)
_tr=$(grep -n 'testboot-return exit' "$TMPD/run2.out" | head -1 | cut -d: -f1)
[ -n "$_cl" ] && [ -n "$_tr" ] && [ "$_cl" -lt "$_tr" ] && pass "the copy-out line precedes the testboot-return line" || fail "copy-out [$_cl] and return [$_tr] are not in that order"
tail -n 12 "$K" | grep -q 'return 0' && ! sed -n '/linux_bridge_testboot_return"/,$p' "$K" | grep -q 'kldunload\|kldload' && pass "nothing loads or unloads after testboot-return" || fail "the recorder acts after testboot-return"
sed 's|^	"$linux_bridge_testboot_return" "$linux_bridge_testboot_normal_be".*|	: no return|' "$K" > "$TMPD/mut-noreturn"
rm -f "$TMPD/return.args"
run_kit "$TMPD/lr" "$TMPD/mut-noreturn" > /dev/null 2>&1 || true
[ -f "$TMPD/return.args" ] && fail "plant: a recorder without the return step still called it" || pass "plant: a recorder without the return step never calls testboot-return"
# root must not write through a copy-out directory that is a symbolic link
mkdir -p "$TMPD/victim-dir"
rm -rf "$TMPD/copyout"
ln -s "$TMPD/victim-dir" "$TMPD/copyout"
run_kit "$TMPD/lr" > "$TMPD/run3.out" || true
[ -z "$(ls "$TMPD/victim-dir")" ] && pass "a copy-out directory that is a symbolic link is not written through" || fail "the recorder wrote into the victim behind a copy-out link: $(ls "$TMPD/victim-dir")"
rm -f "$TMPD/copyout"
# no normal BE named: the return is not called, and a fail row says so
rm -f "$TMPD/return.args"
env PATH="$TMPD/bin:$PATH" LINUX_BRIDGE_TESTBOOT_SOURCE_ONLY=1 sh -c '
	. "$2"
	linux_bridge_testboot_logroot="$1"; linux_bridge_testboot_owner=$(id -u)
	linux_bridge_testboot_nvrm_info=/nonexistent; linux_bridge_testboot_nvrm_proof=/nonexistent
	linux_bridge_testboot_deadman=0; linux_bridge_testboot_rcconfd=$TMPD/rcconfd
	linux_bridge_testboot_return=$TMPD/bin/testboot-return; linux_bridge_testboot_normal_be=
	linux_bridge_testboot_copyout=$TMPD/copyout2; linux_bridge_testboot_hashes=$TMPD/nohashes
	linux_bridge_testboot_start' sh "$TMPD/lr" "$K" > "$TMPD/run4.out" 2>&1 || true
[ ! -f "$TMPD/return.args" ] && grep -q 'no linux_bridge_testboot_normal_be' "$TMPD"/lr/linux-bridge-2026*.*/results.jsonl && pass "with no normal BE named the return is not called and a fail row says so" || fail "an unset normal BE was not refused"
# the return: held (3), failed (1) and a missing copy-out leave rows, and done stays the last row
ret_case() {	# ret_case <return exit status> [copyout dir]: runs the recorder; prints "cancelled" when the dead-man was cancelled
	rm -f "$TMPD/cancelled"
	printf '#!/bin/sh\necho "return said no" >&2\nexit %s\n' "$1" > "$TMPD/bin/testboot-return"
	chmod +x "$TMPD/bin/testboot-return"
	rm -rf "$TMPD/lr3"; mkdir -p "$TMPD/lr3"; chmod 755 "$TMPD/lr3"
	env PATH="$TMPD/bin:$PATH" LINUX_BRIDGE_TESTBOOT_SOURCE_ONLY=1 sh -c '
		. "$2"
		deadman_cancel() { : > "$TMPD/cancelled"; }
		linux_bridge_testboot_logroot="$1"; linux_bridge_testboot_owner=$(id -u)
		linux_bridge_testboot_nvrm_info=/nonexistent; linux_bridge_testboot_nvrm_proof=/nonexistent
		linux_bridge_testboot_deadman=0; linux_bridge_testboot_rcconfd=$TMPD/rcconfd
		linux_bridge_testboot_return=$TMPD/bin/testboot-return; linux_bridge_testboot_normal_be=normal-be
		linux_bridge_testboot_copyout=${3:-$TMPD/copyout3}; linux_bridge_testboot_hashes=$TMPD/nohashes
		linux_bridge_testboot_start' sh "$TMPD/lr3" "$K" "${2:-}" > "$TMPD/ret.out" 2>&1 || true
	_res=$(ls "$TMPD"/lr3/linux-bridge-*/results.jsonl | tail -1)
}
ret_case 3
[ -f "$TMPD/cancelled" ] && grep -q '"row":"return","result":"info"' "$_res" && [ "$(tail -n 1 "$_res" | cut -c1-13)" = '{"row":"done"' ] && pass "a held return (exit 3) cancels the dead-man, leaves a return row and ends with done" || fail "held return: cancelled=$([ -f "$TMPD/cancelled" ] && echo yes || echo no) last=$(tail -n 1 "$_res")"
ret_case 1
[ ! -f "$TMPD/cancelled" ] && grep -q '"row":"return","result":"fail"' "$_res" && [ "$(tail -n 1 "$_res" | cut -c1-13)" = '{"row":"done"' ] && pass "a failed return (exit 1) leaves the dead-man pending, a fail row, and done last" || fail "failed return: cancelled=$([ -f "$TMPD/cancelled" ] && echo yes || echo no) last=$(tail -n 1 "$_res")"
sh "$KIT/summarize.sh" "$_res" 2>&1 | grep -q 'FAIL' && pass "summarize.sh fails a run whose return failed" || fail "summarize.sh does not see the failed return"
grep -q 'return said no' "$TMPD"/copyout3/linux-bridge-*/testboot-return.txt 2> /dev/null && pass "the failed return's output is in the copied-out run" || fail "the return output was not copied out"
ret_case 0
[ ! -f "$TMPD/cancelled" ] && ! grep -q '"row":"return"' "$_res" && pass "a return that exits 0 adds no row and leaves the dead-man alone" || fail "return exit 0 left a row or cancelled the dead-man"
printf 'x\n' > "$TMPD/notadir"
ret_case 0 "$TMPD/notadir/sub"
grep -q '"row":"copyout","result":"fail"' "$_res" && [ "$(tail -n 1 "$_res" | cut -c1-13)" = '{"row":"done"' ] && pass "a copy-out that fails is a row (naming the boot environment), with done last" || fail "copy-out failure: $(tail -n 2 "$_res")"
printf '#!/bin/sh\necho "$@" > "$TMPD/return.args"\nexit 0\n' > "$TMPD/bin/testboot-return"; chmod +x "$TMPD/bin/testboot-return"
grep -q 'linux_enable="YES"' "$TMPD/rcconfd/linux" && grep -q 'nvidia_linux_mode="AUTO"' "$TMPD/rcconfd/nvidia_linux" && pass "phase B turns on the Linuxulator and rc.d/nvidia_linux in AUTO mode, in the rc.conf.d it was given" || fail "phase B did not write the rc.conf.d files"
grep -q 'service nvidia_linux onestart' "$K" && ! grep -q 'kldload nvidia_linux\|kldload nvidia_modeset_linux' "$K" && pass "the providers load through rc.d/nvidia_linux, not by kldload" || fail "the recorder loads a provider by kldload instead of the rc script"
# loaded_proof: the kernel loaded the staged file (path by kldstat -v, sha256 of that file)
ST=$TMPD/staged; mkdir -p "$ST"
echo native > "$ST/nvidia.ko"
HS=$(sha256 -q "$ST/nvidia.ko")
echo "$HS nvidia.ko" > "$TMPD/h.sha256"
proof_case() {	# proof_case <path kldstat prints> <hash list file>: the result of loaded_proof
	printf '#!/bin/sh\necho "Id Refs Address Size Name"\necho " 5 1 0xffff 100 nvidia.ko (%s)"\necho "\tContains modules:"\n' "$1" > "$TMPD/bin/kldstat"
	: > "$TMPD/proof.jsonl"
	env PATH="$TMPD/bin:$PATH" LINUX_BRIDGE_TESTBOOT_SOURCE_ONLY=1 sh -c '
		. "$1"; OUT=$2; sync() { :; }
		linux_bridge_testboot_hashes=$3; linux_bridge_testboot_stagedir=$4
		loaded_proof A1-staged-nvidia nvidia.ko' sh "$K" "$TMPD" "$2" "$ST" > /dev/null 2>&1
	mv "$TMPD/results.jsonl" "$TMPD/proof.jsonl" 2> /dev/null
	sed -n 's/^{"row":"A1-staged-nvidia","result":"\([a-z]*\)".*/\1/p' "$TMPD/proof.jsonl"
}
[ "$(proof_case "$ST/nvidia.ko" "$TMPD/h.sha256")" = pass ] && pass "loaded_proof: the staged file loaded from the staged directory passes" || fail "loaded_proof refused the staged file"
grep -q "HASH-staged.*nvidia.ko $HS" "$TMPD/proof.jsonl" && grep -q "HASH-loaded.*nvidia.ko $HS" "$TMPD/proof.jsonl" && pass "loaded_proof writes the HASH-staged and HASH-loaded rows" || fail "loaded_proof rows: $(cat "$TMPD/proof.jsonl")"
mkdir -p "$TMPD/other"; echo native > "$TMPD/other/nvidia.ko"
[ "$(proof_case "$TMPD/other/nvidia.ko" "$TMPD/h.sha256")" = fail ] && pass "plant: a module loaded from another directory (same bytes) fails loaded_proof" || fail "plant: a module from /boot/modules was accepted"
echo "$(echo different | sha256 -q) nvidia.ko" > "$TMPD/h2.sha256"
[ "$(proof_case "$ST/nvidia.ko" "$TMPD/h2.sha256")" = fail ] && pass "plant: a loaded file whose hash is not the staged one fails loaded_proof" || fail "plant: a hash mismatch was accepted"
[ "$(proof_case "$ST/nvidia.ko" "$TMPD/nohashes")" = fail ] && pass "plant: no staged hash list fails loaded_proof" || fail "plant: a missing hash list was accepted"
[ "$(proof_case "" "$TMPD/h.sha256")" = fail ] && pass "plant: no path from kldstat fails loaded_proof" || fail "plant: an unreadable kldstat path was accepted"
printf '#!/bin/sh\nexit 0\n' > "$TMPD/bin/kldstat"
ln -s "$TMPD/lr" "$TMPD/lrlink"
run_kit "$TMPD/lrlink" > "$TMPD/lrlink.out" || true
grep -q 'refusing log root' "$TMPD/lrlink.out" && pass "a symbolic-link log root is refused" || fail "a symbolic-link log root was accepted: $(head -2 "$TMPD/lrlink.out")"
sh "$KIT/make-be.sh" -b base --dry-run -U x > /dev/null 2>&1 && fail "plant: -U without -C was accepted" || pass "plant: -U without -C is refused"
sh "$KIT/make-be.sh" -b base --dry-run -U x -C /p/run.sh > /dev/null 2>&1 && fail "plant: -U and -C without -u was accepted" || pass "plant: -U and -C without -u is refused"
sh "$KIT/make-be.sh" -b base --dry-run 2>&1 | grep -q 'row A4' && pass "make-be.sh warns that A4 will be a skip without -i and -p" || fail "no warning for the missing nvrm-info"
sh "$KIT/make-be.sh" -b base --dry-run -L 'rel/path' > /dev/null 2>&1 && fail "plant: a relative -L was accepted" || pass "plant: a relative -L is refused"

