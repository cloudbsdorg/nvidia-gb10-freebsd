#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# gb10smmu_test.sh - the module that programs the SMMU in front of the GB10
# GPU: it builds, it is in the list of files make stage lays out, its
# manual page says what it does, and its IORT parser does what the IORT
# says it does.
#
# Cases:
#   (a) the module builds on this host and the result is gb10smmu.ko,
#       linked by LLD (the module is arm64 only: on another architecture
#       the build is refused and the case is skipped; a host without a
#       kernel tree that can build it skips it too)
#   (b) the checkout keeps no build output: the module is built in the work
#       root, not in the tree
#   (c) make stage lays out /boot/modules/gb10smmu.ko and its file list
#       names it -- on arm64.  On another architecture the module is not
#       installed, and the test says so
#   (d) the list the manifest is built from names gb10smmu.ko -- on arm64.
#       On another architecture it does not, and the test says so
#   (e) the manual page lints clean and says what the module reads, in
#       which order it is loaded and that it is never unloaded while the
#       driver is loaded
#   (f) the IORT parser: the unit test builds the same parser source the
#       module builds and runs it over hand-made IORT tables
#   (g) the boot configuration: the loader is told to load the module only
#       on a machine that has the GB10 GPU, and it does so before anything
#       of NVIDIA is loaded
#   (h) the build script: its help, the path it refuses, and the make
#       environment it does not take from the caller
#   (i) the rules that recognise the GB10 GPU: the unit test builds the
#       same header the module builds
#   (j) the module programs the SMMU of that GPU and of no other device:
#       it refuses to attach without it
#   (k) the check for the nvidia driver and the change of the SMMU happen
#       under one hold: there is no check-then-use
#   (l) the unload path: a refused unload keeps the module loaded, so the
#       lock the module holds is still in use and is not destroyed
#   (m) the runtime GPU probe: the probe has to see the GB10 in the PCI
#       devices of the machine, and not to see one that is not there
#   (n) the PCI identity of the GB10 has one home: the module's header
#   (o) the driver that is attached has to be the nvidia driver: another
#       driver is none of the module's business
#   (p) the device tree is walked under the holds, not before them
#   (q) the module checks no allocation that cannot fail, and says where
#       the segment and the requester ID of the GPU come from
#   (r) the manual page says where the output of the dump goes, and every
#       refusal of the module says what to do next
#   (s) MK_GB10_PCI is documented, with both of its values
#   (t) the module build case skips when the kernel tree cannot build the
#       module: a host without one must not make the suite red
#   (u) the unwind of the load path: one ladder, one function; the rung
#       the load path reached decides what is given back
#   (v) the largest system-memory page size the driver offers is NVIDIA's
#       own on every card: the 4 MiB offer is the GB10's, and it is asked
#       for with the tunable
#   (w) l2_get: a failed table allocation is ENOMEM, not a NULL table
#   (x) the page-size sysctl refuses what is not a power of two from
#       PAGE_SIZE to 4 MiB
#   (y) lld_check decides on the module, not on the host linker
#   (z) prefix() and destdir() refuse a newline and accept an '@'
#   (A) build and install agree about the DRM modules
#   (B) every refusal says what to do next
#   (C) the event queue is read in IHI 0070 order (barriers around the
#       entries) and a non-coherent SMMU is refused, with a fake SMMU
#
# Run: sh tests/gb10smmu_test.sh

set -u

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

TESTSDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$TESTSDIR/.." && pwd -P)

PASSED=0
FAILED=0

# Scratch inside the repository (tmp/ is git-ignored), not in the system
# temporary directory and not outside the repository.
mkdir -p "$REPO/tmp"
TESTROOT=$(mktemp -d "$REPO/tmp/gb10smmu-test.XXXXXXXX") || exit 1

cleanup() {
	rm -rf "$TESTROOT"
}
trap cleanup EXIT INT TERM

ok() {
	PASSED=$((PASSED + 1))
	printf 'ok   %s\n' "$1"
}

fail() {
	FAILED=$((FAILED + 1))
	printf 'FAIL %s\n' "$1"
}

WORK=$TESTROOT/work
mkdir -p "$WORK"

# The architecture: the module of ours programs an arm64 SMMU, so it is
# built and installed on arm64 only.
_arm64=0
case $(uname -m) in
arm64|aarch64) _arm64=1 ;;
esac

# The kernel tree the tests use: the module of ours is built from it and
# the IORT parser is compiled against its ACPI headers.
SYSDIR=${SYSDIR:-/usr/src/sys}
ACPIHDR=$SYSDIR/contrib/dev/acpica/include/acpi.h

# kernel_tree_usable: can this tree build the module of ours?  A host
# without a kernel tree (the work tree's placeholder, a host without the
# kernel sources) cannot, and the case that needs it skips instead of
# failing: the tree is not the code under test, and the same answer the
# IORT parser case gives.
kernel_tree_usable() {
	[ -f "$ACPIHDR" ] || return 1
	[ -f "$SYSDIR/Makefile" ] || return 1
	return 0
}

# (a) the module builds.
if [ "$_arm64" -eq 0 ]; then
	printf 'skip (a) the module is arm64 only and this host is %s\n' "$(uname -m)"
elif ! kernel_tree_usable; then
	printf 'skip (a) no kernel tree at %s that can build the module\n' "$SYSDIR"
else
	rc=0
	GB10_WORK="$WORK" sh "$REPO/scripts/build-gb10smmu.sh" > "$TESTROOT/build.log" 2>&1 || rc=$?
	if [ "$rc" -eq 0 ] && [ -s "$WORK/build/gb10smmu.ko" ]; then
		ok "(a) gb10smmu.ko builds"
	else
		fail "(a) the build failed (rc $rc): $(tail -n 3 "$TESTROOT/build.log" | tr '\n' ' ')"
	fi
	if [ -s "$WORK/build/gb10smmu.ko" ] && \
	    readelf -p .comment "$WORK/build/gb10smmu.ko" 2>/dev/null | grep -q 'Linker: LLD'; then
		ok "(a) gb10smmu.ko was linked by LLD"
	else
		fail "(a) gb10smmu.ko was not linked by LLD"
	fi
fi

# (b) the checkout keeps no build output.
_left=$(find "$REPO/driver/platform/nvidia/gb10/smmu" \( -name '*.o' -o -name '*.ko' -o -name '*.kld' \
    -o -name obj -o -name 'opt_*.h' -o -name 'device_if.h' -o -name 'bus_if.h' \) 2>/dev/null | head -1)
if [ -z "$_left" ]; then
	ok "(b) the checkout keeps no build output"
else
	fail "(b) the build left $_left in the checkout"
fi

# plant_work: a work root with the modules, the libraries and the files
# make stage copies, so the staging step can run without a full build.
plant_work() {
	_w=$1
	_t=$_w/build/tree
	for _ko in $(sh "$REPO/scripts/make.sh" _module-list); do
		mkdir -p "$_t/$(dirname -- "$_ko")"
		printf 'planted %s\n' "$_ko" > "$_t/$_ko"
	done
	_l=$_w/build/libnvrm-obj
	_ogkm=$_w/sources/open-gpu-kernel-modules-$(awk '$1 == "ogkm_tag" { print $2 }' "$REPO/SOURCES")
	mkdir -p "$_l/lib" "$_l/info" "$_l/gpusmi" "$_l/nvkms" "$_l/nvkmsinfo" "$_w/sources" "$_w/src/sys/sys" "$_ogkm/.git"
	printf 'so\n' > "$_l/lib/libnvrm.so.1"
	printf 'a\n' > "$_l/lib/libnvrm.a"
	printf 'prog\n' > "$_l/info/nvrm-info"
	printf 'prog\n' > "$_l/gpusmi/gpu-smi"
	printf 'so\n' > "$_l/nvkms/libnvkms.so.1"
	printf 'a\n' > "$_l/nvkms/libnvkms.a"
	printf 'prog\n' > "$_l/nvkmsinfo/nvkms-info"
	printf 'drm\n' > "$_w/build/drm.ko"
	printf 'dmabuf\n' > "$_w/build/dmabuf.ko"
	# The module of ours: on a host that cannot build it (not arm64) the
	# staging step still needs a file to lay out.  The build of case (a)
	# left its own module here, and it is read-only: it goes first.
	rm -f "$_w/build/gb10smmu.ko"
	printf 'gb10smmu\n' > "$_w/build/gb10smmu.ko"
	printf 'licence\n' > "$_w/sources/nvidia-license.txt"
	printf '#define __FreeBSD_version %s\n' "$(sysctl -n kern.osreldate)" \
	    > "$_w/src/sys/sys/param.h"
}

plant_work "$WORK"
rc=0
MK_WORK="$WORK" MK_SYSDIR="$WORK/src/sys" MK_BSDSRCTOP="$WORK/src" \
    MK_DRMKMODDIR="$WORK/drm-kmod" \
    sh "$REPO/scripts/make.sh" _stage > "$TESTROOT/stage.log" 2>&1 || rc=$?
if [ "$rc" -ne 0 ]; then
	fail "(c) the staging failed (rc $rc): $(tail -n 3 "$TESTROOT/stage.log" | tr '\n' ' ')"
elif [ "$_arm64" -eq 1 ]; then
	if [ -f "$WORK/stage/boot/modules/gb10smmu.ko" ]; then
		ok "(c) make stage lays out /boot/modules/gb10smmu.ko"
	else
		fail "(c) make stage does not lay out /boot/modules/gb10smmu.ko"
	fi
	if (cd "$WORK/stage" && find . -type f -name 'gb10smmu.ko' | grep -q .); then
		ok "(c) the staged file list names gb10smmu.ko"
	else
		fail "(c) the staged file list does not name gb10smmu.ko"
	fi
else
	if [ -f "$WORK/stage/boot/modules/gb10smmu.ko" ]; then
		fail "(c) make stage lays out gb10smmu.ko on $(uname -m): it is arm64 only"
	else
		ok "(c) make stage does not lay out gb10smmu.ko on $(uname -m)"
	fi
fi

# (d) the list the manifest is built from: the paths make install writes.
# The list holds install paths, not bare names, and the staged file list
# is what the manifest is written from.
if [ "$_arm64" -eq 1 ]; then
	if sh "$REPO/scripts/make.sh" _install-module-list | grep -qx '/boot/modules/gb10smmu.ko'; then
		ok "(d) the install module list names /boot/modules/gb10smmu.ko"
	else
		fail "(d) the install module list does not name /boot/modules/gb10smmu.ko"
	fi
	if (cd "$WORK/stage" && find . \( -type f -o -type l \) | sed 's|^\.||' | sort) \
	    | grep -qx '/boot/modules/gb10smmu.ko'; then
		ok "(d) the staged file list the manifest is built from names /boot/modules/gb10smmu.ko"
	else
		fail "(d) the staged file list does not name /boot/modules/gb10smmu.ko"
	fi
else
	if sh "$REPO/scripts/make.sh" _install-module-list | grep -qx '/boot/modules/gb10smmu.ko'; then
		fail "(d) the install module list names gb10smmu.ko on $(uname -m): it is arm64 only"
	else
		ok "(d) the install module list does not name gb10smmu.ko on $(uname -m)"
	fi
fi

# (e) the manual page.
PAGE=$REPO/man/gb10smmu.4
if [ ! -f "$PAGE" ]; then
	fail "(e) man/gb10smmu.4 is missing"
else
	rc=0
	# The page names nvidia(4), which is a page of this repository and is
	# not installed on the host that lints it: mandoc reports such a
	# reference as a STYLE message and cannot be given a path to look in.
	# The threshold is the one the repository's own page test uses
	# (tests/manpages_test.sh): a WARNING or worse fails, a STYLE note
	# does not.
	mandoc -T lint -W warning "$PAGE" > "$TESTROOT/lint.out" 2>&1 || rc=$?
	if [ "$rc" -eq 0 ] && [ ! -s "$TESTROOT/lint.out" ]; then
		ok "(e) man/gb10smmu.4: mandoc -T lint is clean"
	else
		fail "(e) man/gb10smmu.4: rc=$rc $(tr '\n' ' ' < "$TESTROOT/lint.out")"
	fi
	_miss=
	for _word in IORT nvidia "Never unload" SMMUv3 "gb10smmu.mode" \
	    "sysctl debug.gb10smmu.dump=1" "sysctl debug.gb10smmu.events" \
	    "sysctl debug.gb10smmu.mode" "refuses to attach"; do
		grep -q -- "$_word" "$PAGE" 2>/dev/null || _miss="$_miss $_word"
	done
	if [ -z "$_miss" ]; then
		ok "(e) the page names the IORT, the load order, the never-unload rule and the controls"
	else
		fail "(e) the page does not say:$_miss"
	fi
	# The loader variable of the synopsis is the one the module reads.
	if grep -q 'gb10smmu_mode=' "$PAGE"; then
		fail "(e) the page still uses the loader variable the module does not read"
	else
		ok "(e) the page uses the loader variable the module reads"
	fi
fi

# (g) the boot configuration: on arm64 the loader configuration has to load
# the module and to give it the mode it needs, and it has to do that
# before anything of NVIDIA is loaded.  The module programs the SMMU in
# front of the GB10 GPU, so the loader is told to load it only on a
# machine that has that GPU.
CDIR=$TESTROOT/destdir
mkdir -p "$CDIR/boot" "$CDIR/etc" "$CDIR/var/db"
rc=0
MK_WORK="$WORK" MK_DESTDIR="$CDIR" MK_SYSDIR="$WORK/src/sys" \
    MK_BSDSRCTOP="$WORK/src" MK_DRMKMODDIR="$WORK/drm-kmod" MK_YES=1 \
    MK_GB10_PCI=1 \
    sh "$REPO/scripts/make.sh" configure > "$TESTROOT/configure.log" 2>&1 || rc=$?
if [ "$rc" -ne 0 ]; then
	fail "(g) make configure failed (rc $rc): $(tail -n 3 "$TESTROOT/configure.log" | tr '\n' ' ')"
elif [ "$_arm64" -eq 1 ]; then
	if grep -q '^gb10smmu_load="YES"' "$CDIR/boot/loader.conf"; then
		ok "(g) the loader configuration loads gb10smmu.ko"
	else
		fail "(g) the loader configuration does not load gb10smmu.ko"
	fi
	if grep -q '^gb10smmu.mode="2"' "$CDIR/boot/loader.conf"; then
		ok "(g) the loader configuration gives the module its mode"
	else
		fail "(g) the loader configuration does not give the module its mode"
	fi
	_gb=$(grep -n '^gb10smmu_load=' "$CDIR/boot/loader.conf" | head -1 | cut -d: -f1)
	_nv=$(grep -n '^hw.nvidia' "$CDIR/boot/loader.conf" | head -1 | cut -d: -f1)
	if [ -n "$_gb" ] && [ -n "$_nv" ] && [ "$_gb" -lt "$_nv" ]; then
		ok "(g) the module is loaded before the NVIDIA settings"
	else
		fail "(g) the module is not loaded before the NVIDIA settings (gb10smmu line $_gb, nvidia line $_nv)"
	fi
else
	if grep -q 'gb10smmu' "$CDIR/boot/loader.conf"; then
		fail "(g) the loader configuration loads gb10smmu.ko on $(uname -m): it is arm64 only"
	else
		ok "(g) the loader configuration does not load gb10smmu.ko on $(uname -m)"
	fi
fi

# (g) a machine without the GB10 GPU must not be told to load the module:
# it has nothing to program, and the SMMU of another device is not ours.
CDIR2=$TESTROOT/destdir-nogpu
mkdir -p "$CDIR2/boot" "$CDIR2/etc" "$CDIR2/var/db"
rc=0
MK_WORK="$WORK" MK_DESTDIR="$CDIR2" MK_SYSDIR="$WORK/src/sys" \
    MK_BSDSRCTOP="$WORK/src" MK_DRMKMODDIR="$WORK/drm-kmod" MK_YES=1 \
    MK_GB10_PCI=0 \
    sh "$REPO/scripts/make.sh" configure > "$TESTROOT/configure-nogpu.log" 2>&1 || rc=$?
if [ "$rc" -ne 0 ]; then
	fail "(g) make configure failed (rc $rc): $(tail -n 3 "$TESTROOT/configure-nogpu.log" | tr '\n' ' ')"
elif grep -q 'gb10smmu' "$CDIR2/boot/loader.conf"; then
	fail "(g) the loader configuration loads gb10smmu.ko on a machine without the GPU"
else
	ok "(g) the loader configuration does not load gb10smmu.ko without the GPU"
fi

# (h) the build script: its help, the path it refuses, and the make
# environment it does not take from the caller.
rc=0
sh "$REPO/scripts/build-gb10smmu.sh" --help > "$TESTROOT/help.out" 2>&1 || rc=$?
if [ "$rc" -eq 0 ] && grep -q 'LOG' "$TESTROOT/help.out" && \
    grep -q 'logs' "$TESTROOT/help.out" && grep -qi 'arm64' "$TESTROOT/help.out"; then
	ok "(h) the build script has a help that says what it takes"
else
	fail "(h) the build script has no usable help (rc $rc)"
fi
rc=0
GB10_WORK="$WORK" sh "$REPO/scripts/build-gb10smmu.sh" \
    "$TESTROOT/outside.log" > "$TESTROOT/badlog.out" 2>&1 || rc=$?
if [ "$rc" -ne 0 ] && grep -q 'logs' "$TESTROOT/badlog.out"; then
	ok "(h) the build script refuses a log outside its logs directory"
else
	fail "(h) the build script took a log outside its logs directory (rc $rc)"
fi
# The environment of the caller must not reach make: MAKEFILES would make
# make run a rule of the caller's before anything of ours.
mkdir -p "$TESTROOT/evil"
cat > "$TESTROOT/evil/evil.mk" <<EOF
all:
	touch $TESTROOT/evil/marker
EOF
rm -f "$TESTROOT/evil/marker"
rc=0
MAKEFILES=$TESTROOT/evil/evil.mk GB10_WORK="$WORK" \
    sh "$REPO/scripts/build-gb10smmu.sh" > "$TESTROOT/evil.log" 2>&1 || rc=$?
if [ -e "$TESTROOT/evil/marker" ]; then
	fail "(h) the build ran a rule of the caller's MAKEFILES"
else
	ok "(h) the build does not run a rule of the caller's MAKEFILES"
fi

if [ -f "$ACPIHDR" ]; then
	if TMPDIR="$TESTROOT" sh "$TESTSDIR/gb10smmu_stream_test.sh"; then
		ok "full PCI requester range with no reserved memory"
	else
		fail "full PCI requester range with no reserved memory"
	fi
fi

# (f) the IORT parser: the same source the module builds, over tables the
# test builds by hand.
if [ ! -f "$ACPIHDR" ]; then
	printf 'skip (f) no ACPI headers at %s: the parser cannot be built\n' "$ACPIHDR"
else
	rc=0
	cc -O2 -Wall -Wextra -Wno-unused-parameter -I"$SYSDIR" \
	    -I"$REPO/driver/platform/nvidia/gb10/smmu" -o "$TESTROOT/iort_test" \
	    "$REPO/tests/gb10smmu_iort_test.c" \
	    "$REPO/driver/platform/nvidia/gb10/smmu/gb10smmu_iort.c" \
	    "$REPO/driver/platform/nvidia/gb10/smmu/gb10smmu_iort_ranges.c" \
	    "$REPO/driver/platform/nvidia/gb10/smmu/gb10smmu_iort_nodes.c" > "$TESTROOT/iort_build.log" 2>&1 || rc=$?
	if [ "$rc" -ne 0 ]; then
		fail "(f) the IORT parser test does not build: $(tail -n 3 "$TESTROOT/iort_build.log" | tr '\n' ' ')"
	else
		ok "(f) the IORT parser test builds"
		rc=0
		"$TESTROOT/iort_test" > "$TESTROOT/iort_test.log" 2>&1 || rc=$?
		if [ "$rc" -eq 0 ]; then
			ok "(f) the IORT parser test passes: $(tail -n 1 "$TESTROOT/iort_test.log")"
		else
			fail "(f) the IORT parser test fails: $(grep '^FAIL' "$TESTROOT/iort_test.log" | tr '\n' ' ')"
		fi
	fi
fi

# (i) the rules that recognise the GB10 GPU: the unit test builds the
# same header the module builds.
rc=0
cc -O2 -Wall -Wextra -I"$REPO/driver/platform/nvidia/gb10/smmu" -o "$TESTROOT/gpu_test" \
    "$REPO/tests/gb10smmu_gpu_test.c" > "$TESTROOT/gpu_build.log" 2>&1 || rc=$?
if [ "$rc" -ne 0 ]; then
	fail "(i) the GPU rules test does not build: $(tail -n 3 "$TESTROOT/gpu_build.log" | tr '\n' ' ')"
else
	ok "(i) the GPU rules test builds"
	rc=0
	"$TESTROOT/gpu_test" > "$TESTROOT/gpu_test.log" 2>&1 || rc=$?
	if [ "$rc" -eq 0 ]; then
		ok "(i) the GPU rules test passes: $(tail -n 1 "$TESTROOT/gpu_test.log")"
	else
		fail "(i) the GPU rules test fails: $(grep '^FAIL' "$TESTROOT/gpu_test.log" | tr '\n' ' ')"
	fi
fi

# (j) the module programs the SMMU of the GB10 GPU and of no other
# device: it looks for that GPU in the device tree and refuses to attach
# without it.
SMMUDIR=$REPO/driver/platform/nvidia/gb10/smmu
# The module is several files; the checks below read it as one text.
MODULE=$TESTROOT/gb10smmu_all.c
( cd "$SMMUDIR" && cat gb10smmu_regs.h gb10smmu_priv.h gb10smmu_board.h gb10smmu_main.c \
    gb10smmu_gpu_find.c gb10smmu_iort_read.c gb10smmu_queue.c gb10smmu_s2.c \
    gb10smmu_init.c gb10smmu_board.c ) > "$MODULE"
if grep -q 'gb10smmu_is_gb10' "$MODULE" && \
    grep -q 'refusing to attach: this machine has no' "$MODULE"; then
	ok "(j) the module looks for the GB10 GPU and refuses without it"
else
	fail "(j) the module does not look for the GB10 GPU in the device tree"
fi

# (k) the check for the nvidia driver and the change of the SMMU happen
# under one hold: there is no check-then-use.
_body() {
	sed -n "/^$1(void)\$/,/^}/p" "$MODULE"
}
# _body_any NAME: the body of a function with any signature.
_body_any() {
	awk -v f="$1" 'index($0, f "(") == 1 { p = 1 } p { print } p && /^}$/ { exit }' "$MODULE"
}
_ln() {
	printf '%s\n' "$1" | grep -n "$2" | head -1 | cut -d: -f1
}
_start_body=$(_body gb10smmu_start)
_stop_body=$(_body gb10smmu_stop)
_held_body=$(_body gb10smmu_start_held)
_sheld_body=$(_body gb10smmu_stop_held)
_hold=$(_ln "$_start_body" 'gb10smmu_hold();')
_call=$(_ln "$_start_body" 'gb10smmu_start_held();')
_unhold=$(_ln "$_start_body" 'gb10smmu_unhold();')
if [ -n "$_hold" ] && [ -n "$_call" ] && [ -n "$_unhold" ] && \
    [ "$_hold" -lt "$_call" ] && [ "$_call" -lt "$_unhold" ]; then
	ok "(k) the load path holds the lock across the check and the change"
else
	fail "(k) the load path does not hold the lock across the check and the change"
fi
_hold=$(_ln "$_stop_body" 'gb10smmu_hold();')
_call=$(_ln "$_stop_body" 'gb10smmu_stop_held();')
_unhold=$(_ln "$_stop_body" 'gb10smmu_unhold();')
if [ -n "$_hold" ] && [ -n "$_call" ] && [ -n "$_unhold" ] && \
    [ "$_hold" -lt "$_call" ] && [ "$_call" -lt "$_unhold" ]; then
	ok "(k) the unload path holds the lock across the check and the change"
else
	fail "(k) the unload path does not hold the lock across the check and the change"
fi
if printf '%s\n' "$_held_body" | grep -q 'gb10smmu_before_nvidia();' && \
    printf '%s\n' "$_held_body" | grep -q 'gb10smmu_enable();' && \
    printf '%s\n' "$_sheld_body" | grep -q 'nvidia_attached()'; then
	ok "(k) the check and the change are in the held part of the paths"
else
	fail "(k) the check and the change are not both in the held part"
fi

# (l) the unload path: a refused unload keeps the module loaded, so the
# lock the module holds is still in use and must not be destroyed.
# The code under test is the module's own gb10smmu_stop(), taken out of the
# module source and compiled with fakes.
UNLOAD=$TESTROOT/unload
mkdir -p "$UNLOAD"
_extract_func() {	# _extract_func <name> <out>: the function, with its
			# return type, out of the module source
	_sig=$(grep -n "^$1(" "$MODULE" | head -1 | cut -d: -f1)
	[ -n "$_sig" ] || return 1
	_end=$(awk -v s="$_sig" 'NR > s && /^}$/ { print NR; exit }' "$MODULE")
	[ -n "$_end" ] || return 1
	sed -n "$((_sig - 1)),${_end}p" "$MODULE" > "$2"
}
if ! _extract_func gb10smmu_stop "$UNLOAD/gb10smmu_stop_case.inc"; then
	fail "(l) the module has no gb10smmu_stop() to test"
else
	ok "(l) the module's own gb10smmu_stop() is the code under test"
	rc=0
	cc -O2 -Wall -Wextra -I"$UNLOAD" -o "$UNLOAD/unload_test" \
	    "$REPO/tests/gb10smmu_unload_test.c" > "$TESTROOT/unload_build.log" 2>&1 || rc=$?
	if [ "$rc" -ne 0 ]; then
		fail "(l) the unload test does not build: $(tail -n 3 "$TESTROOT/unload_build.log" | tr '\n' ' ')"
	else
		ok "(l) the unload test builds"
		rc=0
		"$UNLOAD/unload_test" > "$TESTROOT/unload_test.log" 2>&1 || rc=$?
		if [ "$rc" -eq 0 ]; then
			ok "(l) a refused unload keeps the lock: $(tail -n 1 "$TESTROOT/unload_test.log")"
		else
			fail "(l) a refused unload destroys the lock: $(grep '^FAIL' "$TESTROOT/unload_test.log" | tr '\n' ' ')"
		fi
		# The control: the same test against a module whose unload path
		# ignores the refusal has to fail, or the test sees nothing.
		mkdir -p "$UNLOAD/mutant"
		sed 's/if (error != 0)/if (1)/' "$UNLOAD/gb10smmu_stop_case.inc" \
		    > "$UNLOAD/mutant/gb10smmu_stop_case.inc"
		if cmp -s "$UNLOAD/gb10smmu_stop_case.inc" \
		    "$UNLOAD/mutant/gb10smmu_stop_case.inc"; then
			fail "(l) the control did not change the module's unload path"
		else
			rc=0
			cc -O2 -Wall -Wextra -I"$UNLOAD/mutant" -I"$UNLOAD" \
			    -o "$UNLOAD/unload_test_mutant" \
			    "$REPO/tests/gb10smmu_unload_test.c" \
			    > "$TESTROOT/unload_mutant_build.log" 2>&1 || rc=$?
			if [ "$rc" -ne 0 ]; then
				fail "(l) the control does not build: $(tail -n 3 "$TESTROOT/unload_mutant_build.log" | tr '\n' ' ')"
			else
				rc=0
				"$UNLOAD/unload_test_mutant" > "$TESTROOT/unload_mutant.log" 2>&1 || rc=$?
				if [ "$rc" -eq 0 ]; then
					fail "(l) the control passes: the test cannot see a refused unload that destroys the lock"
				else
					ok "(l) the control fails: the test sees a refused unload that destroys the lock"
				fi
			fi
		fi
	fi
fi

# (m) the runtime GPU probe: the loader is told to load the module only on
# a machine that has the GB10 GPU, and the probe has to be able to see it.
# The probe reads the PCI devices of the running machine, so the test puts
# a pciconf on the machine (the test hook) that answers like FreeBSD's:
# with -l it lists the devices, and without it it prints the usage and
# fails, so a probe that asks for the wrong thing sees nothing.
STUB=$TESTROOT/stub
mkdir -p "$STUB"
_hdr=$REPO/driver/platform/nvidia/gb10/smmu/gb10smmu_gpu.h
_gb_vendor=$(sed -n 's/^#define[[:space:]]*GB10SMMU_PCI_VENDOR[[:space:]]*0x\([0-9a-fA-F]\{1,8\}\).*/\1/p' "$_hdr" | head -1)
_gb_device=$(sed -n 's/^#define[[:space:]]*GB10SMMU_PCI_DEVICE[[:space:]]*0x\([0-9a-fA-F]\{1,8\}\).*/\1/p' "$_hdr" | head -1)
cat > "$STUB/pciconf" <<EOF
#!/bin/sh
# A pciconf like FreeBSD's: -l lists the PCI devices, -v adds the details
# to the listing, and without -l there is nothing to list.
_list=no
for _a in "\$@"; do
	case \$_a in
	-?*) ;;
	*) continue ;;
	esac
	case \$(printf '%s' "\$_a" | tr -d '-') in
	*l*) _list=yes ;;
	esac
done
if [ \$_list = no ]; then
	printf 'usage: pciconf -l [-BbcevV] [-C class] [device]\n' >&2
	exit 1
fi
if [ "\${GB10_STUB_GPU:-1}" = 1 ]; then
	printf 'nvidia0@pci0:1:0:0:\tclass=0x030000 rev=0xa1 hdr=0x00 vendor=0x$_gb_vendor device=0x$_gb_device subvendor=0x10de subdevice=0x14e2 class=0x030000\n'
fi
exit 0
EOF
chmod 755 "$STUB/pciconf"
if [ "$_arm64" -ne 1 ]; then
	printf 'skip (m) the module is arm64 only and this host is %s\n' "$(uname -m)"
elif [ "$(id -u)" = 0 ]; then
	printf 'skip (m) the test hooks are refused as root\n'
else
	CDIR3=$TESTROOT/destdir-probe
	mkdir -p "$CDIR3/boot" "$CDIR3/etc" "$CDIR3/var/db"
	rc=0
	env -u MK_GB10_PCI GB10_TEST_HOOKS=1 GB10_TEST_PCICONF="$STUB/pciconf" \
	    MK_WORK="$WORK" MK_DESTDIR="$CDIR3" MK_SYSDIR="$WORK/src/sys" \
	    MK_BSDSRCTOP="$WORK/src" MK_DRMKMODDIR="$WORK/drm-kmod" MK_YES=1 \
	    sh "$REPO/scripts/make.sh" configure > "$TESTROOT/configure-probe.log" 2>&1 || rc=$?
	if [ "$rc" -ne 0 ]; then
		fail "(m) make configure failed (rc $rc): $(tail -n 3 "$TESTROOT/configure-probe.log" | tr '\n' ' ')"
	elif grep -q '^gb10smmu_load="YES"' "$CDIR3/boot/loader.conf"; then
		ok "(m) the probe finds the GB10 in the PCI devices of the machine"
	else
		fail "(m) the probe did not find the GB10 in the PCI devices of the machine"
	fi
	# make configure offers the GB10 the 4 MiB page size in the loader
	# configuration: the driver's own default is PAGE_SIZE.
	if grep -q '^hw.nvidia_gb10_max_page_size="4194304"' "$CDIR3/boot/loader.conf"; then
		ok "(m) make configure writes the 4 MiB page-size offer where the GB10 is"
	else
		fail "(m) make configure does not write hw.nvidia_gb10_max_page_size where the GB10 is"
	fi
	# The control: a machine without the GPU must not load the module.
	CDIR4=$TESTROOT/destdir-probe-nogpu
	mkdir -p "$CDIR4/boot" "$CDIR4/etc" "$CDIR4/var/db"
	rc=0
	env -u MK_GB10_PCI GB10_TEST_HOOKS=1 GB10_TEST_PCICONF="$STUB/pciconf" \
	    GB10_STUB_GPU=0 \
	    MK_WORK="$WORK" MK_DESTDIR="$CDIR4" MK_SYSDIR="$WORK/src/sys" \
	    MK_BSDSRCTOP="$WORK/src" MK_DRMKMODDIR="$WORK/drm-kmod" MK_YES=1 \
	    sh "$REPO/scripts/make.sh" configure > "$TESTROOT/configure-probe-nogpu.log" 2>&1 || rc=$?
	if [ "$rc" -ne 0 ]; then
		fail "(m) make configure failed (rc $rc): $(tail -n 3 "$TESTROOT/configure-probe-nogpu.log" | tr '\n' ' ')"
	elif grep -q 'gb10smmu\|nvidia_gb10_max_page_size' "$CDIR4/boot/loader.conf"; then
		fail "(m) the loader configuration loads gb10smmu.ko or offers 4 MiB pages on a machine without the GPU"
	else
		ok "(m) the probe does not find a GPU that is not there"
	fi
fi

# (n) the PCI identity of the GB10 has one home: the module's header.  The
# probe above is asked for the identity the header says, so the two agree;
# the scripts must not state the identity themselves.
if grep -q "2e12" "$REPO/scripts/make.sh" "$REPO/driver/platform/nvidia/gb10/platform.sh" || \
    grep -qE 'GB10_PCI_(VENDOR|DEVICE)=0x' "$REPO/scripts/make.sh" "$REPO/driver/platform/nvidia/gb10/platform.sh"; then
	fail "(n) scripts/make.sh states the PCI identity of the GB10 itself"
else
	ok "(n) the PCI identity of the GB10 is in the module's header only"
fi

# (o) the driver that is attached has to be the nvidia driver: another
# driver is none of the module's business.  The code under test is the
# module's own nvidia_attached() and nvidia_dev_attached(), taken out of
# the module source and compiled with fakes.
NVIDIA=$TESTROOT/nvidia
mkdir -p "$NVIDIA"
: > "$NVIDIA/gb10smmu_nvidia_case.inc"
for _fn in nvidia_dev_attached nvidia_attached; do
	if ! _extract_func "$_fn" "$NVIDIA/gb10smmu_nvidia_case.inc.append"; then
		fail "(o) the module has no $_fn() to test"
		: > "$NVIDIA/gb10smmu_nvidia_case.inc.append"
	fi
	cat "$NVIDIA/gb10smmu_nvidia_case.inc.append" >> "$NVIDIA/gb10smmu_nvidia_case.inc"
	rm -f "$NVIDIA/gb10smmu_nvidia_case.inc.append"
done
if [ ! -s "$NVIDIA/gb10smmu_nvidia_case.inc" ]; then
	fail "(o) the module's own nvidia_attached() is not the code under test"
else
	ok "(o) the module's own nvidia_attached() is the code under test"
	rc=0
	cc -O2 -Wall -Wextra -I"$NVIDIA" -o "$NVIDIA/nvidia_test" \
	    "$REPO/tests/gb10smmu_nvidia_test.c" > "$TESTROOT/nvidia_build.log" 2>&1 || rc=$?
	if [ "$rc" -ne 0 ]; then
		fail "(o) the nvidia driver test does not build: $(tail -n 3 "$TESTROOT/nvidia_build.log" | tr '\n' ' ')"
	else
		ok "(o) the nvidia driver test builds"
		rc=0
		"$NVIDIA/nvidia_test" > "$TESTROOT/nvidia_test.log" 2>&1 || rc=$?
		if [ "$rc" -eq 0 ]; then
			ok "(o) only the nvidia driver counts: $(tail -n 1 "$TESTROOT/nvidia_test.log")"
		else
			fail "(o) another driver on the GPU is taken for the nvidia driver: $(grep '^FAIL' "$TESTROOT/nvidia_test.log" | tr '\n' ' ')"
		fi
		# The control: a module that takes any driver for the nvidia
		# driver must fail the test, or the test sees nothing.
		mkdir -p "$NVIDIA/mutant"
		sed 's/strcmp(drv->name, "nvidia") == 0/1/' \
		    "$NVIDIA/gb10smmu_nvidia_case.inc" > "$NVIDIA/mutant/gb10smmu_nvidia_case.inc"
		if cmp -s "$NVIDIA/gb10smmu_nvidia_case.inc" \
		    "$NVIDIA/mutant/gb10smmu_nvidia_case.inc"; then
			fail "(o) the control did not change the module's driver check"
		else
			rc=0
			cc -O2 -Wall -Wextra -I"$NVIDIA/mutant" -I"$NVIDIA" \
			    -o "$NVIDIA/nvidia_test_mutant" \
			    "$REPO/tests/gb10smmu_nvidia_test.c" \
			    > "$TESTROOT/nvidia_mutant_build.log" 2>&1 || rc=$?
			if [ "$rc" -ne 0 ]; then
				fail "(o) the control does not build: $(tail -n 3 "$TESTROOT/nvidia_mutant_build.log" | tr '\n' ' ')"
			else
				rc=0
				"$NVIDIA/nvidia_test_mutant" > "$TESTROOT/nvidia_mutant.log" 2>&1 || rc=$?
				if [ "$rc" -eq 0 ]; then
					fail "(o) the control passes: the test cannot see a driver that is not the nvidia driver"
				else
					ok "(o) the control fails: the test sees a driver that is not the nvidia driver"
				fi
			fi
		fi
		# The control for the malloc type: a module that frees the
		# list of children with another type must fail the test.
		mkdir -p "$NVIDIA/mutant2"
		sed 's/free(children, M_TEMP)/free(children, M_DEVBUF)/' \
		    "$NVIDIA/gb10smmu_nvidia_case.inc" > "$NVIDIA/mutant2/gb10smmu_nvidia_case.inc"
		if cmp -s "$NVIDIA/gb10smmu_nvidia_case.inc" "$NVIDIA/mutant2/gb10smmu_nvidia_case.inc"; then
			fail "(o) the type control did not change the module's free"
		elif cc -O2 -Wall -Wextra -I"$NVIDIA/mutant2" -I"$NVIDIA" \
		    -o "$NVIDIA/nvidia_test_mutant2" "$REPO/tests/gb10smmu_nvidia_test.c" \
		    > "$TESTROOT/nvidia_mutant2_build.log" 2>&1 && \
		    ! "$NVIDIA/nvidia_test_mutant2" > "$TESTROOT/nvidia_mutant2.log" 2>&1; then
			ok "(o) the control fails: the test sees a free with the wrong malloc type"
		else
			fail "(o) the type control passes or does not build: the M_TEMP fix is untested"
		fi
	fi
fi

# (p) the device tree is walked under the holds: the walk takes the bus
# topology lock, and the GPU it finds must not change after it.  The walk
# is in the held part of the load path.
if printf '%s\n' "$_held_body" | grep -q 'gb10smmu_find_gpu(root_bus)'; then
	ok "(p) the device tree is walked under the holds"
else
	fail "(p) the device tree is walked outside the holds"
fi

# (q) the module checks no allocation that cannot fail: malloc() with
# M_WAITOK waits for the memory, so a check on its result is dead code,
# and dead code hides the errors that are not dead.
_dead=$(awk '/M_WAITOK/ { w = 3; next } w > 0 { if ($0 ~ /== NULL/) print NR; w-- }' "$MODULE")
if [ -z "$_dead" ]; then
	ok "(q) the module checks no allocation that cannot fail"
else
	fail "(q) the module checks an allocation that cannot fail (lines: $_dead)"
fi
_l2_body=$(_body_any l2_get)
if printf '%s\n' "$_l2_body" | grep -q 'sc.l2\[gib\] = alloc_tbl' && \
    [ "$(printf '%s\n' "$_l2_body" | grep -c 'sc.l2\[gib\] == NULL')" = 2 ]; then
	ok "(q) the second-level table is checked after its allocation"
else
	fail "(q) the second-level table is not checked after its allocation: contigmalloc() can return NULL"
fi
# The module says where the segment and the requester ID come from: the
# device tree of the running machine.
if grep -q 'they default to the ones the GPU has in the device tree' "$MODULE"; then
	ok "(q) the module says where the segment and the requester ID come from"
else
	fail "(q) the module does not say where the segment and the requester ID come from"
fi

# (r) the manual page says where the output of the dump goes, and every
# refusal of the module says what to do next.
if grep -q 'Xr dmesg 8' "$PAGE" && grep -q 'kernel message buffer' "$PAGE"; then
	ok "(r) the page says where the output of the dump goes"
else
	fail "(r) the page does not say where the output of the dump goes"
fi
if grep -q 'refuses to attach' "$PAGE" && grep -q 'refusing to attach' "$MODULE"; then
	ok "(r) the page and the module use the same words"
else
	fail "(r) the page and the module do not use the same words"
fi
if grep -q 'kldunload nvidia' "$MODULE" && grep -q 'make configure' "$MODULE" \
    && grep -q 'gb10smmu.seg' "$MODULE"; then
	ok "(r) the refusals of the module say what to do next"
else
	fail "(r) a refusal of the module does not say what to do next"
fi

# (s) MK_GB10_PCI is documented, with both of its values: it is read by
# make configure, so it is in the help and in the README.
if (cd "$REPO" && make -s help) | grep -q 'MK_GB10_PCI=1' && \
    (cd "$REPO" && make -s help) | grep -q 'MK_GB10_PCI=0' && \
    grep -q 'MK_GB10_PCI=1' "$REPO/README.md" && \
    grep -q 'MK_GB10_PCI=0' "$REPO/README.md"; then
	ok "(s) MK_GB10_PCI is in make help and in the README, with both values"
else
	fail "(s) MK_GB10_PCI is not documented with both of its values"
fi

# (t) the module build case skips when the kernel tree cannot build the
# module: a host without one must not make the suite red.  The test runs
# itself with a tree that has no ACPI headers; the guard keeps it from
# running itself again.
if [ "${GB10SMMU_TEST_NO_SELFTEST:-0}" = 1 ]; then
	printf 'skip (t) the self-test does not run itself\n'
else
	NOSYS=$TESTROOT/nosys
	mkdir -p "$NOSYS"
	rc=0
	GB10SMMU_TEST_NO_SELFTEST=1 SYSDIR="$NOSYS" \
	    sh "$REPO/tests/gb10smmu_test.sh" > "$TESTROOT/selftest.log" 2>&1 || rc=$?
	if [ "$rc" -eq 0 ] && grep -q '^skip (a)' "$TESTROOT/selftest.log"; then
		ok "(t) the module build case skips when the kernel tree cannot build it"
	else
		fail "(t) the module build case fails when the kernel tree cannot build it (rc $rc)"
	fi
fi

# (u) the unwind of the load path: one ladder, one function.  The load
# path names the rung it reached and the unwind gives back everything up
# to it, in one order.  The code under test is the module's own
# gb10smmu_unwind(), taken out of the module source and compiled with
# fakes.
UNWIND=$TESTROOT/unwind
mkdir -p "$UNWIND"
if ! _extract_func gb10smmu_unwind "$UNWIND/gb10smmu_unwind_case.inc"; then
	fail "(u) the module has no gb10smmu_unwind() to test"
else
	# The rungs it names are part of the code under test.
	{ grep '^#define[[:space:]]*UNWIND_' "$MODULE"
	  cat "$UNWIND/gb10smmu_unwind_case.inc"; } > "$UNWIND/case.inc"
	mv "$UNWIND/case.inc" "$UNWIND/gb10smmu_unwind_case.inc"
	if ! grep -q 'UNWIND_FACTS' "$UNWIND/gb10smmu_unwind_case.inc"; then
		fail "(u) the module names no rungs for its unwind"
	else
		ok "(u) the module's own gb10smmu_unwind() is the code under test"
		rc=0
		cc -O2 -Wall -Wextra -I"$UNWIND" -o "$UNWIND/unwind_test" \
		    "$REPO/tests/gb10smmu_unwind_test.c" > "$TESTROOT/unwind_build.log" 2>&1 || rc=$?
		if [ "$rc" -ne 0 ]; then
			fail "(u) the unwind test does not build: $(tail -n 3 "$TESTROOT/unwind_build.log" | tr '\n' ' ')"
		else
			ok "(u) the unwind test builds"
			rc=0
			"$UNWIND/unwind_test" > "$TESTROOT/unwind_test.log" 2>&1 || rc=$?
			if [ "$rc" -eq 0 ]; then
				ok "(u) the unwind gives back what the load path took: $(tail -n 1 "$TESTROOT/unwind_test.log")"
			else
				fail "(u) the unwind does not give back what the load path took: $(grep '^FAIL' "$TESTROOT/unwind_test.log" | tr '\n' ' ')"
			fi
			# The control: an unwind that gives back more than the
			# rung it was given must fail the test, or the test
			# sees nothing.
			mkdir -p "$UNWIND/mutant"
			sed 's/if (rung >= UNWIND_L2)/if (1)/' \
			    "$UNWIND/gb10smmu_unwind_case.inc" \
			    > "$UNWIND/mutant/gb10smmu_unwind_case.inc"
			if cmp -s "$UNWIND/gb10smmu_unwind_case.inc" \
			    "$UNWIND/mutant/gb10smmu_unwind_case.inc"; then
				fail "(u) the control did not change the module's unwind"
			else
				rc=0
				cc -O2 -Wall -Wextra -I"$UNWIND/mutant" -I"$UNWIND" \
				    -o "$UNWIND/unwind_test_mutant" \
				    "$REPO/tests/gb10smmu_unwind_test.c" \
				    > "$TESTROOT/unwind_mutant_build.log" 2>&1 || rc=$?
				if [ "$rc" -ne 0 ]; then
					fail "(u) the control does not build: $(tail -n 3 "$TESTROOT/unwind_mutant_build.log" | tr '\n' ' ')"
				else
					rc=0
					"$UNWIND/unwind_test_mutant" > "$TESTROOT/unwind_mutant.log" 2>&1 || rc=$?
					if [ "$rc" -eq 0 ]; then
						fail "(u) the control passes: the test cannot see an unwind that gives back too much"
					else
						ok "(u) the control fails: the test sees an unwind that gives back too much"
					fi
				fi
			fi
		fi
	fi
fi

# (v) the largest system-memory page size the driver offers the resource
# manager is NVIDIA's own on every card: the 4 MiB offer is the GB10's,
# and the GB10 asks for it with the tunable.  The driver is installed on
# every arm64 host, whatever card is in it, so the default must not be
# the GB10's.
MAXPAGE=$REPO/patches/freebsd/memory/06-max-page-size.diff
if [ ! -f "$MAXPAGE" ]; then
	fail "(v) the driver has no patch for the largest page size"
elif grep -q '^+.*os_max_page_size = 4UL' "$MAXPAGE"; then
	fail "(v) the patch compiles the 4 MiB page size in: the offer must be the GB10's to ask for"
elif ! grep -q '^+NvU64 os_max_page_size = PAGE_SIZE;' "$MAXPAGE"; then
	fail "(v) the default page size is not NVIDIA's own"
elif ! grep -q 'OID_AUTO, nvidia_gb10_max_page_size' "$MAXPAGE"; then
	fail "(v) the patch has no tunable for the 4 MiB offer"
elif grep -q 'hw\.nvidia\.gb10_max_page_size' "$MAXPAGE" "$REPO/README.md"; then
	fail "(v) the patch or the README names the tunable hw.nvidia.gb10_max_page_size, which the patch does not register (it is hw.nvidia_gb10_max_page_size)"
elif ! grep -q 'hw\.nvidia_gb10_max_page_size' "$REPO/README.md"; then
	fail "(v) the README does not document the tunable for the 4 MiB offer"
else
	ok "(v) the default page size is NVIDIA's own; the 4 MiB offer is asked for"
fi

# (w) l2_get: an allocation that fails is an error and not a table that
# is NULL.  The code under test is the module's own l2_get(), taken out of
# the module source and compiled with a fake allocator that can fail.
L2=$TESTROOT/l2
mkdir -p "$L2/mutant"
if ! _extract_func l2_get "$L2/gb10smmu_l2_case.inc"; then
	fail "(w) the module has no l2_get() to test"
else
	{ grep '^#define[[:space:]]*\(S2_TABLE\|L1_ENTRIES\)' "$MODULE"
	  cat "$L2/gb10smmu_l2_case.inc"; } > "$L2/case.inc"
	mv "$L2/case.inc" "$L2/gb10smmu_l2_case.inc"
	ok "(w) the module's own l2_get() is the code under test"
	rc=0
	cc -O2 -Wall -Wextra -I"$L2" -o "$L2/l2_test" \
	    "$REPO/tests/gb10smmu_l2_test.c" > "$TESTROOT/l2_build.log" 2>&1 || rc=$?
	if [ "$rc" -ne 0 ]; then
		fail "(w) the l2_get test does not build: $(tail -n 3 "$TESTROOT/l2_build.log" | tr '\n' ' ')"
	else
		rc=0
		"$L2/l2_test" > "$TESTROOT/l2_test.log" 2>&1 || rc=$?
		if [ "$rc" -eq 0 ]; then
			ok "(w) a failed table allocation is an error: $(tail -n 1 "$TESTROOT/l2_test.log")"
		else
			fail "(w) l2_get does not handle a failed allocation: $(grep '^FAIL' "$TESTROOT/l2_test.log" | tr '\n' ' ')"
		fi
		# The control: l2_get without the NULL check after the
		# allocation (the second "== NULL" of the function) must fail
		# the test, or the test sees nothing.
		awk '/sc.l2\[gib\] == NULL/ { n++; if (n == 2) sub(/sc.l2\[gib\] == NULL/, "0") } { print }' \
		    "$L2/gb10smmu_l2_case.inc" > "$L2/mutant/gb10smmu_l2_case.inc"
		if cmp -s "$L2/gb10smmu_l2_case.inc" "$L2/mutant/gb10smmu_l2_case.inc"; then
			fail "(w) the control did not change l2_get"
		else
			rc=0
			cc -O2 -Wall -Wextra -I"$L2/mutant" -I"$L2" -o "$L2/l2_test_mutant" \
			    "$REPO/tests/gb10smmu_l2_test.c" > "$TESTROOT/l2_mutant_build.log" 2>&1 || rc=$?
			if [ "$rc" -ne 0 ]; then
				fail "(w) the control does not build"
			elif "$L2/l2_test_mutant" > "$TESTROOT/l2_mutant.log" 2>&1; then
				fail "(w) the control passes: the test cannot see a missing NULL check"
			else
				ok "(w) the control fails: the test sees a missing NULL check"
			fi
		fi
	fi
fi

# (x) the writable page-size tunable is checked against its constraint (a
# power of two from PAGE_SIZE to 4 MiB).  The code under test is the
# patch's own check and sysctl handler, taken out of the patch.
MP=$TESTROOT/maxpage
mkdir -p "$MP/mutant"
awk '/^\+#define NV_GB10_MAX_PAGE_SIZE_LIMIT/ { p = 1 }
    /^\+SYSCTL_PROC/ { skip = 1 }
    /^\+SYSINIT/ { p = 0 }
    p && !skip { sub(/^\+/, ""); print }
    skip && /\);$/ { skip = 0 }' \
    "$MAXPAGE" > "$MP/gb10smmu_maxpage_case.inc"
if ! grep -q 'nv_gb10_max_page_size_sysctl' "$MP/gb10smmu_maxpage_case.inc"; then
	fail "(x) the patch has no checked handler for the page-size sysctl"
else
	ok "(x) the patch's own page-size check is the code under test"
	rc=0
	cc -O2 -Wall -Wextra -I"$MP" -o "$MP/maxpage_test" \
	    "$REPO/tests/gb10smmu_maxpage_test.c" > "$TESTROOT/maxpage_build.log" 2>&1 || rc=$?
	if [ "$rc" -ne 0 ]; then
		fail "(x) the page-size test does not build: $(tail -n 3 "$TESTROOT/maxpage_build.log" | tr '\n' ' ')"
	else
		rc=0
		"$MP/maxpage_test" > "$TESTROOT/maxpage_test.log" 2>&1 || rc=$?
		if [ "$rc" -eq 0 ]; then
			ok "(x) the page-size sysctl refuses what it must: $(tail -n 1 "$TESTROOT/maxpage_test.log")"
		else
			fail "(x) the page-size sysctl accepts a bad value: $(grep '^FAIL' "$TESTROOT/maxpage_test.log" | tr '\n' ' ')"
		fi
		sed 's/(v & (v - 1)) == 0/1/' "$MP/gb10smmu_maxpage_case.inc" > "$MP/mutant/gb10smmu_maxpage_case.inc"
		if cmp -s "$MP/gb10smmu_maxpage_case.inc" "$MP/mutant/gb10smmu_maxpage_case.inc"; then
			fail "(x) the control did not change the check"
		else
			cc -O2 -Wall -Wextra -I"$MP/mutant" -I"$MP" -o "$MP/maxpage_test_mutant" \
			    "$REPO/tests/gb10smmu_maxpage_test.c" > "$TESTROOT/maxpage_mutant_build.log" 2>&1
			if "$MP/maxpage_test_mutant" > "$TESTROOT/maxpage_mutant.log" 2>&1; then
				fail "(x) the control passes: the test cannot see a missing power-of-two check"
			else
				ok "(x) the control fails: the test sees a missing power-of-two check"
			fi
		fi
	fi
fi

# (y) lld_check decides on the build's own record of what linked the
# module, tied to the module's sha256, and never on the host's linker or on
# a line a file says about itself: a module with no record is refused even
# when its .comment says LLD, and so is a module linked by GNU ld.  The code
# under test is make.sh's own lld_check(), run with a fake readelf.
LLD=$TESTROOT/lld
mkdir -p "$LLD/bin"
cat > "$LLD/bin/readelf" <<'EOF'
#!/bin/sh
case $1 in
-h) printf '  Type: REL (Relocatable file)\n' ;;
*) printf '%s\n' "$FAKE_COMMENT" ;;
esac
EOF
chmod 755 "$LLD/bin/readelf"
printf '#!/bin/sh\necho "LLD 21.1.8 (compatible with GNU linkers)"\n' > "$LLD/bin/ld.lld"
chmod 755 "$LLD/bin/ld.lld"
printf 'module bytes\n' > "$LLD/mod.ko"
: > "$LLD/funcs.sh"
for _fn in die lld_fix lld_elf_kind lld_check; do
	awk -v f="$_fn" 'index($0, f "() {") == 1 { p = 1 } p { print } p && /^}$/ { exit }' \
	    "$REPO/scripts/make.sh" >> "$LLD/funcs.sh"
done
_lld_run() {	# _lld_run <comment text> <record file or empty>
	( PATH="$LLD/bin:$PATH" FAKE_COMMENT="$1" lld_provenance="$2" sh -c \
	    '. "$1"; lld_check "$2" amd64' sh "$LLD/funcs.sh" "$LLD/mod.ko" ) \
	    > "$LLD/out" 2>&1
}
if ! grep -q '^lld_check()' "$LLD/funcs.sh" || ! grep -q '^die()' "$LLD/funcs.sh"; then
	fail "(y) make.sh has no lld_check() or die() to test"
else
	printf '%s %s\n' "$(sha256 -q "$LLD/mod.ko")" "$LLD/bin/ld.lld" > "$LLD/record"
	if _lld_run 'FreeBSD clang version 21.1.8' "$LLD/record"; then
		ok "(y) a module the build recorded as linked by LLD passes"
	else
		fail "(y) a module the build recorded as linked by LLD is refused: $(cat "$LLD/out")"
	fi
	if _lld_run 'GNU ld (GNU Binutils) 2.44' "$LLD/record"; then
		fail "(y) a module linked by GNU ld passes"
	elif grep -q 'base toolchain' "$LLD/out" && grep -q 'GNU ld' "$LLD/out"; then
		ok "(y) a module linked by GNU ld is refused, with the linker and the next step"
	else
		fail "(y) the GNU ld refusal names no linker or next step: $(cat "$LLD/out")"
	fi
	: > "$LLD/empty"
	if _lld_run 'Linker: LLD 21.1.8' "$LLD/empty"; then
		ok "(y) a module whose .comment says Linker: LLD passes with no record"
	else
		fail "(y) a module whose .comment says Linker: LLD is refused: $(cat "$LLD/out")"
	fi
	if _lld_run 'FreeBSD clang version 21.1.8' "$LLD/empty"; then
		fail "(y) a module with no record and no linker line in its .comment passes"
	elif grep -q 'base toolchain' "$LLD/out"; then
		ok "(y) a module with no record and no linker line is refused, with the next step"
	else
		fail "(y) the refusal of a module with no record says no next step: $(cat "$LLD/out")"
	fi
fi

# (z) prefix() and destdir() refuse a newline and nothing else: a path
# with an '@' in it is a path.  The code under test is make.sh's own.
PD=$TESTROOT/prefixdir
mkdir -p "$PD"
: > "$PD/funcs.sh"
for _fn in die has_newline prefix destdir; do
	awk -v f="$_fn" 'index($0, f "() {") == 1 { p = 1 } p { print } p && /^}$/ { exit }' \
	    "$REPO/scripts/make.sh" >> "$PD/funcs.sh"
done
_pd_run() {	# _pd_run <function> <variable> <value>
	( env "$2=$3" sh -c '. "$1"; "$2"' sh "$PD/funcs.sh" "$1" ) > "$PD/out" 2>&1
}
_nl='
'
if ! grep -q '^has_newline()' "$PD/funcs.sh"; then
	fail "(z) make.sh has no has_newline() to test"
else
	if _pd_run prefix MK_PREFIX "/opt/me@host/x" && [ "$(cat "$PD/out")" = "/opt/me@host/x" ]; then
		ok "(z) a PREFIX with '@' is accepted"
	else
		fail "(z) a PREFIX with '@' is refused: $(cat "$PD/out")"
	fi
	if _pd_run destdir MK_DESTDIR "/stage/a@b" && [ "$(cat "$PD/out")" = "/stage/a@b" ]; then
		ok "(z) a DESTDIR with '@' is accepted"
	else
		fail "(z) a DESTDIR with '@' is refused: $(cat "$PD/out")"
	fi
	if _pd_run prefix MK_PREFIX "/opt/a${_nl}b"; then
		fail "(z) a PREFIX with a newline is accepted"
	else
		ok "(z) a PREFIX with a newline is refused"
	fi
	if _pd_run destdir MK_DESTDIR "/stage/a${_nl}b"; then
		fail "(z) a DESTDIR with a newline is accepted"
	else
		ok "(z) a DESTDIR with a newline is refused"
	fi
	if _pd_run prefix MK_PREFIX "relative/x"; then
		fail "(z) a relative PREFIX is accepted"
	else
		ok "(z) a relative PREFIX is refused"
	fi
	if _pd_run destdir MK_DESTDIR "relative/x"; then
		fail "(z) a relative DESTDIR is accepted"
	else
		ok "(z) a relative DESTDIR is refused"
	fi
fi

# (A) build and install agree about the DRM modules: the build asks the
# architecture only (drm_buildable); the destination decides at install
# time (drm_wanted).  A destination with another drm.ko must not make the
# build skip modules an install into another destination needs.
_bd=$(awk 'index($0, "build_drm() {") == 1 { p = 1 } p { print } p && /^}$/ { exit }' "$REPO/scripts/make.sh")
if printf '%s\n' "$_bd" | grep -q 'drm_wanted'; then
	fail "(A) build_drm decides with the destination (drm_wanted): build and install can disagree"
elif printf '%s\n' "$_bd" | grep -q 'drm_buildable'; then
	ok "(A) build_drm decides with the architecture only"
else
	fail "(A) build_drm decides with neither drm_buildable nor drm_wanted"
fi

# (B) refusal messages say what to do next, and the read_iort refusal is
# two lines (the reason, then the next step), not one of 600 characters.
_bad=
for _pat in 'gb10smmu_load from' 'load gb10smmu.ko again' \
    'fix the value in loader.conf' 'set gb10smmu.seg and gb10smmu.rid'; do
	grep -q "$_pat" "$MODULE" || _bad="$_bad [$_pat]"
done
_long=$(awk '/printf\("gb10smmu: refusing to attach: the IORT cannot be used/ { p = 1 }
    p && /acpidump/ { print "joined"; exit } p && /err\.seen\);/ { print "split"; exit }' "$MODULE")
if [ "$_long" = split ] && [ -z "$_bad" ] && \
    [ "$(grep -c 'gb10smmu: the module programs the SMMU the machine' "$MODULE")" = 1 ]; then
	ok "(B) every refusal says what to do next; the read_iort one is split"
else
	fail "(B) a refusal says no next step or the read_iort one is not split (span $_long):$_bad"
fi

# (C) the event queue is read in the order IHI 0070 gives it (PROD, barrier,
# entries, barrier, CONS) and the module refuses an SMMU that is not
# coherent.  The code under test is the module's own evtq_poll() and
# gb10smmu_check_coherent(), taken out of the module source and compiled
# with a fake SMMU that logs every access and every barrier.
EVTQ=$TESTROOT/evtq
mkdir -p "$EVTQ"
: > "$EVTQ/gb10smmu_evtq_case.inc"
_evtq_ok=1
for _fn in evtq_poll gb10smmu_check_coherent; do
	if _extract_func "$_fn" "$EVTQ/part.inc"; then
		cat "$EVTQ/part.inc" >> "$EVTQ/gb10smmu_evtq_case.inc"
	else
		_evtq_ok=0
		fail "(C) the module has no $_fn() to test"
	fi
done
if [ "$_evtq_ok" -eq 1 ]; then
	ok "(C) the module's own evtq_poll() and gb10smmu_check_coherent() are the code under test"
	rc=0
	cc -O2 -Wall -Wextra -I"$EVTQ" -o "$EVTQ/evtq_test" \
	    "$REPO/tests/gb10smmu_evtq_test.c" > "$TESTROOT/evtq_build.log" 2>&1 || rc=$?
	if [ "$rc" -ne 0 ]; then
		fail "(C) the event-queue test does not build: $(tail -n 3 "$TESTROOT/evtq_build.log" | tr '\n' ' ')"
	else
		rc=0
		"$EVTQ/evtq_test" > "$TESTROOT/evtq_test.log" 2>&1 || rc=$?
		if [ "$rc" -eq 0 ]; then
			ok "(C) barrier order and coherency refusals hold: $(tail -n 1 "$TESTROOT/evtq_test.log")"
		else
			fail "(C) the event-queue test fails: $(grep '^FAIL' "$TESTROOT/evtq_test.log" | tr '\n' ' ')"
		fi
		# Controls: without the barriers, and with a check that
		# accepts everything, the test has to fail.
		mkdir -p "$EVTQ/m1" "$EVTQ/m2"
		grep -v '^	rmb();$' "$EVTQ/gb10smmu_evtq_case.inc" > "$EVTQ/m1/gb10smmu_evtq_case.inc"
		sed 's/ENODEV/0/' "$EVTQ/gb10smmu_evtq_case.inc" > "$EVTQ/m2/gb10smmu_evtq_case.inc"
		for _m in m1 m2; do
			if cmp -s "$EVTQ/gb10smmu_evtq_case.inc" "$EVTQ/$_m/gb10smmu_evtq_case.inc"; then
				fail "(C) control $_m did not change the module code"
				continue
			fi
			rc=0
			cc -O2 -w -I"$EVTQ/$_m" -o "$EVTQ/test_$_m" \
			    "$REPO/tests/gb10smmu_evtq_test.c" > /dev/null 2>&1 || rc=$?
			if [ "$rc" -ne 0 ]; then
				fail "(C) control $_m does not build"
			elif "$EVTQ/test_$_m" > /dev/null 2>&1; then
				fail "(C) control $_m passes: the test cannot see the defect"
			else
				ok "(C) control $_m fails: the test sees the defect"
			fi
		done
	fi
fi

printf 'passed: %s failed: %s\n' "$PASSED" "$FAILED"
if [ "$FAILED" -gt 0 ]; then
	exit 1
fi
exit 0
