#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
scratch=$(mktemp -d "${TMPDIR:-$root}/usage.XXXXXXXX")
trap 'rm -rf "$scratch"' EXIT
sdk=${1:-$scratch/sdk}
if [ "$#" -eq 0 ]; then
    sh "$root/lib/cuda-native/mklibs.sh" "$scratch/libs"
    CUDA_NATIVE_LIBDIR="$scratch/libs" sh "$root/lib/cuda-native/mksdk.sh" "$sdk"
fi
cat >"$scratch/check.cu" <<'SRC'
#include <cublas_v2.h>
#include <cuda.h>
using DeviceGet = CUresult (CUDAAPI *)(CUdevice *, int);
DeviceGet get_device = cuDeviceGet;
void CUDART_CB callback(void *) {}
cudaError_t allocate(int **p) { return cudaHostAlloc(p, sizeof(**p), cudaHostAllocDefault); }
#include <cuda_bf16.h>
#include <cuda_fp16.h>
#include <math_constants.h>
static_assert(CUDART_INF_F == __builtin_inff());
using Create = cublasStatus_t (CUBLASWINAPI *)(cublasHandle_t *);
Create create = cublasCreate_v2;
__global__ void check(unsigned delay, unsigned short *bits)
{
    __nanosleep(delay);
    __half2 pair = __float2half2_rn((float)delay);
    __nv_bfloat162 other = __float2bfloat162_rn((float)delay);
    *bits = __bfloat16_as_ushort(__ushort_as_bfloat16(*bits));
    *bits = __half_as_ushort(__ushort_as_half(*bits));
}
SRC
"$("$sdk/bin/cuda-native-clang")" --cuda-path="$sdk" --cuda-gpu-arch=sm_121 \
    --cuda-device-only -S "$scratch/check.cu" -o "$scratch/check.ptx"
grep -q 'nanosleep.u32' "$scratch/check.ptx"
cat >"$scratch/bits.cpp" <<'SRC'
#include <climits>
#include <cuda_bf16.h>
#include <cuda_fp16.h>

int main()
{
    for (unsigned bits = 0; bits <= USHRT_MAX; ++bits) {
        if (__bfloat16_as_ushort(__ushort_as_bfloat16(bits)) != bits)
            return 1;
        if (__half_as_ushort(__ushort_as_half(bits)) != bits)
            return 1;
    }
    const float value = -1.5f;
    auto halves = __float2half2_rn(value);
    auto bf = __float2bfloat162_rn(value);
    return __half2float(halves.x) != value || __half2float(halves.y) != value ||
        __bfloat162float(bf.x) != value || __bfloat162float(bf.y) != value;
}
SRC
"$("$sdk/bin/cuda-native-clang")" --cuda-path="$sdk" -x cuda --cuda-host-only "$scratch/bits.cpp" -o "$scratch/bits"
"$scratch/bits"
