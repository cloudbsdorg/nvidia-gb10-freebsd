/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * lk_params.h - the probe's kernel as the compute calls take it: its code
 * (one copy, nvrm_fake_store_const_code of the library's fake kernel header),
 * its registers and the 12 bytes of parameters it reads (the address to write
 * and the value).  Shared by the unit tests and the launch probe.
 */
#ifndef _LK_PARAMS_H_
#define _LK_PARAMS_H_

#include <string.h>

#include <nvrm/nvrm_compute.h>

#include "launch_kernel.h"
#include "../../lib/libnvrm/nvrm_fake_kernel.h"

/* The parameters of the kernel (at 0x20 of its constant buffer 0). */
typedef struct __attribute__((packed)) kparams {
	uint64_t	target;
	uint32_t	value;
} kparams;
_Static_assert(sizeof(kparams) == LK_PARAM_BYTES, "the kernel takes 12 bytes");

static inline nvrm_compute_kernel_params
kernel_params(void)
{
	nvrm_compute_kernel_params p;

	memset(&p, 0, sizeof(p));
	p.name = "store_const";
	p.code = nvrm_fake_store_const_code;
	p.code_bytes = sizeof(nvrm_fake_store_const_code);
	p.gprs = LK_NUM_GPRS;
	p.param_bytes = sizeof(kparams);
	return (p);
}

#endif
