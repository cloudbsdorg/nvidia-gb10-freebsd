// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// both_test_negative.cu - a compile that must fail (Track #2433).  A bfloat16
// raw view is not a half raw view: the two families' raw types are distinct,
// so this construction has no candidate and the suite expects the compile to
// fail.  If it ever compiles, the raw views have become one type again.

#include <cuda_bf16.h>
#include <cuda_fp16.h>

int main(void)
{
	__half h(__nv_bfloat16_raw{ 0x3F80 });

	return (int)h.__x;
}
