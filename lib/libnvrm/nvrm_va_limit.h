/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_va_limit.h - the classes a client keeps for the address limits.
 */
#ifndef _NVRM_VA_LIMIT_H_
#define _NVRM_VA_LIMIT_H_

#include <stdint.h>

#include <nvrm/nvrm_mem.h>

enum nvrm_va_class_slot {
	NVRM_VA_CLASS_HOST,
	NVRM_VA_CLASS_COMPUTE,
	NVRM_VA_CLASS_COPY,
	NVRM_VA_CLASSES
};

/* The end of the range the narrowest fields take: 2^40. */
#define NVRM_VA_NARROW_END	(1ULL << 40)

uint64_t nvrm_va_limit_of_use(const uint32_t classes[NVRM_VA_CLASSES],
	    enum nvrm_va_use use);

#endif
