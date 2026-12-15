/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The copy of a two-dimensional region: height rows of width bytes, a pitch
 * apart on each side.  A region whose rows follow each other (both pitches
 * equal the width) is one copy; any other is one copy of the one-dimensional
 * kind for each row.  The rows are made in order, so a copy that fails in
 * the middle leaves the rows before it copied, as in the reference.
 */
#include <stddef.h>
#include <stdint.h>

#include "cudart_internal.h"

/* The last byte a region touches is (height - 1) * pitch + width past its
 * start; a region whose size does not fit an address is no region. */
static int
region_fits(size_t pitch, size_t width, size_t height)
{
	size_t span;

	if (height == 0)
		return (1);
	if (pitch != 0 && height - 1 > (SIZE_MAX - width) / pitch)
		return (0);
	span = (height - 1) * pitch + width;
	return (span >= width);
}

/* The rows of the copy, once the arguments are checked and the stream is
 * waited for. */
static cudaError_t
rows_copy(void *dst, size_t dpitch, const void *src, size_t spitch,
    size_t width, size_t height, cudaMemcpyKind kind)
{
	cudaError_t status;
	size_t row;

	/* Rows that follow each other are one copy. */
	if (dpitch == width && spitch == width)
		return (cudaMemcpy(dst, src, width * height, kind));
	for (row = 0; row < height; row++) {
		status = cudaMemcpy((char *)dst + row * dpitch,
		    (const char *)src + row * spitch, width, kind);
		if (status != cudaSuccess)
			return (status);
	}
	return (cudaSuccess);
}

static cudaError_t
copy2d_check(const void *dst, size_t dpitch, const void *src, size_t spitch,
    size_t width, size_t height, cudaMemcpyKind kind)
{
	if ((int)kind < cudaMemcpyHostToHost || (int)kind > cudaMemcpyDefault)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the copy kind is not one the runtime knows"));
	if (dst == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the destination pointer is null"));
	if (src == NULL)
		return (cudart_fail(cudaErrorInvalidValue,
		    "the source pointer is null"));
	if (width > dpitch || width > spitch)
		return (cudart_fail(cudaErrorInvalidPitchValue,
		    "the width of a row is larger than a pitch"));
	if (!region_fits(dpitch, width, height) ||
	    !region_fits(spitch, width, height) ||
	    (height != 0 && width > SIZE_MAX / height))
		return (cudart_fail(cudaErrorInvalidValue,
		    "the region is larger than an address space"));
	return (cudaSuccess);
}

cudaError_t
cudaMemcpy2D(void *dst, size_t dpitch, const void *src, size_t spitch,
    size_t width, size_t height, cudaMemcpyKind kind)
{
	cudaError_t status;

	status = copy2d_check(dst, dpitch, src, spitch, width, height,
	    kind);
	if (status != cudaSuccess)
		return (status);
	if (width == 0 || height == 0)
		return (cudaSuccess);
	return (rows_copy(dst, dpitch, src, spitch, width, height, kind));
}

cudaError_t
cudaMemcpy2DAsync(void *dst, size_t dpitch, const void *src, size_t spitch,
    size_t width, size_t height, cudaMemcpyKind kind, cudaStream_t stream)
{
	cudaError_t status;

	status = copy2d_check(dst, dpitch, src, spitch, width, height,
	    kind);
	if (status != cudaSuccess)
		return (status);
	/* A stream that was destroyed or never made is refused even when
	 * there is nothing to copy; the default stream needs no wait for an
	 * empty region. */
	if (width == 0 || height == 0)
		return (stream == NULL ? cudaSuccess :
		    cudart_stream_order(stream));
	status = cudart_stream_order(stream);
	if (status != cudaSuccess)
		return (status);
	return (rows_copy(dst, dpitch, src, spitch, width, height, kind));
}
