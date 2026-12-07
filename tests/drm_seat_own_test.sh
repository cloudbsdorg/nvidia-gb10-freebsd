#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# drm_seat_own_test.sh - Track #2375: NVKMS modeset ownership of
# nvidia-drm.ko follows the seat, not DRM master.
#
# Before the change a file became DRM master and nvidia-drm grabbed NVKMS
# ownership for it at once, so any user that opened the node first took the
# display from the console.  Now master_set takes nothing; the first display
# write or delegation the seat allows to a file that is DRM master takes
# the display (nv_drm_cbsd_take_display, called from nv_drm_ioctl right
# after the seat check), master_drop gives it up only when this module took
# it, and the seat daemon's revoke (the KAPI member cbsdSeatWatch) gives it
# up at once.
#
#   (a) the real master_set, master_drop and ownership functions are cut out
#       of the patched nvidia-drm-drv.c and run in user space against fakes
#       of the DRM core and of the KAPI table (tests/data/
#       nvidia_drm_seat_own_harness.c).  The C scenarios characterize what
#       a caller the seat allows sees (the granted session, root, the device
#       that drives the console framebuffer) and pass on the code before the
#       change as well; the N scenarios are the new rules.  Run with
#       DRM_SEAT_OWN_BASE=<patches dir without the ownership patches> to see
#       the C scenarios pass on the old code;
#   (b) pins: the ownership check comes right after the seat check and
#       before drm_ioctl in nv_drm_ioctl; the device registers for revokes
#       when it loads (a device that cannot register does not load) and
#       removes the entry before it frees the NVKMS device; the lock exists;
#   (c) every check is run against planted defects.
#
# Run: sh tests/drm_seat_own_test.sh
set -u
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd)
. "$REPO/scripts/lib.sh"
. "$TESTSDIR/pins_lib.sh"
WORK=${GB10_WORK:-$REPO/work}
PATCHES=${DRM_SEAT_OWN_BASE:-$REPO/patches}
ver=$(sources_get "$REPO/SOURCES" ogkm_tag) || { echo "FAIL: no ogkm_tag in SOURCES"; exit 1; }
PRISTINE=$WORK/sources/NVIDIA-FreeBSD-x86_64-$ver/src
LIBDRM=/usr/local/include/libdrm
HARNESS=$TESTSDIR/data/nvidia_drm_seat_own_harness.c

mkdir -p "${TMPDIR:-$REPO/tmp}"
T=$(mktemp -d "${TMPDIR:-$REPO/tmp}/drm-seat-own.XXXXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT HUP INT QUIT TERM

passed=0
failed=0
ok() { echo "ok   $1"; passed=$((passed + 1)); }
bad() { echo "FAIL $1"; failed=$((failed + 1)); }

[ -f "$PRISTINE/nvidia-drm/nvidia-drm-drv.c" ] || { echo "FAIL: missing the driver sources under $PRISTINE (set GB10_WORK)"; exit 1; }
[ -f "$LIBDRM/drm.h" ] || { echo "FAIL: $LIBDRM/drm.h is missing (pkg install libdrm)"; exit 1; }

# stage <dir>: the patched driver file and headers
stage() {
	_d=$1
	rm -rf "$_d"
	mkdir -p "$_d/tree/nvidia-drm" "$_d/tree/common/inc" "$_d/inc/drm"
	cp "$PRISTINE/nvidia-drm/nvidia-drm-drv.c" "$_d/tree/nvidia-drm/nvidia-drm-drv.c"
	for _p in "$PATCHES"/patch-*nvidia-drm-drv.c; do
		patch -d "$_d/tree" -p0 -E -s -F0 -i "$_p" ||
		    { echo "FAIL the patch $_p does not apply"; exit 1; }
	done
	cp "$PRISTINE/common/inc/nvkms-kapi.h" "$_d/tree/common/inc/nvkms-kapi.h"
	patch -d "$_d/tree" -p0 -E -s -F0 -i "$REPO/patches/patch-common_inc_nvkms-kapi.h" ||
	    { echo "FAIL the KAPI header patch does not apply"; exit 1; }
	cp "$_d/tree/common/inc/nvkms-kapi.h" "$_d/inc/nvkms-kapi.h"
	cp "$REPO/src/nvidia-drm-seat/nv_drm_seat.h" "$_d/inc/nv_drm_seat.h"
	printf '#include <drm.h>\n' > "$_d/inc/drm/drm.h"
}

# extract_spans <drv.c> <out>: the ownership helpers (when there are any), master_set,
# and master_drop
extract_spans() {
	awk '
	{ line[NR] = $0 }
	END {
		first = 0
		for (i = 1; i <= NR; i++)
			if (index(line[i], "NVKMS modeset ownership follows the seat, not DRM")) { first = i; break }
		if (first) {
			while (first > 1 && line[first] != "/*") first--
		} else {
			for (i = 1; i <= NR; i++)
				if (line[i] ~ /^static int __nv_drm_master_set\(/) { first = i; break }
		}
		last = 0
		for (i = first; i < NR; i++)
			if (line[i] == "static" && line[i + 1] ~ /^int nv_drm_reset_input_colorspace\(/) { last = i - 1; break }
		for (i = first; i <= last; i++) print line[i]
		print ""
		for (i = 1; i < NR; i++)
			if (line[i] == "static" && line[i + 1] ~ /^void nv_drm_master_drop\(/) {
				for (j = i; j <= NR; j++) { print line[j]; if (line[j] == "}") break }
				break
			}
	}' "$1" > "$2"
	grep -q '__nv_drm_master_set' "$2" && grep -q 'nv_drm_master_drop' "$2"
}

# harness_problems <drv.c>: build and run the harness against the code of this file
harness_problems() {
	rm -rf "$T/h"
	mkdir -p "$T/h"
	extract_spans "$1" "$T/h/spans.inc" || { echo "the ownership functions are not in nvidia-drm-drv.c"; return; }
	_new=
	grep -q 'nv_drm_cbsd_take_display' "$T/h/spans.inc" && _new=-DNV_HARNESS_NEW
	if ! cc -std=gnu11 -w $_new -DNV_DRM_IS_CURRENT_MASTER_PRESENT -I "$T/h" -I "$T/stage/inc" \
	    -I "$PRISTINE/common/inc" -I "$PRISTINE/nvidia-drm" -I "$LIBDRM" \
	    -o "$T/h/h" "$HARNESS" > "$T/h/build.out" 2>&1; then
		echo "the harness does not build: $(grep -m3 'error' "$T/h/build.out" | tr '\n' ' ')"
		return
	fi
	{ (ulimit -c 0; "$T/h/h") > "$T/h/run.out" 2>&1; } 2>/dev/null || echo "the harness fails: $(head -6 "$T/h/run.out" | tr '\n' ' ')"
}

stage "$T/stage"
DRV=$T/stage/tree/nvidia-drm/nvidia-drm-drv.c

out=$(harness_problems "$DRV")
if [ -z "$out" ]; then
	ok "the ownership scenarios pass ($(tail -1 "$T/h/run.out"))"
else
	echo "$out"
	bad "the ownership scenarios fail"
fi

if ! grep -q 'nv_drm_cbsd_take_display' "$DRV"; then
	echo "drm_seat_own_test.sh: the old code passes the characterization ($passed ok, $failed failed); no pins or mutants on it"
	[ "$failed" -eq 0 ]
	exit
fi

# ---------------------------------------------------------------------
# (b) pins
# ---------------------------------------------------------------------
pin_problems() {
	_s=$(pin_strip "$1")
	_io=$(printf '%s\n' "$_s" | awk '/^static long nv_drm_ioctl\(/ { on = 1 } on { print } on && /^}/ { exit }')
	_ask=$(printf '%s\n' "$_io" | grep -n 'nv_drm_seat_refuses(nvKms, cmd)' | head -1 | cut -d: -f1)
	_take=$(printf '%s\n' "$_io" | grep -n '^    nv_drm_cbsd_take_display(dev, file_priv, cmd);$' | head -1 | cut -d: -f1)
	_drm=$(printf '%s\n' "$_io" | grep -n 'retcode = drm_ioctl(filp, cmd, arg);' | head -1 | cut -d: -f1)
	if [ -z "$_take" ]; then
		echo "nv_drm_ioctl does not take the display for a permitted command"
	elif [ -z "$_ask" ] || [ "$_take" -le "$_ask" ]; then
		echo "nv_drm_ioctl takes the display before it asks the seat"
	elif [ -z "$_drm" ] || [ "$_take" -ge "$_drm" ]; then
		echo "nv_drm_ioctl takes the display after drm_ioctl"
	fi
	# the registration, at the end of the load, and what a refusal does
	_load=$(printf '%s\n' "$_s" | awk '/^static int nv_drm_dev_load\(/ { on = 1 } on { print } on && /^}/ { exit }')
	printf '%s\n' "$_load" | tr '\n' ' ' | tr -s ' ' | grep -Eq 'if \(nvKms->cbsdSeatWatch == NULL \|\| !nvKms->cbsdSeatWatch\(nv_drm_cbsd_seat_revoked, nv_dev\)\) \{ NV_DRM_DEV_LOG_ERR\(nv_dev, "Failed to register for seat revokes"\); return -ENOSPC; \} return 0; \} ?$' ||
	    echo "nv_drm_dev_load does not register for seat revokes as its last step (and fail when it cannot)"
	# the removal, before the NVKMS device is freed and before the release
	_unl=$(printf '%s\n' "$_s" | awk '/^static void nv_drm_dev_unload\(/ { on = 1 } on { print } on && /^}/ { exit }')
	_rm=$(printf '%s\n' "$_unl" | grep -n 'nvKms->cbsdSeatWatch(NULL, nv_dev);' | head -1 | cut -d: -f1)
	_rel=$(printf '%s\n' "$_unl" | grep -n 'nv_drm_cbsd_release_ownership(nv_dev);' | head -1 | cut -d: -f1)
	_free=$(printf '%s\n' "$_unl" | grep -n 'nvKms->freeDevice(pDevice);' | head -1 | cut -d: -f1)
	if [ -z "$_rm" ]; then
		echo "nv_drm_dev_unload does not remove the seat watch"
	elif [ -z "$_free" ] || [ "$_rm" -ge "$_free" ]; then
		echo "nv_drm_dev_unload removes the seat watch after the NVKMS device is freed"
	fi
	if [ -z "$_rel" ]; then
		echo "nv_drm_dev_unload does not give the display up"
	elif [ -n "$_rm" ] && [ "$_rel" -le "$_rm" ]; then
		echo "nv_drm_dev_unload gives the display up before the watch is removed (a revoke could race it)"
	fi
	printf '%s\n' "$_s" | grep -q 'mutex_init(&nv_dev->cbsdOwnLock);' || echo "the ownership lock is never initialized"
	printf '%s\n' "$_s" | grep -q '^static void nv_drm_cbsd_seat_revoked(void \*data, NvU32 epoch);$' || echo "the revoke callback is not declared before its use"
}

out=$(pin_problems "$DRV")
if [ -z "$out" ]; then
	ok "nv_drm_ioctl takes the display after the seat check and before drm_ioctl; the device registers for revokes and removes the entry first"
else
	echo "$out"
	bad "the entry points do not hold the ownership rules"
fi

# the fields of the device structure
stage_priv() {
	mkdir -p "$T/priv/nvidia-drm"
	cp "$PRISTINE/nvidia-drm/nvidia-drm-priv.h" "$T/priv/nvidia-drm/"
	for _p in "$PATCHES"/patch-*nvidia-drm-priv.h; do
		patch -d "$T/priv" -p0 -E -s -F0 -i "$_p" || return 1
	done
}
stage_priv && grep -q 'struct mutex cbsdOwnLock;' "$T/priv/nvidia-drm/nvidia-drm-priv.h" && grep -q 'NvBool cbsdOwnsModeset;' "$T/priv/nvidia-drm/nvidia-drm-priv.h" &&
    ok "the device structure has the ownership lock and flag" || bad "the device structure lacks the ownership lock or flag"

# ---------------------------------------------------------------------
# (c) planted defects
# ---------------------------------------------------------------------
# smutant <name> <perl>: the scenarios must go red
smutant() {
	perl -0pe "$2" "$DRV" > "$T/drv.mut"
	if cmp -s "$DRV" "$T/drv.mut"; then bad "the ownership mutant $1 changed nothing"; return; fi
	if [ -z "$(harness_problems "$T/drv.mut")" ]; then bad "the ownership mutant $1 is not caught"; else ok "the ownership mutant $1 is caught"; fi
}
# pmutant <name> <perl>: the pins must go red
pmutant() {
	perl -0pe "$2" "$DRV" > "$T/drv.mut"
	if cmp -s "$DRV" "$T/drv.mut"; then bad "the pin mutant $1 changed nothing"; return; fi
	if [ -z "$(pin_problems "$T/drv.mut")" ]; then bad "the pin mutant $1 is not caught"; else ok "the pin mutant $1 is caught"; fi
}

smutant "a grab without the seat check" 's/    if \(!nvKms->cbsdSeatAllowed\(NVKMS_KAPI_CBSD_SEAT_OP_MASTER\)\) \{\n        return;\n    \}\n\n//'
smutant "no second answer after the grab" 's/            if \(!nvKms->cbsdSeatAllowed\(NVKMS_KAPI_CBSD_SEAT_OP_MASTER\)\) \{\n                nv_drm_cbsd_release_locked\(nv_dev\);\n            \}\n//'
smutant "a release without the flag" 's/    if \(!nv_dev->cbsdOwnsModeset\) \{\n        return;\n    \}\n\n(    \/\*\n     \* After dropping)/$1/'
smutant "the first write takes nothing" 's/    nv_drm_cbsd_grab_ownership\(nv_dev\);\n\}/}/'
smutant "master_set grabs again" 's/(__nv_drm_master_set\(struct drm_device \*dev,\n[^\n]*\n\{\n)/$1    struct nv_drm_device *nv_dev = to_nv_device(dev);\n    if (!nv_dev->hasFramebufferConsole \&\& !nvKms->grabOwnership(nv_dev->pDevice)) { return -EINVAL; }\n/'
smutant "the flag is never set" 's/            nv_dev->cbsdOwnsModeset = NV_TRUE;\n//'
smutant "the flag is never cleared" 's/    nv_dev->cbsdOwnsModeset = NV_FALSE;\n//'
smutant "the revoke callback releases nothing" 's/(    if \(nv_dev->cbsdOwnsModeset && nv_dev->cbsdOwnEpoch < epoch\) \{\n        nv_drm_revoke_sub_ownership\(nv_dev->dev\);\n)        nv_drm_cbsd_release_locked\(nv_dev\);\n/$1/'
smutant "the revoke callback keeps the sub-ownership" 's/        nv_drm_revoke_sub_ownership\(nv_dev->dev\);\n(        nv_drm_cbsd_release_locked\(nv_dev\);\n)/$1/'
smutant "a stale notice releases the display" 's/ && nv_dev->cbsdOwnEpoch < epoch//'
smutant "the epoch of the grab is not recorded" 's/            nv_dev->cbsdOwnEpoch = nvKms->cbsdSeatEpoch\(\);\n//'
smutant "a notice of the same epoch releases the display" 's/cbsdOwnEpoch < epoch/cbsdOwnEpoch <= epoch/'
smutant "a file that is not master takes the display" 's/ \|\|\n        !nv_drm_cbsd_file_is_master\(file_priv\)\)/)/'
smutant "a console framebuffer device takes the display" 's/nv_dev->pDevice == NULL \|\| nv_dev->hasFramebufferConsole \|\|/nv_dev->pDevice == NULL ||/'
smutant "a device without an NVKMS device takes the display" 's/nv_dev->pDevice == NULL \|\| (nv_dev->hasFramebufferConsole)/$1/; s/if \(nv_dev->pDevice == NULL \|\| /if (/'
smutant "the grab runs without the lock" 's/(static void nv_drm_cbsd_grab_ownership.*?)    mutex_lock\(&nv_dev->cbsdOwnLock\);\n/$1/s'
smutant "the drop of master releases without the flag" 's/        nv_drm_cbsd_release_ownership\(nv_dev\);\n    \} else/        nvKms->releaseOwnership(nv_dev->pDevice);\n    } else/'
smutant "the heads are not blanked before the release" 's/    drm_modeset_lock_all\(dev\);\n.*?    drm_modeset_unlock_all\(dev\);\n\n//s'
smutant "the master drop does not take the sub-ownership back" 's/    nv_drm_revoke_sub_ownership\(dev\);\n\n    if \(!nv_dev->hasFramebufferConsole\) \{\n        \/\*\n         \* CloudBSD/\n    if (!nv_dev->hasFramebufferConsole) {\n        \/*\n         * CloudBSD/'

pmutant "the ownership is taken before the seat check" 's/(    \/\* The seat allowed it[^\n]*\n    nv_drm_cbsd_take_display\(dev, file_priv, cmd\);\n\n)//; $m = $1; s/(    if \(nv_drm_seat_refuses\(nvKms, cmd\)\) \{)/$m$1/'
pmutant "the ownership is taken after drm_ioctl" 's/    \/\* The seat allowed it[^\n]*\n    nv_drm_cbsd_take_display\(dev, file_priv, cmd\);\n\n//; s/(    retcode = drm_ioctl\(filp, cmd, arg\);\n)/$1    nv_drm_cbsd_take_display(dev, file_priv, cmd);\n/'
pmutant "the ownership is never taken" 's/    nv_drm_cbsd_take_display\(dev, file_priv, cmd\);\n//'
pmutant "the device does not register for revokes" 's/    if \(nvKms->cbsdSeatWatch == NULL \|\|\n        !nvKms->cbsdSeatWatch\(nv_drm_cbsd_seat_revoked, nv_dev\)\) \{\n        NV_DRM_DEV_LOG_ERR\(nv_dev, "Failed to register for seat revokes"\);\n        return -ENOSPC;\n    \}\n//'
pmutant "a device that cannot register loads anyway" 's/        return -ENOSPC;\n/        return 0;\n/'
pmutant "the entry is never removed" 's/    if \(nvKms->cbsdSeatWatch != NULL\) \{\n        nvKms->cbsdSeatWatch\(NULL, nv_dev\);\n    \}\n//'
pmutant "the entry is removed after the device is freed" 's/    if \(nvKms->cbsdSeatWatch != NULL\) \{\n        nvKms->cbsdSeatWatch\(NULL, nv_dev\);\n    \}\n//; s/(    nvKms->freeDevice\(pDevice\);\n)/$1    nvKms->cbsdSeatWatch(NULL, nv_dev);\n/'
pmutant "the display is given up before the watch is removed" 's/(    if \(nvKms->cbsdSeatWatch != NULL\) \{\n        nvKms->cbsdSeatWatch\(NULL, nv_dev\);\n    \}\n)(    nv_drm_cbsd_release_ownership\(nv_dev\);\n)/$2$1/'
pmutant "the lock is never initialized" 's/    mutex_init\(&nv_dev->cbsdOwnLock\);\n//'


# ---------------------------------------------------------------------
# the conftests for the two DRM core points the seat code relies on
# ---------------------------------------------------------------------
# stage_conftest: the patched conftest.sh and sources list in $T/ct
stage_conftest() {
	rm -rf "$T/ct"
	mkdir -p "$T/ct/nvidia-drm"
	cp "$PRISTINE/nvidia-drm/conftest.sh" "$PRISTINE/nvidia-drm/nvidia-drm-sources.mk" "$T/ct/nvidia-drm/"
	for _f in conftest.sh nvidia-drm-sources.mk; do
		for _p in "$PATCHES"/patch-*nvidia-drm_${_f%.sh}*; do
			case $_p in *"$_f"|*conftest_sh) ;; *) continue ;; esac
			patch -d "$T/ct" -p0 -E -s -F0 -i "$_p" || return 1
		done
	done
}
# conftest_problems <conftest.sh> <sources.mk>
conftest_problems() {
	_c=$(tr '\n' ' ' < "$1" | tr -s ' ')
	printf '%s\n' "$_c" | grep -Fq 'return drm_is_current_master(file_priv); }" compile_check_conftest "$CODE" "NV_DRM_IS_CURRENT_MASTER_PRESENT" "" "types"' ||
	    echo "the drm_is_current_master conftest is not a callable-with-a-drm_file type test"
	printf '%s\n' "$_c" | grep -Fq 'return offsetof(struct drm_gem_object_funcs, open); }" compile_check_conftest "$CODE" "NV_DRM_GEM_OBJECT_FUNCS_HAS_OPEN" "" "types"' ||
	    echo "the drm_gem_object_funcs open conftest is not a member type test"
	grep -q '^NV_CONFTEST_TYPE_COMPILE_TESTS += drm_is_current_master$' "$2" || echo "drm_is_current_master is not registered as a type test"
	grep -q '^NV_CONFTEST_TYPE_COMPILE_TESTS += drm_gem_object_funcs_has_open$' "$2" || echo "drm_gem_object_funcs_has_open is not registered as a type test"
	grep -q 'NV_DRM_IS_CURRENT_MASTER_PRESENT' "$DRV" || echo "nvidia-drm-drv.c does not use the master conftest"
}
if stage_conftest; then
	out=$(conftest_problems "$T/ct/nvidia-drm/conftest.sh" "$T/ct/nvidia-drm/nvidia-drm-sources.mk")
	if [ -z "$out" ]; then ok "the master and the gem open conftests are type tests, registered, and the master one is used"; else echo "$out"; bad "the conftests are wrong"; fi
	cmutant() {
		perl -0pe "$2" "$T/ct/nvidia-drm/$3" > "$T/ct.mut"
		if cmp -s "$T/ct/nvidia-drm/$3" "$T/ct.mut"; then bad "the conftest mutant $1 changed nothing"; return; fi
		if [ "$3" = conftest.sh ]; then
			_o=$(conftest_problems "$T/ct.mut" "$T/ct/nvidia-drm/nvidia-drm-sources.mk")
		else
			_o=$(conftest_problems "$T/ct/nvidia-drm/conftest.sh" "$T/ct.mut")
		fi
		if [ -z "$_o" ]; then bad "the conftest mutant $1 is not caught"; else ok "the conftest mutant $1 is caught"; fi
	}
	cmutant "the master test is a function test (inverted logic)" 's/"NV_DRM_IS_CURRENT_MASTER_PRESENT" "" "types"/"NV_DRM_IS_CURRENT_MASTER_PRESENT" "" "functions"/' conftest.sh
	cmutant "the master test is called with no argument" 's/return drm_is_current_master\(file_priv\);/return drm_is_current_master();/' conftest.sh
	cmutant "the open test names another member" 's/offsetof\(struct drm_gem_object_funcs, open\)/offsetof(struct drm_gem_object_funcs, free)/' conftest.sh
	cmutant "the open test is not registered" 's/NV_CONFTEST_TYPE_COMPILE_TESTS \+= drm_gem_object_funcs_has_open\n//' nvidia-drm-sources.mk
	cmutant "the master test is registered as a function test" 's/NV_CONFTEST_TYPE_COMPILE_TESTS \+= drm_is_current_master/NV_CONFTEST_FUNCTION_COMPILE_TESTS += drm_is_current_master/' nvidia-drm-sources.mk
else
	bad "the conftest patches do not apply"
fi

if [ "$failed" -ne 0 ]; then
	echo "drm_seat_own_test.sh: FAIL ($failed failures, $passed ok)"
	exit 1
fi
echo "drm_seat_own_test.sh: PASS ($passed checks)"
