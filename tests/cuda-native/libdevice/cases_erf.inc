/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cases_erf.inc - the error function family against quad precision
 * references, at the bounds of the CUDA Math API (double / float): erf 2 / 2,
 * erfc 5 / 4, erfcx 4 / 4, normcdf 5 / 5, erfinv 5 / 2, erfcinv 6 / 4,
 * normcdfinv 8 / 5 ulp.  The inverse functions are checked by solving the
 * forward function in quad precision with Newton's method (the root is
 * unique, so the starting point does not matter).
 */

#include "libdevice/rows.h"
#include "libdevice/refs.h"


static void run_erf()
{
	using namespace ld;
	ULP1(double, __nv_erf, erfl(x), -7.0L, 7.0L, ALL_CLASSES, 2)
	ULP1(double, __nv_erfc, ref_erfc(x), -7.0L, 28.0L, ALL_CLASSES, 5)
	ULP1(double, __nv_erfcx, ref_erfcx(x), -27.0L, 1.0e10L, ALL_CLASSES, 4)
	ULP1_NAMED(double, "__nv_erfcx (to 30)", __nv_erfcx, ref_erfcx(x), -26.0L, 30.0L, CLASS_NORMAL, 4)
	ULP1_NAMED(double, "__nv_erfc (tail)", __nv_erfc, ref_erfc(x), 4.0L, 27.2L, CLASS_NORMAL, 5)
	ULP1(double, __nv_normcdf, 0.5L * ref_erfc(-x / kSqrt2L), -40.0L, 10.0L, ALL_CLASSES, 5)
	ULP1(double, __nv_erfinv, ref_erfinv(x, __nv_erfinv((double)x)), -1.0L, 1.0L, ALL_CLASSES, 5)
	ULP1_NAMED(double, "__nv_erfinv (near 1)", __nv_erfinv, ref_erfinv(x, __nv_erfinv((double)x)), 0.99L, 1.0L, CLASS_NORMAL, 5)
	ULP1(double, __nv_erfcinv, ref_erfcinv(x, __nv_erfcinv((double)x)), 1.0e-300L, 2.0L, ALL_CLASSES, 6)
	ULP1_NAMED(double, "__nv_erfcinv (tail)", __nv_erfcinv, ref_erfcinv(x, __nv_erfcinv((double)x)), 1.0e-320L, 1.0e-3L, CLASS_NORMAL, 6)
	ULP1(double, __nv_normcdfinv, ref_normcdfinv(x, __nv_normcdfinv((double)x)), 1.0e-300L, 1.0L, ALL_CLASSES, 8)
	ULP1_NAMED(double, "__nv_normcdfinv (tail)", __nv_normcdfinv, ref_normcdfinv(x, __nv_normcdfinv((double)x)), 1.0e-320L, 1.0e-3L, CLASS_NORMAL, 8)
	{
		/* an odd function keeps the sign of a zero argument */
		int bad = 0;
		bad += !std::signbit(__nv_erfinv(-0.0)) + !std::signbit(__nv_erfinvf(-0.0f)) + !std::signbit(__nv_erf(-0.0)) +
		    !std::signbit(__nv_erff(-0.0f)) + std::signbit(__nv_erfinv(0.0)) + std::signbit(__nv_erff(0.0f));
		row_exact("erf, erfinv (the sign of a zero)", bad);
	}
	ULP1(float, __nv_erff, erfl(x), -7.0L, 7.0L, ALL_CLASSES, 2)
	ULP1(float, __nv_erfcf, ref_erfc(x), -7.0L, 28.0L, ALL_CLASSES, 4)
	ULP1(float, __nv_erfcxf, ref_erfcx(x), -26.0L, 1.0e10L, ALL_CLASSES, 4)
	ULP1(float, __nv_normcdff, 0.5L * ref_erfc(-x / kSqrt2L), -40.0L, 10.0L, ALL_CLASSES, 5)
	ULP1(float, __nv_erfinvf, ref_erfinv(x, __nv_erfinvf((float)x)), -1.0L, 1.0L, ALL_CLASSES, 2)
	ULP1(float, __nv_erfcinvf, ref_erfcinv(x, __nv_erfcinvf((float)x)), 1.0e-38L, 2.0L, ALL_CLASSES, 4)
	ULP1(float, __nv_normcdfinvf, ref_normcdfinv(x, __nv_normcdfinvf((float)x)), 1.0e-38L, 1.0L, ALL_CLASSES, 5)
}
