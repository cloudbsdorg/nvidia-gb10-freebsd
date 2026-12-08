#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libcuda_test.sh, part 4 of 14: the native provider against libnvrm
# Sourced by libcuda_test.sh; not a program of its own.
#

# ---- the native provider against libnvrm ------------------------------------
# The native provider is the real GPU: it loads libnvrm and asks it for the
# devices and the memory.  The library is built here, out of tree, and the
# tests run against it: no hardware and no loaded driver are needed, because
# libnvrm has a software GPU of its own.
GB10=${GB10_WORK:-$(CDPATH= cd -- "$HERE/.." && pwd -P)/work}
TAG=$(awk '$1 == "ogkm_tag" { print $2 }' "$SRC/SOURCES")
OGKM=${OGKM:-$GB10/sources/open-gpu-kernel-modules-$TAG}
NVRM_SRC=$SRC/lib/libnvrm
if [ -d "$OGKM/src/common/sdk/nvidia/inc" ]; then
	mkdir -p "$W/nvrm"
	(cd "$NVRM_SRC" && MAKEOBJDIR="$W/nvrm" OGKM="$OGKM" \
	    NVRM_FAKE_FIXTURES="$SRC/tests/libnvrm/fixtures/nvrm_fake_profiles.c" make) \
	    >"$W/build-nvrm.log" 2>&1
	rc=$?
	expect_rc "libnvrm builds for the native provider" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-nvrm.log"
else
	skip "the native provider against libnvrm: the NVIDIA headers are not at $OGKM"
fi
if [ -f "$W/nvrm/libnvrm.so.1" ]; then
	# The devices of the native provider come from libnvrm: the count is
	# the count of the library, not a number of this test.
	env LD_LIBRARY_PATH="$O/lib:$W/nvrm" CUDA_NATIVE_BACKEND=nvrm \
	    NVRM_BACKEND=fake "$API" nvrm >"$W/nvrm-devices.out" 2>&1
	rc=$?
	cat "$W/nvrm-devices.out"
	expect_rc "the native provider reports the devices of libnvrm" "$rc" 0
	# The memory API of the native provider: the same contract, against
	# the software GPU of libnvrm.
	run_case "the memory API against the native provider" env \
	    LD_LIBRARY_PATH="$O/lib:$W/nvrm" CUDA_NATIVE_BACKEND=nvrm \
	    NVRM_BACKEND=fake "$API" memory
	# The tool reports the devices of the native provider as well.
	env LD_LIBRARY_PATH="$O/lib:$W/nvrm" CUDA_NATIVE_BACKEND=nvrm \
	    NVRM_BACKEND=fake "$INFO" >"$W/nvrm-info.txt" 2>&1
	rc=$?
	expect_rc "the tool reports the devices of the native provider" "$rc" 0
	grep -q '^device_count [1-9]' "$W/nvrm-info.txt"
	rc=$?
	expect_rc "the tool reports at least one device of the native provider" \
	    "$rc" 0
else
	skip "the native provider against libnvrm: libnvrm did not build"
fi
# The native provider against the scripted kernel of libnvrm: the kernel
# answers the escapes of the resource manager, so the provider is tested
# against the resource manager and not against hardware.  The test program
# binds the copy of libnvrm it is compiled with, so the scripted kernel is
# the one the provider reaches.
if [ -d "$OGKM/src/common/sdk/nvidia/inc" ]; then
	cc -pthread -I"$SRC/lib/libcuda" -I"$NVRM_SRC" \
	    -I"$NVRM_SRC/include" -I"$SDK" -I"$T" -I"$SRC/tests/libnvrm" \
	    -I"$SRC/lib/cuda-native/fatbin" \
	    -I"$O/lib" -std=gnu11 -Wall -Wextra \
	    -Wno-unused-parameter -Wno-unused-function \
	    -I"$OGKM/src/common/sdk/nvidia/inc" \
	    -I"$OGKM/src/common/sdk/nvidia/inc/ctrl" \
	    -I"$OGKM/src/nvidia/arch/nvalloc/unix/include" \
	    -o "$W/bin/nvrm_scripted_test" "$T/nvrm_scripted_test.c" \
	    $LIBCUDA_SRCS "$NVRM_SRC"/*.c "$NVRM_SRC"/chips/*/*.c "$NVRM_SRC"/platform/*/*.c -lthr \
	    >"$W/build-scripted.log" 2>&1
	rc=$?
	expect_rc "the native provider test against the scripted kernel builds" \
	    "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-scripted.log"
	if [ "$rc" -eq 0 ]; then
		env NVRM_BACKEND=rm "$W/bin/nvrm_scripted_test" \
		    >"$W/scripted.out" 2>&1
		rc=$?
		cat "$W/scripted.out"
		expect_rc "the native provider works against the scripted kernel" \
		    "$rc" 0
	fi
else
	skip "the native provider against the scripted kernel: the NVIDIA headers are not at $OGKM"
fi
run_case "the backend name follows the calling process environment" env \
    CUDA_NATIVE_BACKEND=fake "$API" backend-name
run_case "unknown provider fails cuInit and later device calls" env \
    CUDA_NATIVE_BACKEND=not-a-provider "$API" bad-backend
run_case "unknown fake profile fails cuInit and later device calls" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=not-a-profile "$API" bad-profile
run_case "an empty fake profile fails cuInit permanently" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE= "$API" bad-profile
run_case "attribute failures preserve every probed output" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_UNSUPPORTED_COOPERATIVE=1 \
    "$API" attribute-error

run_case "visibility defaults to physical order" env CUDA_NATIVE_BACKEND=fake \
    CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 "$API" order \
    "cuda-native fake GB206" "cuda-native fake GB10"
run_case "visibility filters and reorders indices" env CUDA_NATIVE_BACKEND=fake \
    CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 CUDA_VISIBLE_DEVICES=1,0 "$API" order \
    "cuda-native fake GB10" "cuda-native fake GB206"
run_case "visibility truncates at an invalid positive index" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 CUDA_VISIBLE_DEVICES=0,999,1 \
    "$API" order "cuda-native fake GB206"
run_case "visibility stops at a repeated physical device" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_VISIBLE_DEVICES=0,0,1 "$API" order "cuda-native fake GB206"
run_case "visibility truncates at a negative index" env CUDA_NATIVE_BACKEND=fake \
    CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 CUDA_VISIBLE_DEVICES=0,-1,1 "$API" order \
    "cuda-native fake GB206"
run_case "an empty visibility string hides every device" env CUDA_NATIVE_BACKEND=fake \
    CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 CUDA_VISIBLE_DEVICES= "$API" order
run_case "full GPU UUIDs filter and reorder" env CUDA_NATIVE_BACKEND=fake \
    CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_VISIBLE_DEVICES=GPU-cb14a000-0000-4000-8000-000000000002,GPU-cb14a000-0000-4000-8000-000000000001 \
    "$API" uuid-order cb14a000-0000-4000-8000-000000000002 \
    cb14a000-0000-4000-8000-000000000001
run_case "an unambiguous abbreviated GPU UUID selects its device" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206 \
    CUDA_VISIBLE_DEVICES=GPU-cb14a000 \
    "$API" uuid-order cb14a000-0000-4000-8000-000000000001
run_case "an uppercase abbreviated GPU UUID selects its device" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206 \
    CUDA_VISIBLE_DEVICES=GPU-CB14A000 \
    "$API" uuid-order cb14a000-0000-4000-8000-000000000001
run_case "an ambiguous UUID prefix hides all following entries" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 CUDA_VISIBLE_DEVICES=GPU-cb,0 \
    "$API" order
run_case "a UUID provider failure aborts initialization permanently" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_NATIVE_FAKE_UUID_ERROR=1 CUDA_VISIBLE_DEVICES=GPU-cb14a000 \
    "$API" uuid-error
# The library tells the caller why the initialization failed: the reason is
# one of the named values, and a caller does not have to guess it from the
# error code.
env CUDA_NATIVE_BACKEND=not-a-provider "$API" init-reason \
    >"$W/reason-unknown.out" 2>&1
rc=$?
expect_rc "the reason query runs after a failed initialization" "$rc" 0
grep -q '^reason unknown-provider$' "$W/reason-unknown.out"
rc=$?
expect_rc "the library names an unknown provider as the reason" "$rc" 0
env CUDA_NATIVE_BACKEND=nvrm "$API" init-reason >"$W/reason-nvrm.out" 2>&1
rc=$?
expect_rc "the reason query runs for an unsupported provider" "$rc" 0
grep -q '^reason provider-unsupported$' "$W/reason-nvrm.out"
rc=$?
expect_rc "the library names an unsupported provider as the reason" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 "$API" \
    init-reason >"$W/reason-ok.out" 2>&1
rc=$?
expect_rc "the reason query runs after a successful initialization" "$rc" 0
grep -q '^reason ok$' "$W/reason-ok.out"
rc=$?
expect_rc "the library reports no reason for a successful initialization" "$rc" 0
# Before any initialization is attempted the reason is its own state, and it
# is not the state of a successful initialization.
"$API" preinit-reason >"$W/reason-preinit.out" 2>&1
rc=$?
expect_rc "the reason query runs before any initialization" "$rc" 0
grep -q '^reason not-attempted$' "$W/reason-preinit.out"
rc=$?
expect_rc "the library says that no initialization was attempted yet" "$rc" 0
profiles64=$(python3 -I -c 'print(",".join(["gb206"] * 64))')
profiles65=$(python3 -I -c 'print(",".join(["gb206"] * 65))')
visibility64=$(python3 -I -c 'print(",".join(str(i) for i in range(64)))')
visibility65=$(python3 -I -c 'print(",".join(str(i) for i in range(65)))')
run_case "visibility accepts exactly 64 distinct entries" env CUDA_NATIVE_BACKEND=fake \
    CUDA_NATIVE_FAKE_PROFILE="$profiles64" CUDA_VISIBLE_DEVICES="$visibility64" \
    "$API" visibility-cap
run_case "visibility stops at an invalid entry after 64 distinct devices" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profiles64" \
    CUDA_VISIBLE_DEVICES="$visibility65" "$API" visibility-cap
run_case "a 65th valid visible device exceeds the library device limit" env \
    CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profiles65" \
    CUDA_VISIBLE_DEVICES="$visibility65" "$API" bad-visibility
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profiles65" \
    CUDA_VISIBLE_DEVICES="$visibility65" "$INFO" >"$W/overflow.txt" \
    2>"$W/overflow.err"
rc=$?
expect_rc "a visibility list beyond the device limit returns 1" "$rc" 1
grep -q "^cuda-native-info: $library_synthetic provider: CUDA_ERROR_INVALID_VALUE:" \
    "$W/overflow.err"
rc=$?
expect_rc "the overflow diagnostic names the invalid value error" "$rc" 0
grep -q '64' "$W/overflow.err" && grep -q 'CUDA_VISIBLE_DEVICES' "$W/overflow.err"
rc=$?
expect_rc "the overflow diagnostic names the device limit and the filter" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profiles65" \
    "$INFO" >"$W/overflow-unfiltered.txt" 2>"$W/overflow-unfiltered.err"
rc=$?
expect_rc "more devices than the limit return 1 without a visibility filter" "$rc" 1
grep -q '64' "$W/overflow-unfiltered.err" &&
    grep -q 'CUDA_VISIBLE_DEVICES' "$W/overflow-unfiltered.err"
rc=$?
expect_rc "the unfiltered overflow diagnostic names the device limit and the filter" "$rc" 0
# The library says why the initialization failed, and the device-limit hint
# is printed for that reason only.
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profiles65" \
    CUDA_VISIBLE_DEVICES="$visibility65" "$API" init-reason \
    >"$W/reason-limit.out" 2>&1
rc=$?
expect_rc "the reason query runs for the device limit" "$rc" 0
grep -q '^reason device-limit$' "$W/reason-limit.out"
rc=$?
expect_rc "the library names the device limit as the reason" "$rc" 0
# A failure that is not the overflow gets no device-limit hint: a provider
# list longer than the registry holds fails with an invalid value too.
profiles129=$over_limit_profiles
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profiles129" "$INFO" \
    >"$W/provider-limit.txt" 2>"$W/provider-limit.err"
rc=$?
expect_rc "a provider list beyond the registry returns 1" "$rc" 1
if grep -q 'at most 64 devices' "$W/provider-limit.err"; then
	bad "a failure that is not the device limit prints no device-limit hint"
else
	ok "a failure that is not the device limit prints no device-limit hint"
fi
# The capacity failure of the provider has its own reason and says what to
# do next: the bound of the registry and the setting that can lower the
# count of the provider.  The visibility filter cannot lower it: the
# registry refuses the count of the provider before the filter is applied,
# so the diagnostic must not advertise the filter as the remedy.
grep -q '128' "$W/provider-limit.err" &&
    grep -q 'CUDA_NATIVE_FAKE_PROFILE' "$W/provider-limit.err"
rc=$?
expect_rc "the provider capacity diagnostic names the bound and the remedy" "$rc" 0
if grep -q 'CUDA_VISIBLE_DEVICES' "$W/provider-limit.err"; then
	bad "the provider capacity diagnostic does not advertise the visibility filter"
else
	ok "the provider capacity diagnostic does not advertise the visibility filter"
fi
# The filter does not change the failure either: the count of the provider
# is refused before the filter is read, so the same reason is reported.
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profiles129" \
    CUDA_VISIBLE_DEVICES=0 "$INFO" >"$W/provider-limit-filtered.txt" \
    2>"$W/provider-limit-filtered.err"
rc=$?
expect_rc "a provider list beyond the registry fails with a filter too" "$rc" 1
grep -q 'CUDA_NATIVE_FAKE_PROFILE' "$W/provider-limit-filtered.err" &&
    ! grep -q 'CUDA_VISIBLE_DEVICES' "$W/provider-limit-filtered.err"
rc=$?
expect_rc "the filtered provider capacity diagnostic names the setting that fixes it" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profiles129" "$API" \
    init-reason >"$W/reason-provider.out" 2>&1
rc=$?
expect_rc "the reason query runs for a failing provider" "$rc" 0
grep -q '^reason provider-device-limit$' "$W/reason-provider.out"
rc=$?
expect_rc "the library names the provider device limit as the reason" "$rc" 0
# The provider that is in use is the one the registry selected, and the
# library answers with it: the advice is about that provider and not about
# the name the environment held.
grep -q "^provider-in-use $library_synthetic$" "$W/reason-provider.out"
rc=$?
expect_rc "the library names the provider that is in use" "$rc" 0
# With the environment naming no provider, the provider in use is the
# provider the library selects by itself.
env -u CUDA_NATIVE_BACKEND "$API" init-reason >"$W/reason-default.out" 2>&1
rc=$?
expect_rc "the reason query runs with the default provider" "$rc" 0
grep -q "^provider-in-use $library_default_backend$" "$W/reason-default.out"
rc=$?
expect_rc "the provider in use without an environment name is the default one" \
    "$rc" 0
# The advice for a provider that takes no profile names a step that can be
# taken: no setting of this library changes the count of such a provider, so
# the advice says so instead of naming a setting that does not exist.  The
# provider of the mutant reports more devices than the registry holds and
# takes no profile, and the advice of the production code is the one that
# is read.  The mutant is derived from the source of the library: the helper
# replaces the body of the enumeration of the native provider, so the test
# holds no copy of the production text.
mkdir -p "$W/bodies"
MP=$W/native-limit-mutant
mkdir -p "$MP"
libcuda_copy "$MP/" && cp "$L"/*.h "$MP/"
cat >"$W/bodies/native-limit.body" <<'EOF'
	if (count == NULL)
		return (CUDA_ERROR_INVALID_VALUE);
	*count = CUDA_NATIVE_MAX_PHYSICAL_DEVICES + 1;
	return (CUDA_SUCCESS);
EOF
python3 -I "$T/mutants.py" function-body "$MP/cuda_nvrm_device.c" cuda_nvrm_provider_enumerate \
    "$W/bodies/native-limit.body"
rc=$?
expect_rc "the native provider over the registry mutant changed the library" \
    "$rc" 0
if [ "$rc" -eq 0 ]; then
	(
	    cc $CFLAGS -fPIC -shared -Wl,-Bsymbolic-functions \
		-Wl,--version-script="$L/Version.map" -I"$O/lib" -I"$MP" -I"$SDK" \
		"$MP"/*.c -lthr -o "$MP/libcuda.so.1" &&
	    ln -s libcuda.so.1 "$MP/libcuda.so" &&
	    cc $CFLAGS -I"$O/info" -I"$L" -I"$SDK" \
		$INFO_SRCS -L"$MP" -lcuda -lthr -o "$MP/cuda-native-info"
	) >"$MP/build.log" 2>&1
	rc=$?
	expect_rc "the native provider over the registry library and tool build" \
	    "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$MP/build.log"
fi
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND="$library_native" LD_LIBRARY_PATH="$MP" \
	    "$MP/cuda-native-info" >"$MP/output.txt" 2>"$MP/error.txt"
	rc=$?
	expect_rc "a provider over the limit of the registry fails" "$rc" 1
	grep -q "the $library_native provider reports more devices" \
	    "$MP/error.txt" &&
	    grep -q 'no setting of this library changes that count' \
	    "$MP/error.txt"
	rc=$?
	expect_rc "the advice names the provider in use and the step that can be taken" \
	    "$rc" 0
	if grep -q 'CUDA_NATIVE_FAKE_PROFILE' "$MP/error.txt" ||
	    grep -q 'CUDA_VISIBLE_DEVICES' "$MP/error.txt"; then
		bad "the advice of a provider over the limit names no setting of this library"
		sed -n '1,10p' "$MP/error.txt"
	else
		ok "the advice of a provider over the limit names no setting of this library"
	fi
fi
# The advice keys on the provider that is in use.  The mutant answers the
# question with the default provider name instead of the provider the
# registry selected: with the fake provider in use the advice would name
# the default provider and would not name the setting that lowers the count
# of the fake provider.  The case fails when the mutant is not caught, and
# the evidence is the advice of the mutant with the status of the run.  The
# mutant is derived from the source of the library: the helper replaces the
# body of the function that answers the question, so the test holds no copy
# of the production text.
MU=$W/provider-in-use-mutant
mkdir -p "$MU"
libcuda_copy "$MU/" && cp "$L"/*.h "$MU/"
cat >"$W/bodies/provider-in-use.body" <<'EOF'
	return (cudaNativeDefaultBackend());
EOF
python3 -I "$T/mutants.py" function-body "$MU/cuda_registry_provider.c" \
    cudaNativeProviderInUse "$W/bodies/provider-in-use.body"
rc=$?
expect_rc "the provider in use mutant changed the library" "$rc" 0
if [ "$rc" -eq 0 ]; then
	(
	    cc $CFLAGS -fPIC -shared -Wl,-Bsymbolic-functions \
		-Wl,--version-script="$L/Version.map" -I"$O/lib" -I"$MU" -I"$SDK" \
		"$MU"/*.c -lthr -o "$MU/libcuda.so.1" &&
	    ln -s libcuda.so.1 "$MU/libcuda.so" &&
	    cc $CFLAGS -I"$O/info" -I"$L" -I"$SDK" \
		$INFO_SRCS -L"$MU" -lcuda -lthr -o "$MU/cuda-native-info"
	) >"$MU/build.log" 2>&1
	rc=$?
	expect_rc "the provider in use mutant library and tool build" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$MU/build.log"
fi
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND="$library_synthetic" \
	    CUDA_NATIVE_FAKE_PROFILE="$profiles129" LD_LIBRARY_PATH="$MU" \
	    "$MU/cuda-native-info" >"$MU/provider.out" 2>"$MU/provider.err"
	rc=$?
	expect_rc "the mutant that names the wrong provider fails" "$rc" 1
	if grep -q 'CUDA_NATIVE_FAKE_PROFILE' "$MU/provider.err"; then
		bad "the advice keys on the provider that is in use"
		sed -n '1,10p' "$MU/provider.err"
	elif grep -q "the $library_default_backend provider reports more devices" \
	    "$MU/provider.err"; then
		ok "the advice keys on the provider that is in use"
		sed -n '1,10p' "$MU/provider.err"
	else
		bad "the advice keys on the provider that is in use: the mutant said nothing"
		sed -n '1,10p' "$MU/provider.err"
	fi
fi
# The derivation of a mutant survives a refactor of the source: a rename of
# a private name changes no behavior, and the mutant is derived from the
# renamed source and is still caught.  A test that holds a copy of the
# production text fails this case on a rename that changes nothing.
RN=$W/renamed-registry
mkdir -p "$RN"
libcuda_copy "$RN/" && cp "$L"/*.h "$RN/"
python3 -I "$T/mutants.py" rename-member "$RN/cuda_registry_internal.h" registry \
    provider selected "$RN/cuda_registry_device.c"
rc=$?
expect_rc "the renamed registry changed the library" "$rc" 0
if [ "$rc" -eq 0 ]; then
	cc $CFLAGS -pthread -I"$W" -I"$O/lib" -I"$RN" -I"$SDK" -I"$T" \
	    "$T"/api_test*.c "$T/t_counters.c" "$RN"/*.c -lthr -o "$RN/api_test" \
	    >"$RN/build.log" 2>&1
	rc=$?
	expect_rc "the renamed registry builds" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$RN/build.log"
fi
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND="$library_synthetic" \
	    CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 "$RN/api_test" init-reason \
	    >"$RN/reason.out" 2>&1
	rc=$?
	expect_rc "the renamed registry answers the provider in use" "$rc" 0
	grep -q "^provider-in-use $library_synthetic$" "$RN/reason.out"
	rc=$?
	expect_rc "the rename of a private name changes no behavior" "$rc" 0
fi
# The mutant is derived from the renamed source, and the case above is
# still the one that catches it.
python3 -I "$T/mutants.py" function-body "$RN/cuda_registry_provider.c" \
    cudaNativeProviderInUse "$W/bodies/provider-in-use.body"
rc=$?
expect_rc "the mutant is derived from a source that was renamed" "$rc" 0
if [ "$rc" -eq 0 ]; then
	(
	    cc $CFLAGS -fPIC -shared -Wl,-Bsymbolic-functions \
		-Wl,--version-script="$L/Version.map" -I"$O/lib" -I"$RN" -I"$SDK" \
		"$RN"/*.c -lthr -o "$RN/libcuda.so.1" &&
	    ln -s libcuda.so.1 "$RN/libcuda.so" &&
	    cc $CFLAGS -I"$O/info" -I"$L" -I"$SDK" \
		$INFO_SRCS -L"$RN" -lcuda -lthr -o "$RN/cuda-native-info"
	) >"$RN/build-mutant.log" 2>&1
	rc=$?
	expect_rc "the renamed registry with the mutant builds" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$RN/build-mutant.log"
fi
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND="$library_synthetic" \
	    CUDA_NATIVE_FAKE_PROFILE="$profiles129" LD_LIBRARY_PATH="$RN" \
	    "$RN/cuda-native-info" >"$RN/provider.out" 2>"$RN/provider.err"
	rc=$?
	expect_rc "the mutant of the renamed registry fails" "$rc" 1
	if grep -q 'CUDA_NATIVE_FAKE_PROFILE' "$RN/provider.err"; then
		bad "the advice keys on the provider that is in use after a rename"
		sed -n '1,10p' "$RN/provider.err"
	else
		ok "the advice keys on the provider that is in use after a rename"
	fi
fi
# The registry refuses a selection that names more devices than it holds,
# and it names the reason of the refusal.  The case asks the library
# itself, not the tool.
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$over_limit_profiles" \
    "$API" limit-refusal >"$W/limit-refusal.out" 2>&1
rc=$?
expect_rc "the registry refuses a selection over the limit" "$rc" 0
cat "$W/limit-refusal.out"
grep -q '^reason provider-device-limit$' "$W/limit-refusal.out"
rc=$?
expect_rc "the refusal names the reason of the provider limit" "$rc" 0
# The case has teeth: a registry that accepts the count of the provider
# over the limit is caught by it.  The mutant removes the refusal, so the
# selection over the limit is accepted.  The mutant is derived from the
# source of the library: the helper replaces the condition of the refusal,
# so the test holds no copy of the production text.
RL=$W/limit-mutant
mkdir -p "$RL"
libcuda_copy "$RL/" && cp "$L"/*.h "$RL/"
python3 -I "$T/mutants.py" if-condition "$RL/cuda_registry_device.c" \
    registry_initialize_once CUDA_NATIVE_MAX_PHYSICAL_DEVICES "0"
rc=$?
expect_rc "the registry without the refusal mutant changed the library" "$rc" 0
if [ "$rc" -eq 0 ]; then
	cc $CFLAGS -pthread -I"$W" -I"$O/lib" -I"$RL" -I"$SDK" -I"$T" \
	    "$T"/api_test*.c "$T/t_counters.c" "$RL"/*.c -lthr -o "$RL/api_test" \
	    >"$RL/build.log" 2>&1
	rc=$?
	expect_rc "the library without the refusal builds" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,40p' "$RL/build.log"
	if [ "$rc" -eq 0 ]; then
		env CUDA_NATIVE_BACKEND=fake \
		    CUDA_NATIVE_FAKE_PROFILE="$over_limit_profiles" \
		    "$RL/api_test" limit-refusal >"$RL/refusal.out" 2>&1
		rc=$?
		if [ "$rc" -ne 0 ]; then
			ok "the case of the refusal catches a registry that accepts the count"
			sed -n '1,20p' "$RL/refusal.out"
		else
			bad "the case of the refusal catches a registry that accepts the count"
			sed -n '1,20p' "$RL/refusal.out"
		fi
	fi
fi
# A visibility entry that names no device ends the list; it is not a count
# overflow and gets no device-limit hint.
for bad in not-an-index 999 0,0; do
	env CUDA_NATIVE_BACKEND=fake CUDA_VISIBLE_DEVICES="$bad" "$INFO" \
	    >"$W/bad-visibility.out" 2>"$W/bad-visibility.err"
	rc=$?
	expect_rc "a bad visibility entry stops the list instead of failing: $bad" \
	    "$rc" 0
	if grep -q 'at most 64 devices' "$W/bad-visibility.err"; then
		bad "a bad visibility entry prints no device-limit hint: $bad"
	else
		ok "a bad visibility entry prints no device-limit hint: $bad"
	fi
done
# The limit counts the selected devices: 65 provider devices and a filter
# that selects one are a valid report.
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE="$profiles65" \
    CUDA_VISIBLE_DEVICES=0 "$INFO" --json >"$W/filtered-limit.json" \
    2>"$W/filtered-limit.err"
rc=$?
expect_rc "65 provider devices with a one-device filter succeed" "$rc" 0
python3 -I - "$W/filtered-limit.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["device_count"] == 1, d["device_count"]
assert len(d["devices"]) == 1, d["devices"]
PY
rc=$?
expect_rc "the filtered report shows the one selected device" "$rc" 0

