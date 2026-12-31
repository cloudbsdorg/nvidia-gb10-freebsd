/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_compute_kernel.c - kernels: the checks of their parameters, create, the
 *   code address and destroy.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "nvrm_compute_priv.h"

/* ---- kernels --------------------------------------------------------------- */

#define VRAM_BYTES	(2ULL << 20)
#define CODE_PAD	NVRM_COMPUTE_CODE_PAD
/* zeros: the padding after the code, and the gap up to the aligned constant
 * data (less than one constant buffer alignment more) */
static const uint8_t code_pad[CODE_PAD + NVRM_COMPUTE_CBUF_ALIGN];

/* The checks of a kernel's parameters: each refusal says which field. */
static int
check_kernel_params(nvrm_compute *c, uint32_t kind,
    const nvrm_compute_kernel_params *p)
{
	if (p == NULL || p->code == NULL || p->code_bytes == 0)
		return (nvrm_compute_cfail(c, NVRM_E_INVAL,
		    "a kernel needs its code and "
		    "the code's size"));
	if (!nvrm_compute_size_ok(p->size, sizeof(*p)))
		return (nvrm_compute_cfail(c, NVRM_E_INVAL,
		    "nvrm_compute_kernel_params."
		    "size must be 0 or sizeof(nvrm_compute_kernel_params)"));
	if (p->reserved != 0)
		return (nvrm_compute_cfail(c, NVRM_E_INVAL,
		    "nvrm_compute_kernel_params."
		    "reserved must be 0"));
	if (kind != NVRM_MEM_SYSMEM && kind != NVRM_MEM_VRAM)
		return (nvrm_compute_cfail(c, NVRM_E_INVAL,
		    "the kernel's memory is "
		    "system or video memory, not kind %u", kind));
	if (p->gprs < 1 || p->gprs > MAX_GPRS)
		return (nvrm_compute_cfail(c, NVRM_E_RANGE,
		    "gprs %u is not in 1..%u",
		    p->gprs, MAX_GPRS));
	if (p->shared_bytes > NVRM_COMPUTE_MAX_SMEM)
		return (nvrm_compute_cfail(c, NVRM_E_RANGE,
		    "shared_bytes %u is above %u",
		    p->shared_bytes, NVRM_COMPUTE_MAX_SMEM));
	if (p->local_bytes > NVRM_COMPUTE_MAX_LMEM)
		return (nvrm_compute_cfail(c, NVRM_E_RANGE,
		    "local_bytes %u is above %u", p->local_bytes,
		    NVRM_COMPUTE_MAX_LMEM));
	if (p->param_bytes > NVRM_COMPUTE_PARAM_MAX)
		return (nvrm_compute_cfail(c, NVRM_E_RANGE,
		    "param_bytes %u is above %u",
		    p->param_bytes, NVRM_COMPUTE_PARAM_MAX));
	if ((p->const_data == NULL) != (p->const_bytes == 0))
		return (nvrm_compute_cfail(c, NVRM_E_INVAL,
		    "the constant data and its size go together: "
		    "const_data %s and const_bytes %zu",
		    p->const_data == NULL ? "is NULL" : "is set",
		    p->const_bytes));
	if (p->const_bytes > NVRM_COMPUTE_CBUF_MAX)
		return (nvrm_compute_cfail(c, NVRM_E_RANGE,
		    "the constant data is %zu bytes, the most is %u",
		    p->const_bytes, NVRM_COMPUTE_CBUF_MAX));
	if (p->code_bytes > NVRM_COMPUTE_CODE_MAX)
		return (nvrm_compute_cfail(c, NVRM_E_RANGE,
		    "the code is %zu bytes, the "
		    "most is %u", p->code_bytes, NVRM_COMPUTE_CODE_MAX));
	return (NVRM_OK);
}

int
nvrm_compute_kernel_create_in(nvrm_compute *c, uint32_t kind,
    const nvrm_compute_kernel_params *p, nvrm_compute_kernel **kp)
{
	nvrm_va_params vp = { 0 };
	nvrm_mem_params mp = { 0, kind, 0, 0, 0, 0, 0, 0, 0 };
	nvrm_gpu_map_params gp = { 0 };
	nvrm_compute_kernel *k;
	uint64_t bytes, align = 0, const_off;
	uint32_t const_size;
	uint8_t cbuf[NVRM_COMPUTE_CBUF_MAX];
	char why[160];
	void *cpu;
	int rc;

	if (c == NULL || kp == NULL)
		return (NVRM_E_INVAL);
	*kp = NULL;
	nvrm_compute_msg_clear(c);
	rc = check_kernel_params(c, kind, p);
	if (rc != NVRM_OK)
		return (rc);
	k = NVRM_CALLOC(1, sizeof(*k));
	if (k == NULL)
		return (nvrm_compute_cfail(c, NVRM_E_NOMEM,
		    "no memory for the kernel"));
	k->c = c;
	snprintf(k->name, sizeof(k->name), "%s", p->name != NULL ? p->name :
	    "");
	k->gprs = p->gprs;
	k->shared_bytes = p->shared_bytes;
	k->local_bytes = p->local_bytes;
	k->param_bytes = p->param_bytes;
	/* the constant data follows the code and its padding, at the alignment
	 * of a constant buffer; its size is padded to the buffer unit with
	 * zeros */
	const_off = ((uint64_t)p->code_bytes + CODE_PAD +
	    NVRM_COMPUTE_CBUF_ALIGN - 1) & ~(uint64_t)(NVRM_COMPUTE_CBUF_ALIGN - 1);
	const_size = ((uint32_t)p->const_bytes + NVRM_COMPUTE_CBUF_UNIT - 1) &
	    ~(uint32_t)(NVRM_COMPUTE_CBUF_UNIT - 1);
	bytes = ((p->const_bytes ? const_off + const_size :
	    (uint64_t)p->code_bytes + CODE_PAD) + 4095U) & ~4095ULL;
	/* video memory is placed as the memory probe proved it: 2 MiB, at a
	 * 2 MiB boundary (the code, at most 1 MiB and its padding, is smaller)
	 * */
	if (kind == NVRM_MEM_VRAM) {
		align = VRAM_BYTES;
		bytes = VRAM_BYTES;
	}
	vp.bytes = bytes;
	vp.alignment = align;
	mp.bytes = bytes;
	/* one chain: a step runs only when the ones before it succeeded */
	/* the program address of the QMD is checked against 2^49 (VA_BITS): the
	 * code goes below it, wherever the RM places the rest */
	rc = nvrm_va_reserve_below(c->cl, &vp, 1ULL << VA_BITS, &k->va);
	if (rc == NVRM_OK && nvrm_compute_in_windows(c->row, k->va, bytes)) {
		rc = NVRM_E_RANGE;
		snprintf(why, sizeof(why), "the code's address 0x%jx is inside "
		    "the local and shared memory windows (0x%jx to 0x%jx): "
		    "create the kernel again", (uintmax_t)k->va,
		    (uintmax_t)window_begin(c->row), (uintmax_t)window_end(c->row));
		nvrm_compute_kernel_release(k);
		free(k);
		return (nvrm_compute_cfail(c, rc, "%s", why));
	}
	if (rc == NVRM_OK)
		rc = nvrm_mem_alloc(c->cl, &mp, &k->mem);
	gp.va = k->va;
	if (rc == NVRM_OK)
		rc = nvrm_mem_map_gpu(k->mem, &gp);
	if (rc == NVRM_OK)
		rc = nvrm_mem_map_cpu(k->mem, NVRM_CPU_READ | NVRM_CPU_WRITE,
		    &cpu);
	if (rc == NVRM_OK)
		rc = nvrm_mem_write(k->mem, 0, p->code, p->code_bytes);
	/* the fetch reads ahead of the last instruction: zeros, not what the
	 * memory held before */
	if (rc == NVRM_OK)
		rc = nvrm_mem_write(k->mem, p->code_bytes, code_pad,
		    p->const_bytes != 0 ? const_off - p->code_bytes :
		    CODE_PAD);
	/* the constant data, padded to the buffer unit with zeros, in one
	 * write */
	if (rc == NVRM_OK && p->const_bytes != 0) {
		memset(cbuf, 0, const_size);
		memcpy(cbuf, p->const_data, p->const_bytes);
		rc = nvrm_mem_write(k->mem, const_off, cbuf, const_size);
		k->const_va = k->va + const_off;
		k->const_size = const_size;
	}
	if (rc != NVRM_OK)
		goto bad;
	*kp = k;
	return (NVRM_OK);
bad:
	snprintf(why, sizeof(why), "%s", nvrm_client_errmsg(c->cl));
	nvrm_compute_kernel_release(k);
	free(k);
	return (nvrm_compute_cfail(c, rc, "%s", why));
}

int
nvrm_compute_kernel_create(nvrm_compute *c, const nvrm_compute_kernel_params *p,
    nvrm_compute_kernel **kp)
{
	return (nvrm_compute_kernel_create_in(c, NVRM_MEM_SYSMEM, p, kp));
}

uint64_t
nvrm_compute_kernel_code_va(const nvrm_compute_kernel *k)
{
	return (k == NULL ? 0 : k->va);
}

int
nvrm_compute_kernel_destroy(nvrm_compute_kernel *k)
{
	nvrm_compute *c;
	uint64_t point;
	int rc;

	if (k == NULL)
		return (NVRM_OK);
	c = k->c;
	/* a launch in flight is reading the code */
	(void)pthread_mutex_lock(&c->lock);
	point = c->last_point;
	(void)pthread_mutex_unlock(&c->lock);
	rc = nvrm_chan_wait(c->ch, point, NVRM_CHAN_WAIT_DEFAULT_NS);
	/* A wait that did not finish leaves the GPU possibly still fetching:
	 * the kernel is kept, code mapped, on the queue's list, and given back
	 * when the queue is closed and its channel is gone. */
	if (rc == NVRM_OK) {
		nvrm_compute_kernel_release(k);
		free(k);
		return (NVRM_OK);
	}
	(void)pthread_mutex_lock(&c->lock);
	k->next = c->kept;
	c->kept = k;
	c->leaked++;
	(void)pthread_mutex_unlock(&c->lock);
	return (rc);
}
