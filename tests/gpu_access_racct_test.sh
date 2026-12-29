#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# gpu_access_racct_test.sh - the kernel's accounting
# (RACCT) is really linked into nvidia.ko, or the module honestly says it is
# unavailable.
#
# <sys/racct.h> makes racct_add_cred(),
# racct_sub_cred() and racct_get_available() inline no-ops unless the module
# is compiled with RACCT, and the module build never saw the kernel's option
# set, so `nm -u nvidia.ko | grep racct` was empty and rctl(8) never saw the
# GPU's memory while the manual said it did.
#
# This test builds the GPU access glue the way the repository builds it
# (scripts/prepare-tree.sh, then the patched nvidia/Makefile, with the flags
# scripts/build-shim.sh gives it) and reads the undefined symbols of the
# object with nm:
#   - NVGA_RACCT=yes: racct_add_cred, racct_sub_cred and racct_get_available
#     are undefined (the kernel's own functions are linked);
#   - NVGA_RACCT=no: none of them is referenced (honest: not faked), and the
#     userland harness proves that build reports hw.nvidia.gpu_kernel_accounting
#     0, charges nothing to the kernel, ignores no rule it was never given and
#     still holds the driver's own limits.
# It needs the NVIDIA sources (scripts/fetch-sources.sh) and a FreeBSD kernel
# source tree; without them the build part SAYS it skipped, and the test
# exits 77 when nothing else failed.
#
# Run: sh tests/gpu_access_racct_test.sh

set -eu
PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL
TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd)
mkdir -p "${TMPDIR:-$REPO/tmp}"
T=$(mktemp -d "${TMPDIR:-$REPO/tmp}/gpu-racct.XXXXXXXX")
trap 'rm -rf "$T"' EXIT HUP INT QUIT TERM
rc=0
skipped=0
SRC=$REPO/driver/core/gpu-access
SYSDIR=${SYSDIR:-/usr/src/sys}

ok() { echo "ok   $1"; }
bad() { echo "FAIL $1"; rc=1; }

# ---- 1. the build without RACCT: the module says so, and the limits hold ----
mkdir -p "$T/h"
cp "$SRC/nvga_glue.c" "$SRC"/nvga_*.inc "$SRC/nvga_check.h" "$SRC/nvga_wired.h" "$SRC/nvga_policy.h" "$SRC/nvga_glue.h" "$T/h/"
if cc -std=gnu11 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter \
    -Wno-unused-but-set-variable -Werror -DNVGA_FAKE_KERNEL -DNVGA_FAKE_NO_RACCT \
    -I "$T/h" -I "$SRC" -I "$REPO/tests/data" \
    -o "$T/h/noracct" "$REPO/tests/data/gpu_access_harness.c" "$T/h/nvga_glue.c" \
    >"$T/h/out" 2>&1; then
	if "$T/h/noracct" kacct >"$T/h/run" 2>&1; then
		ok "a build without RACCT reports 0, charges no kernel container and keeps the driver's limits"
	else
		cat "$T/h/run"; bad "the no-RACCT scenario fails"
	fi
else
	cat "$T/h/out"; bad "the harness does not build without RACCT"
fi
# the same scenario with RACCT
if cc -std=gnu11 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter \
    -Wno-unused-but-set-variable -Werror -DNVGA_FAKE_KERNEL \
    -I "$T/h" -I "$SRC" -I "$REPO/tests/data" \
    -o "$T/h/racct" "$REPO/tests/data/gpu_access_harness.c" "$T/h/nvga_glue.c" \
    >"$T/h/out" 2>&1 && "$T/h/racct" kacct >"$T/h/run" 2>&1; then
	ok "a build with RACCT reports 1 and charges and credits the kernel's container"
else
	cat "$T/h/out" "$T/h/run" 2>/dev/null; bad "the RACCT scenario fails"
fi

# ---- 2. the real build: nm of the object the module is linked from ----
# The module is built from this object: the same Makefile, the same flags.
SOURCES=${GB10_SOURCES:-${GB10_WORK:-$REPO/work}/sources}
if [ ! -f "$SOURCES/NVIDIA-FreeBSD-x86_64-580.178.04.tar.xz" ] || [ ! -f "$SYSDIR/sys/param.h" ]; then
	echo "skip the nm check: the NVIDIA sources ($SOURCES) or the kernel source ($SYSDIR) are missing (run scripts/fetch-sources.sh, or set GB10_SOURCES and SYSDIR)"
	skipped=1
else
	W=$T/w
	mkdir -p "$W/tmp" "$W/logs"
	chmod 700 "$W/tmp"
	ln -s "$SOURCES" "$W/sources"
	if ! GB10_WORK=$W TMPDIR=$W/tmp sh "$REPO/scripts/prepare-tree.sh" >"$T/prep.log" 2>&1; then
		tail -5 "$T/prep.log"; bad "prepare-tree.sh failed"
	else
		MACH=$(uname -m)
		MARCH=$(uname -p)
		build_obj() {	# build_obj <NVGA_RACCT value>: compile nvga_glue.o, print it
			rm -f "$W/build/tree/nvidia/nvga_glue.o"
			env -u MAKEFLAGS -u MFLAGS -u MAKELEVEL -u MAKEOBJDIR -u MAKEOBJDIRPREFIX \
			    make -C "$W/build/tree/nvidia" MACHINE="$MACH" MACHINE_ARCH="$MARCH" \
			    SYSDIR="$SYSDIR" LD=/usr/bin/ld NVGA_RACCT="$1" nvga_glue.o \
			    >"$T/obj.log" 2>&1 || { tail -5 "$T/obj.log"; return 1; }
			nm -u "$W/build/tree/nvidia/nvga_glue.o" > "$T/nm.$1"
		}
		if build_obj yes; then
			miss=
			for s in racct_add_cred racct_sub_cred racct_get_available; do
				grep -qw "$s" "$T/nm.yes" || miss="$miss $s"
			done
			if [ -z "$miss" ]; then
				ok "NVGA_RACCT=yes: nm -u lists racct_add_cred, racct_sub_cred and racct_get_available"
			else
				bad "NVGA_RACCT=yes: nm -u does not list:$miss (the racct calls are no-ops)"
			fi
		else
			bad "the object did not build with NVGA_RACCT=yes"
		fi
		if build_obj no; then
			if grep -qi racct "$T/nm.no"; then
				bad "NVGA_RACCT=no: the object still references racct"
			else
				ok "NVGA_RACCT=no: the object references no racct symbol (nothing is faked)"
			fi
		else
			bad "the object did not build with NVGA_RACCT=no"
		fi
	fi
fi

# the load-time message and the docs name the remedy
if grep -q 'rebuild with NVGA_RACCT=yes' "$SRC"/nvga_*.inc "$SRC/nvga_wired.h" "$SRC/nvga_check.h" &&
    grep -q 'kern.racct.enable' "$REPO/man/nvidia.4" "$REPO/README.md"; then
	ok "the load message and the docs say how to get kernel accounting"
else
	bad "the load message or the docs do not name the remedy"
fi

# ---- 3. the build script hands the decision to the Makefile ----
if grep -q 'set -- "NVGA_RACCT=\$NVGA_RACCT" "\$@"' "$REPO/scripts/build-shim.sh" &&
    grep -q '^racct \$NVGA_RACCT"' "$REPO/scripts/build-shim.sh" &&
    grep -q 'kern.racct.enable' "$REPO/scripts/build-shim.sh"; then
	ok "build-shim.sh decides RACCT from the kernel, passes it to make and stamps it"
else
	bad "build-shim.sh does not pass the kernel's RACCT option to make"
fi
if grep -q 'NVGA_RACCT} == "yes"' "$REPO/patches/freebsd/access/01-gpu-access-check.diff" &&
    grep -q 'CFLAGS+=	-DRACCT' "$REPO/patches/freebsd/access/01-gpu-access-check.diff"; then
	ok "the nvidia Makefile patch compiles with -DRACCT when asked"
else
	bad "the nvidia Makefile patch does not add -DRACCT"
fi

# the old name of the knob is refused, with the new name in the message
_old=$(env GB10_RACCT=yes sh "$REPO/scripts/build-shim.sh" 2>&1 >/dev/null) && _oldrc=0 || _oldrc=$?
case $_old:$_oldrc in
*"renamed NVGA_RACCT"*:1) ok "GB10_RACCT is refused and the message names NVGA_RACCT" ;;
*) bad "GB10_RACCT was not refused with the new name: $_old ($_oldrc)" ;;
esac

if [ "$rc" -ne 0 ]; then
	exit 1
fi
if [ "$skipped" -eq 1 ]; then
	echo "skipped: the nm check (said above)"
	exit 77
fi
echo "ok   gpu_access_racct_test"
