/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * fake_vecadd.h - what a fake executor does for a vector add: the kernel
 * c[i] = a[i] + b[i], run on the host through the memory API of libcuda, for
 * the tests of libcuda and libcudart.  Included after cuda.h and
 * cuda_internal.h.
 *
 * The parameter buffer is the one of the PTX: three device pointers and an
 * element count.  With limit_to_grid set, the elements the launch does not
 * cover (one thread per element) are left at -1, as a launch that is too
 * small leaves them.
 */
#ifndef LIBCUDA_TEST_FAKE_VECADD_H_
#define LIBCUDA_TEST_FAKE_VECADD_H_

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static CUresult
fake_vecadd(const cuda_launch_request *r, int limit_to_grid)
{
	uint64_t a, b, c, threads = (uint64_t)r->grid[0] * r->block[0];
	uint32_t n, i;
	float *x, *y, *z;
	CUresult result = CUDA_SUCCESS;

	memcpy(&a, (const char *)r->params + 0, 8);
	memcpy(&b, (const char *)r->params + 8, 8);
	memcpy(&c, (const char *)r->params + 16, 8);
	memcpy(&n, (const char *)r->params + 24, 4);
	x = malloc(n * sizeof(float));
	y = malloc(n * sizeof(float));
	z = malloc(n * sizeof(float));
	if (x == NULL || y == NULL || z == NULL)
		result = CUDA_ERROR_LAUNCH_FAILED;
	if (result == CUDA_SUCCESS)
		result = cuMemcpyDtoH(x, a, n * sizeof(float));
	if (result == CUDA_SUCCESS)
		result = cuMemcpyDtoH(y, b, n * sizeof(float));
	if (result == CUDA_SUCCESS) {
		for (i = 0; i < n; i++)
			z[i] = !limit_to_grid || i < threads ? x[i] + y[i] :
			    -1.0f;
		result = cuMemcpyHtoD(c, z, n * sizeof(float));
	}
	free(x);
	free(y);
	free(z);
	return (result);
}

#endif
