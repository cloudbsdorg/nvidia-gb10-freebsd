// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// libdevice_ulp_device.cu - the device half of the libdevice ULP suite (Track
// #2433, S4b), the program behind the libdevice-ulp row of the test boot.  It
// runs the math functions of the SDK on the GPU, over the argument classes of
// the host suite (tests/cuda-native/libdevice_ulp_test.cu), compares with the
// same quad precision references and prints one row per function in the same
// format, with the maximum error in ulp.  A function above its bound is a FAIL
// row and the exit status is the number of failed rows (at most 100); a CUDA
// runtime error (no device, no memory, a faulting kernel) is exit status 101,
// so a setup failure is never read as failed function rows.
//
// The kernels call the CUDA names (expf, erfcinvf, j0, __expf, ...) so the
// compile goes through the SDK headers and libdevice.10.bc exactly as a user's
// code does; nothing here includes the sources of the library.
//
//   libdevice_ulp_device [--list] [--help]
#include <cuda_runtime.h>
#include <math.h>

#include <vector>

#include "libdevice/rows.h"
#include "libdevice/refs.h"

enum { MAX_FAILED_ROWS = 100, EXIT_USAGE = 2, EXIT_RUNTIME = 101 };

// --list: print the row names and run nothing.
static bool g_list_only = false;

#define DEVICE_CHECK(CALL) \
	do { \
		cudaError_t e_ = (CALL); \
		if (e_ != cudaSuccess) { \
			std::fprintf(stderr, "libdevice_ulp_device: %s: CUDA error %d\n", #CALL, (int)e_); \
			return false; \
		} \
	} while (0)

// The bound of a row that has a fixed one.
struct NoBound {
	double operator()(double, double) const { return 1.0; }
};

// A device buffer freed on every path out of a row.
template <class T> struct DeviceBuffer {
	T *ptr = nullptr;
	cudaError_t allocate(size_t n) { return cudaMalloc(&ptr, n * sizeof(T)); }
	~DeviceBuffer() { if (ptr) cudaFree(ptr); }
};

// One kernel per function: y[i] = f(x[i]) or f(x[i], z[i]).
#define KERNEL1(T, NAME, EXPR) \
	__global__ void k_##NAME(const T *xs, T *ys, int n) \
	{ \
		int i = blockIdx.x * blockDim.x + threadIdx.x; \
		if (i < n) { \
			T x = xs[i]; \
			ys[i] = (EXPR); \
		} \
	}
#define KERNEL2(T, NAME, EXPR) \
	__global__ void k_##NAME(const T *xs, const T *zs, T *ys, int n) \
	{ \
		int i = blockIdx.x * blockDim.x + threadIdx.x; \
		if (i < n) { \
			T x = xs[i], y = zs[i]; \
			ys[i] = (EXPR); \
		} \
	}

KERNEL1(float, expf, expf(x)) KERNEL1(float, exp2f, exp2f(x)) KERNEL1(float, exp10f, exp10f(x))
KERNEL1(float, expm1f, expm1f(x)) KERNEL1(float, logf, logf(x)) KERNEL1(float, log2f, log2f(x))
KERNEL1(float, log10f, log10f(x)) KERNEL1(float, log1pf, log1pf(x)) KERNEL1(float, sinf, sinf(x))
KERNEL1(float, cosf, cosf(x)) KERNEL1(float, tanf, tanf(x)) KERNEL1(float, asinf, asinf(x))
KERNEL1(float, acosf, acosf(x)) KERNEL1(float, atanf, atanf(x)) KERNEL1(float, sinhf, sinhf(x))
KERNEL1(float, coshf, coshf(x)) KERNEL1(float, tanhf, tanhf(x)) KERNEL1(float, asinhf, asinhf(x))
KERNEL1(float, acoshf, acoshf(x)) KERNEL1(float, atanhf, atanhf(x)) KERNEL1(float, erff, erff(x))
KERNEL1(float, erfcf, erfcf(x)) KERNEL1(float, erfinvf, erfinvf(x)) KERNEL1(float, lgammaf, lgammaf(x))
KERNEL1(float, tgammaf, tgammaf(x)) KERNEL1(float, cbrtf, cbrtf(x)) KERNEL1(float, sqrtf, sqrtf(x))
KERNEL1(float, rsqrtf, rsqrtf(x)) KERNEL1(float, j0f, j0f(x)) KERNEL1(float, j1f, j1f(x))
KERNEL1(float, y0f, y0f(x)) KERNEL1(float, y1f, y1f(x)) KERNEL1(float, sinpif, sinpif(x))
KERNEL1(float, cospif, cospif(x)) KERNEL1(float, fast_expf, __expf(x)) KERNEL1(float, fast_logf, __logf(x)) KERNEL1(float, fast_log10f, __log10f(x))
KERNEL1(float, fast_sinf, __sinf(x)) KERNEL1(float, fast_cosf, __cosf(x))
KERNEL1(float, fast_exp10f, __exp10f(x)) KERNEL1(float, fast_log2f, __log2f(x)) KERNEL1(float, fast_tanf, __tanf(x))
KERNEL1(float, fast_sincosf_sin, ([&] { float s_, c_; __sincosf(x, &s_, &c_); return s_; }()))
KERNEL1(float, fast_sincosf_cos, ([&] { float s_, c_; __sincosf(x, &s_, &c_); return c_; }()))
KERNEL1(float, jn7f, jnf(7, x)) KERNEL1(float, yn7f, ynf(7, x)) KERNEL1(float, i0f, cyl_bessel_i0f(x))
KERNEL1(float, i1f, cyl_bessel_i1f(x)) KERNEL1(float, erfcinvf, erfcinvf(x)) KERNEL1(float, normcdff, normcdff(x))
KERNEL1(float, normcdfinvf, normcdfinvf(x)) KERNEL1(float, erfcxf, erfcxf(x))
KERNEL1(double, jn7, jn(7, x)) KERNEL1(double, yn7, yn(7, x)) KERNEL1(double, i0, cyl_bessel_i0(x))
KERNEL1(double, i1, cyl_bessel_i1(x)) KERNEL1(double, erfcinv, erfcinv(x)) KERNEL1(double, normcdf, normcdf(x))
KERNEL1(double, normcdfinv, normcdfinv(x)) KERNEL1(double, erfcx, erfcx(x))
KERNEL2(float, powf, powf(x, y)) KERNEL2(float, atan2f, atan2f(x, y)) KERNEL2(float, hypotf, hypotf(x, y))
KERNEL2(float, fast_powf, __powf(x, y)) KERNEL2(float, fast_fdividef, __fdividef(x, y))
KERNEL1(double, exp, exp(x)) KERNEL1(double, exp2, exp2(x)) KERNEL1(double, exp10, exp10(x))
KERNEL1(double, expm1, expm1(x)) KERNEL1(double, log, log(x)) KERNEL1(double, log2, log2(x))
KERNEL1(double, log10, log10(x)) KERNEL1(double, log1p, log1p(x)) KERNEL1(double, sin, sin(x))
KERNEL1(double, cos, cos(x)) KERNEL1(double, tan, tan(x)) KERNEL1(double, asin, asin(x))
KERNEL1(double, acos, acos(x)) KERNEL1(double, atan, atan(x)) KERNEL1(double, sinh, sinh(x))
KERNEL1(double, cosh, cosh(x)) KERNEL1(double, tanh, tanh(x)) KERNEL1(double, asinh, asinh(x))
KERNEL1(double, acosh, acosh(x)) KERNEL1(double, atanh, atanh(x)) KERNEL1(double, erf, erf(x))
KERNEL1(double, erfc, erfc(x)) KERNEL1(double, erfinv, erfinv(x)) KERNEL1(double, lgamma, lgamma(x))
KERNEL1(double, tgamma, tgamma(x)) KERNEL1(double, cbrt, cbrt(x)) KERNEL1(double, sqrt, sqrt(x))
KERNEL1(double, rsqrt, rsqrt(x)) KERNEL1(double, j0, j0(x)) KERNEL1(double, j1, j1(x))
KERNEL1(double, y0, y0(x)) KERNEL1(double, y1, y1(x)) KERNEL1(double, sinpi, sinpi(x))
KERNEL1(double, cospi, cospi(x))
KERNEL2(double, pow, pow(x, y)) KERNEL2(double, atan2, atan2(x, y)) KERNEL2(double, hypot, hypot(x, y))

// Runs one kernel over the arguments of a range and returns the worst error.
// bound_of, when given, makes the bound depend on the arguments (the
// approximate functions state theirs that way); the row then passes while
// error / bound stays at or below 1.
template <class T, bool AbsError = false, class Launch, class Ref, class BoundOf>
static bool run_rows(const char *name, Launch launch, Ref ref, ld::Range r, double bound, bool two_args, BoundOf bound_of)
{
	if (g_list_only) {
		std::printf("%s\n", name);
		return true;
	}
	ld::Rng rng(0x5ca1ab1eULL ^ ld::name_seed(name));
	std::vector<T> xs, zs, ys;
	if (two_args) {
		ld::each_pair<T>(r, r, rng, [&](T x, T y) { xs.push_back(x); zs.push_back(y); });
	} else {
		ld::each_arg<T>(r, rng, [&](T x) { xs.push_back(x); });
	}
	int n = (int)xs.size();
	ys.assign(n, (T)0);
	DeviceBuffer<T> dx, dz, dy;
	DEVICE_CHECK(dx.allocate(n));
	DEVICE_CHECK(dz.allocate(n));
	DEVICE_CHECK(dy.allocate(n));
	DEVICE_CHECK(cudaMemcpy(dx.ptr, xs.data(), n * sizeof(T), cudaMemcpyHostToDevice));
	if (two_args)
		DEVICE_CHECK(cudaMemcpy(dz.ptr, zs.data(), n * sizeof(T), cudaMemcpyHostToDevice));
	launch(dx.ptr, dz.ptr, dy.ptr, n);
	DEVICE_CHECK(cudaGetLastError());
	DEVICE_CHECK(cudaDeviceSynchronize());
	DEVICE_CHECK(cudaMemcpy(ys.data(), dy.ptr, n * sizeof(T), cudaMemcpyDeviceToHost));
	ld::Worst w;
	double worst_ratio = 0;
	for (int i = 0; i < n; i++) {
		long double y = two_args ? (long double)zs[i] : 0.0L;
		long double want = ref((long double)xs[i], y);
		double e = AbsError ? (double)fabsl((long double)ys[i] - want) : ld::ulp_error<T>(ys[i], want);
		if constexpr (!std::is_same<BoundOf, NoBound>::value) {
			double ratio = e / bound_of((double)xs[i], (double)y);
			if (ratio > worst_ratio || ratio != ratio)
				worst_ratio = ratio;
		} else {
			w.note(e, (long double)xs[i], y);
		}
	}
	if constexpr (!std::is_same<BoundOf, NoBound>::value)
		ld::row_ratio(name, worst_ratio, worst_ratio <= 1.0);
	else
		ld::row_worst(name, w, bound);
	return true;
}

enum { THREADS = 128 };
#define ROW1(T, NAME, REF, LO, HI, CLASSES, BOUND) \
	ok &= run_rows<T>("device " #NAME, \
	    [](const T *dx, const T *, T *dy, int n) { k_##NAME<<<(n + THREADS - 1) / THREADS, THREADS>>>(dx, dy, n); }, \
	    [](long double x, long double) { return (REF); }, ld::Range{LO, HI, (unsigned)(CLASSES)}, BOUND, false, NoBound());
#define ROW2(T, NAME, REF, LO, HI, CLASSES, BOUND) \
	ok &= run_rows<T>("device " #NAME, \
	    [](const T *dx, const T *dz, T *dy, int n) { k_##NAME<<<(n + THREADS - 1) / THREADS, THREADS>>>(dx, dz, dy, n); }, \
	    [](long double x, long double y) { return (REF); }, ld::Range{LO, HI, (unsigned)(CLASSES)}, BOUND, true, NoBound());
// a row with a label after the function name (a second range of one function)
#define ROW1_L(T, NAME, LABEL, REF, LO, HI, CLASSES, BOUND) \
	ok &= run_rows<T>("device " #NAME " " LABEL, \
	    [](const T *dx, const T *, T *dy, int n) { k_##NAME<<<(n + THREADS - 1) / THREADS, THREADS>>>(dx, dy, n); }, \
	    [](long double x, long double) { return (REF); }, ld::Range{LO, HI, (unsigned)(CLASSES)}, BOUND, false, NoBound());
// an absolute-error row (the API states some bounds that way)
#define ROW1_ABS(T, NAME, REF, LO, HI, CLASSES, BOUND) \
	ok &= run_rows<T, true>("device " #NAME " (absolute)", \
	    [](const T *dx, const T *, T *dy, int n) { k_##NAME<<<(n + THREADS - 1) / THREADS, THREADS>>>(dx, dy, n); }, \
	    [](long double x, long double) { return (REF); }, ld::Range{LO, HI, (unsigned)(CLASSES)}, BOUND, false, NoBound());
// the bound as an expression of the argument(s): x and y are doubles there
#define ROW1_VAR(T, NAME, REF, LO, HI, CLASSES, BOUNDEXPR) \
	ok &= run_rows<T>("device " #NAME, \
	    [](const T *dx, const T *, T *dy, int n) { k_##NAME<<<(n + THREADS - 1) / THREADS, THREADS>>>(dx, dy, n); }, \
	    [](long double x, long double) { return (REF); }, ld::Range{LO, HI, (unsigned)(CLASSES)}, 1.0, false, \
	    [](double x, double) { return (BOUNDEXPR); });
#define ROW2_VAR(T, NAME, REF, LO, HI, CLASSES, BOUNDEXPR) \
	ok &= run_rows<T>("device " #NAME, \
	    [](const T *dx, const T *dz, T *dy, int n) { k_##NAME<<<(n + THREADS - 1) / THREADS, THREADS>>>(dx, dz, dy, n); }, \
	    [](long double x, long double y) { return (REF); }, ld::Range{LO, HI, (unsigned)(CLASSES)}, 1.0, true, \
	    [](double x, double y) { return (BOUNDEXPR); });

int main(int argc, char **argv)
{
	for (int i = 1; i < argc; i++) {
		if (!std::strcmp(argv[i], "--list")) {
			g_list_only = true;
			continue;
		}
		if (!std::strcmp(argv[i], "--help")) {
			std::printf("usage: libdevice_ulp_device [--list] [--help]\n"
			    "  runs the SDK math functions on the GPU and prints one row per function;\n"
			    "  exit status: the number of failed rows (at most %d), 2 usage error,\n"
			    "  %d a CUDA runtime error (no device, no memory, a faulting kernel)\n", MAX_FAILED_ROWS, EXIT_RUNTIME);
			return 0;
		}
		std::fprintf(stderr, "libdevice_ulp_device: unknown argument: %s\nTry 'libdevice_ulp_device --help' for usage.\n", argv[i]);
		return EXIT_USAGE;
	}
	using namespace ld;
	bool ok = true;
	ROW1(float, expf, expl(x), -105.0L, 89.5L, CLASS_ALL, 2)
	ROW1(float, exp2f, exp2l(x), -150.0L, 129.0L, CLASS_ALL, 2)
	ROW1(float, exp10f, powl(10.0L, x), -46.0L, 39.0L, CLASS_ALL, 2)
	ROW1(float, expm1f, expm1l(x), -20.0L, 89.5L, CLASS_ALL, 1)
	ROW1(float, logf, logl(x), 1.0e-38L, 3.4e38L, CLASS_ALL, 1)
	ROW1(float, log2f, log2l(x), 1.0e-38L, 3.4e38L, CLASS_ALL, 1)
	ROW1(float, log10f, log10l(x), 1.0e-38L, 3.4e38L, CLASS_ALL, 2)
	ROW1(float, log1pf, log1pl(x), -1.0L, 1.0e10L, CLASS_ALL, 1)
	ROW1(float, sinf, sinl(x), -1000.0L, 1000.0L, CLASS_ALL, 2)
	ROW1(float, cosf, cosl(x), -1000.0L, 1000.0L, CLASS_ALL, 2)
	ROW1(float, tanf, tanl(x), -1000.0L, 1000.0L, CLASS_ALL, 4)
	ROW1(float, asinf, asinl(x), -1.0L, 1.0L, CLASS_ALL, 2)
	ROW1(float, acosf, acosl(x), -1.0L, 1.0L, CLASS_ALL, 2)
	ROW1(float, atanf, atanl(x), -1.0e5L, 1.0e5L, CLASS_ALL, 2)
	ROW1(float, sinhf, sinhl(x), -90.0L, 90.0L, CLASS_ALL, 3)
	ROW1(float, coshf, coshl(x), -90.0L, 90.0L, CLASS_ALL, 2)
	ROW1(float, tanhf, tanhl(x), -12.0L, 12.0L, CLASS_ALL, 2)
	ROW1(float, asinhf, asinhl(x), -1.0e30L, 1.0e30L, CLASS_ALL, 3)
	ROW1(float, acoshf, acoshl(x), 0.5L, 1.0e30L, CLASS_ALL, 4)
	ROW1(float, atanhf, atanhl(x), -1.0L, 1.0L, CLASS_ALL, 3)
	ROW1(float, erff, erfl(x), -7.0L, 7.0L, CLASS_ALL, 2)
	ROW1(float, erfcf, (fabsl(x) < 0.5L ? 1.0L - erfl(x) : erfcl(x)), -7.0L, 28.0L, CLASS_ALL, 4)
	ROW1(float, lgammaf, lgammal(x), -10.0L, 1.0e3L, CLASS_ALL, 6)
	ROW1(float, tgammaf, tgammal(x), -38.0L, 35.0L, CLASS_ALL, 5)
	ROW1(float, cbrtf, cbrtl(x), -3.0e38L, 3.0e38L, CLASS_ALL, 1)
	ROW1(float, sqrtf, sqrtl(x), 0.0L, 3.0e38L, CLASS_ALL, 0.5)
	ROW1(float, rsqrtf, 1.0L / sqrtl(x), 1.0e-38L, 3.0e38L, CLASS_ALL, 2)
	ROW2(float, powf, powl(x, y), 0.0L, 100.0L, CLASS_ALL, 4)
	ROW2(float, atan2f, atan2l(x, y), -1.0e5L, 1.0e5L, CLASS_ALL, 3)
	ROW2(float, hypotf, hypotl(x, y), -3.0e38L, 3.0e38L, CLASS_ALL, 3)
	ROW1(double, exp, expl(x), -745.5L, 710.0L, CLASS_ALL, 1)
	ROW1(double, exp2, exp2l(x), -1080.0L, 1030.0L, CLASS_ALL, 1)
	ROW1(double, expm1, expm1l(x), -40.0L, 710.0L, CLASS_ALL, 1)
	ROW1(double, log, logl(x), 1.0e-307L, 1.7e308L, CLASS_ALL, 1)
	ROW1(double, log2, log2l(x), 1.0e-307L, 1.7e308L, CLASS_ALL, 1)
	ROW1(double, log10, log10l(x), 1.0e-307L, 1.7e308L, CLASS_ALL, 1)
	ROW1(double, log1p, log1pl(x), -1.0L, 1.0e20L, CLASS_ALL, 1)
	ROW1(double, sin, sinl(x), -1.0e6L, 1.0e6L, CLASS_ALL, 2)
	ROW1(double, cos, cosl(x), -1.0e6L, 1.0e6L, CLASS_ALL, 2)
	ROW1(double, tan, tanl(x), -1.0e6L, 1.0e6L, CLASS_ALL, 2)
	ROW1(double, asin, asinl(x), -1.0L, 1.0L, CLASS_ALL, 2)
	ROW1(double, acos, acosl(x), -1.0L, 1.0L, CLASS_ALL, 2)
	ROW1(double, atan, atanl(x), -1.0e3L, 1.0e3L, CLASS_ALL, 2)
	ROW1(double, sinh, sinhl(x), -720.0L, 720.0L, CLASS_ALL, 2)
	ROW1(double, cosh, coshl(x), -720.0L, 720.0L, CLASS_ALL, 1)
	ROW1(double, tanh, tanhl(x), -25.0L, 25.0L, CLASS_ALL, 1)
	ROW1(double, asinh, asinhl(x), -1.0e300L, 1.0e300L, CLASS_ALL, 3)
	ROW1(double, acosh, acoshl(x), 0.5L, 1.0e300L, CLASS_ALL, 3)
	ROW1(double, atanh, atanhl(x), -1.0L, 1.0L, CLASS_ALL, 2)
	ROW1(double, erf, erfl(x), -7.0L, 7.0L, CLASS_ALL, 2)
	ROW1(double, erfc, (fabsl(x) < 0.5L ? 1.0L - erfl(x) : erfcl(x)), -7.0L, 28.0L, CLASS_ALL, 5)
	ROW1(double, lgamma, lgammal(x), 1.0e-300L, 1.0e3L, CLASS_NORMAL, 4)
	ROW1(double, tgamma, tgammal(x), -170.0L, 171.62L, CLASS_ALL, 10)
	ROW1(double, cbrt, cbrtl(x), -1.0e300L, 1.0e300L, CLASS_ALL, 1)
	ROW1(double, sqrt, sqrtl(x), 0.0L, 1.0e300L, CLASS_ALL, 0.5)
	ROW1(double, rsqrt, 1.0L / sqrtl(x), 1.0e-300L, 1.0e300L, CLASS_ALL, 1)
	ROW1(double, sinpi, sinl(3.14159265358979323846264338327950288L * x), -0.25L, 0.25L, CLASS_NORMAL, 2)
	ROW2(double, pow, powl(x, y), 0.0L, 100.0L, CLASS_ALL, 2)
	ROW2(double, atan2, atan2l(x, y), -1.0e3L, 1.0e3L, CLASS_ALL, 2)
	ROW2(double, hypot, hypotl(x, y), -1.0e300L, 1.0e300L, CLASS_ALL, 2)
	// Bessel: ULP inside |x| < 8, an absolute bound outside, as the API states, against
	// the quad precision references of the host suite (libdevice/refs.h)
	ROW1(double, j0, ref_j(0, x), -8.0L, 8.0L, CLASS_NORMAL, 7)
	ROW1(double, j1, ref_j(1, x), -8.0L, 8.0L, CLASS_NORMAL, 7)
	ROW1(double, y0, ref_y(0, x), 0.001L, 8.0L, CLASS_NORMAL, 7)
	ROW1(double, y1, ref_y(1, x), 0.001L, 8.0L, CLASS_NORMAL, 7)
	ROW1_ABS(double, j0, ref_j(0, x), 8.0L, 1.0e6L, CLASS_NORMAL, 5.0e-12)
	ROW1_ABS(double, j1, ref_j(1, x), 8.0L, 1.0e6L, CLASS_NORMAL, 5.0e-12)
	ROW1_ABS(double, y0, ref_y(0, x), 8.0L, 1.0e6L, CLASS_NORMAL, 5.0e-12)
	ROW1_ABS(double, y1, ref_y(1, x), 8.0L, 1.0e6L, CLASS_NORMAL, 5.0e-12)
	ROW1_ABS(double, jn7, ref_jn(7, x), 0.001L, 150.0L, CLASS_NORMAL, 5.0e-12)
	ROW1_ABS(double, yn7, ref_yn(7, x), 11.0L, 150.0L, CLASS_NORMAL, 5.0e-12)
	ROW1(double, i0, ref_i(0, x), -700.0L, 713.0L, CLASS_ALL, 6)
	ROW1(double, i1, ref_i(1, x), -700.0L, 713.0L, CLASS_ALL, 6)
	ROW1(float, j0f, ref_j(0, x), -8.0L, 8.0L, CLASS_NORMAL, 9)
	ROW1(float, j1f, ref_j(1, x), -8.0L, 8.0L, CLASS_NORMAL, 9)
	ROW1(float, y0f, ref_y(0, x), 0.001L, 8.0L, CLASS_NORMAL, 9)
	ROW1(float, y1f, ref_y(1, x), 0.001L, 8.0L, CLASS_NORMAL, 9)
	ROW1_ABS(float, jn7f, ref_jn(7, x), 0.001L, 150.0L, CLASS_NORMAL, 2.2e-6)
	ROW1_ABS(float, yn7f, ref_yn(7, x), 11.0L, 150.0L, CLASS_NORMAL, 2.2e-6)
	ROW1(float, i0f, ref_i(0, x), -89.0L, 89.0L, CLASS_ALL, 6)
	ROW1(float, i1f, ref_i(1, x), -89.0L, 89.0L, CLASS_ALL, 6)
	ROW1(float, erfcxf, ref_erfcx(x), -26.0L, 1.0e10L, CLASS_ALL, 4)
	ROW1(float, normcdff, 0.5L * ref_erfc(-x / kSqrt2L), -40.0L, 10.0L, CLASS_ALL, 5)
	ROW1(double, normcdf, 0.5L * ref_erfc(-x / kSqrt2L), -40.0L, 10.0L, CLASS_ALL, 5)
	ROW1(double, erfcx, ref_erfcx(x), -26.0L, 1.0e10L, CLASS_ALL, 4)
	// the approximate forms: the Math API bounds (2 + floor(|1.173 x|) ulp for __expf)
	// exact-rounding functions are covered by the host suite; the inverse error functions here
	ROW1(float, erfcinvf, ref_erfcinv(x, 0.5L), 1.0e-38L, 2.0L, CLASS_ALL, 4)
	ROW1(float, normcdfinvf, ref_normcdfinv(x, 0.0L), 1.0e-38L, 1.0L, CLASS_ALL, 5)
	ROW1(double, erfcinv, ref_erfcinv(x, 0.5L), 1.0e-300L, 2.0L, CLASS_ALL, 6)
	ROW1(double, normcdfinv, ref_normcdfinv(x, 0.0L), 1.0e-300L, 1.0L, CLASS_ALL, 8)
	ROW1_VAR(float, fast_exp10f, powl(10.0L, x), -37.0L, 38.5L, CLASS_NORMAL, 2.0 + std::floor(std::fabs(2.97 * x)))
	ROW1_L(float, fast_log2f, "(above 2)", log2l(x), 2.0001L, 3.0e38L, CLASS_NORMAL, 2)
	ROW1_L(float, fast_log2f, "(below 0.5)", log2l(x), 1.0e-37L, 0.4999L, CLASS_NORMAL, 2)
	ROW1_L(float, fast_logf, "(below 0.5)", logl(x), 1.0e-37L, 0.4999L, CLASS_NORMAL, 3)
	ROW1_L(float, fast_log10f, "(below 0.5)", log10l(x), 1.0e-37L, 0.4999L, CLASS_NORMAL, 3)
	ROW1_ABS(float, fast_log2f, log2l(x), 0.5L, 2.0L, CLASS_NORMAL, 0x1p-22)
	ROW1_ABS(float, fast_logf, logl(x), 0.5L, 2.0L, CLASS_NORMAL, 0x1.7p-22)
	ROW1_ABS(float, fast_log10f, log10l(x), 0.5L, 2.0L, CLASS_NORMAL, 0x1p-24)
	ROW1_ABS(float, fast_sinf, sinl(x), -3.14159265L, 3.14159265L, CLASS_NORMAL, 0x1.7p-22)
	ROW1_ABS(float, fast_cosf, cosl(x), -3.14159265L, 3.14159265L, CLASS_NORMAL, 0x1.7p-22)
	ROW1_ABS(float, fast_sincosf_sin, sinl(x), -3.14159265L, 3.14159265L, CLASS_NORMAL, 0x1.7p-22)
	ROW1_ABS(float, fast_sincosf_cos, cosl(x), -3.14159265L, 3.14159265L, CLASS_NORMAL, 0x1.7p-22)
	ROW1_ABS(float, fast_tanf, tanl(x), -1.2L, 1.2L, CLASS_NORMAL, 0x1.0p-18)
	ROW1_VAR(float, fast_expf, expl(x), -87.0L, 88.0L, CLASS_NORMAL, 2.0 + std::floor(std::fabs(1.173 * x)))
	ROW1_L(float, fast_logf, "(above 2)", logl(x), 2.0001L, 1.0e30L, CLASS_NORMAL, 3)
	ROW1_L(float, fast_log10f, "(above 2)", log10l(x), 2.0001L, 1.0e30L, CLASS_NORMAL, 3)
	ROW2_VAR(float, fast_powf, powl(x, y), 0.5L, 8.0L, CLASS_NORMAL,
	    2.0 + 3.0 * std::fabs(y) + std::fabs(y * std::log2(x)))
	ROW2(float, fast_fdividef, x / y, -1.0e6L, 1.0e6L, CLASS_NORMAL, 2)
	if (g_list_only)
		return 0;
	std::printf("%d rows, %d failed\n", g_stats.total, g_stats.failed);
	if (!ok)
		return EXIT_RUNTIME;
	return g_stats.failed < MAX_FAILED_ROWS ? g_stats.failed : MAX_FAILED_ROWS;
}
