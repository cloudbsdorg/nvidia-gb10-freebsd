/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cuda_native_devrt.h - the questions libcudadevrt.a answers: which device
 * runtime this is, which device entry points it covers and what each
 * requires of the architecture, and how large the barrier word of a
 * cooperative launch is.  See libcudadevrt(3).
 */
#ifndef CUDA_NATIVE_DEVRT_H_
#define CUDA_NATIVE_DEVRT_H_

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The device runtime release, as numbers; the text and the single number
 * are made from these three. */
#define CUDA_NATIVE_DEVRT_VERSION_MAJOR 1
#define CUDA_NATIVE_DEVRT_VERSION_MINOR 0
#define CUDA_NATIVE_DEVRT_VERSION_PATCH 0

/* The bytes of the barrier word of a cooperative launch: one 64-bit
 * word, the generation and the arrival count the grid barrier keeps. */
#define CUDA_NATIVE_DEVRT_BARRIER_BYTES 8

/* The release as major * 10000 + minor * 100 + patch. */
int cudaNativeDevrtVersion(void);
/* The release as text, "major.minor.patch". */
const char *cudaNativeDevrtVersionString(void);
/* The release as its three numbers; each output may be NULL. */
void cudaNativeDevrtVersionParts(int *major, int *minor, int *patch);
/* The bytes the runtime reserves for the barrier word of one cooperative
 * launch. */
size_t cudaNativeDevrtBarrierBytes(void);
/* The device entry points of the device runtime. */
unsigned cudaNativeDevrtEntryCount(void);
/* The name of entry index, or NULL when index is out of range. */
const char *cudaNativeDevrtEntryName(unsigned index);
/* The lowest architecture entry index needs, as the number of its sm_NN
 * name (70 for sm_70), or 0 when index is out of range. */
int cudaNativeDevrtEntryMinSm(unsigned index);
/* Whether libdevice.10.bc defines entry index yet: 1 yes, 0 no.  An entry
 * that is listed and not yet defined is the plan, not a promise. */
int cudaNativeDevrtEntryProvided(unsigned index);

#ifdef __cplusplus
}
#endif

#endif
