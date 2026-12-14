/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fp32/float.inc - the single precision math functions (Track #2433, S4b).
 * Each is the double precision function of fp64/ evaluated on the argument
 * widened to double and rounded once to float.  The double function is
 * within 0.51 ulp of the true value, so the float result is within about 0.5
 * ulp of float: well inside every bound of the CUDA Math API (exp 2, log 1,
 * sin 2, tan 4, pow 4, ... down to 1 for the cbrt, sinpi and expm1 family),
 * and it is correct at the special values because the double function is.
 * The cost is the double precision rate of the device; the approximate
 * __fast_* forms (fp32/fast.inc) are the fast path.  sqrtf is the sqrt.rn
 * instruction.
 */

#define CN_F_FROM_D1(NAME) CN_FN float __nv_##NAME##f(float a) { return (float)__nv_##NAME((double)a); }
#define CN_F_FROM_D2(NAME) CN_FN float __nv_##NAME##f(float a, float b) { return (float)__nv_##NAME((double)a, (double)b); }

CN_F_FROM_D1(exp) CN_F_FROM_D1(exp2) CN_F_FROM_D1(exp10) CN_F_FROM_D1(expm1)
CN_F_FROM_D1(log) CN_F_FROM_D1(log2) CN_F_FROM_D1(log10) CN_F_FROM_D1(log1p)
CN_F_FROM_D1(sin) CN_F_FROM_D1(cos) CN_F_FROM_D1(tan)
CN_F_FROM_D1(asin) CN_F_FROM_D1(acos) CN_F_FROM_D1(atan)
CN_F_FROM_D1(sinh) CN_F_FROM_D1(cosh) CN_F_FROM_D1(tanh)
CN_F_FROM_D1(asinh) CN_F_FROM_D1(acosh) CN_F_FROM_D1(atanh)
CN_F_FROM_D1(sinpi) CN_F_FROM_D1(cospi)
CN_F_FROM_D1(cbrt) CN_F_FROM_D1(rcbrt) CN_F_FROM_D1(rsqrt)
CN_F_FROM_D1(erf) CN_F_FROM_D1(erfc) CN_F_FROM_D1(erfcx) CN_F_FROM_D1(erfinv) CN_F_FROM_D1(erfcinv)
CN_F_FROM_D1(normcdf) CN_F_FROM_D1(normcdfinv)
CN_F_FROM_D2(atan2) CN_F_FROM_D2(pow) CN_F_FROM_D2(hypot) CN_F_FROM_D2(rhypot)

CN_FN float __nv_sqrtf(float a) { return __nvvm_sqrt_rn_f(a); }
CN_FN float __nv_powif(float a, int n) { return (float)__nv_pow((double)a, (double)n); }

CN_FN void __nv_sincosf(float a, float *sp, float *cp)
{
	double s, c;
	__nv_sincos((double)a, &s, &c);
	*sp = (float)s;
	*cp = (float)c;
}
CN_FN void __nv_sincospif(float a, float *sp, float *cp)
{
	double s, c;
	__nv_sincospi((double)a, &s, &c);
	*sp = (float)s;
	*cp = (float)c;
}

CN_FN float __nv_norm3df(float a, float b, float c) { float v[3] = {a, b, c}; return (float)cn_norm(v, 3); }
CN_FN float __nv_rnorm3df(float a, float b, float c) { float v[3] = {a, b, c}; return (float)cn_rnorm(v, 3); }
CN_FN float __nv_norm4df(float a, float b, float c, float d) { float v[4] = {a, b, c, d}; return (float)cn_norm(v, 4); }
CN_FN float __nv_rnorm4df(float a, float b, float c, float d) { float v[4] = {a, b, c, d}; return (float)cn_rnorm(v, 4); }
CN_FN float __nv_normf(int n, const float *p) { return n < 1 ? 0.0f : (float)cn_norm(p, n); }
CN_FN float __nv_rnormf(int n, const float *p) { return n < 1 ? __builtin_inff() : (float)cn_rnorm(p, n); }

/* The special functions, from the double ones. */
CN_F_FROM_D1(lgamma) CN_F_FROM_D1(tgamma)
CN_F_FROM_D1(j0) CN_F_FROM_D1(j1) CN_F_FROM_D1(y0) CN_F_FROM_D1(y1)
CN_F_FROM_D1(cyl_bessel_i0) CN_F_FROM_D1(cyl_bessel_i1)
CN_FN float __nv_jnf(int n, float a) { return (float)__nv_jn(n, (double)a); }
CN_FN float __nv_ynf(int n, float a) { return (float)__nv_yn(n, (double)a); }
