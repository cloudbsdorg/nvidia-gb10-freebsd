// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// optout_positive.cu - the compile that must still work (Track #2433).  With
// the conversion opt-out macros defined, a value built from its family's raw
// view is still accepted: the macros take the numeric conversions away, not
// the type.

#include <cuda_bf16.h>
#include <cuda_fp16.h>

int main(void)
{
	__half_raw hr;
	__nv_bfloat16_raw br;

	hr.x = 0x3C00;
	br.x = 0x3F80;

	__half h(hr);
	__nv_bfloat16 b(br);

	return (int)(h.__x + b.__x);
}
