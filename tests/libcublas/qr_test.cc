// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
#include <cmath>
#include <cstring>

#include "qr_fixture.h"

struct QrHost {
	const QrMatrix initial = make_input(max_rows, false);
	QrMatrix output = initial;
	Element *a[1] = {output.packed.data()};
	Element *tau[1] = {output.tau.data()};
	int info = untouched;
};

static void
check_geometry_errors(cublasHandle_t h)
{
	QrHost q;
	constexpr int wide_extent = std::numeric_limits<int>::max();
	enum Argument {
		rows_argument = -2,
		columns_argument = -3,
		leading_argument = -5,
		batch_argument = -8,
	};

	const auto check = [&](int m, int n, int ld, int batch, Argument arg) {
		q.info = untouched;
		assert(qr_factor(h, m, n, q.a, ld, q.tau, &q.info, batch) ==
		    CUBLAS_STATUS_INVALID_VALUE);
		assert(q.info == arg);
	};
	assert(qr_factor(nullptr, max_rows, cols, q.a, leading, q.tau,
	    &q.info, 1) == CUBLAS_STATUS_NOT_INITIALIZED);
	assert(q.info == untouched);
	assert(qr_factor(h, max_rows, cols, q.a, leading, q.tau,
	    nullptr, 1) == CUBLAS_STATUS_INVALID_VALUE);
	check(-1, cols, leading, 1, rows_argument);
	check(max_rows, -1, leading, 1, columns_argument);
	check(max_rows, cols, max_rows - 1, 1, leading_argument);
	check(wide_extent, wide_extent, wide_extent, 1, leading_argument);
	check(max_rows, cols, leading, -1, batch_argument);
	check_untouched(q.output, q.initial);
}

static void
check_pointer_errors(cublasHandle_t h)
{
	QrHost q;
	Element *a[] = {q.a[0], nullptr};
	Element *tau[] = {q.tau[0], nullptr};
	enum Argument { matrix_argument = -4, tau_argument = -6 };

	const auto check = [&](Element *const *matrices, Element *const *taus,
	    Argument arg) {
		q.info = untouched;
		assert(qr_factor(h, max_rows, cols, matrices, leading, taus,
		    &q.info, members) == CUBLAS_STATUS_INVALID_VALUE);
		assert(q.info == arg);
		check_untouched(q.output, q.initial);
	};

	check(nullptr, tau, matrix_argument);
	check(a, tau, matrix_argument);
	a[1] = q.a[0];
	check(a, nullptr, tau_argument);
	check(a, tau, tau_argument);
}

static void
check_empty(cublasHandle_t h)
{
	int info = untouched;

	assert(qr_factor(h, 0, cols, nullptr, 1, nullptr, &info, members) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(info == no_error);
	info = untouched;
	assert(qr_factor(h, max_rows, 0, nullptr, leading, nullptr, &info,
	    members) == CUBLAS_STATUS_SUCCESS);
	assert(info == no_error);
	info = untouched;
	assert(qr_factor(h, max_rows, cols, nullptr, leading, nullptr, &info, 0) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(info == no_error);
}

static void
check_batch(cublasHandle_t h, int rows)
{
	const QrMatrix originals[] = {make_input(rows, false), make_input(rows, true)};
	QrMatrix outputs[] = {originals[0], originals[1]};
	Element *a[] = {outputs[1].packed.data(), outputs[0].packed.data()};
	Element *tau[] = {outputs[1].tau.data(), outputs[0].tau.data()};
	int info = untouched;

	assert(qr_factor(h, rows, cols, a, leading, tau, &info, members) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(info == no_error);
	for (int batch = 0; batch < members; batch++)
		check_reconstruction(outputs[batch], originals[batch], rows);
	// An exactly zero input column remains zero even in a deficient batch.
	expect(outputs[1].packed[column_index(rows < cols ? rows - 1 : cols - 1,
	    cols - 1, leading)], scalar(0));
}

static void
check_zero_and_single(cublasHandle_t h)
{
	QrHost q;
	for (int c = 0; c < cols; c++)
		for (int r = 0; r < max_rows; r++)
			q.output.packed[column_index(r, c, leading)] = element(scalar(0));
	QrMatrix zero = q.output;
	assert(qr_factor(h, max_rows, cols, q.a, leading, q.tau, &q.info, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(q.info == no_error);
	check_reconstruction(q.output, zero, max_rows);
	for (int k = 0; k < cols; k++)
		expect(q.output.tau[k], scalar(0));

	// Complex diagonal-only reflectors must rotate the phase of alpha.
	const Scalar phase = scalar(3.0, 4.0);
	q.output.packed[0] = element(phase);
	assert(qr_factor(h, 1, 1, q.a, leading, q.tau, &q.info, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(q.info == no_error);
	const Scalar diagonal = value(q.output.packed[0]);
	assert(diagonal.imag() == 0.0);
	expect(element((scalar(1.0) - value(q.output.tau[0])) * diagonal), phase);
}

static void
check_scaled_column(cublasHandle_t h)
{
#if defined(TEST_DOUBLE) || defined(TEST_COMPLEX_DOUBLE)
	// Squaring either value underflows or overflows in binary64.
	constexpr double tiny = 0x1p-900, large = 0x1.8p1023;
#else
	// Squaring either value underflows or overflows in binary32.
	constexpr double tiny = 0x1p-100, large = 0x1.8p127;
#endif
	constexpr int rows = 2;
	constexpr double fraction = 0x1p-5;

	for (double scale : {tiny, large}) {
		QrHost q;
		const Scalar head = scalar(1.0);
		const Scalar tail = scalar(fraction, -fraction);

		q.output.packed[0] = element(head * scale);
		q.output.packed[1] = element(tail * scale);
		assert(qr_factor(h, rows, 1, q.a, leading, q.tau, &q.info, 1) ==
		    CUBLAS_STATUS_SUCCESS);
		assert(q.info == no_error);
		// Normalize the stored R diagonal before reconstructing, since
		// the unnormalized intermediate tau*R can overflow on its own.
		const Scalar beta = value(q.output.packed[0]) / scale;
		const Scalar tau = value(q.output.tau[0]);
		const Scalar packed_tail = value(q.output.packed[1]);

		expect(element((scalar(1) - tau) * beta), head);
		expect(element(-tau * beta * packed_tail), tail);
	}
}

#if defined(TEST_DOUBLE) || defined(TEST_COMPLEX_DOUBLE)
static void
check_large_reflector_update(cublasHandle_t h)
{
	QrHost q;
	constexpr int square = 2;
	constexpr double large = 0x1.8p1023;
	const Scalar tail = scalar(1.0);
	const Scalar rhs = scalar(1.0, 0x1p-3);

	q.output.packed[0] = element(scalar(0.0));
	q.output.packed[1] = element(tail * large);
	q.output.packed[leading] = element(rhs * large);
	q.output.packed[leading + 1] = element(rhs * large);

	// The first reflector interchanges the two rows and negates both.
	// tau*v^H*x would overflow, but every element of R is representable.
	assert(qr_factor(h, square, square, q.a, leading, q.tau, &q.info, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(q.info == no_error);
	expect(element(value(q.output.packed[0]) / large), -tail);
	expect(element(value(q.output.packed[leading]) / large), -rhs);
	const double final_diagonal = rhs.imag() == 0 ? -rhs.real() :
	    std::abs(rhs);

	expect(element(value(q.output.packed[leading + 1]) / large),
	    scalar(final_diagonal));
}
#endif

#if defined(TEST_COMPLEX_DOUBLE)
static void
check_large_complex_tail_update(cublasHandle_t h)
{
	QrHost q;
	constexpr int square = 2;
	constexpr double large = 0x1.8p1023;
	const double root_half = std::sqrt(0.5);
	const double head = (root_half - 1) * large;

	q.output.packed[0] = element(scalar(0.0));
	q.output.packed[1] = element(scalar(root_half, root_half));
	q.output.packed[leading] = element(scalar(head, head));
	q.output.packed[leading + 1] = element(scalar(0.0, -large));

	// Here v[1] = (1+i)/sqrt(2) and both components of delta are large.
	// Each delta component fits, but Im(v[1]*delta) does not. Its sum
	// with the original imaginary component is representable.
	assert(qr_factor(h, square, square, q.a, leading, q.tau, &q.info, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(q.info == no_error);
	const Scalar trailing = value(q.output.packed[leading + 1]) / large;

	assert(std::isfinite(trailing.real()) && "finite complex reflector tail");
	expect(element(value(q.output.packed[leading]) / large),
	    scalar(root_half, root_half));
	expect(element(scalar(std::abs(trailing.real()), trailing.imag())),
	    scalar(2 * root_half - 1));
}
#endif

static void
check_backend_unavailable(cublasHandle_t h)
{
	QrHost q;

	assert(qr_factor(h, max_rows, cols, q.a, leading, q.tau, &q.info, 1) ==
	    CUBLAS_STATUS_NOT_SUPPORTED);
	assert(q.info == no_error);
	check_untouched(q.output, q.initial);
}

int
main(int argc, char **argv)
{
	cublasHandle_t h;
	assert(cublasCreate(&h) == CUBLAS_STATUS_SUCCESS);
	if (argc > 1 && std::strcmp(argv[1], "unavailable") == 0) {
		check_backend_unavailable(h);
	} else {
		constexpr int wide_rows = cols - 1;

		check_geometry_errors(h);
		check_pointer_errors(h);
		check_empty(h);
		check_batch(h, max_rows);
		check_batch(h, wide_rows);
		check_zero_and_single(h);
		check_scaled_column(h);
#if defined(TEST_DOUBLE) || defined(TEST_COMPLEX_DOUBLE)
		check_large_reflector_update(h);
#endif
#if defined(TEST_COMPLEX_DOUBLE)
		check_large_complex_tail_update(h);
#endif
	}
	assert(cublasDestroy(h) == CUBLAS_STATUS_SUCCESS);
}
