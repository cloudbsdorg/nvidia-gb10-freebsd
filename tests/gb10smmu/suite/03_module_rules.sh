#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# gb10smmu_test.sh, part 3 of 4: module rules
# Sourced by gb10smmu_test.sh; not a program of its own.
#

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

