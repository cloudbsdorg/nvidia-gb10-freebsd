// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
#include <cstdint>
#include <cstring>
#include <vector>

#include "getri_fixture.h"

struct Call {
	cublasHandle_t handle;
	int n = order, ald = lda, cld = ldc, batch = members;
	const Element *const *a;
	const int *pivots;
	Element *const *c;
	int *info;

	cublasStatus_t run() const
	{
		return invert(handle, n, a, ald, pivots, c, cld, info, batch);
	}
};

struct Host {
	InverseBatch values = make_inverse_batch();
	InverseBatchPointers tables = inverse_batch_pointers(values, &values);
	Call call;

	explicit Host(cublasHandle_t h)
	    : call{h, order, lda, ldc, members, tables.a, values.pivots, tables.c,
	        values.info}
	{
	}
};

static void
check_invalid(cublasHandle_t h)
{
	Host fixture(h);
	const auto verify = [](const Call &call) {
		assert(call.run() == CUBLAS_STATUS_INVALID_VALUE);
	};
	const Call good = fixture.call;
	Call bad = good;

	bad.handle = nullptr;
	assert(bad.run() == CUBLAS_STATUS_NOT_INITIALIZED);
	for (int Call::*field : {&Call::n, &Call::ald, &Call::cld, &Call::batch}) {
		bad = good;
		bad.*field = -1;
		verify(bad);
	}
	bad = good;
	bad.ald = order - 1;
	verify(bad);
	bad = good;
	bad.cld = order - 1;
	verify(bad);
	bad = good;
	bad.a = nullptr;
	verify(bad);
	bad = good;
	bad.c = nullptr;
	verify(bad);
	bad = good;
	bad.info = nullptr;
	verify(bad);
	const Element *missing_a[] = {fixture.tables.a[0], nullptr};
	Element *missing_c[] = {fixture.tables.c[0], nullptr};

	bad = good;
	bad.a = missing_a;
	verify(bad);
	bad = good;
	bad.c = missing_c;
	verify(bad);
	const InverseBatch before = make_inverse_batch();

	check_outputs(before, fixture.values, false, true);
}

static void
check_alias_rejected(cublasHandle_t h)
{
	Host fixture(h);
	// Both members are nonsingular. An alias in the later slot must be
	// rejected before the first inverse or either factor is changed.
	fixture.values.a[1] = make_factors(false);
	const InverseBatch before = fixture.values;
	Element *aliased[] = {fixture.tables.c[0], fixture.values.a[0].data()};
	Call call = fixture.call;

	call.c = aliased;
	call.cld = lda;
	assert(call.run() == CUBLAS_STATUS_INVALID_VALUE &&
	    "reject exact factor/output alias");
	check_outputs(before, fixture.values, false, true);
}

static void
check_offset_overlap_rejected(cublasHandle_t h)
{
	Host fixture(h);
	fixture.values.a[1] = make_factors(false);
	const InverseBatch before = fixture.values;
	Element *aliased[] = {fixture.tables.c[0], fixture.values.a[0].data() + 1};
	Call call = fixture.call;

	call.c = aliased;
	call.cld = lda;
	const auto status = call.run();

	assert(std::memcmp(fixture.values.a[0].data(), before.a[0].data(),
	    sizeof(Factor)) == 0 && "offset-overlap changed packed factors");
	assert(status == CUBLAS_STATUS_INVALID_VALUE);
	check_outputs(before, fixture.values, false, true);
}

static void
check_disjoint_padded_views(cublasHandle_t h)
{
	constexpr int leading = order + order + 1;
	std::array<Element, order * leading> storage;
	const Factor factor = make_factors(false);
	Inverse inverse;

	storage.fill(element(scalar(pad)));
	inverse.fill(element(scalar(pad)));
	for (int col = 0; col < order; col++)
		for (int row = 0; row < order; row++)
			storage[column_index(row, col, leading)] =
			    factor[column_index(row, col, lda)];

	// The two matrices have overlapping enclosing spans, but each column
	// of the output occupies only padding of the source's own column.
	const Element *a[] = {storage.data()};
	Element *c[] = {storage.data() + order};
	int info = untouched;

	assert(invert(h, order, a, leading, nullptr, c, leading, &info, 1) ==
	    CUBLAS_STATUS_SUCCESS);
	assert(info == factorization_success);
	for (int col = 0; col < order; col++) {
		for (int row = 0; row < order; row++) {
			expect(storage[column_index(row, col, leading)],
			    value(factor[column_index(row, col, lda)]));
			inverse[column_index(row, col, ldc)] =
			    storage[column_index(order + row, col, leading)];
		}
		expect(storage[column_index(leading - 1, col, leading)], scalar(pad));
	}
	check_inverse(factor, inverse, false);
}

static void
check_wrapping_views(cublasHandle_t h)
{
	Host fixture(h);
	constexpr auto end = std::numeric_limits<std::uintptr_t>::max();
	Element *wrapped = reinterpret_cast<Element *>(end - sizeof(Element) + 1);
	const Element *bad_a[] = {fixture.tables.a[0], wrapped};
	Element *bad_c[] = {fixture.tables.c[0], wrapped};
	Call call = fixture.call;

	call.a = bad_a;
	assert(call.run() == CUBLAS_STATUS_INVALID_VALUE);
	call = fixture.call;
	call.c = bad_c;
	assert(call.run() == CUBLAS_STATUS_INVALID_VALUE);
	check_outputs(make_inverse_batch(), fixture.values, false, true);
}

static void
check_extents(cublasHandle_t h)
{
	constexpr int extreme = std::numeric_limits<int>::max();
	static_assert(sizeof(Element) == 4 || sizeof(Element) == 8 ||
	    sizeof(Element) == 16);
	Host fixture(h);
	Call bad = fixture.call;

	bad.n = bad.ald = bad.cld = extreme;
	assert(bad.run() == CUBLAS_STATUS_INVALID_VALUE);
	// This dense input fits its byte span while the larger output LD does not.
	if constexpr (sizeof(Element) == sizeof(float))
		bad.n = extreme / 2 + 2;
	else if constexpr (sizeof(Element) == sizeof(double))
		bad.n = extreme / 2 - 1;
	else
		bad.n = extreme / 4 + 2;
	bad.ald = bad.n;
	assert(bad.run() == CUBLAS_STATUS_INVALID_VALUE);
	if constexpr (sizeof(Element) == sizeof(float)) {
		bad.cld = bad.n;
		bad.batch = extreme;
		assert(bad.run() == CUBLAS_STATUS_INVALID_VALUE);
	}
	check_outputs(make_inverse_batch(), fixture.values, false, true);
}

static void
check_empty(cublasHandle_t h)
{
	Host fixture(h);
	Call shape = fixture.call;

	shape.a = nullptr;
	shape.c = nullptr;
	shape.batch = 0;
	shape.info = nullptr;
	assert(shape.run() == CUBLAS_STATUS_SUCCESS);
	shape.n = 0;
	shape.ald = shape.cld = 1;
	shape.batch = members;
	shape.info = fixture.values.info;
	assert(shape.run() == CUBLAS_STATUS_SUCCESS);
	for (int info : fixture.values.info)
		assert(info == factorization_success);
}

static void
check_large_order(cublasHandle_t h)
{
	// MATINV's documented small-order ceiling does not apply to GETRI.
	constexpr int beyond_matinv = 33, leading = beyond_matinv + 1;
	std::vector<Element> a(leading * beyond_matinv, element(scalar(0)));
	std::vector<Element> c(leading * beyond_matinv, element(scalar(pad)));

	for (int col = 0; col < beyond_matinv; col++)
		a[column_index(col, col, leading)] = element(scalar(2));
	const Element *a_table[] = {a.data()};
	Element *c_table[] = {c.data()};
	int info = untouched;

	assert(invert(h, beyond_matinv, a_table, leading, nullptr, c_table, leading,
	    &info, 1) == CUBLAS_STATUS_SUCCESS);
	assert(info == factorization_success);
	for (int col = 0; col < beyond_matinv; col++) {
		for (int row = 0; row < beyond_matinv; row++)
			expect(c[column_index(row, col, leading)],
			    scalar(row == col ? 0.5 : 0));
		expect(c[column_index(beyond_matinv, col, leading)], scalar(pad));
	}
}

static void
verify_host(cublasHandle_t h, bool pivoted)
{
	Host fixture(h);
	const InverseBatch before = fixture.values;
	if (!pivoted)
		fixture.call.pivots = nullptr;

	assert(fixture.call.run() == CUBLAS_STATUS_SUCCESS);
	check_outputs(before, fixture.values, pivoted, false);
}

int
main(int argc, char **argv)
{
	cublasHandle_t h;
	assert(cublasCreate(&h) == CUBLAS_STATUS_SUCCESS);
	if (argc > 1 && std::strcmp(argv[1], "unavailable") == 0) {
		Host fixture(h);
		assert(fixture.call.run() == CUBLAS_STATUS_NOT_SUPPORTED);
		check_outputs(make_inverse_batch(), fixture.values, false, true);
	} else {
		check_invalid(h);
		check_alias_rejected(h);
		check_offset_overlap_rejected(h);
		check_disjoint_padded_views(h);
		check_wrapping_views(h);
		check_extents(h);
		check_empty(h);
		verify_host(h, true);
		verify_host(h, false);
		check_large_order(h);
	}
	assert(cublasDestroy(h) == CUBLAS_STATUS_SUCCESS);
}
