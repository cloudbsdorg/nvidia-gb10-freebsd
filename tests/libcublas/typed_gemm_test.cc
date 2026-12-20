// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cassert>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>

#include <cublas_v2.h>

#if defined(TEST_HALF)
#include <cuda_fp16.h>
using Element = __half;
constexpr auto single = cublasHgemm;
constexpr auto strided = cublasHgemmStridedBatched;
constexpr auto pointers = cublasHgemmBatched;
#elif defined(TEST_DOUBLE)
using Element = double;
constexpr auto single = cublasDgemm;
constexpr auto strided = cublasDgemmStridedBatched;
constexpr auto pointers = cublasDgemmBatched;
#elif defined(TEST_COMPLEX)
#include <cuComplex.h>
#if defined(TEST_COMPLEX_DOUBLE)
using Element = cuDoubleComplex;
constexpr auto single = cublasZgemm;
constexpr auto strided = cublasZgemmStridedBatched;
constexpr auto pointers = cublasZgemmBatched;
#else
using Element = cuComplex;
constexpr auto single = cublasCgemm;
constexpr auto strided = cublasCgemmStridedBatched;
constexpr auto pointers = cublasCgemmBatched;
#endif
#else
#error select TEST_HALF, TEST_DOUBLE or TEST_COMPLEX
#endif

enum class Form { single, strided, pointers };
constexpr int rows = 1, cols = 1, inner = 2;
constexpr int transposed_ld = inner;
constexpr int out_ld = 1;
constexpr int gap = 1;
constexpr int input_stride = inner + gap;
constexpr int out_stride = out_ld + gap;
constexpr int batches = 2;
constexpr int batch_padding = 1;

static Element
number(double real, [[maybe_unused]] double imag = 0.0)
{
#if defined(TEST_HALF)
	return __float2half_rn(static_cast<float>(real));
#elif defined(TEST_COMPLEX_DOUBLE)
	return Element{real, imag};
#elif defined(TEST_COMPLEX)
	return make_cuComplex(static_cast<float>(real), static_cast<float>(imag));
#else
	return real;
#endif
}

static void
expect(Element value, double real, [[maybe_unused]] double imag = 0.0)
{
#if defined(TEST_HALF)
	assert(__half2float(value) == real);
#elif defined(TEST_COMPLEX)
	assert(value.x == real);
	assert(value.y == imag);
#else
	assert(value == real);
#endif
}

struct Call {
	cublasHandle_t handle;
	cublasOperation_t op_a = CUBLAS_OP_C, op_b = CUBLAS_OP_N;
	int m = rows, n = cols, k = inner;
	int lda = transposed_ld, ldb = inner, ldc = out_ld;
	int count = batches;
	long long sa = input_stride, sb = input_stride, sc = out_stride;
	const Element *alpha, *beta;
	const Element *a, *b;
	Element *c;
	const Element *const *a_array, *const *b_array;
	Element *const *c_array;
};

static cublasStatus_t
invoke(Form form, const Call &x)
{
	switch (form) {
	case Form::single:
		return single(x.handle, x.op_a, x.op_b, x.m, x.n, x.k, x.alpha,
		    x.a, x.lda, x.b, x.ldb, x.beta, x.c, x.ldc);
	case Form::strided:
		return strided(x.handle, x.op_a, x.op_b, x.m, x.n, x.k, x.alpha,
		    x.a, x.lda, x.sa, x.b, x.ldb, x.sb, x.beta,
		    x.c, x.ldc, x.sc, x.count);
	case Form::pointers:
		return pointers(x.handle, x.op_a, x.op_b, x.m, x.n, x.k, x.alpha,
		    x.a_array, x.lda, x.b_array, x.ldb, x.beta, x.c_array, x.ldc,
		    x.count);
	}
	std::abort();
}

static void
verify_invalid(Form form, const Call &call, double initial, double initial_imag)
{
	const auto invalid = [&](const Call &args, cublasStatus_t expected =
	    CUBLAS_STATUS_INVALID_VALUE) {
		assert(invoke(form, args) == expected);
		expect(call.c[0], initial, initial_imag);
		expect(call.c[out_stride], initial, initial_imag);
	};

	Call bad = call;
	bad.handle = nullptr;
	invalid(bad, CUBLAS_STATUS_NOT_INITIALIZED);
	bad = call;
	bad.op_a = CUBLAS_OP_CONJG;
	invalid(bad);
	bad = call;
	bad.op_b = CUBLAS_OP_CONJG;
	invalid(bad);
	for (int Call::*field : {&Call::m, &Call::n, &Call::k}) {
		bad = call;
		bad.*field = -1;
		invalid(bad);
	}
	for (int Call::*field : {&Call::lda, &Call::ldb, &Call::ldc}) {
		bad = call;
		bad.*field = 0;
		invalid(bad);
	}
	for (const Element *Call::*field : {&Call::alpha, &Call::beta}) {
		bad = call;
		bad.*field = nullptr;
		invalid(bad);
	}
	bad = call;
	bad.a = nullptr;
	bad.a_array = nullptr;
	invalid(bad);
	bad = call;
	bad.b = nullptr;
	bad.b_array = nullptr;
	invalid(bad);
	bad = call;
	bad.c = nullptr;
	bad.c_array = nullptr;
	invalid(bad);
	if (form != Form::single) {
		bad = call;
		bad.count = -1;
		invalid(bad);
		bad.count = 0;
		invalid(bad, CUBLAS_STATUS_SUCCESS);
	}
#if defined(TEST_DOUBLE) || defined(TEST_COMPLEX)
	if (form == Form::strided)
		for (long long Call::*field : {&Call::sa, &Call::sb, &Call::sc}) {
			bad = call;
			bad.*field = 0;
			invalid(bad);
			bad.*field = std::numeric_limits<long long>::max();
			invalid(bad);
			bad.*field = std::numeric_limits<long long>::min();
			invalid(bad);
		}
#endif
#if defined(TEST_COMPLEX)
	bad = call;
	bad.op_a = CUBLAS_OP_N;
	bad.m = bad.k = bad.lda = bad.ldb = bad.ldc =
	    std::numeric_limits<int>::max();
	invalid(bad);
	if (form == Form::strided) {
		bad = call;
		bad.sa = std::numeric_limits<std::ptrdiff_t>::max() /
		    static_cast<long long>(sizeof(Element));
		invalid(bad);
	}
#endif
	bad = call;
	bad.m = 0;
	invalid(bad, CUBLAS_STATUS_SUCCESS);
	bad = call;
	bad.n = 0;
	invalid(bad, CUBLAS_STATUS_SUCCESS);
}

constexpr double padding = -19.0;
constexpr double initial = 7.0;
constexpr double initial_imag = 11.0;

static void
expect_cells(Form form, const Element *out, double first, double first_y,
    double second, double second_y)
{
	if (form == Form::pointers) {
		expect(out[0], second, second_y);
		expect(out[out_stride], first, first_y);
	} else {
		expect(out[0], first, first_y);
		if (form == Form::strided)
			expect(out[out_stride], second, second_y);
		else
			expect(out[out_stride], initial, initial_imag);
	}
	expect(out[batch_padding], padding);
	expect(out[out_stride + batch_padding], padding);
}

#if defined(TEST_COMPLEX)
static void
verify_complex_inputs(Form form, const Call &call, const Element &zero,
    const Element &poison, double scaled_initial, double scaled_imag)
{
	Element *out = call.c;

	out[0] = out[out_stride] = number(initial, initial_imag);
	Call both_conjugated = call;
	both_conjugated.op_b = CUBLAS_OP_C;
	// Transposed B is stored as a packed row rather than a column.
	both_conjugated.ldb = cols;
	assert(invoke(form, both_conjugated) == CUBLAS_STATUS_SUCCESS);
	// The conjugated products before alpha are -8-22i and 12-10i.
	constexpr double first_both_real = 24.0, first_both_imag = -48.0;
	constexpr double second_both_real = 52.0, second_both_imag = -4.0;
	expect_cells(form, out, first_both_real, first_both_imag, second_both_real,
	    second_both_imag);

	out[0] = out[out_stride] = number(initial, initial_imag);
	const Element poisoned_left[] = {poison, poison, poison, poison, poison, poison};
	const Element *poisoned_pointers[] = {
	    poisoned_left, poisoned_left + input_stride
	};
	Call zero_alpha = call;
	zero_alpha.alpha = &zero;
	zero_alpha.a = poisoned_left;
	zero_alpha.a_array = poisoned_pointers;
	assert(invoke(form, zero_alpha) == CUBLAS_STATUS_SUCCESS);
	expect_cells(form, out, scaled_initial, scaled_imag, scaled_initial, scaled_imag);
}
#endif

#if defined(TEST_COMPLEX_DOUBLE)
static void
verify_double_precision(Form form, const Call &call)
{
	// The real perturbation is lost if either operands or scales narrow.
	constexpr double epsilon = 0x1p-40;
	const Element alpha = number(1.0 + epsilon);
	const Element beta = number(0.0);
	const Element a[] = { number(1.0, epsilon), number(padding),
	    number(1.0, epsilon), number(padding) };
	const Element b[] = { number(1.0 + epsilon), number(padding),
	    number(1.0 + epsilon), number(padding) };
	const Element *a_pointers[] = { a, a + out_stride };
	const Element *b_pointers[] = { b, b + out_stride };
	Call precise = call;

	call.c[0] = call.c[out_stride] = number(initial, initial_imag);
	precise.k = 1;
	precise.a = a;
	precise.b = b;
	precise.a_array = a_pointers;
	precise.b_array = b_pointers;
	precise.sa = precise.sb = out_stride;
	precise.alpha = &alpha;
	precise.beta = &beta;
	assert(invoke(form, precise) == CUBLAS_STATUS_SUCCESS);
	// The real and imaginary results are (1+e)² and -e(1+e)².
	const double scaled = (1.0 + epsilon) * (1.0 + epsilon);
	const double imag = -epsilon * scaled;
	expect_cells(form, call.c, scaled, imag, scaled, imag);
}
#endif

static void
verify(Form form)
{
#if defined(TEST_DOUBLE)
	constexpr double alpha_value = 2.0 + 0x1p-40;
	constexpr double beta_value = 1.0 + 0x1p-42;
#else
	constexpr double alpha_value = 2.0, beta_value = 1.0;
#endif
	constexpr double alpha_imag = 1.0, beta_imag = -1.0;
#if defined(TEST_DOUBLE)
	// This increment survives double, but disappears after narrowing to float.
	constexpr double left0 = 1.0 + 0x1p-40;
#else
	constexpr double left0 = 2.0;
#endif

	const Element left[] = {
	    number(left0, 3.0), number(-1.0), number(padding),
	    number(3.0, -1.0), number(1.0), number(padding),
	};
	const Element right[] = {
	    number(4.0, 5.0), number(1.0), number(padding),
	    number(2.0, 4.0), number(2.0), number(padding),
	};
	const Element alpha = number(alpha_value, alpha_imag);
	const Element beta = number(beta_value, beta_imag);
	Element out[] = { number(initial, initial_imag), number(padding),
	    number(initial, initial_imag), number(padding) };

	// Reverse the input arrays to make the pointer and strided paths distinct.
	const Element *left_pointers[] = { left + input_stride, left };
	const Element *right_pointers[] = { right + input_stride, right };
	Element *out_pointers[] = { out, out + out_stride };
	cublasHandle_t handle;
	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	const Call call{ .handle = handle, .alpha = &alpha, .beta = &beta,
	    .a = left, .b = right, .c = out, .a_array = left_pointers,
	    .b_array = right_pointers, .c_array = out_pointers };

	verify_invalid(form, call, initial, initial_imag);

	assert(invoke(form, call) == CUBLAS_STATUS_SUCCESS);
#if defined(TEST_COMPLEX)
	// conj(2+3i)*(4+5i)-1 = 22-2i.  conj(3-i)*(2+4i)+2 = 4+14i.
	// Multiplying by 2+i and adding (1-i)*(7+11i) yields these outputs.
	constexpr double first_real = 64.0, first_imag = 22.0;
	constexpr double second_real = 12.0, second_imag = 36.0;
#else
	constexpr double first_real = alpha_value * (left0 * 4.0 - 1.0) +
	    beta_value * initial;
	constexpr double second_real = alpha_value * (3.0 * 2.0 + 2.0) +
	    beta_value * initial;
	constexpr double first_imag = 0.0, second_imag = 0.0;
#endif
	const auto expect_batch = [&](double first, double first_y, double second,
	    double second_y) {
		expect_cells(form, out, first, first_y, second, second_y);
	};
	expect_batch(first_real, first_imag, second_real, second_imag);

#if defined(TEST_COMPLEX)
	constexpr double scaled_initial = beta_value * initial -
	    beta_imag * initial_imag;
	constexpr double scaled_imag = beta_value * initial_imag +
	    beta_imag * initial;
#else
	constexpr double scaled_initial = beta_value * initial;
	constexpr double scaled_imag = 0.0;
#endif
	const Element zero = number(0.0);
	const double nan = std::numeric_limits<double>::quiet_NaN();
	const Element poison = number(nan, nan);
	out[0] = poison;
	out[out_stride] = form == Form::single ?
	    number(initial, initial_imag) : poison;
	Call product_only = call;
	product_only.beta = &zero;
	assert(invoke(form, product_only) == CUBLAS_STATUS_SUCCESS);
	expect_batch(first_real - scaled_initial, first_imag - scaled_imag,
	    second_real - scaled_initial, second_imag - scaled_imag);

	out[0] = out[out_stride] = number(initial, initial_imag);
	Call scale_only = call;
	scale_only.k = 0;
#if defined(TEST_DOUBLE) || defined(TEST_COMPLEX)
	if (form != Form::pointers)
		scale_only.a = scale_only.b = nullptr;
#endif
	assert(invoke(form, scale_only) == CUBLAS_STATUS_SUCCESS);
	expect_batch(scaled_initial, scaled_imag, scaled_initial, scaled_imag);
#if defined(TEST_COMPLEX)
	verify_complex_inputs(form, call, zero, poison, scaled_initial, scaled_imag);
#endif
#if defined(TEST_COMPLEX_DOUBLE)
	verify_double_precision(form, call);
#endif
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
}


int
main(int argc, char **argv)
{
	Form form;
	if (argc == 2 && std::strcmp(argv[1], "single") == 0)
		form = Form::single;
	else if (argc == 2 && std::strcmp(argv[1], "strided") == 0)
		form = Form::strided;
	else if (argc == 2 && std::strcmp(argv[1], "pointers") == 0)
		form = Form::pointers;
	else {
		std::fprintf(stderr, "usage: typed-gemm-test single|strided|pointers\n");
		return EXIT_FAILURE;
	}
	verify(form);
}
