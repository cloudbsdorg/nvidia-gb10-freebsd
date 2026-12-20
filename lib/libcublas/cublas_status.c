/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <cublas_v2.h>

#include "cublas_status_text.h"

const char *
cublasGetStatusName(cublasStatus_t status)
{
	return (cb_status_lookup(status)->name);
}

const char *
cublasGetStatusString(cublasStatus_t status)
{
	/* Preserve the classic library's established diagnostic text. */
	return (cb_status_lookup(status)->name);
}
