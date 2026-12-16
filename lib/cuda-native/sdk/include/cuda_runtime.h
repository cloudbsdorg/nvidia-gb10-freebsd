/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <cuda_runtime.h> - cuda-native SDK.  The Runtime API
 * umbrella header.  clang's CUDA runtime wrapper includes it by name.
 */
#ifndef CUDA_NATIVE_CUDA_RUNTIME_H_
#define CUDA_NATIVE_CUDA_RUNTIME_H_

/*
 * The standard limits come first: the Runtime API makes INT_MAX and the other
 * limits available to device code, and the CUDA wrapper of some clang
 * versions uses them in its math header without including <climits> itself.
 * mksdk.sh probes the clang that builds the tree and writes the config header
 * (Track #2804): the include is compiled out for a clang that needs no help.
 */
#include "cuda_native_config.h"
#if CUDA_NATIVE_FIX_LIMITS_HEADER
#include <limits.h>
#endif

#include "host_config.h"
#include "host_defines.h"
#include "driver_types.h"
#include "vector_types.h"
#include "vector_functions.h"
#include "cuda_runtime_api.h"
#include "cuda_native_host_math.h"
/* The C++ forms of the Runtime API: typed memory, kernels, symbols. */
#include "cuda_native/runtime/templates.h"
/* The integer dot products (sm_61 intrinsics; clang includes
 * sm_61_intrinsics.hpp where __host__ is not available). */
#include "cuda_native/dp4a.h"
/* Programmatic dependent launch (griddepcontrol from sm_90). */
#include "cuda_native/pdl.h"
/* __nanosleep (the PTX nanosleep instruction, from sm_70). */
#include "cuda_native/nanosleep.h"

#if defined(__cplusplus)
/*
 * cudaGraphInstantiate with an error node and a log buffer, the form that
 * ggml-cuda calls beside the CUDA 12 form of cuda_runtime_api.h (exec, graph,
 * flags).  The flags are 0; no node is blamed and the log is empty, since
 * this runtime has no instantiation log to give.
 */
static __inline__ cudaError_t
cudaGraphInstantiate(cudaGraphExec_t *pGraphExec, cudaGraph_t graph,
    cudaGraphNode_t *pErrorNode, char *pLogBuffer, size_t bufferSize)
{
	if (pErrorNode != nullptr)
		*pErrorNode = nullptr;
	if (pLogBuffer != nullptr && bufferSize > 0)
		pLogBuffer[0] = '\0';
	return cudaGraphInstantiate(pGraphExec, graph, 0ULL);
}
#endif

#endif /* CUDA_NATIVE_CUDA_RUNTIME_H_ */
