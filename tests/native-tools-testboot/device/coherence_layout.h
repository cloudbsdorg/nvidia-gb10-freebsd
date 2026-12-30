/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

/*
 * coherence_layout.h - where the words of the coherence exercises (device_math_coherence.c) are in the pinned block, in bytes, as the
 * kernels of the exercises address them.  The exercises, the text of their kernels and the stand-in that plays the kernels in the
 * host tests all read these names, so that a kernel and its stand-in cannot drift apart.  Plain numbers, so that the kernel text can
 * take them by stringification.
 */
#ifndef COHERENCE_LAYOUT_H
#define COHERENCE_LAYOUT_H

/* the control block of sysatomic: one line (128 bytes) for each word, after the four lines of the exchange area */
#define COHERENCE_CTL_BYTES 512
#define COHERENCE_OFF_ARRIVED 0
#define COHERENCE_OFF_CPU_HALF 128
#define COHERENCE_OFF_GPU_HALF 256
#define COHERENCE_OFF_CPU_DONE 384
#define COHERENCE_OFF_LATE 512
#define COHERENCE_OFF_CPU_SAMPLED 640
#define COHERENCE_OFF_GPU_SAMPLED 768
#define COHERENCE_OFF_GPU_BAD 896

/* the exchange area of sysflag: the data and the flag of each direction */
#define COHERENCE_OFF_DATA_TO_GPU 0
#define COHERENCE_OFF_FLAG_TO_GPU 128
#define COHERENCE_OFF_DATA_TO_CPU 256
#define COHERENCE_OFF_FLAG_TO_CPU 384

/* the result words of sysflag: the old values the GPU saw, and the flags it never saw */
#define COHERENCE_RESULT_STALE_BYTES 0
#define COHERENCE_RESULT_LATE_BYTES 4

#endif
