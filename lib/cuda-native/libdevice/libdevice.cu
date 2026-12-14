// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// libdevice.cu - cuda-native SDK (Track #2380, #2433).  mksdk.sh compiles
// this file with the clang that will link it into every device compile
// (nvvm/libdevice/libdevice.10.bc, found by clang's -mlink-builtin-bitcode),
// so the bitcode and the user's code agree on the data layout by
// construction; no llvm-as is needed.
//
// One translation unit of parts, one directory per domain (design: the
// cuda-native SDK consult, section 2.4).  Every __nv_* function clang 21's
// __clang_cuda_libdevice_declares.h declares is defined by one of them
// (tests/data/libdevice/pending.names, which the suite compares with the names
// still undefined, is empty); the
// same parts are built as host C++ by the ULP suite (tests/libdevice_test.sh).
// Contraction is off: the double-double code depends on every a*b+c being the
// rounding the source says.
#pragma clang fp contract(off)
#include "prim.h"

#include "int/bits.inc"
#include "int/simd.inc"
#include "convert/arith.inc"
#include "convert/cvt.inc"
#include "convert/bitcast.inc"
#include "fp64/dd.inc"
#include "fp64/tables.inc"
#include "fp64/exp_log.inc"
#include "fp64/trig_reduce.inc"
#include "fp64/trig.inc"
#include "fp64/hyper.inc"
#include "fp64/roots.inc"
#include "fp64/erf.inc"
#include "fp64/gamma.inc"
#include "fp64/bessel.inc"
#include "fp64/basic.inc"
#include "fp32/basic.inc"
#include "fp32/float.inc"
#include "fp32/fast.inc"
