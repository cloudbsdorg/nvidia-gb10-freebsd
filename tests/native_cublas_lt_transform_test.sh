#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
mode=${1:-host}
case "$mode" in
host) sdk= ;;
fake|fake-arch-mismatch|device) sdk=${CUDA_NATIVE_SDK:?set CUDA_NATIVE_SDK to the native SDK} ;;
*) printf 'usage: %s [host|fake|fake-arch-mismatch|device]\n' "$0" >&2; exit 2 ;;
esac
work=$(mktemp -d "$TMPDIR/cublas-lt-transform.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM

if [ "$mode" = fake ] || [ "$mode" = fake-arch-mismatch ]; then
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

inc=$root/lib/cuda-native/sdk/include
if [ "$mode" = fake-arch-mismatch ]; then
    # Build an sm_120 cubin without a PTX fallback for the fake sm_121 device.
    set -- "CUDAFLAGS=-x cuda --cuda-path=$sdk --cuda-gpu-arch=sm_120 -O2 -Wno-unknown-cuda-version -Wall -Wextra -Werror -I$inc"
else
    set --
fi
env MAKEOBJDIR="$work" make -C "$root/lib/libcublas/lt" -j4 all \
    CUDA_NATIVE_SDK="$sdk" "$@"

case "$mode" in
host)
    cc -std=c11 -Wall -Wextra -Werror -I"$inc" \
        "$root/tests/libcublas/lt_transform_host_test.c" "$work/libcublasLt.so.13" \
        -o "$work/lt_transform"
    LD_LIBRARY_PATH="$work" CUBLAS_NATIVE_BACKEND=host "$work/lt_transform"
    LD_LIBRARY_PATH="$work" CUBLAS_NATIVE_BACKEND=device "$work/lt_transform" unavailable
    printf 'ok   cuBLASLt matrix transform arithmetic and argument checks\n'
    exit
    ;;
esac

cc -std=c11 -Wall -Wextra -Werror -I"$inc" \
    "$root/tests/libcublas/lt_transform_device_test.c" "$work/libcublasLt.so.13" \
    "$sdk/lib64/libcudart.so.13" -o "$work/lt_transform"
ld_path="$work:$sdk/lib64"
driver="${CUDA_NATIVE_DRIVER_LIBRARY:-$sdk/lib64/libcuda.so.1}"
if [ "$mode" = device ]; then
    LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
        CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND=nvrm "$work/lt_transform"
    printf 'ok   cuBLASLt matrix transform arithmetic on the device\n'
elif [ "$mode" = fake-arch-mismatch ]; then
    LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
        CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND=fake \
        CUDA_NATIVE_FAKE_PROFILE=gb10 "$work/lt_transform" arch-mismatch
    printf 'ok   cuBLASLt matrix transform reports an incompatible kernel image\n'
else
    LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
        CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND=fake \
        CUDA_NATIVE_STUB_TRACE="$work/transform.trace" "$work/lt_transform" fake
    expected_launches=3
    awk -v expected="$expected_launches" '
        /"event":"launch"/ && /"status":0/ { successful++ }
        END {
            printf "Matrix transform fake provider accepted %d launches (expected %d)\n",
                successful, expected;
            exit !(successful == expected);
        }' "$work/transform.trace"
fi
