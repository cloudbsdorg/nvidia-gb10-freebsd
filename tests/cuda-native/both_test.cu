// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// both_test.cu - both headers in one translation unit (Track #2433).  The two
// families' raw views are distinct types, so their overloads resolve to their
// own family; both_test_negative.cu is the compile that must fail.
//
// Host side only (clang -x cuda --cuda-host-only, linked and run): main()
// checks each family through its own names and prints one "ok" or "FAIL" line
// per check.  It returns the number of failures.

#include <cuda_bf16.h>
#include <cuda_fp16.h>

#include "check.h"

static_assert(!__is_same(__half_raw, __nv_bfloat16_raw),
    "__half_raw and __nv_bfloat16_raw are distinct types");
static_assert(!__is_same(__half2_raw, __nv_bfloat162_raw),
    "__half2_raw and __nv_bfloat162_raw are distinct types");

int main(void)
{
	__half h;
	__half2 p;
	__nv_bfloat16 b;
	__nv_bfloat162 q;
	__half_raw hr;
	__half2_raw pr;
	__nv_bfloat16_raw br;
	__nv_bfloat162_raw qr;

	hr.x = 0x3C00;
	pr.x = 0xC0003C00u;
	br.x = 0x3F80;
	qr.x = 0xC0003F80u;

	h = __half(hr);
	p = __half2(pr);
	b = __nv_bfloat16(br);
	q = __nv_bfloat162(qr);

	bits("__half from its raw view", h.__x, 0x3C00u);
	bits("__nv_bfloat16 from its raw view", b.__x, 0x3F80u);
	bits("__half2 from its raw view", p.x.__x | (p.y.__x << 16),
	    0xC0003C00u);
	bits("__nv_bfloat162 from its raw view", q.x.__x | (q.y.__x << 16),
	    0xC0003F80u);
	bits("__half2float of the half", bits_of_float(__half2float(h)),
	    0x3F800000u);
	bits("__bfloat162float of the bfloat16",
	    bits_of_float(__bfloat162float(b)), 0x3F800000u);
	bits("__low2float of the half pair", bits_of_float(__low2float(p)),
	    0x3F800000u);
	bits("__low2float of the bfloat16 pair",
	    bits_of_float(__low2float(q)), 0x3F800000u);

	printf("both headers: %d passed, %d failed\n", cn_pass, cn_fail);
	return cn_fail > CN_FAIL_LIMIT ? CN_FAIL_LIMIT : cn_fail;
}
