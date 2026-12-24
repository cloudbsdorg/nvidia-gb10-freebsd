#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
mode=${1:-host}
case $mode in
host) sdk=; fixture=geam_host_test.c ;;
fake|device)
    sdk=${CUDA_NATIVE_SDK:?set CUDA_NATIVE_SDK to the built native SDK}
    fixture=geam_device_test.c
    if [ "$mode" = fake ]; then
        provider=fake
    else
        provider=nvrm
    fi
    ;;
*) printf 'usage: %s [host|fake|device]\n' "$0" >&2; exit 2 ;;
esac

work=$(mktemp -d "$TMPDIR/cublas-geam.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
mkdir "$work/lt" "$work/blas"
blas="$root/lib/libcublas"
inc="$root/lib/cuda-native/sdk/include"
if [ "$mode" = fake ]; then
    export GOLDEN_IMG="$root/tests/data/ptxas/vector_add.sm120.nvptximg"
    export CUDA_NATIVE_PTX_COMPILER="$work/nvptx-compile"
    cat >"$CUDA_NATIVE_PTX_COMPILER" <<'WRAPPER'
#!/bin/sh
case $1 in
--help) echo "usage: nvptx-compile --sm N"; exit 0 ;;
esac
cat >/dev/null
cat "$GOLDEN_IMG"
WRAPPER
    chmod +x "$CUDA_NATIVE_PTX_COMPILER"
fi
env MAKEOBJDIR="$work/lt" make -C "$blas/lt" -j4 all CUDA_NATIVE_SDK="$sdk"
env MAKEOBJDIR="$work/blas" LT_OBJ="$work/lt" \
    make -C "$blas" -j4 all CUDA_NATIVE_SDK="$sdk"

ld_path="$work/blas:$work/lt"
set -- "$work/blas/libcublas.so.13" "$work/lt/libcublasLt.so.13"

# The factor of an operand: the value in device memory when the caller gave
# one, the value on the host otherwise, and nothing when the operand has no
# data.
cc -std=c11 -Wall -Wextra -Werror -I"$blas" -I"$inc" \
    "$root/tests/libcublas/matrix_add_factor_test.c" -o "$work/factor"
"$work/factor"
printf 'ok   the factor of an operand\n'

# The PTX of the device kernels, and what the native PTX compiler says of it.
# It needs the SDK and the compiler; without them the check is skipped, and
# the skip says what to set.
if [ -n "$sdk" ] && [ -n "${NVPTX_COMPILE:-}" ]; then
    CUDA_NATIVE_SDK="$sdk" NVPTX_COMPILE="$NVPTX_COMPILE" \
        sh "$root/tests/libcublas_geam_ptx_check.sh" || exit 1
    printf 'ok   the PTX of the device kernels\n'
else
    printf 'skip the PTX of the device kernels: set CUDA_NATIVE_SDK and NVPTX_COMPILE\n'
fi

if [ "$mode" != host ]; then
    set -- "$@" "$sdk/lib64/libcudart.so.13"
    ld_path="$ld_path:$sdk/lib64"
fi
for kind in 1 2 3 4; do
    cc -std=c11 -Wall -Wextra -Werror -DGEAM_KIND="$kind" -I"$inc" \
        "$root/tests/libcublas/$fixture" "$@" -o "$work/geam"
    if [ "$mode" = host ]; then
        env LD_LIBRARY_PATH="$ld_path" CUBLAS_NATIVE_BACKEND=host "$work/geam"
    else
        trace="$work/geam-$kind.trace"
        driver=${CUDA_NATIVE_DRIVER_LIBRARY:-$sdk/lib64/libcuda.so.1}
        env LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
            CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND="$provider" \
            CUDA_NATIVE_STUB_TRACE="$trace" "$work/geam" "$mode"
        if [ "$mode" = fake ]; then
            awk '/"event":"launch"/ { if (/"status":0/) accepted++; else refused++ }
                END { exit !(accepted == 3 && refused == 1) }' "$trace"
        fi
    fi
    printf 'ok   GEAM kind %d %s\n' "$kind" "$mode"
done
