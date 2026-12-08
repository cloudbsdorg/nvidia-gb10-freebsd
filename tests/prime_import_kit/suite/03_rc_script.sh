#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# prime_import_kit_test.sh, part 3 of 4: rc script
# Sourced by prime_import_kit_test.sh; not a program of its own.
#

# (e) forbidden commands anywhere in the kit.  Shutdown has its own exact
# static checks below: the real path is data, and the only call is quoted via
# prime_import_testboot_shutdown.
common='kldunload|kldload|devctl|acpiconf|zzz|[^a-z_]reboot|halt -|bectl[[:space:]]+destroy'
scan() {	# scan <file>: forbidden commands, comments excluded
	grep -nE "$common|bectl[[:space:]]+activate" "$1" | grep -v '^[0-9]*:[[:space:]]*#'
}
_hits=
for f in prime_import_testboot make-be.sh prime_import_probe.c; do
	case $f in
	make-be.sh) h=$(grep -nE "$common" "$KIT/$f" | grep -v '^[0-9]*:[[:space:]]*#') ;;
	*) h=$(scan "$KIT/$f") ;;
	esac
	[ -z "$h" ] || _hits="$_hits $f:$h"
done
if [ -z "$_hits" ]; then
	ok "(e) no kit file loads or unloads a module, suspends, reboots or arms a boot (make-be.sh arms only with --activate)"
else
	bad "(e) forbidden command in the kit:$_hits"
fi
if grep -B3 'activate -t' "$KIT/make-be.sh" | grep -q 'ACTIVATE'; then
	ok "(e) make-be.sh's activate is guarded by --activate"
else
	bad "(e) make-be.sh's activate is not guarded"
fi

# (f) the rc script
if sh -n "$KIT/prime_import_testboot" 2> "$TMPD/rcsyn.err"; then
	ok "(f) the rc one-shot is valid sh"
else
	bad "(f) rc syntax: $(cat "$TMPD/rcsyn.err")"
fi
if grep -Eq '^: "\$\{prime_import_testboot_logroot:=.*/logs\}"$' "$KIT/prime_import_testboot" \
    && grep -Eq '^LOGROOT=\$prime_import_testboot_logroot$' "$KIT/prime_import_testboot" \
    && grep -Eq '^OUT=\$LOGROOT/prime-import-\$STAMP$' "$KIT/prime_import_testboot"; then
	ok "(f) results land under the configured log root's prime-import-<stamp>"
else
	bad "(f) the rc script records elsewhere"
fi
if grep -Eq '(^|[[:space:]"=:])/tmp' "$KIT/prime_import_testboot" "$KIT/make-be.sh"; then
	bad "(f) a kit script uses /tmp"
else
	ok "(f) no kit script uses /tmp"
fi
OUT=$TMPD/rcout; mkdir -p "$OUT"; export OUT
sed -n '/^row()/,/^}/p' "$KIT/prime_import_testboot" > "$TMPD/row.sh"
( . "$TMPD/row.sh"; row t1 pass 'plain'; row t2 fail 'quote " and backslash \ and
newline'; row t3 skip "$(printf 'tab\there')" ) > /dev/null
if python3 -I -c '
import json, sys
n = 0
for line in open(sys.argv[1]):
    o = json.loads(line)
    assert set(o) == {"row", "result", "detail"}
    n += 1
sys.exit(0 if n == 3 else 1)' "$OUT/results.jsonl" 2> "$TMPD/row.err"; then
	ok "(f) row() writes valid JSON lines, quotes, backslashes and newlines included"
else
	bad "(f) row() output is not valid JSON: $(tail -2 "$TMPD/row.err") $(cat "$OUT/results.jsonl")"
fi

if grep -q 'mkdir -p "\$OUT"' "$KIT/prime_import_testboot"; then
	bad "(f) the root rc script creates its output directory with mkdir -p (a planted directory would be reused)"
else
	ok "(f) the rc script creates its output directory itself and fails if it exists"
fi

# (f2) the rc script's decisions, run for real against fakes: a fake probe, sysctl,
# kldstat, dmesg, bectl and su first in PATH.  The paths are rc.conf variables,
# so nothing outside TMPD is touched.  Shutdown always uses G1's override stub.
FAKE=$TMPD/fake; mkdir -p "$FAKE/bin"
for t in kldstat dmesg bectl sync; do
	printf '#!/bin/sh\ncase "$0" in *kldstat) if [ "$1" = -v ]; then cat "%s/kldv" 2>/dev/null; else echo "nvidia-drm.ko amdgpu.ko"; fi;; *sync) echo s >> "%s/sync.log";; esac\nexit 0\n' "$FAKE" "$FAKE" > "$FAKE/bin/$t"
done
printf '#!/bin/sh\n[ "$1" = -n ] && case "$2" in kern.bootfile) echo /boot/kernel/kernel;; vm.stats.vm.v_wire_count) cat "%s/wired";; hw.nvidia_unlock_dirty_refused) cat "%s/refused" 2>/dev/null;; esac\nexit 0\n' "$FAKE" "$FAKE" > "$FAKE/bin/sysctl"
printf '#!/bin/sh\nexit 0\n' > "$FAKE/bin/su"
chmod +x "$FAKE"/bin/*
echo 1000 > "$FAKE/wired"
echo abcdef0123 > "$FAKE/version"
printf 'Id Refs Address Size Name\n 7 1 0xffff 1 nvidia-drm.ko (/boot/modules/nvidia-drm.ko)\n\tContains modules:\n\t\tId Name\n\t\t 31 nvidia_drm_pi_guard\n\t\t 30 nvidia_drm\n' > "$FAKE/kldv-good"
printf 'Id Refs Address Size Name\n 7 1 0xffff 1 nvidia-drm.ko (/boot/modules/nvidia-drm.ko)\n\tContains modules:\n\t\tId Name\n\t\t 30 nvidia_drm\n\t\t 31 nvidia_drm_pi_guard\n' > "$FAKE/kldv-bad"
printf 'Id Refs Address Size Name\n 7 1 0xffff 1 nvidia-drm.ko (/boot/modules/nvidia-drm.ko)\n\tContains modules:\n\t\tId Name\n\t\t 30 nvidia_drm\n' > "$FAKE/kldv-noguard"
printf 'Id Refs Address Size Name\n 1 4 0xffff 1 kernel\n' > "$FAKE/kldv-none"
cp "$FAKE/kldv-good" "$FAKE/kldv"
echo 0 > "$FAKE/refused"
# rc_run <name> <rc script> <probe>: run the one-shot, print its run directory.
# RC_UNSET_SHUTDOWN=1 omits the override for the safely substituted G3 copy.
rc_run() {
	_n=$1; _rc=$2; _pr=$3
	rm -rf "$FAKE/logs-$_n"; mkdir -p "$FAKE/logs-$_n"
	: > "$FAKE/dead-man.log"
	set --
	if [ "${RC_UNSET_SHUTDOWN:-0}" != 1 ]; then
		set -- prime_import_testboot_shutdown="${RC_STUB:-$prime_import_testboot_shutdown}"
	fi
	if [ -n "${RC_AUTOBOOT:-}" ]; then
		set -- "$@" autoboot="$RC_AUTOBOOT"
	fi
	env -u prime_import_testboot_shutdown PATH="$SENT:$FAKE/bin:$PATH" PRIME_STUB_LOG="$FAKE/dead-man.log" \
	    PRIME_STUB_REFUSE="$FAKE/shutdown-refuse" TEST_CHILD="$TEST_CHILD" TEST_PIDS="$TEST_PIDS" \
	    prime_import_testboot_logroot="$FAKE/logs-$_n" \
	    prime_import_testboot_probe="$_pr" prime_import_testboot_log="$FAKE/rc-$_n.log" \
	    prime_import_testboot_src=/dev/null prime_import_testboot_dst=/dev/null \
	    prime_import_testboot_loops=4 prime_import_testboot_probe_timeout=${RC_PROBE_TIMEOUT:-60} prime_import_testboot_loop_timeout=${RC_LOOP_TIMEOUT:-20} prime_import_testboot_deadman=${RC_DEADMAN:-60} prime_import_testboot_lockfile="$FAKE/noshutdown" prime_import_testboot_version="$FAKE/version" prime_import_testboot_linuxroot="$FAKE/none" \
	    prime_import_testboot_cudarun="$FAKE/none" prime_import_testboot_marker="$FAKE/marker" prime_import_testboot_bectl="$FAKE/bin/bectl" \
	    "$@" timeout 90 sh "$_rc" onestart > "$FAKE/rc-$_n.out" 2>&1
	ls -d "$FAKE/logs-$_n"/prime-import-* 2>/dev/null | head -1
}
pid_is_shutdown() {
	[ "$(ps -o uid= -o comm= -p "$1" 2> /dev/null | tr -d ' ')" = "$(id -u)shutdown" ]
}
rowres() {	# rowres <results.jsonl> <row>: the results of the row, in order
	grep "\"row\":\"$2\"" "$1" | sed 's/.*"result":"\([a-z]*\)".*/\1/' | tr '\n' ' '
}
# a probe that records whether the "running" row was already on disk when it ran
cat > "$FAKE/probe-good" <<PROBEEOF
#!/bin/sh
grep -q '"row":"import","result":"running"' "$FAKE/logs-good"/prime-import-*/results.jsonl && echo seen > "$FAKE/running-seen"
[ -e "$FAKE/sync-at-probe" ] || wc -l < "$FAKE/sync.log" | tr -d ' ' > "$FAKE/sync-at-probe"
echo '{"import":0,"addfb":0}'
exit 0
PROBEEOF
printf '#!/bin/sh\nexit 1\n' > "$FAKE/probe-bad"
chmod +x "$FAKE/probe-good" "$FAKE/probe-bad"

d=$(rc_run good "$KIT/prime_import_testboot" "$FAKE/probe-good")
if [ -n "$d" ] && [ -f "$d/results.jsonl" ]; then
	r=$(rowres "$d/results.jsonl" import)
	[ "$r" = "running pass " ] && ok "(f2) a good probe: import goes running, then pass" || bad "(f2) good probe: import rows are '$r'"
	[ -f "$FAKE/running-seen" ] && ok "(f2) the running row is on disk before the probe starts (a panic leaves evidence)" || bad "(f2) the running row was not written before the probe"
	grep '"row":"kit-version"' "$d/results.jsonl" | grep -q 'kit commit abcdef0123' && ok "(f2) the run records which kit commit it is (kit-version row)" || bad "(f2) no kit-version row with the commit"
	[ "$(rowres "$d/results.jsonl" done)" = "info " ] && ok "(f2) a finished run ends with a done row" || bad "(f2) no done row"
	[ "$(rowres "$d/results.jsonl" dirty-refused)" = "pass " ] && ok "(f2) the tripwire counter reads 0: dirty-refused passes" || bad "(f2) dirty-refused rows: $(rowres "$d/results.jsonl" dirty-refused)"
	sh "$KIT/summarize.sh" "$d" > "$TMPD/sum-good.txt" 2>&1; rc=$?
	[ "$rc" -eq 0 ] && ok "(f2) summarize.sh: a complete run passes" || bad "(f2) summarize.sh rc=$rc: $(grep -v "^pass\|^info\|^skip" "$TMPD/sum-good.txt" | tr "\n" " ")"
else
	bad "(f2) the rc script did not record a run: $(head -5 "$FAKE/rc-good.out" | tr '\n' ' ')"
fi
echo 2 > "$FAKE/refused"
d=$(rc_run trip "$KIT/prime_import_testboot" "$FAKE/probe-good")
if [ -n "$d" ] && [ -f "$d/results.jsonl" ]; then
	[ "$(rowres "$d/results.jsonl" dirty-refused)" = "fail " ] && ok "(f2) a nonzero tripwire counter is a fail row" || bad "(f2) dirty-refused with the counter at 2: '$(rowres "$d/results.jsonl" dirty-refused)'"
	sh "$KIT/summarize.sh" "$d" > /dev/null 2>&1; [ $? -eq 1 ] && ok "(f2) summarize.sh: a tripped counter fails the run" || bad "(f2) summarize.sh ignores the tripped counter"
else
	bad "(f2) no results for the tripwire run"
fi
rm -f "$FAKE/refused"
d=$(rc_run blind "$KIT/prime_import_testboot" "$FAKE/probe-good")
[ "$(rowres "$d/results.jsonl" dirty-refused)" = "fail " ] && ok "(f2) an unreadable tripwire after a passed import is a fail row, not a pass" || bad "(f2) unreadable tripwire rows: '$(rowres "$d/results.jsonl" dirty-refused)'"
echo 0 > "$FAKE/refused"
d=$(rc_run nop "$KIT/prime_import_testboot" "$FAKE/no-such-probe")
if [ -n "$d" ] && [ -f "$d/results.jsonl" ]; then
	sh "$KIT/summarize.sh" "$d" > /dev/null 2>&1; [ $? -eq 3 ] && ok "(f2) summarize.sh: a run that skipped the import is incomplete (exit 3), not a pass" || bad "(f2) summarize.sh passes a run that tested nothing"
	r=$(rowres "$d/results.jsonl" import)
	case $r in
	*skip*) ok "(f2) no probe is recorded as skip" ;;
	*) bad "(f2) no probe is recorded as '$r', not skip" ;;
	esac
	case $r in *pass*) bad "(f2) no probe is recorded as a pass" ;; *) ok "(f2) no probe is never a pass" ;; esac
	[ -z "$(rowres "$d/results.jsonl" wire-count-stable | tr -d ' ')" ] && ok "(f2) no wire-count row is made up without a probe" || bad "(f2) a wire-count row exists without a probe"
else
	bad "(f2) no results for the no-probe run: $(head -5 "$FAKE/rc-nop.out" | tr '\n' ' ')"
fi
d=$(rc_run bad "$KIT/prime_import_testboot" "$FAKE/probe-bad")
if [ -n "$d" ] && [ -f "$d/results.jsonl" ]; then
	r=$(rowres "$d/results.jsonl" import)
	[ "$r" = "running fail " ] && ok "(f2) a failing probe is recorded as fail" || bad "(f2) failing probe: import rows '$r'"
	sh "$KIT/summarize.sh" "$d" > /dev/null 2>&1; rc=$?
	[ "$rc" -eq 1 ] && ok "(f2) summarize.sh: a run with a fail is a failure" || bad "(f2) summarize.sh on a failed run: rc=$rc"
else
	bad "(f2) no results for the failing-probe run"
fi
# a run that died (panic): the last row is a running row and there is no done row
printf '%s\n' '{"row":"stack","result":"pass","detail":"x"}' '{"row":"import","result":"running","detail":"x"}' > "$TMPD/died.jsonl"
sh "$KIT/summarize.sh" "$TMPD/died.jsonl" > "$TMPD/sum-died.txt" 2>&1; rc=$?
if [ "$rc" -eq 1 ] && grep -q 'stopped in step "import"' "$TMPD/sum-died.txt" && grep -q 'no final "done" row' "$TMPD/sum-died.txt"; then
	ok "(f2) summarize.sh: a run that died in the import step fails and names the step"
else
	bad "(f2) summarize.sh on a died run: rc=$rc $(cat "$TMPD/sum-died.txt")"
fi
printf '%s\n' '{"row":"import","result":"pass","detail":"x"}' '{"row":"wire-count-stable","result":"skip","detail":"x"}' '{"row":"guard-order","result":"pass","detail":"x"}' '{"row":"done","result":"info","detail":"x"}' > "$TMPD/nowire.jsonl"
sh "$KIT/summarize.sh" "$TMPD/nowire.jsonl" > /dev/null 2>&1; [ $? -eq 3 ] && ok "(f2) summarize.sh: a run whose wire row was not a pass is incomplete (exit 3)" || bad "(f2) summarize.sh passes a run that did not measure the wiring"
printf '%s\n' '{"row":"import","result":"pass","detail":"x"}' '{"row":"wire-count-stable","result":"pass","detail":"x"}' '{"row":"guard-order","result":"pass","detail":"x"}' '{"row":"deadman","result":"info","detail":"armed"}' '{"row":"deadman","result":"fail","detail":"not pending"}' '{"row":"deadman","result":"info","detail":"cancelled"}' '{"row":"done","result":"info","detail":"x"}' > "$TMPD/earlyfail.jsonl"
sh "$KIT/summarize.sh" "$TMPD/earlyfail.jsonl" > "$TMPD/sum-early.txt" 2>&1; rc=$?
[ "$rc" -eq 1 ] && grep -q 'failed earlier in the run' "$TMPD/sum-early.txt" && ok "(f2) summarize.sh: a row that failed and was followed by an info row is still a failure" || bad "(f2) summarize.sh passes a row that failed earlier (rc=$rc)"
: > "$TMPD/empty.jsonl"
sh "$KIT/summarize.sh" "$TMPD/empty.jsonl" > /dev/null 2>&1; [ $? -eq 1 ] && ok "(f2) summarize.sh: an empty run fails" || bad "(f2) summarize.sh accepts an empty run"
sh "$KIT/summarize.sh" > /dev/null 2>&1; [ $? -eq 2 ] && ok "(f2) summarize.sh: no argument is a usage error" || bad "(f2) summarize.sh usage"
sh "$KIT/summarize.sh" /nonexistent > /dev/null 2>&1; [ $? -eq 2 ] && ok "(f2) summarize.sh: an unreadable file is a usage error" || bad "(f2) summarize.sh unreadable"

# the dead-man reboot: foreground arm, exact-pid cancel, decoy untouched, off at 0
"$TEST_CHILD/shutdown" 300 &
_decoy=$!
printf '%s\n' "$_decoy" >> "$TEST_PIDS"
d=$(rc_run exact "$KIT/prime_import_testboot" "$FAKE/probe-good")
_armed_pid=$(sed -n 's/.*\[pid \([0-9][0-9]*\)\].*/\1/p' "$d/deadman.txt" 2> /dev/null | head -1)
case $_armed_pid in
''|*[!0-9]*) bad "(f2) the foreground stub printed no exact dead-man pid" ;;
*)
	# the pid was started by the stub (so it was a real child, not a vacuous pass), the row says it was confirmed as a shutdown when armed
	if grep -qx "$_armed_pid" "$TEST_PIDS" && grep '"row":"deadman"' "$d/results.jsonl" | head -1 | grep -q "pending as pid $_armed_pid" &&
	    ! pid_is_shutdown "$_armed_pid" && pid_is_shutdown "$_decoy"; then
		ok "(f2) cancel kills the recorded pid $_armed_pid and leaves same-name decoy $_decoy alive"
	else
		bad "(f2) exact-pid cancel: armed pid '$_armed_pid', decoy '$_decoy'"
	fi
	;;
esac
kill "$_decoy" 2> /dev/null || :
wait "$_decoy" 2> /dev/null || :
if grep -q 'shutdown -r +60' "$FAKE/dead-man.log" 2>/dev/null &&
    grep '"row":"deadman"' "$d/results.jsonl" | head -1 | grep -q "pending as pid $_armed_pid"; then
	ok "(f2) the dead-man timer is armed for 60 minutes in the foreground and confirmed by pid"
else
	bad "(f2) no confirmed dead-man reboot was armed: $(cat "$FAKE/dead-man.log" 2>/dev/null)"
fi
case $(rowres "$d/results.jsonl" deadman) in "info info ") ok "(f2) the arm and the cancel are both recorded" ;; *) bad "(f2) deadman rows: '$(rowres "$d/results.jsonl" deadman)'" ;; esac
grep '"row":"deadman"' "$d/results.jsonl" | head -1 | grep -q 'a stubbed shutdown is used' &&
    ok "(f2) the arm row says that a stubbed shutdown is used" || bad "(f2) the arm row does not identify the stub"
d=$(RC_DEADMAN=0 rc_run nodead "$KIT/prime_import_testboot" "$FAKE/probe-good")
[ ! -s "$FAKE/dead-man.log" ] && ok "(f2) with the dead-man set to 0 nothing is armed" || bad "(f2) a dead-man was armed with the variable at 0"
# the unload order: the guard listed before nvidia_drm passes; after, absent or no driver does not
d=$(rc_run orderok "$KIT/prime_import_testboot" "$FAKE/probe-good")
[ "$(rowres "$d/results.jsonl" guard-order)" = "pass " ] && [ -s "$d/kldstat-v.txt" ] && ok "(f2) the guard listed before nvidia_drm passes the guard-order row, and kldstat -v is kept" || bad "(f2) guard-order with the good listing: '$(rowres "$d/results.jsonl" guard-order)'"
sh "$KIT/summarize.sh" "$d" > /dev/null 2>&1; [ $? -eq 0 ] || bad "(f2) summarize.sh does not pass a run whose unload order is right"
for v in bad:fail noguard:fail none:skip; do
	cp "$FAKE/kldv-${v%%:*}" "$FAKE/kldv"
	d=$(rc_run "order${v%%:*}" "$KIT/prime_import_testboot" "$FAKE/probe-good")
	[ "$(rowres "$d/results.jsonl" guard-order)" = "${v##*:} " ] && ok "(f2) unload order '${v%%:*}': the row is ${v##*:}" || bad "(f2) unload order '${v%%:*}': rows '$(rowres "$d/results.jsonl" guard-order)'"
	sh "$KIT/summarize.sh" "$d" > /dev/null 2>&1; [ $? -ne 0 ] && ok "(f2) summarize.sh does not pass a run with unload order '${v%%:*}'" || bad "(f2) summarize.sh passes a run with unload order '${v%%:*}'"
done
cp "$FAKE/kldv-good" "$FAKE/kldv"
_f="$TMPD/ctl-rc-order"
sed 's/elif \[ "\$gl" -lt "\$dl" \]; then/elif [ "$gl" -gt "$dl" ]; then/' "$KIT/prime_import_testboot" > "$_f"
if cmp -s "$KIT/prime_import_testboot" "$_f"; then
	bad "(f2) control reversed-order-check: the mutation changed nothing (stale test)"
else
	cp "$FAKE/kldv-bad" "$FAKE/kldv"
	_d=$(rc_run morder "$_f" "$FAKE/probe-good")
	[ "$(rowres "$_d/results.jsonl" guard-order)" = "pass " ] && ok "(f2) control: an order check that is reversed passes the bad listing, and is seen by the test above" || bad "(f2) control reversed-order-check: not seen"
	cp "$FAKE/kldv-good" "$FAKE/kldv"
fi
# the dead-man must really be pending: a timer that was requested but is not there is a fail row
touch "$FAKE/shutdown-refuse"
d=$(rc_run nopend "$KIT/prime_import_testboot" "$FAKE/probe-good")
rm -f "$FAKE/shutdown-refuse"
[ "$(rowres "$d/results.jsonl" deadman)" = "fail info " ] && ok "(f2) a dead-man timer that is not pending is one fail row, then the no-pid cancel row" || bad "(f2) not-pending dead-man rows: '$(rowres "$d/results.jsonl" deadman)'"
touch "$FAKE/noshutdown"
d=$(rc_run noshut "$KIT/prime_import_testboot" "$FAKE/probe-good")
rm -f "$FAKE/noshutdown"
[ "$(rowres "$d/results.jsonl" deadman)" = "fail info " ] && ok "(f2) a dead-man timer with the noshutdown lock is a fail row" || bad "(f2) noshutdown dead-man rows: '$(rowres "$d/results.jsonl" deadman)'"
touch "$FAKE/shutdown-refuse"
d=$(rc_run nocancel "$KIT/prime_import_testboot" "$FAKE/probe-good")
rm -f "$FAKE/shutdown-refuse"
grep '"row":"deadman"' "$d/results.jsonl" | tail -1 | grep -q 'no dead-man timer was found to cancel' && ok "(f2) a cancel that finds no timer says so, it does not claim success" || bad "(f2) cancel without a timer: '$(grep '"row":"deadman"' "$d/results.jsonl" | tail -1 | cut -c1-120)'"
# the sync after a running row is real: the sync count at the first probe falls by one without it
rm -f "$FAKE/sync.log" "$FAKE/sync-at-probe"; : > "$FAKE/sync.log"
d=$(rc_run syncgood "$KIT/prime_import_testboot" "$FAKE/probe-good")
_sg=$(cat "$FAKE/sync-at-probe" 2>/dev/null)
rm -f "$FAKE/sync.log" "$FAKE/sync-at-probe"; : > "$FAKE/sync.log"
sed '/^running()/,/^}/s/^\tsync$/\t:/' "$KIT/prime_import_testboot" > "$TMPD/ctl-rc-nosync"
if cmp -s "$KIT/prime_import_testboot" "$TMPD/ctl-rc-nosync"; then
	bad "(f2) control running-without-sync: the mutation changed nothing (stale test)"
else
	d=$(rc_run syncbad "$TMPD/ctl-rc-nosync" "$FAKE/probe-good")
	_sb=$(cat "$FAKE/sync-at-probe" 2>/dev/null)
	if [ -n "$_sg" ] && [ -n "$_sb" ] && [ "$_sb" -lt "$_sg" ]; then
		ok "(f2) control: a running() without its sync is seen (syncs at the first probe: $_sg, without: $_sb)"
	else
		bad "(f2) control running-without-sync: not seen ($_sg vs $_sb)"
	fi
fi
rm -f "$FAKE/sync-at-probe"
# the dead-man outlasts the bounded worst case of the run (the defaults, from the script itself)
_dm=$(sed -n 's/^: "${prime_import_testboot_deadman:=\([0-9]*\)}".*/\1/p' "$KIT/prime_import_testboot")
_pt=$(sed -n 's/^: "${prime_import_testboot_probe_timeout:=\([0-9]*\)}".*/\1/p' "$KIT/prime_import_testboot")
_lt=$(sed -n 's/^: "${prime_import_testboot_loop_timeout:=\([0-9]*\)}".*/\1/p' "$KIT/prime_import_testboot")
_lp=$(sed -n 's/^: "${prime_import_testboot_loops:=\([0-9]*\)}".*/\1/p' "$KIT/prime_import_testboot")
_cu=$(sed -n 's/.*timeout -k 5 \([0-9]*\) sh \$CUDARUN.*/\1/p' "$KIT/prime_import_testboot")
_vk=$(sed -n 's/.*timeout -k 5 \([0-9]*\) \$LINUXROOT.*vulkaninfo.*/\1/p' "$KIT/prime_import_testboot")
_worst=$(( (_pt + 5) + _lp * (_lt + 5) + (_pt + 5) + (_cu + 5) + (_vk + 5) ))
[ -n "$_cu" ] && [ -n "$_vk" ] || bad "(f2) the CUDA and Vulkan timeouts have no -k, or cannot be read from the script"
if [ -n "$_dm" ] && [ $((_dm * 60)) -gt "$_worst" ]; then
	ok "(f2) the dead-man timer ($_dm minutes) outlasts the bounded worst case of the run ($((_worst / 60)) minutes, without the Wayfire command)"
else
	bad "(f2) the dead-man timer ('$_dm' minutes) does not outlast the worst case ($_worst s)"
fi
d=$(RC_DEADMAN=abc rc_run baddead "$KIT/prime_import_testboot" "$FAKE/probe-good")
[ "$(rowres "$d/results.jsonl" deadman)" = "fail " ] && ok "(f2) a malformed dead-man value is a fail row, not a silent disable" || bad "(f2) malformed dead-man rows: '$(rowres "$d/results.jsonl" deadman)'"
rm -f "$FAKE/dead-man.log"
d=$(RC_DEADMAN=00 rc_run zerodead2 "$KIT/prime_import_testboot" "$FAKE/probe-good")
[ ! -s "$FAKE/dead-man.log" ] && ok "(f2) a dead-man value of 00 disables the timer like 0, it does not restart the machine at once" || bad "(f2) a dead-man value of 00 armed a timer: $(cat "$FAKE/dead-man.log")"
# the reverse probe (the sixth call of a run with 4 loops) that hangs is stopped and says so
rm -f "$FAKE/count"
printf '#!/bin/sh\nn=$(cat "%s/count" 2>/dev/null || echo 0)\nn=$((n + 1))\necho $n > "%s/count"\necho "{\\"import\\":0,\\"addfb\\":0}"\n[ $n -ge 6 ] && sleep 6\nexit 0\n' "$FAKE" "$FAKE" > "$FAKE/probe-revhang"
chmod +x "$FAKE/probe-revhang"
d=$(RC_PROBE_TIMEOUT=2 rc_run revhang "$KIT/prime_import_testboot" "$FAKE/probe-revhang")
if [ "$(rowres "$d/results.jsonl" reverse)" = "running fail " ] && grep '"row":"reverse"' "$d/results.jsonl" | grep -q 'did not finish in 2 seconds'; then
	ok "(f2) a reverse probe that hangs is stopped and the row is a fail that says so"
else
	bad "(f2) reverse hang: $(grep '"row":"reverse"' "$d/results.jsonl" | tail -1 | cut -c1-160)"
fi
rm -f "$FAKE/count"
_f="$TMPD/ctl-rc-norevtimeout"
sed 's/timeout -k 5 "$prime_import_testboot_probe_timeout" "$PROBE" --jsonl -s 256x256/"$PROBE" --jsonl -s 256x256/' "$KIT/prime_import_testboot" > "$_f"
if cmp -s "$KIT/prime_import_testboot" "$_f"; then
	bad "(f2) control no-reverse-timeout: the mutation changed nothing (stale test)"
else
	_d=$(RC_PROBE_TIMEOUT=2 rc_run mrevhang "$_f" "$FAKE/probe-revhang")
	[ "$(rowres "$_d/results.jsonl" reverse)" = "running fail " ] && bad "(f2) control no-reverse-timeout: the mutant still reports the hang" || ok "(f2) control: a reverse probe without its timeout is seen"
fi
rm -f "$FAKE/count"
# a loop probe that hangs is not a good one, whatever the previous iteration printed
printf '#!/bin/sh\necho "{\\"import\\":0,\\"addfb\\":0}"\n[ $# -eq 5 ] && sleep 6\nexit 0\n' > "$FAKE/probe-loophang"
chmod +x "$FAKE/probe-loophang"
d=$(RC_PROBE_TIMEOUT=30 RC_LOOP_TIMEOUT=2 rc_run loophang "$KIT/prime_import_testboot" "$FAKE/probe-loophang")
if [ "$(rowres "$d/results.jsonl" wire-count-stable)" = "running fail " ] && grep -q 'only 0 of 4 loop probes' "$d/results.jsonl"; then
	ok "(f2) loop probes that hang are not counted as good"
else
	bad "(f2) loop hang: wire-count-stable rows '$(rowres "$d/results.jsonl" wire-count-stable)'"
fi
# a hanging probe is stopped by its timeout and recorded as a fail
printf '#!/bin/sh\nsleep 6\necho "{\\"import\\":0,\\"addfb\\":0}"\nexit 0\n' > "$FAKE/probe-hang"
chmod +x "$FAKE/probe-hang"
d=$(RC_PROBE_TIMEOUT=2 RC_LOOP_TIMEOUT=2 rc_run hang "$KIT/prime_import_testboot" "$FAKE/probe-hang")
if [ -n "$d" ] && [ "$(rowres "$d/results.jsonl" import)" = "running fail " ] && grep -q 'did not finish in 2 seconds' "$d/results.jsonl"; then
	ok "(f2) a probe that hangs is stopped by its timeout and recorded as a fail that says so"
else
	bad "(f2) hanging probe: import rows '$(rowres "$d/results.jsonl" import)'"
fi
# (f2) controls: each planted rc defect must be seen by the runs above
mut_rc() {	# mut_rc <name> <sed> <probe> <import rows that must NOT appear (case pattern)>
	_f="$TMPD/ctl-rc-$1"
	sed -e "$2" "$KIT/prime_import_testboot" > "$_f"
	if cmp -s "$KIT/prime_import_testboot" "$_f"; then bad "(f2) control $1: the mutation changed nothing (stale test)"; return; fi
	_d=$(rc_run "m$1" "$_f" "$3")
	_r=$(rowres "$_d/results.jsonl" import)
	case $_r in
	$4) ok "(f2) control: mutant $1 is seen (import rows '$_r')" ;;
	*) bad "(f2) control $1: the mutant records '$_r', as the good rc would" ;;
	esac
}
mut_rc no-probe-pass 's/row import skip "no prime_import_probe/row import pass "no prime_import_probe/' "$FAKE/no-such-probe" '*pass*'
mut_rc probe-fail-pass 's/row import fail "prime_import_probe exited/row import pass "prime_import_probe exited/' "$FAKE/probe-bad" '*pass*'
mut_hang() {	# mut_hang <name> <sed>: the hanging probe must still be stopped
	_f="$TMPD/ctl-rc-$1"
	sed -e "$2" "$KIT/prime_import_testboot" > "$_f"
	if cmp -s "$KIT/prime_import_testboot" "$_f"; then bad "(f2) control $1: the mutation changed nothing (stale test)"; return; fi
	_d=$(RC_PROBE_TIMEOUT=2 RC_LOOP_TIMEOUT=2 rc_run "m$1" "$_f" "$FAKE/probe-hang")
	case $(rowres "$_d/results.jsonl" import) in
	*fail*) bad "(f2) control $1: the mutant still stops the hanging probe" ;;
	*) ok "(f2) control: mutant $1 is seen (the hanging probe is not stopped)" ;;
	esac
}
mut_hang no-import-timeout 's/timeout -k 5 "$prime_import_testboot_probe_timeout" "$PROBE" --jsonl -s 64x64/"$PROBE" --jsonl -s 64x64/'
rm -f "$FAKE/dead-man.log"
sed 's/^	deadman_arm$/	:/' "$KIT/prime_import_testboot" > "$TMPD/ctl-rc-nodead"
if cmp -s "$KIT/prime_import_testboot" "$TMPD/ctl-rc-nodead"; then
	bad "(f2) control no-deadman-arm: the mutation changed nothing (stale test)"
else
	rc_run mnodead "$TMPD/ctl-rc-nodead" "$FAKE/probe-good" > /dev/null
	grep -q 'shutdown -r' "$FAKE/dead-man.log" 2>/dev/null && bad "(f2) control no-deadman-arm: the mutant still arms it" || ok "(f2) control: a rc without the dead-man arm is seen"
fi
_f="$TMPD/ctl-rc-oldloop"
sed 's/if \[ \$? -eq 0 \] \&\& tail -1 "\$OUT\/probe-loop-one.jsonl"/if tail -1 "$OUT\/probe-loop-one.jsonl"/' "$KIT/prime_import_testboot" > "$_f"
if cmp -s "$KIT/prime_import_testboot" "$_f"; then
	bad "(f2) control loop-ignores-exit: the mutation changed nothing (stale test)"
else
	_d=$(RC_PROBE_TIMEOUT=30 RC_LOOP_TIMEOUT=2 rc_run moldloop "$_f" "$FAKE/probe-loophang")
	[ "$(rowres "$_d/results.jsonl" wire-count-stable)" = "running pass " ] && ok "(f2) control: a loop that counts a timed-out probe as good is seen" || bad "(f2) control loop-ignores-exit: not seen ('$(rowres "$_d/results.jsonl" wire-count-stable)')"
fi
mut_rc no-running-row 's/^	running import .*$/	:/' "$FAKE/probe-good" 'pass '

