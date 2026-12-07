#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# run.sh - the real-host run of the seat check on the DRM path (Track #2375).
#
# Needs nvidia-modeset.ko and nvidia-drm.ko loaded with the DRM seat check,
# run as root on a host where no seat grant is in force, the seat daemon holds
# no NVKMS ownership and a display is on (a CRTC shows a framebuffer).  It
# sends the requests of drm_seat_probe.c to /dev/dri/card0 as
#
#   1. a user of the video group with no grant: SET_MASTER, SETCRTC, ATOMIC,
#      CURSOR, SETGAMMA, OBJ_SETPROPERTY, the CRC and GETFB each answer EPERM
#      (SET_MASTER is not gated, so it answers 0 and takes no display), the
#      module logs "through DRM" for each refusal, the console keeps the
#      display (kern.vt.share.status is unchanged) and an enumeration with a
#      mode count still works;
#   2. the same user after the seat grant names it (this script grants and
#      revokes through the seat control ioctl, as the seat daemon does):
#      SET_MASTER 0, SETCRTC 0, CRC 0, GETFB a handle, mmap of it succeeds,
#      and no refusal line;
#   3. after the revoke: SETCRTC EPERM again;
#   4. root, which always may: no refusal line.
#
# Nothing visible changes: SETCRTC re-sets the mode and the framebuffer the
# CRTC has, ATOMIC is test-only, CURSOR carries no flag (see the probe).  The
# grant is revoked on every way out.  It does not load or unload a module
# and does not reboot.
#
# Usage: sh tests/seat-drm-host/run.sh -u USER [-w GB10_WORK] [-n NODE]
#   -u USER  a user of the video group that holds no grant (not root)
#   -w DIR   the GB10_WORK tree with sources/ (default: the repo's work/)
#   -n NODE  the DRM node (default /dev/dri/card0)
# Output: one "ok" or "FAIL" line per check, then a summary; exit 0 when
# every check holds, 1 when one failed, 2 on usage or a setup problem.
#
# The test-boot kit (tests/seat-drm-testboot) calls this after the modules load.

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/../.." && pwd)
. "$REPO/scripts/lib.sh"

# The module logs one refusal line a second at most for each request kind.
LOG_PERIOD=2
EPERM_NUMBER=1
SYSCTL_GRANTED=hw.nvidiamodeset.seat_granted
SYSCTL_VT_STATUS=kern.vt.share.status
LIBDRM=/usr/local/include/libdrm
REFUSED_COMMANDS="set-master setcrtc atomic-test cursor setgamma obj-setproperty crc getfb"

die() { echo "run.sh: $*" >&2; exit 2; }

user=
node=/dev/dri/card0
work=${GB10_WORK:-$REPO/work}
while getopts u:w:n: opt; do
	case $opt in
	u) user=$OPTARG ;;
	w) work=$OPTARG ;;
	n) node=$OPTARG ;;
	*) die "usage: run.sh -u USER [-w GB10_WORK] [-n NODE]" ;;
	esac
done
[ -n "$user" ] || die "usage: run.sh -u USER [-w GB10_WORK] [-n NODE]"
[ "$(id -u)" -eq 0 ] || die "run as root"
uid=$(id -u "$user" 2>/dev/null) || die "no user $user"
[ "$uid" -ne 0 ] || die "the user must not be root"
id -Gn "$user" | tr ' ' '\n' | grep -qx video || die "$user is not in the video group"
[ -c "$node" ] || die "no $node: nvidia-drm is not loaded"
[ -c /dev/nvidia-modeset ] || die "no /dev/nvidia-modeset: the module is not loaded"
granted=$(sysctl -n "$SYSCTL_GRANTED" 2>/dev/null) || die "no $SYSCTL_GRANTED: the module has no seat policy"
[ "$granted" = 0 ] || die "a seat grant is in force: this run changes the grant, stop the seat first"
[ -f "$LIBDRM/drm.h" ] || die "$LIBDRM/drm.h is missing (pkg install libdrm)"

ver=$(sources_get "$REPO/SOURCES" ogkm_tag) || die "no ogkm_tag in SOURCES"
OGKM=$work/sources/open-gpu-kernel-modules-$ver
TARBALL=$work/sources/NVIDIA-FreeBSD-x86_64-$ver/src
[ -d "$OGKM/src/nvidia-modeset/interface" ] || die "no modeset sources under $work"
tmp=$(mktemp -d "${TMPDIR:-/var/tmp}/seat-drm-host.XXXXXXXX") || exit 2

cleanup() {
	"$tmp/seat" revoke >/dev/null 2>&1
	rm -rf "$tmp"
}
trap cleanup EXIT HUP INT QUIT TERM

# the seat tool is the display write probe (grant and revoke), built against
# the patched seat ioctl header
mkdir -p "$tmp/inc/drm"
cp "$TARBALL/nvidia-modeset/nvkms-ioctl.h" "$tmp/inc/nvkms-ioctl.h" || die "no nvkms-ioctl.h"
patch -d "$tmp/inc" -s -i "$REPO/patches/patch-nvidia-modeset_nvkms-ioctl.h" ||
    die "the seat ioctl patch does not apply"
cc -Wall -Wextra -Werror -I "$tmp/inc" \
    -I "$OGKM/src/nvidia-modeset/interface" \
    -I "$OGKM/src/common/sdk/nvidia/inc" \
    -I "$OGKM/src/common/unix/common/inc" -I "$OGKM/src/common/inc" \
    -I "$OGKM/src/common/unix/common/utils/interface" \
    -o "$tmp/seat" "$REPO/tests/seat-display-write-host/display_write_probe.c" || die "the seat tool does not build"
# the DRM probe
printf '#include <drm.h>\n' > "$tmp/inc/drm/drm.h"
cc -Wall -Wextra -Werror -I "$tmp/inc" -I "$LIBDRM" -I "$TARBALL/nvidia-drm" \
    -o "$tmp/probe" "$HERE/drm_seat_probe.c" || die "the DRM probe does not build"
chmod 755 "$tmp" "$tmp/probe" "$tmp/seat"

passed=0
failed=0
ok() { echo "ok   $1"; passed=$((passed + 1)); }
bad() { echo "FAIL $1"; failed=$((failed + 1)); }

refusals() { dmesg | grep -c 'refused for uid [0-9]* through DRM'; }
vt_status() { sysctl -n "$SYSCTL_VT_STATUS" 2>/dev/null || echo none; }

# send <who> <command...>: the commands run in order on one descriptor;
# the errno printed is the last one's; print the errno the probe reports, and set
# $new_refusals to the number of "through DRM" lines the module logged
send() {
	_before=$(refusals)
	if [ "$1" = root ]; then
		_line=$("$tmp/probe" -n "$node" $2)
	else
		_line=$(su "$1" -c "$tmp/probe -n $node $2")
	fi
	sleep "$LOG_PERIOD"
	new_refusals=$(($(refusals) - _before))
	printf '%s\n' "$_line" | sed -n 's/.*"errno":\([0-9]*\).*/\1/p' | tail -1
}

status_before=$(vt_status)

# 1. no grant
for c in $REFUSED_COMMANDS; do
	e=$(send "$user" "$c")
	if [ "$c" = set-master ]; then
		if [ "$e" = 0 ] && [ "$new_refusals" -eq 0 ]; then
			ok "set-master: not gated, answers 0 for $user without a grant, no refusal line"
		else
			bad "set-master: $user without a grant got errno '$e' and $new_refusals refusal lines"
		fi
	elif [ "$e" = "$EPERM_NUMBER" ] && [ "$new_refusals" -ge 1 ]; then
		ok "$c: refused for $user without a grant (EPERM, 'through DRM' logged)"
	else
		bad "$c: $user without a grant got errno '$e' and $new_refusals refusal lines"
	fi
done
e=$(send "$user" enumerate)
[ "$e" = 0 ] && [ "$new_refusals" -eq 0 ] && ok "enumerate: a read of the topology still works for $user" || bad "enumerate: $user got errno '$e' and $new_refusals refusal lines"
if [ "$(vt_status)" = "$status_before" ]; then
	ok "the console kept the display ($SYSCTL_VT_STATUS unchanged by the refused user)"
else
	bad "$SYSCTL_VT_STATUS changed while $user had no grant"
fi
dmesg | grep -qi 'console.*yield' && bad "dmesg shows a console yield" || ok "dmesg shows no console yield"

# 2. granted
"$tmp/seat" grant "$uid" >/dev/null 2>&1 || die "the seat grant ioctl failed"
for c in set-master "set-master setcrtc" "set-master crc" "set-master getfb" "set-master mmap-fb"; do
	e=$(send "$user" "$c")
	if [ "$e" = 0 ] && [ "$new_refusals" -eq 0 ]; then
		ok "$c: allowed for the granted $user"
	else
		bad "$c: the granted $user got errno '$e' and $new_refusals refusal lines"
	fi
done
"$tmp/seat" revoke >/dev/null 2>&1

# 3. revoked
e=$(send "$user" "set-master setcrtc")
[ "$e" = "$EPERM_NUMBER" ] && [ "$new_refusals" -ge 1 ] && ok "setcrtc: refused again for $user after the revoke" || bad "setcrtc: $user after the revoke got errno '$e' and $new_refusals refusal lines"

# 4. root
for c in "set-master setcrtc" "set-master atomic-test" "set-master crc" "set-master getfb"; do
	e=$(send root "$c")
	if [ "$e" = 0 ] && [ "$new_refusals" -eq 0 ]; then
		ok "$c: not refused for root"
	else
		bad "$c: root got errno '$e' and $new_refusals refusal lines"
	fi
done

echo "DRM seat host run: $passed ok, $failed failed"
[ "$failed" -eq 0 ]
