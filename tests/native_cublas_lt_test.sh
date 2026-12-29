#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause
# Exercise native cuBLASLt attributes and scaled FP8 and FP4 matmul.

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
work=$(mktemp -d "$TMPDIR/cublas-lt.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM

env MAKEOBJDIR="$work" make -C "$root/lib/libcublas/lt" -j4 all \
    CUDA_NATIVE_SDK=
cc -std=c11 -Wall -Wextra -Werror -I"$root/lib/cuda-native/sdk/include" \
    "$root/tests/libcublas/lt_attributes_test.c" "$work/libcublasLt.so.13" \
    -o "$work/lt_attributes"
LD_LIBRARY_PATH="$work" "$work/lt_attributes"

cc -std=c11 -Wall -Wextra -Werror -I"$root/lib/cuda-native/sdk/include" \
    "$root/tests/libcublas/lt_transform_desc_test.c" "$work/libcublasLt.so.13" \
    -o "$work/lt_transform_desc"
LD_LIBRARY_PATH="$work" "$work/lt_transform_desc"
printf 'ok   cuBLASLt transform descriptor lifecycle and attributes\n'

cc -std=c11 -Wall -Wextra -Werror -I"$root/lib/cuda-native/sdk/include" \
    "$root/tests/libcublas/lt_algo_test.c" "$work/libcublasLt.so.13" \
    -o "$work/lt_algo"
LD_LIBRARY_PATH="$work" CUBLAS_NATIVE_BACKEND=host "$work/lt_algo"
LD_LIBRARY_PATH="$work" CUBLAS_NATIVE_BACKEND=device "$work/lt_algo" unavailable
printf 'ok   cuBLASLt algorithm discovery, initialization and compatibility\n'

cc -std=c11 -Wall -Wextra -Werror -I"$root/lib/cuda-native/sdk/include" \
    "$root/tests/libcublas/lt_algo_attributes_test.c" "$work/libcublasLt.so.13" \
    -o "$work/lt_algo_attributes"
LD_LIBRARY_PATH="$work" CUBLAS_NATIVE_BACKEND=host "$work/lt_algo_attributes"
printf 'ok   cuBLASLt algorithm capabilities and configuration\n'

cc -std=c11 -Wall -Wextra -Werror -I"$root/lib/cuda-native/sdk/include" \
    "$root/tests/libcublas/lt_fp8_test.c" "$work/libcublasLt.so.13" \
    -o "$work/lt_fp8"
LD_LIBRARY_PATH="$work" CUBLAS_NATIVE_BACKEND=host "$work/lt_fp8"
LD_LIBRARY_PATH="$work" CUBLAS_NATIVE_BACKEND=device "$work/lt_fp8" unavailable
printf 'ok   FP8 tensor scaling and BF16/FP32 output on the host\n'

cc -std=c11 -Wall -Wextra -Werror -I"$root/lib/cuda-native/sdk/include" \
    "$root/tests/libcublas/lt_fp4_test.c" "$work/libcublasLt.so.13" \
    -o "$work/lt_fp4"
LD_LIBRARY_PATH="$work" CUBLAS_NATIVE_BACKEND=host "$work/lt_fp4"
printf 'ok   FP4 block scaling and FP32/FP16/BF16 output on the host\n'

cc -std=c11 -Wall -Wextra -Werror -I"$root/lib/cuda-native/sdk/include" \
    "$root/tests/libcublas/lt_algo_check_test.c" "$work/libcublasLt.so.13" \
    -o "$work/lt_algo_check"
LD_LIBRARY_PATH="$work" CUBLAS_NATIVE_BACKEND=host "$work/lt_algo_check"
LD_LIBRARY_PATH="$work" "$work/lt_algo_check" unavailable
printf 'ok   algorithm check and configuration queries on the host\n'

# Pass "device" on GB10 to use the native compiler and verify arithmetic.
mode=${1:-fake}
case $mode in
fake) ;;
device) : "${CUDA_NATIVE_SDK:?set CUDA_NATIVE_SDK for the device test}" ;;
*) printf 'usage: %s [fake|device]\n' "$0" >&2; exit 2 ;;
esac

if [ -n "${CUDA_NATIVE_SDK:-}" ]; then
    mkdir "$work/device"
    if [ "$mode" = fake ]; then
        mkdir "$work/compiler"
        cat > "$work/compiler/nvptx-compile" <<'COMPILER'
#!/bin/sh
case $1 in
--help) echo "usage: nvptx-compile --sm N"; exit 0 ;;
esac
cat >/dev/null
cat "$GOLDEN_IMG"
COMPILER
        chmod +x "$work/compiler/nvptx-compile"
        GOLDEN_IMG="$root/tests/data/ptxas/vector_add.sm120.nvptximg"
        CUDA_NATIVE_PTX_COMPILER="$work/compiler/nvptx-compile"
        export GOLDEN_IMG CUDA_NATIVE_PTX_COMPILER
    fi
    env MAKEOBJDIR="$work/device" make -C "$root/lib/libcublas/lt" -j4 all \
        CUDA_NATIVE_SDK="$CUDA_NATIVE_SDK"
    cc -std=c11 -Wall -Wextra -Werror -I"$root/lib/cuda-native/sdk/include" \
        "$root/tests/libcublas/lt_fp8_device_test.c" \
        "$work/device/libcublasLt.so.13" "$CUDA_NATIVE_SDK/lib64/libcudart.so.13" \
        -Wl,-rpath,"$work/device" -Wl,-rpath,"$CUDA_NATIVE_SDK/lib64" \
        -o "$work/lt_fp8_device"
    cc -std=c11 -Wall -Wextra -Werror -DTEST_FP4_DEVICE \
        -I"$root/lib/cuda-native/sdk/include" "$root/tests/libcublas/lt_fp4_test.c" \
        "$work/device/libcublasLt.so.13" "$CUDA_NATIVE_SDK/lib64/libcudart.so.13" \
        -Wl,-rpath,"$work/device" -Wl,-rpath,"$CUDA_NATIVE_SDK/lib64" \
        -o "$work/lt_fp4_device"
    ld_path="$work/device:$CUDA_NATIVE_SDK/lib64"
    driver="${CUDA_NATIVE_DRIVER_LIBRARY:-$CUDA_NATIVE_SDK/lib64/libcuda.so.1}"
    if [ "$mode" = device ]; then
        LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
            CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND=nvrm \
            "$work/lt_fp8_device"
        printf 'ok   FP8 tensor scaling and BF16/FP32 output on the device\n'
        LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
            CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND=nvrm \
            "$work/lt_fp4_device"
        printf 'ok   FP4 block scaling and FP32/FP16/BF16 output on the device\n'
    else
        for fmt in fp8 fp4; do
            case "$fmt" in
            fp8) expected_launches=2 ;;
            fp4) expected_launches=3 ;;
            esac
            LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
                CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND=fake \
                CUDA_NATIVE_STUB_TRACE="$work/$fmt.trace" "$work/lt_${fmt}_device" fake
            awk -v fmt="$fmt" -v expected="$expected_launches" '
                /"event":"launch"/ { count++; if (/"status":0/) successful++ }
                END {
                    printf "%s fake provider accepted %d of %d launches (expected %d)\n",
                        toupper(fmt), successful, count, expected;
                    exit !(count == expected && successful == expected)
                }' "$work/$fmt.trace"
        done
    fi
fi
