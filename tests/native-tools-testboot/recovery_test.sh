#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Exercise rc.subr and the boot wrappers without any real arm or reboot path.
set -eu
[ "$(id -u)" != 0 ] || exit 1
kit=$(dirname "$0")
T=$(mktemp -d "$1/recovery.XXXXXXXX")
export T
trap 'rm -rf "$T"' EXIT
sed -e 's|/sbin/shutdown|/nonexistent/disabled|g' -e '/^run_rc_command /,$d' "$kit/nvidia_native_tools_testboot" > "$T/main"
sed 's|/usr/sbin/watchdog|/nonexistent/disabled|g' "$kit/boot-safety.sh" > "$T/boot-safety.sh"
cat >> "$T/main" <<'STUB'
DM_DIR=$T/run
deadman_allowed() { [ "$rc_arg" = start ] && [ "$rc_fast" = yes ]; }
boot_watchdog_arm() { echo pat >> "$T/pats"; }
deadman_arm() {
	echo arm >> "$T/arms"
	DM_OK=1
	DM_CHILD=12345
	DM_ARMED_AT=100
}
dm_confirm() { [ "$1:$2" = 12345:0 ]; }
row() { echo "$*"; }
nvidia_native_tools_testboot_start() {
	OUT=$T
	deadman_pending
	[ "$DM_CHILD:$DM_ARMED_AT:$DM_OK" = 12345:100:1 ]
}
run_rc_command "$1"
STUB
export nvidia_native_tools_testboot_enable=YES nvidia_native_tools_testboot_kit="$T"
for service in deadman watchdog; do
	sed "s|/usr/local/etc/rc.d/nvidia_native_tools_testboot|$T/main|" "$kit/nvidia_native_$service" > "$T/$service"
	if autoboot=no sh "$T/$service" onestart 2>"$T/refused"; then exit 1; fi
	grep -q 'boot only' "$T/refused"
done
[ ! -e "$T/arms" ] && [ ! -e "$T/pats" ] || exit 1
autoboot=yes sh "$T/watchdog" faststart
[ "$(cat "$T/pats")" = pat ]
mkdir "$T/run"
autoboot=yes sh "$T/deadman" faststart
[ "$(cat "$T/run/pending")" = '12345 100 30' ]
if autoboot=yes sh "$T/deadman" faststart 2>"$T/duplicate"; then exit 1; fi
grep -q 'cannot create' "$T/duplicate"
autoboot=yes sh "$T/main" faststart
[ "$(cat "$T/arms")" = arm ]
[ "$(grep -c pat "$T/pats")" = 3 ]
