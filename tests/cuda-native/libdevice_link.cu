// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// libdevice_link.cu - one kernel that calls math functions of every family
// (exp, log, trigonometric, hyperbolic, rounding, error function, gamma,
// Bessel, norm, integer, approximate), so the toolchain test can see that
// libdevice.10.bc resolves them all: the PTX must define no external function.
#include <cuda_runtime.h>

extern "C" __global__ void math_everything(const float *f, const double *d, const int *i, float *fo, double *dout, int *io)
{
	float a = f[0], b = f[1];
	double x = d[0], y = d[1];
	int n = i[0];
	fo[0] = expf(a) + logf(b) + sinf(a) + cosf(b) + tanf(a) + powf(a, b) + erfcinvf(b) + lgammaf(a) + j0f(a) + cbrtf(a);
	fo[1] = __expf(a) + __logf(b) + __sinf(a) + __cosf(b) + __powf(a, b) + __fdividef(a, b) + normf(2, f) + rsqrtf(a);
	fo[2] = fmodf(a, b) + remainderf(a, b) + roundf(a) + rintf(b) + ldexpf(a, n) + hypotf(a, b) + atan2f(a, b) + sinhf(a);
	dout[0] = exp(x) + log(y) + sin(x) + cos(y) + tan(x) + pow(x, y) + erf(x) + tgamma(y) + j1(x) + yn(n, y);
	dout[1] = atan2(x, y) + asinh(x) + acosh(y) + expm1(x) + log1p(y) + cyl_bessel_i0(x) + norm3d(x, y, x) + sinpi(x) + fma(x, y, x);
	io[0] = __popc(n) + __clz(n) + __brev(n) + __byte_perm(n, n, 0x3210) + __mulhi(n, n) + __sad(n, n, n) + __vadd2(n, n) + __vcmpeq4(n, n);
	io[1] = (int)__double2ll_rz(x) + (int)__float2uint_rd(a) + __float_as_int(a) + (int)__double2hiint(x) + ilogbf(a) + (int)llrint(x);
}
