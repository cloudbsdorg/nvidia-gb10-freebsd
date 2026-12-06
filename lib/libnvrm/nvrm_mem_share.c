/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_mem_share.c - buffer sharing of the memory core.
 */

#include <unistd.h>

#include "nvrm_mem_priv.h"

/* ---- sharing ------------------------------------------------------------- */

int
nvrm_mem_export_fd(nvrm_mem *m, int *fdp)
{
	nvrm_client *cl = m->cl;
	int fd, rc;

	nvrm_client_clear_err(cl);
	lock_client(cl);
	rc = nvrm_mem_owner_check(cl);
	if (rc != NVRM_OK) {
		unlock_client(cl);
		return (rc);
	}
	if (m->kind == NVRM_MEM_USER) {
		unlock_client(cl);
		return (nvrm_client_fail(cl, NVRM_E_INVAL,
		    "registered user pages cannot "
		    "be exported"));
	}
	rc = nvrm_mem_pool_take(cl, NVRM_DESC_EXPORT, &fd);
	if (rc != NVRM_OK) {
		unlock_client(cl);
		return (rc);
	}
	rc = cl->mops->export_fd(m->b, fd, cl->errmsg, sizeof(cl->errmsg));
	unlock_client(cl);
	if (rc != NVRM_OK) {
		close(fd);
		return (rc);
	}
	*fdp = fd;
	return (NVRM_OK);
}

int
nvrm_mem_import_fd(nvrm_client *cl, int fd, nvrm_mem **memp)
{
	nvrm_bmem_info bi = { .coherency = NVRM_COH_CACHED };
	nvrm_bmem *b;
	int rc;

	nvrm_client_clear_err(cl);
	lock_client(cl);
	rc = nvrm_mem_owner_check(cl);
	if (rc != NVRM_OK) {
		unlock_client(cl);
		return (rc);
	}
	rc = cl->mops->import_fd(cl->bc, fd, &b, &bi, cl->errmsg,
	    sizeof(cl->errmsg));
	if (rc == NVRM_OK)
		rc = nvrm_mem_adopt(cl, NVRM_MEM_IMPORTED, b, &bi, memp);
	unlock_client(cl);
	return (rc);
}
