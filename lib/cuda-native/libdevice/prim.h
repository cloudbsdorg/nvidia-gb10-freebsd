/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * prim.h - what every libdevice part (the files under libdevice/<domain>)
 * uses for target-independent arithmetic.  The parts are plain C++ over three
 * things: the C++ language, the compiler builtins for the PTX instructions
 * (__nvvm_add_rm_f, __nvvm_ex2_approx_f and the other rounding forms; each is
 * one PTX instruction, named in the PTX ISA), and the declarations here.
 * Built for the device (libdevice.cu) the builtins are the instructions; built
 * for the host (tests/cuda-native/libdevice_ulp_test.cu, with
 * -DCN_LIBDEVICE_HOST) cuda_native_host_math.h supplies the same names, each
 * modelled to what the PTX ISA documents, so the test runs the same source.
 */
#ifndef CN_LIBDEVICE_PRIM_H_
#define CN_LIBDEVICE_PRIM_H_

#ifdef CN_LIBDEVICE_HOST
#define CN_DEV
#include "cuda_native_host_math.h"
#elif defined(CN_LIBDEVICE_NEUTRAL)
/* mksdk.sh's build: plain C++ for nvptx64, so the module carries no
 * nvvm-reflect-ftz flag (see mksdk.sh).  Every function is device code. */
#define CN_DEV
#elif defined(__CUDA__)
#define CN_DEV __attribute__((device))
#else
#error "libdevice is built as CUDA, as host C++ (-DCN_LIBDEVICE_HOST) or as plain C++ for nvptx64 (-DCN_LIBDEVICE_NEUTRAL, mksdk.sh)"
#endif

/* An exported libdevice entry: C linkage, device code. */
#define CN_FN extern "C" CN_DEV
/* A helper that stays inside the bitcode. */
#define CN_INL static inline CN_DEV __attribute__((always_inline))

/* The four IEEE rounding modes: M(api, nvvm) once per mode, where api is the
 * suffix of the CUDA name (rn, rz, rd, ru) and nvvm the suffix of the builtin
 * (rn, rz, rm, rp: minus and plus infinity). */
#define CN_ROUNDINGS(M) M(rn, rn) M(rz, rz) M(rd, rm) M(ru, rp)

/*
 * The flush-to-zero build.  mksdk.sh builds the parts twice: once as they are
 * and once with CN_LIBDEVICE_FTZ and -fcuda-flush-denormals-to-zero, and the
 * exported __nv_ functions choose between the two with
 * __nvvm_reflect("__CUDA_FTZ") (see mksdk.sh).  The compiler gives the .ftz
 * forms to the single-precision operators of the second build; a builtin
 * names its instruction itself, so here each single-precision builtin the
 * parts call is mapped to its .ftz form (PTX ISA: the .ftz modifier of add,
 * mul, div, rcp, sqrt, fma, ex2, lg2, sin, cos and cvt from or to .f32).
 */
#if defined(CN_LIBDEVICE_FTZ) && !defined(CN_LIBDEVICE_HOST)
#define __nvvm_add_rn_f __nvvm_add_rn_ftz_f
#define __nvvm_add_rz_f __nvvm_add_rz_ftz_f
#define __nvvm_add_rm_f __nvvm_add_rm_ftz_f
#define __nvvm_add_rp_f __nvvm_add_rp_ftz_f
#define __nvvm_mul_rn_f __nvvm_mul_rn_ftz_f
#define __nvvm_mul_rz_f __nvvm_mul_rz_ftz_f
#define __nvvm_mul_rm_f __nvvm_mul_rm_ftz_f
#define __nvvm_mul_rp_f __nvvm_mul_rp_ftz_f
#define __nvvm_div_rn_f __nvvm_div_rn_ftz_f
#define __nvvm_div_rz_f __nvvm_div_rz_ftz_f
#define __nvvm_div_rm_f __nvvm_div_rm_ftz_f
#define __nvvm_div_rp_f __nvvm_div_rp_ftz_f
#define __nvvm_div_approx_f __nvvm_div_approx_ftz_f
#define __nvvm_rcp_rn_f __nvvm_rcp_rn_ftz_f
#define __nvvm_rcp_rz_f __nvvm_rcp_rz_ftz_f
#define __nvvm_rcp_rm_f __nvvm_rcp_rm_ftz_f
#define __nvvm_rcp_rp_f __nvvm_rcp_rp_ftz_f
#define __nvvm_sqrt_rn_f __nvvm_sqrt_rn_ftz_f
#define __nvvm_sqrt_rz_f __nvvm_sqrt_rz_ftz_f
#define __nvvm_sqrt_rm_f __nvvm_sqrt_rm_ftz_f
#define __nvvm_sqrt_rp_f __nvvm_sqrt_rp_ftz_f
#define __nvvm_fma_rn_f __nvvm_fma_rn_ftz_f
#define __nvvm_fma_rz_f __nvvm_fma_rz_ftz_f
#define __nvvm_fma_rm_f __nvvm_fma_rm_ftz_f
#define __nvvm_fma_rp_f __nvvm_fma_rp_ftz_f
#define __nvvm_ex2_approx_f __nvvm_ex2_approx_ftz_f
#define __nvvm_lg2_approx_f __nvvm_lg2_approx_ftz_f
#define __nvvm_sin_approx_f __nvvm_sin_approx_ftz_f
#define __nvvm_cos_approx_f __nvvm_cos_approx_ftz_f
#define __nvvm_f2i_rn __nvvm_f2i_rn_ftz
#define __nvvm_f2i_rz __nvvm_f2i_rz_ftz
#define __nvvm_f2i_rm __nvvm_f2i_rm_ftz
#define __nvvm_f2i_rp __nvvm_f2i_rp_ftz
#define __nvvm_f2ui_rn __nvvm_f2ui_rn_ftz
#define __nvvm_f2ui_rz __nvvm_f2ui_rz_ftz
#define __nvvm_f2ui_rm __nvvm_f2ui_rm_ftz
#define __nvvm_f2ui_rp __nvvm_f2ui_rp_ftz
#define __nvvm_f2ll_rn __nvvm_f2ll_rn_ftz
#define __nvvm_f2ll_rz __nvvm_f2ll_rz_ftz
#define __nvvm_f2ll_rm __nvvm_f2ll_rm_ftz
#define __nvvm_f2ll_rp __nvvm_f2ll_rp_ftz
#define __nvvm_f2ull_rn __nvvm_f2ull_rn_ftz
#define __nvvm_f2ull_rz __nvvm_f2ull_rz_ftz
#define __nvvm_f2ull_rm __nvvm_f2ull_rm_ftz
#define __nvvm_f2ull_rp __nvvm_f2ull_rp_ftz
#define __nvvm_d2f_rn __nvvm_d2f_rn_ftz
#define __nvvm_d2f_rz __nvvm_d2f_rz_ftz
#define __nvvm_d2f_rm __nvvm_d2f_rm_ftz
#define __nvvm_d2f_rp __nvvm_d2f_rp_ftz
#endif

typedef unsigned int cn_u32;
typedef int cn_s32;
typedef unsigned long long cn_u64;
typedef long long cn_s64;

#endif /* CN_LIBDEVICE_PRIM_H_ */
