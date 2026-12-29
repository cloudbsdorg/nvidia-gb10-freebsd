#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
#
# libnvidia_ml_test.sh - libnvidia-ml and nvml.h.  The library is
# built with its Makefile; a stand-in libnvrm (tests/libnvidia-ml/fake_nvrm.c)
# answers for two devices, and tests/libnvidia-ml/nvml_test.c opens the library
# the way ggml-cuda does (dlopen and dlsym), so what the test sees is what a
# program that does not link it sees.  Modes: two devices (every call, the
# refusals, the counting of nvmlInit_v2 and nvmlShutdown), no driver, no GPU,
# no libnvrm, and the exports (the calls of nvml.h and nothing else).  The
# header is compiled as C and as C++, and its enum numbers are the ones of the
# public reference.  No GPU and no driver are needed.
#
# Every check prints ok or FAIL.  Exit status: the number of failures (at most
# 76), 99 when the setup failed.
# Run: sh tests/libnvidia_ml_test.sh     Env: TMPDIR (scratch)

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
T=$HERE/libnvidia-ml
SDKINC=$REPO/lib/cuda-native/sdk/include
SCRATCH=${TMPDIR:-$REPO/tmp}
mkdir -p "$SCRATCH" || { echo "setup: cannot create $SCRATCH" >&2; exit 99; }
W=$(mktemp -d "$SCRATCH/libnvidia-ml-test.XXXXXXXX") || exit 99
trap 'rm -rf "$W"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

PASS=0
FAIL=0
ok() { PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}
finish() {
	printf '%d passed, %d failed\n' "$PASS" "$FAIL"
	[ "$FAIL" -le 76 ] || FAIL=76
	exit "$FAIL"
}

# ---- the library, built with its Makefile --------------------------------
mkdir "$W/obj" || exit 99
(cd "$REPO/lib/libnvidia-ml" && MAKEOBJDIR="$W/obj" make) >"$W/make.log" 2>&1
rc=$?
expect_rc "libnvidia-ml builds with its Makefile (-Wall -Wextra -Werror)" $rc 0
[ -f "$W/obj/libnvidia-ml.so.1" ] || { sed -n 1,20p "$W/make.log"; finish; }
cc -shared -fPIC -fuse-ld=lld -std=gnu11 -Wall -Wextra -Werror \
    -I"$REPO/lib/libnvrm/include" -o "$W/libfakenvrm.so.1" "$T/fake_nvrm.c" >"$W/fake.log" 2>&1
expect_rc "the stand-in libnvrm builds" $? 0
cc -std=gnu11 -Wall -Wextra -Werror -fuse-ld=lld -I"$SDKINC" -o "$W/nvml_test" "$T/nvml_test.c" "$T/nvml_monitor_test.c" >"$W/test.log" 2>&1
expect_rc "the test program builds" $? 0
[ -x "$W/nvml_test" ] && [ -f "$W/libfakenvrm.so.1" ] || { sed -n 1,20p "$W/fake.log" "$W/test.log"; finish; }

# ---- the modes --------------------------------------------------------------
LD_LIBRARY_PATH=$W/obj
export LD_LIBRARY_PATH
# run_mode NAME MODE [VAR=VALUE...]: one run; every line must be ok.
run_mode() {
	_name=$1 _mode=$2
	shift 2
	env CUDA_NATIVE_NVRM_LIBRARY="$W/libfakenvrm.so.1" "$@" "$W/nvml_test" "$_mode" >"$W/$_mode.out" 2>&1
	_rc=$?
	_ok=$(grep -c '^ok ' "$W/$_mode.out")
	if [ $_rc -eq 0 ] && [ "$_ok" -gt 0 ] && ! grep -q '^FAIL ' "$W/$_mode.out"; then
		ok "$_name ($_ok checks)"
	else
		bad "$_name (exit $_rc, $_ok ok)"
		grep '^FAIL ' "$W/$_mode.out" | sed -n 1,20p
	fi
}
run_mode "two devices: every call, the refusals and the counting" devices
run_mode "the unversioned aliases share the v2 behavior" aliases
run_mode "all 17 names btop loads and monitor return codes" btop
run_mode "a monitor that reports power, temperature and clocks" reported FAKE_NVRM_MONITOR_FULL=1
run_mode "a monitor that fails" monitorfail FAKE_NVRM_MONITOR_FAIL=1
run_mode "a monitor that is refused says NO_PERMISSION" monitordenied FAKE_NVRM_MONITOR_DENIED=1
run_mode "a monitor that lost the GPU says GPU_IS_LOST" monitorlost FAKE_NVRM_MONITOR_LOST=1
run_mode "a utilization past 100 percent is UNKNOWN" monitormalformed FAKE_NVRM_MONITOR_MALFORMED=1
run_mode "a handle that cannot be read is an error, not a fault" badhandle
run_mode "a monitor with nothing to give says NOT_SUPPORTED" monitornotsup FAKE_NVRM_MONITOR_NOTSUP=1
run_mode "a performance state past P15 is UNKNOWN" pstatebig FAKE_NVRM_PSTATE_BIG=1
run_mode "the exports are the calls of nvml.h and nothing else" exports
run_mode "no driver: nvmlInit_v2 says DRIVER_NOT_LOADED" nodriver FAKE_NVRM_FAIL=1
run_mode "no GPU: nvmlInit_v2 succeeds with a count of 0" empty FAKE_NVRM_EMPTY=1
run_mode "no libnvrm: nvmlInit_v2 says DRIVER_NOT_LOADED" nolib CUDA_NATIVE_NVRM_LIBRARY="$W/absent/libnvrm.so.1"
run_mode "NO_GPUS: nvmlInitWithFlags starts with no libnvrm and a count of 0" nogpus CUDA_NATIVE_NVRM_LIBRARY="$W/absent/libnvrm.so.1"

# ---- the header: C, C++, and the numbers of the public reference -----------
printf '#include <nvml.h>\nint main(void) { nvmlDevice_t d = 0; (void)d; return NVML_BRAND_GEFORCE_RTX - 15 + NVML_ERROR_UNKNOWN - 999; }\n' >"$W/h.c"
cc -std=gnu11 -Wall -Wextra -Werror -I"$SDKINC" -fsyntax-only "$W/h.c" >"$W/hc.log" 2>&1
expect_rc "nvml.h compiles as C with -Wall -Wextra -Werror" $? 0
cp "$W/h.c" "$W/h.cc"
c++ -std=c++17 -Wall -Wextra -Werror -I"$SDKINC" -fsyntax-only "$W/h.cc" >"$W/hcc.log" 2>&1
expect_rc "nvml.h compiles as C++ with -Wall -Wextra -Werror" $? 0
cat >"$W/n.c" <<'EOC'
#include <nvml.h>
_Static_assert(NVML_SUCCESS == 0 && NVML_ERROR_UNINITIALIZED == 1 && NVML_ERROR_INVALID_ARGUMENT == 2 &&
    NVML_ERROR_NOT_FOUND == 6 && NVML_ERROR_INSUFFICIENT_SIZE == 7 && NVML_ERROR_DRIVER_NOT_LOADED == 9 &&
    NVML_ERROR_LIB_RM_VERSION_MISMATCH == 18 && NVML_ERROR_UNKNOWN == 999, "return codes");
_Static_assert(NVML_BRAND_UNKNOWN == 0 && NVML_BRAND_QUADRO == 1 && NVML_BRAND_TESLA == 2 &&
    NVML_BRAND_GEFORCE == 5 && NVML_BRAND_TITAN == 6 && NVML_BRAND_QUADRO_RTX == 12 &&
    NVML_BRAND_NVIDIA_RTX == 13 && NVML_BRAND_NVIDIA == 14 && NVML_BRAND_GEFORCE_RTX == 15 &&
    NVML_BRAND_TITAN_RTX == 16, "brands");
static void *unversioned[] = { (void *)nvmlInit, (void *)nvmlDeviceGetCount, (void *)nvmlDeviceGetHandleByIndex,
    (void *)nvmlDeviceGetHandleByPciBusId };
int main(void) { return unversioned[0] == 0; }
EOC
cc -std=gnu11 -Wall -Wextra -Werror -I"$SDKINC" -fsyntax-only "$W/n.c" >"$W/n.log" 2>&1
expect_rc "the return codes and brands have the numbers of the public reference, and the unversioned names map to the _v2 calls" $? 0
cat >"$W/ggml.cc" <<'EOC'
// The use ggml-cuda makes of nvml.h: decltype of the address of each call.
#include <nvml.h>
static auto init = &nvmlInit_v2;
static auto shutdown = &nvmlShutdown;
static auto get_device = &nvmlDeviceGetHandleByPciBusId_v2;
static auto get_brand = &nvmlDeviceGetBrand;
int main() { nvmlDevice_t d = nullptr; nvmlBrandType_t b = NVML_BRAND_UNKNOWN; return (init != nullptr) + (shutdown != nullptr) + (get_device != nullptr) + (get_brand != nullptr) + (d != nullptr) + (b != NVML_BRAND_UNKNOWN) == 4 ? 0 : 1; }
EOC
c++ -std=c++17 -Wall -Wextra -Werror -I"$SDKINC" -fsyntax-only "$W/ggml.cc" >"$W/ggml.log" 2>&1
expect_rc "the four calls ggml-cuda takes the address of are declared" $? 0

# ---- the size budget and the provenance ---------------------------------------
for f in "$SDKINC/nvml.h" "$REPO"/lib/libnvidia-ml/*.c "$REPO"/lib/libnvidia-ml/*.h \
    "$REPO/lib/libnvidia-ml/Makefile" "$REPO/lib/libnvidia-ml/Version.map" \
    "$REPO/lib/libnvidia-ml/man/libnvidia-ml.3" "$T"/*.c "$T"/*.h "$HERE/libnvidia_ml_test.sh"; do
	[ -f "$f" ] || { bad "$f exists"; continue; }
	grep -q 'Copyright (c) 2026 REVYTECH, Inc\.' "$f" && grep -q 'SPDX-License-Identifier: BSD-2-Clause' "$f" &&
	    ! grep -Eiq 'nvidia[[:space:]]+corp' "$f"
	expect_rc "$(basename "$f") carries the REVYTECH header" $? 0
	case $f in
	*.h) limit=400 ;;
	*) limit=500 ;;
	esac
	n=$(wc -l <"$f")
	[ "$n" -le "$limit" ]
	expect_rc "$(basename "$f") has $n lines (at most $limit)" $? 0
done
mandoc -T lint -W warning "$REPO/lib/libnvidia-ml/man/libnvidia-ml.3" >"$W/mandoc.out" 2>&1
rc=$?
[ $rc -eq 0 ] && [ ! -s "$W/mandoc.out" ]
expect_rc "libnvidia-ml(3) is mandoc -T lint -W warning clean" $? 0
for name in nvmlInit_v2 nvmlInitWithFlags nvmlShutdown nvmlErrorString nvmlSystemGetDriverVersion \
    nvmlSystemGetNVMLVersion nvmlDeviceGetCount_v2 nvmlDeviceGetHandleByIndex_v2 \
    nvmlDeviceGetHandleByPciBusId_v2 nvmlDeviceGetName nvmlDeviceGetBrand \
    nvmlInit nvmlDeviceGetCount nvmlDeviceGetHandleByIndex nvmlDeviceGetUtilizationRates \
    nvmlDeviceGetMemoryInfo nvmlDeviceGetPowerState nvmlDeviceGetEncoderUtilization \
    nvmlDeviceGetDecoderUtilization nvmlDeviceGetPowerUsage nvmlDeviceGetPowerManagementLimit \
    nvmlDeviceGetTemperature nvmlDeviceGetClockInfo nvmlDeviceGetTemperatureThreshold \
    nvmlDeviceGetPcieThroughput; do
	grep -Fq "Fn $name " "$REPO/lib/libnvidia-ml/man/libnvidia-ml.3" &&
	    grep -Fq "$name;" "$REPO/lib/libnvidia-ml/Version.map" && grep -Fq "$name(" "$SDKINC/nvml.h"
	expect_rc "$name is in the manual, the version map and the header" $? 0
done
finish
