/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_core_priv.h - what the files of the core share (nvrm.c,
 * nvrm_registry.c, nvrm_query.c, nvrm_family.c).
 */
#ifndef NVRM_CORE_PRIV_H
#define NVRM_CORE_PRIV_H

#include <pthread.h>
#include "nvrm_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void	nvrm_core_set_err(char *err, size_t errlen, const char *msg);
void	nvrm_core_unavail(nvrm_u64 *f, int reason, int source);
void	nvrm_core_avail(nvrm_u64 *f, uint64_t value, int source);
void	nvrm_core_get_u64(const nvrm_backend_ops *ops, nvrm_gpu *g,
	    nvrm_u64 *f, enum nvrm_prop p, uint32_t arg, uint64_t scale);
void	nvrm_core_get_version(const nvrm_backend_ops *ops, nvrm_gpu *g,
	    nvrm_version_field *f, enum nvrm_sprop p, unsigned base);
void	nvrm_core_query_identity(const nvrm_backend_ops *ops, nvrm_gpu *g,
	    nvrm_device_info *info);
void	nvrm_core_query_chipset(nvrm_device_info *info);
void	nvrm_core_query_gpu_class(const nvrm_backend_ops *ops,
	    nvrm_gpu *g, nvrm_device_info *info);
void	nvrm_core_query_engine(const nvrm_backend_ops *ops, nvrm_gpu *g,
	    nvrm_device_info *info);

#endif
