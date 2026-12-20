#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-2-Clause

set -eu
mode=${1:-host}
group=${2:-all}
usage()
{
    printf 'usage: %s [host|fake|device] [all|real-syrk|complex-syrk|herk|complex-syrk-ex]\n' "$0" >&2
    exit 2
}

case $mode in
host|fake|device) ;;
*) usage ;;
esac
case $group in
all|real-syrk|complex-syrk|herk|complex-syrk-ex) ;;
*) usage ;;
esac
[ "$#" -le 2 ] || usage

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
: "${TMPDIR:?set TMPDIR to the assigned scratch directory}"
: "${CXX:=c++}"
case $mode in
host) sdk= ;;
fake|device) sdk=${CUDA_NATIVE_SDK:?set the native SDK} ;;
esac

work=$(mktemp -d "$TMPDIR/cublas-rankk.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
blas="$work/blas"
lt="$work/lt"
mkdir "$lt" "$blas"

if [ "$mode" = fake ]; then
    export GOLDEN_IMG="$root/tests/data/ptxas/vector_add.sm120.nvptximg"
    export CUDA_NATIVE_PTX_COMPILER="$work/nvptx-compile"
    cat > "$CUDA_NATIVE_PTX_COMPILER" <<'WRAPPER'
#!/bin/sh
case $1 in
--help) echo 'usage: nvptx-compile --sm N'; exit 0 ;;
esac
cat >/dev/null
cat "$GOLDEN_IMG"
WRAPPER
    chmod 755 "$CUDA_NATIVE_PTX_COMPILER"
fi

env MAKEOBJDIR="$lt" make -C "$root/lib/libcublas/lt" -j4 all CUDA_NATIVE_SDK=
env MAKEOBJDIR="$blas" LT_OBJ="$lt" make -C "$root/lib/libcublas" -j4 all \
    CUDA_NATIVE_SDK="$sdk"

run_case()
{
    api=$1
    shift
    case $api in
    CsyrkEx) fixture=csyrk_ex_test.cc ;;
    *) fixture=rankk_test.cc ;;
    esac
    bin="$work/rankk-$api"
    ld_path="$blas:$lt"
    set -- "$@" "$blas/libcublas.so.13" "$lt/libcublasLt.so.13"
    if [ "$mode" != host ]; then
        driver="${CUDA_NATIVE_DRIVER_LIBRARY:-$sdk/lib64/libcuda.so.1}"
        ld_path="$ld_path:$sdk/lib64"
        set -- "$@" "$sdk/lib64/libcudart.so.13" -DRANKK_TEST_DEVICE
    fi
    "$CXX" -std=c++20 -Wall -Wextra -Werror "-DRANKK_ENTRY=cublas$api" \
        -isystem "$root/lib/cuda-native/sdk/include" \
        "$root/tests/libcublas/$fixture" "$@" -o "$bin"
    case $mode in
    host)
        LD_LIBRARY_PATH="$ld_path" CUBLAS_NATIVE_BACKEND=host "$bin"
        ;;
    fake)
        trace="$work/$api.trace"
        LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
            CUDA_NATIVE_STUB_TRACE="$trace" CUBLAS_NATIVE_BACKEND=device \
            CUDA_NATIVE_BACKEND=fake "$bin" fake
        expected_launches=$(LD_LIBRARY_PATH="$ld_path" "$bin" --launch-count)
        if ! awk -v expected="$expected_launches" '
            /"event":"launch"/ { if (/"status":0/) accepted++; else refused++ }
            END {
                printf "%d rank-k launches accepted, %d refused\n", accepted, refused;
                exit !(accepted == expected && refused == 1)
            }
        ' "$trace"; then
            printf '%s expected %d accepted launches and one refusal. Trace follows.\n' \
                "$api" "$expected_launches" >&2
            cat "$trace" >&2
            exit 1
        fi
        ;;
    device)
        LD_LIBRARY_PATH="$ld_path" CUDA_NATIVE_DRIVER_LIBRARY="$driver" \
            CUBLAS_NATIVE_BACKEND=device CUDA_NATIVE_BACKEND=nvrm "$bin"
        ;;
    esac
    printf 'ok   %s (%s)\n' "$api" "$mode"
}

case $group in
all|real-syrk)
    run_case Ssyrk -DTEST_FLOAT
    run_case Dsyrk -DTEST_DOUBLE
    ;;
esac
case $group in
all|complex-syrk)
    run_case Csyrk -DTEST_COMPLEX
    run_case Zsyrk -DTEST_COMPLEX_DOUBLE
    ;;
esac
case $group in
all|herk)
    run_case Cherk -DTEST_COMPLEX -DTEST_HERMITIAN
    run_case Zherk -DTEST_COMPLEX_DOUBLE -DTEST_HERMITIAN
    ;;
esac
case $group in
all|complex-syrk-ex)
    run_case CsyrkEx
    ;;
esac
