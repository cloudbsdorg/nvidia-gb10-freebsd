// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <cassert>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <cublas_v2.h>
#include <cuda_bf16.h>
#include <cuda_fp16.h>
#include <cuda_runtime_api.h>

enum class Operation { axpy, dot, dotc, norm, scal };
enum { count = 2, stride = 2, storage = stride + 1 };
constexpr int padding = 1;
constexpr int last = storage - 1;

template<typename T>
struct device_buffer {
	T *pointer;
	size_t bytes;
	cudaStream_t stream;

	device_buffer(const T *source, size_t entries, cudaStream_t on_stream) :
	    bytes(entries * sizeof(T)), stream(on_stream)
	{
		void *allocation;
		assert(cudaMalloc(&allocation, bytes) == cudaSuccess);
		pointer = static_cast<T *>(allocation);
		put(source);
	}
	device_buffer(const device_buffer &) = delete;
	device_buffer &operator=(const device_buffer &) = delete;
	~device_buffer() { assert(cudaFree(pointer) == cudaSuccess); }

	void put(const T *source)
	{
		assert(cudaMemcpyAsync(pointer, source, bytes, cudaMemcpyHostToDevice,
		    stream) == cudaSuccess);
	}
	void get(T *destination)
	{
		assert(cudaMemcpyAsync(destination, pointer, bytes, cudaMemcpyDeviceToHost,
		    stream) == cudaSuccess);
		assert(cudaStreamSynchronize(stream) == cudaSuccess);
	}
};

template<typename T, typename Alpha, typename Norm>
struct data {
	T x[storage], y[storage];
	Alpha factor;
	T axpy_first, axpy_last, dot, dotc, scal_first, scal_last;
	Norm norm;
};

template<typename T, typename Alpha, typename Norm>
static data<T, Alpha, Norm>
real_data()
{
	return {
	    .x = {T(3), T(-99), T(-4)},
	    .y = {T(2), T(-77), T(-1)},
	    .factor = Alpha(2),
	    .axpy_first = T(-6), .axpy_last = T(5), .dot = T(-11), .dotc = T(-11),
	    .scal_first = T(6), .scal_last = T(-8), .norm = Norm(5)
	};
}

template<typename Real>
static data<std::complex<Real>, std::complex<Real>, Real>
complex_data()
{
	return {
	    .x = {{1, 2}, {-99, 0}, {2, 4}},
	    .y = {{3, 2}, {-77, 0}, {-1, 1}},
	    .factor = {2, 0},
	    .axpy_first = {7, 10}, .axpy_last = {1, 5}, .dot = {-5, 15}, .dotc = {15, -5},
	    .scal_first = {2, 4}, .scal_last = {4, 8}, .norm = Real(5)
	};
}

struct tuple_options {
	cublasHandle_t handle;
	cudaDataType_t type, scale_type, norm_type;
	bool fake;
};

template<typename T, typename Alpha, typename Norm>
static void
check_axpy(const tuple_options &options, const data<T, Alpha, Norm> &input,
    const device_buffer<T> &x, device_buffer<T> &y, const Alpha *factor)
{
	const cudaDataType_t type = options.type, scale_type = options.scale_type;
	T actual[storage];

	y.put(input.y);
	assert(cublasAxpyEx(options.handle, count, nullptr, scale_type, x.pointer,
	    type, -stride, y.pointer, type, stride, scale_type) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(cublasAxpyEx(options.handle, count, factor, scale_type, x.pointer,
	    type, -stride, y.pointer, type, stride, scale_type) ==
	    CUBLAS_STATUS_SUCCESS);
	y.get(actual);
	assert(actual[0] == (options.fake ? input.y[0] : input.axpy_first));
	assert(actual[last] == (options.fake ? input.y[last] : input.axpy_last));
	assert(actual[padding] == input.y[padding]);
}

template<typename Real>
static void
check_result(device_buffer<Real> &device_result, bool device_mode, bool fake,
    Real actual, const Real &sentinel, const Real &expected)
{
	if (device_mode)
		device_result.get(&actual);
	if (!fake || device_mode)
		assert(actual == (fake ? sentinel : expected));
}

template<typename T>
static void
check_dot(Operation op, const tuple_options &options, const device_buffer<T> &x,
    const device_buffer<T> &y, device_buffer<T> &device_result,
    bool device_mode, const T &sentinel, const T &expected)
{
	const cudaDataType_t type = options.type;
	T dot = sentinel;
	const auto dot_ex = op == Operation::dotc ? cublasDotcEx : cublasDotEx;

	assert(dot_ex(options.handle, count, x.pointer, type, -stride,
	    y.pointer, type, stride, nullptr, type, options.scale_type) ==
	    CUBLAS_STATUS_INVALID_VALUE);
	assert(dot_ex(options.handle, count, x.pointer, type, -stride,
	    y.pointer, type, stride, device_mode ? device_result.pointer : &dot,
	    type, options.scale_type) == CUBLAS_STATUS_SUCCESS);
	check_result(device_result, device_mode, options.fake, dot, sentinel, expected);
}

template<typename T, typename Norm>
static void
check_norm(const tuple_options &options, const device_buffer<T> &x,
    device_buffer<Norm> &device_result, bool device_mode,
    const Norm &sentinel, const Norm &expected)
{
	const cudaDataType_t execution = options.norm_type == options.type ?
	    options.scale_type : options.norm_type;
	Norm norm = sentinel;

	assert(cublasNrm2Ex(options.handle, count, x.pointer, options.type, stride,
	    nullptr, options.norm_type, execution) == CUBLAS_STATUS_INVALID_VALUE);
	assert(cublasNrm2Ex(options.handle, count, x.pointer, options.type, stride,
	    device_mode ? device_result.pointer : &norm, options.norm_type,
	    execution) == CUBLAS_STATUS_SUCCESS);
	check_result(device_result, device_mode, options.fake, norm, sentinel, expected);
}

template<typename T, typename Alpha, typename Norm>
static void
check_scal(const tuple_options &options, const data<T, Alpha, Norm> &input,
    device_buffer<T> &x, const Alpha *factor)
{
	const cudaDataType_t type = options.type, scale_type = options.scale_type;
	T actual[storage];

	x.put(input.x);
	assert(cublasScalEx(options.handle, count, nullptr, scale_type, x.pointer,
	    type, stride, scale_type) == CUBLAS_STATUS_INVALID_VALUE);
	assert(cublasScalEx(options.handle, count, factor, scale_type, x.pointer,
	    type, -stride, scale_type) == CUBLAS_STATUS_SUCCESS);
	assert(cublasScalEx(options.handle, count, factor, scale_type, x.pointer,
	    type, stride, scale_type) == CUBLAS_STATUS_SUCCESS);
	x.get(actual);
	assert(actual[0] == (options.fake ? input.x[0] : input.scal_first));
	assert(actual[last] == (options.fake ? input.x[last] : input.scal_last));
	assert(actual[padding] == input.x[padding]);
}

template<typename T, typename Alpha, typename Norm>
static void
check_tuple(Operation op, cublasHandle_t handle, cudaStream_t stream,
    cudaDataType_t type, cudaDataType_t scale_type, cudaDataType_t norm_type,
    const data<T, Alpha, Norm> &input, bool fake)
{
	const tuple_options options = {
	    .handle = handle, .type = type, .scale_type = scale_type,
	    .norm_type = norm_type, .fake = fake
	};
	const T sentinel(93);
	const Norm norm_sentinel(86);
	device_buffer<T> x(input.x, storage, stream);
	device_buffer<T> y(input.y, storage, stream);
	device_buffer<Alpha> scale(&input.factor, 1, stream);
	device_buffer<T> dot_result(&sentinel, 1, stream);
	device_buffer<Norm> norm_result(&norm_sentinel, 1, stream);
	const cublasPointerMode_t modes[] = {
	    CUBLAS_POINTER_MODE_HOST, CUBLAS_POINTER_MODE_DEVICE
	};

	for (auto mode : modes) {
		const bool device_mode = mode == CUBLAS_POINTER_MODE_DEVICE;
		const Alpha *factor = device_mode ? scale.pointer : &input.factor;

		assert(cublasSetPointerMode(handle, mode) == CUBLAS_STATUS_SUCCESS);
		switch (op) {
		case Operation::axpy:
			check_axpy(options, input, x, y, factor);
			break;
		case Operation::dot:
		case Operation::dotc:
			check_dot(op, options, x, y, dot_result, device_mode, sentinel,
			    op == Operation::dotc ? input.dotc : input.dot);
			break;
		case Operation::norm:
			check_norm(options, x, norm_result, device_mode, norm_sentinel,
			    input.norm);
			break;
		case Operation::scal:
			check_scal(options, input, x, factor);
			break;
		}
	}
}

static void
check_launch_error(Operation op, cublasHandle_t handle, cudaStream_t stream)
{
	const float one = 1;
	device_buffer<float> x(&one, 1, stream);
	device_buffer<float> y(&one, 1, stream);
	device_buffer<float> result(&one, 1, stream);
	cudaStream_t destroyed;
	cublasStatus_t status = CUBLAS_STATUS_SUCCESS;

	assert(cudaStreamSynchronize(stream) == cudaSuccess);
	assert(cudaStreamCreate(&destroyed) == cudaSuccess);
	assert(cublasSetStream(handle, destroyed) == CUBLAS_STATUS_SUCCESS);
	assert(cudaStreamDestroy(destroyed) == cudaSuccess);
	assert(cublasSetPointerMode(handle, CUBLAS_POINTER_MODE_DEVICE) ==
	    CUBLAS_STATUS_SUCCESS);
	switch (op) {
	case Operation::axpy:
		status = cublasAxpyEx(handle, 1, x.pointer, CUDA_R_32F, x.pointer,
		    CUDA_R_32F, 1, y.pointer, CUDA_R_32F, 1, CUDA_R_32F);
		break;
	case Operation::dot:
	case Operation::dotc: {
		const auto dot_ex = op == Operation::dotc ? cublasDotcEx : cublasDotEx;

		status = dot_ex(handle, 1, x.pointer, CUDA_R_32F, 1, y.pointer,
		    CUDA_R_32F, 1, result.pointer, CUDA_R_32F, CUDA_R_32F);
		break;
	}
	case Operation::norm:
		status = cublasNrm2Ex(handle, 1, x.pointer, CUDA_R_32F, 1,
		    result.pointer, CUDA_R_32F, CUDA_R_32F);
		break;
	case Operation::scal:
		status = cublasScalEx(handle, 1, y.pointer, CUDA_R_32F, x.pointer,
		    CUDA_R_32F, 1, CUDA_R_32F);
		break;
	}
	assert(status == CUBLAS_STATUS_EXECUTION_FAILED);
}

int
main(int argc, char **argv)
{
	const bool fake = argc == 3 && std::strcmp(argv[2], "fake") == 0;
	assert(argc == 2 || fake);
	Operation op;
	if (std::strcmp(argv[1], "axpy") == 0)
		op = Operation::axpy;
	else if (std::strcmp(argv[1], "dot") == 0)
		op = Operation::dot;
	else if (std::strcmp(argv[1], "dotc") == 0)
		op = Operation::dotc;
	else if (std::strcmp(argv[1], "nrm2") == 0)
		op = Operation::norm;
	else if (std::strcmp(argv[1], "scal") == 0)
		op = Operation::scal;
	else
		return (EXIT_FAILURE);

	cudaStream_t stream;
	cublasHandle_t handle;
	assert(cudaStreamCreate(&stream) == cudaSuccess);
	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	assert(cublasSetStream(handle, stream) == CUBLAS_STATUS_SUCCESS);

	check_tuple(op, handle, stream, CUDA_R_16F, CUDA_R_32F, CUDA_R_16F,
	    real_data<__half, float, __half>(), fake);
	check_tuple(op, handle, stream, CUDA_R_16BF, CUDA_R_32F, CUDA_R_16BF,
	    real_data<__nv_bfloat16, float, __nv_bfloat16>(), fake);
	check_tuple(op, handle, stream, CUDA_R_32F, CUDA_R_32F, CUDA_R_32F,
	    real_data<float, float, float>(), fake);
	check_tuple(op, handle, stream, CUDA_R_64F, CUDA_R_64F, CUDA_R_64F,
	    real_data<double, double, double>(), fake);
	check_tuple(op, handle, stream, CUDA_C_32F, CUDA_C_32F, CUDA_R_32F,
	    complex_data<float>(), fake);
	check_tuple(op, handle, stream, CUDA_C_64F, CUDA_C_64F, CUDA_R_64F,
	    complex_data<double>(), fake);
	check_launch_error(op, handle, stream);

	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
	assert(cudaStreamDestroy(stream) == cudaSuccess);
	std::printf("ok   %s Ex all six tuples, both pointer modes (%s)\n", argv[1],
	    fake ? "fake" : "device");
	return (EXIT_SUCCESS);
}
