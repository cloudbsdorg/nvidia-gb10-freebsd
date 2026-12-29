/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */
#ifndef CUDA_NATIVE_PTX_INFO_H_
#define CUDA_NATIVE_PTX_INFO_H_

#include <stddef.h>

/* ---- the PTX scan: what a launch needs to know about a module ----------- */

#define CUDA_PTX_NAME_MAX 256
/* The most a kernel's parameters may weigh: the limit of CUDA 12.1 and later. */
#define CUDA_PTX_PARAM_BYTES_MAX 32764
#define CUDA_PTX_MAX_ENTRIES 4096
#define CUDA_PTX_MAX_PARAMS 4096
#define CUDA_PTX_MAX_GLOBALS 4096

typedef struct cuda_ptx_param {
	unsigned offset;	/* in the parameter buffer */
	unsigned size;
	unsigned align;
} cuda_ptx_param;

typedef struct cuda_ptx_entry {
	char name[CUDA_PTX_NAME_MAX];
	cuda_ptx_param *params;
	unsigned nparams;
	unsigned param_bytes;	/* the size of the parameter buffer */
	unsigned static_shared;	/* bytes of .shared the kernel declares */
	unsigned max_threads;	/* .maxntid product, 0 when none */
	unsigned req_block[3];	/* .reqntid: the exact block, if have_req */
	int have_req;
} cuda_ptx_entry;

typedef struct cuda_ptx_global {
	char name[CUDA_PTX_NAME_MAX];
	size_t size;
	unsigned char *initial;	/* explicit values in PTX byte order */
	size_t initial_bytes;	/* trailing storage starts at zero */
	size_t init_begin, init_end; /* source range excluding the semicolon */
	int initialized;	/* the PTX gives it values */
	int is_const;		/* a .const object: its values are the constant
				 * data of the compiler's answer, not a region
				 * object */
} cuda_ptx_global;

typedef struct cuda_ptx_info {
	cuda_ptx_entry *entries;
	unsigned nentries;
	cuda_ptx_global *globals;
	unsigned nglobals;
	unsigned ptx_version;	/* of the .version, major * 10 + minor */
	unsigned line;		/* of the first error */
	char error[160];
} cuda_ptx_info;

/* Scan a PTX module: 0 and the entries, the parameter layout of each and
 * the module globals; -1 and info->error / info->line on the first error. */
int cuda_ptx_scan(const char *text, size_t len, cuda_ptx_info *info);
void cuda_ptx_hide_initializers(char *, const cuda_ptx_info *);
void cuda_ptx_free(cuda_ptx_info *info);

#endif
