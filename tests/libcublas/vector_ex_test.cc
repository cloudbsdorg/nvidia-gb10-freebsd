/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>

#include <cublas_v2.h>
#include <cuda_bf16.h>
#include <cuda_fp16.h>

#define CHECK(condition) do {						\
	if (!(condition)) {						\
		std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__,	\
		    #condition);					\
		std::exit(EXIT_FAILURE);				\
	}								\
} while (0)

enum {
	LENGTH = 2,
	FIRST = 0,
	PADDING,
	LAST,
	STRIDE = LAST,
	REVERSE_STRIDE = -STRIDE,
	EMPTY_LENGTH = 0,
	NO_STRIDE = 0,
};

template<typename T>
struct vector_values {
	T x_first;
	T x_last;
	T y_first;
	T y_last;
	T axpy_first;
	T axpy_last;
	T dot;
	T scal_first;
	T scal_last;
};

template<typename T>
static vector_values<T>
real_values()
{
	return {
		.x_first = T(3),
		.x_last = T(-4),
		.y_first = T(2),
		.y_last = T(-1),
		.axpy_first = T(-6),
		.axpy_last = T(5),
		.dot = T(-11),
		.scal_first = T(6),
		.scal_last = T(-8),
	};
}

template<typename T>
static vector_values<std::complex<T>>
complex_values()
{
	return {
		.x_first = {1, 2},
		.x_last = {2, 4},
		.y_first = {3, 2},
		.y_last = {-1, 1},
		.axpy_first = {7, 10},
		.axpy_last = {1, 5},
		.dot = {-5, 15},
		.scal_first = {2, 4},
		.scal_last = {4, 8},
	};
}

#if defined(TEST_AXPY)
template<typename T, typename Alpha, typename Real>
static void
check_tuple(cublasHandle_t handle, cudaDataType type, cudaDataType scalar,
    cudaDataType compute, cudaDataType, const vector_values<T> &values)
{
	const T sentinel(72);
	const Alpha alpha(2);
	const T x[] = {values.x_first, sentinel, values.x_last};
	T y[] = {values.y_first, sentinel, values.y_last};

	CHECK(cublasAxpyEx(handle, LENGTH, &alpha, scalar, x, type,
	    REVERSE_STRIDE, y, type, STRIDE, compute) == CUBLAS_STATUS_SUCCESS);
	CHECK(y[FIRST] == values.axpy_first);
	CHECK(y[LAST] == values.axpy_last);
	CHECK(y[PADDING] == sentinel);
}
#elif defined(TEST_DOT) || defined(TEST_DOTC)
#if defined(TEST_DOTC)
static constexpr auto dot_ex = cublasDotcEx;
static constexpr bool conjugates_first = true;
#else
static constexpr auto dot_ex = cublasDotEx;
static constexpr bool conjugates_first = false;
#endif

template<typename T>
static T
dot_expected(const vector_values<T> &values)
{
	return (values.dot);
}

template<typename T>
static std::complex<T>
dot_expected(const vector_values<std::complex<T>> &values)
{
	if (conjugates_first)
		return (std::conj(values.x_last) * values.y_first +
		    std::conj(values.x_first) * values.y_last);
	return (values.dot);
}

template<typename T, typename Alpha, typename Real>
static void
check_tuple(cublasHandle_t handle, cudaDataType type, cudaDataType,
    cudaDataType compute, cudaDataType, const vector_values<T> &values)
{
	const T sentinel(72);
	const T x[] = {values.x_first, sentinel, values.x_last};
	const T y[] = {values.y_first, sentinel, values.y_last};
	T dot = sentinel;

	CHECK(dot_ex(handle, LENGTH, x, type, REVERSE_STRIDE, y, type,
	    STRIDE, &dot, type, compute) == CUBLAS_STATUS_SUCCESS);
	CHECK(dot == dot_expected(values));
	CHECK(dot_ex(handle, EMPTY_LENGTH, nullptr, type, STRIDE, nullptr,
	    type, STRIDE, &dot, type, compute) == CUBLAS_STATUS_SUCCESS);
	CHECK(dot == T(0));
}
#elif defined(TEST_NRM2)
template<typename T, typename Alpha, typename Real>
static void
check_tuple(cublasHandle_t handle, cudaDataType type, cudaDataType,
    cudaDataType compute, cudaDataType real, const vector_values<T> &values)
{
	const T sentinel(72);
	const T x[] = {values.x_first, sentinel, values.x_last};
	Real norm;

	CHECK(cublasNrm2Ex(handle, LENGTH, x, type, STRIDE, &norm, real, compute) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(norm == Real(5));
	CHECK(cublasNrm2Ex(handle, EMPTY_LENGTH, nullptr, type, STRIDE, &norm,
	    real, compute) == CUBLAS_STATUS_SUCCESS);
	CHECK(norm == Real(0));
	norm = Real(5);
	CHECK(cublasNrm2Ex(handle, LENGTH, nullptr, type, NO_STRIDE, &norm,
	    real, compute) == CUBLAS_STATUS_SUCCESS);
	CHECK(norm == Real(0));
	norm = Real(5);
	CHECK(cublasNrm2Ex(handle, LENGTH, nullptr, type, REVERSE_STRIDE, &norm,
	    real, compute) == CUBLAS_STATUS_SUCCESS);
	CHECK(norm == Real(0));
}
#elif defined(TEST_SCAL)
template<typename T, typename Alpha, typename Real>
static void
check_tuple(cublasHandle_t handle, cudaDataType type, cudaDataType scalar,
    cudaDataType compute, cudaDataType, const vector_values<T> &values)
{
	const T sentinel(72);
	const Alpha alpha(2);
	T x[] = {values.x_first, sentinel, values.x_last};

	CHECK(cublasScalEx(handle, LENGTH, &alpha, scalar, x, type, STRIDE,
	    compute) == CUBLAS_STATUS_SUCCESS);
	CHECK(x[FIRST] == values.scal_first);
	CHECK(x[LAST] == values.scal_last);
	CHECK(x[PADDING] == sentinel);
}
#else
#error "Select one Vector Ex entry point"
#endif

static void
check_supported_tuples(cublasHandle_t handle)
{
#if defined(TEST_NRM2)
	const cudaDataType complex_float_execution = CUDA_R_32F;
	const cudaDataType complex_double_execution = CUDA_R_64F;
#else
	const cudaDataType complex_float_execution = CUDA_C_32F;
	const cudaDataType complex_double_execution = CUDA_C_64F;
#endif

	check_tuple<__half, float, __half>(handle, CUDA_R_16F, CUDA_R_32F,
	    CUDA_R_32F, CUDA_R_16F, real_values<__half>());
	check_tuple<__nv_bfloat16, float, __nv_bfloat16>(handle, CUDA_R_16BF,
	    CUDA_R_32F, CUDA_R_32F, CUDA_R_16BF, real_values<__nv_bfloat16>());
	check_tuple<float, float, float>(handle, CUDA_R_32F, CUDA_R_32F,
	    CUDA_R_32F, CUDA_R_32F, real_values<float>());
	check_tuple<double, double, double>(handle, CUDA_R_64F, CUDA_R_64F,
	    CUDA_R_64F, CUDA_R_64F, real_values<double>());
	check_tuple<std::complex<float>, std::complex<float>, float>(handle,
	    CUDA_C_32F, CUDA_C_32F, complex_float_execution, CUDA_R_32F,
	    complex_values<float>());
	check_tuple<std::complex<double>, std::complex<double>, double>(handle,
	    CUDA_C_64F, CUDA_C_64F, complex_double_execution, CUDA_R_64F,
	    complex_values<double>());
}

#if defined(TEST_AXPY)
static void
check_failures(cublasHandle_t handle)
{
	const float alpha = 1;
	const float x[LENGTH] = {1, 1};
	const double wide[LENGTH] = {1, 1};
	float y[LENGTH] = {};

	CHECK(cublasAxpyEx(nullptr, LENGTH, &alpha, CUDA_R_32F, x, CUDA_R_32F,
	    1, y, CUDA_R_32F, 1, CUDA_R_32F) == CUBLAS_STATUS_NOT_INITIALIZED);
	CHECK(cublasAxpyEx(handle, LENGTH, &alpha, CUDA_R_32F, wide, CUDA_R_64F,
	    1, y, CUDA_R_32F, 1, CUDA_R_32F) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(cublasAxpyEx(handle, LENGTH, &alpha, CUDA_R_8I, x, CUDA_R_32F,
	    1, y, CUDA_R_32F, 1, CUDA_R_32F) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasAxpyEx(handle, LENGTH, &alpha, CUDA_R_32F, x, CUDA_R_8I,
	    1, y, CUDA_R_32F, 1, CUDA_R_32F) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasAxpyEx(handle, LENGTH, &alpha, CUDA_R_32F, x, CUDA_R_32F,
	    1, y, CUDA_R_8I, 1, CUDA_R_32F) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasAxpyEx(handle, LENGTH, &alpha, CUDA_R_32F, x, CUDA_R_32F,
	    1, y, CUDA_R_32F, 1, CUDA_R_8I) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(y[FIRST] == 0 && y[FIRST + 1] == 0);
}
#elif defined(TEST_DOT) || defined(TEST_DOTC)
template<typename T>
static void
check_widened_reduction(cublasHandle_t handle, cudaDataType type, float ulp)
{
	const T x[] = {T(1), T(ulp / 2), T(ulp / 2)};
	const T y[] = {T(1), T(1), T(1)};
	const int count = static_cast<int>(sizeof(x) / sizeof(x[0]));
	T dot;

	CHECK(dot_ex(handle, count, x, type, 1, y, type, 1, &dot, type,
	    CUDA_R_32F) == CUBLAS_STATUS_SUCCESS);
	CHECK(dot == T(1 + ulp));
}

static void
check_failures(cublasHandle_t handle)
{
	const float x[LENGTH] = {1, 1};
	const double wide[LENGTH] = {1, 1};
	const float y[LENGTH] = {1, 1};
	float dot = 0;

	CHECK(dot_ex(nullptr, LENGTH, x, CUDA_R_32F, 1, y, CUDA_R_32F,
	    1, &dot, CUDA_R_32F, CUDA_R_32F) == CUBLAS_STATUS_NOT_INITIALIZED);
	CHECK(dot_ex(handle, LENGTH, wide, CUDA_R_64F, 1, y, CUDA_R_32F,
	    1, &dot, CUDA_R_32F, CUDA_R_32F) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(dot_ex(handle, LENGTH, x, CUDA_R_8I, 1, y, CUDA_R_32F,
	    1, &dot, CUDA_R_32F, CUDA_R_32F) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(dot_ex(handle, LENGTH, x, CUDA_R_32F, 1, y, CUDA_R_8I,
	    1, &dot, CUDA_R_32F, CUDA_R_32F) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(dot_ex(handle, LENGTH, x, CUDA_R_32F, 1, y, CUDA_R_32F,
	    1, &dot, CUDA_R_8I, CUDA_R_32F) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(dot_ex(handle, LENGTH, x, CUDA_R_32F, 1, y, CUDA_R_32F,
	    1, &dot, CUDA_R_32F, CUDA_R_8I) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(dot == 0);
}

static void
check_dot_spans(cublasHandle_t handle)
{
	const float x[LENGTH] = {1, 1};
	float result = 1;
	const auto call = [handle](const float *left, int left_stride,
	    const float *right, int right_stride, float *out) {
		return (dot_ex(handle, LENGTH, left, CUDA_R_32F, left_stride,
		    right, CUDA_R_32F, right_stride, out, CUDA_R_32F, CUDA_R_32F));
	};
	const auto *unaddressable = reinterpret_cast<const float *>(
	    std::numeric_limits<std::uintptr_t>::max());

	CHECK(call(nullptr, 1, x, 1, &result) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(call(x, 1, nullptr, 1, &result) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(call(x, 1, x, 1, nullptr) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(call(x, NO_STRIDE, x, 1, &result) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(call(x, 1, x, NO_STRIDE, &result) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(call(unaddressable, 1, x, 1, &result) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(call(x, 1, unaddressable, 1, &result) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	CHECK(call(x, 1, x, 1, &result) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(result == 1);
	CHECK(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_HOST) ==
	    CUBLAS_STATUS_SUCCESS);
}
#elif defined(TEST_NRM2)
static void
check_scaled_reduction(cublasHandle_t handle, double magnitude)
{
	const double x[] = {magnitude, magnitude};
	const double tolerance = 4 * std::numeric_limits<double>::epsilon();
	double norm;

	CHECK(cublasNrm2Ex(handle, LENGTH, x, CUDA_R_64F, 1, &norm,
	    CUDA_R_64F, CUDA_R_64F) == CUBLAS_STATUS_SUCCESS);
	CHECK(std::isfinite(norm) && norm > 0);
	CHECK(std::abs(norm / magnitude - std::sqrt(2.0)) < tolerance);
}

static void
check_failures(cublasHandle_t handle)
{
	const float x[LENGTH] = {1, 1};
	const double wide[LENGTH] = {1, 1};
	float norm = 0;

	CHECK(cublasNrm2Ex(nullptr, LENGTH, x, CUDA_R_32F, 1, &norm,
	    CUDA_R_32F, CUDA_R_32F) == CUBLAS_STATUS_NOT_INITIALIZED);
	CHECK(cublasNrm2Ex(handle, LENGTH, wide, CUDA_R_64F, 1, &norm,
	    CUDA_R_32F, CUDA_R_32F) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(cublasNrm2Ex(handle, LENGTH, x, CUDA_R_32F, 1, nullptr,
	    CUDA_R_32F, CUDA_R_32F) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasNrm2Ex(handle, LENGTH, x, CUDA_R_8I, 1, &norm,
	    CUDA_R_32F, CUDA_R_32F) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasNrm2Ex(handle, LENGTH, x, CUDA_R_32F, 1, &norm,
	    CUDA_R_8I, CUDA_R_32F) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasNrm2Ex(handle, LENGTH, x, CUDA_R_32F, 1, &norm,
	    CUDA_R_32F, CUDA_R_8I) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(norm == 0);
}
#elif defined(TEST_SCAL)
static void
check_failures(cublasHandle_t handle)
{
	const float alpha = 2;
	float x[LENGTH] = {1, 1};
	double wide[LENGTH] = {1, 1};

	CHECK(cublasScalEx(nullptr, LENGTH, &alpha, CUDA_R_32F, x, CUDA_R_32F,
	    1, CUDA_R_32F) == CUBLAS_STATUS_NOT_INITIALIZED);
	CHECK(cublasScalEx(handle, LENGTH, &alpha, CUDA_R_32F, wide, CUDA_R_64F,
	    1, CUDA_R_32F) == CUBLAS_STATUS_NOT_SUPPORTED);
	CHECK(cublasScalEx(handle, LENGTH, &alpha, CUDA_R_8I, x, CUDA_R_32F,
	    1, CUDA_R_32F) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasScalEx(handle, LENGTH, &alpha, CUDA_R_32F, x, CUDA_R_8I,
	    1, CUDA_R_32F) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(cublasScalEx(handle, LENGTH, &alpha, CUDA_R_32F, x, CUDA_R_32F,
	    1, CUDA_R_8I) == CUBLAS_STATUS_INVALID_VALUE);
	CHECK(x[FIRST] == 1 && x[FIRST + 1] == 1);
}
#endif

int
main()
{
	cublasHandle_t handle;

	CHECK(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	check_supported_tuples(handle);
	check_failures(handle);
#if defined(TEST_DOT) || defined(TEST_DOTC)
	check_dot_spans(handle);
	/* The spacing between adjacent FP16 and BF16 values at 1. */
	static constexpr float HALF_ULP_AT_ONE = 0x1p-10f;
	static constexpr float BFLOAT_ULP_AT_ONE = 0x1p-7f;
	check_widened_reduction<__half>(handle, CUDA_R_16F, HALF_ULP_AT_ONE);
	check_widened_reduction<__nv_bfloat16>(handle, CUDA_R_16BF,
	    BFLOAT_ULP_AT_ONE);
#elif defined(TEST_NRM2)
	/* Choose a large finite input whose square overflows. */
	static constexpr double LARGE_INPUT = std::numeric_limits<double>::max() / 4;
	check_scaled_reduction(handle, LARGE_INPUT);
	check_scaled_reduction(handle, std::numeric_limits<double>::min());
#endif
	CHECK(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	return (EXIT_SUCCESS);
}
