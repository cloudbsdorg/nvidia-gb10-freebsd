// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// runtime_decls_test.cu - cuda-native SDK test input: the
// Runtime API declarations ggml-cuda still needed after SDK round 4, written
// from the CUDA Runtime API reference.  Each is a compile-time check of the
// documented signature, the documented values or the documented default
// argument; no entry point is called (the ones libcudart does not define are
// a link error that the suite checks in its own step).
//
//   cudaStreamWaitEvent(stream, event, flags = 0)
//   cudaHostAlloc and the flags cudaHostAllocPortable, cudaHostAllocMapped
//   cudaMallocManaged(ptr, size, flags = cudaMemAttachGlobal)
//   cudaDeviceProp::sharedMemPerBlockOptin
//   cudaDeviceGetPCIBusId(buffer, length, device)
//   the graph node queries cudaGraphGetNodes, cudaGraphNodeGetType,
//   cudaGraphKernelNodeGetParams, cudaGraphKernelNodeSetParams and
//   cudaGraphKernelNodeGetAttribute
//   cudaGraphExecUpdate with cudaGraphExecUpdateResultInfo, and the error
//   cudaErrorGraphExecUpdateFailure
//   cudaGraphInstantiate: the CUDA 12 form (flags, default 0) and the form
//   with an error node and a log buffer that ggml-cuda calls

#include <stddef.h>
#include <stdint.h>
#include <type_traits>
#include <utility>

#include <cuda_runtime.h>

#include "check.h"

using std::declval;
using std::is_same;

/* ---- cudaStreamWaitEvent: the flags default to 0 ------------------------- */
static_assert(is_same<decltype(cudaStreamWaitEvent(declval<cudaStream_t>(),
    declval<cudaEvent_t>())), cudaError_t>::value,
    "cudaStreamWaitEvent(stream, event) is callable with two arguments");
static_assert(is_same<decltype(cudaStreamWaitEvent(declval<cudaStream_t>(),
    declval<cudaEvent_t>(), 0u)), cudaError_t>::value,
    "cudaStreamWaitEvent(stream, event, flags)");

/* ---- cudaHostAlloc and its flags ----------------------------------------- */
static_assert(cudaHostAllocDefault == 0x00 && cudaHostAllocPortable == 0x01 &&
    cudaHostAllocMapped == 0x02 && cudaHostAllocWriteCombined == 0x04,
    "the cudaHostAlloc flag values of the Runtime API reference");
/* The C++ header also has the typed form, so the name is overloaded. */
static_assert(is_same<decltype(cudaHostAlloc(declval<void **>(),
    declval<size_t>(), declval<unsigned int>())), cudaError_t>::value,
    "cudaHostAlloc(pHost, size, flags)");

/* ---- cudaMallocManaged and its attach flags ------------------------------ */
static_assert(cudaMemAttachGlobal == 0x01 && cudaMemAttachHost == 0x02 &&
    cudaMemAttachSingle == 0x04,
    "the cudaMemAttach flag values of the Runtime API reference");
static_assert(is_same<decltype(cudaMallocManaged),
    cudaError_t(void **, size_t, unsigned int)>::value,
    "cudaMallocManaged(devPtr, size, flags)");
static_assert(is_same<decltype(cudaMallocManaged(declval<void **>(),
    declval<size_t>())), cudaError_t>::value,
    "cudaMallocManaged(devPtr, size) is callable with two arguments");

/* ---- the opt-in shared memory limit of a device -------------------------- */
static_assert(is_same<decltype(cudaDeviceProp::sharedMemPerBlockOptin),
    size_t>::value, "cudaDeviceProp::sharedMemPerBlockOptin is a size_t");

/* ---- cudaDeviceGetPCIBusId ----------------------------------------------- */
static_assert(is_same<decltype(cudaDeviceGetPCIBusId),
    cudaError_t(char *, int, int)>::value,
    "cudaDeviceGetPCIBusId(pciBusId, len, device)");

/* ---- the graph node queries ---------------------------------------------- */
static_assert(cudaGraphNodeTypeKernel == 0 && cudaGraphNodeTypeMemcpy == 1 &&
    cudaGraphNodeTypeMemset == 2 && cudaGraphNodeTypeHost == 3 &&
    cudaGraphNodeTypeGraph == 4 && cudaGraphNodeTypeEmpty == 5 &&
    cudaGraphNodeTypeWaitEvent == 6 && cudaGraphNodeTypeEventRecord == 7 &&
    cudaGraphNodeTypeExtSemaphoreSignal == 8 &&
    cudaGraphNodeTypeExtSemaphoreWait == 9 &&
    cudaGraphNodeTypeMemAlloc == 10 && cudaGraphNodeTypeMemFree == 11,
    "the cudaGraphNodeType values of the Runtime API reference");
static_assert(is_same<decltype(cudaGraphGetNodes),
    cudaError_t(cudaGraph_t, cudaGraphNode_t *, size_t *)>::value,
    "cudaGraphGetNodes(graph, nodes, numNodes)");
static_assert(is_same<decltype(cudaGraphNodeGetType),
    cudaError_t(cudaGraphNode_t, enum cudaGraphNodeType *)>::value,
    "cudaGraphNodeGetType(node, type *)");
static_assert(is_same<decltype(cudaKernelNodeParams::func), void *>::value &&
    is_same<decltype(cudaKernelNodeParams::gridDim), dim3>::value &&
    is_same<decltype(cudaKernelNodeParams::blockDim), dim3>::value &&
    is_same<decltype(cudaKernelNodeParams::sharedMemBytes), unsigned int>::value &&
    is_same<decltype(cudaKernelNodeParams::kernelParams), void **>::value &&
    is_same<decltype(cudaKernelNodeParams::extra), void **>::value,
    "the members of cudaKernelNodeParams of the Runtime API reference");
static_assert(is_same<decltype(cudaGraphKernelNodeGetParams),
    cudaError_t(cudaGraphNode_t, struct cudaKernelNodeParams *)>::value,
    "cudaGraphKernelNodeGetParams(node, params *)");
static_assert(is_same<decltype(cudaGraphKernelNodeSetParams),
    cudaError_t(cudaGraphNode_t, const struct cudaKernelNodeParams *)>::value,
    "cudaGraphKernelNodeSetParams(node, const params *)");
static_assert(is_same<decltype(cudaGraphKernelNodeGetAttribute),
    cudaError_t(cudaGraphNode_t, cudaLaunchAttributeID,
    cudaLaunchAttributeValue *)>::value,
    "cudaGraphKernelNodeGetAttribute(node, attribute id, value *)");

/* ---- updating an executable graph ---------------------------------------- */
static_assert(cudaGraphExecUpdateSuccess == 0 && cudaGraphExecUpdateError == 1 &&
    cudaGraphExecUpdateErrorTopologyChanged == 2 &&
    cudaGraphExecUpdateErrorNodeTypeChanged == 3 &&
    cudaGraphExecUpdateErrorFunctionChanged == 4 &&
    cudaGraphExecUpdateErrorParametersChanged == 5 &&
    cudaGraphExecUpdateErrorNotSupported == 6 &&
    cudaGraphExecUpdateErrorUnsupportedFunctionChange == 7 &&
    cudaGraphExecUpdateErrorAttributesChanged == 8,
    "the cudaGraphExecUpdateResult values of the Runtime API reference");
static_assert(is_same<decltype(cudaGraphExecUpdateResultInfo::result),
    enum cudaGraphExecUpdateResult>::value &&
    is_same<decltype(cudaGraphExecUpdateResultInfo::errorNode),
    cudaGraphNode_t>::value &&
    is_same<decltype(cudaGraphExecUpdateResultInfo::errorFromNode),
    cudaGraphNode_t>::value,
    "the members of cudaGraphExecUpdateResultInfo of the Runtime API reference");
static_assert(is_same<decltype(cudaGraphExecUpdate),
    cudaError_t(cudaGraphExec_t, cudaGraph_t,
    cudaGraphExecUpdateResultInfo *)>::value,
    "cudaGraphExecUpdate(exec, graph, resultInfo *)");
static_assert(cudaErrorGraphExecUpdateFailure == 910,
    "cudaErrorGraphExecUpdateFailure is 910");

/* ---- cudaGraphInstantiate ------------------------------------------------ */
/* The CUDA 12 signature: the flags are an unsigned long long, default 0. */
static_assert(is_same<decltype(cudaGraphInstantiate(
    declval<cudaGraphExec_t *>(), declval<cudaGraph_t>())), cudaError_t>::value,
    "cudaGraphInstantiate(exec *, graph) is callable with two arguments");
static_assert(is_same<decltype(cudaGraphInstantiate(
    declval<cudaGraphExec_t *>(), declval<cudaGraph_t>(),
    declval<unsigned long long>())), cudaError_t>::value,
    "cudaGraphInstantiate(exec *, graph, flags)");
/* The form with an error node and a log buffer, which ggml-cuda calls with
 * (nullptr, nullptr, 0). */
static_assert(is_same<decltype(cudaGraphInstantiate(
    declval<cudaGraphExec_t *>(), declval<cudaGraph_t>(), nullptr, nullptr,
    declval<size_t>())), cudaError_t>::value,
    "cudaGraphInstantiate(exec *, graph, nullptr, nullptr, 0) is a call");

#if !defined(__CUDA_ARCH__)

/* A host run: the zeroed structures start empty, so the members exist and
 * the update result starts at success. */
int main(void)
{
	cudaGraphExecUpdateResultInfo info = {};
	cudaKernelNodeParams params = {};

	truth("an update result starts as cudaGraphExecUpdateSuccess with no node",
	    info.result == cudaGraphExecUpdateSuccess && info.errorNode == nullptr &&
	    info.errorFromNode == nullptr);
	truth("kernel node parameters start with no kernel and no arguments",
	    params.func == nullptr && params.kernelParams == nullptr &&
	    params.extra == nullptr && params.sharedMemBytes == 0);
	printf("%d passed, %d failed\n", cn_pass, cn_fail);
	return cn_fail > CN_FAIL_LIMIT ? CN_FAIL_LIMIT : cn_fail;
}

#endif /* !__CUDA_ARCH__ */
