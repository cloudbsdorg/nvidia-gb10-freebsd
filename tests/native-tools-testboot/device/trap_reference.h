/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * trap_reference.h - the verdict of trap_reference.cu, with no CUDA in it, so that a host test can see it fail.
 *
 * The program runs one kernel in a process of its own and has two results to judge: what the launch returned and what the
 * synchronization returned.  They are two facts and are judged apart:
 *   - a launch that was refused (anything but success) says nothing about the kernel: the program fails in every mode, and the
 *     synchronization that follows is not a result (after a refused launch it answers success, which must not be read as "the control
 *     kernel completed");
 *   - the control kernel passes only when the launch and the synchronization both succeed;
 *   - the trap and brkpt kernels pass only when the launch succeeded and the synchronization ended with an error (which one is the
 *     answer the program prints; the status only says an exception was raised).
 * The arguments are the numbers of the runtime's cudaError_t (0 is cudaSuccess).
 */
#ifndef TRAP_REFERENCE_H
#define TRAP_REFERENCE_H

enum { REFERENCE_OK = 0, REFERENCE_FAILED = 1 };

static inline int
reference_status(int is_control, int launched, int synced)
{
	if (launched != 0)
		return (REFERENCE_FAILED);
	if (is_control)
		return (synced != 0 ? REFERENCE_FAILED : REFERENCE_OK);
	return (synced == 0 ? REFERENCE_FAILED : REFERENCE_OK);
}

#endif
