#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# gpu_access_test.sh - the behaviour of the REAL
# GPU access check and of the REAL wired memory accounting.
#
# driver/core/gpu-access/nvga_policy.h (the rules), nvga_glue.h (the interface)
# and nvga_glue.c (the kernel glue) are compiled in userland against fakes
# of the kernel (tests/data/nvga_fakes.h) and run: a user without access
# cannot attach a GPU, a jail with only one GPU cannot attach another one,
# and an allocation over a limit is refused cleanly while the host stays up.
# Mutants of the code (a check turned off, a limit not looked at, a charge
# not taken, a charge not given back, ...) must each make the harness fail.
#
# The pins then hold the call sites: the check runs before the RM sees the
# attach, the accounting runs inside the RM's allocation path, and the RM
# nodes are 0660 and owned by a group.
#
# Run: sh tests/gpu_access_test.sh

set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd)
mkdir -p "${TMPDIR:-$REPO/tmp}"
T=$(mktemp -d "${TMPDIR:-$REPO/tmp}/gpu-access.XXXXXXXX")
trap 'rm -rf "$T"' EXIT HUP INT QUIT TERM
. "$TESTSDIR/pins_lib.sh"
rc=0

SRC=$REPO/driver/core/gpu-access
HARNESS=$REPO/tests/data/gpu_access_harness.c
# The glue is one translation unit made of parts (nvga_*.inc, nvga_check.h and nvga_wired.h, included by
# nvga_glue.c); the harness and the mutants work on the text with the parts
# put back in place.
FLAT=$T/nvga_glue_flat.c
awk -v dir="$SRC" '/^#include "nvga_([a-z]*\.inc|check\.h|wired\.h)"$/ { f = $2; gsub(/"/, "", f); while ((getline l < (dir "/" f)) > 0) print l; close(dir "/" f); next } { print }' "$SRC/nvga_glue.c" > "$FLAT"
SCENARIOS="access jail wired wired-jail rctl nodes kernel groups rmgate slots slots-atomic identity sysctl refusals bigbytes format adversarial policy failclosed gate fdpass jailreuse maxclients"

# run_harness <glue source> <policy header>: compile and run every scenario;
# 0 ok, 1 a scenario failed, 2 it did not build.
run_harness() {
	mkdir -p "$T/b"
	cp "$1" "$T/b/nvga_glue.c"
	cp "$2" "$T/b/nvga_policy.h"
	cp "$SRC/nvga_glue.h" "$T/b/nvga_glue.h"
	cc -std=gnu11 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter \
	    -Wno-unused-but-set-variable -Werror -DNVGA_FAKE_KERNEL \
	    -I "$T/b" -I "$SRC" -I "$REPO/tests/data" \
	    -o "$T/b/h" "$HARNESS" "$T/b/nvga_glue.c" >"$T/b/out" 2>&1 || return 2
	for s in $SCENARIOS; do
		"$T/b/h" "$s" >>"$T/b/out" 2>&1 || return 1
	done
	return 0
}

if run_harness "$FLAT" "$SRC/nvga_policy.h"; then
	echo "ok   the real policy and glue pass every scenario"
else
	cat "$T/b/out" 2>/dev/null || true
	echo "FAIL the real policy and glue fail the harness"
	rc=1
fi

# a mutant of the glue: sed on nvga_glue.c
mutant() {	# mutant <name> <sed expression>
	sed -e "$2" "$FLAT" > "$T/mut.c"
	if cmp -s "$FLAT" "$T/mut.c"; then
		echo "FAIL mutant $1 changed nothing"; rc=1; return
	fi
	run_harness "$T/mut.c" "$SRC/nvga_policy.h" && r=0 || r=$?
	case $r in
	1) echo "ok   mutant $1 is red" ;;
	2) echo "FAIL mutant $1 did not build: $(head -3 "$T/b/out" | tr '\n' ' ')"; rc=1 ;;
	*) echo "FAIL mutant $1 stays green"; rc=1 ;;
	esac
}

# a mutant of the policy: sed on nvga_policy.h
pmutant() {	# pmutant <name> <sed expression>
	sed -e "$2" "$SRC/nvga_policy.h" > "$T/mut.policy"
	if cmp -s "$SRC/nvga_policy.h" "$T/mut.policy"; then
		echo "FAIL policy mutant $1 changed nothing"; rc=1; return
	fi
	run_harness "$FLAT" "$T/mut.policy" && r=0 || r=$?
	case $r in
	1) echo "ok   policy mutant $1 is red" ;;
	2) echo "FAIL policy mutant $1 did not build: $(head -3 "$T/b/out" | tr '\n' ' ')"; rc=1 ;;
	*) echo "FAIL policy mutant $1 stays green"; rc=1 ;;
	esac
}

# the access check
pmutant access-always-allows 's/^\([[:space:]]*\)if (unit == NVGA_UNIT_CONTROL)$/\1if (1)/'
pmutant jail-grant-ignored 's/^\([[:space:]]*\)if (nvga_jail_granted(rules, cred->jail_id, cred->jail_gen, unit))$/\1if (1)/'
# the control device is allowed, and a device with no unit is refused
pmutant control-unit-not-allowed 's/^\([[:space:]]*\)if (unit == NVGA_UNIT_CONTROL)$/\1if (0)/'
pmutant gate-no-device-allowed 's/^\([[:space:]]*\)if (!has_device || raw_unit < 0)$/\1if (0)/'
pmutant gate-negative-unit-kept 's/if (!has_device || raw_unit < 0)/if (!has_device)/'
pmutant gate-control-ignored 's/^\([[:space:]]*\)if (is_control)$/\1if (0)/'
pmutant gate-everything-control 's/^\([[:space:]]*\)if (is_control)$/\1if (1)/'
pmutant unknown-unit-allowed 's/^\([[:space:]]*\)if (unit < NVGA_UNIT_CONTROL)$/\1if (0)/'
# a grant is for one jail of an id
pmutant grant-generation-ignored 's/^\([[:space:]]*\)if (rules->jails\[j\].gen == 0 || rules->jails\[j\].gen != jail_gen)$/\1if (0)/'
pmutant grant-generation-zero-binds 's/rules->jails\[j\].gen == 0 || //'
pmutant grant-generation-not-reset 's/^\([[:space:]]*\)parsed.jails\[njails\].gen = 0;$/\1(void)0;/'
# the clients limit takes only the accepted values
pmutant clients-limit-range-open 's/return (value >= NVGA_MIN_CLIENTS \&\& value <= NVGA_MAX_CLIENTS);/return (1);/'
pmutant clients-limit-zero-accepted 's/value >= NVGA_MIN_CLIENTS/value >= 0/'
pmutant clients-limit-top-open 's/value <= NVGA_MAX_CLIENTS/value <= 1000/'
# the limit test must not add before it compares
pmutant over-no-wrapguard 's/return (bytes > limit - total);/return (total + bytes > limit);/'
pmutant over-total-past-limit-ignored 's/^\([[:space:]]*\)if (total > limit)$/\1if (0)/'
pmutant group-check-skipped 's/^\([[:space:]]*\)if (nvga_cred_in_group(cred, rules->node_gid))$/\1if (1)/'
pmutant root-not-allowed 's/^\([[:space:]]*\)if (rules->allow_root \&\& cred->uid == 0)$/\1if (0)/'
pmutant wrong-group-allowed 's/nvga_cred_in_group(cred, rules->node_gid)/nvga_cred_in_group(cred, rules->node_gid + 1)/'

# the accounting
pmutant limit-not-checked 's/^\([[:space:]]*\)if (nvga_over(cred_total, bytes, limits->per_credential))$/\1if (0)/'
pmutant jail-limit-not-checked 's/^\([[:space:]]*\)if (in_jail \&\& nvga_over(jail_total, bytes, limits->per_credential))$/\1if (0)/'
pmutant total-limit-not-checked 's/^\([[:space:]]*\)if (nvga_over(total, bytes, limits->total))$/\1if (0)/'
pmutant rctl-limit-not-checked 's/^\([[:space:]]*\)if (nvga_rctl_over(bytes, limits->rctl_available))$/\1if (0)/'
pmutant over-returns-no 's/^\([[:space:]]*\)if (total > limit)$/\1if (0)/'

# the glue
mutant check-always-allows 's/^\([[:space:]]*\)decision = nvga_decide(unit, cred);$/\1decision = NVGA_ALLOW;/'
mutant attach-refusal-dropped 's/^\([[:space:]]*\)return (nvga_errno(decision));$/\1return (0);/'
mutant charge-not-taken 's/^\([[:space:]]*\)nvga_uid_totals\[slot\].bytes += ch->bytes;$/\1(void)ch;/'
mutant total-not-taken 's/^\([[:space:]]*\)nvga_wired_total += ch->bytes;$/\1(void)ch;/'
mutant charge-not-given-back 's/^\([[:space:]]*\)if (nvga_wired_total >= bytes)$/\1if (0)/'
mutant rctl-cap-ignored 's/^\([[:space:]]*\)limits.rctl_available = nvga_rctl_available();$/\1limits.rctl_available = NVGA_RCTL_NO_RULE;/'
mutant rctl-cap-not-asked 's/avail = racct_get_available(curproc, RACCT_MEMLOCK);/avail = UINT64_MAX;/'
mutant jail-generation-not-read 's/^\([[:space:]]*\)out->jail_gen = jailed(cred) ? nvga_jail_generation(cred->cr_prison) : 0;$/\1out->jail_gen = 0;/'
mutant grant-not-stamped 's/^\([[:space:]]*\)error = nvga_jail_stamp(parsed.jails\[j\].jail_id,$/\1parsed.jails[j].gen = 1; error = 0; (void)sizeof(/'
mutant stamp-error-dropped 's/^\([[:space:]]*\)if (error != 0) {$/\1if (0) {/'
mutant crowd-line-count-wrong 's/held_now - limit + 1);/1);/'
mutant stamp-keeps-no-number 's/^\([[:space:]]*\)if (gen == 0) {$/\1if (1) {/'
mutant stamp-failure-trusted 's/if (osd_jail_set(pr, nvga_osd_slot, (void \*)(uintptr_t)gen) != 0)/if (0)/'
mutant dying-jail-stamped 's/^\([[:space:]]*\)if (prison_isalive(pr)) {$/\1if (1) {/'
mutant stamp-hold-leaked 's/^\([[:space:]]*\)prison_free(pr);$/\1(void)pr;/'
mutant unit-unknown-allowed-in-glue 's/^\([[:space:]]*\)return (NVGA_DENY_NO_UNIT);\([[:space:]]*\)\/\* a device with no unit: refused \*\/$/\1return (NVGA_ALLOW);\2/'
mutant clients-limit-ignored 's/held_now < limit/held_now < NVGA_MAX_CLIENTS/'
mutant clients-limit-size-unchecked 's/^\([[:space:]]*\)if (req->newlen - req->newidx != sizeof(value))$/\1if (0)/'
mutant clients-limit-range-unchecked 's/^\([[:space:]]*\)if (!nvga_clients_limit_valid(value))$/\1if (0)/'
mutant clients-limit-not-reset 's/^\([[:space:]]*\)nvga_max_clients = NVGA_MAX_CLIENTS;$/\1(void)0;/'
mutant jail-total-not-tracked 's/^\([[:space:]]*\)\*jail_total = nvga_jail_totals\[slot\].bytes;$/\1*jail_total = 0;/'
mutant kernel-not-charged 's/^\([[:space:]]*\)racct_add_cred(cred, RACCT_MEMLOCK, bytes);$/\1(void)bytes;/'
mutant unit-not-looked-up 's/^\([[:space:]]*\)unit = nvga_unit_of_gpu(gpu_id);$/\1unit = 0;/'
mutant size-overflow-allowed 's/^\([[:space:]]*\)if (count > UINT64_MAX \/ page_size)$/\1if (0)/'
mutant rules-not-initialized 's/^\([[:space:]]*\)nvga_rules.node_gid = (uint32_t)nvga_device_gid();$/\1(void)0;/'
mutant system-limit-not-exempt 's/^\([[:space:]]*\)limits.per_credential = 0;$/\1limits.per_credential = nvga_wired_limit;/'
mutant bytes-truncated 's/^\([[:space:]]*\)value = (int64_t)nvga_wired_total;$/\1value = (int64_t)(int)nvga_wired_total;/'
# the clients and the jail boundary (the adversarial cases)
mutant host-looks-jailed 's/out->jail_id = jailed(cred) ? cred->cr_prison->pr_id : -1;/out->jail_id = (cred->cr_prison != NULL) ? cred->cr_prison->pr_id : -1;/'
mutant jail-root-may-write 's/^\([[:space:]]*\)if (jailed(cred))$/\1if (0)/'
mutant any-user-may-write 's/^\([[:space:]]*\)if (cred->cr_uid != 0)$/\1if (0)/'
mutant no-credential-allowed 's/^\([[:space:]]*\)return (NVGA_DENY_NOCRED);$/\1return (NVGA_ALLOW);/'
mutant client-not-kept 's/^\([[:space:]]*\)error = nvga_client_set(unit, gpu_id, owner, cred);$/\1error = 0;/'
mutant clients-not-all-asked 's/decision = nvga_decide_locked(unit, nvga_clients\[unit\]\[j\].cred);/decision = NVGA_ALLOW;/'
mutant forget-takes-any-owner 's/if (nvga_clients\[unit\]\[j\].owner != owner ||/if (nvga_clients[unit][j].owner == NULL ||/'
mutant forget-ignores-the-gpu 's/nvga_clients\[unit\]\[j\].gpu_id != gpu_id)/0)/'
mutant owner-recorded-twice 's/held_already = 1;/held_already = 0;/'
mutant driver-blamed-on-root 's/^\([[:space:]]*\)if (system) {$/\1if (0) {/'
mutant grants-survive-reload 's/^\([[:space:]]*\)nvga_rules.njails = 0;$/\1(void)0;/'
mutant counters-survive-unload 's/^\([[:space:]]*\)nvga_denied_attaches = 0;$/\1(void)0;/'
mutant crowd-line-silent 's/"them and retry\\n", gpu_id/"\\n", gpu_id/'
pmutant duplicate-unit-accepted 's/if (grant->units\[n\] == (int)unit)/if (0)/'
mutant forget-leaks-credential 's/old = nvga_clients\[unit\]\[j\].cred;/old = NULL;/'
mutant system-thread-trusted 's/return (cred == NULL || (curproc->p_flag \& P_SYSTEM) != 0);/return (cred == NULL);/'
mutant system-charged-to-user 's/system = nvga_own_thread(cred);/system = 0;/'
mutant accounting-by-effective-uid 's/uid = facts.ruid;/uid = facts.uid;/'
mutant unload-not-guarded 's/^\([[:space:]]*\)if (!nvga_ready)$/\1if (0)/'
mutant log-not-rate-limited 's/if (!nvga_log_ok())/if (nvga_log_ok() < 0)/'
mutant size-refusal-blames-root 's/NVGA_REFUSE_SIZE, system, uid,/NVGA_REFUSE_SIZE, system, 0,/'
mutant crowd-allowed 's/^\([[:space:]]*\)return (EBUSY);$/\1return (0);/'
mutant control-device-refused 's/^\([[:space:]]*\)return (NVGA_ALLOW);[[:space:]]\/\* the control device is not a GPU \*\/$/\1return (NVGA_DENY_NOCRED);/'
mutant errno-collapsed 's/^\([[:space:]]*\)return (EACCES);$/\1return (EPERM);/'
# the string sysctls: a formatter that does not check that the text fits
# writes past the end of its buffer, and one that reports more than it
# wrote hands the reader the bytes behind the string.
pmutant fmt-size-ignores-grants 's/NVGA_TOTALS_SIZE > NVGA_GRANTS_SIZE ?/1 ?/'
pmutant fmt-fits-not-checked 's/if (slen + 1 > len - off) {/if (0) {/'
pmutant fmt-length-not-clamped 's/^\([[:space:]]*\)return (off + slen);$/\1return (off + slen + 8);/'

# ---- the pins: the call sites in the patches ----

# Two diffs hold the patches for six files; each pin reads the part of its
# diff for the file it is about (a part that is not there is a failure), so a
# pin cannot be satisfied by another file.
. "$REPO/tests/patch_lib.sh"
ACCESS_DIFF=$REPO/patches/freebsd/access/01-gpu-access-check.diff
MODES_DIFF=$REPO/patches/freebsd/access/02-node-modes.diff
WIRED_DIFF=$REPO/patches/freebsd/memory/07-wired-accounting.diff
section() {	# section <var> <diff> <path> <file>
	if patch_section "$2" "$3" > "$T/$4" 2> "$T/$4.err"; then eval "$1=\$T/$4"
	else eval "$1=\$T/missing-$4"; echo "FAIL $(cat "$T/$4.err")"; rc=1; fi
}
section PATCH_ACCESS "$ACCESS_DIFF" nvidia/nvidia_subr.c access-subr.diff
section PATCH_WIRED "$WIRED_DIFF" nvidia/nvidia_subr.c wired-subr.diff
section PATCH_DEV "$MODES_DIFF" nvidia/nvidia_dev.c modes-dev.diff
section PATCH_CTL "$MODES_DIFF" nvidia/nvidia_ctl.c modes-ctl.diff
section PATCH_MODESET "$MODES_DIFF" nvidia-modeset/nvidia-modeset-freebsd.c modes-modeset.diff
section PATCH_SYSCTL "$ACCESS_DIFF" nvidia/nvidia_sysctl.c access-sysctl.diff
section PATCH_MAKEFILE "$ACCESS_DIFF" nvidia/Makefile access-makefile.diff

# the added text of a patch (the leading + removed)
added() { awk '/^\+/ && !/^\+\+\+/ { print substr($0, 2) }' "$1"; }

for p in "$PATCH_ACCESS" "$PATCH_WIRED" "$PATCH_DEV" "$PATCH_CTL" \
    "$PATCH_MODESET" "$PATCH_SYSCTL" "$PATCH_MAKEFILE"; do
	if [ ! -f "$p" ]; then
		echo "FAIL a patch is missing: $p"
		rc=1
	fi
done

if [ -f "$PATCH_ACCESS" ]; then
	added "$PATCH_ACCESS" > "$T/pa.c"
	pin_strip "$T/pa.c" > "$T/pa.stripped"
	pa=$(cat "$T/pa.stripped")
	pin_dead "$pa" || { echo "the access patch has a disabled-code form"; rc=1; }
	# the check runs before the RM is asked to attach the GPU
	pin_has "$pa" 'nvga_check_attach\(' || { echo "the access patch does not call the check"; rc=1; }
	pin_has "$pa" 'status = nvga_check_attach\(' || { echo "the access patch does not hand the reason of the refusal to the caller"; rc=1; }
	pin_has "$pa" 'nvga_client_forget\(' || { echo "the access patch does not give the client back"; rc=1; }
	pin_has "$pa" 'nvga_fini\(' || { echo "the access patch does not end the state with the driver"; rc=1; }
	# the RM's own gate is answered with the same rule
	pin_has "$pa" 'nvga_may_use_unit\(' || { echo "the access patch does not ask the policy about the RM gate"; rc=1; }
	# the RM's gate fails closed: only the control state is allowed without
	# a unit, and a state with no device is refused (the default of the
	# gate must never be "allowed")
	gate_pins() {
		_gp=0
		pin_has "$1" 'is_control = \(nv == &nvidia_ctl_state\);' || { echo "the gate does not tell the control state by its address"; _gp=1; }
		pin_has "$1" 'sc = is_control \? NULL : nv->os_state;' || { echo "the gate reads the state of the control device"; _gp=1; }
		pin_has "$1" 'nvga_gate_unit\(is_control, has_device' || { echo "the gate does not hand the control state to the policy helper"; _gp=1; }
		pin_has "$1" 'has_device \? device_get_unit\(sc->dev\) : NVGA_UNIT_UNKNOWN' || { echo "the gate does not refuse a state with no device"; _gp=1; }
		pin_has "$1" 'if \(decision != NVGA_ALLOW\)' || { echo "the gate does not refuse what the policy refuses"; _gp=1; }
		pin_has "$1" 'return NV_FALSE;' || { echo "the gate never answers no"; _gp=1; }
		printf '%s\n' "$1" | grep -Eq 'return NV_TRUE' && { echo "the gate answers yes on a path of its own"; _gp=1; }
		return $_gp
	}
	gate_pins "$pa" >/dev/null || { gate_pins "$pa"; rc=1; }
	for _m in 's/^\(.*\)unit = nvga_gate_unit(/\1return NV_TRUE; unit = nvga_gate_unit(/' \
	    's/is_control = (nv == &nvidia_ctl_state);/is_control = 1;/' \
	    's/sc = is_control ? NULL : nv->os_state;/sc = nv->os_state;/' \
	    's/: NVGA_UNIT_UNKNOWN);/: NVGA_UNIT_CONTROL);/' \
	    's/if (decision != NVGA_ALLOW)/if (decision == NVGA_ALLOW)/' \
	    's/return NV_FALSE;/return NV_TRUE;/'; do
		_mt=$(printf '%s\n' "$pa" | sed -e "$_m")
		if gate_pins "$_mt" >/dev/null; then
			echo "FAIL gate mutant $_m stays green"; rc=1
		else
			echo "ok   gate mutant $_m is red"
		fi
	done
	# the patch does not open a GPU itself
	printf '%s\n' "$pa" | grep -qF 'nvidia_open_dev_kernel' && {
		echo "the access patch touches the open path itself"; rc=1; }
fi

if [ -f "$PATCH_WIRED" ]; then
	added "$PATCH_WIRED" > "$T/pw.c"
	pin_strip "$T/pw.c" > "$T/pw.stripped"
	pw=$(cat "$T/pw.stripped")
	pin_dead "$pw" || { echo "the accounting patch has a disabled-code form"; rc=1; }
	# the accounting runs in the RM's allocation path
	pin_has "$pw" 'nvga_wired_alloc\(' || { echo "the accounting patch does not charge"; rc=1; }
	pin_has "$pw" 'nvga_wired_free\(' || { echo "the accounting patch does not give the memory back"; rc=1; }
	pin_has "$pw" 'NV_ERR_NO_MEMORY' || { echo "the accounting patch does not fail the allocation cleanly"; rc=1; }
fi

if [ -f "$PATCH_DEV" ] && [ -f "$PATCH_CTL" ]; then
	for p in "$PATCH_DEV" "$PATCH_CTL"; do
		added "$p" > "$T/pm.c"
		pin_strip "$T/pm.c" > "$T/pm.stripped"
		pm=$(cat "$T/pm.stripped")
		pin_dead "$pm" || { echo "the node mode patch has a disabled-code form: $p"; rc=1; }
		pin_has "$pm" 'nvga_device_mode\(\)' || { echo "the node mode patch does not ask for the mode: $p"; rc=1; }
		pin_has "$pm" 'nvga_device_gid\(\)' || { echo "the node mode patch does not ask for the group: $p"; rc=1; }
		pin_has "$pm" 'UID_ROOT' || { echo "the node mode patch does not keep the nodes owned by root: $p"; rc=1; }
		printf '%s\n' "$pm" | grep -qE '0666' && {
			echo "the node mode patch still makes a node 0666: $p"; rc=1; }
	done
fi

# the modeset node is an RM node too: it is made by nvidia-modeset.ko, which
# has no symbol of ours, so it asks the shared header for the mode and the
# group.
[ -f "$PATCH_MODESET" ] || { echo "the modeset node patch is missing: the node would stay 0666"; rc=1; }
if [ -f "$PATCH_MODESET" ]; then
	added "$PATCH_MODESET" > "$T/pms.c"
	pin_strip "$T/pms.c" > "$T/pms.stripped"
	pms=$(cat "$T/pms.stripped")
	pin_dead "$pms" || { echo "the modeset node patch has a disabled-code form"; rc=1; }
	pin_has "$pms" 'nvga_nodes_gid\(\)' || { echo "the modeset node patch does not ask for the group"; rc=1; }
	pin_has "$pms" 'NVGA_NODES_MODE' || { echo "the modeset node patch does not ask for the mode"; rc=1; }
	pin_has "$pms" 'UID_ROOT' || { echo "the modeset node patch does not keep the node owned by root"; rc=1; }
	printf '%s\n' "$pms" | grep -qE '0666' && {
		echo "the modeset node patch still makes the node 0666"; rc=1; }
fi

# ---- the tree: the patches applied, and the code they make ----
#
# The pins above hold on the text of the patches; these hold on the code
# the patches make: the check before the RM opens the GPU, the accounting in
# the allocation path, and the nodes at 0660.  The sources are needed; the
# check is skipped without them (the text pins above still run).
GB10_WORK=${GB10_WORK:-}
NVSRC=${GB10_WORK:+$GB10_WORK/sources/NVIDIA-FreeBSD-x86_64-580.178.04/src}
if [ -n "$NVSRC" ] && [ -d "$NVSRC" ]; then
	TT=$(mktemp -d "$T/tree.XXXXXXXX")
	cp -R "$NVSRC" "$TT/src"
	ok=1
	. "$REPO/tests/patch_lib.sh"
	for e in $(series_list "$REPO/patches/freebsd"); do
		p=$REPO/patches/freebsd/$e
		if ! patch -d "$TT/src" -p0 -E -s -i "$p"; then
			echo "FAIL the patch does not apply: $p"
			ok=0
			rc=1
		fi
	done
	if [ "$ok" = 1 ]; then
		S=$TT/src/nvidia
		# the check runs before the GPU is opened
		_a=$(grep -n 'nvga_check_attach' "$S/nvidia_subr.c" | head -1 | cut -d: -f1)
		_o=$(grep -n 'nvidia_open_dev_kernel' "$S/nvidia_subr.c" | head -1 | cut -d: -f1)
		[ -n "$_a" ] && [ -n "$_o" ] && [ "$_a" -lt "$_o" ] || {
			echo "the check does not run before the GPU is opened"; rc=1; }
		# the lock and the rules exist before the sysctls that read them
		_i=$(grep -n 'nvga_init();' "$S/nvidia_subr.c" | head -1 | cut -d: -f1)
		_s=$(grep -n 'nvidia_sysctl_init();' "$S/nvidia_subr.c" | head -1 | cut -d: -f1)
		[ -n "$_i" ] && [ -n "$_s" ] && [ "$_i" -lt "$_s" ] || {
			echo "nvga_init does not run before the sysctls are published"; rc=1; }
		# the RM's own gate asks the policy
		grep -q 'nvga_may_use_unit' "$S/nvidia_subr.c" || {
			echo "the RM gate does not ask the policy"; rc=1; }
		# and fails closed for a state with no device
		grep -q 'nvga_gate_unit(is_control, has_device' "$S/nvidia_subr.c" || {
			echo "the RM gate does not refuse a state with no device"; rc=1; }
		# the accounting is in the allocation path and in the free path
		grep -q 'nvga_wired_alloc' "$S/nvidia_subr.c" || {
			echo "the allocation path does not charge"; rc=1; }
		grep -q 'nvga_wired_free' "$S/nvidia_subr.c" || {
			echo "the free path does not give the memory back"; rc=1; }
		# the nodes are 0660 and owned by a group
		for f in nvidia_dev.c nvidia_ctl.c; do
			grep -q '0666' "$S/$f" && {
				echo "$f still makes a node 0666"; rc=1; }
			grep -q 'nvga_device_mode()' "$S/$f" || {
				echo "$f does not ask for the mode"; rc=1; }
			grep -q 'nvga_device_gid()' "$S/$f" || {
				echo "$f does not ask for the group"; rc=1; }
		done
		# the modeset node is an RM node too: it is made by
		# nvidia-modeset.ko, so it asks the shared header
		M=$TT/src/nvidia-modeset/nvidia-modeset-freebsd.c
		grep -q '0666' "$M" && {
			echo "the modeset node is still 0666"; rc=1; }
		grep -q 'nvga_nodes_gid()' "$M" || {
			echo "the modeset node does not ask for the group"; rc=1; }
		grep -q 'NVGA_NODES_MODE' "$M" || {
			echo "the modeset node does not ask for the mode"; rc=1; }
		# the state sysctls are registered under the hw.nvidia node
		grep -q 'nvga_sysctl_init(&sysctl_ctx, oid_nvidia)' "$S/nvidia_sysctl.c" || {
			echo "the state sysctls are not registered under the hw.nvidia node"; rc=1; }
		# our own source is in the module
		grep -q 'SRCS+=.*nvga_glue.c' "$S/Makefile" || {
			echo "the glue is not in the module"; rc=1; }
		echo "ok   the patches apply and the code they make is where it must be"
	fi
else
	echo "skip the tree pins: no NVIDIA sources (set GB10_WORK to the work root)"
fi

# ---- the documents: README and nvidia(4) say the same, and say what the code does ----
#
# A descriptor carries no right (the harness scenario fdpass holds the
# code to that); a grant belongs to the jail it was written for (jailreuse);
# the rctl test is not one step with the charge; the clients limit is a
# sysctl with accepted values (maxclients).  Each statement is in both
# documents, and the sentence the code contradicted is in neither.
flat() { tr '\n' ' ' < "$1" | tr -s ' '; }
doc_pins() {	# doc_pins <name> <file>
	_dp=0
	_d=$(flat "$2")
	for _k in 'A descriptor does not carry the right' \
	    'belongs to the jail it was written for' \
	    'tested before the charge is made' \
	    'hw.nvidia.gpu_access_max_clients_values' \
	    'Only the host root may write it' \
	    'the clients held minus the limit, plus one' \
	    'changed nothing: the number that binds a grant to its jail could not be kept'; do
		case $_d in
		*"$_k"*) ;;
		*) echo "$1 does not say: $_k"; _dp=1 ;;
		esac
	done
	case $_d in
	*'is not asked again'*) echo "$1 still says a passed descriptor is not asked again"; _dp=1 ;;
	esac
	case $_d in
	*'open for review'*) echo "$1 carries a review status instead of the behaviour"; _dp=1 ;;
	esac
	case $_d in
	*'Close one of the opens'*) echo "$1 still says closing one client is enough"; _dp=1 ;;
	esac
	case $_d in
	*'as many clients (open control nodes) as it can, 32'*) echo "$1 still says the clients limit is fixed at 32"; _dp=1 ;;
	esac
	return $_dp
}
for _f in README.md man/nvidia.4; do
	if doc_pins "$_f" "$REPO/$_f" >"$T/doc.out"; then
		echo "ok   $_f states the access rules as the code has them"
	else
		cat "$T/doc.out"; rc=1
	fi
	# the same pin must fail on a document that lacks a statement, and on
	# one that still carries the sentence the code contradicted
	sed -e 's/A descriptor does not carry the right/A descriptor is trusted/' "$REPO/$_f" > "$T/doc.mut"
	if doc_pins "$_f" "$T/doc.mut" >/dev/null; then
		echo "FAIL doc mutant (right carried) of $_f stays green"; rc=1
	else
		echo "ok   doc mutant (right carried) of $_f is red"
	fi
	sed -e 's/Only the host root may write it/Anyone may write it/' "$REPO/$_f" > "$T/doc.mut"
	if doc_pins "$_f" "$T/doc.mut" >/dev/null; then
		echo "FAIL doc mutant (root only dropped) of $_f stays green"; rc=1
	else
		echo "ok   doc mutant (root only dropped) of $_f is red"
	fi
	{ cat "$REPO/$_f"; echo "A passed descriptor is not asked again when it is used."; } > "$T/doc.mut"
	if doc_pins "$_f" "$T/doc.mut" >/dev/null; then
		echo "FAIL doc mutant (not asked again) of $_f stays green"; rc=1
	else
		echo "ok   doc mutant (not asked again) of $_f is red"
	fi
done

# ---- a test that exits 77 must be on the skip list of make test ----
#
# scripts/make.sh counts an exit 77 as a failure unless the test is on its
# test_skips list; the racct test skips its nm check without the NVIDIA
# sources, so it has to be there.
skips_of() {	# skips_of <make.sh>: the names on test_skips, one a line
	sed -n "/^test_skips='/,/'\$/p" "$1" | sed -e "s/^test_skips='//" -e "s/'\$//"
}
skip_listed() {	# skip_listed <list file> <test name>
	grep -qx "$2" "$1"
}
skips_of "$REPO/scripts/make.sh" > "$T/skips"
for _t in gpu_access_test gpu_access_racct_test; do
	if grep -Eq '^[[:space:]]*exit 77' "$TESTSDIR/$_t.sh"; then
		if skip_listed "$T/skips" "$_t"; then
			echo "ok   $_t exits 77 and is on the skip list"
		else
			echo "FAIL $_t exits 77 and is not on test_skips in scripts/make.sh"; rc=1
		fi
	else
		if skip_listed "$T/skips" "$_t"; then
			echo "FAIL $_t is on test_skips but never skips"; rc=1
		else
			echo "ok   $_t never exits 77 and is not on the skip list"
		fi
	fi
done
grep -vx gpu_access_racct_test "$T/skips" > "$T/skips.mut"
if skip_listed "$T/skips.mut" gpu_access_racct_test; then
	echo "FAIL skip list mutant stays green"; rc=1
else
	echo "ok   a skip list without the racct test is seen"
fi
grep -q '^skip' "$TESTSDIR/gpu_access_racct_test.sh" || grep -q 'echo "skip' "$TESTSDIR/gpu_access_racct_test.sh" || {
	echo "FAIL the racct test does not say 'skip' when it skips"; rc=1; }

# the glue itself: no disabled-code form
for f in "$SRC/nvga_policy.h" "$SRC/nvga_glue.h" "$SRC/nvga_glue.c" "$SRC"/nvga_*.inc "$SRC/nvga_check.h" "$SRC/nvga_wired.h" \
    "$SRC/nvga_nodes.h"; do
	pin_strip "$f" > "$T/g.stripped"
	g=$(cat "$T/g.stripped")
	pin_dead "$g" || { echo "$f has a disabled-code form"; rc=1; }
done

if [ "$rc" = 0 ]; then
	echo "gpu_access_test: all checks passed"
else
	echo "gpu_access_test: FAILURES"
fi
exit $rc
