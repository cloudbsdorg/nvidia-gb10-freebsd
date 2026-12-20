/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_native/runtime/templates.h> - cuda-native SDK.  The C++
 * forms of the Runtime API that <cuda_runtime.h> adds over the C entry points
 * of <cuda_runtime_api.h>: the typed memory calls, the kernel calls that take
 * the kernel itself, and the symbol calls.  They are written from the public
 * CUDA Runtime API reference ("C++ API Routines"); each one converts its
 * typed argument and calls the C entry point of the same name.
 *
 * The symbol calls and cudaLaunchCooperativeKernel have C entry points that
 * this header declares and the runtime does not define yet
 * (groups B to D of the runtime).  A program that calls one does not link; it
 * never gets a success the runtime did not achieve.
 */
#ifndef CUDA_NATIVE_RUNTIME_TEMPLATES_H_
#define CUDA_NATIVE_RUNTIME_TEMPLATES_H_

#if defined(__cplusplus)

#include "cuda_runtime_api.h"

extern "C" {
/* Copy to and from a __device__ or __constant__ variable by its host shadow. */
extern cudaError_t cudaMemcpyToSymbol(const void *symbol, const void *src,
    size_t count, size_t offset, cudaMemcpyKind kind);
extern cudaError_t cudaMemcpyFromSymbol(void *dst, const void *symbol,
    size_t count, size_t offset, cudaMemcpyKind kind);
/* The device address of such a variable. */
extern cudaError_t cudaGetSymbolAddress(void **devPtr, const void *symbol);
/* A launch whose blocks may synchronize across the grid. */
extern cudaError_t cudaLaunchCooperativeKernel(const void *func, dim3 gridDim,
    dim3 blockDim, void **args, size_t sharedMem, cudaStream_t stream);
}

/* ---- memory ---- */

template <class T>
static __inline__ cudaError_t
cudaMalloc(T **devPtr, size_t size)
{
	return (::cudaMalloc(reinterpret_cast<void **>(devPtr), size));
}

template <class T>
static __inline__ cudaError_t
cudaMallocHost(T **ptr, size_t size)
{
	return (::cudaMallocHost(reinterpret_cast<void **>(ptr), size));
}

template <class T>
static __inline__ cudaError_t
cudaHostAlloc(T **ptr, size_t size, unsigned int flags)
{
	return (::cudaHostAlloc(reinterpret_cast<void **>(ptr), size, flags));
}

/* ---- kernels: the kernel itself is the argument ---- */

template <class T>
static __inline__ cudaError_t
cudaFuncGetAttributes(struct cudaFuncAttributes *attr, T *entry)
{
	return (::cudaFuncGetAttributes(attr, reinterpret_cast<const void *>(entry)));
}

template <class T>
static __inline__ cudaError_t
cudaFuncSetAttribute(T *entry, enum cudaFuncAttribute attr, int value)
{
	return (::cudaFuncSetAttribute(reinterpret_cast<const void *>(entry), attr, value));
}

template <class T>
static __inline__ cudaError_t
cudaLaunchKernel(T *func, dim3 gridDim, dim3 blockDim, void **args,
    size_t sharedMem = 0, cudaStream_t stream = 0)
{
	return (::cudaLaunchKernel(reinterpret_cast<const void *>(func), gridDim,
	    blockDim, args, sharedMem, stream));
}

template <class T>
static __inline__ cudaError_t
cudaLaunchCooperativeKernel(T *func, dim3 gridDim, dim3 blockDim,
    void **args, size_t sharedMem = 0, cudaStream_t stream = 0)
{
	return (::cudaLaunchCooperativeKernel(reinterpret_cast<const void *>(func),
	    gridDim, blockDim, args, sharedMem, stream));
}

/*
 * A launch with attributes.  Each argument is converted to the parameter type
 * of the kernel (an int for a float parameter becomes the float) and the
 * entry point gets an array of pointers to the converted values, as it does
 * for cudaLaunchKernel.  The number of arguments must be the kernel's.
 */
template <typename... ExpTypes, typename... ActTypes>
static __inline__ cudaError_t
cudaLaunchKernelEx(const cudaLaunchConfig_t *config,
    void (*kernel)(ExpTypes...), ActTypes &&... args)
{
	static_assert(sizeof...(ExpTypes) == sizeof...(ActTypes),
	    "cudaLaunchKernelEx: the number of arguments is not the number of "
	    "parameters of the kernel");
	return ([&](ExpTypes... coerced) {
		/* The trailing null keeps the array non-empty for a kernel with
		 * no parameters; __builtin_addressof is the address of the value
		 * even for a parameter type that overloads unary &. */
		void *pointers[] = { static_cast<void *>(__builtin_addressof(coerced))..., nullptr };

		return ::cudaLaunchKernelExC(config,
		    reinterpret_cast<const void *>(kernel), pointers);
	})(static_cast<ActTypes &&>(args)...);
}

/*
 * The block size with the best occupancy.  blockSizeLimit, when above zero,
 * caps the answer; the C entry point has no such parameter, and a capped
 * answer would leave minGridSize wrong, so a cap that bites is refused with
 * cudaErrorNotSupported.
 */
template <class T>
static __inline__ cudaError_t
cudaOccupancyMaxPotentialBlockSize(int *minGridSize, int *blockSize, T func,
    size_t dynamicSMemSize = 0, int blockSizeLimit = 0)
{
	cudaError_t e = ::cudaOccupancyMaxPotentialBlockSize(minGridSize,
	    blockSize, reinterpret_cast<const void *>(func), dynamicSMemSize);

	/* A cap that bites would leave *minGridSize wrong: say so, do not guess. */
	if (e == cudaSuccess && blockSizeLimit > 0 && *blockSize > blockSizeLimit)
		return (cudaErrorNotSupported);
	return (e);
}

template <class T>
static __inline__ cudaError_t
cudaOccupancyMaxActiveBlocksPerMultiprocessor(int *numBlocks, T func,
    int blockSize, size_t dynamicSMemSize)
{
	return (::cudaOccupancyMaxActiveBlocksPerMultiprocessor(numBlocks,
	    reinterpret_cast<const void *>(func), blockSize, dynamicSMemSize));
}

namespace cuda_native_runtime {

/* A null function pointer cannot be called. Function objects are passed by
 * value by the public API and live through the synchronous bridge call. */
template <class F>
static __inline__ bool
occupancy_callback_present(F &)
{
	return (true);
}

template <class F>
static __inline__ bool
occupancy_callback_present(F *&callback)
{
	return (callback != nullptr);
}

template <class F>
static __inline__ size_t
occupancy_shared_size(int blockSize, void *user)
{
	return ((*static_cast<F *>(user))(blockSize));
}

} // namespace cuda_native_runtime

template <typename UnaryFunction, class T>
static __inline__ cudaError_t
cudaOccupancyMaxPotentialBlockSizeVariableSMem(int *minGridSize,
    int *blockSize, T func, UnaryFunction blockSizeToDynamicSMemSize,
    int blockSizeLimit = 0)
{
	auto callback = cuda_native_runtime::occupancy_callback_present(
	    blockSizeToDynamicSMemSize) ?
	    &cuda_native_runtime::occupancy_shared_size<UnaryFunction> : nullptr;

	return (::cudaNativeRuntimeOccupancyVariableSMem(minGridSize,
	    blockSize, reinterpret_cast<const void *>(func), callback,
	    __builtin_addressof(blockSizeToDynamicSMemSize), blockSizeLimit));
}

/* ---- symbols: a __device__ or __constant__ variable is the argument ---- */

template <class T>
static __inline__ cudaError_t
cudaMemcpyToSymbol(const T &symbol, const void *src, size_t count,
    size_t offset = 0, cudaMemcpyKind kind = cudaMemcpyHostToDevice)
{
	return (::cudaMemcpyToSymbol(static_cast<const void *>(&symbol), src,
	    count, offset, kind));
}

template <class T>
static __inline__ cudaError_t
cudaMemcpyFromSymbol(void *dst, const T &symbol, size_t count,
    size_t offset = 0, cudaMemcpyKind kind = cudaMemcpyDeviceToHost)
{
	return (::cudaMemcpyFromSymbol(dst, static_cast<const void *>(&symbol),
	    count, offset, kind));
}

template <class T>
static __inline__ cudaError_t
cudaGetSymbolAddress(void **devPtr, const T &symbol)
{
	return (::cudaGetSymbolAddress(devPtr, static_cast<const void *>(&symbol)));
}

#endif /* __cplusplus */

#endif /* CUDA_NATIVE_RUNTIME_TEMPLATES_H_ */
