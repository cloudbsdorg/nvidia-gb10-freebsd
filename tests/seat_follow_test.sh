#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# seat_follow_test.sh - Track #2730: the seat daemon gives the display to the
# session that is in front on the seat.
#
# The rule of the daemon (src/nvidia-seat/nvs_follow.c) is pure logic: it
# reads the grant in force and the session that is in front and says what to
# do.  It is compiled here in user space and driven on its own, and every
# check is run against planted defects.
#
# Run: sh tests/seat_follow_test.sh
set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd)
SRC=$REPO/src/nvidia-seat
RULE=$SRC/nvs_follow.c
RULE_HARNESS=$TESTSDIR/data/nvidia_seat_follow_rule_harness.c

mkdir -p "${TMPDIR:-$REPO/tmp}"
T=$(mktemp -d "${TMPDIR:-$REPO/tmp}/seat-follow.XXXXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT HUP INT QUIT TERM

passed=0
failed=0
ok() { echo "ok   $1"; passed=$((passed + 1)); }
bad() { echo "FAIL $1"; failed=$((failed + 1)); }

for f in nvs_follow.c nvs_follow.h; do
	[ -f "$SRC/$f" ] || { echo "FAIL the source $SRC/$f is missing"; exit 1; }
done
[ -f "$RULE_HARNESS" ] || { echo "FAIL the harness $RULE_HARNESS is missing"; exit 1; }

# rule_problems <rule.c>: print what is wrong with the rule in <rule.c>.
# Nothing when the harness builds and every check of it passes.  The line
# tells the caller what happened: "build:" when the harness does not build
# and "check:" when a check of it failed.  A mutant that only breaks the
# build has proved nothing, so the two are told apart.
rule_problems() {
	rm -rf "$T/b"
	mkdir -p "$T/b"
	cp "$1" "$T/b/nvs_follow.c"
	cp "$SRC/nvs_follow.h" "$T/b/"
	if ! cc -std=gnu11 -O1 -Wall -Wextra -Werror -I "$T/b" \
	    -o "$T/b/h" "$RULE_HARNESS" "$T/b/nvs_follow.c" \
	    > "$T/b/build.out" 2>&1; then
		echo "build: the harness does not build: $(head -3 "$T/b/build.out" | tr '\n' ' ')"
		return
	fi
	if ! (ulimit -c 0; "$T/b/h") > "$T/b/run.out" 2>&1; then
		echo "check: the harness fails: $(head -4 "$T/b/run.out" | tr '\n' ' ')"
	fi
}

out=$(rule_problems "$RULE")
if [ -z "$out" ]; then
	ok "the rule passes every case ($(tail -1 "$T/b/run.out"))"
else
	echo "$out"
	bad "the rule is wrong"
fi

# mutant <name> <expression>: plant the defect in the rule and see whether
# the harness catches it.  A mutant that could not be planted, that changed
# nothing or that only broke the build has proved nothing: it is a failure
# of the check, not a caught mutant.
mutant() {
	_mn=$1
	_me=$2
	rm -rf "$T/m"
	mkdir -p "$T/m"
	cp "$SRC/nvs_follow.h" "$T/m/"
	if ! perl -0pe "$_me" "$RULE" > "$T/m/nvs_follow.c"; then
		bad "the mutant $_mn could not be planted"
		return
	fi
	if cmp -s "$RULE" "$T/m/nvs_follow.c"; then
		bad "the mutant $_mn changed nothing"
		return
	fi
	out=$(rule_problems "$T/m/nvs_follow.c")
	case "$out" in
	"")
		bad "the mutant $_mn is not caught"
		;;
	check:*)
		ok "the mutant $_mn is caught"
		;;
	*)
		bad "the mutant $_mn does not run: $out"
		;;
	esac
}

mutant "the grant is never revoked" \
	's/a->kind = NVS_ACTION_REVOKE;/a->kind = NVS_ACTION_NONE;/g'
mutant "every session is the same credential" \
	's/\tif \(a->uid != b->uid\)\n\t\treturn \(0\);/\treturn (1);/'
mutant "the group of the session is ignored" \
	's/\tif \(a->have_gid && a->gid != b->gid\)\n\t\treturn \(0\);/\t\/* the group does not matter *\//'
mutant "nobody in front keeps the grant" \
	's/(\tif \(active == NULL\) \{\n\t\tif \(cur->have_grant\) \{)/\tif (active == NULL) {\n\t\tif (0) {/'
mutant "the grant is given to a session that is not in front" \
	's/a->uid = active->uid;/a->uid = cur->uid;/'
mutant "the group of the session is always granted" \
	's/a->have_gid = active->have_gid;/a->have_gid = 1;/'
mutant "the plan keeps the grant it revoked" \
	's/\t\t\tout->have_grant = 0;/\t\t\tout->have_grant = 1;/'
mutant "the group of the grant is not compared" \
	's/\tif \(a->have_gid != b->have_gid\)\n\t\treturn \(0\);/\t\/* the group does not matter *\//'
mutant "a group that means nothing is compared" \
	's/\tif \(a->have_gid && a->gid != b->gid\)\n\t\treturn \(0\);/\tif (a->gid != b->gid)\n\t\treturn (0);/'
mutant "a plan that does nothing grants the display to nobody" \
	's/(case NVS_ACTION_NONE:.*?\t\t\t)break;/$1out->have_grant = 1;\n\t\t\tout->uid = 0;\n\t\t\tbreak;/s'
mutant "the group of a session without one is carried into the grant" \
	's/a->gid = active->have_gid \? active->gid : 0;/a->gid = active->gid;/'
mutant "a plan that does nothing changes the grant" \
	's/\tif \(cur->have_grant != next\.have_grant\)\n\t\treturn \(1\);/\tif (plan->n != 0)\n\t\treturn (1);/'
mutant "a plan that is not ours is carried out" \
	's/(\tif \(plan->n > NVS_ACTIONS_MAX\)\n\t\treturn;\n)//'
mutant "a plan that ends where it started changes the grant" \
	's/\tif \(cur->have_grant != next\.have_grant\)\n\t\treturn \(1\);/\tif (plan->n == 2)\n\t\treturn (1);/'
mutant "the group of a grant that has none is carried into the grant" \
	's/\t\t\tout->gid = a->have_gid \? a->gid : 0;/\t\t\tout->gid = a->gid;/'
mutant "the credential of a grant that does not exist is compared" \
	's/(\tif \(!cur->have_grant\)\n\t\treturn \(0\);\n)//'
mutant "the grant in force is not read when the plan is weighed" \
	's/\tnvs_follow_apply\(cur, plan, &next\);/\t{\n\t\tstruct nvs_grant_state empty;\n\n\t\tmemset(&empty, 0, sizeof(empty));\n\t\tnvs_follow_apply(&empty, plan, &next);\n\t}/'

if [ "$failed" -ne 0 ]; then
	echo "seat_follow_test.sh: FAIL ($failed failures, $passed ok)"
	exit 1
fi
echo "seat_follow_test.sh: PASS ($passed checks)"
