/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * api_test_core.c - the_core_mode
 */
static int
core_mode(int argc, char **argv)
{
	int version = 0;
	const char *name = NULL;
	const char *text = NULL;

	(void)argc;
	(void)argv;

	/* The error values are the ones the public reference documents. */
	/* CPD-OFF -- the published numeric values of the runtime API codes: constants of the ABI, one line each; the driver test lists other codes with other values */
	CHECK_EQ(cudaSuccess, 0);
	CHECK_EQ(cudaErrorInvalidValue, 1);
	CHECK_EQ(cudaErrorMemoryAllocation, 2);
	CHECK_EQ(cudaErrorInitializationError, 3);
	CHECK_EQ(cudaErrorNoDevice, 100);
	CHECK_EQ(cudaErrorInvalidDevice, 101);
	CHECK_EQ(cudaErrorInvalidResourceHandle, 400);
	CHECK_EQ(cudaErrorNotReady, 600);
	CHECK_EQ(cudaErrorIllegalAddress, 700);
	CHECK_EQ(cudaErrorInvalidPitchValue, 12);
	CHECK_EQ(cudaErrorLaunchOutOfResources, 701);
	CHECK_EQ(cudaErrorLaunchTimeout, 702);
	CHECK_EQ(cudaErrorInvalidConfiguration, 9);
	CHECK_EQ(cudaErrorInvalidMemcpyDirection, 21);
	CHECK_EQ(cudaErrorInvalidDeviceFunction, 98);
	CHECK_EQ(cudaErrorInvalidKernelImage, 200);
	CHECK_EQ(cudaErrorNoKernelImageForDevice, 209);
	CHECK_EQ(cudaErrorInvalidPtx, 218);
	CHECK_EQ(cudaErrorJitCompilerNotFound, 221);
	CHECK_EQ(cudaErrorSymbolNotFound, 500);
	CHECK_EQ(cudaErrorLaunchFailure, 719);
	CHECK_EQ(cudaErrorNotSupported, 801);
	CHECK_EQ(cudaErrorUnknown, 999);
	/* CPD-ON */

	CHECK_EQ(cudaRuntimeGetVersion(&version), cudaSuccess);
	CHECK_EQ(version, 13000);
	CHECK_EQ(cudaDriverGetVersion(&version), cudaSuccess);
	CHECK_EQ(version, 13000);
	CHECK_EQ(cudaNativeRuntimeVersion(), 100);
	CHECK_STR(cudaNativeRuntimeVersionString(), "0.1.0");

	/* The name and the text of a known code. */
	CHECK_EQ(cudaGetErrorName(cudaErrorNotSupported, &name), cudaSuccess);
	CHECK_STR(name, "cudaErrorNotSupported");
	CHECK_EQ(cudaGetErrorString(cudaErrorNotSupported, &text), cudaSuccess);
	CHECK(text != NULL && strstr(text, "not supported") != NULL);
	CHECK_EQ(cudaGetErrorName(cudaErrorInvalidDevice, &name), cudaSuccess);
	CHECK_STR(name, "cudaErrorInvalidDevice");

	/* An unknown code is an invalid value and the output is null. */
	name = (const char *)(uintptr_t)0x1;
	CHECK_EQ(cudaGetErrorName((cudaError_t)12345, &name), cudaErrorInvalidValue);
	CHECK(name == NULL);
	text = (const char *)(uintptr_t)0x1;
	CHECK_EQ(cudaGetErrorString((cudaError_t)12345, &text), cudaErrorInvalidValue);
	CHECK(text == NULL);
	CHECK_EQ(cudaGetErrorName(cudaSuccess, NULL), cudaErrorInvalidValue);
	CHECK_EQ(cudaGetErrorString(cudaSuccess, NULL), cudaErrorInvalidValue);

	/* A fresh thread has no error to report. */
	CHECK_EQ(cudaGetLastError(), cudaSuccess);
	CHECK_EQ(cudaPeekAtLastError(), cudaSuccess);
	CHECK(cudaNativeLastFailureReason() == NULL);

	/* A failing call leaves the output of the caller alone. */
	check_outputs_untouched();

	return (t_done("core"));
}
