#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# seat_owner_patch_test.sh - Track #2375: the display-ownership patches on the
# pinned sources.
#
# The patches are applied to a copy of NVIDIA's FreeBSD driver (the node, the
# seat ioctl and the OS interface) and of the MIT open modeset core (the grab
# path and the OS interface), and the contract is checked on the patched
# files:
#
#   * /dev/nvidia-modeset keeps the group and mode of the group policy
#     (0660 root:video, the seat patch does not narrow it) and the seat check
#     is on top of that;
#   * GrabModesetOwnership() asks the OS layer before it changes anything,
#     and it asks before the console owner yields, so a stranger cannot make
#     the console give the display up;
#   * both copies of the OS interface header declare the same hooks (the
#     grab hook and the display write hook of the six display commands);
#   * the OS layer dispatches the seat ioctl and passes the caller's uid;
#   * the sysctls are registered at load and removed at unload;
#   * prepare-tree.sh puts the seat glue into the tree.
#
# Every check is run against a deliberately broken copy of the patched file,
# so a check that cannot fail is caught here.
#
# Run: sh tests/seat_owner_patch_test.sh

set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd)
. "$REPO/scripts/lib.sh"
WORK=${GB10_WORK:-$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd -P)/work}
ver=$(sources_get "$REPO/SOURCES" ogkm_tag) || { echo "FAIL: no ogkm_tag in SOURCES"; exit 1; }
OGKMSRC=$WORK/sources/open-gpu-kernel-modules-$ver
TARBALLSRC=$WORK/sources/NVIDIA-FreeBSD-x86_64-580.178.04/src/nvidia-modeset

mkdir -p "${TMPDIR:-$REPO/tmp}"
T=$(mktemp -d "${TMPDIR:-$REPO/tmp}/seat-owner-patch.XXXXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT HUP INT QUIT TERM

passed=0
failed=0
ok() { echo "ok   $1"; passed=$((passed + 1)); }
bad() { echo "FAIL $1"; failed=$((failed + 1)); }

# The tarball patches this test applies, in lexical order.
TARBALL_PATCHES="
patch-nvidia-modeset_nvkms-ioctl.h
patch-nvidia-modeset_nvidia-modeset-freebsd.c
patch-nvidia-modeset_nvidia-modeset-os-interface.h
"
# The OGKM patches this test applies, in lexical order.  They touch only the
# files copied below.
OGKM_PATCHES="
patch-src_nvidia-modeset_include_nvkms-types.h
patch-src_nvidia-modeset_interface_nvkms-api.h
patch-src_nvidia-modeset_kapi_include_nvkms-kapi-internal.h
patch-src_nvidia-modeset_kapi_interface_nvkms-kapi.h
patch-src_nvidia-modeset_kapi_src_nvkms-kapi.c
patch-src_nvidia-modeset_src_nvkms.c
patch-zz-2375-seat-owner_src_nvidia-modeset_os-interface_include_nvidia-modeset-os-interface.h
"

for p in $TARBALL_PATCHES; do
	[ -f "$REPO/patches/$p" ] || { echo "FAIL the patch patches/$p is missing"; exit 1; }
done
for p in $OGKM_PATCHES; do
	[ -f "$REPO/patches/ogkm/$p" ] || { echo "FAIL the patch patches/ogkm/$p is missing"; exit 1; }
done

# stage <dir>: a fresh copy of the sources with the patches applied.
stage() {
	_d=$1
	rm -rf "$_d"
	mkdir -p "$_d/tarball/nvidia-modeset" "$_d/ogkm"
	for f in nvidia-modeset-freebsd.c nvidia-modeset-os-interface.h \
	    nvkms-ioctl.h; do
		[ -f "$TARBALLSRC/$f" ] || { echo "FAIL: missing $TARBALLSRC/$f"; exit 1; }
		cp "$TARBALLSRC/$f" "$_d/tarball/nvidia-modeset/$f"
	done
	for f in src/nvidia-modeset/src/nvkms.c \
	    src/nvidia-modeset/include/nvkms-types.h \
	    src/nvidia-modeset/interface/nvkms-api.h \
	    src/nvidia-modeset/kapi/include/nvkms-kapi-internal.h \
	    src/nvidia-modeset/kapi/interface/nvkms-kapi.h \
	    src/nvidia-modeset/kapi/src/nvkms-kapi.c \
	    src/nvidia-modeset/os-interface/include/nvidia-modeset-os-interface.h; do
		[ -f "$OGKMSRC/$f" ] || { echo "FAIL: missing $OGKMSRC/$f"; exit 1; }
		mkdir -p "$_d/ogkm/$(dirname "$f")"
		cp "$OGKMSRC/$f" "$_d/ogkm/$f"
	done
	for p in $TARBALL_PATCHES; do
		patch -d "$_d/tarball" -p0 -E -s -F0 -i "$REPO/patches/$p" || {
			echo "FAIL the patch patches/$p does not apply"; exit 1; }
	done
	for p in $OGKM_PATCHES; do
		patch -d "$_d/ogkm" -p0 -E -s -F0 -i "$REPO/patches/ogkm/$p" || {
			echo "FAIL the patch patches/ogkm/$p does not apply"; exit 1; }
	done
}

# The checks.  Each prints the problems it finds; none means the contract
# holds.
checks() {	# checks <dir>
	_d=$1
	_os=$_d/tarball/nvidia-modeset/nvidia-modeset-freebsd.c
	_hdr=$_d/tarball/nvidia-modeset/nvidia-modeset-os-interface.h
	_ioc=$_d/tarball/nvidia-modeset/nvkms-ioctl.h
	_core=$_d/ogkm/src/nvidia-modeset/src/nvkms.c
	_ogkmhdr=$_d/ogkm/src/nvidia-modeset/os-interface/include/nvidia-modeset-os-interface.h

	# 1. the node's group and mode are the group policy's (patch-zzz-2376,
	# checked by gpu_access_test.sh: 0660 root:video); the seat patch leaves
	# the make_dev line alone and adds the grab check on top of it
	if grep -qE 'GID_WHEEL, 0600' "$_os"; then
		echo "the seat patch makes the node 0600 root:wheel again: the node is 0660 root:video"
	fi
	if ! grep -qE 'make_dev\(&nvkms_cdevsw,' "$_os"; then
		echo "the modeset node is not created by make_dev any more"
	fi
	if ! grep -qE 'UID_ROOT, GID_WHEEL, 0666,' "$_os"; then
		echo "the seat patch no longer leaves the node mode to the group policy patch"
	fi

	# 2. the grab path asks the OS layer, and it asks first
	_fn=$(awk '/^static NvBool GrabModesetOwnership/,/^}/' "$_core")
	_grab=$(printf '%s\n' "$_fn" | grep -n 'nvkms_cbsd_modeset_grab_allowed(' | head -1 | cut -d: -f1)
	_yield=$(printf '%s\n' "$_fn" | grep -n 'cbsdConsoleYield(' | head -1 | cut -d: -f1)
	if [ -z "$_grab" ]; then
		echo "the grab path does not ask the OS layer"
	fi
	if [ -z "$_yield" ]; then
		echo "the console owner yield is gone (the patch order changed)"
	elif [ -n "$_grab" ] && [ "$_grab" -ge "$_yield" ]; then
		echo "the grab path asks the OS layer after the console owner yields"
	fi
	# the check must be inside GrabModesetOwnership
	if ! printf '%s\n' "$_fn" | grep -q 'nvkms_cbsd_modeset_grab_allowed('; then
		echo "GrabModesetOwnership does not ask the OS layer"
	fi
	if ! printf '%s\n' "$_fn" | grep -A 2 'nvkms_cbsd_modeset_grab_allowed(' \
	    | grep -q 'return FALSE;'; then
		echo "GrabModesetOwnership does not refuse anybody"
	fi

	# 3. both copies of the OS interface header declare the same hook
	_a=$(grep -h 'nvkms_cbsd_modeset_grab_allowed(' "$_hdr" | head -1)
	_b=$(grep -h 'nvkms_cbsd_modeset_grab_allowed(' "$_ogkmhdr" | head -1)
	if [ -z "$_a" ]; then
		echo "the OS interface header of the driver does not declare the hook"
	fi
	if [ -z "$_b" ]; then
		echo "the OS interface header of the modeset core does not declare the hook"
	fi
	if [ -n "$_a" ] && [ "$_a" != "$_b" ]; then
		echo "the two copies of the OS interface header declare the hook differently"
	fi

	# 3b. the display write hook (six commands that change what the screen
	# shows ask it): the same declaration in both headers, and the OS layer
	# defines it next to the grab hook
	_wa=$(grep -h '^NvBool nvkms_cbsd_display_write_allowed(' "$_hdr" | head -1)
	_wb=$(grep -h '^NvBool nvkms_cbsd_display_write_allowed(' "$_ogkmhdr" | head -1)
	if [ -z "$_wa" ]; then
		echo "the OS interface header of the driver does not declare the display write hook"
	fi
	if [ -z "$_wb" ]; then
		echo "the OS interface header of the modeset core does not declare the display write hook"
	fi
	if [ -n "$_wa" ] && [ "$_wa" != "$_wb" ]; then
		echo "the two copies of the OS interface header declare the display write hook differently"
	fi
	if ! grep -q '^nvkms_cbsd_display_write_allowed(NvBool isKernelClient)' "$_os"; then
		echo "the OS layer does not define the display write hook"
	fi

	# 3c. the hook of the native DRM module and the operations it names:
	# the same declaration and the same enum in both headers, one
	# definition in the OS layer, the credential of the caller (never a
	# kernel client's), an unknown operation refused
	_sa=$(grep -h '^NvBool nvkms_cbsd_seat_allowed(' "$_hdr" | head -1)
	_sb=$(grep -h '^NvBool nvkms_cbsd_seat_allowed(' "$_ogkmhdr" | head -1)
	if [ -z "$_sa" ] || [ -z "$_sb" ]; then
		echo "an OS interface header does not declare nvkms_cbsd_seat_allowed"
	elif [ "$_sa" != "$_sb" ]; then
		echo "the two copies of the OS interface header declare nvkms_cbsd_seat_allowed differently"
	fi
	_ea=$(awk '/^enum NvKmsCbsdSeatOp \{/,/^\};/' "$_hdr")
	_eb=$(awk '/^enum NvKmsCbsdSeatOp \{/,/^\};/' "$_ogkmhdr")
	if [ -z "$_ea" ] || [ "$_ea" != "$_eb" ]; then
		echo "the two copies of the OS interface header do not carry the same enum NvKmsCbsdSeatOp"
	fi
	_sf=$(awk '/^nvkms_cbsd_seat_allowed\(NvU32 op\)/,/^}/' "$_os")
	if [ -z "$_sf" ]; then
		echo "the OS layer does not define nvkms_cbsd_seat_allowed"
	else
		printf '%s\n' "$_sf" | grep -q 'op >= NV_SEAT_OP_COUNT' ||
		    echo "nvkms_cbsd_seat_allowed does not refuse an unknown operation"
		printf '%s\n' "$_sf" | grep -q 'nv_seat_decide((enum NvKmsCbsdSeatOp)op, NV_FALSE)' ||
		    echo "nvkms_cbsd_seat_allowed does not judge the caller as a user-space client"
	fi

	# 4. the seat ioctl
	if ! grep -q 'NVKMS_IOCTL_CBSD_SEAT_CMD' "$_ioc"; then
		echo "the seat ioctl number is not defined"
	fi
	if ! grep -q 'struct NvKmsCbsdSeatParams' "$_ioc"; then
		echo "the seat ioctl parameters are not defined"
	fi
	if ! grep -q 'NVKMS_IOCTL_CBSD_SEAT_CMD)' "$_os"; then
		echo "the OS layer does not dispatch the seat ioctl"
	fi
	if ! grep -q 'nv_seat_ioctl(' "$_os"; then
		echo "the OS layer does not call the seat glue"
	fi
	if ! grep -qE 'curthread->td_ucred->cr_uid' "$_os"; then
		echo "the OS layer does not pass the caller's uid to the seat glue"
	fi

	# 4b. a refusal says why, and at most once a second
	if ! grep -q 'ppsratecheck(&nv_seat_log_last\[op\]' "$_os"; then
		echo "a refused grab is not logged, or the log is not rate limited"
	fi
	if ! grep -q 'display %s refused for uid %u' "$_os" || ! grep -qF '[NV_SEAT_OP_GRAB] = "grab",' "$_os"; then
		echo "the log line of a refused grab does not name the uid"
	fi

	# 4c. the documentation names the request and the refusals
	for _w in NVKMS_IOCTL_CBSD_SEAT 0x7fffffff 'parameter size' 'display grab refused' 'seat_grant_uid'; do
		if ! grep -q -e "$_w" "$REPO/man/nvidia.4" || { [ "$_w" != "parameter size" ] && ! grep -q -e "$_w" "$REPO/README.md"; }; then
			echo "man/nvidia.4 or README.md does not mention $_w"
		fi
	done

	# 5. the sysctls
	if ! grep -q 'nv_seat_sysctl_init()' "$_os"; then
		echo "the seat sysctls are never registered"
	fi
	if ! grep -q 'nv_seat_exit()' "$_os"; then
		echo "the seat lock is never torn down"
	fi
	# a failed load tears the lock down too
	if [ "$(grep -c 'nv_seat_exit();' "$_os")" -lt 2 ]; then
		echo "the failed-load path leaves the seat lock initialized"
	fi
	# the lock and the policy exist before the node can be opened
	_init=$(grep -n 'nv_seat_init();' "$_os" | head -1 | cut -d: -f1)
	_node=$(grep -n 'nvkms_dev = make_dev' "$_os" | head -1 | cut -d: -f1)
	if [ -z "$_init" ] || [ -z "$_node" ] || [ "$_init" -ge "$_node" ]; then
		echo "the seat lock is initialized after the node is created"
	fi
	# a root inside a jail is not the seat daemon
	if [ "$(grep -c 'jailed(' "$_os")" -lt 2 ]; then
		echo "the OS layer does not treat a jailed credential as a stranger in both places"
	fi

	# 6. the seat glue is in the tree
	if ! grep -q 'src/gb10-seat/nv_seat_policy.h' "$REPO/scripts/prepare-tree.sh"; then
		echo "prepare-tree.sh does not copy the seat policy into the tree"
	fi
	if ! grep -q 'src/gb10-seat/nv_seat_glue.h' "$REPO/scripts/prepare-tree.sh"; then
		echo "prepare-tree.sh does not copy the seat glue into the tree"
	fi
}

stage "$T/stage"
out=$(checks "$T/stage")
if [ -z "$out" ]; then
	ok "the patched sources hold the display-ownership contract"
else
	echo "$out"
	bad "the patched sources break the contract"
fi

# Every check must be able to fail: break the patched files one at a time.
break_and_expect() {	# break_and_expect <name> <file> <sed or perl>
	_name=$1
	_file=$2
	_expr=$3
	rm -rf "$T/broken"
	cp -R "$T/stage" "$T/broken"
	case "$_expr" in
	perl:*)
		perl -0pe "${_expr#perl:}" "$T/broken/$_file" > "$T/broken/$_file.new"
		;;
	*)
		sed -e "$_expr" "$T/broken/$_file" > "$T/broken/$_file.new"
		;;
	esac
	mv "$T/broken/$_file.new" "$T/broken/$_file"
	if cmp -s "$T/stage/$_file" "$T/broken/$_file"; then
		bad "the mutant $_name changed nothing"
		return
	fi
	if [ -z "$(checks "$T/broken")" ]; then
		bad "the mutant $_name is not caught"
	else
		ok "the mutant $_name is caught"
	fi
}

break_and_expect "the seat patch makes the node 0600 root:wheel" \
    tarball/nvidia-modeset/nvidia-modeset-freebsd.c \
    's/UID_ROOT, GID_WHEEL, 0666,/UID_ROOT, GID_WHEEL, 0600,/'
break_and_expect "the grab path does not ask" \
    ogkm/src/nvidia-modeset/src/nvkms.c \
    's/nvkms_cbsd_modeset_grab_allowed(/nvkms_cbsd_modeset_grab_allowed_disabled(/'
break_and_expect "the grab path asks after the yield" \
    ogkm/src/nvidia-modeset/src/nvkms.c \
    'perl:s/(    if \(!nvkms_cbsd_modeset_grab_allowed\(\n            pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE\)\) \{\n        return FALSE;\n    \}\n\n)//s; s/(            pDevEvo->cbsdConsoleYield\(pDevEvo->cbsdConsoleArg\);\n)/$1    if (!nvkms_cbsd_modeset_grab_allowed(\n            pOpen->clientType == NVKMS_CLIENT_KERNEL_SPACE)) {\n        return FALSE;\n    }\n/'
break_and_expect "the grab path refuses nobody" \
    ogkm/src/nvidia-modeset/src/nvkms.c \
    's/^        return FALSE;$/        return TRUE;/'
break_and_expect "the driver copy loses the hook" \
    tarball/nvidia-modeset/nvidia-modeset-os-interface.h \
    's/nvkms_cbsd_modeset_grab_allowed/nvkms_cbsd_modeset_grab_allowed_x/'
break_and_expect "the core copy loses the hook" \
    ogkm/src/nvidia-modeset/os-interface/include/nvidia-modeset-os-interface.h \
    's/nvkms_cbsd_modeset_grab_allowed/nvkms_cbsd_modeset_grab_allowed_x/'
break_and_expect "the driver copy loses the display write hook" \
    tarball/nvidia-modeset/nvidia-modeset-os-interface.h \
    's/nvkms_cbsd_display_write_allowed/nvkms_cbsd_display_write_allowed_x/'
break_and_expect "the core copy loses the display write hook" \
    ogkm/src/nvidia-modeset/os-interface/include/nvidia-modeset-os-interface.h \
    's/nvkms_cbsd_display_write_allowed/nvkms_cbsd_display_write_allowed_x/'
break_and_expect "the two copies declare the display write hook differently" \
    ogkm/src/nvidia-modeset/os-interface/include/nvidia-modeset-os-interface.h \
    's/nvkms_cbsd_display_write_allowed(NvBool isKernelClient)/nvkms_cbsd_display_write_allowed(int isKernelClient)/'
break_and_expect "the OS layer does not define the display write hook" \
    tarball/nvidia-modeset/nvidia-modeset-freebsd.c \
    's/^nvkms_cbsd_display_write_allowed(NvBool isKernelClient)/nvkms_cbsd_display_write_allowed_x(NvBool isKernelClient)/'
break_and_expect "the driver copy loses the DRM seat hook" \
    tarball/nvidia-modeset/nvidia-modeset-os-interface.h \
    's/nvkms_cbsd_seat_allowed/nvkms_cbsd_seat_allowed_x/'
break_and_expect "the core copy loses the DRM seat hook" \
    ogkm/src/nvidia-modeset/os-interface/include/nvidia-modeset-os-interface.h \
    's/nvkms_cbsd_seat_allowed/nvkms_cbsd_seat_allowed_x/'
break_and_expect "the two copies declare the DRM seat hook differently" \
    ogkm/src/nvidia-modeset/os-interface/include/nvidia-modeset-os-interface.h \
    's/nvkms_cbsd_seat_allowed(NvU32 op)/nvkms_cbsd_seat_allowed(int op)/'
break_and_expect "the two copies carry different operations" \
    ogkm/src/nvidia-modeset/os-interface/include/nvidia-modeset-os-interface.h \
    's/NV_SEAT_OP_DRM_DELEGATE,/NV_SEAT_OP_DRM_DELEGATE, NV_SEAT_OP_EXTRA,/'
break_and_expect "the OS layer does not define the DRM seat hook" \
    tarball/nvidia-modeset/nvidia-modeset-freebsd.c \
    's/^nvkms_cbsd_seat_allowed(NvU32 op)/nvkms_cbsd_seat_allowed_x(NvU32 op)/'
break_and_expect "the DRM seat hook accepts an unknown operation" \
    tarball/nvidia-modeset/nvidia-modeset-freebsd.c \
    's/op >= NV_SEAT_OP_COUNT/op > 0xffffu/'
break_and_expect "the DRM seat hook judges a kernel client" \
    tarball/nvidia-modeset/nvidia-modeset-freebsd.c \
    's/nv_seat_decide((enum NvKmsCbsdSeatOp)op, NV_FALSE)/nv_seat_decide((enum NvKmsCbsdSeatOp)op, NV_TRUE)/'
break_and_expect "the seat ioctl is not dispatched" \
    tarball/nvidia-modeset/nvidia-modeset-freebsd.c \
    's/NVKMS_IOCTL_CBSD_SEAT_CMD/NVKMS_IOCTL_CBSD_SEAT_CMD_X/'
break_and_expect "the caller uid is not passed" \
    tarball/nvidia-modeset/nvidia-modeset-freebsd.c \
    's/curthread->td_ucred->cr_uid/(uid_t)0/'
break_and_expect "a refused grab is not logged" \
    tarball/nvidia-modeset/nvidia-modeset-freebsd.c \
    's/display %s refused for uid/%s refused for uid/'
break_and_expect "the refusal log is not rate limited" \
    tarball/nvidia-modeset/nvidia-modeset-freebsd.c \
    's/ppsratecheck(/always(/'
break_and_expect "the sysctls are never registered" \
    tarball/nvidia-modeset/nvidia-modeset-freebsd.c \
    's/nv_seat_sysctl_init()/nv_seat_sysctl_init_x()/'
break_and_expect "the seat lock is never torn down" \
    tarball/nvidia-modeset/nvidia-modeset-freebsd.c \
    's/nv_seat_exit()/nv_seat_exit_x()/'
break_and_expect "the failed-load path keeps the seat lock" \
    tarball/nvidia-modeset/nvidia-modeset-freebsd.c \
    'perl:s/            nv_seat_exit\(\);\n//'
break_and_expect "the seat lock is initialized after the node" \
    tarball/nvidia-modeset/nvidia-modeset-freebsd.c \
    'perl:s/        nv_seat_init\(\);\n\n//; s/(        nvkms_linux_compat_load\(\);\n)/$1        nv_seat_init();\n/'
break_and_expect "a jailed root is the seat daemon again in the ioctl" \
    tarball/nvidia-modeset/nvidia-modeset-freebsd.c \
    's/jailed(curthread->td_ucred) ? NV_SEAT_UID_NONE :/0 ? NV_SEAT_UID_NONE :/'
break_and_expect "a jailed root may take the display" \
    tarball/nvidia-modeset/nvidia-modeset-freebsd.c \
    's/uid = jailed(cred) ? NV_SEAT_UID_NONE :/uid = 0 ? NV_SEAT_UID_NONE :/'

if [ "$failed" -ne 0 ]; then
	echo "seat_owner_patch_test.sh: FAIL ($failed failures)"
	exit 1
fi
echo "seat_owner_patch_test.sh: PASS ($passed checks)"
