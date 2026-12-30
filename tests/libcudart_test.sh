#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# Native CUDA C1.5: the runtime in lib/libcudart on the fake
# backend of libcuda.  Build and test a FRESH COPY OF THE INDEX, never the
# working tree.  Stage every new file and every edit before running.
# TMPDIR must name an existing scratch directory; never use the system /tmp.
#
# Speed.  The objects of the library are made once for each set of flags and
# shared by every test program and every mutant (cc_cache.sh), and units that do
# not depend on each other run beside each other as jobs (par_frame.sh); their
# output is printed in the order of a run one after the other.  LIBCUDART_TEST_JOBS is how many
# run at the same time (default 8; never more than the CPUs, and fewer when the
# load of the machine is near 32).

PATH=/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/bin
LC_ALL=C
export PATH LC_ALL

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
case $TMPDIR in
/*) ;;
*) echo "libcudart_test: TMPDIR must be absolute" >&2; exit 99 ;;
esac
W=$(mktemp -d "$TMPDIR/libcudart-test.XXXXXXXX") || exit 99
JOB_ORDER=
JOBTAG=
trap 'jobs_kill; rm -rf "$W"' EXIT INT TERM
unset CUDA_NATIVE_BACKEND CUDA_NATIVE_FAKE_PROFILE CUDA_VISIBLE_DEVICES
unset CUDA_NATIVE_FAKE_ENUM_DELAY_MS CUDA_NATIVE_FAKE_UUID_ERROR
unset CUDA_NATIVE_FAKE_UNSUPPORTED_COOPERATIVE

PASS=0
FAIL=0
SKIP=0
jobs_flush_main() { :; }	# until the jobs are set up (par_frame.sh)
# What the jobs of the lines before printed comes first: a line of the main
# program prints what is ready (see job_drain).
ok() { jobs_flush_main; PASS=$((PASS + 1)); printf 'ok   %s\n' "$1"; }
bad() { jobs_flush_main; FAIL=$((FAIL + 1)); printf 'FAIL %s\n' "$1"; }
skip() { jobs_flush_main; SKIP=$((SKIP + 1)); printf 'skip %s\n' "$1"; }
expect_rc() {
	if [ "$2" -eq "$3" ]; then ok "$1"; else bad "$1 (rc=$2, want $3)"; fi
}
run_case() {	# run_case NAME COMMAND [ARG ...]; retain output in the transcript
	_name=$1
	shift
	"$@" >"$W/case.out.$JOBTAG" 2>&1
	_rc=$?
	cat "$W/case.out.$JOBTAG"
	expect_rc "$_name" "$_rc" 0
}
map_exports() {	# map_exports VERSION_MAP; one exported symbol per line
	awk '/^CUDART_1\.0 \{/{inside=1;next} /^\};/{inside=0}
	    inside && $1 ~ /^[A-Za-z_][A-Za-z0-9_]*;$/ { sub(/;$/, "", $1); print $1 }' "$1"
}

# ---- fresh copy and base toolchain ---------------------------------------
SRC=$W/src
mkdir -p "$SRC"
git -C "$REPO" checkout-index -a --prefix="$SRC/" >"$W/checkout.log" 2>&1
rc=$?
expect_rc "fresh copy of the staged tree" "$rc" 0
[ -f "$SRC/lib/libcudart/cudart_device.c" ] && [ -f "$SRC/tests/libcudart/api_test.c" ] &&
    [ -f "$SRC/tests/libcudart_test.sh" ] && [ -f "$SRC/lib/libcudart/man/libcudart.3" ]
rc=$?
expect_rc "the staged copy contains the runtime, its tests and its manual" "$rc" 0
[ "$rc" -eq 0 ] || { cat "$W/checkout.log"; exit 98; }
L=$SRC/lib/libcudart
T=$SRC/tests/libcudart
SDKINC=$SRC/lib/cuda-native/sdk/include
CN=$SRC/lib/cuda-native
# The sources of the two libraries and of the container of a fat binary:
# the lists of their Makefiles, read by the helper, so that the test and
# the build agree on what they are made of.
LIBCUDA_SRCS=
_sources=`sh "$SRC/lib/cuda-native/sources.sh" libcuda "$SRC"` || {
	echo "libcudart_test: the sources of libcuda are not in the tree" >&2
	exit 98
}
for _f in $_sources; do
	LIBCUDA_SRCS="$LIBCUDA_SRCS $SRC/$_f"
done
RUNTIME_SRCS=
_sources=`sh "$SRC/lib/cuda-native/sources.sh" runtime "$SRC"` || {
	echo "libcudart_test: the sources of runtime are not in the tree" >&2
	exit 98
}
for _f in $_sources; do
	RUNTIME_SRCS="$RUNTIME_SRCS $SRC/$_f"
done
CONTAINER_SRCS=
_sources=`sh "$SRC/lib/cuda-native/sources.sh" container "$CN/fatbin"` || {
	echo "libcudart_test: the sources of container are not in the tree" >&2
	exit 98
}
for _f in $_sources; do
	# libcuda carries the SHA-256 of the container for its cubin reader: a
	# program that holds both libraries holds it once.
	case " $LIBCUDA_SRCS " in
	*"/$_f "*) continue ;;
	esac
	CONTAINER_SRCS="$CONTAINER_SRCS $CN/fatbin/$_f"
done
# The sources of the runtime, copied into a tree of a mutant: the same
# names, flat, as the copies of the sources have always been.
runtime_copy() {	# runtime_copy TREE
	for _f in $RUNTIME_SRCS; do
		cp "$_f" "$1" || {
			echo "libcudart_test: the copy of $_f into $1 failed" >&2
			exit 98
		}
	done
}
# The sources of the runtime in a tree of a mutant: the same names, in the
# tree of the mutant.
runtime_sources_in() {	# runtime_sources_in TREE
	for _f in $RUNTIME_SRCS; do
		printf '%s\n' "$1/`basename "$_f"`"
	done
}

# The objects of the libraries made once for each set of flags, and jobs that run
# beside each other (par_frame.sh).
PAR_LIB_SRCS="$LIBCUDA_SRCS $RUNTIME_SRCS $CONTAINER_SRCS"
PAR_SKIP_DIR=$T
PAR_JOBS_REQUEST=${LIBCUDART_TEST_JOBS:-}
. "$HERE/par_frame.sh"

ld --version 2>&1 | grep -q LLD
rc=$?
expect_rc "base linker is LLD" "$rc" 0

# ---- the libraries build --------------------------------------------------
O=$W/obj
mkdir -p "$O/libcuda" "$O/libcudart" "$W/bin"
(cd "$SRC/lib/libcuda" && MAKEOBJDIR="$O/libcuda" make -j "$JOBS" CUDA_NATIVE_TESTING=yes) \
    >"$W/build-libcuda.log" 2>&1
rc=$?
expect_rc "libcuda builds with BSD make and -Werror" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,60p' "$W/build-libcuda.log"
(cd "$L" && MAKEOBJDIR="$O/libcudart" LIBCUDA_OBJ="$O/libcuda" make -j "$JOBS") \
    >"$W/build-libcudart.log" 2>&1
rc=$?
expect_rc "libcudart builds with BSD make and -Werror" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,60p' "$W/build-libcudart.log"
LIB=$O/libcudart/libcudart.so.13
export LD_LIBRARY_PATH=$O/libcudart:$O/libcuda

if [ -f "$LIB" ]; then
	readelf -p .comment "$LIB" >"$W/cudart-comment.out" 2>"$W/cudart-comment.err"
	rc=$?
else
	rc=1
fi
expect_rc "readelf can inspect libcudart.so.13" "$rc" 0
grep -q 'Linker: LLD' "$W/cudart-comment.out" 2>/dev/null
rc=$?
expect_rc "libcudart.so.13 was linked by LLD" "$rc" 0
readelf -d "$LIB" >"$W/cudart-dynamic.out" 2>&1
awk '/NEEDED/ { gsub(/[][]/, "", $NF); print $NF }' "$W/cudart-dynamic.out" |
    sort >"$W/needed.actual"
printf '%s\n' libc.so.7 libthr.so.3 | sort >"$W/needed.expected"
cmp -s "$W/needed.actual" "$W/needed.expected"
rc=$?
expect_rc "the runtime needs only libc and libthr: the driver is reached by dlopen, the digest is its own" "$rc" 0
readelf -d "$LIB" 2>/dev/null | grep -Eqi 'linux|nvidia' &&
    bad "the runtime has no Linux or NVIDIA binary dependency" ||
    ok "the runtime has no Linux or NVIDIA binary dependency"

# The soname of the runtime is the name the Runtime API documents.
readelf -d "$LIB" 2>/dev/null | grep -q 'SONAME.*libcudart.so.13'
rc=$?
expect_rc "the runtime has the soname libcudart.so.13" "$rc" 0
[ -L "$O/libcudart/libcudart.so" ]
rc=$?
expect_rc "the runtime directory holds the libcudart.so link" "$rc" 0

# The exported names are the ones of the version map, and nothing else.
map_exports "$L/Version.map" | sort >"$W/exports.expected"
nm -D --defined-only "$LIB" 2>/dev/null |
    awk 'NF >= 3 { sub(/@@.*/, "", $3); print $3 }' | sort >"$W/exports.actual"
cmp -s "$W/exports.actual" "$W/exports.expected"
rc=$?
expect_rc "the dynamic exports match the version map exactly" "$rc" 0
if nm -D --defined-only "$LIB" 2>/dev/null |
    awk 'NF >= 3 && $3 !~ /@@CUDART_1.0$/ { n++ } END { exit n + 0 }'; then
	ok "every defined dynamic symbol carries CUDART_1.0"
else
	bad "every defined dynamic symbol carries CUDART_1.0"
fi
# The version map must name every entry point the header declares: a
# declaration without an export is a link error in a program that uses it.
grep -o '[A-Za-z_][A-Za-z0-9_]*(' "$SDKINC/cuda_runtime_api.h" |
    sed 's/(//' | grep -E '^(_*cuda[A-Za-z0-9_]*)$' | sort -u >"$W/header-all"
# The entry points the header declares and the library does not define on
# purpose (tests/cuda_native_ggml_sdk_test.sh requires a link error that names
# them): stream capture, graphs, host and managed allocation and
# cudaHostGetDevicePointer.  The list is the file tests/data/
# declared_only.names, which the SDK suite reads too.  Defining one means
# removing it from that file.
DECLARED_ONLY=$(cat "$SRC/tests/data/declared_only.names")
sed -n '/The header declares entry points/,/declared_only.names/p' "$L/man/libcudart.3" |
    grep -Eq 'cudaHostAlloc|cudaHostGetDevicePointer' &&
    bad "implemented host APIs listed as declared only" ||
    ok "implemented host APIs absent from the declared-only paragraph"
[ -n "$DECLARED_ONLY" ]
rc=$?
expect_rc "the list of declared-only entry points is not empty" "$rc" 0
missing=
stale=
while read -r _name; do
	[ -n "$_name" ] || continue
	if printf '%s\n' $DECLARED_ONLY | grep -qx "$_name"; then
		grep -qx "$_name" "$W/exports.expected" && stale="$stale $_name"
		continue
	fi
	grep -qx "$_name" "$W/exports.expected" || missing="$missing $_name"
done <"$W/header-all"
[ -z "$missing" ]
rc=$?
expect_rc "every entry point the header declares is exported${missing:+ (missing:$missing)}" "$rc" 0
[ -z "$stale" ]
rc=$?
expect_rc "an entry point listed as declared only is not exported${stale:+ (exported:$stale)}" "$rc" 0

# Every entry point the library exports is called by the API test or by the
# stream tests: an entry point nobody calls is an entry point nobody proved.
cat "$T/api_test.c" "$T/stream_test.c" "$T/extras_test.c" "$T/extras_pointer_cases.h" \
    "$T/pci_device_test.c" "$T/choose_test.c" "$T/device_order_test.c" \
    "$T/driver_entry_test.c" "$T/malloc_pitch_test.c" "$T/memcpy3d_test.c" \
    "$T/capture_mode_test.c" "$T/occupancy_variable_test.cc" \
    "$T/host_alias_test.c" "$T/host_flags_test.c" "$T/symbol_test.cc" "$T/channel_desc_test.c" |
    grep -o '[A-Za-z_][A-Za-z0-9_]*(' |
    sed 's/(//' | grep -E '^(_*cuda[A-Za-z0-9_]*)$' | sort -u >"$W/test-calls"
untested=
while read -r _name; do
	[ -n "$_name" ] || continue
	grep -qx "$_name" "$W/test-calls" || untested="$untested $_name"
done <"$W/exports.expected"
[ -z "$untested" ]
rc=$?
expect_rc "every entry point the library exports is called by the API test or a stream test${untested:+ (not called:$untested)}" "$rc" 0

# ---- the API test ---------------------------------------------------------
# The sources of the runtime compiled into a test take the driver functions
# from the sources of libcuda in the same program, not from dlopen.
CFLAGS="-std=gnu11 -Wall -Wextra -Werror -DCUDART_DRIVER_DIRECT"
cc $CFLAGS -pthread -I"$SDKINC" -I"$T" "$T/api_test.c" -L"$O/libcudart" \
    -L"$O/libcuda" -lcudart -lcuda -lthr -o "$W/bin/api_test" \
    >"$W/build-api.log" 2>&1
rc=$?
expect_rc "api_test compiles against the runtime" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,60p' "$W/build-api.log"
API=$W/bin/api_test

run_case "the error codes, the versions and the error queries" \
    env CUDA_NATIVE_BACKEND=fake "$API" core
run_case "the devices, the primary context and the properties" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    "$API" devices
run_case "memory on the device: allocate, fill, copy every way, compare, free" \
    env CUDA_NATIVE_BACKEND=fake "$API" memory
run_case "every error path of the memory calls" \
    env CUDA_NATIVE_BACKEND=fake "$API" memory-errors
run_case "every error path of the launch and of the module it loads" \
    env CUDA_NATIVE_BACKEND=fake "$API" launch-errors
run_case "the container of the fat binary: what the registration accepts" \
    env CUDA_NATIVE_BACKEND=fake "$API" container
run_case "every call the driver cannot make yet says so" \
    env CUDA_NATIVE_BACKEND=fake "$API" not-supported
run_case "a copy between two host addresses is the runtime's own work" \
    env CUDA_NATIVE_BACKEND=fake "$API" host-copy
run_case "the error state of a thread is the error state of that thread" \
    env CUDA_NATIVE_BACKEND=fake "$API" thread-errors
run_case "the registration contract of clang's CUDA mode" \
    env CUDA_NATIVE_BACKEND=fake "$API" registration

# Channel descriptions are values and need no Driver.
CHANNEL_DESC=$W/bin/channel_desc_test
cc $CFLAGS -pthread -I"$SDKINC" "$T/channel_desc_test.c" -L"$O/libcudart" \
    -lcudart -lthr -o "$CHANNEL_DESC" >"$W/build-channel-desc.log" 2>&1
rc=$?
expect_rc "channel_desc_test compiles against the runtime" "$rc" 0
if [ "$rc" -eq 0 ]; then
	run_case "channel descriptors preserve widths, encoding and error state without a driver" \
	    env CUDA_NATIVE_DRIVER_LIBRARY=/nonexistent/libcuda.so.1 "$CHANNEL_DESC"
else
	sed -n '1,60p' "$W/build-channel-desc.log"
fi

# Changing thread capture mode does not need an initialized driver.
CAPTURE_MODE=$W/bin/capture_mode_test
cc $CFLAGS -pthread -I"$SDKINC" "$T/capture_mode_test.c" -L"$O/libcudart" \
    -lcudart -lthr -o "$CAPTURE_MODE" >"$W/build-capture-mode.log" 2>&1
rc=$?
expect_rc "capture_mode_test compiles against the runtime" "$rc" 0
if [ "$rc" -eq 0 ]; then
	run_case "capture mode exchange is thread-local without a driver" \
	    env CUDA_NATIVE_DRIVER_LIBRARY=/nonexistent/libcuda.so.1 "$CAPTURE_MODE"
else
	sed -n '1,60p' "$W/build-capture-mode.log"
fi

# Exercise the public C++ wrapper and the shared Runtime with a stateful functor.
OCCUPANCY_VARIABLE=$W/bin/occupancy_variable_test
clang++ -x cuda --cuda-host-only -nocudainc -nocudalib \
    -std=c++11 -Wall -Wextra -Werror -pthread -I"$SDKINC" \
    -c "$T/occupancy_variable_test.cc" -o "$W/occupancy_variable.o" \
    >"$W/build-occupancy-variable.log" 2>&1
rc=$?
if [ "$rc" -eq 0 ]; then
	c++ -pthread "$W/occupancy_variable.o" -L"$O/libcudart" -lcudart \
	    -o "$OCCUPANCY_VARIABLE" >>"$W/build-occupancy-variable.log" 2>&1
	rc=$?
fi
expect_rc "the C++ variable shared-memory occupancy test links to the runtime" "$rc" 0
if [ "$rc" -eq 0 ]; then
	run_case "variable shared memory occupancy honors functors and block limits" \
	    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206 \
	    "$OCCUPANCY_VARIABLE"
else
	sed -n '1,60p' "$W/build-occupancy-variable.log"
fi

# Exercise the public Device Symbol API with separately registered modules.
SYMBOL_TEST=$W/bin/symbol_test
clang++ -x cuda --cuda-host-only -nocudainc -nocudalib \
    -std=c++20 -Wall -Wextra -Werror -pthread -I"$SDKINC" \
    -c "$T/symbol_test.cc" -o "$W/symbol_test.o" \
    >"$W/build-symbol-test.log" 2>&1
rc=$?
if [ "$rc" -eq 0 ]; then
	c++ -pthread "$W/symbol_test.o" -L"$O/libcudart" -lcudart \
	    -o "$SYMBOL_TEST" >>"$W/build-symbol-test.log" 2>&1
	rc=$?
fi
expect_rc "the public C++ device symbol test links to the runtime" "$rc" 0
if [ "$rc" -eq 0 ]; then
	run_case "registered device symbols keep module ownership and copy direction" \
	    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206 "$SYMBOL_TEST"
	run_case "device symbols when no CUDA device is visible" \
	    env CUDA_NATIVE_BACKEND=fake CUDA_VISIBLE_DEVICES= "$SYMBOL_TEST" no-device
	run_case "device symbols report provider initialization failure" \
	    env CUDA_NATIVE_BACKEND=nvrm CUDA_NATIVE_NVRM_LIBRARY=/nonexistent/libnvrm.so.1 \
	    "$SYMBOL_TEST" driver-down
else
	sed -n '1,60p' "$W/build-symbol-test.log"
fi

# ---- the runtime launches kernels: libcuda and libcudart in one program ---
# The sources of both libraries are compiled into the test, so it reaches the
# executor of the fake provider, the part that plays the GPU.
cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$O/libcuda" \
    -I"$SRC/lib/libcuda" -I"$SRC/lib/libnvrm/include" -I"$L" -I"$SDKINC" \
    -I"$CN/fatbin" "$T/launch_test.c" $LIBCUDA_SRCS \
    $RUNTIME_SRCS $CONTAINER_SRCS -lmd -lthr \
    -o "$W/bin/launch_test" >"$W/build-launch.log" 2>&1
rc=$?
expect_rc "launch_test compiles with the sources of libcuda and libcudart" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,60p' "$W/build-launch.log"
LAUNCH=$W/bin/launch_test
run_case "a vector add through the runtime on the fake backend, results compared" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    "$LAUNCH" vecadd
run_case "a failed launch that is not sticky leaves the device usable" \
    env CUDA_NATIVE_BACKEND=fake "$LAUNCH" nonsticky
run_case "a launch that failed on the device is a sticky error until the reset" \
    env CUDA_NATIVE_BACKEND=fake "$LAUNCH" sticky
run_case "threads launch the same kernel at once on both devices" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    "$LAUNCH" threads
run_case "the attributes of a kernel, its occupancy and the launch with attributes" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    "$LAUNCH" kernel

# ---- streams, events and the calls beside them ----------------------------
# The sources of both libraries are compiled into the test, so it holds and
# releases the timeline of the fake backend and sets its clock.
for _st in stream_test extras_test event_creation_test event_observer_test pci_device_test choose_test device_order_test driver_entry_test malloc_pitch_test memcpy3d_test host_alias_test host_flags_test mem_info_test host_alias_copy_test host_alias_mixed_test pointer_kinds_test free_race_test; do
	cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$O/libcuda" \
	    -I"$SRC/lib/libcuda" -I"$SRC/lib/libnvrm/include" -I"$L" \
	    -I"$SDKINC" -I"$CN/fatbin" "$T/$_st.c" $LIBCUDA_SRCS \
	    $RUNTIME_SRCS $CONTAINER_SRCS -lmd -lthr \
	    -o "$W/bin/$_st" >"$W/build-$_st.log" 2>&1
	rc=$?
	expect_rc "$_st compiles with the sources of libcuda and libcudart" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,60p' "$W/build-$_st.log"
done
STREAM=$W/bin/stream_test
EXTRAS=$W/bin/extras_test
run_case "streams and events: creation, wrong handles, flags and the time between events" \
    env CUDA_NATIVE_BACKEND=fake "$STREAM" streams
run_case "streams and events: not ready is an answer, waits block, order across streams, another device" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    "$STREAM" ordering
run_case "event creation flags, outputs and provider failures" \
    env CUDA_NATIVE_BACKEND=fake "$W/bin/event_creation_test"
run_case "query and synchronize an event from a different current device" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    "$W/bin/event_observer_test"
run_case "device attributes, device flags and the memory of the device" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    "$EXTRAS" device
run_case "PCI bus ID lookup and formatting across two GPU domains" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    "$W/bin/pci_device_test" pci
run_case "PCI bus IDs follow CUDA device visibility" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_VISIBLE_DEVICES=1 "$W/bin/pci_device_test" filtered
run_case "an earlier driver without PCI calls can still initialize" \
    env CUDA_NATIVE_BACKEND=fake "$W/bin/pci_device_test" old-driver
run_case "automatic device order and fallback across threads" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    "$W/bin/device_order_test"
run_case "device ordering without visible devices" \
    env CUDA_NATIVE_BACKEND=fake CUDA_VISIBLE_DEVICES= "$W/bin/device_order_test" no-device
run_case "device ordering with an unavailable Driver" \
    env CUDA_NATIVE_BACKEND=nvrm CUDA_NATIVE_NVRM_LIBRARY=/nonexistent/libnvrm.so.1 \
    "$W/bin/device_order_test" driver-down
run_case "the versioned driver entry point and its lookup errors without a visible device" \
    env CUDA_NATIVE_BACKEND=fake CUDA_VISIBLE_DEVICES= "$W/bin/driver_entry_test" entry
run_case "entry point lookup reports driver initialization failure" \
    env CUDA_NATIVE_BACKEND=nvrm CUDA_NATIVE_NVRM_LIBRARY=/nonexistent/libnvrm.so.1 \
    "$W/bin/driver_entry_test" driver-down
run_case "memory info tracks allocation, release and device ownership" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    "$W/bin/mem_info_test"
run_case "memory info with no CUDA device visible" \
    env CUDA_NATIVE_BACKEND=fake CUDA_VISIBLE_DEVICES= "$W/bin/mem_info_test" no-device
run_case "the copy of a two-dimensional region, with its pitches and its stream" \
    env CUDA_NATIVE_BACKEND=fake "$EXTRAS" copy2d
run_case "pitched allocation, row padding, overflow and provider refusal" \
    env CUDA_NATIVE_BACKEND=fake "$W/bin/malloc_pitch_test"
run_case "pitched 3D Runtime volumes, offsets and invalid descriptors" \
    env CUDA_NATIVE_BACKEND=fake "$W/bin/memcpy3d_test"
run_case "pitched 3D Runtime copy refuses endpoints from another device" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    "$W/bin/memcpy3d_test" other-device
run_case "pitched 3D Runtime copy without a visible device" \
    env CUDA_NATIVE_BACKEND=fake CUDA_VISIBLE_DEVICES= "$W/bin/memcpy3d_test" no-device
run_case "pitched 3D Runtime copy with an unavailable provider" \
    env CUDA_NATIVE_BACKEND=nvrm CUDA_NATIVE_NVRM_LIBRARY=/nonexistent/libnvrm.so.1 \
    "$W/bin/memcpy3d_test" driver-down
run_case "pitched allocation when no CUDA device is visible" \
    env CUDA_NATIVE_BACKEND=fake CUDA_VISIBLE_DEVICES= "$W/bin/malloc_pitch_test" no-device
run_case "pitched allocation reports provider initialization failure" \
    env CUDA_NATIVE_BACKEND=nvrm CUDA_NATIVE_NVRM_LIBRARY=/nonexistent/libnvrm.so.1 \
    "$W/bin/malloc_pitch_test" driver-down
run_case "peer access and the copy between two devices" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    "$EXTRAS" peer
run_case "Runtime host allocation checks flags, pins memory and preserves output on failure" \
    env CUDA_NATIVE_BACKEND=fake "$EXTRAS" host-alloc
run_case "pinned host aliases preserve offsets and validate the allocating context" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    "$W/bin/host_alias_test"
run_case "the flags of pinned host memory: each, every combination, the refusals, the device pointer, the copies" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    "$W/bin/host_flags_test"
run_case "every copy that names the device address of pinned host memory" \
    env CUDA_NATIVE_BACKEND=fake "$W/bin/host_alias_copy_test"
run_case "pinned memory made by the driver, and volume copies, through the runtime" \
    env CUDA_NATIVE_BACKEND=fake "$W/bin/host_alias_mixed_test"
run_case "pointer attributes and copies between devices, for every kind of memory and maker" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    "$W/bin/pointer_kinds_test"
run_case "the record of a freed allocation goes before the memory, and a refused free keeps it" \
    env CUDA_NATIVE_BACKEND=fake "$W/bin/free_race_test"
run_case "what the runtime tells of a pointer and the registration of host memory" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    "$EXTRAS" pointer

run_case "choose the closest visible device without changing the current device" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    "$W/bin/choose_test" choose
run_case "choose can skip unreadable candidates and reports failed driver queries" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    "$W/bin/choose_test" driver-errors
run_case "choose compares a requested minor version of zero after reordering" \
    env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
    CUDA_VISIBLE_DEVICES=1,0 "$W/bin/choose_test" reordered
run_case "choose device with no visible devices" \
    env CUDA_NATIVE_BACKEND=fake CUDA_VISIBLE_DEVICES= "$W/bin/choose_test" no-device

# ---- the OffloadBinary container of clang's CUDA driver -------------------
# The parser, the fuzz loop, the handles, four threads and the growth of the
# registrations run on the sources of both libraries in one program.  The
# plain build counts every allocation; the address sanitizer runs the parser,
# the fuzz loop, the handles and the threads; the thread sanitizer runs the
# threads.
OFFLOAD_SRCS="$T/offload_test.c $LIBCUDA_SRCS $RUNTIME_SRCS $CONTAINER_SRCS"
OFFLOAD_INC="-DCUDA_NATIVE_TESTING -pthread -I$O/libcuda -I$SRC/lib/libcuda -I$SRC/lib/libnvrm/include -I$L -I$SDKINC -I$CN/fatbin"
WRAP="-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free,--wrap=strdup"
# shellcheck disable=SC2086
cc $CFLAGS $OFFLOAD_INC -DCOUNT_ALLOC $OFFLOAD_SRCS -lmd -lthr $WRAP \
    -o "$W/bin/offload_plain" >"$W/build-offload.log" 2>&1
rc=$?
expect_rc "offload_test compiles with the sources of both libraries" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-offload.log"
if [ "$rc" -eq 0 ]; then
	for _m in parse compiled fuzz handles threads growth; do
		run_case "the OffloadBinary registration: $_m" \
		    env CUDA_NATIVE_BACKEND=fake "$W/bin/offload_plain" "$_m"
	done
	# The growth check must see a leak: one planted block per cycle.
	env CUDA_NATIVE_BACKEND=fake OFFLOAD_PLANT_LEAK=1 \
	    "$W/bin/offload_plain" growth >"$W/leak.out" 2>&1
	rc=$?
	[ "$rc" -ne 0 ]
	rc=$?
	expect_rc "the growth check catches a planted leak" "$rc" 0
fi
# shellcheck disable=SC2086
cc $CFLAGS $OFFLOAD_INC -g -fsanitize=address,undefined \
    -fno-sanitize-recover=undefined $OFFLOAD_SRCS -lmd -lthr \
    -o "$W/bin/offload_asan" >"$W/build-offload-asan.log" 2>&1
rc=$?
expect_rc "offload_test compiles under AddressSanitizer and UBSan" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-offload-asan.log"
if [ "$rc" -eq 0 ]; then
	for _m in parse compiled fuzz handles threads; do
		run_case "the OffloadBinary registration under ASan: $_m" \
		    env CUDA_NATIVE_BACKEND=fake ASAN_OPTIONS=detect_leaks=0 \
		    "$W/bin/offload_asan" "$_m"
	done
fi
# shellcheck disable=SC2086
cc $CFLAGS $OFFLOAD_INC -g -fsanitize=thread $OFFLOAD_SRCS -lmd -lthr \
    -o "$W/bin/offload_tsan" >"$W/build-offload-tsan.log" 2>&1
rc=$?
expect_rc "offload_test compiles under ThreadSanitizer" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,40p' "$W/build-offload-tsan.log"
if [ "$rc" -eq 0 ]; then
	run_case "four threads register and unregister under TSan" \
	    env CUDA_NATIVE_BACKEND=fake "$W/bin/offload_tsan" threads
fi
# A parser that does not skip a member of another triple is caught.
MO=$W/m-offload-triple
rm -rf "$MO"
mkdir -p "$MO"
runtime_copy "$MO/" && cp "$L"/*.h "$MO/"
python3 -I - "$MO" "$L" <<'PY'
import glob, os, re, sys
# The file that holds the scan of the container is found by the definition
# of the scan, so that a move of the code does not silently stop the
# mutation.
mutdir, libdir = sys.argv[1], sys.argv[2]
candidates = [p for p in sorted(glob.glob(os.path.join(libdir, "*.c")))
              if re.search(r"(?m)^cudart_offload_scan\(", open(p).read())]
assert len(candidates) == 1, \
    "the scan of the container is not in one file: %s" % candidates
path = os.path.join(mutdir, os.path.basename(candidates[0]))
text = open(path).read()
old = "strcmp(member->triple, CNFATBIN_TRIPLE) != 0) {"
assert old in text, "the scan does not compare the triple"
open(path, "w").write(text.replace(old, "0) {", 1))
PY
# shellcheck disable=SC2086
cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$O/libcuda" -I"$SRC/lib/libcuda" \
    -I"$SRC/lib/libnvrm/include" -I"$MO" -I"$SDKINC" -I"$CN/fatbin" \
    "$T/offload_test.c" $LIBCUDA_SRCS $(runtime_sources_in "$MO") \
    $CONTAINER_SRCS -lmd -lthr -o "$MO/offload_test" >"$MO/build.log" 2>&1
rc=$?
expect_rc "the runtime that skips no foreign triple builds" "$rc" 0
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND=fake "$MO/offload_test" parse >"$MO/out" 2>&1
	rc=$?
	[ "$rc" -ne 0 ]
	rc=$?
	expect_rc "the parser test catches a runtime that skips no foreign triple" "$rc" 0
fi

# A runtime that copies the PTX from the start of the container instead of
# from its member is caught: the module it loads is not the PTX.
MO=$W/m-offload-offset
rm -rf "$MO"
mkdir -p "$MO"
runtime_copy "$MO/" && cp "$L"/*.h "$MO/"
python3 -I - "$MO/cudart_register.c" <<'PY'
import sys
path = sys.argv[1]
text = open(path).read()
old = "(const char *)wrapper->data + info.ptx_offset,"
assert old in text, "the registration does not copy from the PTX offset"
open(path, "w").write(text.replace(old, "(const char *)wrapper->data,", 1))
PY
# shellcheck disable=SC2086
cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$O/libcuda" -I"$SRC/lib/libcuda" \
    -I"$SRC/lib/libnvrm/include" -I"$MO" -I"$SDKINC" -I"$CN/fatbin" \
    "$T/offload_test.c" $LIBCUDA_SRCS $(runtime_sources_in "$MO") \
    $CONTAINER_SRCS -lmd -lthr -o "$MO/offload_test" >"$MO/build.log" 2>&1
rc=$?
expect_rc "the runtime that copies the PTX from the container start builds" "$rc" 0
if [ "$rc" -eq 0 ]; then
	env CUDA_NATIVE_BACKEND=fake "$MO/offload_test" parse >"$MO/out" 2>&1
	rc=$?
	[ "$rc" -ne 0 ]
	rc=$?
	expect_rc "the parser test catches a runtime that copies the PTX from the container start" "$rc" 0
fi

# The runtime on a provider whose native library is absent: every call
# that needs the driver says so, and the reason names the provider.
env CUDA_NATIVE_BACKEND=nvrm CUDA_NATIVE_NVRM_LIBRARY=/nonexistent/libnvrm.so.1 "$API" driver-down >"$W/nvrm.out" 2>&1
rc=$?
expect_rc "the runtime on a provider without its native library fails" "$rc" 0
cat "$W/nvrm.out"
grep -q 'native library' "$W/nvrm.out"
rc=$?
expect_rc "the reason of a provider without its native library names the library" "$rc" 0

# ---- the static archive, the driver seam and the device runtime ----------
# The libraries the SDK carries, built the way mksdk.sh takes them: libcuda,
# the runtime as a shared library and as the archive CMake links, and the
# archive of the device runtime.
sh "$CN/mklibs.sh" "$W/libs" >"$W/mklibs.log" 2>&1
rc=$?
expect_rc "mklibs.sh builds libcuda, libcudart, libcudart_static.a and libcudadevrt.a" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,30p' "$W/mklibs.log"
CUDA_NATIVE_LIBDIR=$W/libs
export CUDA_NATIVE_LIBDIR
LIBS=$W/libs
[ -f "$LIBS/libcudart_static.a" ] && [ -f "$LIBS/libcudadevrt.a" ] &&
    [ -f "$LIBS/libcudart.so.13" ] && [ -f "$LIBS/libcuda.so.1" ]
rc=$?
expect_rc "the libraries directory holds the runtime, the archive, the device runtime and the driver" "$rc" 0
# The runtime imports no driver symbol: every object of the archive,
# joined into one, leaves no cu* or cudaNative* name undefined.  The driver
# is reached through the table only.
ld.lld -r --whole-archive "$LIBS/libcudart_static.a" -o "$W/static-all.o" 2>"$W/static-join.err"
rc=$?
expect_rc "the objects of libcudart_static.a join into one" "$rc" 0
nm -u --format=just-symbols "$W/static-all.o" 2>/dev/null | sort -u >"$W/static-undefined"
[ -s "$W/static-undefined" ] && ! grep -q '^cu' "$W/static-undefined"
rc=$?
expect_rc "the objects of libcudart_static.a import no cu* symbol" "$rc" 0
grep -q '^cu' "$W/static-undefined" && sed -n '1,10p' "$W/static-undefined"
nm -D -u --format=just-symbols "$LIBS/libcudart.so.13" >"$W/shared-undefined" 2>/dev/null
[ -s "$W/shared-undefined" ] && grep -q '^dlopen' "$W/shared-undefined" && ! grep -q '^cu' "$W/shared-undefined"
rc=$?
expect_rc "libcudart.so.13 imports no cu* symbol" "$rc" 0
readelf -d "$LIBS/libcudart.so.13" >"$W/shared-dynamic" 2>/dev/null
grep -q 'NEEDED.*libc.so' "$W/shared-dynamic" && ! grep -q 'NEEDED.*libcuda' "$W/shared-dynamic"
rc=$?
expect_rc "libcudart.so.13 does not need libcuda" "$rc" 0
# A program with the link line CMake gives, and nothing else.
cc $CFLAGS -I"$SDKINC" "$T/static_main.c" -L"$LIBS" -lcudart_static -lrt -lpthread -ldl \
    -o "$W/bin/static_main" >"$W/static-link.log" 2>&1
rc=$?
expect_rc "a program links libcudart_static.a with -lrt -lpthread -ldl and nothing else" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,20p' "$W/static-link.log"
readelf -d "$W/bin/static_main" >"$W/static-dynamic" 2>/dev/null
grep -q 'NEEDED.*libc.so' "$W/static-dynamic" && ! grep -qE 'NEEDED.*(libcuda|libcudart|libmd)' "$W/static-dynamic"
rc=$?
expect_rc "the static program needs neither libcuda, libcudart nor libmd" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_DRIVER_LIBRARY="$LIBS/libcuda.so.1" \
    "$W/bin/static_main" >"$W/static.out" 2>&1
rc=$?
cat "$W/static.out"
expect_rc "the static program runs on the fake provider" "$rc" 0
grep -qx 'count=[1-9][0-9]* roundtrip=1' "$W/static.out"
rc=$?
expect_rc "the static program counts a device and moves memory through it" "$rc" 0
# The same program finds the driver by its name when the loader can.
env CUDA_NATIVE_BACKEND=fake LD_LIBRARY_PATH="$LIBS" "$W/bin/static_main" \
    >"$W/static-name.out" 2>&1
rc=$?
expect_rc "the static program finds libcuda.so.1 by its name" "$rc" 0
# Negative: a driver library that is not there.
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_DRIVER_LIBRARY="$W/no-such-driver.so" \
    "$W/bin/static_main" >"$W/static-missing.out" 2>&1
rc=$?
expect_rc "the static program fails when the named driver library is missing" "$rc" 3
grep -q 'reason=libcuda.so.1 not found' "$W/static-missing.out"
rc=$?
expect_rc "the reason names libcuda.so.1 as not found" "$rc" 0
grep -q 'cannot open .*no-such-driver.so, named by CUDA_NATIVE_DRIVER_LIBRARY' "$W/static-missing.out"
rc=$?
expect_rc "the reason names the variable and the path it was given" "$rc" 0
env CUDA_NATIVE_BACKEND=fake LD_LIBRARY_PATH="$W/empty-dir" "$W/bin/static_main" \
    >"$W/static-absent.out" 2>&1
rc=$?
expect_rc "the static program fails when no libcuda.so.1 can be found" "$rc" 3
grep -q 'reason=libcuda.so.1 not found' "$W/static-absent.out"
rc=$?
expect_rc "the reason of an absent driver names libcuda.so.1 as not found" "$rc" 0
# Negative: a library that is not a driver.
printf 'int cn_not_a_driver;\n' >"$W/notdriver.c"
cc -shared -fPIC -fuse-ld=lld -o "$W/notdriver.so" "$W/notdriver.c" >"$W/notdriver.log" 2>&1
rc=$?
expect_rc "a library that is no driver was built" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_DRIVER_LIBRARY="$W/notdriver.so" \
    "$W/bin/static_main" >"$W/static-notdriver.out" 2>&1
rc=$?
expect_rc "the static program fails when the library lacks the driver functions" "$rc" 3
grep -q 'lacks cuInit' "$W/static-notdriver.out" && grep -q 'CUDA_NATIVE_DRIVER_LIBRARY' "$W/static-notdriver.out"
rc=$?
expect_rc "the reason names the first driver function the library lacks and the variable to change" "$rc" 0
# An empty variable is no variable.
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_DRIVER_LIBRARY= LD_LIBRARY_PATH="$LIBS" \
    "$W/bin/static_main" >"$W/static-empty.out" 2>&1
rc=$?
expect_rc "an empty CUDA_NATIVE_DRIVER_LIBRARY is the default library" "$rc" 0
# A set-id program never reads the variable: the seam compiled with
# issetugid forced to 1 loads the default name even when the variable names
# a driver that works.
mkdir -p "$W/setid"
printf 'int cn_fake_issetugid(void) { return 1; }\n' >"$W/setid/hook.c"
cc $CFLAGS -U CUDART_DRIVER_DIRECT -Dissetugid=cn_fake_issetugid -I"$L" -I"$SDKINC" \
    -c "$L/cudart_driver_seam.c" -o "$W/setid/seam.o" >"$W/setid/seam.log" 2>&1 &&
    cc -c "$W/setid/hook.c" -o "$W/setid/hook.o" >>"$W/setid/seam.log" 2>&1
rc=$?
expect_rc "the seam compiled as a set-id program builds" "$rc" 0
cc $CFLAGS -I"$SDKINC" "$T/static_main.c" "$W/setid/seam.o" "$W/setid/hook.o" -L"$LIBS" -lcudart_static \
    -lrt -lpthread -ldl -o "$W/bin/static_setid" >"$W/setid/link.log" 2>&1
rc=$?
expect_rc "the static program with the set-id seam links" "$rc" 0
env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_DRIVER_LIBRARY="$LIBS/libcuda.so.1" \
    LD_LIBRARY_PATH="$W/empty-dir" "$W/bin/static_setid" >"$W/static-setid.out" 2>&1
rc=$?
expect_rc "a set-id program does not read CUDA_NATIVE_DRIVER_LIBRARY" "$rc" 3
grep -q 'reason=libcuda.so.1 not found' "$W/static-setid.out"
rc=$?
expect_rc "the set-id program says libcuda.so.1 was not found" "$rc" 0
# The check can fail: a runtime object that calls a driver function by name
# is caught by the same import check.
printf 'int cuInit(unsigned);\nint cn_direct(void) { return cuInit(0); }\n' >"$W/direct.c"
cc -c -o "$W/direct.o" "$W/direct.c" && ld.lld -r -o "$W/direct-all.o" "$W/direct.o" &&
    nm -u --format=just-symbols "$W/direct-all.o" | grep -q '^cu'
rc=$?
expect_rc "the import check sees a call that names a driver function" "$rc" 0
# The device runtime.
cc $CFLAGS -I"$LIBS" "$T/devrt_test.c" -L"$LIBS" -lcudadevrt -o "$W/bin/devrt_test" \
    >"$W/devrt-build.log" 2>&1
rc=$?
expect_rc "devrt_test links libcudadevrt.a" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,20p' "$W/devrt-build.log"
"$W/bin/devrt_test" >"$W/devrt.out" 2>&1
rc=$?
cat "$W/devrt.out"
expect_rc "the version, the barrier and the entries of the device runtime answer as documented" "$rc" 0
mandoc -T lint -W warning "$CN/man/libcudadevrt.3" >"$W/mandoc-devrt.out" 2>&1
rc=$?
[ "$rc" -eq 0 ] && [ ! -s "$W/mandoc-devrt.out" ]
rc=$?
expect_rc "libcudadevrt.3 is mandoc -T lint -W warning clean" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,20p' "$W/mandoc-devrt.out"
missing=
for _n in cudaNativeDevrtVersion cudaNativeDevrtVersionString cudaNativeDevrtVersionParts \
    cudaNativeDevrtBarrierBytes cudaNativeDevrtEntryCount cudaNativeDevrtEntryName \
    cudaNativeDevrtEntryMinSm cudaNativeDevrtEntryProvided __cuda_native_grid_sync \
    __cuda_native_griddepcontrol_wait __cuda_native_griddepcontrol_launch_dependents \
    cudaLaunchDevice 'none of the three entries is provided'; do
	grep -q "$_n" "$CN/man/libcudadevrt.3" || missing="$missing $_n"
done
[ -z "$missing" ]
rc=$?
expect_rc "libcudadevrt.3 names every function, every entry and the dynamic parallelism it leaves out${missing:+ (missing:$missing)}" "$rc" 0

# The digest of the container is our own SHA-256: the FIPS 180-4 examples and
# every length around the padding boundaries against sha256(1).
cc $CFLAGS -I"$CN/fatbin" "$T/sha256_test.c" "$CN/fatbin/cnfatbin_sha256.c" \
    -o "$W/bin/sha256_test" >"$W/sha256-build.log" 2>&1
rc=$?
expect_rc "sha256_test builds with the digest of the container" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,20p' "$W/sha256-build.log"
[ "$("$W/bin/sha256_test" abc)" = ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad ]
rc=$?
expect_rc "the digest of \"abc\" is the one of FIPS 180-4" "$rc" 0
[ "$("$W/bin/sha256_test" million)" = cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0 ]
rc=$?
expect_rc "the digest of a million letters a is the one of FIPS 180-4" "$rc" 0
sha_bad=
for _n in 0 1 55 56 57 63 64 65 119 120 121 127 128 129 1000 65536; do
	_got=$("$W/bin/sha256_test" "$_n" "$W/sha-in")
	_want=$(sha256 -q "$W/sha-in")
	[ -n "$_got" ] && [ "$_got" = "$_want" ] || sha_bad="$sha_bad $_n"
done
[ -z "$sha_bad" ]
rc=$?
expect_rc "the digest agrees with sha256(1) at every length around the padding boundary${sha_bad:+ (differs at:$sha_bad)}" "$rc" 0
# The trace: lines of several threads stay whole lines, and a file that
# could not be opened turns the trace off for good.
cc $CFLAGS -DCUDART_DRIVER_DIRECT -I"$L" -I"$SDKINC" "$T/trace_test.c" "$L/cudart_trace.c" \
    -lthr -o "$W/bin/trace_test" >"$W/trace-build.log" 2>&1
rc=$?
expect_rc "trace_test builds with the trace of the runtime" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,20p' "$W/trace-build.log"
CUDA_NATIVE_STUB_TRACE="$W/trace-threads.jsonl" "$W/bin/trace_test" threads
rc=$?
expect_rc "four threads write their trace events to a file" "$rc" 0
python3 -I - "$W/trace-threads.jsonl" <<'PY'
import json, sys
lines = open(sys.argv[1], encoding="utf-8").read().split("\n")
assert lines.pop() == ""
assert len(lines) == 4 * 2000 * 2, len(lines)
for line in lines:
    record = json.loads(line)
    assert record["event"] in ("register_function", "launch"), record
PY
expect_rc "every line of the file trace of four threads is one whole JSON object" "$?" 0
CUDA_NATIVE_STUB_TRACE=1 "$W/bin/trace_test" threads 2>"$W/trace-threads-stderr.jsonl"
rc=$?
expect_rc "four threads write their trace events to standard error" "$rc" 0
python3 -I - "$W/trace-threads-stderr.jsonl" <<'PY'
import json, sys
lines = open(sys.argv[1], encoding="utf-8").read().split("\n")
assert lines.pop() == ""
assert len(lines) == 4 * 2000 * 2, len(lines)
for line in lines:
    json.loads(line)
PY
expect_rc "every line of the standard error trace of four threads is one whole JSON object" "$?" 0
mkdir -p "$W/trace-sticky"
CUDA_NATIVE_STUB_TRACE="$W/trace-sticky/later/trace.jsonl" "$W/bin/trace_test" sticky \
    "$W/trace-sticky/later" "$W/trace-sticky/later/trace.jsonl" 2>"$W/trace-sticky.err"
rc=$?
expect_rc "a trace file that could not be opened stays off when its directory appears" "$rc" 0
[ "$(wc -l <"$W/trace-sticky.err")" -eq 1 ] && grep -q 'tracing is disabled' "$W/trace-sticky.err"
expect_rc "the unwritable trace file is said once" "$?" 0
# An unusable driver that the loader finds by name, with the variable unset.
mkdir -p "$W/foreign"
cp "$W/notdriver.so" "$W/foreign/libcuda.so.1"
env CUDA_NATIVE_BACKEND=fake LD_LIBRARY_PATH="$W/foreign" "$W/bin/static_main" \
    >"$W/static-foreign.out" 2>&1
rc=$?
expect_rc "the static program fails when the loader finds a libcuda.so.1 that is no driver" "$rc" 3
grep -q 'lacks cuInit' "$W/static-foreign.out" && grep -q 'loader path' "$W/static-foreign.out" &&
    ! grep -q 'or unset it' "$W/static-foreign.out"
expect_rc "the advice for a foreign libcuda.so.1 found by name does not tell the user to unset a variable they never set" "$?" 0

# ---- the clang registration contract, end to end --------------------------
# The PTX compiler helper that ptxas runs for every device compile answers
# with the golden answer of the compiler of our Mesa fork.
mkdir -p "$W/fxptx"
cat >"$W/fxptx/nvptx-compile" <<'FXEOF'
#!/bin/sh
case $1 in
--help) echo "usage: nvptx-compile --sm N"; exit 0 ;;
esac
cat >/dev/null
cat "$GOLDEN_IMG"
FXEOF
chmod 755 "$W/fxptx/nvptx-compile"
GOLDEN_IMG=$SRC/tests/data/ptxas/vector_add.sm120.nvptximg
CUDA_NATIVE_PTX_COMPILER=$W/fxptx/nvptx-compile
export GOLDEN_IMG CUDA_NATIVE_PTX_COMPILER
# The SDK carries a libdevice for each clang major it was built for, each
# built by that clang (its own nvptx64 data layout), and the SDK's clang++
# and nvcc give clang the one of its major.  The program is built through the
# SDK's clang++ with the SDK's own clang, and again with every other clang
# that has a libdevice in the SDK (CUDA_NATIVE_CLANG); a clang of a major the
# SDK has no libdevice for is refused by name, and so is a bare clang that is
# given the libdevice of another major.
LLVM=${LLVM:-/usr/local/llvm23}
SDK=$W/sdk
sh "$CN/mksdk.sh" "$SDK" >"$W/mksdk.log" 2>&1
rc=$?
expect_rc "mksdk.sh builds the SDK" "$rc" 0
if [ "$rc" -eq 0 ]; then
	K=$SRC/tests/cuda-native
	sdk_major=$(python3 -I -c 'import json, sys; print(json.load(open(sys.argv[1]))["compiler"]["major"])' "$SDK/version.json")
	# build_program OUT [CLANG]: launch_libcudart through the SDK's clang++,
	# run by CLANG when given.  Time: O(compile).  Space: O(1).
	build_program() {
		env ${2:+CUDA_NATIVE_CLANG="$2"} PATH="$SDK/bin:$PATH" "$SDK/bin/clang++" -O2 -Werror -x cuda \
		    --cuda-path="$SDK" --cuda-gpu-arch=sm_120 --cuda-include-ptx=sm_120 \
		    "$K/launch_libcudart.cu" -L"$O/libcudart" -lcudart \
		    -Wl,-rpath,"$O/libcudart" -Wl,-rpath,"$O/libcuda" \
		    -o "$1" >"$1.log" 2>&1
	}
	build_program "$W/launch_libcudart"
	rc=$?
	expect_rc "the CUDA program links against the runtime" "$rc" 0
	[ "$rc" -eq 0 ] || sed -n '1,60p' "$W/launch_libcudart.log"
	if [ "$rc" -eq 0 ]; then
		env CUDA_NATIVE_BACKEND=fake "$W/launch_libcudart" \
		    >"$W/launch.out" 2>"$W/launch.err"
		rc=$?
		expect_rc "the CUDA program runs" "$rc" 0
		cat "$W/launch.out"
		grep -qx 'kernels=1' "$W/launch.out"
		rc=$?
		expect_rc "the fat binary registered its one kernel" "$rc" 0
		grep -qx 'found=1' "$W/launch.out"
		rc=$?
		expect_rc "the kernel is found by its host stub" "$rc" 0
		grep -q '^name=.*vadd' "$W/launch.out"
		rc=$?
		expect_rc "the registered kernel carries its name" "$rc" 0
		grep -qx 'memory=0' "$W/launch.out"
		rc=$?
		expect_rc "the program moves memory through the device" "$rc" 0
		grep -qx 'roundtrip=1' "$W/launch.out"
		rc=$?
		expect_rc "the bytes come back from the device as they went in" "$rc" 0
		grep -qx 'launch=0' "$W/launch.out"
		rc=$?
		expect_rc "cudaLaunchKernel runs the registered kernel through libcuda" "$rc" 0
		grep -qx 'chevron=0' "$W/launch.out"
		rc=$?
		expect_rc "the <<<>>> launch runs the registered kernel through libcuda" "$rc" 0
		# The fake provider runs no device code: the program
		# makes no claim about a result of the kernel.
		! grep -qi 'the kernel ran' "$W/launch.out"
		rc=$?
		expect_rc "the program claims no result of a kernel" "$rc" 0
	fi
	# The other clang: the SDK has its libdevice too, and the program built
	# with it links and runs the same way.
	llvm_major=
	[ -x "$LLVM/bin/clang++" ] &&
	    llvm_major=$("$LLVM/bin/clang++" --version | sed -n 's/.*clang version \([0-9][0-9]*\)\..*/\1/p' | sed -n 1p)
	if [ -n "$llvm_major" ] && [ "$llvm_major" != "$sdk_major" ]; then
		[ -f "$SDK/nvvm/libdevice/$llvm_major/libdevice.10.bc" ] &&
		    [ -f "$SDK/nvvm/libdevice/$sdk_major/libdevice.10.bc" ]
		expect_rc "the SDK has a libdevice for clang $sdk_major and for clang $llvm_major" "$?" 0
		build_program "$W/launch_other" "$LLVM/bin/clang++"
		rc=$?
		expect_rc "the CUDA program links against the runtime with clang $llvm_major" "$rc" 0
		[ "$rc" -eq 0 ] || sed -n '1,30p' "$W/launch_other.log"
		env CUDA_NATIVE_BACKEND=fake "$W/launch_other" >"$W/other.out" 2>&1 &&
		    grep -qx 'kernels=1' "$W/other.out" && grep -qx 'launch=0' "$W/other.out"
		expect_rc "the clang $llvm_major program registers its kernel and launches it" "$?" 0
		# A bare clang given the SDK root gets the libdevice of the SDK's
		# own clang: the SDK says so by name, a warning that -Werror turns
		# into the error that stops the compile instead of a layout error.
		PATH="$SDK/bin:$PATH" "$LLVM/bin/clang++" -O2 -Werror -x cuda --cuda-path="$SDK" \
		    --cuda-gpu-arch=sm_120 -c "$K/launch_libcudart.cu" -o "$W/bare.o" >"$W/bare.log" 2>&1
		rc=$?
		[ "$rc" -ne 0 ] && grep -q "cuda-native: clang $llvm_major is compiling against the libdevice of clang $sdk_major" "$W/bare.log" &&
		    grep -q "libexec/cuda-native/clang/$llvm_major" "$W/bare.log" && ! grep -q 'different data layouts' "$W/bare.log"
		expect_rc "a bare clang $llvm_major given the SDK root under -Werror stops on the named warning, not on a layout error" "$?" 0
		[ "$rc" -ne 0 ] || sed -n '1,10p' "$W/bare.log"
		# Without -Werror the compile goes on as it always did, with the
		# named warning: a kit that built this way keeps building.
		PATH="$SDK/bin:$PATH" "$LLVM/bin/clang++" -O2 -x cuda --cuda-path="$SDK" \
		    --cuda-gpu-arch=sm_120 -c "$K/launch_libcudart.cu" -o "$W/bare-warn.o" >"$W/bare-warn.log" 2>&1
		rc=$?
		[ "$rc" -eq 0 ] && [ -s "$W/bare-warn.o" ] &&
		    grep -q "cuda-native: clang $llvm_major is compiling against the libdevice of clang $sdk_major" "$W/bare-warn.log"
		expect_rc "without -Werror a bare clang $llvm_major given the SDK root still compiles, warned by name" "$?" 0
		[ "$rc" -eq 0 ] || sed -n '1,10p' "$W/bare-warn.log"
	else
		skip "the program with a second clang: no clang of another major in $LLVM/bin"
	fi
	absent_major=98
	# A clang of a major the SDK has no libdevice for (a stub that says it is
	# clang 98, a major no LLVM package has, so the result does not depend on
	# which packages the host holds, and runs the SDK's clang) is refused by
	# the SDK's clang++, naming the clang and the majors the SDK has.
	mkdir -p "$W/clang_absent"
	printf '#!/bin/sh\ncase "$*" in\n*--version*) echo "clang version %s.1.0"; exit 0 ;;\nesac\nexec /usr/bin/clang++ "$@"\n' "$absent_major" >"$W/clang_absent/clang++"
	chmod 755 "$W/clang_absent/clang++"
	build_program "$W/launch_absent" "$W/clang_absent/clang++"
	rc=$?
	[ "$rc" -ne 0 ] && [ ! -e "$W/launch_absent" ] &&
	    grep -qF "$W/clang_absent/clang++ is clang $absent_major" "$W/launch_absent.log" &&
	    grep -q "libdevice only for clang .*$sdk_major" "$W/launch_absent.log"
	expect_rc "a clang $absent_major is refused by name, with the majors the SDK has" "$?" 0
	[ "$rc" -ne 0 ] || sed -n '1,10p' "$W/launch_absent.log"
fi

# ---- the manual and the README -------------------------------------------
mandoc -T lint -W warning "$L/man/libcudart.3" >"$W/mandoc.out" 2>&1
rc=$?
[ "$rc" -eq 0 ] && [ ! -s "$W/mandoc.out" ]
rc=$?
expect_rc "libcudart.3 is mandoc -T lint -W warning clean" "$rc" 0
[ "$rc" -eq 0 ] || sed -n '1,20p' "$W/mandoc.out"
grep -q 'libcudart.so.13' "$L/man/libcudart.3"
rc=$?
expect_rc "the manual names the library it documents" "$rc" 0
grep -q 'cudaErrorNotSupported' "$L/man/libcudart.3" &&
    grep -q 'cudaNativeLastFailureReason' "$L/man/libcudart.3"
rc=$?
expect_rc "the manual names the refusal and the reason of it" "$rc" 0
grep -q 'libcudart' "$SRC/README.md"
rc=$?
expect_rc "the README names the runtime" "$rc" 0
sed -n '/^## libcudart (native CUDA Runtime API)$/,/^## /p' "$SRC/README.md" \
    >"$W/readme-libcudart.md"
grep -q 'libcudart' "$W/readme-libcudart.md"
rc=$?
expect_rc "the README has a section of its own for the runtime" "$rc" 0
! grep -Eq 'Track #[0-9]+' "$W/readme-libcudart.md"
rc=$?
expect_rc "the section of the README carries no Track number" "$rc" 0

# ---- the checks can fail --------------------------------------------------
# A runtime that reports a success it did not achieve is caught by the API
# test: the mutant answers cudaMalloc with a success the driver never gave.
mut_fake_success() {
MM=$W/m-fake-success
rm -rf "$MM"
mkdir -p "$MM"
runtime_copy "$MM/" && cp "$L"/*.h "$L/Version.map" "$L/Makefile" "$MM/"
cp -R "$L/man" "$MM/"
python3 -I - "$MM/cudart_memory.c" <<'PY'
import sys
path = sys.argv[1]
text = open(path).read()
old = "	result = cuMemAlloc(&device_pointer, size);"
new = "	result = CUDA_SUCCESS;"
assert old in text, "the memory module does not hold the driver allocation"
open(path, "w").write(text.replace(old, new, 1))
PY
rc=$?
expect_rc "the runtime that claims a fake success was written" "$rc" 0
if [ "$rc" -eq 0 ]; then
	(cd "$MM" && MAKEOBJDIR="$MM/obj" LIBCUDA_OBJ="$O/libcuda" \
	    SDKINC="$SDKINC" CNFATBIN="$CN/fatbin" make) \
	    >"$MM/build.log" 2>&1
	rc=$?
	expect_rc "the runtime that claims a fake success builds" "$rc" 0
	if [ "$rc" -eq 0 ]; then
		env LD_LIBRARY_PATH="$MM/obj:$O/libcuda" CUDA_NATIVE_BACKEND=fake \
		    "$API" memory >"$MM/out" 2>&1
		rc=$?
		if [ "$rc" -ne 0 ]; then
			ok "the API test catches a runtime that claims a fake success"
		else
			bad "the API test catches a runtime that claims a fake success"
			sed -n '1,20p' "$MM/out"
		fi
	fi
fi

}
job "mut_fake_success" mut_fake_success
# A runtime whose error state is shared by every thread is caught: the
# error of one thread is the error of the other.
mut_shared_error() {
MT=$W/m-shared-error
rm -rf "$MT"
mkdir -p "$MT"
runtime_copy "$MT/" && cp "$L"/*.h "$L/Version.map" "$L/Makefile" "$MT/"
cp -R "$L/man" "$MT/"
python3 -I - "$MT/cudart_error.c" <<'PY'
import sys
path = sys.argv[1]
text = open(path).read()
old = "static _Thread_local cudaError_t thread_error = cudaSuccess;"
new = "static cudaError_t thread_error = cudaSuccess;"
assert old in text, "the error module does not hold the thread-local error"
open(path, "w").write(text.replace(old, new, 1))
PY
rc=$?
expect_rc "the runtime with a shared error state was written" "$rc" 0
if [ "$rc" -eq 0 ]; then
	(cd "$MT" && MAKEOBJDIR="$MT/obj" LIBCUDA_OBJ="$O/libcuda" \
	    SDKINC="$SDKINC" CNFATBIN="$CN/fatbin" make) \
	    >"$MT/build.log" 2>&1
	rc=$?
	expect_rc "the runtime with a shared error state builds" "$rc" 0
	if [ "$rc" -eq 0 ]; then
		env LD_LIBRARY_PATH="$MT/obj:$O/libcuda" CUDA_NATIVE_BACKEND=fake \
		    "$API" thread-errors >"$MT/out" 2>&1
		rc=$?
		if [ "$rc" -ne 0 ]; then
			ok "the API test catches a runtime with a shared error state"
		else
			bad "the API test catches a runtime with a shared error state"
			sed -n '1,20p' "$MT/out"
		fi
	fi
fi

}
job "mut_shared_error" mut_shared_error
# A runtime that looks a launch up by nothing is caught: the launch of a
# registered kernel must find its kernel.
mut_no_lookup() {
ML=$W/m-no-lookup
rm -rf "$ML"
mkdir -p "$ML"
runtime_copy "$ML/" && cp "$L"/*.h "$L/Version.map" "$L/Makefile" "$ML/"
cp -R "$L/man" "$ML/"
python3 -I - "$ML" "$L" <<'PY'
import glob, os, re, sys
# The file that holds the lookup of a kernel is found by the definition of
# the lookup, so that a move of the code does not silently stop the
# mutation.
mutdir, libdir = sys.argv[1], sys.argv[2]
candidates = [p for p in sorted(glob.glob(os.path.join(libdir, "*.c")))
              if re.search(r"(?m)^cudart_kernel_lookup\(", open(p).read())]
assert len(candidates) == 1, \
    "the lookup of a kernel is not in one file: %s" % candidates
path = os.path.join(mutdir, os.path.basename(candidates[0]))
text = open(path).read()
old = "		if (kernel->host_stub == host_stub) {"
new = "		if (0) {"
assert old in text, "the registration module does not look the host stub up"
open(path, "w").write(text.replace(old, new, 1))
PY
rc=$?
expect_rc "the runtime that looks no launch up was written" "$rc" 0
if [ "$rc" -eq 0 ]; then
	(cd "$ML" && MAKEOBJDIR="$ML/obj" LIBCUDA_OBJ="$O/libcuda" \
	    SDKINC="$SDKINC" CNFATBIN="$CN/fatbin" make) \
	    >"$ML/build.log" 2>&1
	rc=$?
	expect_rc "the runtime that looks no launch up builds" "$rc" 0
	if [ "$rc" -eq 0 ]; then
		env LD_LIBRARY_PATH="$ML/obj:$O/libcuda" CUDA_NATIVE_BACKEND=fake \
		    "$API" registration >"$ML/out" 2>&1
		rc=$?
		if [ "$rc" -ne 0 ]; then
			ok "the API test catches a runtime that looks no launch up"
		else
			bad "the API test catches a runtime that looks no launch up"
			sed -n '1,20p' "$ML/out"
		fi
	fi
fi

}
job "mut_no_lookup" mut_no_lookup
# More runtimes that must be caught.  Each mutant is one edit of the source;
# the sources are compiled into the launch test, which must fail on it.
mutant_launch() { job "mutant $1" mutant_launch_run "$@"; }
mutant_launch_run() {	# mutant_launch NAME FILE OLD NEW MODE DESCRIPTION
	_dir=$W/m-$1
	rm -rf "$_dir"
	mkdir -p "$_dir"
	runtime_copy "$_dir/" && cp "$L"/*.h "$_dir/"
	python3 -I -c '
import sys
path, old, new = sys.argv[1:4]
text = open(path).read()
assert old in text, "the source does not hold: " + old
open(path, "w").write(text.replace(old, new, 1))
' "$_dir/$2" "$3" "$4"
	rc=$?
	expect_rc "the runtime with $6 was written" "$rc" 0
	[ "$rc" -eq 0 ] || return
	cc $CFLAGS -DCUDA_NATIVE_TESTING -pthread -I"$O/libcuda" \
	    -I"$SRC/lib/libcuda" -I"$SRC/lib/libnvrm/include" -I"$_dir" \
	    -I"$SDKINC" -I"$CN/fatbin" "$T/launch_test.c" \
	    $LIBCUDA_SRCS $(runtime_sources_in "$_dir") \
	    $CONTAINER_SRCS -lmd -lthr -o "$_dir/launch_test" >"$_dir/build.log" 2>&1
	rc=$?
	expect_rc "the runtime with $6 builds" "$rc" 0
	[ "$rc" -eq 0 ] || { sed -n '1,20p' "$_dir/build.log"; return; }
	env CUDA_NATIVE_BACKEND=fake CUDA_NATIVE_FAKE_PROFILE=gb206,gb10 \
	    "$_dir/launch_test" "$5" >"$_dir/out" 2>&1
	rc=$?
	if [ "$rc" -ne 0 ]; then
		ok "the launch test catches the runtime with $6"
	else
		bad "the launch test catches the runtime with $6"
	fi
}
mutant_launch no-sticky cudart_error.c \
    "	return (error == cudaErrorLaunchFailure ||
	    error == cudaErrorLaunchTimeout || error == cudaErrorIllegalAddress);" \
    "	(void)error;
	return (0);" sticky "no sticky error"
mutant_launch ignored-launch cudart_launch.c \
    "	if (result != CUDA_SUCCESS)
		return (cudart_driver_fail(result,
		    \"the driver refused or failed the launch\"));" \
    "	(void)result;" nonsticky "a launch that ignores the answer of the driver"
mutant_launch wrong-block cudart_launch.c \
    "    blockDim.x, blockDim.y, blockDim.z, (unsigned int)sharedMem, stream," \
    "    1, blockDim.y, blockDim.z, (unsigned int)sharedMem, stream," vecadd "a launch that drops the block shape"
# A runtime that does not check a copy kind is caught by the API test.
mut_no_kind() {
MK=$W/m-no-kind-check
rm -rf "$MK"
mkdir -p "$MK"
runtime_copy "$MK/" && cp "$L"/*.h "$L/Version.map" "$L/Makefile" "$MK/"
cp -R "$L/man" "$MK/"
python3 -I -c '
import sys
path = sys.argv[1]
text = open(path).read()
old = "\tstatus = copy_kind(dst, src, &kind);\n"
assert old in text, "the memory module does not check the kind"
open(path, "w").write(text.replace(old, "\t(void)copy_kind(dst, src, &kind);\n\tstatus = cudaSuccess;\n", 1))
' "$MK/cudart_memory.c"
rc=$?
expect_rc "the runtime that checks no copy kind was written" "$rc" 0
if [ "$rc" -eq 0 ]; then
	(cd "$MK" && MAKEOBJDIR="$MK/obj" LIBCUDA_OBJ="$O/libcuda" \
	    SDKINC="$SDKINC" CNFATBIN="$CN/fatbin" make) >"$MK/build.log" 2>&1
	rc=$?
	expect_rc "the runtime that checks no copy kind builds" "$rc" 0
	if [ "$rc" -eq 0 ]; then
		env LD_LIBRARY_PATH="$MK/obj:$O/libcuda" CUDA_NATIVE_BACKEND=fake \
		    "$API" memory-errors >"$MK/out" 2>&1
		rc=$?
		if [ "$rc" -ne 0 ]; then
			ok "the API test catches a runtime that checks no copy kind"
		else
			bad "the API test catches a runtime that checks no copy kind"
		fi
	fi
fi

}
job "mut_no_kind" mut_no_kind
jobs_flush
printf 'passed: %d failed: %d skipped: %d\n' "$PASS" "$FAIL" "$SKIP"
[ "$FAIL" -eq 0 ] || exit 1
exit 0
