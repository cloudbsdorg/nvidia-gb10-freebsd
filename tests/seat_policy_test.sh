#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# seat_policy_test.sh - Track #2375: the seat policy of the NVIDIA display.
#
# The real glue of nvidia-modeset.ko (driver/core/seat/nv_seat_glue.h, which
# includes the pure policy driver/core/seat/nv_seat_policy.h) is compiled in
# userland against fakes of the kernel (tests/seat_policy/) and driven
# through the three states of a seat: before a session, during one and after
# it.  The harness reads the sysctl leaves the glue registers, so the
# reported policy is checked as well as the decision.
#
# Mutants of the glue and of the policy (a grant that is not recorded, a
# revoke that does nothing, a uid check turned off, the root check turned
# off, the ioctl's privilege check turned off, an unknown operation
# accepted, ...) must each make the harness fail.  Pins hold the glue to
# comment-stripped code with no disabled form.
#
# Run: sh tests/seat_policy_test.sh

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd)
mkdir -p "${TMPDIR:-$REPO/tmp}"
T=$(mktemp -d "${TMPDIR:-$REPO/tmp}/seat-policy.XXXXXXXX")
trap 'rm -rf "$T"' EXIT HUP INT QUIT TERM
. "$TESTSDIR/pins_lib.sh"

FAKE=$TESTSDIR/seat_policy
GLUE=$REPO/driver/core/seat/nv_seat_glue.h
POLICY=$REPO/driver/core/seat/nv_seat_policy.h
HARNESS=$REPO/tests/data/nvidia_seat_harness.c
rc=0

[ -f "$GLUE" ] || { echo "FAIL the seat glue $GLUE is missing"; exit 1; }
[ -f "$POLICY" ] || { echo "FAIL the seat policy $POLICY is missing"; exit 1; }

# run_glue <glue file> <policy file> <out>: compile the harness with the
# given glue and policy and run it.  0 ok, 1 the harness failed, 2 no build.
run_glue() {
	mkdir -p "$T/b"
	cp "$1" "$T/b/nv_seat_glue.h"
	cp "$2" "$T/b/nv_seat_policy.h"
	if ! cc -std=gnu11 -Wall -Wextra -Wno-unused-function \
	    -Wno-unused-parameter -Werror \
	    -I "$T/b" -I "$FAKE" -I "$REPO/driver/core/seat" \
	    -o "$T/b/h" "$HARNESS" >"$3" 2>&1; then
		return 2
	fi
	"$T/b/h" >"$3" 2>&1 || return 1
	return 0
}

if run_glue "$GLUE" "$POLICY" "$T/real.out"; then
	echo "ok   the real glue passes every scenario"
else
	cat "$T/real.out"
	echo "FAIL the real glue fails the harness"
	rc=1
fi

# mutant <name> <sed on the glue>: the harness must fail
mutant() {
	sed -e "$2" "$GLUE" > "$T/mut.h"
	if cmp -s "$GLUE" "$T/mut.h"; then
		echo "FAIL mutant $1 changed nothing"
		rc=1
		return
	fi
	run_glue "$T/mut.h" "$POLICY" "$T/mut.out" && r=0 || r=$?
	case $r in
	1)	echo "ok   mutant $1 is red" ;;
	2)	echo "FAIL mutant $1 did not build: $(head -3 "$T/mut.out" | tr '\n' ' ')"
		rc=1 ;;
	*)	echo "FAIL mutant $1 stays green"
		rc=1 ;;
	esac
}

# pmutant <name> <perl on the glue>: the harness must fail
pmutant() {
	perl -0pe "$2" "$GLUE" > "$T/mut.h"
	if cmp -s "$GLUE" "$T/mut.h"; then
		echo "FAIL mutant $1 changed nothing"
		rc=1
		return
	fi
	run_glue "$T/mut.h" "$POLICY" "$T/mut.out" && r=0 || r=$?
	case $r in
	1)	echo "ok   mutant $1 is red" ;;
	2)	echo "FAIL mutant $1 did not build: $(head -3 "$T/mut.out" | tr '\n' ' ')"
		rc=1 ;;
	*)	echo "FAIL mutant $1 stays green"
		rc=1 ;;
	esac
}

# hmutant <name> <sed on the policy header>: the harness must fail
hmutant() {
	sed -e "$2" "$POLICY" > "$T/hmut.h"
	if cmp -s "$POLICY" "$T/hmut.h"; then
		echo "FAIL policy mutant $1 changed nothing"
		rc=1
		return
	fi
	run_glue "$GLUE" "$T/hmut.h" "$T/mut.out" && r=0 || r=$?
	case $r in
	1)	echo "ok   policy mutant $1 is red" ;;
	2)	echo "FAIL policy mutant $1 did not build: $(head -3 "$T/mut.out" | tr '\n' ' ')"
		rc=1 ;;
	*)	echo "FAIL policy mutant $1 stays green"
		rc=1 ;;
	esac
}

# The policy: who may take the display.
hmutant grant-not-recorded 's/^[[:blank:]]*p->have_grant = 1;$/p->have_grant = 0;/'
hmutant grant-keeps-the-old-uid 's/^[[:blank:]]*p->grant_uid = uid;$/p->grant_uid = 0;/'
hmutant revoke-keeps-the-grant 's/^[[:blank:]]*nv_seat_policy_init(p);$//'
hmutant jailed-caller-matches-by-gid 's/^[[:blank:]]*if (caller_uid == NV_SEAT_UID_NONE)$/if (0)/'
hmutant uid-check-off 's/^[[:blank:]]*if (caller_uid == p->grant_uid)$/if (1)/'
hmutant gid-check-off 's/^[[:blank:]]*if (p->have_grant_gid \&\& caller_gid == p->grant_gid)$/if (0)/'
hmutant kernel-client-refused 's/^[[:blank:]]*if (is_kernel_client)$/if (0)/'
hmutant owner-refused 's/^[[:blank:]]*if (caller_uid == NV_SEAT_OWNER_UID)$/if (0)/'
# The policy forgets that nobody was granted: the check is gone and the uid
# of the last grant is still in the state.
pmutant_no_grant_forgotten() {
	perl -0pe 's/\tif \(!p->have_grant\)\n\t\treturn 0;\n//; s/\tp->grant_uid = NV_SEAT_UID_NONE;/\tp->grant_uid = 1001;/' \
	    "$POLICY" > "$T/hmut.h"
	if cmp -s "$POLICY" "$T/hmut.h"; then
		echo "FAIL policy mutant no-grant-forgotten changed nothing"
		rc=1
		return
	fi
	run_glue "$GLUE" "$T/hmut.h" "$T/mut.out" && r=0 || r=$?
	case $r in
	1)	echo "ok   policy mutant no-grant-forgotten is red" ;;
	2)	echo "FAIL policy mutant no-grant-forgotten did not build"
		rc=1 ;;
	*)	echo "FAIL policy mutant no-grant-forgotten stays green"
		rc=1 ;;
	esac
}
pmutant_no_grant_forgotten

# The glue: the ioctl and the sysctls.
mutant ioctl-privilege-check-off 's/caller_uid != NV_SEAT_OWNER_UID/caller_uid != 0xffffffu/'
mutant ioctl-grant-ignored 's/nv_seat_policy_grant(&nv_seat_policy, params->uid,/nv_seat_policy_grant(\&nv_seat_policy, 0,/'
mutant ioctl-revoke-ignored 's/nv_seat_policy_revoke(&nv_seat_policy);//'
mutant ioctl-nobody-grant-accepted 's/if (params->uid > NV_SEAT_ID_MAX)/if (0)/'
mutant ioctl-huge-gid-accepted 's/params->gid > NV_SEAT_ID_MAX/0/'
mutant lock-is-a-spin-mutex 's/MTX_DEF/MTX_SPIN/'
mutant lock-never-destroyed 's/mtx_destroy(&nv_seat_lock);//'
mutant leaf-granted-not-updated 's/nv_seat_leaf_granted = nv_seat_policy.have_grant ? 1 : 0;/nv_seat_leaf_granted = 0;/'
mutant leaf-uid-not-updated 's/(int)nv_seat_policy.grant_uid/(int)0/'
mutant leaf-gid-not-updated 's/(int)nv_seat_policy.grant_gid/(int)0/'
mutant leaf-names-wrong 's/"seat_granted"/"seat_grant"/'
pmutant ioctl-unknown-op-accepted 's/\tdefault:\n\t\treturn \(EINVAL\);/\tdefault:\n\t\treturn (0);/'
pmutant policy-not-asked 's/allowed = nv_seat_policy_may_grab\([^;]*\);/allowed = 1;/'
pmutant epoch-not-moved-by-grant 's/(nv_seat_policy_grant\(&nv_seat_policy, params->uid,\n[^\n]*\n)\t\tnv_seat_epoch\+\+;\n/$1/'
pmutant epoch-not-moved-by-revoke 's/(nv_seat_policy_revoke\(&nv_seat_policy\);\n)\t\tnv_seat_epoch\+\+;\n/$1/'
pmutant epoch-moved-by-a-refused-grant 's/(\tcase NVKMS_CBSD_SEAT_GRANT:\n)/$1\t\tnv_seat_epoch++;\n/'

# Pins: the glue holds no disabled-code form and keeps its shape.
glue_pins() {
	pin_strip "$1" > "$T/g.stripped"
	_g=$(cat "$T/g.stripped")
	pin_dead "$_g" || echo "the glue has a disabled-code form (if (0, 0 &&, || 1)"
	pin_has "$_g" 'mtx_lock\(&nv_seat_lock\)' || echo "the glue reads the policy without the lock"
	pin_has "$_g" 'nv_seat_policy_may_grab\(&nv_seat_policy, is_kernel_client,' || \
	    echo "the glue does not ask the policy"
	pin_has "$_g" 'uid, gid\);' || echo "the glue does not pass the credentials to the policy"
	pin_has "$_g" '"seat_policy"' || echo "the glue does not name the policy"
	pin_has "$_g" '"seat_granted"' || echo "the glue does not report the grant"
	pin_has "$_g" '"seat_grant_uid"' || echo "the glue does not report the granted uid"
	pin_has "$_g" '"seat_grant_gid"' || echo "the glue does not report the granted gid"
	pin_has "$_g" 'caller_uid != NV_SEAT_OWNER_UID' || \
	    echo "the seat ioctl does not check the caller"
	awk '/^nv_seat_epoch_get\(/,/^}/' "$T/g.stripped" | grep -q 'mtx_lock(&nv_seat_lock)' || echo "the epoch is read without the lock"
}

out=$(glue_pins "$GLUE")
if [ -z "$out" ]; then
	echo "ok   the glue keeps its shape"
else
	echo "FAIL the glue pins:"
	echo "$out"
	rc=1
fi

gpmutant() {	# gpmutant <name> <perl on the glue>: the pins must fail
	perl -0pe "$2" "$GLUE" > "$T/gm.h"
	if cmp -s "$GLUE" "$T/gm.h"; then echo "FAIL glue pin mutant $1 changed nothing"; rc=1; return; fi
	if [ -z "$(glue_pins "$T/gm.h")" ]; then echo "FAIL glue pin mutant $1 stays green"; rc=1; else echo "ok   glue pin mutant $1 is red"; fi
}

gmutant() {	# gmutant <name> <sed on the glue>: the pins must fail
	sed -e "$2" "$GLUE" > "$T/gm.h"
	if cmp -s "$GLUE" "$T/gm.h"; then
		echo "FAIL glue pin mutant $1 changed nothing"
		rc=1
		return
	fi
	if [ -z "$(glue_pins "$T/gm.h")" ]; then
		echo "FAIL glue pin mutant $1 stays green"
		rc=1
	else
		echo "ok   glue pin mutant $1 is red"
	fi
}

gmutant lock-gone 's/^[[:blank:]]*mtx_lock(&nv_seat_lock);$//'
gpmutant epoch-read-without-the-lock 's/(nv_seat_epoch_get\(void\)\n\{\n\tunsigned int epoch;\n\n)\tmtx_lock\(&nv_seat_lock\);\n/$1/'
gmutant leaf-granted-gone 's/"seat_granted"/"seat_grant"/'
gmutant privilege-check-gone 's/caller_uid != NV_SEAT_OWNER_UID/caller_uid != 0xffffffu/'

if [ "$rc" = 0 ]; then
	echo "seat_policy_test.sh: all checks passed"
else
	echo "seat_policy_test.sh: FAILED"
fi
exit $rc
