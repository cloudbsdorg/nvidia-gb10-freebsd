/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef DEVICE_MATH_H
#define DEVICE_MATH_H

#include <cuda.h>
#include <stdio.h>

#include "device_target.h"

#define CHECK(call) do { \
	CUresult err = (call); \
	const char *name = "unknown"; \
	cuGetErrorName(err, &name); \
	printf("%s: %s\n", #call, name); \
	if (err != CUDA_SUCCESS) { \
		printf("  reason: %s\n", cudaNativeFailureReason()); \
		return (1); \
	} \
} while (0)

/* Initialise the driver and load the probe kernel of that PTX text: 0 loaded, 1 failed. */
int device_load(const char *, CUcontext *, CUmodule *, CUfunction *);

/* Launch one block of that many threads and wait for it: 0 done, 1 failed. */
int device_launch(CUfunction, unsigned, void **);

/* Unload the module and destroy the context: 0 done, 1 failed. */
int device_unload(CUmodule, CUcontext);

/* Print the names of the warp mma exercises, one per line. */
void warp_names(FILE *);

/* Run the warp mma exercise of that name: 0 passed, 1 failed, -1 unknown. */
int warp_exercise(const char *);

/* Print the names of the scalar, warp and block exercises, one per line. */
void scalar_names(FILE *);

/* Run the exercise of that name on the card: 0 passed, 1 failed, -1 unknown. */
int scalar_exercise(const char *);

/* Print the PTX of an exercise without a card: 0 printed, -1 unknown. */
int scalar_dump(const char *);

/* Print the names of the CPU and GPU coherence exercises, one per line. */
void coherence_names(FILE *);

/* Run the coherence exercise of that name: 0 passed, 1 failed, -1 unknown. */
int coherence_exercise(const char *);

/* Print the PTX of a coherence exercise without a card: 0 printed, -1 unknown. */
int coherence_dump(const char *);

#endif
