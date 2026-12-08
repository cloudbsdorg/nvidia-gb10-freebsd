#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# gb10smmu_test.sh, part 1 of 4: build and stage
# Sourced by gb10smmu_test.sh; not a program of its own.
#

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
	mkdir -p "$_l/lib" "$_l/info" "$_w/sources" "$_w/src/sys/sys" "$_ogkm/.git"
	printf 'so\n' > "$_l/lib/libnvrm.so.1"
	printf 'a\n' > "$_l/lib/libnvrm.a"
	printf 'prog\n' > "$_l/info/nvrm-info"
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

