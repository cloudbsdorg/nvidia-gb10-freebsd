// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// nanosleep_sm60_negative.cu - a device compile that must be refused
// (Track #2433).  The PTX ISA has no nanosleep instruction below sm_70, so
// a kernel that calls __nanosleep for sm_60 does not compile, with a message
// that says why, and is not given a call that sleeps for nothing.
#include <cuda_runtime.h>

extern "C" __global__ void k_nanosleep(unsigned int ns)
{
	__nanosleep(ns);
}
