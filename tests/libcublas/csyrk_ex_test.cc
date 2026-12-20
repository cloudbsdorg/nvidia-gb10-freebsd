// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause

#include <array>
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <type_traits>

#include <cublas_v2.h>

#ifdef RANKK_TEST_DEVICE
#include "solver_device_fixture.h"
#endif

namespace {
using PublicSyrkEx = cublasStatus_t (*)(cublasHandle_t, cublasFillMode_t,
    cublasOperation_t, int, int, const cuComplex *, const void *,
    cudaDataType_t, int, const cuComplex *, void *, cudaDataType_t, int);
static_assert(std::is_same_v<decltype(&cublasCsyrkEx), PublicSyrkEx>);

constexpr int order = 2, inner = 3, output_ld = order + 1;
constexpr int input_n_ld = order + 1, input_t_ld = inner + 1;
constexpr cublasOperation_t orientations[] = {CUBLAS_OP_N, CUBLAS_OP_T};
struct PairedBytes {
	std::int8_t x, y;
};
static_assert(sizeof(PairedBytes) == sizeof(std::int8_t[2]));

constexpr PairedBytes logical[inner][order] = {
	{{1, 1}, {2, -1}}, {{-1, 2}, {3, 1}}, {{2, 0}, {1, 0}}
};

constexpr int
input_ld(cublasOperation_t op)
{
	return (op == CUBLAS_OP_N ? input_n_ld : input_t_ld);
}

template<typename T>
auto
make_input(cublasOperation_t op)
{
	constexpr int n_extent = input_n_ld * inner, t_extent = input_t_ld * order;
	std::array<T, (n_extent > t_extent ? n_extent : t_extent)> input;
	input.fill(T{90, 90});
	for (int col = 0; col < inner; col++)
		for (int row = 0; row < order; row++) {
			const int at = op == CUBLAS_OP_N ?
			    row + col * input_n_ld : col + row * input_t_ld;
			const auto pair = logical[col][row];
			input[at] = {static_cast<decltype(T{}.x)>(pair.x),
			    static_cast<decltype(T{}.y)>(pair.y)};
		}
	return input;
}

constexpr cuComplex alpha = {2, 1}, beta = {-1, 1};
constexpr cuComplex pad = {91, -91};
using Output = std::array<cuComplex, output_ld * order>;
constexpr Output before = {{{3, -1}, {3, -1}, pad, {3, -1}, {3, -1}, pad}};
constexpr Output lower_expected = {{{2, 1}, {-8, 16}, pad, {3, -1}, {20, 20}, pad}};
constexpr Output upper_expected = {{{2, 1}, {3, -1}, pad, {-8, 16}, {20, 20}, pad}};

constexpr cublasFillMode_t
triangle(cublasOperation_t op)
{
	return (op == CUBLAS_OP_N ? CUBLAS_FILL_MODE_LOWER : CUBLAS_FILL_MODE_UPPER);
}

constexpr const Output &
expected(cublasFillMode_t fill)
{
	return (fill == CUBLAS_FILL_MODE_LOWER ? lower_expected : upper_expected);
}

struct Request {
	cublasHandle_t handle;
	const void *a;
	cudaDataType_t input_type;
	cuComplex *c;
	const cuComplex *alpha;
	const cuComplex *beta;
	cudaDataType_t output_type = CUDA_C_32F;
	cublasOperation_t transpose = CUBLAS_OP_N;
	cublasFillMode_t fill = CUBLAS_FILL_MODE_LOWER;

	cublasStatus_t run() const
	{
		return cublasCsyrkEx(handle, fill, transpose,
		    order, inner, alpha, a, input_type, input_ld(transpose), beta, c,
		    output_type, output_ld);
	}
};

void
check_output(const Output &actual, const Output &reference)
{
	for (std::size_t i = 0; i < actual.size(); i++) {
		assert(actual[i].x == reference[i].x);
		assert(actual[i].y == reference[i].y);
	}
}

void
check_invalid(Request job)
{
	const Request valid = job;
	job.handle = nullptr;
	assert(job.run() == CUBLAS_STATUS_NOT_INITIALIZED);
	job = valid;
	job.input_type = CUDA_R_64F;
	assert(job.run() == CUBLAS_STATUS_INVALID_VALUE);
	job = valid;
	job.output_type = CUDA_C_8I;
	assert(job.run() == CUBLAS_STATUS_INVALID_VALUE);
	job = valid;
	job.transpose = CUBLAS_OP_CONJG;
	assert(job.run() == CUBLAS_STATUS_INVALID_VALUE);
}

#ifdef RANKK_TEST_DEVICE
constexpr cublasPointerMode_t pointer_modes[] = {
	CUBLAS_POINTER_MODE_HOST, CUBLAS_POINTER_MODE_DEVICE
};

template<typename T>
void
check_device_input(cublasHandle_t handle, cudaStream_t stream, bool fake,
    cublasOperation_t op, cudaDataType_t type)
{
	const auto input = make_input<T>(op);
	T *a = upload(input.data(), input.size(), stream);
	cuComplex *c = upload(before.data(), before.size(), stream);
	cuComplex *a_scale = upload(alpha, stream);
	cuComplex *b_scale = upload(beta, stream);
	Request job{handle, a, type, c, &alpha, &beta, CUDA_C_32F, op, triangle(op)};

	check_invalid(job);
	for (auto mode : pointer_modes) {
		assert(cublasSetPointerMode(handle, mode) == CUBLAS_STATUS_SUCCESS);
		assert(cudaMemcpyAsync(c, before.data(), sizeof(before),
		    cudaMemcpyHostToDevice, stream) == cudaSuccess);
		job.alpha = mode == CUBLAS_POINTER_MODE_HOST ? &alpha : a_scale;
		job.beta = mode == CUBLAS_POINTER_MODE_HOST ? &beta : b_scale;
		if (mode == CUBLAS_POINTER_MODE_DEVICE && type == CUDA_C_8I) {
			Request invalid = job;
			invalid.a = nullptr;
			assert(invalid.run() == CUBLAS_STATUS_INVALID_VALUE);
			invalid.a = c + 1;
			assert(invalid.run() == CUBLAS_STATUS_INVALID_VALUE);
		}
		assert(job.run() == CUBLAS_STATUS_SUCCESS);
		Output out;
		receive(out.data(), c, out.size(), stream);
		check_output(out, fake ? before : expected(job.fill));
	}
	if (fake && type == CUDA_C_8I && op == CUBLAS_OP_N)
		expect_closed_stream_failure(handle, stream, [&] { return job.run(); });

	assert(cudaFree(b_scale) == cudaSuccess);
	assert(cudaFree(a_scale) == cudaSuccess);
	assert(cudaFree(c) == cudaSuccess);
	assert(cudaFree(a) == cudaSuccess);
}

void
check_device(cublasHandle_t handle, cudaStream_t stream, bool fake)
{
	for (auto op : orientations) {
		check_device_input<PairedBytes>(handle, stream, fake, op, CUDA_C_8I);
		check_device_input<cuComplex>(handle, stream, fake, op, CUDA_C_32F);
	}
}
#endif
} // namespace

#ifdef RANKK_TEST_DEVICE
int
main(int argc, char **argv)
{
	if (argc == 2 && std::strcmp(argv[1], "--launch-count") == 0) {
		constexpr unsigned input_formats = 2;

		std::printf("%zu\n", input_formats * std::size(pointer_modes) *
		    std::size(orientations));
		return (0);
	}
	return run_solver_device_fixture(argc, argv, check_device);
}
#else
int
main()
{
	cublasHandle_t handle;
	assert(cublasCreate(&handle) == CUBLAS_STATUS_SUCCESS);
	for (auto op : orientations) {
		const auto bytes = make_input<PairedBytes>(op);
		const auto complex_floats = make_input<cuComplex>(op);
		Output out = before;
		Request job{handle, bytes.data(), CUDA_C_8I, out.data(), &alpha, &beta,
		    CUDA_C_32F, op, triangle(op)};
		check_invalid(job);
		assert(job.run() == CUBLAS_STATUS_SUCCESS);
		check_output(out, expected(job.fill));

		out = before;
		job.a = complex_floats.data();
		job.input_type = CUDA_C_32F;
		assert(job.run() == CUBLAS_STATUS_SUCCESS);
		check_output(out, expected(job.fill));
	}
	assert(cublasDestroy(handle) == CUBLAS_STATUS_SUCCESS);
}
#endif
