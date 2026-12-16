/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * prim.h - what every libdevice part (the .inc files under libdevice/<domain>)
 * is written against (Track #2433, S4b).  The parts are plain C++ over three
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

typedef unsigned int cn_u32;
typedef int cn_s32;
typedef unsigned long long cn_u64;
typedef long long cn_s64;

#endif /* CN_LIBDEVICE_PRIM_H_ */
