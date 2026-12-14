// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// optout_negative.cu - a compile that must fail (Track #2433).  With
// __CUDA_NO_HALF_CONVERSIONS__ and __CUDA_NO_BFLOAT16_CONVERSIONS__ defined,
// the float constructors are gone, so each line below has no candidate.  If
// it ever compiles, the opt-out macro has stopped taking the conversions
// away.

#include <cuda_bf16.h>
#include <cuda_fp16.h>

int main(void)
{
	__half h(1.0f);
	__nv_bfloat16 b(1.0f);

	return (int)(h.__x + b.__x);
}
