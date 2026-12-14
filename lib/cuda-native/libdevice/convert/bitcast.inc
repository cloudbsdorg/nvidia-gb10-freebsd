/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * convert/bitcast.inc - reinterpretations between floating point and integer
 * (Track #2433, S4b): the bits of a float or double as an integer and back,
 * and the two 32-bit halves of a double (mov.b32 / mov.b64 in PTX).
 */

CN_FN int __nv_float_as_int(float a) { int r; __builtin_memcpy(&r, &a, sizeof r); return r; }
CN_FN unsigned int __nv_float_as_uint(float a) { unsigned int r; __builtin_memcpy(&r, &a, sizeof r); return r; }
CN_FN float __nv_int_as_float(int a) { float r; __builtin_memcpy(&r, &a, sizeof r); return r; }
CN_FN float __nv_uint_as_float(unsigned int a) { float r; __builtin_memcpy(&r, &a, sizeof r); return r; }
CN_FN unsigned long long __nv_double_as_longlong(double a) { unsigned long long r; __builtin_memcpy(&r, &a, sizeof r); return r; }
CN_FN double __nv_longlong_as_double(long long a) { double r; __builtin_memcpy(&r, &a, sizeof r); return r; }
CN_FN int __nv_double2hiint(double a) { return (int)(__nv_double_as_longlong(a) >> 32); }
CN_FN int __nv_double2loint(double a) { return (int)(__nv_double_as_longlong(a) & 0xffffffffu); }
CN_FN double __nv_hiloint2double(int hi, int lo)
{
	return __nv_longlong_as_double((long long)(((cn_u64)(cn_u32)hi << 32) | (cn_u32)lo));
}
