/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#include <dlfcn.h>
#include <link.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <unistd.h>

#include <cuda.h>
#include <cublas_v2.h>

#define CB_DRIVER_DEFAULT "libcuda.so.1"
#define CB_DRIVER_ENV "CUDA_NATIVE_DRIVER_LIBRARY"

enum transfer_direction { TRANSFER_TO_DEVICE, TRANSFER_FROM_DEVICE };

struct transfer_driver {
	__typeof__(&cuCtxGetCurrent) context;
	__typeof__(&cuPointerGetAttributes) attributes;
	__typeof__(&cuStreamSynchronize) sync;
	__typeof__(&cuMemcpyHtoD) set;
	__typeof__(&cuMemcpyDtoH) get;
};

struct transfer_span {
	uintptr_t base;
	size_t step, bytes;
};

struct transfer_request {
	struct transfer_span host, device;
	size_t count, width;
	enum transfer_direction direction;
};

static const char *
driver_name(void)
{
	const char *name = issetugid() ? NULL : getenv(CB_DRIVER_ENV);

	return (name != NULL && *name != '\0' ? name : CB_DRIVER_DEFAULT);
}

/* dlsym also searches dependencies. Require the named driver's own symbols. */
static void *
driver_symbol(void *handle, const Link_map *owner, const char *name)
{
	void *symbol = dlsym(handle, name);
	Dl_info info;

	return (symbol != NULL && dladdr(symbol, &info) != 0 &&
	    info.dli_fbase == owner->l_base ? symbol : NULL);
}

static void *
driver_open(struct transfer_driver *driver)
{
	void *handle = dlopen(driver_name(), RTLD_NOLOAD | RTLD_NOW | RTLD_LOCAL);
	Link_map *owner;

	if (handle == NULL)
		return (NULL);
	if (dlinfo(handle, RTLD_DI_LINKMAP, &owner) != 0 ||
	    driver_symbol(handle, owner, "cudaNativeGetBackendName") == NULL)
		goto invalid;

#define BIND(member, symbol) \
	driver->member = (__typeof__(driver->member)) \
	    driver_symbol(handle, owner, #symbol)
	BIND(context, cuCtxGetCurrent);
	BIND(attributes, cuPointerGetAttributes);
	BIND(sync, cuStreamSynchronize);
	BIND(set, cuMemcpyHtoD);
	BIND(get, cuMemcpyDtoH);
#undef BIND
	if (driver->context != NULL && driver->attributes != NULL &&
	    driver->sync != NULL && driver->set != NULL && driver->get != NULL)
		return (handle);
invalid:
	(void)dlclose(handle);
	return (NULL);
}

static bool
span_init(struct transfer_span *span, const void *address, size_t count,
    size_t width, size_t element_size, size_t leading_dimension)
{
	if (address == NULL || leading_dimension > SIZE_MAX / element_size)
		return (false);
	span->base = (uintptr_t)address;
	span->step = element_size * leading_dimension;
	if (count - 1 > (SIZE_MAX - width) / span->step)
		return (false);
	span->bytes = (count - 1) * span->step + width;
	return (span->base <= UINTPTR_MAX - (span->bytes - 1));
}

static bool
range_contains(CUdeviceptr base, size_t size, uintptr_t at, size_t bytes)
{
	return (at >= base && bytes <= size && at - base <= size - bytes);
}

/* Pageable host memory has no registry entry. A registered range must name
 * its host address, not its GPU address, and contain the complete host span.
 */
static bool
host_range(const struct transfer_driver *driver, const struct transfer_span *span)
{
	CUpointer_attribute keys[] = {
		CU_POINTER_ATTRIBUTE_HOST_POINTER,
		CU_POINTER_ATTRIBUTE_RANGE_START_ADDR,
		CU_POINTER_ATTRIBUTE_RANGE_SIZE
	};
	void *host;
	CUdeviceptr base;
	size_t bytes;
	void *values[] = { &host, &base, &bytes };
	CUresult status = driver->attributes(sizeof(keys) / sizeof(keys[0]),
	    keys, values, span->base);

	if (status == CUDA_ERROR_INVALID_VALUE)
		return (true);
	return (status == CUDA_SUCCESS && (uintptr_t)host == span->base &&
	    range_contains(base, bytes, span->base, span->bytes));
}

static bool
device_range(const struct transfer_driver *driver, CUcontext expected,
    unsigned int access, uintptr_t address, size_t width)
{
	CUpointer_attribute keys[] = {
		CU_POINTER_ATTRIBUTE_CONTEXT,
		CU_POINTER_ATTRIBUTE_DEVICE_POINTER,
		CU_POINTER_ATTRIBUTE_RANGE_START_ADDR,
		CU_POINTER_ATTRIBUTE_RANGE_SIZE,
		CU_POINTER_ATTRIBUTE_MAPPED,
		CU_POINTER_ATTRIBUTE_ACCESS_FLAGS
	};
	CUcontext context;
	CUdeviceptr pointer, base;
	size_t bytes;
	int mapped;
	unsigned int flags;
	void *values[] = { &context, &pointer, &base, &bytes, &mapped, &flags };

	if (driver->attributes(sizeof(keys) / sizeof(keys[0]), keys, values,
	    address) != CUDA_SUCCESS)
		return (false);
	return (context == expected && pointer == address && mapped != 0 &&
	    (flags & access) == access &&
	    range_contains(base, bytes, address, width));
}

/* Vectors and matrices can span distinct VMM mappings with unmapped gaps.
 * Check every segment that will be copied before making the first write.
 */
static bool
device_segments(const struct transfer_driver *driver, CUcontext context,
    unsigned int access, const struct transfer_request *request)
{
	for (size_t i = 0; i < request->count; i++)
		if (!device_range(driver, context, access,
		    request->device.base + i * request->device.step, request->width))
			return (false);
	return (true);
}

static CUresult
copy_bytes(const struct transfer_driver *driver, enum transfer_direction direction,
    uintptr_t host, uintptr_t device, size_t count)
{
	if (direction == TRANSFER_TO_DEVICE)
		return (driver->set(device, (const void *)host, count));
	return (driver->get((void *)host, device, count));
}

static CUresult
copy_segments(const struct transfer_driver *driver,
    const struct transfer_request *request)
{
	for (size_t i = 0; i < request->count; i++) {
		CUresult status = copy_bytes(driver, request->direction,
		    request->host.base + i * request->host.step,
		    request->device.base + i * request->device.step, request->width);

		if (status != CUDA_SUCCESS)
			return (status);
	}
	return (CUDA_SUCCESS);
}

static CUresult
copy_request(const struct transfer_driver *driver,
    const struct transfer_request *request, bool whole)
{
	if (whole && request->device.step == request->width &&
	    request->host.step == request->width)
		return (copy_bytes(driver, request->direction, request->host.base,
		    request->device.base, request->device.bytes));
	return (copy_segments(driver, request));
}

static cublasStatus_t
transfer(const struct transfer_driver *driver, const struct transfer_request *request)
{
	const unsigned int access = request->direction == TRANSFER_TO_DEVICE ?
	    CU_MEM_ACCESS_FLAGS_PROT_READWRITE : CU_MEM_ACCESS_FLAGS_PROT_READ;
	CUcontext context;
	CUresult status;

	if (driver->context(&context) != CUDA_SUCCESS || context == NULL ||
	    !host_range(driver, &request->host))
		return (CUBLAS_STATUS_MAPPING_ERROR);
	const bool whole = device_range(driver, context, access,
	    request->device.base, request->device.bytes);

	if (!whole && !device_segments(driver, context, access, request))
		return (CUBLAS_STATUS_MAPPING_ERROR);
	if (driver->sync(NULL) != CUDA_SUCCESS)
		return (CUBLAS_STATUS_MAPPING_ERROR);
	status = copy_request(driver, request, whole);
	return (status == CUDA_SUCCESS ? CUBLAS_STATUS_SUCCESS :
	    CUBLAS_STATUS_MAPPING_ERROR);
}

static bool
transfer_shape_valid(int rows, int cols, int elem_size, int host_ld, int device_ld)
{
	return (rows >= 0 && cols >= 0 && elem_size > 0 && host_ld > 0 &&
	    device_ld > 0 && rows <= host_ld && rows <= device_ld);
}

/* The contiguous segment is a column for matrices and one element for
 * vectors. The leading dimension gives the distance between segment starts.
 */
static cublasStatus_t
transfer_copy(enum transfer_direction direction, int rows, int cols,
    int elem_size, const void *host, int host_ld, const void *device,
    int device_ld)
{
	if (!transfer_shape_valid(rows, cols, elem_size, host_ld, device_ld))
		return (CUBLAS_STATUS_INVALID_VALUE);
	if (rows == 0 || cols == 0)
		return (CUBLAS_STATUS_SUCCESS);
	if ((size_t)rows > SIZE_MAX / (size_t)elem_size)
		return (CUBLAS_STATUS_INVALID_VALUE);

	const size_t width = (size_t)rows * (size_t)elem_size;
	struct transfer_request request = { .count = cols, .width = width,
	    .direction = direction };
	struct transfer_driver driver;

	if (!span_init(&request.host, host, cols, width, elem_size, host_ld) ||
	    !span_init(&request.device, device, cols, width, elem_size, device_ld))
		return (CUBLAS_STATUS_INVALID_VALUE);
	void *handle = driver_open(&driver);

	if (handle == NULL)
		return (CUBLAS_STATUS_MAPPING_ERROR);
	const cublasStatus_t status = transfer(&driver, &request);

	(void)dlclose(handle);
	return (status);
}

cublasStatus_t
cublasSetVector(int n, int elemSize, const void *x, int incx, void *y, int incy)
{
	return (transfer_copy(TRANSFER_TO_DEVICE, 1, n, elemSize, x, incx, y, incy));
}

cublasStatus_t
cublasGetVector(int n, int elemSize, const void *x, int incx, void *y, int incy)
{
	return (transfer_copy(TRANSFER_FROM_DEVICE, 1, n, elemSize, y, incy, x, incx));
}

cublasStatus_t
cublasSetMatrix(int rows, int cols, int elemSize, const void *A, int lda,
    void *B, int ldb)
{
	return (transfer_copy(TRANSFER_TO_DEVICE, rows, cols, elemSize, A, lda,
	    B, ldb));
}

cublasStatus_t
cublasGetMatrix(int rows, int cols, int elemSize, const void *A, int lda,
    void *B, int ldb)
{
	return (transfer_copy(TRANSFER_FROM_DEVICE, rows, cols, elemSize, B, ldb,
	    A, lda));
}
