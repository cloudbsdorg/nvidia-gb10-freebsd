#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# run.sh - the real-host run of the display write check (Track #2375).
#
# Needs nvidia-modeset.ko loaded with the display write check, run as root on
# a host where no seat grant is in force.  It sends each of the six display
# write commands of /dev/nvidia-modeset (display_write_probe.c) as
#
#   1. a user of the video group with no grant: every command must fail
#      with EPERM and the module must log "display write refused for uid N"
#      for it;
#   2. the same user after the seat grant names it (this script grants and
#      revokes through the seat control ioctl, as the seat daemon does):
#      the module must log no refusal;
#   3. root, which always may: no refusal either.
#
# The probe sends zero handles, so a command a caller is let through with
# fails on its own lookup and changes nothing on the screen; this run proves
# the check and its position, not the picture.  The grant is revoked on every
# way out.  It does not load or unload a module and does not reboot.
#
# Usage: sh tests/seat-display-write-host/run.sh -u USER [-w GB10_WORK]
#   -u USER  a user of the video group that holds no grant (not root)
#   -w DIR   the GB10_WORK tree with sources/ (default: the repo's work/)
# Output: one "ok" or "FAIL" line per check, then a summary; exit 0 when
# every check holds, 1 when one failed, 2 on usage or a setup problem.
#
# The test-boot kit calls this from its rc one-shot after the modules load.

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/../.." && pwd)
. "$REPO/scripts/lib.sh"

COMMANDS="set-cursor-image move-cursor set-dpy-attribute set-layer-position enable-vblank-sync-object vrr-signal-semaphore"
# The module logs one refusal line a second at most; wait a little longer.
LOG_PERIOD=2
EPERM_NUMBER=1
SYSCTL_GRANTED=hw.nvidiamodeset.seat_granted

die() { echo "run.sh: $*" >&2; exit 2; }

user=
work=${GB10_WORK:-$REPO/work}
while getopts u:w: opt; do
	case $opt in
	u) user=$OPTARG ;;
	w) work=$OPTARG ;;
	*) die "usage: run.sh -u USER [-w GB10_WORK]" ;;
	esac
done
[ -n "$user" ] || die "usage: run.sh -u USER [-w GB10_WORK]"
[ "$(id -u)" -eq 0 ] || die "run as root"
uid=$(id -u "$user" 2>/dev/null) || die "no user $user"
[ "$uid" -ne 0 ] || die "the user must not be root"
id -Gn "$user" | tr ' ' '\n' | grep -qx video || die "$user is not in the video group"
[ -c /dev/nvidia-modeset ] || die "no /dev/nvidia-modeset: the module is not loaded"
granted=$(sysctl -n "$SYSCTL_GRANTED" 2>/dev/null) || die "no $SYSCTL_GRANTED: the module has no seat policy"
[ "$granted" = 0 ] || die "a seat grant is in force: this run changes the grant, stop the seat first"

ver=$(sources_get "$REPO/SOURCES" ogkm_tag) || die "no ogkm_tag in SOURCES"
OGKM=$work/sources/open-gpu-kernel-modules-$ver
TARBALL=$work/sources/NVIDIA-FreeBSD-x86_64-580.178.04/src/nvidia-modeset
[ -d "$OGKM/src/nvidia-modeset/interface" ] || die "no modeset sources under $work"
tmp=$(mktemp -d "${TMPDIR:-/var/tmp}/display-write-host.XXXXXXXX") || exit 2

cleanup() {
	"$tmp/probe" revoke >/dev/null 2>&1
	rm -rf "$tmp"
}
trap cleanup EXIT HUP INT QUIT TERM

# the probe is built against the patched seat ioctl header
mkdir -p "$tmp/inc"
cp "$TARBALL/nvkms-ioctl.h" "$tmp/inc/nvkms-ioctl.h" || die "no nvkms-ioctl.h"
# (the part of the diff that patches this one header)
. "$REPO/tests/patch_lib.sh"
patch_section "$REPO/patches/freebsd/display/02-modeset-os-layer.diff" \
    nvidia-modeset/nvkms-ioctl.h | patch -d "$tmp/inc" -s ||
    die "the seat ioctl patch does not apply"
cc -Wall -Wextra -Werror -I "$tmp/inc" \
    -I "$OGKM/src/nvidia-modeset/interface" \
    -I "$OGKM/src/common/sdk/nvidia/inc" \
    -I "$OGKM/src/common/unix/common/inc" -I "$OGKM/src/common/inc" \
    -I "$OGKM/src/common/unix/common/utils/interface" \
    -o "$tmp/probe" "$HERE/display_write_probe.c" || die "the probe does not build"
chmod 755 "$tmp" "$tmp/probe"

passed=0
failed=0
ok() { echo "ok   $1"; passed=$((passed + 1)); }
bad() { echo "FAIL $1"; failed=$((failed + 1)); }

refusals() { dmesg | grep -c 'display write refused for uid'; }

# send <who> <command>: print the errno the probe reports, and set
# $new_refusals to the number of refusal lines the module logged
send() {
	_before=$(refusals)
	if [ "$1" = root ]; then
		_line=$("$tmp/probe" "$2")
	else
		_line=$(su "$1" -c "$tmp/probe $2")
	fi
	sleep "$LOG_PERIOD"
	new_refusals=$(($(refusals) - _before))
	printf '%s\n' "$_line" | sed -n 's/.*"errno":\([0-9]*\).*/\1/p'
}

# 1. no grant: every command refused and logged
for c in $COMMANDS; do
	e=$(send "$user" "$c")
	if [ "$e" = "$EPERM_NUMBER" ] && [ "$new_refusals" -ge 1 ]; then
		ok "$c: refused for $user without a grant (EPERM, refusal logged)"
	else
		bad "$c: $user without a grant got errno '$e' and $new_refusals refusal lines"
	fi
done

# 2. granted: no refusal
"$tmp/probe" grant "$uid" >/dev/null 2>&1 || die "the seat grant ioctl failed"
for c in $COMMANDS; do
	e=$(send "$user" "$c")
	if [ -n "$e" ] && [ "$new_refusals" -eq 0 ]; then
		ok "$c: not refused for the granted $user (errno $e from its own handles)"
	else
		bad "$c: the granted $user got errno '$e' and $new_refusals refusal lines"
	fi
done
"$tmp/probe" revoke >/dev/null 2>&1

# the grant is over: refused again
for c in $COMMANDS; do
	e=$(send "$user" "$c")
	if [ "$e" = "$EPERM_NUMBER" ] && [ "$new_refusals" -ge 1 ]; then
		ok "$c: refused again for $user after the revoke"
	else
		bad "$c: $user after the revoke got errno '$e' and $new_refusals refusal lines"
	fi
done

# 3. root always may
for c in $COMMANDS; do
	e=$(send root "$c")
	if [ -n "$e" ] && [ "$new_refusals" -eq 0 ]; then
		ok "$c: not refused for root"
	else
		bad "$c: root got errno '$e' and $new_refusals refusal lines"
	fi
done

echo "display write host run: $passed ok, $failed failed"
[ "$failed" -eq 0 ]
