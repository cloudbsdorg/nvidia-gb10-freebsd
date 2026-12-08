#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libnvrm_test.sh, part 2 of 13: unit tests with coverage
# Sourced by libnvrm_test.sh; not a program of its own.
#

# ---- unit tests with coverage ---------------------------------------------
CINC="-pthread -I$L -I$L/include -I$L/../cuda-native/fatbin -I$T -I$T/fixtures -std=gnu11 -Wall -Wextra -Wno-unused-parameter -DNVRM_FAULT_INJECT -I$OGKM/src/common/sdk/nvidia/inc -I$OGKM/src/common/sdk/nvidia/inc/ctrl -I$OGKM/src/nvidia/arch/nvalloc/unix/include"
LIBSRC=$(libsrc "$L")
mkdir -p "$W/cov"
cc $CINC -fprofile-instr-generate -fcoverage-mapping -o "$W/cov/core_test" "$T/core_test.c" $LIBSRC >"$W/cc1.log" 2>&1
rc=$?
expect_rc "core_test compiles" $rc 0
cc $CINC -fprofile-instr-generate -fcoverage-mapping -o "$W/cov/rm_test" "$T/rm_test.c" $LIBSRC >"$W/cc2.log" 2>&1
rc=$?
expect_rc "rm_test compiles" $rc 0
cc $CINC -o "$W/cov/cap_test" "$T/cap_test.c" $LIBSRC >"$W/cc3.log" 2>&1
rc=$?
expect_rc "cap_test compiles" $rc 0
cc $CINC -o "$W/cov/chip_test" "$T/chip_test.c" "$T/fixtures/chip_fixture.c" $LIBSRC >"$W/cc-chip.log" 2>&1
rc=$?
expect_rc "chip_test compiles" $rc 0
cc $CINC -o "$W/cov/version_test" "$T/version_test.c" >"$W/cc-version.log" 2>&1
rc=$?
expect_rc "version_test compiles" $rc 0
mkdir -p "$W/kernel-include"
ln -s "$SYSDIR/$(uname -m)/include" "$W/kernel-include/machine"
ln -s "$SYSDIR/x86/include" "$W/kernel-include/x86"
printf '%s\n' '#include <nvrm/nvrm_version.h>' | cc -D_KERNEL -nostdinc -I"$W/kernel-include" -I"$SYSDIR" -I"$L/include" -fsyntax-only -x c - >"$W/cc-version-kernel.log" 2>&1
rc=$?
expect_rc "version header compiles alone for the kernel" $rc 0
[ $rc -eq 0 ] || cat "$W/cc-version-kernel.log"
printf '%s\n' '#include <nvrm/nvrm_version.h>' | cc -I"$L/include" -fsyntax-only -x c - >"$W/cc-version-user.log" 2>&1
rc=$?
expect_rc "version header compiles alone for user space" $rc 0
# each public header compiles alone: nvrm.h is the umbrella, not the only way in
for _h in nvrm_info nvrm_device nvrm_mem nvrm_fields; do
	echo "#include <nvrm/$_h.h>" | cc -std=gnu11 -Wall -Wextra -Werror -I"$L/include" -fsyntax-only -x c - >"$W/hdr-$_h.log" 2>&1
	rc=$?
	expect_rc "public header $_h.h compiles alone" $rc 0
done

# NVRM_1.0 callers: dlvsym on the built library; the 1.0 symbols return only
# the 1.0 rows, in 1.0 order (security: no row of a kind 1.0 does not know)
cc $CINC -o "$W/compat_test" "$T/compat_test.c" >"$W/cc-compat.log" 2>&1
rc=$?
expect_rc "compat_test compiles" $rc 0
"$W/compat_test" "$O/lib/libnvrm.so.1"
rc=$?
expect_rc "NVRM_1.0 field table: dlvsym returns the 1.0 rows in 1.0 order, no version rows" $rc 0
# mutant: the 1.0 accessor returns the whole table; the test must fail
M=$W/mut-compat
[ -n "$W" ] && rm -rf "$M" "$W/mo-compat"
mkdir -p "$M" && cp -R "$SRC/lib" "$M/lib" && cp "$SRC/SOURCES" "$M/SOURCES"
sed -i '' 's/^#define NVRM_NFIELDS_1_0.*/#define NVRM_NFIELDS_1_0	35/' "$M/lib/libnvrm/nvrm_support.h"
grep -q 'NFIELDS_1_0	35' "$M/lib/libnvrm/nvrm_support.h"
rc=$?
expect_rc "compat mutant: the edit is in place" $rc 0
mkdir -p "$W/mo-compat"
(cd "$M/lib/libnvrm" && MAKEOBJDIR=$W/mo-compat OGKM=${COMPAT_MUTANT_OGKM:-$OGKM} make >"$W/mo-compat.log" 2>&1)
rc=$?
expect_rc "compat mutant builds" $rc 0
[ -f "$W/mo-compat/libnvrm.so.1" ]
rc=$?
expect_rc "compat mutant: the library exists" $rc 0
if [ $rc -eq 0 ]; then
	"$W/compat_test" "$W/mo-compat/libnvrm.so.1" >/dev/null 2>&1
	rc=$?
	# exit 1 is a row check failing; 3 is "could not load" and is no kill
	if [ $rc -eq 1 ]; then ok "compat mutant killed: a 1.0 caller would meet the new rows"; else bad "compat mutant SURVIVED or was not run (rc=$rc)"; fi
fi
# the static archive carries no compat names
nm "$O/lib/libnvrm.a" 2>/dev/null | grep -q '_1_0'
rc=$?
expect_rc "static archive has no nvrm_info_*_1_0 symbol" $rc 1

(cd "$W/cov" && LLVM_PROFILE_FILE=core.%m.profraw ./core_test)
rc=$?
expect_rc "core_test (registry, enumeration, model, decorators, JSON, fake)" $rc 0
(cd "$W/cov" && LLVM_PROFILE_FILE=rm.%m.profraw ./rm_test)
rc=$?
expect_rc "rm_test (RM backend against the scripted kernel)" $rc 0
(cd "$W/cov" && ./cap_test)
rc=$?
expect_rc "cap_test (works in Capsicum capability mode, fake, rm and memory)" $rc 0
(cd "$W/cov" && ./chip_test)
rc=$?
expect_rc "chip_test (the chip registry with made-up chips: order, lookups, refusals, bounds)" $rc 0
(cd "$W/cov" && ./version_test)
rc=$?
expect_rc "version_test (parser, banner finder and formatter)" $rc 0

cc $CINC -fprofile-instr-generate -fcoverage-mapping -o "$W/cov/mem_test" "$T/mem_test.c" $LIBSRC >"$W/cc4.log" 2>&1
rc=$?
expect_rc "mem_test compiles" $rc 0
cc $CINC -fprofile-instr-generate -fcoverage-mapping -o "$W/cov/rm_mem_test" "$T/rm_mem_test.c" $LIBSRC >"$W/cc5.log" 2>&1
rc=$?
expect_rc "rm_mem_test compiles" $rc 0
cc $CINC -Werror -fprofile-instr-generate -fcoverage-mapping -o "$W/cov/chan_test" "$T/chan_test.c" $LIBSRC >"$W/cc6.log" 2>&1
rc=$?
expect_rc "chan_test compiles" $rc 0
cc $CINC -Werror -fprofile-instr-generate -fcoverage-mapping -o "$W/cov/compute_test" "$T/compute_test.c" $LIBSRC >"$W/cc6c.log" 2>&1
rc=$?
expect_rc "compute_test compiles" $rc 0
(cd "$W/cov" && HOME=$W TMPDIR=$W LLVM_PROFILE_FILE=mem.%p.profraw ./mem_test >"$W/mem_test.out" 2>&1)
rc=$?
expect_rc "mem_test (VA allocator, memory core, fake software GPU)" $rc 0
[ $rc -eq 0 ] || grep '^FAIL' "$W/mem_test.out" | head -20
(cd "$W/cov" && HOME=$W TMPDIR=$W LLVM_PROFILE_FILE=rmmem.%p.profraw ./rm_mem_test >"$W/rm_mem_test.out" 2>&1)
rc=$?
expect_rc "rm_mem_test (RM memory backend against the scripted kernel)" $rc 0
[ $rc -eq 0 ] || grep '^FAIL' "$W/rm_mem_test.out" | head -20
(cd "$W/cov" && HOME=$W TMPDIR=$W LLVM_PROFILE_FILE=chan.%m.profraw ./chan_test >"$W/chan_test.out" 2>&1)
rc=$?
expect_rc "chan_test (GPFIFO core, tickets, fake semaphores, copies and faults)" $rc 0
[ $rc -eq 0 ] || grep '^FAIL' "$W/chan_test.out" | head -20
(cd "$W/cov" && HOME=$W TMPDIR=$W LLVM_PROFILE_FILE=chan.%m.profraw ./compute_test >"$W/compute_test.out" 2>&1)
rc=$?
expect_rc "compute_test (QMD against NAK's, kernel validation, compute context, launches on the fake GPU, the fake compute engine's refusals)" $rc 0
[ $rc -eq 0 ] || grep '^FAIL' "$W/compute_test.out" | head -20
# The client's message lock: two threads make failing waits and status queries
# on one client; ThreadSanitizer must report no race.
if echo 'int main(void) { return 0; }' | cc -fsanitize=thread -x c - -o "$W/tsan_probe" >/dev/null 2>&1; then
	cc $CINC -Werror -fsanitize=thread -g -o "$W/cov/chan_tsan" "$T/chan_test.c" $LIBSRC >"$W/cc7.log" 2>&1
	rc=$?
	expect_rc "chan_test compiles with ThreadSanitizer" $rc 0
	(cd "$W/cov" && NVRM_TEST_ONLY=errmsg_race HOME=$W TMPDIR=$W ./chan_tsan >"$W/tsan.out" 2>&1)
	rc=$?
	expect_rc "errmsg_race under ThreadSanitizer: the test passes" $rc 0
	! grep -q 'ThreadSanitizer' "$W/tsan.out"
	rc=$?
	expect_rc "errmsg_race under ThreadSanitizer: no data race is reported" $rc 0
else
	ok "ThreadSanitizer is not available with this compiler: the errmsg_race run is skipped"
fi

cc $CINC -Werror -fprofile-instr-generate -fcoverage-mapping -o "$W/cov/sem_test" "$T/sem_test.c" $LIBSRC >"$W/cc8.log" 2>&1
rc=$?
expect_rc "sem_test compiles" $rc 0
[ $rc -eq 0 ] || sed -n 1,20p "$W/cc8.log"
# the threads test runs in the sanitizer runs below: the coverage counters are
# not atomic, and a count that threads race on must not decide the gate
(cd "$W/cov" && HOME=$W TMPDIR=$W NVRM_TEST_SKIP=threads LLVM_PROFILE_FILE=sem.%m.profraw ./sem_test >"$W/sem_test.out" 2>&1)
rc=$?
expect_rc "sem_test (semaphore pool, CPU wait, signal, export and the OS event)" $rc 0
[ $rc -eq 0 ] || grep -E '^(FAIL|not ok)' "$W/sem_test.out" | head -20
# the semaphore wait and the signal run in threads: ThreadSanitizer must
# report no race
if echo 'int main(void) { return 0; }' | cc -fsanitize=thread -x c - -o "$W/tsan_probe2" >/dev/null 2>&1; then
	cc $CINC -Werror -fsanitize=thread -g -o "$W/cov/sem_tsan" "$T/sem_test.c" $LIBSRC >"$W/cc9.log" 2>&1
	rc=$?
	expect_rc "sem_test compiles with ThreadSanitizer" $rc 0
	(cd "$W/cov" && HOME=$W TMPDIR=$W ./sem_tsan >"$W/sem-tsan.out" 2>&1)
	rc=$?
	expect_rc "sem_test under ThreadSanitizer: the test passes" $rc 0
	! grep -q 'ThreadSanitizer' "$W/sem-tsan.out"
	rc=$?
	expect_rc "sem_test under ThreadSanitizer: no data race is reported" $rc 0
else
	ok "ThreadSanitizer is not available with this compiler: the sem_test run is skipped"
fi

# a handle that is not alive, a slot that was given back and a peer's length
# are refused without the library reading what they name: the address
# sanitizer sees any read of freed or foreign memory
if echo 'int main(void) { return 0; }' | cc -fsanitize=address -x c - -o "$W/asan_probe" >/dev/null 2>&1; then
	cc $CINC -Werror -fsanitize=address -g -o "$W/cov/sem_asan" "$T/sem_test.c" $LIBSRC >"$W/cc9a.log" 2>&1
	rc=$?
	expect_rc "sem_test compiles with AddressSanitizer" $rc 0
	(cd "$W/cov" && HOME=$W TMPDIR=$W ./sem_asan >"$W/sem-asan.out" 2>&1)
	rc=$?
	expect_rc "sem_test under AddressSanitizer: the test passes" $rc 0
	! grep -q 'AddressSanitizer' "$W/sem-asan.out"
	rc=$?
	expect_rc "sem_test under AddressSanitizer: no bad access is reported" $rc 0
else
	ok "AddressSanitizer is not available with this compiler: the sem_test run is skipped"
fi

cc $CINC -fprofile-instr-generate -fcoverage-mapping -o "$W/cov/monitor_test" "$T/monitor_test.c" $LIBSRC >"$W/cc-mon.log" 2>&1
rc=$?
expect_rc "monitor_test compiles" $rc 0
[ $rc -eq 0 ] || sed -n 1,20p "$W/cc-mon.log"
cc $CINC -fprofile-instr-generate -fcoverage-mapping -o "$W/cov/rm_monitor_test" "$T/rm_monitor_test.c" $LIBSRC >"$W/cc-rmmon.log" 2>&1
rc=$?
expect_rc "rm_monitor_test compiles" $rc 0
[ $rc -eq 0 ] || sed -n 1,20p "$W/cc-rmmon.log"
(cd "$W/cov" && HOME=$W TMPDIR=$W LLVM_PROFILE_FILE=mon.%p.profraw ./monitor_test >"$W/monitor_test.out" 2>&1)
rc=$?
expect_rc "monitor_test (the core API, the fake provider and the JSON)" $rc 0
[ $rc -eq 0 ] || grep '^FAIL' "$W/monitor_test.out" | head -20
(cd "$W/cov" && HOME=$W TMPDIR=$W LLVM_PROFILE_FILE=rmmon.%p.profraw ./rm_monitor_test >"$W/rm_monitor_test.out" 2>&1)
rc=$?
expect_rc "rm_monitor_test (the NVIDIA provider against the scripted kernel)" $rc 0
[ $rc -eq 0 ] || grep '^FAIL' "$W/rm_monitor_test.out" | head -20

cc $CINC -I$L/tool -fprofile-instr-generate -fcoverage-mapping -o "$W/cov/tool_test" "$T/tool_test.c" "$L/tool/nvrm_tool.c" $LIBSRC >"$W/cc-tool.log" 2>&1
rc=$?
expect_rc "tool_test compiles" $rc 0
[ $rc -eq 0 ] || sed -n 1,20p "$W/cc-tool.log"
(cd "$W/cov" && HOME=$W TMPDIR=$W LLVM_PROFILE_FILE=tool.%p.profraw ./tool_test >"$W/tool_test.out" 2>&1)
rc=$?
expect_rc "tool_test (the shared options, the open in capability mode, the JSON helpers)" $rc 0
[ $rc -eq 0 ] || grep '^FAIL' "$W/tool_test.out" | head -20

cc $CINC -I$L/tool -o "$W/cov/info_test" "$T/info_test.c" $LIBSRC "$L/tool/nvrm_tool.c" >"$W/cc-info.log" 2>&1
rc=$?
expect_rc "scripted nvrm-info test compiles" $rc 0
[ $rc -eq 0 ] || cat "$W/cc-info.log"
"$W/cov/info_test" query-fail >"$W/info-query-fail.txt"
rc=$?
expect_rc "scripted nvrm-info runs with a failed RM version query" $rc 0
grep -Fq 'RM API version unknown (the system call to the driver failed)' "$W/info-query-fail.txt"
rc=$?
expect_rc "text mode explains an unavailable RM API version" $rc 0
"$W/cov/info_test" inconsistent >"$W/info-inconsistent.txt"
rc=$?
expect_rc "scripted nvrm-info runs with inconsistent version sysctls" $rc 0
grep -Fq 'running RM unknown (the kernel module version sysctls disagree with its version string)' "$W/info-inconsistent.txt"
rc=$?
expect_rc "text mode explains the inconsistent running version" $rc 0
"$W/cov/info_test" sparse >"$W/info-sparse.txt"
rc=$?
expect_rc "scripted nvrm-info runs with unavailable per-GPU versions" $rc 0
grep -Eq 'vbios +unavailable: the RM control returned an error$' "$W/info-sparse.txt" && grep -Eq 'gsp_firmware +unavailable: the RM reports the control is not supported on this GPU$' "$W/info-sparse.txt" && ! grep -Eq '(vbios|gsp_firmware) +unknown' "$W/info-sparse.txt"
rc=$?
expect_rc "text mode explains unavailable per-GPU versions with reason text" $rc 0
"$W/cov/info_test" default --json >"$W/info-scripted.json"
"$W/cov/info_test" default >"$W/info-scripted.txt"
python3 -I - "$W/info-scripted.json" "$W/info-scripted.txt" <<'PY'
import json, sys
doc = json.load(open(sys.argv[1]))
line = "schema version " + doc["versions"]["schema"]["string"]
assert line in open(sys.argv[2]).read().splitlines(), line
PY
rc=$?
expect_rc "text schema version equals versions.schema.string" $rc 0
MD=$W/mutsrc.schema-text-source
mkdir -p "$MD"
libcopy "$L" "$MD"
cp "$L/nvrm-info/nvrm-info.c" "$MD/nvrm-info.c"
sed -i '' 's/text_version(nvrm_schema_version());/printf("0.0");/' "$MD/nvrm-info.c"
if cmp -s "$MD/nvrm-info.c" "$L/nvrm-info/nvrm-info.c"; then
	bad "mutant schema-text-source: the edit did not apply"
else
	MUTSRC=$(libsrc "$MD")
	cc -pthread -I"$MD" -I"$MD/include" -I"$T" -I"$L/tool" -I"$L/../cuda-native/fatbin" -std=gnu11 -w -DNVRM_FAULT_INJECT "-DNVRM_INFO_SOURCE=\"$MD/nvrm-info.c\"" -I$OGKM/src/common/sdk/nvidia/inc -I$OGKM/src/common/sdk/nvidia/inc/ctrl -I$OGKM/src/nvidia/arch/nvalloc/unix/include -o "$MD/t" "$T/info_test.c" $MUTSRC "$L/tool/nvrm_tool.c" >"$MD/cc.log" 2>&1
	rc=$?
	if [ $rc -ne 0 ]; then
		bad "mutant schema-text-source: does not compile"
	else
		"$MD/t" default --json >"$MD/out.json"
		"$MD/t" default >"$MD/out.txt"
		python3 -I - "$MD/out.json" "$MD/out.txt" <<'PY'
import json, sys
doc = json.load(open(sys.argv[1]))
line = "schema version " + doc["versions"]["schema"]["string"]
assert line in open(sys.argv[2]).read().splitlines(), line
PY
		rc=$?
		if [ $rc -ne 0 ]; then ok "mutant killed: schema-text-source"; else bad "mutant SURVIVED: schema-text-source"; fi
	fi
fi

OGKM="$OGKM" SYSDIR="$W/no-such-sys" sh "$SRC/tests/libnvrm_test.sh" >"$W/invalid-sysdir.log" 2>&1
rc=$?
expect_rc "an invalid SYSDIR fails the kernel header check" $rc 1
grep -Fq "FAIL kernel header check: $W/no-such-sys is not a FreeBSD sys tree; set SYSDIR=..." "$W/invalid-sysdir.log"
rc=$?
expect_rc "an invalid SYSDIR diagnostic says how to set the sys tree" $rc 0

# The discovery files carry a few helpers of the memory calls (the Capsicum
# limit of a spare, the fake GPU's identity, the RM system call table), so
# their gate counts the discovery tests and the memory tests together.
(cd "$W/cov" && llvm-profdata merge -o core.profdata core.*.profraw mem.*.profraw mon.*.profraw && llvm-profdata merge -o rm.profdata rm.*.profraw rmmem.*.profraw rmmon.*.profraw)
GATED="nvrm.c nvrm_registry.c nvrm_query.c nvrm_family.c nvrm_cap.c nvrm_fake.c nvrm_fake_profile.c nvrm_fake_monitor.c nvrm_fields.c nvrm_json.c nvrm_json_schema.c nvrm_names.c nvrm_monitor.c nvrm_monitor_json.c nvrm_monitor_schema.c"
(cd "$W/cov" && llvm-cov export -object ./core_test -object ./mem_test -object ./monitor_test -instr-profile=core.profdata --summary-only 2>> "$W/cov.err" | covgate $GATED)
rc=$?
expect_rc "core + fake backend: 100% line and branch coverage" $rc 0
(cd "$W/cov" && llvm-cov export -object ./rm_test -object ./rm_mem_test -object ./rm_monitor_test -instr-profile=rm.profdata --summary-only 2>> "$W/cov.err" | covgate nvrm_rm_call.c nvrm_rm_osinfo.c nvrm_rm_open.c nvrm_rm_gpu.c nvrm_rm_prop.c nvrm_rm_chan_class.c nvrm_rm.c nvrm_rm_monitor.c)
rc=$?
expect_rc "RM backend: 100% line and branch coverage by the scripted kernel" $rc 0
# the memory gate counts mem_test alone: channel tests must not hide a gap
(cd "$W/cov" && llvm-profdata merge -o mem.profdata mem.*.profraw && llvm-profdata merge -o rmmem.profdata rmmem.*.profraw)
(cd "$W/cov" && llvm-cov export -object ./mem_test -instr-profile=mem.profdata --summary-only 2>> "$W/cov.err" | covgate nvrm_va.c nvrm_mem_attr.c nvrm_mem_client.c nvrm_mem_va.c nvrm_mem_obj.c nvrm_mem_gmap.c nvrm_mem_cmap.c nvrm_mem_share.c nvrm_owner.c nvrm_fake_mem_ctl.c nvrm_fake_mem_dev.c nvrm_fake_mem_client.c nvrm_fake_mem_va.c nvrm_fake_mem_obj.c nvrm_fake_mem_share.c nvrm_fake_mem_attr.c nvrm_fake_mem_gpu.c)
rc=$?
expect_rc "memory core, VA allocator and fake memory model: 100% line and branch coverage" $rc 0
(cd "$W/cov" && llvm-cov export -object ./rm_mem_test -instr-profile=rmmem.profdata --summary-only 2>> "$W/cov.err" | covgate nvrm_rm_mem_client.c nvrm_rm_mem_va.c nvrm_rm_mem_surface.c nvrm_rm_mem_obj.c nvrm_rm_mem_cpu.c nvrm_rm_mem_share.c nvrm_rm_mem.c nvrm_rm_chan_client.c nvrm_rm_chan_alloc.c nvrm_rm_chan.c)
rc=$?
expect_rc "RM memory backend and RM channel backend: 100% line and branch coverage by the scripted kernel" $rc 0
(cd "$W/cov" && llvm-profdata merge -o chan.profdata chan.*.profraw && llvm-cov export -object ./chan_test -object ./compute_test -instr-profile=chan.profdata --summary-only 2>> "$W/cov.err" | covgate nvrm_chan_state.c nvrm_chan_create.c nvrm_chan_submit.c nvrm_chan.c nvrm_fake_chan.c nvrm_fake_chan_methods.c nvrm_fake_chan_compute.c nvrm_fake_chan_run.c nvrm_compute_check.c nvrm_compute.c nvrm_compute_launch.c nvrm_compute_kernel.c nvrm_cs.c qmd5.c)
rc=$?
expect_rc "channel core, fake GPFIFO (with its compute engine) and the compute launch path: 100% line and branch coverage" $rc 0
# the semaphore gate counts sem_test alone: the other tests must not hide a gap
(cd "$W/cov" && llvm-profdata merge -o sem.profdata sem.*.profraw && llvm-cov export ./sem_test -instr-profile=sem.profdata --summary-only $L/nvrm_sem_pool.c $L/nvrm_sem_slot.c $L/nvrm_sem_wait.c $L/nvrm_event.c $L/nvrm_fake_sem.c | python3 -I "$T/coverage_gate.py" nvrm_sem_pool.c nvrm_sem_slot.c nvrm_sem_wait.c nvrm_event.c nvrm_fake_sem.c)
rc=$?
expect_rc "semaphore core, the OS event and the fake event: 100% line and branch coverage" $rc 0
# gate plant: skipping the release tests must drop the memory core below 100%
(cd "$W/cov" && NVRM_TEST_SKIP=release HOME=$W TMPDIR=$W LLVM_PROFILE_FILE=mskip.profraw ./mem_test >/dev/null 2>&1; llvm-profdata merge -o mskip.profdata mskip.profraw && llvm-cov export -object ./mem_test -instr-profile=mskip.profdata --summary-only 2>> "$W/cov.err" | covgate nvrm_mem_attr.c nvrm_mem_client.c nvrm_mem_va.c nvrm_mem_obj.c nvrm_mem_gmap.c nvrm_mem_cmap.c nvrm_mem_share.c >"$W/mplant.out" 2>&1)
rc=$?
if [ $rc -eq 1 ] && grep -q 'BELOW 100%' "$W/mplant.out"; then ok "coverage gate plant: skipping the release tests fails the memory gate"; else bad "coverage gate plant (memory): not the gate's verdict (rc=$rc)"; fi

# gate plant: a skipped test group must drop coverage and fail the gate
(cd "$W/cov" && NVRM_TEST_SKIP=decorators LLVM_PROFILE_FILE=skip.%m.profraw ./core_test >/dev/null && llvm-profdata merge -o skip.profdata skip.*.profraw && llvm-cov export -object ./core_test -instr-profile=skip.profdata --summary-only 2>> "$W/cov.err" | covgate nvrm_registry.c nvrm_query.c nvrm_family.c nvrm.c >"$W/plant.out" 2>&1)
rc=$?
if [ $rc -eq 1 ] && grep -q 'BELOW 100%' "$W/plant.out"; then ok "coverage gate plant: skipping the decorator tests fails the gate (BELOW 100%)"; else bad "coverage gate plant: not the gate's verdict (rc=$rc): $(cat "$W/plant.out")"; fi

# test runner: a group that matches nothing fails the run (both binaries), and
# an entry that later ones depend on runs whatever is skipped
for t in mem_test core_test; do
	(cd "$W/cov" && NVRM_TEST_ONLY=nosuch HOME=$W TMPDIR=$W ./$t >"$W/only-$t.out" 2>&1)
	rc=$?
	if [ $rc -ne 0 ] && grep -q 'NVRM_TEST_ONLY=nosuch names no group; groups: ' "$W/only-$t.out"; then ok "$t: NVRM_TEST_ONLY with an unknown group fails and lists the groups"; else bad "$t: NVRM_TEST_ONLY=nosuch did not fail with the group list (rc=$rc)"; fi
	(cd "$W/cov" && NVRM_TEST_SKIP=nosuch HOME=$W TMPDIR=$W ./$t >"$W/skip-$t.out" 2>&1)
	rc=$?
	if [ $rc -ne 0 ] && grep -q 'NVRM_TEST_SKIP=nosuch names no group' "$W/skip-$t.out"; then ok "$t: NVRM_TEST_SKIP with an unknown group fails"; else bad "$t: NVRM_TEST_SKIP=nosuch did not fail (rc=$rc)"; fi
done
(cd "$W/cov" && ./core_test >"$W/core-all.out" 2>&1; NVRM_TEST_SKIP=boot ./core_test >"$W/core-skipboot.out" 2>&1)
rc=$?
if [ $rc -eq 0 ] && tail -2 "$W/core-skipboot.out" | head -1 | grep -Eq '^subset run: ([0-9]+) of \1 entries ran$' && [ "$(tail -1 "$W/core-skipboot.out")" = "$(tail -1 "$W/core-all.out")" ]; then ok "core_test: NVRM_TEST_SKIP=boot still runs boot (required) and says how many entries ran"; else bad "core_test: NVRM_TEST_SKIP=boot changed what ran: $(tail -2 "$W/core-skipboot.out")"; fi

