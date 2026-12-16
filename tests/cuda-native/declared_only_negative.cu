// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// declared_only_negative.cu - links that must fail (Track #2433).  The entry
// points below are declared, so that ggml-cuda compiles, and libcudart does
// not define them: they are the names of tests/cuda-native/declared_only.names,
// which tests/libcudart_test.sh reads too.  A call to one is a link error that
// names the function, never a silent success.  The SDK suite builds this file
// once per name of the list with -DCALL_<name>; a name without a branch here
// stops the build at the #error.  When libcudart defines one the link
// succeeds and the suite says so: remove the name from the list and replace
// the check with a test of what the function does.

#include <cuda_runtime.h>

int main(void)
{
	void *pointer = nullptr;
	cudaGraph_t graph = nullptr;
	cudaGraphNode_t node = nullptr;
	cudaGraphExec_t exec = nullptr;
	cudaStream_t stream = nullptr;
	size_t count = 0;
	enum cudaGraphNodeType type;
	enum cudaStreamCaptureStatus status;
	cudaKernelNodeParams params = {};
	cudaLaunchAttributeValue value = {};
	cudaGraphExecUpdateResultInfo info = {};

	(void)pointer; (void)graph; (void)node; (void)exec; (void)stream;
	(void)count; (void)type; (void)status; (void)params; (void)value;
	(void)info;
#if defined(CALL_cudaGraphDestroy)
	return (int)cudaGraphDestroy(graph);
#elif defined(CALL_cudaGraphExecDestroy)
	return (int)cudaGraphExecDestroy(exec);
#elif defined(CALL_cudaGraphExecUpdate)
	return (int)cudaGraphExecUpdate(exec, graph, &info);
#elif defined(CALL_cudaGraphGetNodes)
	return (int)cudaGraphGetNodes(graph, &node, &count);
#elif defined(CALL_cudaGraphInstantiate)
	return (int)cudaGraphInstantiate(&exec, graph, nullptr, nullptr, 0);
#elif defined(CALL_cudaGraphKernelNodeGetAttribute)
	return (int)cudaGraphKernelNodeGetAttribute(node, cudaLaunchAttributeClusterDimension, &value);
#elif defined(CALL_cudaGraphKernelNodeGetParams)
	return (int)cudaGraphKernelNodeGetParams(node, &params);
#elif defined(CALL_cudaGraphKernelNodeSetParams)
	return (int)cudaGraphKernelNodeSetParams(node, &params);
#elif defined(CALL_cudaGraphLaunch)
	return (int)cudaGraphLaunch(exec, cudaStreamPerThread);
#elif defined(CALL_cudaGraphNodeGetType)
	return (int)cudaGraphNodeGetType(node, &type);
#elif defined(CALL_cudaHostAlloc)
	return (int)cudaHostAlloc(&pointer, 16, cudaHostAllocPortable | cudaHostAllocMapped);
#elif defined(CALL_cudaHostGetDevicePointer)
	return (int)cudaHostGetDevicePointer(&pointer, &count, 0);
#elif defined(CALL_cudaMallocManaged)
	return (int)cudaMallocManaged(&pointer, 16);
#elif defined(CALL_cudaStreamBeginCapture)
	return (int)cudaStreamBeginCapture(stream, cudaStreamCaptureModeGlobal);
#elif defined(CALL_cudaStreamEndCapture)
	return (int)cudaStreamEndCapture(stream, &graph);
#elif defined(CALL_cudaStreamIsCapturing)
	return (int)cudaStreamIsCapturing(stream, &status);
#else
#error "no branch for this name: call the entry point with -DCALL_<name>"
#endif
}
