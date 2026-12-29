// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// stream_graph_decl_test.cu - cuda-native SDK test input: the
// declarations of the Runtime API that ggml-cuda names beyond the first
// rounds, written from the Runtime API reference:
//
//   cudaStreamPerThread and cudaStreamLegacy (the handles 2 and 1),
//   the default flags of cudaStreamWaitEvent,
//   cudaStreamCaptureStatus and cudaStreamCaptureMode with their values,
//   cudaGraph_t, cudaGraphExec_t and cudaGraphNode_t,
//   cudaStreamIsCapturing, cudaStreamBeginCapture, cudaStreamEndCapture,
//   cudaGraphInstantiate, cudaGraphLaunch, cudaGraphDestroy,
//   cudaGraphExecDestroy,
//   cudaMemcpy2DAsync, cudaHostGetDevicePointer.
//
// The signatures and the capture values are checked at compile time, the
// handle values at run time: the signatures and the values are the
// reference's, and the entry points that libcudart does not define yet are
// not called here (a call to one is a link error, which the suite checks in
// its own step).

#include <stddef.h>
#include <stdint.h>
#include <type_traits>

#include <cuda_runtime.h>

#include "check.h"

/* ---- the default-stream handles ------------------------------------------ */
static_assert(std::is_same<decltype(cudaStreamPerThread), cudaStream_t>::value,
    "cudaStreamPerThread has the type of a stream");

static_assert(std::is_same<decltype(cudaStreamWaitEvent(
    cudaStream_t{}, cudaEvent_t{})), cudaError_t>::value,
    "cudaStreamWaitEvent(stream, event) supplies its default flags");

/* ---- stream capture ------------------------------------------------------ */
static_assert(cudaStreamCaptureStatusNone == 0 &&
    cudaStreamCaptureStatusActive == 1 &&
    cudaStreamCaptureStatusInvalidated == 2,
    "the capture status values of the Runtime API reference");
static_assert(cudaStreamCaptureModeGlobal == 0 &&
    cudaStreamCaptureModeThreadLocal == 1 &&
    cudaStreamCaptureModeRelaxed == 2,
    "the capture mode values of the Runtime API reference");

/* ---- graphs: three distinct handle types --------------------------------- */
static_assert(std::is_pointer<cudaGraph_t>::value &&
    std::is_pointer<cudaGraphExec_t>::value &&
    std::is_pointer<cudaGraphNode_t>::value,
    "the graph handles are pointers to opaque types");
static_assert(!std::is_same<cudaGraph_t, cudaGraphExec_t>::value &&
    !std::is_same<cudaGraph_t, cudaGraphNode_t>::value &&
    !std::is_same<cudaGraphExec_t, cudaGraphNode_t>::value,
    "a graph, an executable graph and a node are three types");

/* ---- the signatures ------------------------------------------------------ */
static_assert(std::is_same<decltype(cudaStreamIsCapturing),
    cudaError_t(cudaStream_t, enum cudaStreamCaptureStatus *)>::value,
    "cudaStreamIsCapturing(stream, status *)");
static_assert(std::is_same<decltype(cudaStreamBeginCapture),
    cudaError_t(cudaStream_t, enum cudaStreamCaptureMode)>::value,
    "cudaStreamBeginCapture(stream, mode)");
static_assert(std::is_same<decltype(cudaStreamEndCapture),
    cudaError_t(cudaStream_t, cudaGraph_t *)>::value,
    "cudaStreamEndCapture(stream, graph *)");
/* cudaGraphInstantiate has two overloads in C++ (the form with an error node
 * and a log buffer is the second), so the CUDA 12 form is selected by type. */
static_assert(std::is_same<decltype(static_cast<cudaError_t (*)(
    cudaGraphExec_t *, cudaGraph_t, unsigned long long)>(cudaGraphInstantiate)),
    cudaError_t (*)(cudaGraphExec_t *, cudaGraph_t, unsigned long long)>::value,
    "cudaGraphInstantiate(exec *, graph, flags)");
static_assert(std::is_same<decltype(cudaGraphLaunch),
    cudaError_t(cudaGraphExec_t, cudaStream_t)>::value,
    "cudaGraphLaunch(exec, stream)");
static_assert(std::is_same<decltype(cudaGraphDestroy),
    cudaError_t(cudaGraph_t)>::value, "cudaGraphDestroy(graph)");
static_assert(std::is_same<decltype(cudaGraphExecDestroy),
    cudaError_t(cudaGraphExec_t)>::value, "cudaGraphExecDestroy(exec)");
static_assert(std::is_same<decltype(cudaMemcpy2DAsync),
    cudaError_t(void *, size_t, const void *, size_t, size_t, size_t,
    cudaMemcpyKind, cudaStream_t)>::value,
    "cudaMemcpy2DAsync(dst, dpitch, src, spitch, width, height, kind, stream)");
static_assert(std::is_same<decltype(cudaHostGetDevicePointer),
    cudaError_t(void **, void *, unsigned int)>::value,
    "cudaHostGetDevicePointer(device pointer *, host pointer, flags)");

#if !defined(__CUDA_ARCH__)

/* The default-stream handles are not null: a null stream is the legacy
 * default stream of the runtime, and a program tells the three apart. */
static void handles(void)
{
	/* A pointer cast is not a constant expression, so the values are runtime checks. */
	bits("the legacy default stream is the handle 1",
	    (unsigned int)(uintptr_t)cudaStreamLegacy, 1u);
	bits("the per-thread default stream is the handle 2",
	    (unsigned int)(uintptr_t)cudaStreamPerThread, 2u);
	truth("cudaStreamPerThread is not the null stream",
	    cudaStreamPerThread != (cudaStream_t)nullptr);
	truth("cudaStreamLegacy is not the null stream",
	    cudaStreamLegacy != (cudaStream_t)nullptr);
	truth("the two default-stream handles differ",
	    cudaStreamLegacy != cudaStreamPerThread);
}

int main(void)
{
	handles();
	printf("%d passed, %d failed\n", cn_pass, cn_fail);
	return cn_fail > CN_FAIL_LIMIT ? CN_FAIL_LIMIT : cn_fail;
}

#endif /* !__CUDA_ARCH__ */
