/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_mem_share.c - buffer sharing of the RM memory backend.
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ctrl/ctrl0000/ctrl0000unix.h>

#include "nvrm_rm_priv.h"

#include "nvrm_rm_mem_priv.h"

/* ---- sharing ------------------------------------------------------------- */

int
nvrm_rmm_export_fd(nvrm_bmem *m, int fd, char *err, size_t errlen)
{
	NV0000_CTRL_OS_UNIX_EXPORT_OBJECT_TO_FD_PARAMS p;
	nvrm_bclient *c = m->c;
	NvU32 st;

	memset(&p, 0, sizeof(p));
	p.object.type = NV0000_CTRL_OS_UNIX_EXPORT_OBJECT_TYPE_RM;
	p.object.data.rmObject.hDevice = c->device;
	p.object.data.rmObject.hParent = c->device;
	p.object.data.rmObject.hObject = m->h;
	p.fd = fd;
	st = nvrm_rm_control(c->s, c->s->client,
	    NV0000_CTRL_CMD_OS_UNIX_EXPORT_OBJECT_TO_FD, &p, sizeof(p));
	return (st == NV_OK ? NVRM_OK : nvrm_rmm_status_fail(err, errlen,
	    "NV0000_CTRL_CMD_OS_UNIX_EXPORT_OBJECT_TO_FD", st));
}

int
nvrm_rmm_import_fd(nvrm_bclient *c, int fd, nvrm_bmem **mp, nvrm_bmem_info *out,
    char *err, size_t errlen)
{
	NV0000_CTRL_OS_UNIX_IMPORT_OBJECT_FROM_FD_PARAMS p;
	nvrm_bmem *m;
	char scratch[8];
	NvU32 st;
	int rc;

	m = NVRM_CALLOC(1, sizeof(*m));
	if (m == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	memset(&p, 0, sizeof(p));
	p.fd = fd;
	p.object.type = NV0000_CTRL_OS_UNIX_EXPORT_OBJECT_TYPE_RM;
	p.object.data.rmObject.hDevice = c->device;
	p.object.data.rmObject.hParent = c->device;
	p.object.data.rmObject.hObject = nvrm_rm_new_handle(c->s);
	st = nvrm_rm_control(c->s, c->s->client,
	    NV0000_CTRL_CMD_OS_UNIX_IMPORT_OBJECT_FROM_FD, &p, sizeof(p));
	if (st != NV_OK) {
		free(m);
		return (nvrm_rmm_status_fail(err, errlen,
		    "NV0000_CTRL_CMD_OS_UNIX_IMPORT_OBJECT_FROM_FD", st));
	}
	m->c = c;
	m->h = p.object.data.rmObject.hObject;
	rc = nvrm_rmm_surface_info(c, m->h, out, err, errlen);
	if (rc != NVRM_OK) {
		/* The surface-info error is the one to report. */
		(void)nvrm_rmm_free_object(c, m->h, 1, "freeing the import",
		    scratch,
		    sizeof(scratch));
		free(m);
		return (rc);
	}
	m->bytes = out->bytes;
	m->place = out->place;
	out->handle = (uint64_t)m->h;
	*mp = m;
	return (NVRM_OK);
}
