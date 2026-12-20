/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUBLAS_MATRIX_REQUEST_FIXTURE_H
#define CUBLAS_MATRIX_REQUEST_FIXTURE_H

#include <cassert>
#include <initializer_list>

#include <cublas_v2.h>

template <class Request, class Invoke>
void
check_matrix_request_shape(const Request &valid, Invoke invoke)
{
	Request request = valid;
	request.handle = nullptr;
	assert((request.*invoke)() == CUBLAS_STATUS_NOT_INITIALIZED);
	for (int Request::*dimension : { &Request::m, &Request::n }) {
		request = valid;
		request.*dimension = -1;
		assert((request.*invoke)() == CUBLAS_STATUS_INVALID_VALUE);
	}
}

#endif /* CUBLAS_MATRIX_REQUEST_FIXTURE_H */
