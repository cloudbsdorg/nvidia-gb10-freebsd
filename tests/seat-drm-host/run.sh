#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# run.sh - the real-host run of the seat check on the DRM path.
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
#        run.sh --check-only [--root ROOT] -u USER [-w GB10_WORK]
#   --check-only  list missing account and header prerequisites and exit
#                 0 if ready, 2 otherwise, without building or using devices
#   --root ROOT   check a mounted boot environment from its staged run.sh
#   --account-only  with --check-only, validate the account for a custom runner
#   -u USER  a user of the video group that holds no grant (not root)
#   -w DIR   the GB10_WORK tree with sources/ (default: the repo's work/)
#   -n NODE  the DRM node (default /dev/dri/card0)
# Output: one "ok", "FAIL" or "not-run" line per check, then a summary; exit 0
# when every check holds, 1 when one failed, 2 on usage or a setup problem, 3
# when none failed but some could not run.  A check that needs a CRTC showing
# a framebuffer on a connected connector is "not-run", with the reason, when
# no display is connected to the NVIDIA card: that is not a failure.
# The sources are looked for in WORK/build/tree (where make.sh puts them), then
# in the extracted NVIDIA tarball (tests/seat-drm-host/sources.sh).
#
# The test-boot kit (tests/seat-drm-testboot) calls this after the modules load.

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
REPO=$(CDPATH= cd -- "$HERE/../.." && pwd -P)
. "$REPO/scripts/lib.sh"
. "$HERE/checks.sh"
. "$HERE/sources.sh"

EPERM_NUMBER=1
SYSCTL_GRANTED=hw.nvidiamodeset.seat_granted
SYSCTL_VT_STATUS=kern.vt.share.status
LIBDRM=/usr/local/include/libdrm
REFUSED_COMMANDS="set-master setcrtc atomic-test cursor setgamma obj-setproperty crc getfb"

die() { echo "run.sh: $*" >&2; exit 2; }

usage() {
	die "usage: run.sh -u USER [-w GB10_WORK] [-n NODE] or run.sh --check-only [--root ROOT] [--account-only] -u USER [-w GB10_WORK]"
}

check_only=no
account_only=no
root=
if [ "${1:-}" = --check-only ]; then
	check_only=yes
	shift
	if [ "${1:-}" = --root ]; then
		[ "$#" -ge 2 ] && [ -d "$2" ] || die "--root needs a mounted root directory"
		root=$(realpath "$2") || die "cannot resolve root directory $2"
		[ "$root" != / ] || die "omit --root to check the running system"
		shift 2
	fi
	if [ "${1:-}" = --account-only ]; then
		account_only=yes
		shift
	fi
fi
user=
node=/dev/dri/card0
work=${GB10_WORK:-}
while getopts u:w:n: opt; do
	case $opt in
	u) user=$OPTARG ;;
	w) work=$OPTARG ;;
	n) node=$OPTARG ;;
	*) usage ;;
	esac
done
shift "$((OPTIND - 1))"
[ -n "$user" ] && [ "$#" -eq 0 ] || usage

check_account() {
	if [ -n "$root" ]; then
		seat_readable "$root/etc/master.passwd" || {
			echo "missing $root/etc/master.passwd for test account $user" >&2
			return 1
		}
		account=$(awk -F: -v user="$user" '$1 == user { print $3 ":" $4; exit }' "$root/etc/master.passwd")
		uid=${account%%:*}
	else
		uid=$(id -u "$user" 2>/dev/null)
	fi
	case $uid in
	''|*[!0-9]*) echo "missing test account $user" >&2; return 1 ;;
	esac
	if [ "$uid" -eq 0 ]; then
		echo "test account $user must be unprivileged" >&2
		return 1
	fi
	if [ -n "$root" ]; then
		seat_readable "$root/etc/group" || {
			echo "missing $root/etc/group for video group membership" >&2
			return 1
		}
		awk -F: -v user="$user" -v gid="${account#*:}" '
		    $1 == "video" && $3 ~ /^[0-9]+$/ {
		        if ($3 + 0 == gid + 0) found = 1
		        n = split($4, members, ",")
		        for (i = 1; i <= n; i++) if (members[i] == user) found = 1
		    }
		    END { exit !found }' "$root/etc/group" && return 0
	else
		id -Gn "$user" | tr ' ' '\n' | grep -qx video && return 0
	fi
	echo "test account $user is not in the video group" >&2
	return 1
}

ready=yes
check_account || ready=no
if [ "$account_only" = yes ]; then
	[ "$ready" = yes ] || exit 2
	exit 0
fi

# The runner's staged path already includes the clone prefix. An explicit
# work path, or GB10_WORK, is a path as seen from inside that clone.
if [ -z "$work" ]; then
	work=$REPO/work
elif [ -n "$root" ]; then
	case $work in
	/*) work=$root$work ;;
	*) die "work path $work must be absolute when checking a clone" ;;
	esac
fi
check_headers() {
	_headers_ok=yes
	for _header in drm.h drm_mode.h; do
		seat_readable "$root$LIBDRM/$_header" || {
			echo "missing $root$LIBDRM/$_header (install libdrm)" >&2
			_headers_ok=no
		}
	done

	ver=$(sources_get "$REPO/SOURCES" ogkm_tag) || {
		echo "no ogkm_tag in SOURCES" >&2
		return 1
	}
	OGKM=$work/sources/open-gpu-kernel-modules-$ver
	# nvkms-api.h and its NVIDIA includes, used by the display-write probe.
	for _header in nvidia-modeset/interface/nvkms-api.h \
	    nvidia-modeset/interface/nvkms-api-types.h nvidia-modeset/interface/nvkms-format.h \
	    common/sdk/nvidia/inc/cpuopsys.h common/sdk/nvidia/inc/nvgputypes.h \
	    common/sdk/nvidia/inc/nvlimits.h common/sdk/nvidia/inc/nvmisc.h common/sdk/nvidia/inc/nvtypes.h \
	    common/inc/nv_mig_types.h common/unix/common/inc/nv_common_utils.h \
	    common/unix/common/inc/nv_dpy_id.h common/unix/common/inc/nv_mode_timings.h; do
		seat_readable "$OGKM/src/$_header" || {
			echo "missing $OGKM/src/$_header" >&2
			_headers_ok=no
		}
	done
	seat_sources "$REPO" "$work" "$ver" || _headers_ok=no
	[ "$_headers_ok" = yes ]
}

check_headers || ready=no
[ "$ready" = yes ] || exit 2
[ "$check_only" = no ] || exit 0

[ "$(id -u)" -eq 0 ] || die "run as root"
[ -c "$node" ] || die "no $node: nvidia-drm is not loaded"
[ -c /dev/nvidia-modeset ] || die "no /dev/nvidia-modeset: the module is not loaded"
granted=$(sysctl -n "$SYSCTL_GRANTED" 2>/dev/null) || die "no $SYSCTL_GRANTED: the module has no seat policy"
[ "$granted" = 0 ] || die "a seat grant is in force: this run changes the grant, stop the seat first"
tmp=$(mktemp -d "${TMPDIR:-/var/tmp}/seat-drm-host.XXXXXXXX") || exit 2

cleanup() {
	"$tmp/seat" revoke >/dev/null 2>&1
	rm -rf "$tmp"
}
trap cleanup EXIT HUP INT QUIT TERM

# the seat tool is the display write probe (grant and revoke), built against
# the patched seat ioctl header
mkdir -p "$tmp/inc/drm"
seat_sources "$REPO" "$work" "$ver" "$tmp/inc" || die "the seat ioctl header is not available"
cc -Wall -Wextra -Werror -I "$tmp/inc" \
    -I "$OGKM/src/nvidia-modeset/interface" \
    -I "$OGKM/src/common/sdk/nvidia/inc" \
    -I "$OGKM/src/common/unix/common/inc" -I "$OGKM/src/common/inc" \
    -I "$OGKM/src/common/unix/common/utils/interface" \
    -o "$tmp/seat" "$REPO/tests/seat-display-write-host/display_write_probe.c" || die "the seat tool does not build"
# the DRM probe
printf '#include <drm.h>\n' > "$tmp/inc/drm/drm.h"
cc -Wall -Wextra -Werror -I "$tmp/inc" -I "$LIBDRM" -I "$SEAT_DRM_INC" \
    -o "$tmp/probe" "$HERE/drm_seat_probe.c" || die "the DRM probe does not build"
chmod 755 "$tmp" "$tmp/probe" "$tmp/seat"

vt_status() { sysctl -n "$SYSCTL_VT_STATUS" 2>/dev/null || echo none; }

status_before=$(vt_status)

# 1. no grant
for c in $REFUSED_COMMANDS; do
	sendv "$user" "$c"
	if notrun_check; then
		notrun "$c: refused for $user without a grant"
	elif [ "$c" = set-master ]; then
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
sendv "$user" enumerate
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
	sendv "$user" "$c"
	if notrun_check; then
		notrun "$c: allowed for the granted $user"
	elif [ "$e" = 0 ] && [ "$new_refusals" -eq 0 ]; then
		ok "$c: allowed for the granted $user"
	else
		bad "$c: the granted $user got errno '$e' and $new_refusals refusal lines"
	fi
done
"$tmp/seat" revoke >/dev/null 2>&1

# 3. revoked
sendv "$user" "set-master setcrtc"
if notrun_check; then
	notrun "setcrtc: refused again for $user after the revoke"
elif [ "$e" = "$EPERM_NUMBER" ] && [ "$new_refusals" -ge 1 ]; then
	ok "setcrtc: refused again for $user after the revoke"
else
	bad "setcrtc: $user after the revoke got errno '$e' and $new_refusals refusal lines"
fi

# 4. root
for c in "set-master setcrtc" "set-master atomic-test" "set-master crc" "set-master getfb"; do
	sendv root "$c"
	if notrun_check; then
		notrun "$c: not refused for root"
	elif [ "$e" = 0 ] && [ "$new_refusals" -eq 0 ]; then
		ok "$c: not refused for root"
	else
		bad "$c: root got errno '$e' and $new_refusals refusal lines"
	fi
done

report_summary
