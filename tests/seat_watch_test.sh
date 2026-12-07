#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# seat_watch_test.sh - Track #2375: the native DRM module is told when the
# seat grant is revoked, so it gives the display up at once.
#
# nvidia-drm.ko takes NVKMS modeset ownership for the granted session on the
# session's first permitted display write.  When the seat daemon revokes the
# grant, that ownership must not outlive it: the KAPI member cbsdSeatWatch
# registers a callback with the OS layer of nvidia-modeset.ko, which calls
# it after every revoke.
#
#   (a) the registry (driver/core/seat/nv_seat_watch.h) is compiled in user
#       space against a fake shared-exclusive lock and driven: a revoke
#       calls every entry once with its data, under the shared lock; a
#       duplicate and a full registry are refused; a removed entry is not
#       called and its slot is reused;
#   (b) pins on the patched OS layer: the hook forwards to the registry, the
#       seat ioctl tells the watchers after, and only after, a successful
#       revoke, the registry exists before the node and is gone at unload;
#   (c) a pin on the patched core: the KAPI function forwards to the hook;
#   (d) every check is run against planted defects.
#
# Run: sh tests/seat_watch_test.sh
set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd)
. "$REPO/scripts/lib.sh"
. "$TESTSDIR/pins_lib.sh"
. "$TESTSDIR/patch_lib.sh"
WORK=${GB10_WORK:-$REPO/work}
ver=$(sources_get "$REPO/SOURCES" ogkm_tag) || { echo "FAIL: no ogkm_tag in SOURCES"; exit 1; }
OGKMSRC=$WORK/sources/open-gpu-kernel-modules-$ver
TARBALLSRC=$WORK/sources/NVIDIA-FreeBSD-x86_64-$ver/src/nvidia-modeset
HEADER=$REPO/driver/core/seat/nv_seat_watch.h
HARNESS=$TESTSDIR/data/nvidia_seat_watch_harness.c
FAKE=$TESTSDIR/seat_policy
KAPI_C=src/nvidia-modeset/kapi/src/nvkms-kapi.c

mkdir -p "${TMPDIR:-$REPO/tmp}"
T=$(mktemp -d "${TMPDIR:-$REPO/tmp}/seat-watch.XXXXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT HUP INT QUIT TERM

passed=0
failed=0
ok() { echo "ok   $1"; passed=$((passed + 1)); }
bad() { echo "FAIL $1"; failed=$((failed + 1)); }

[ -f "$TARBALLSRC/nvidia-modeset-freebsd.c" ] || { echo "FAIL: missing the driver sources under $TARBALLSRC (set GB10_WORK)"; exit 1; }
[ -f "$OGKMSRC/$KAPI_C" ] || { echo "FAIL: missing the open modeset core under $OGKMSRC (set GB10_WORK)"; exit 1; }

# the patched OS layer and the patched KAPI source
mkdir -p "$T/os/nvidia-modeset" "$T/core/$(dirname "$KAPI_C")"
cp "$TARBALLSRC/nvidia-modeset-freebsd.c" "$T/os/nvidia-modeset/"
apply_series_files "$REPO/patches/freebsd" "$T/os" nvidia-modeset/nvidia-modeset-freebsd.c ||
    { echo "FAIL the patches of nvidia-modeset-freebsd.c do not apply"; exit 1; }
OS=$T/os/nvidia-modeset/nvidia-modeset-freebsd.c
cp "$OGKMSRC/$KAPI_C" "$T/core/$KAPI_C"
apply_series_files "$REPO/patches/ogkm" "$T/core" "$KAPI_C" ||
    { echo "FAIL the KAPI source patch does not apply"; exit 1; }
CORE=$T/core/$KAPI_C

# --- (a) the registry ------------------------------------------------------
# registry_problems <header>: build and run the harness against the header
registry_problems() {
	rm -rf "$T/h"
	mkdir -p "$T/h"
	cp "$1" "$T/h/nv_seat_watch.h"
	if ! cc -std=gnu11 -O1 -Wall -Wextra -Wno-unused-function -Werror \
	    -I "$T/h" -I "$FAKE" -o "$T/h/h" "$HARNESS" > "$T/h/build.out" 2>&1; then
		echo "the harness does not build: $(head -3 "$T/h/build.out" | tr '\n' ' ')"
		return
	fi
	{ (ulimit -c 0; "$T/h/h") > "$T/h/run.out" 2>&1; } 2>/dev/null || echo "the harness fails: $(head -4 "$T/h/run.out" | tr '\n' ' ')"
}

out=$(registry_problems "$HEADER")
if [ -z "$out" ]; then
	ok "the registry passes every scenario ($(tail -1 "$T/h/run.out"))"
else
	echo "$out"
	bad "the registry is wrong"
fi

# --- (b) the OS layer --------------------------------------------------------
# os_problems <patched file>
os_problems() {
	_s=$(pin_strip "$1")
	pin_has "$_s" '^#include "nv_seat_watch.h"$' || echo "the OS layer does not include nv_seat_watch.h"
	_hook=$(printf '%s\n' "$_s" | awk '/^nvkms_cbsd_seat_watch\(/ { on = 1 } on { print } on && /^}/ { exit }')
	[ -n "$_hook" ] || { echo "the hook nvkms_cbsd_seat_watch is missing"; return; }
	printf '%s\n' "$_hook" | tr '\n' ' ' | tr -s ' ' | grep -Eq 'int error = nv_seat_watch_set\(revoked, data\); if \(error == 0\) \{ return NV_TRUE; \} .*if \(revoked != NULL\) \{ printf\(.*\} return NV_FALSE;' ||
	    echo "the hook does not return NV_TRUE on success, say why on a refused registration and return NV_FALSE"
	_ep=$(printf '%s\n' "$_s" | awk '/^nvkms_cbsd_seat_epoch\(/ { on = 1 } on { print } on && /^}/ { exit }')
	printf '%s\n' "$_ep" | grep -q 'return (NvU32)nv_seat_epoch_get();' || echo "the epoch hook does not return the epoch of the seat"
	_ioc=$(printf '%s\n' "$_s" | awk '/^static int nvkms_ioctl\(/ { on = 1 } on { print } on && /^}/ { exit }')
	_call=$(printf '%s\n' "$_ioc" | grep -n 'status = nv_seat_ioctl(' | head -1 | cut -d: -f1)
	_note=$(printf '%s\n' "$_ioc" | grep -n 'nv_seat_watch_notify_revoked(nv_seat_epoch_get());' | head -1 | cut -d: -f1)
	if [ -z "$_call" ] || [ -z "$_note" ]; then
		echo "the seat ioctl does not tell the watchers after nv_seat_ioctl"
	elif [ "$_note" -le "$_call" ]; then
		echo "the watchers are told before the revoke happened"
	fi
	printf '%s\n' "$_ioc" | tr '\n' ' ' | tr -s ' ' | grep -Eq 'if \(status == 0 && \(\(struct NvKmsCbsdSeatParams \*\)data\)->op == NVKMS_CBSD_SEAT_REVOKE\) \{ nv_seat_watch_notify_revoked\(nv_seat_epoch_get\(\)\); \}' ||
	    echo "the watchers are not told exactly on a successful revoke"
	printf '%s\n' "$_ioc" | grep -c 'nv_seat_watch_notify_revoked' | grep -qx 1 ||
	    echo "the watchers are told in more than one place of the ioctl"
	_load=$(printf '%s\n' "$_s" | grep -n 'nv_seat_watch_init();' | head -1 | cut -d: -f1)
	_node=$(printf '%s\n' "$_s" | grep -n 'nvkms_dev = make_dev' | head -1 | cut -d: -f1)
	if [ -z "$_load" ]; then
		echo "nv_seat_watch_init() is missing from the load path"
	elif [ -z "$_node" ]; then
		echo "nvkms_dev = make_dev is not found; the order check cannot run"
	elif [ "$_load" -ge "$_node" ]; then
		echo "the watch registry is created after the node"
	fi
	[ "$(printf '%s\n' "$_s" | grep -c 'nv_seat_watch_exit();')" -ge 2 ] ||
	    echo "the watch registry is not destroyed on both the failed load and the unload"
}

out=$(os_problems "$OS")
if [ -z "$out" ]; then
	ok "the OS layer holds the registry, the hook and the notification after a revoke"
else
	echo "$out"
	bad "the OS layer does not hold the seat watch"
fi

# --- (c) the core --------------------------------------------------------------
core_problems() {
	_s=$(pin_strip "$1")
	_f=$(printf '%s\n' "$_s" | awk '/^static NvBool CbsdSeatWatch\(/ { on = 1 } on { print } on && /^}/ { exit }')
	[ -n "$_f" ] || { echo "CbsdSeatWatch is missing from the core"; return; }
	printf '%s\n' "$_f" | grep -q 'return nvkms_cbsd_seat_watch(revoked, data);' ||
	    echo "CbsdSeatWatch does not return nvkms_cbsd_seat_watch(revoked, data)"
}
out=$(core_problems "$CORE")
if [ -z "$out" ]; then
	ok "the KAPI function forwards both arguments to the OS hook"
else
	echo "$out"
	bad "the KAPI function does not forward to the OS hook"
fi

# --- (d) planted defects ---------------------------------------------------------
hmutant() {
	perl -0pe "$2" "$HEADER" > "$T/h.mut"
	if cmp -s "$HEADER" "$T/h.mut"; then bad "the registry mutant $1 changed nothing"; return; fi
	if [ -z "$(registry_problems "$T/h.mut")" ]; then bad "the registry mutant $1 is not caught"; else ok "the registry mutant $1 is caught"; fi
}
omutant() {
	perl -0pe "$2" "$OS" > "$T/os.mut"
	if cmp -s "$OS" "$T/os.mut"; then bad "the OS mutant $1 changed nothing"; return; fi
	if [ -z "$(os_problems "$T/os.mut")" ]; then bad "the OS mutant $1 is not caught"; else ok "the OS mutant $1 is caught"; fi
}
omutant_says() {
	perl -0pe "$2" "$OS" > "$T/os.mut"
	if cmp -s "$OS" "$T/os.mut"; then bad "the OS mutant $1 changed nothing"; return; fi
	if os_problems "$T/os.mut" | grep -q "$3"; then ok "the OS mutant $1 is caught with the right message"; else bad "the OS mutant $1 does not say why"; fi
}
cmutant() {
	perl -0pe "$2" "$CORE" > "$T/core.mut"
	if cmp -s "$CORE" "$T/core.mut"; then bad "the core mutant $1 changed nothing"; return; fi
	if [ -z "$(core_problems "$T/core.mut")" ]; then bad "the core mutant $1 is not caught"; else ok "the core mutant $1 is caught"; fi
}

hmutant "the notification does not hold the shared lock" 's/\tsx_slock\(&nv_seat_watch_lock\);\n//; s/\tsx_sunlock\(&nv_seat_watch_lock\);\n//'
hmutant "the notification holds the exclusive lock" 's/sx_slock\(&nv_seat_watch_lock\)/sx_xlock(&nv_seat_watch_lock)/; s/sx_sunlock\(&nv_seat_watch_lock\)/sx_xunlock(&nv_seat_watch_lock)/'
hmutant "the last entry is never told" 's/(nv_seat_watch_notify_revoked.*?i < NV_SEAT_WATCH_MAX)/$1 - 1/s'
hmutant "the callback gets no data" 's/revoked\(nv_seat_watchers\[i\]\.data, epoch\)/revoked(NULL, epoch)/'
hmutant "the callback gets no epoch" 's/revoked\(nv_seat_watchers\[i\]\.data, epoch\)/revoked(nv_seat_watchers[i].data, 0)/'
hmutant "a duplicate is accepted" 's/nv_seat_watchers\[i\]\.data == data\)/0)/'
hmutant "a removal leaves the entry" 's/\t\t\t\tnv_seat_watchers\[i\]\.revoked = NULL;\n\t\t\t\tnv_seat_watchers\[i\]\.data = NULL;\n//'
hmutant "a removal reports nothing" 's/(nv_seat_watchers\[i\]\.data = NULL;\n\t\t\t\t)error = 0;/$1error = ENOENT;/'
hmutant "a full registry overwrites the first entry" 's/if \(revoked != NULL && free_slot >= 0\)/if (revoked != NULL)/; s/int free_slot = -1;/int free_slot = 0;/'
hmutant "registration does not take the exclusive lock" 's/(nv_seat_watch_set.*?)\tsx_xlock\(&nv_seat_watch_lock\);\n/$1/s'
hmutant "the lock is not destroyed" 's/\tsx_destroy\(&nv_seat_watch_lock\);\n//'

omutant "the hook drops the data" 's/error = nv_seat_watch_set\(revoked, data\)/error = nv_seat_watch_set(revoked, NULL)/'
omutant "the hook always succeeds" 's/(all entries are taken"\);\n    \}\n    )return NV_FALSE;/$1return NV_TRUE;/'
omutant "the hook says nothing on a refused registration" 's/        printf\("nvidia-modeset: seat watch registration.*?"all entries are taken"\);\n//s'
omutant "the hook is noisy about a removal" 's/    if \(revoked != NULL\) \{\n        printf/    {\n        printf/'
omutant "the hook returns NV_FALSE on success" 's/(error == 0\) \{\n        return )NV_TRUE;/$1NV_FALSE;/'
omutant "the notice carries no epoch" 's/nv_seat_watch_notify_revoked\(nv_seat_epoch_get\(\)\);/nv_seat_watch_notify_revoked(0);/'
omutant "the epoch hook is missing" 's/(nvkms_cbsd_seat_epoch\(void\)\n\{\n    return )\(NvU32\)nv_seat_epoch_get\(\);/${1}0;/'
omutant "the watchers are told before the revoke" 's/(        status = nv_seat_ioctl)/        nv_seat_watch_notify_revoked(nv_seat_epoch_get());\n$1/'
omutant "the watchers are told on every seat ioctl" 's/if \(status == 0 &&\n\s+\(\(struct NvKmsCbsdSeatParams \*\)data\)->op == NVKMS_CBSD_SEAT_REVOKE\) \{/if (status == 0) {/'
omutant "the watchers are told on a failed revoke" 's/if \(status == 0 &&\n/if (1 \&\&\n/'
omutant "the watchers are told on a grant" 's/NVKMS_CBSD_SEAT_REVOKE\) \{/NVKMS_CBSD_SEAT_GRANT) {/'
omutant "the registry is created after the node" 's/        nv_seat_watch_init\(\);\n//; s/(        nvkms_linux_compat_load\(\);\n)/$1        nv_seat_watch_init();\n/'
omutant_says "the registry is never created" 's/        nv_seat_watch_init\(\);\n//' "is missing from the load path"
omutant "the failed load keeps the registry" 's/            nv_seat_watch_exit\(\);\n//'
omutant "the unload keeps the registry" 's/        nv_seat_watch_exit\(\);\n        nv_seat_exit\(\);/        nv_seat_exit();/'
omutant "the header is not included" 's/#include "nv_seat_watch.h"\n//'
cmutant "the KAPI function always succeeds" 's/return nvkms_cbsd_seat_watch\(revoked, data\);/nvkms_cbsd_seat_watch(revoked, data);\n    return NV_TRUE;/'
cmutant "the KAPI function drops the callback" 's/return nvkms_cbsd_seat_watch\(revoked, data\);/return nvkms_cbsd_seat_watch(NULL, data);/'

if [ "$failed" -ne 0 ]; then
	echo "seat_watch_test.sh: FAIL ($failed failures, $passed ok)"
	exit 1
fi
echo "seat_watch_test.sh: PASS ($passed checks)"
