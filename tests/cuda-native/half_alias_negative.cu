// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// half_alias_negative.cu - a compile that must fail (Track #2433).  With
// __CUDA_NO_HALF_CONVERSIONS__ defined the float constructor of __half is
// gone, so make_half2 of two floats has no candidate; the names half and
// half2 stay.  If it ever compiles, make_half2 has grown a float overload
// that the opt-out macro does not take away.

#include <cuda_fp16.h>

int main(void)
{
	half2 p = make_half2(1.0f, 2.0f);
	__half2_raw raw = p;

	return (int)raw.x;
}
