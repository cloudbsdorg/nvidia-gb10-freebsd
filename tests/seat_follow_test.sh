#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# seat_follow_test.sh - Track #2730: the seat daemon gives the display to the
# session that is in front on the seat.
#
# The rule of the daemon (src/nvidia-seat/nvs_follow.c) is pure logic: it
# reads the grant in force and the session that is in front and says what to
# do.  The daemon that carries it out (src/nvidia-seat/nvs_daemon.c) reads
# the session in front from a source, asks the rule and tells the driver
# through a sink, and it says what it did (src/nvidia-seat/nvs_log.c).
#
#   (a) the rule is compiled in user space and driven on its own;
#   (b) the daemon is driven against fakes of the source (the session
#       manager on the bus, the seat the compositor sits on and the console
#       itself) and of the sink (what the driver was asked to do): a switch,
#       a logout, two users, a session that dies, rapid switching, a daemon
#       that starts again and a driver that refuses the grant;
#   (c) every check is run against planted defects, and a mutant that only
#       breaks the build is a failure of the check and not a caught mutant.
#
# Run: sh tests/seat_follow_test.sh
set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd)
SRC=$REPO/src/nvidia-seat
RULE_HARNESS=$TESTSDIR/data/nvidia_seat_follow_rule_harness.c
DAEMON_HARNESS=$TESTSDIR/data/nvidia_seat_follow_harness.c
FAKE=$TESTSDIR/data/nvidia_seat_follow_fake.c
# The files of the daemon the harness drives: the rule, the daemon and the
# log.  The sources and the sink of the driver are built by the daemon's own
# makefile, not here.
DAEMON_C="nvs_follow.c nvs_daemon.c nvs_log.c"

mkdir -p "${TMPDIR:-$REPO/tmp}"
T=$(mktemp -d "${TMPDIR:-$REPO/tmp}/seat-follow.XXXXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT HUP INT QUIT TERM

passed=0
failed=0
ok() { echo "ok   $1"; passed=$((passed + 1)); }
bad() { echo "FAIL $1"; failed=$((failed + 1)); }

for f in nvs_follow.c nvs_follow.h nvs_daemon.c nvs_daemon.h nvs_log.c \
    nvs_log.h nvs_grant.h nvs_source.h; do
	[ -f "$SRC/$f" ] || { echo "FAIL the source $SRC/$f is missing"; exit 1; }
done
[ -f "$RULE_HARNESS" ] || { echo "FAIL the harness $RULE_HARNESS is missing"; exit 1; }
[ -f "$DAEMON_HARNESS" ] || { echo "FAIL the harness $DAEMON_HARNESS is missing"; exit 1; }
[ -f "$FAKE" ] || { echo "FAIL the fakes $FAKE are missing"; exit 1; }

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

# daemon_problems <dir>: the same for the daemon and the rule together.
daemon_problems() {
	_dir=$1
	rm -rf "$T/b"
	mkdir -p "$T/b"
	for _f in $DAEMON_C; do
		cp "$_dir/$_f" "$T/b/" || { echo "build: the file $_f is missing"; return; }
	done
	cp "$_dir"/*.h "$T/b/" || { echo "build: the headers are missing"; return; }
	if ! cc -std=gnu11 -O1 -Wall -Wextra -Werror -I "$T/b" -I "$TESTSDIR/data" \
	    -o "$T/b/h" "$DAEMON_HARNESS" "$FAKE" "$T/b/nvs_follow.c" \
	    "$T/b/nvs_daemon.c" "$T/b/nvs_log.c" > "$T/b/build.out" 2>&1; then
		echo "build: the harness does not build: $(head -3 "$T/b/build.out" | tr '\n' ' ')"
		return
	fi
	if ! (ulimit -c 0; "$T/b/h") > "$T/b/run.out" 2>&1; then
		echo "check: the harness fails: $(head -4 "$T/b/run.out" | tr '\n' ' ')"
	fi
}

out=$(rule_problems "$SRC/nvs_follow.c")
if [ -z "$out" ]; then
	ok "the rule passes every case ($(tail -1 "$T/b/run.out"))"
else
	echo "$out"
	bad "the rule is wrong"
fi

out=$(daemon_problems "$SRC")
if [ -z "$out" ]; then
	ok "the daemon passes every scenario ($(tail -1 "$T/b/run.out"))"
else
	echo "$out"
	bad "the daemon is wrong"
fi

# mutant <name> <expression> <file>: plant the defect in <file> and see
# whether the harness catches it.  A mutant that could not be planted, that
# changed nothing or that only broke the build has proved nothing: it is a
# failure of the check, not a caught mutant.
mutant() {
	_mn=$1
	_me=$2
	_mf=$3
	_mk=$4
	rm -rf "$T/m"
	mkdir -p "$T/m"
	cp "$SRC"/*.c "$SRC"/*.h "$T/m/"
	if ! perl -0pe "$_me" "$SRC/$_mf" > "$T/m/$_mf"; then
		bad "the mutant $_mn could not be planted"
		return
	fi
	if cmp -s "$SRC/$_mf" "$T/m/$_mf"; then
		bad "the mutant $_mn changed nothing"
		return
	fi
	case "$_mk" in
	rule)
		out=$(rule_problems "$T/m/nvs_follow.c")
		;;
	*)
		out=$(daemon_problems "$T/m")
		;;
	esac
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

# --- the rule (nvs_follow.c) ------------------------------------------------
mutant "the grant is never revoked" \
	's/a->kind = NVS_ACTION_REVOKE;/a->kind = NVS_ACTION_NONE;/g' \
	nvs_follow.c rule
mutant "every session is the same credential" \
	's/\tif \(a->uid != b->uid\)\n\t\treturn \(0\);/\treturn (1);/' \
	nvs_follow.c rule
mutant "the group of the session is ignored" \
	's/\tif \(a->have_gid && a->gid != b->gid\)\n\t\treturn \(0\);/\t\/* the group does not matter *\//' \
	nvs_follow.c rule
mutant "nobody in front keeps the grant" \
	's/(\tif \(active == NULL\) \{\n\t\tif \(cur->have_grant\) \{)/\tif (active == NULL) {\n\t\tif (0) {/' \
	nvs_follow.c rule
mutant "the grant is given to a session that is not in front" \
	's/a->uid = active->uid;/a->uid = cur->uid;/' \
	nvs_follow.c rule
mutant "the group of the session is always granted" \
	's/a->have_gid = active->have_gid;/a->have_gid = 1;/' \
	nvs_follow.c rule
mutant "the plan keeps the grant it revoked" \
	's/\t\t\tout->have_grant = 0;/\t\t\tout->have_grant = 1;/' \
	nvs_follow.c rule
mutant "the group of the grant is not compared" \
	's/\tif \(a->have_gid != b->have_gid\)\n\t\treturn \(0\);/\t\/* the group does not matter *\//' \
	nvs_follow.c rule
mutant "a group that means nothing is compared" \
	's/\tif \(a->have_gid && a->gid != b->gid\)\n\t\treturn \(0\);/\tif (a->gid != b->gid)\n\t\treturn (0);/' \
	nvs_follow.c rule
mutant "a plan that does nothing grants the display to nobody" \
	's/(case NVS_ACTION_NONE:.*?\t\t\t)break;/$1out->have_grant = 1;\n\t\t\tout->uid = 0;\n\t\t\tbreak;/s' \
	nvs_follow.c rule
mutant "the group of a session without one is carried into the grant" \
	's/a->gid = active->have_gid \? active->gid : 0;/a->gid = active->gid;/' \
	nvs_follow.c rule
mutant "a plan that does nothing changes the grant" \
	's/\tif \(cur->have_grant != next\.have_grant\)\n\t\treturn \(1\);/\tif (plan->n != 0)\n\t\treturn (1);/' \
	nvs_follow.c rule
mutant "a plan that is not ours is carried out" \
	's/(\tif \(plan->n > NVS_ACTIONS_MAX\)\n\t\treturn;\n)//' \
	nvs_follow.c rule
mutant "the grant in force is not read when the plan is weighed" \
	's/\tnvs_follow_apply\(cur, plan, &next\);/\t{\n\t\tstruct nvs_grant_state empty;\n\n\t\tmemset(&empty, 0, sizeof(empty));\n\t\tnvs_follow_apply(&empty, plan, &next);\n\t}/' \
	nvs_follow.c rule
mutant "a plan that ends where it started changes the grant" \
	's/\tif \(cur->have_grant != next\.have_grant\)\n\t\treturn \(1\);/\tif (plan->n == 2)\n\t\treturn (1);/' \
	nvs_follow.c rule
mutant "the credential of a grant that does not exist is compared" \
	's/(\tif \(!cur->have_grant\)\n\t\treturn \(0\);\n)//' \
	nvs_follow.c rule
mutant "the group of a grant that has none is carried into the grant" \
	's/\t\t\tout->gid = a->have_gid \? a->gid : 0;/\t\t\tout->gid = a->gid;/' \
	nvs_follow.c rule

# --- the daemon (nvs_daemon.c) ----------------------------------------------
mutant "the grant in force is not read when the daemon starts" \
	's/(\tif \(nvs_daemon_read_grant\(daemon\) != 0\) \{)/\tif (0) {/' \
	nvs_daemon.c daemon
mutant "the daemon keeps the grant when the source fails" \
	's/(\t\tnvs_log_error\(&daemon->log, "the source failed", strerror\(errno\)\);\n\t\tif \(nvs_daemon_drop_grant\(daemon\) != 0\)\n\t\t\treturn \(-1\);)/\t\tnvs_log_error(\&daemon->log, "the source failed", strerror(errno));/' \
	nvs_daemon.c daemon
mutant "a session that is not in front is granted" \
	's/return \(nvs_daemon_apply\(daemon, rc == 1 \? NULL : &active\)\);/return (nvs_daemon_apply(daemon, \&active));/g' \
	nvs_daemon.c daemon
mutant "the daemon does not open the source" \
	's/(\tif \(daemon->source->ops->open\(daemon->source\) != 0\) \{)/\tif (0) {/' \
	nvs_daemon.c daemon
mutant "a timeout is taken for a change" \
	's/(\t \* the wrong user\.\n\t \*\/\n)/$1\tif (rc == NVS_SOURCE_TIMEOUT)\n\t\treturn (0);\n/' \
	nvs_daemon.c daemon
mutant "the daemon keeps the grant when it cannot read the session" \
	's/(\t\t\/\* The daemon does not know who is in front: the grant goes\n\t\t \* away, so that nobody has the display by accident\.\n\t\t \*\/\n\t\t)\(void\)nvs_daemon_drop_grant\(daemon\);/$1;/' \
	nvs_daemon.c daemon
mutant "the daemon does not read the grant back after a failure" \
	's/\t\t\t\/\* The driver took the actions before this one, so the\n\t\t\t \* daemon reads back what it holds: it does not plan\n\t\t\t \* from a state the driver does not have\.\n\t\t\t \*\/\n\t\t\t\(void\)nvs_daemon_read_grant\(daemon\);\n//' \
	nvs_daemon.c daemon
mutant "the daemon grants the session that had the grant" \
	's/return \(nvs_daemon_apply\(daemon, rc == 1 \? NULL : &active\)\);/return (nvs_daemon_apply(daemon, daemon->have_granted ? \&daemon->granted : NULL));/g' \
	nvs_daemon.c daemon
mutant "the grant is revoked after it is granted" \
	's/\tfor \(i = 0; i < plan\.n; i\+\+\) \{\n\t\tconst struct nvs_action \*a = &plan\.actions\[i\];/\tfor (i = plan.n; i > 0; i--) {\n\t\tconst struct nvs_action *a = \&plan.actions[i - 1];/' \
	nvs_daemon.c daemon
mutant "the daemon does not say that the grant moved" \
	's/\t\tnvs_log_change\(&daemon->log, NVS_CHANGE_MOVED,\n\t\t    daemon->have_granted \? &daemon->granted : NULL, active\);/\t\t(void)active;/' \
	nvs_daemon.c daemon
mutant "the daemon does not say that the grant was revoked" \
	's/\t\tnvs_log_change\(&daemon->log, NVS_CHANGE_REVOKED,\n\t\t    daemon->have_granted \? &daemon->granted : NULL, NULL\);/\t\t(void)daemon;/' \
	nvs_daemon.c daemon

mutant "the daemon stops with the grant in force" \
	's/\trc = nvs_daemon_drop_grant\(daemon\);/\trc = 0;/' \
	nvs_daemon.c daemon
mutant "the daemon does not ask the driver what it holds" \
	's/known = daemon->sink->ops->current\(daemon->sink, &held\) == 0;/known = 1;/' \
	nvs_daemon.c daemon
mutant "the revoke the driver refuses is not reported" \
	's/\t\tnvs_log_error\(&daemon->log, "the driver did not take the revoke",\n\t\t    strerror\(errno\)\);/\t\t(void)0;/' \
	nvs_daemon.c daemon

# --- the log (nvs_log.c) -----------------------------------------------------
mutant "the log does not name the session" \
	's/\tsnprintf\(buf, len, "uid %u%s session \\"%s\\" vt %d", session->uid, gid,\n\t    id, session->vt\);/\tsnprintf(buf, len, "uid %u%s session \\"%s\\" vt %d", session->uid, gid,\n\t    session->id, session->vt);/' \
	nvs_log.c daemon
mutant "the log does not say that nobody is in front" \
	's/"grant revoked: nobody is in front \(was %s\)\\n"/"grant revoked %s\\n"/' \
	nvs_log.c daemon
mutant "the log does not say that the grant stays" \
	's/"the grant stays with the same credential\\n"/"\\n"/' \
	nvs_log.c daemon
mutant "the name of a session is not encoded" \
	's/"%%%02X"/"%%%02x"/' \
	nvs_log.c daemon

if [ "$failed" -ne 0 ]; then
	echo "seat_follow_test.sh: FAIL ($failed failures, $passed ok)"
	exit 1
fi
echo "seat_follow_test.sh: PASS ($passed checks)"
