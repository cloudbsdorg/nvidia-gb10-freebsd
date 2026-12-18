#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
mode=${1:-host}
case "$mode" in
host) ;;
fake|device) : "${CUDA_NATIVE_SDK:?set CUDA_NATIVE_SDK for device compilation}" ;;
*) printf 'usage: %s [host|fake|device]\n' "$0" >&2; exit 2 ;;
esac
work=$(mktemp -d "$TMPDIR/cublas-hgemm.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
lt="$work/lt"
blas="$work/blas"
include="$root/lib/cuda-native/sdk/include"
source="$root/tests/libcublas/hgemm_test.c"
mkdir "$lt" "$blas"
env MAKEOBJDIR="$lt" make -C "$root/lib/libcublas/lt" -j4 all CUDA_NATIVE_SDK=

case "$mode" in
host)
    env MAKEOBJDIR="$blas" LT_OBJ="$lt" \
        make -C "$root/lib/libcublas" -j4 all CUDA_NATIVE_SDK=
    cc -std=c11 -Wall -Wextra -Werror -I"$include" "$source" \
        "$blas/libcublas.so.13" "$lt/libcublasLt.so.13" \
        -Wl,-rpath,"$blas" -Wl,-rpath,"$lt" -o "$work/hgemm"
    LD_LIBRARY_PATH="$blas:$lt" CUBLAS_NATIVE_BACKEND=host "$work/hgemm"
    printf 'ok   all Hgemm forms used half scalars and preserved padding\n'
    ;;
fake|device)
    sdk_lib="$CUDA_NATIVE_SDK/lib64"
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
        chmod 755 "$work/compiler/nvptx-compile"
        export CUDA_NATIVE_PTX_COMPILER="$work/compiler/nvptx-compile"
        export GOLDEN_IMG="$root/tests/data/ptxas/vector_add.sm120.nvptximg"
    fi
    env MAKEOBJDIR="$blas" LT_OBJ="$lt" make -C "$root/lib/libcublas" -j4 all \
        CUDA_NATIVE_SDK="$CUDA_NATIVE_SDK"
    cc -std=c11 -Wall -Wextra -Werror -DTEST_HGEMM_DEVICE -I"$include" "$source" \
        "$blas/libcublas.so.13" "$lt/libcublasLt.so.13" "$sdk_lib/libcudart.so.13" \
        -Wl,-rpath,"$blas" -Wl,-rpath,"$lt" -Wl,-rpath,"$sdk_lib" -o "$work/hgemm"
    ld_path="$blas:$lt:$sdk_lib"
    driver="${CUDA_NATIVE_DRIVER_LIBRARY:-$sdk_lib/libcuda.so.1}"
    if [ "$mode" = device ]; then
        LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
            CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND=nvrm "$work/hgemm"
        printf 'ok   all Hgemm forms produced binary16 output on the device\n'
    else
        LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
            CUDA_NATIVE_STUB_TRACE="$work/launch.trace" CUBLAS_NATIVE_BACKEND=device \
            CUDA_NATIVE_BACKEND=fake "$work/hgemm" fake
        awk -v forms=3 '
            /"event":"launch"/ { count++; if (/"status":0/) accepted++ }
            END {
                printf "Hgemm fake provider accepted %d of %d launches (expected %d)\n",
                    accepted, count, forms;
                exit !(count == forms && accepted == forms)
            }' "$work/launch.trace"
    fi
    ;;
esac
