#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# console_knobs_test.sh - every writable or tunable knob of vt_share and
# nvidia_console has a <knob>_values entry in the source and in its manual
# page, the strict readers log what they refuse, and the number words are
# named.  A planted copy that drops one entry must be caught.
#
# Run: sh tests/console_knobs_test.sh   (TMPDIR defaults to <repo>/tmp; an explicit TMPDIR is honored)

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd -P)
TMPDIR=${TMPDIR:-$REPO/tmp}
mkdir -p "$TMPDIR" || exit 99
export TMPDIR
W=$(mktemp -d "$TMPDIR/console-knobs-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT INT TERM
FAIL=0
ok() { printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }

# knobs SRC: the knob names registered read-write or as tunables.
knobs() {
	awk '
	/SYSCTL_ADD_(PROC|STRING|INT|U32)/ { want = 1; text = "" }
	want { text = text $0 }
	want && /;[ \t]*$/ {
		if (text ~ /CTLFLAG_RW|CTLFLAG_RDTUN/ && match(text, /"[a-z_]+"/)) {
			k = substr(text, RSTART + 1, RLENGTH - 2)
			if (k !~ /_values$/) print k
		}
		want = 0
	}' "$1"
}

# missing_values SRC: knobs of SRC with no "<knob>_values" registration.
missing_values() {
	for k in $(knobs "$1"); do
		grep -q "\"${k}_values\"" "$1" || echo "$k"
	done
}

check() { # check LABEL SRC MAN PREFIX
	_k=$(knobs "$2" | tr '\n' ' ')
	[ -n "$_k" ] && ok "$1 knobs found: $_k" || bad "$1: no knobs found"
	_m=$(missing_values "$2" | tr '\n' ' ')
	[ -z "$_m" ] && ok "$1: every knob has a _values entry" || bad "$1: no _values for: $_m"
	for k in $(knobs "$2"); do
		if grep -q "$4\.${k}_values" "$3"; then
			ok "$1: man page documents ${k}_values"
		else
			bad "$1: man page lacks $4.${k}_values"
		fi
	done
}

# A module is several files: the checks read one concatenation of its sources.
VS=$W/vt-share-all.c
NC=$W/nvidia-console-all.c
cat "$REPO"/src/vt-share/vt_share.c "$REPO"/src/vt-share/vs_*.c > "$VS"
cat "$REPO"/src/nvidia-console/nvidia_console.c "$REPO"/src/nvidia-console/nvc_*.c > "$NC"
check vt_share "$VS" "$REPO/man/vt_share.4" kern.vt.share
check nvidia_console "$NC" "$REPO/man/nvidia_console.4" hw.nvidia_console

# Negative controls: drop one entry, the check must notice.
sed '/"scale_values"/d' "$VS" > "$W/vs-planted.c"
if [ "$(missing_values "$W/vs-planted.c")" = "scale" ]; then
	ok "planted copy without scale_values is caught"
else
	bad "planted copy without scale_values was not caught"
fi
sed '/"mode_values"/d' "$NC" > "$W/nc-planted.c"
if [ "$(missing_values "$W/nc-planted.c")" = "mode" ]; then
	ok "planted copy without mode_values is caught"
else
	bad "planted copy without mode_values was not caught"
fi

# Named values: no bare limit in the parsers and the allocator.
if grep -q '16384' "$REPO/src/nvidia-console/nvidia_console_policy.c" "$VS"; then
	bad "a bare 16384 is left in the console sources"
else
	ok "no bare 16384 in the console sources"
fi
if grep -q "enum ncp_enable" "$REPO/src/nvidia-console/nvidia_console_policy.h" &&
    grep -q "NCP_ENABLE_ON" "$NC"; then
	ok "nvidia_console enable has named states"
else
	bad "nvidia_console enable has no named states"
fi
# An enable value outside the accepted words is refused with the words listed.
if grep -q 'invalid hw.nvidia_console.enable' "$NC" &&
    grep -q 'NCP_ENABLE_VALUES' "$NC" &&
    ! grep -q 'TUNABLE_INT_FETCH("hw.nvidia_console.enable"' "$NC"; then
	ok "an invalid enable value is refused and logged"
else
	bad "an invalid enable value is not logged"
fi

# The schema's canvas bounds are the core's limits.
mw=$(sed -n 's/^#define VSC_CANVAS_MAX_WIDTH[[:space:]]*//p' "$REPO/src/vt-share/vt_share_core.h")
mh=$(sed -n 's/^#define VSC_CANVAS_MAX_HEIGHT[[:space:]]*//p' "$REPO/src/vt-share/vt_share_core.h")
if grep -q "\"width\": {\"type\": \"integer\", \"minimum\": 0, \"maximum\": $mw}" "$REPO/schema/vt-share-status-1.schema.json" &&
    grep -q "\"height\": {\"type\": \"integer\", \"minimum\": 0, \"maximum\": $mh}" "$REPO/schema/vt-share-status-1.schema.json"; then
	ok "schema canvas bounds equal VSC_CANVAS_MAX_WIDTH and VSC_CANVAS_MAX_HEIGHT"
else
	bad "schema canvas bounds differ from the core limits ($mw x $mh)"
fi

# body NAME FILE: the text of the function NAME (from its name line to the
# closing brace in column one).
body() {
	awk -v n="$1" '$0 ~ "^" n "\\(" { on = 1 } on { print } on && /^}/ { exit }' "$2"
}
# The wiring of the provider: a rescan consults the plan, a yield gives up
# ownership, a failed unregister keeps the memory and refuses the unload, the
# validated knobs are not fetched again.
if body nvc_rescan_task_fn "$NC" | grep -q 'ncp_rescan_plan' &&
    body nvc_rescan_task_fn "$NC" | grep -q 'NCP_RESCAN_DEFER'; then
	ok "a rescan consults ncp_rescan_plan and defers while yielded"
else
	bad "nvc_rescan_task_fn does not consult ncp_rescan_plan"
fi
if body nvc_yield "$NC" | grep -q 'gpu->owns, 0' &&
    body nvc_yield "$NC" | grep -q 'gpu->console_owner, 0' &&
    body nvc_yield "$NC" | grep -q 'ncp_slots_yield'; then
	ok "a yield goes through the head slots and clears ownership"
else
	bad "nvc_yield keeps ownership it gave up or bypasses the head slots"
fi
if body nvc_stop_gpu "$NC" | grep -q 'ncp_slots_retire' &&
    body nvc_stop_gpu "$NC" | grep -q 'nvc_modeset_off(gpu) != 0' &&
    body nvc_stop_gpu "$NC" | grep -q 'return (EBUSY)' &&
    body nvc_unload "$NC" | grep -q "nvc_stop_gpu(&nvc_gpu\[index\]) != 0"; then
	ok "a failed unregister keeps the memory and refuses the unload"
else
	bad "a failed unregister is not handled"
fi
if [ "$(grep -c 'CTLFLAG_NOFETCH' "$NC")" -ge 2 ]; then
	ok "the validated tunables are not fetched a second time"
else
	bad "a validated tunable is fetched again by its sysctl"
fi
# The knobs exist at load whatever the enable state: the sysctls are
# published before the enable check, and an unload frees them when the
# provider never started.
sysctl_line=$(body nvc_load "$NC" | grep -n 'nvc_sysctl_init' | head -1 | cut -d: -f1)
enable_line=$(body nvc_load "$NC" | grep -n 'NCP_ENABLE_OFF' | head -1 | cut -d: -f1)
if [ -n "$sysctl_line" ] && [ -n "$enable_line" ] && [ "$sysctl_line" -lt "$enable_line" ]; then
	ok "the sysctls are published before the enable check"
else
	bad "the sysctls are published only when enabled"
fi
if body nvc_unload_event "$NC" | grep -q 'sysctl_ctx_free'; then
	ok "an unload frees the sysctls of a provider that never started"
else
	bad "an unload leaks the sysctls of a disabled provider"
fi

# The unload closes the gate before it drains, a refusal reopens it and
# replays what it refused, and every queueing goes through the gate.
gate_check() { # gate_check FN FILE GATE REPLAY
	_fn=$1; _file=$2; _gate=$3; _replay=$4
	_close=$(body "$_fn" "$_file" | grep -n "^[[:space:]]*vsc_gate_close(&$_gate)" | head -1 | cut -d: -f1)
	_drain=$(body "$_fn" "$_file" | grep -n 'taskqueue_drain\|nvc_drain_tasks' | head -1 | cut -d: -f1)
	if [ -n "$_close" ] && [ -n "$_drain" ] && [ "$_close" -lt "$_drain" ]; then
		ok "$_fn closes the gate before the drain"
	else
		bad "$_fn does not close the gate before draining"
	fi
	if body "$_fn" "$_file" | grep -q "vsc_gate_open(&$_gate)" &&
	    body "$_fn" "$_file" | grep -q "$_replay"; then
		ok "$_fn reopens the gate on a refusal and replays what it refused"
	else
		bad "$_fn does not reopen the gate and replay after a refusal"
	fi
}
gate_check nvc_unload "$NC" nvc_gate nvc_replay_refused
gate_check vs_unload "$VS" vs_gate vs_schedule_rebuild
# A refused nvc unload replays whatever the gate counted (work queued before
# the close skipped itself, uncounted); a vt_share unload gives the backend
# back, and checks the answer, before it frees or hides anything.
if ! body nvc_unload "$NC" | grep -B2 'nvc_replay_refused()' | grep -q 'if ('; then
	ok "a refused nvc unload replays unconditionally"
else
	bad "a refused nvc unload replays only on a nonzero refusal count"
fi
rel=$(body vs_unload "$VS" | grep -n 'vsc_backend_release(' | head -1 | cut -d: -f1)
loaded0=$(body vs_unload "$VS" | grep -n 'vs_loaded = 0' | head -1 | cut -d: -f1)
sysfree=$(body vs_unload "$VS" | grep -n 'sysctl_ctx_free(&sc->vs_sysctl)' | tail -1 | cut -d: -f1)
if [ -n "$rel" ] && [ "$rel" -lt "$loaded0" ] && [ "$rel" -lt "$sysfree" ] &&
    ! grep -q '(void)vt_deallocate' "$VS"; then
	ok "vt_share gives the vt backend back before it tears anything down"
else
	bad "vt_share unload ignores or delays the vt_deallocate result"
fi
for pair in "nvc_gate_enqueue:$NC" "vs_gate_enqueue:$VS"; do
	fn=${pair%%:*}; file=${pair#*:}
	if body "$fn" "$file" | grep -q 'taskqueue_enqueue' &&
	    [ "$(grep -c 'taskqueue_enqueue' "$file")" -eq 1 ]; then
		ok "$fn holds the only enqueue of its module"
	else
		bad "$file queues work outside $fn, or $fn queues nothing"
	fi
done
for pair in "nvc_event_callback:$NC:nvc_gate" "nvc_reclaim:$NC:nvc_gate" \
    "vs_schedule_rebuild:$VS:vs_gate"; do
	fn=${pair%%:*}; rest=${pair#*:}; file=${rest%%:*}; gate=${rest##*:}
	if body "$fn" "$file" | grep -q "vsc_gate_submit(&$gate"; then
		ok "$fn queues through the gate"
	else
		bad "$fn bypasses the gate"
	fi
done
if ! grep -q 'nvc_unloading' "$NC"; then
	ok "the gate is the only unload state of nvidia_console"
else
	bad "nvidia_console keeps a second unload flag"
fi
if ! body nvc_unload "$NC" | grep -q 'mtx_destroy(&nvc_gate_lock)' &&
    ! body vs_unload "$VS" |
    grep -q 'mtx_destroy(&vs_gate_lock)'; then
	ok "an unload leaves the gate locks alone (a producer may still take them)"
else
	bad "an unload destroys a gate lock a producer can still take"
fi
# vt_share: the write path is out before the canvas is freed, and a write that
# lost the race builds nothing.
sysctl_free=$(body vs_unload "$VS" | grep -n 'sysctl_ctx_free(&sc->vs_sysctl)' | tail -1 | cut -d: -f1)
canvas_free=$(body vs_unload "$VS" | grep -n 'free((void \*)sc->vs_canvas.fb_vbase' | head -1 | cut -d: -f1)
if [ -n "$sysctl_free" ] && [ -n "$canvas_free" ] && [ "$sysctl_free" -lt "$canvas_free" ] &&
    body vs_sysctl_config "$VS" | grep -q '!sc->vs_loaded'; then
	ok "vt_share frees the sysctls before the canvas and refuses a late write"
else
	bad "a vt_share sysctl write can allocate a canvas after the unload"
fi

# Domain layout: the framework files name no platform; the platform provider
# lives under platform/<vendor>/<product>/ and registers through the set.
if ! grep -rniE 'altra|ampere' "$REPO/src/nvidia-console" --include='*.c' --include='*.h' \
    --exclude-dir=platform >/dev/null; then
	ok "the nvidia_console framework names no platform"
else
	bad "a platform word is in the nvidia_console framework files"
fi
if [ -f "$REPO/src/nvidia-console/platform/ampere/altra/altra_memattr.c" ] &&
    grep -q 'NVC_MEMATTR_PROVIDER' "$REPO/src/nvidia-console/platform/ampere/altra/altra_memattr.c" &&
    [ "$(grep -c 'altra_memattr.c' "$REPO/src/nvidia-console/Makefile")" -eq 1 ]; then
	ok "the platform provider is one file and one build line"
else
	bad "the platform memattr provider is not one file plus one build line"
fi

# Every loader tunable the design document promises is fetched by a module,
# and every one the man pages list is in that document.
for tun in $(sed -n '/^### 12\.1/,/^### 12\.2/p' "$REPO/docs/CONSOLE-SHARING.md" | sed -n 's/^| `\(hw\.[a-z_.]*\)`.*/\1/p' | grep -E '^hw\.(console_share|nvidia_console)\.'); do
	if grep -q "\"$tun\"" "$VS" "$NC"; then
		ok "the documented tunable $tun is fetched"
	else
		bad "the documented tunable $tun is never fetched"
	fi
done
for tun in $(sed -n 's/^\.It Cm \(hw\.[a-z_.]*\)$/\1/p' "$REPO/man/vt_share.4" "$REPO/man/nvidia_console.4"); do
	if grep -q "$tun" "$REPO/docs/CONSOLE-SHARING.md" && grep -q "\"$tun\"" "$VS" "$NC"; then
		ok "the man page tunable $tun is documented and fetched"
	else
		bad "the man page tunable $tun is not both documented and fetched"
	fi
done

# Domain layout: the size budget (the skill domain-layout names the numbers),
# one concern per file.
MAX_C=500 MAX_H=400
over=$(find "$REPO/src/vt-share" "$REPO/src/nvidia-console" "$REPO"/tests/vt_share_*test* \
    "$REPO"/tests/nvidia_console_*test* -name '*.c' -o -name '*.h' |
    xargs wc -l | awk -v c=$MAX_C -v h=$MAX_H '$2 != "total" && (($2 ~ /\.c$/ && $1 > c) || ($2 ~ /\.h$/ && $1 > h))')
if [ -z "$over" ]; then
	ok "every console source is within the size budget (.c $MAX_C, .h $MAX_H)"
else
	bad "over the size budget: $over"
fi

# Our sources and tests carry no scanner suppression marker.
if grep -rnE 'lizard forgives|CPD-OFF|CPD-ON|nosemgrep|NOSONAR|nosec|gitleaks:allow|trivy:ignore' \
    "$REPO/src/vt-share" "$REPO/src/nvidia-console" \
    "$REPO"/tests/vt_share_core_test*.c "$REPO"/tests/vt_share_test* \
    "$REPO"/tests/nvidia_console_policy_test*.c "$REPO"/tests/nvidia_console_test* \
    "$REPO/scripts/build-console.sh" >"$W/markers" 2>&1; then
	bad "a scanner suppression marker is present: $(head -1 "$W/markers")"
else
	ok "no scanner suppression markers"
fi

# The marker check itself catches a planted marker.
printf '/* #lizard forgives -- planted */\n' > "$W/planted.c"
if grep -qE 'lizard forgives|CPD-OFF' "$W/planted.c"; then
	ok "a planted suppression marker is caught"
else
	bad "the suppression marker pattern is broken"
fi

# Every vt_share symbol the provider uses is exported by vt_share.
used=$(grep -ohE '\b(vt_share_[a-z_]+|vsc_[a-z_]+)\(' "$NC" "$REPO/src/nvidia-console/nvidia_console_policy.c" | tr -d '(' | sort -u)
exported=$(sed -n '/^EXPORT_SYMS=/,/^$/p' "$REPO/src/vt-share/Makefile" | tr -d '\\' | tr '\t' ' ')
missing=
for sym in $used; do
	case " $exported " in
	*" $sym "*) ;;
	*) missing="$missing $sym" ;;
	esac
done
if [ -z "$missing" ]; then
	ok "vt_share exports every symbol the provider calls"
else
	bad "vt_share does not export:$missing"
fi

# No cross reference written as bold text.
if grep -n '^\.Cm [a-z_]* Pq' "$REPO/man/vt_share.4" "$REPO/man/nvidia_console.4"; then
	bad "a manual page names a page with Cm and Pq instead of Xr"
else
	ok "manual pages use Xr for cross references"
fi

# The pages lint clean at warning level (a reference to a page that is not
# installed on this machine is style, not a warning).
for page in vt_share nvidia_console; do
	if mandoc -T lint -W warning "$REPO/man/$page.4" >"$W/$page.lint" 2>&1 && [ ! -s "$W/$page.lint" ]; then
		ok "$page.4 is mandoc -T lint -W warning clean"
	else
		bad "$page.4 does not lint clean: $(head -3 "$W/$page.lint")"
	fi
done

[ "$FAIL" -eq 0 ] || exit 1
echo "ok   console knobs test suite"
