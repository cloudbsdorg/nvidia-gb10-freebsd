/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <cublasLt.h>

#include "../cublas_status_text.h"

const char *
cublasLtGetStatusName(cublasStatus_t status)
{
	return (cb_status_lookup(status)->name);
}

const char *
cublasLtGetStatusString(cublasStatus_t status)
{
	return (cb_status_lookup(status)->description);
}
