/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_pipeline_primitives.h> - cuda-native SDK (Track #2433).  The pipeline
 * primitives of the CUDA Programming Guide, written from its public
 * description of the asynchronous copy:
 *
 *   __pipeline_memcpy_async(dst, src, size_and_align, zfill)
 *       start the copy of size_and_align bytes (4, 8 or 16) from global
 *       memory to shared memory; the last zfill bytes (a multiple of 4, at
 *       most size_and_align) are not read and are set to zero.  dst and src
 *       are aligned to size_and_align.
 *   __pipeline_commit()
 *       close the group of the copies the calling thread started since the
 *       last commit.
 *   __pipeline_wait_prior(n)
 *       wait until at most n groups of the calling thread are pending; the
 *       copies of those groups are then done and visible to the thread.  n
 *       is a constant; a value above 7 waits as for 7, which is never less
 *       than asked.
 *
 * From sm_80 the copy is the PTX cp.async.ca (cp.async.commit_group and
 * cp.async.wait_group for the other two).  Below sm_80 there is no
 * asynchronous copy: the copy is done at the call, the commit does nothing
 * and a wait returns at once.  On both paths a size other than 4, 8 and 16
 * traps, and a zfill above the size is the size (all zero).  <cuda_pipeline.h>
 * includes this header.
 */
#ifndef _CUDA_PIPELINE_PRIMITIVES_H_
#define _CUDA_PIPELINE_PRIMITIVES_H_

#if !defined(__cplusplus)
#error "cuda_pipeline_primitives.h is C++: compile it as C++"
#else

#include <stddef.h>

#define CN_PIPELINE_QUALIFIER __forceinline__ __device__

/* The most groups a wait can name: cp.async.wait_group takes an immediate and
 * the primitives keep to the first eight. */
#define CN_PIPELINE_MAX_PRIOR 7

#if defined(__CUDA_ARCH__) && __CUDA_ARCH__ >= 800

namespace cuda_native_pipeline {

/* The address of a shared-memory object as the 32-bit window the PTX
 * instruction takes. */
CN_PIPELINE_QUALIFIER unsigned int shared_address(const void *pointer)
{
	return (unsigned int)__cvta_generic_to_shared(pointer);
}

/* One copy of SIZE bytes, the last ZFILL of which are not read; a ZFILL
 * above SIZE is SIZE (everything is zero). */
template <unsigned int Size>
CN_PIPELINE_QUALIFIER void copy(void *dst, const void *src, size_t zfill)
{
	const unsigned int target = shared_address(dst);
	const unsigned int skipped = zfill < Size ? (unsigned int)zfill : Size;

	if (skipped == 0u) {
		asm volatile("cp.async.ca.shared.global [%0], [%1], %2;"
		    :: "r"(target), "l"(src), "n"(Size) : "memory");
	} else {
		const unsigned int read = Size - skipped;

		asm volatile("cp.async.ca.shared.global [%0], [%1], %2, %3;"
		    :: "r"(target), "l"(src), "n"(Size), "r"(read)
		    : "memory");
	}
}

template <unsigned int Prior>
CN_PIPELINE_QUALIFIER void wait()
{
	asm volatile("cp.async.wait_group %0;" :: "n"(Prior) : "memory");
}

} /* namespace cuda_native_pipeline */

CN_PIPELINE_QUALIFIER void __pipeline_memcpy_async(void *dst, const void *src,
    size_t size_and_align, size_t zfill = 0)
{
	switch (size_and_align) {
	case 4:
		cuda_native_pipeline::copy<4u>(dst, src, zfill);
		break;
	case 8:
		cuda_native_pipeline::copy<8u>(dst, src, zfill);
		break;
	case 16:
		cuda_native_pipeline::copy<16u>(dst, src, zfill);
		break;
	default:
		__builtin_trap();
	}
}

CN_PIPELINE_QUALIFIER void __pipeline_commit()
{
	asm volatile("cp.async.commit_group;" ::: "memory");
}

CN_PIPELINE_QUALIFIER void __pipeline_wait_prior(size_t prior)
{
	switch (prior) {
	case 0: cuda_native_pipeline::wait<0>(); break;
	case 1: cuda_native_pipeline::wait<1>(); break;
	case 2: cuda_native_pipeline::wait<2>(); break;
	case 3: cuda_native_pipeline::wait<3>(); break;
	case 4: cuda_native_pipeline::wait<4>(); break;
	case 5: cuda_native_pipeline::wait<5>(); break;
	case 6: cuda_native_pipeline::wait<6>(); break;
	default: cuda_native_pipeline::wait<CN_PIPELINE_MAX_PRIOR>(); break;
	}
}

#else /* no asynchronous copy: the host pass and the targets below sm_80 */

CN_PIPELINE_QUALIFIER void __pipeline_memcpy_async(void *dst, const void *src,
    size_t size_and_align, size_t zfill = 0)
{
	char *to = (char *)dst;
	const char *from = (const char *)src;
	const size_t skipped = zfill < size_and_align ? zfill : size_and_align;
	const size_t read = size_and_align - skipped;

	if (size_and_align != 4 && size_and_align != 8 && size_and_align != 16)
		__builtin_trap();
	for (size_t i = 0; i < size_and_align; i++)
		to[i] = i < read ? from[i] : (char)0;
}

CN_PIPELINE_QUALIFIER void __pipeline_commit()
{
}

CN_PIPELINE_QUALIFIER void __pipeline_wait_prior(size_t prior)
{
	(void)prior;
}

#endif /* __CUDA_ARCH__ >= 800 */

#endif /* __cplusplus */

#endif /* _CUDA_PIPELINE_PRIMITIVES_H_ */
