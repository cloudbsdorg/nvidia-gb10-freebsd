// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// libdevice.cu - cuda-native SDK (Track #2380, #2433).  mksdk.sh compiles
// this file with the clang that will link it into every device compile
// (nvvm/libdevice/libdevice.10.bc, found by clang's -mlink-builtin-bitcode),
// so the bitcode and the user's code agree on the data layout by
// construction; no llvm-as is needed.
//
// There is no math in it yet: the __nv_* functions come from the device
// math library (Track #2433, S4).  Until then a kernel that calls a math
// function leaves an unresolved __nv_* symbol in its PTX.
