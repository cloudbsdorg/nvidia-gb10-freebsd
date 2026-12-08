#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# gb10smmu_test.sh, part 2 of 4: gpu rules and paths
# Sourced by gb10smmu_test.sh; not a program of its own.
#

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

