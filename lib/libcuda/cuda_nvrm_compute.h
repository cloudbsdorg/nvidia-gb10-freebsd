/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_nvrm_compute.h - the compute launch calls the nvrm provider makes,
 * in one table like cuda_nvrm.h.
 *
 * The types and the calls are libnvrm's own (nvrm/nvrm_compute.h, symbol
 * version NVRM_2.1): the provider resolves the calls with dlsym by the
 * "nvrm_" names in the comments, and a test binds a scripted copy.  A libnvrm
 * without them makes a launch answer CUDA_ERROR_NOT_SUPPORTED with a reason;
 * nothing else in libcuda changes.
 */
#ifndef CUDA_NATIVE_CUDA_NVRM_COMPUTE_H_
#define CUDA_NATIVE_CUDA_NVRM_COMPUTE_H_

#include <stddef.h>
#include <stdint.h>

#include <nvrm/nvrm.h>
#include <nvrm/nvrm_compute.h>

typedef struct cuda_nvrm_compute_api {
	/* nvrm_compute_open */
	int	(*open)(nvrm_client *cl, const nvrm_device *dev,
		    nvrm_compute **cp);
	/* nvrm_compute_close: the queue is closed whatever the answer; the
	 * answer is NVRM_OK or the first error of the waits */
	int	(*close)(nvrm_compute *c);
	/* nvrm_compute_kernel_create */
	int	(*kernel_create)(nvrm_compute *c,
		    const nvrm_compute_kernel_params *p,
		    nvrm_compute_kernel **kp);
	/* nvrm_compute_kernel_destroy: the kernel is gone whatever the
	 * answer; the answer is NVRM_OK or the error of the wait */
	int	(*kernel_destroy)(nvrm_compute_kernel *k);
	/* nvrm_compute_launch: queue one launch and ring the doorbell */
	int	(*launch)(nvrm_compute *c, nvrm_compute_kernel *k,
		    const nvrm_compute_launch_params *p);
	/* nvrm_compute_wait: until every launch of the queue is done, or
	 * the deadline (nanoseconds from now; 0 is the library's default
	 * deadline and UINT64_MAX is none) */
	int	(*wait)(nvrm_compute *c, uint64_t timeout_ns);
	/* nvrm_compute_errmsg */
	const char *(*errmsg)(const nvrm_compute *c);
} cuda_nvrm_compute_api;

/* Bind the calls of the compute interface.  A test binds a scripted copy;
 * the provider otherwise resolves them from libnvrm when it first needs
 * them. */
void cudaNvrmBindComputeApi(const cuda_nvrm_compute_api *api);

#endif
