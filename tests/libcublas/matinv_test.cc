// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
#include <cstring>
#include <pthread.h>

#include "matinv_fixture.h"

struct Call {
	cublasHandle_t handle;
	int n = order, ald = lda, cld = ldc, batch = members;
	const Element *const *a;
	Element *const *c;
	int *info;

	cublasStatus_t run() const
	{
		return invert_unfactored(handle, n, a, ald, c, cld, info, batch);
	}
};

struct Host {
	MatinvBatch values = make_matinv_batch();
	InverseBatchPointers tables = inverse_batch_pointers(values, &values);
	Call call;

	explicit Host(cublasHandle_t h)
	    : call{h, order, lda, ldc, members, tables.a, tables.c,
	        values.info}
	{
	}
};

static void
verify_invalid_geometry(cublasHandle_t h)
{
	Host fixture(h);
	const Call good = fixture.call;
	Call bad = good;

	bad.handle = nullptr;
	assert(bad.run() == CUBLAS_STATUS_NOT_INITIALIZED);
	for (int Call::*field : {&Call::n, &Call::ald, &Call::cld, &Call::batch}) {
		bad = good;
		bad.*field = -1;
		assert(bad.run() == CUBLAS_STATUS_INVALID_VALUE);
	}
	bad = good;
	bad.ald = order - 1;
	assert(bad.run() == CUBLAS_STATUS_INVALID_VALUE);
	bad = good;
	bad.cld = order - 1;
	assert(bad.run() == CUBLAS_STATUS_INVALID_VALUE);

	// Valid leading dimensions for order 33 still cannot exceed the limit.
	bad = good;
	bad.n = bad.ald = bad.cld = invalid_max_order;
	assert(bad.run() == CUBLAS_STATUS_INVALID_VALUE);
	check_matinv_batch(make_matinv_batch(), fixture.values, true);
}

static void
verify_invalid_arrays(cublasHandle_t h)
{
	Host fixture(h);
	const Call good = fixture.call;
	const Element *incomplete_a[] = {fixture.tables.a[0], nullptr};
	Element *incomplete_c[] = {fixture.tables.c[0], nullptr};
	Call bad = good;

	bad.a = nullptr;
	assert(bad.run() == CUBLAS_STATUS_INVALID_VALUE);
	bad = good;
	bad.c = nullptr;
	assert(bad.run() == CUBLAS_STATUS_INVALID_VALUE);
	bad = good;
	bad.info = nullptr;
	assert(bad.run() == CUBLAS_STATUS_INVALID_VALUE);
	bad = good;
	bad.a = incomplete_a;
	assert(bad.run() == CUBLAS_STATUS_INVALID_VALUE);
	bad = good;
	bad.c = incomplete_c;
	assert(bad.run() == CUBLAS_STATUS_INVALID_VALUE);
	check_matinv_batch(make_matinv_batch(), fixture.values, true);
}

static void
verify_empty(cublasHandle_t h)
{
	int info[members] = {untouched, untouched};

	assert(invert_unfactored(h, order, nullptr, lda, nullptr, ldc,
	    nullptr, 0) == CUBLAS_STATUS_SUCCESS);
	assert(invert_unfactored(h, 0, nullptr, 1, nullptr, 1, info,
	    members) == CUBLAS_STATUS_SUCCESS);
	for (int status : info)
		assert(status == factorization_success);
}

struct BoundaryCall {
	cublasHandle_t handle;
	MatinvBoundary &values;
};

static void *
invert_boundary(void *argument)
{
	const auto &call = *static_cast<BoundaryCall *>(argument);
	const Element *a[] = {call.values.a.data()};
	Element *c[] = {call.values.c.data()};

	assert(invert_unfactored(call.handle, max_order, a, max_ld, c, max_ld,
	    &call.values.info, 1) == CUBLAS_STATUS_SUCCESS);
	return nullptr;
}

static void
verify_boundary(cublasHandle_t h)
{
	constexpr std::size_t worker_stack_bytes = 16 * 1024;
	const MatinvBoundary before = make_boundary_matrix();
	MatinvBoundary after = before;
	BoundaryCall call{h, after};
	pthread_attr_t attributes;
	pthread_t worker;

	assert(pthread_attr_init(&attributes) == 0);
	assert(pthread_attr_setstacksize(&attributes, worker_stack_bytes) == 0);
	assert(pthread_create(&worker, &attributes, invert_boundary, &call) == 0);
	assert(pthread_attr_destroy(&attributes) == 0);
	assert(pthread_join(worker, nullptr) == 0);
	check_boundary_matrix(before, after, false);
}

int
main(int argc, char **argv)
{
	cublasHandle_t h;
	assert(cublasCreate(&h) == CUBLAS_STATUS_SUCCESS);
	Host fixture(h);
	if (argc > 1 && std::strcmp(argv[1], "unavailable") == 0) {
		assert(fixture.call.run() == CUBLAS_STATUS_NOT_SUPPORTED);
		check_matinv_batch(make_matinv_batch(), fixture.values, true);
	} else {
		verify_invalid_geometry(h);
		verify_invalid_arrays(h);
		verify_empty(h);
		assert(fixture.call.run() == CUBLAS_STATUS_SUCCESS);
		check_matinv_batch(make_matinv_batch(), fixture.values, false);
		verify_boundary(h);
	}
	assert(cublasDestroy(h) == CUBLAS_STATUS_SUCCESS);
}
