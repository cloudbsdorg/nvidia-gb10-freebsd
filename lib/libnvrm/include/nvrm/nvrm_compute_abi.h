/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_compute_abi.h - the constant buffer 0 of a compute launch: what a
 * compiled kernel finds there.  One definition, shared by libnvrm (which
 * fills the buffer for every nvrm_compute_launch), by libcuda and by the
 * PTX compiler helper (nvptx-compile), whose own ptx_nir.h states the same
 * values (PTX_CBUF_NCTAID, PTX_CBUF_NTID, PTX_CBUF_PARAMS).
 *
 *   0x00  %nctaid.x, .y, .z   the grid, three 32-bit values
 *   0x0c  %ntid.x, .y, .z     the block, three 32-bit values
 *   0x18  module data         the device address of the module data region
 *                             (the .global objects of the module), one
 *                             64-bit value; zero when the module has none
 *   0x20  the parameters      the kernel's .param list, laid out as PTX says
 */
#ifndef _NVRM_NVRM_COMPUTE_ABI_H_
#define _NVRM_NVRM_COMPUTE_ABI_H_

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define NVRM_CB0_INDEX		0	/* the constant buffer the values are in */
#define NVRM_CB0_NCTAID		0x00
#define NVRM_CB0_NTID		0x0c
#define NVRM_CB0_MODDATA	0x18
#define NVRM_CB0_PARAMS		0x20
#define NVRM_CB0_HEADER_BYTES	NVRM_CB0_PARAMS

/*
 * Fill a constant buffer 0 of NVRM_CB0_HEADER_BYTES + param_bytes bytes: the
 * grid, the block, zeros (the module data address is set apart, below), then
 * the parameters.  buf holds at least that many.
 */
static inline void
nvrm_cb0_fill(void *buf, const uint32_t grid[3], const uint32_t block[3],
    const void *params, size_t param_bytes)
{
	uint8_t *b = buf;

	memset(b, 0, NVRM_CB0_HEADER_BYTES);
	memcpy(b + NVRM_CB0_NCTAID, grid, 3 * sizeof(uint32_t));
	memcpy(b + NVRM_CB0_NTID, block, 3 * sizeof(uint32_t));
	if (param_bytes != 0)
		memcpy(b + NVRM_CB0_PARAMS, params, param_bytes);
}

/* Set the address of the module data region in a filled constant buffer 0. */
static inline void
nvrm_cb0_set_moddata(void *buf, uint64_t moddata)
{
	memcpy((uint8_t *)buf + NVRM_CB0_MODDATA, &moddata, sizeof(moddata));
}

#endif /* _NVRM_NVRM_COMPUTE_ABI_H_ */
