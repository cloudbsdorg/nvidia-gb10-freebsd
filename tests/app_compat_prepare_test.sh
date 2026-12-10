#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# app_compat_prepare_test.sh - the operator step of the application compatibility kit (Track #2375): run.sh -p prints
# what an operator runs to make a test host ready, and changes nothing.  This suite covers the parts that depend on what the
# host is running or has: an X server that a display manager started although its service is off in rc.conf, and the lock row's
# program and credentials.  The commands of the other requirements are in app_compat_preflight_test.sh, which also compares
# the README and the man page with the printed commands.
#   (a) a display manager X server with its service off is printed, with its pid, its VT and the command that stops the
#       service; with the service on, or no such server, nothing is printed
#   (b) the lock row's commands name wtype, the user's throwaway password, the credentials file with its mode and a root line
# Shared fixtures: tests/lib/app_compat_fakes.sh.
# Run: sh tests/app_compat_prepare_test.sh   (as a normal user; scratch under TMPDIR or tmp/)

. "$(dirname -- "$0")/lib/app_compat_fakes.sh"

SDDM_X='42426 /usr/local/libexec/Xorg -nolisten tcp -background none -seat seat0 vt4 -auth /var/run/sddm/xauth_YodmDm -noreset -displayfd 16'
fake ps 'cat "$FK_PS"'
fake sysrc '[ "$1" = -n ] && [ "$2" = sddm_enable ] && [ -n "$FK_SDDM_ENABLED" ] && echo "$FK_SDDM_ENABLED"; exit 0'
FK_PS=$W/ps.txt
export FK_PS
prep() { # NAME: run.sh -p with the fakes
	export FK_SDDM_ENABLED
	sh "$RUN" -p -u tester -S "$STAGE" > "$W/$1.out" 2>&1 < /dev/null
}
printf '  PID COMMAND\n%s\n' "$SDDM_X" > "$FK_PS"
FK_SDDM_ENABLED=NO prep a1
expect_in "a: a display manager X server with its service off is named, with pid, VT and display manager" "$W/a1.out" 'runs although its service is off: pid 42426 on vt4 \(sddm\)'
expect_in "a: and the command that stops the service is printed" "$W/a1.out" '^    service sddm onestop$'
FK_SDDM_ENABLED=YES prep a2
expect_not_in "a: with the service on nothing is printed" "$W/a2.out" 'service is off: pid'
printf '  PID COMMAND\n    1 /sbin/init\n' > "$FK_PS"
FK_SDDM_ENABLED=NO prep a3
expect_not_in "a: with no such X server nothing is printed" "$W/a3.out" 'service is off: pid'
printf '  PID COMMAND\n77 /usr/local/libexec/Xorg :1 vt5\n' > "$FK_PS"
FK_SDDM_ENABLED=NO prep a4
expect_not_in "a: an X server the user started (no display manager authority file) is not named" "$W/a4.out" 'service is off: pid'
expect_in "b: the lock row names wtype" "$W/a1.out" '^    pkg install -y wtype$'
expect_in "b: and the throwaway password of the user of the run" "$W/a1.out" "^    echo 'PASSWORD' \\| pw usermod tester -h 0$"
expect_in "b: and the credentials file with a root line" "$W/a1.out" "'tester:PASSWORD' 'root:ROOTPASSWORD' > '/usr/local/etc/app-compat/credentials'"
expect_in "b: and its mode" "$W/a1.out" "^    chmod 600 '/usr/local/etc/app-compat/credentials'$"
sh "$RUN" -p -u tester -k /etc/x/creds -S "$STAGE" > "$W/b2.out" 2>&1 < /dev/null
expect_in "b: -k names the file in the commands" "$W/b2.out" "'/etc/x/creds'"
expect_in "b: the README carries the lock row commands" "$REPO/README.md" "^pkg install -y wtype$"
expect_in "b: and the man page" "$REPO/man/app-compat-run.1" '^\.Dl pkg install -y wtype$'

PASSED=$(grep -c '^ok$' "$TALLY")
FAILED=$(grep -c '^bad$' "$TALLY")
printf 'app-compat prepare: %d ok, %d failed\n' "$PASSED" "$FAILED"
[ "$FAILED" -eq 0 ] && [ "$PASSED" -gt 0 ]
