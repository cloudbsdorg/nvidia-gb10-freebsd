/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_fake_mem_share.c - the fake memory model's buffer sharing.
 */
#include <sys/capsicum.h>

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_fake_mem_priv.h"

/* ---- sharing ------------------------------------------------------------- */

typedef struct export_rec {
	uint64_t magic, dev, serial;
} export_rec;

int
nvrm_fake_export_fd(nvrm_bmem *m, int fd, char *err, size_t errlen)
{
	export_rec rec = { EXPORT_MAGIC, 0, 0 };
	cap_rights_t rights;
	nvrm_bclient *c = m->c;
	fake_obj **n;
	ssize_t wr;
	int r;

	INJECT(NVRM_FAKE_OP_EXPORT, err, errlen);
	rec.dev = m->o->dev->id;
	rec.serial = m->o->serial;
	wr = pwrite(fd, &rec, sizeof(rec), 0);
	if (nvrm_fake_mem_injected(NVRM_FAKE_OP_WRITE))
		wr = -1;
	if (wr != (ssize_t)sizeof(rec)) {
		snprintf(err, errlen, "fake backend: cannot write the export "
		    "record: %s", strerror(errno));
		return (NVRM_E_IO);
	}
	cap_rights_init(&rights, CAP_READ, CAP_PREAD, CAP_FSTAT);
	r = cap_rights_limit(fd, &rights);
	if (nvrm_fake_mem_injected(NVRM_FAKE_OP_RIGHTS))
		r = -1;
	if (r != 0) {
		snprintf(err, errlen, "fake backend: cannot limit the export "
		    "descriptor");
		return (NVRM_E_CAPSICUM);
	}
	n = NVRM_CALLOC(c->nexports + 1, sizeof(*n));
	if (n == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	if (c->nexports > 0)
		memcpy(n, c->exports, c->nexports * sizeof(*n));
	free(c->exports);
	c->exports = n;
	c->exports[c->nexports++] = m->o;
	m->o->refs++;
	m->o->exported = 1;
	return (NVRM_OK);
}

int
nvrm_fake_import_fd(nvrm_bclient *c, int fd, nvrm_bmem **mp,
    nvrm_bmem_info *out,
    char *err, size_t errlen)
{
	export_rec rec;
	fake_obj *o;
	nvrm_bmem *m;

	INJECT(NVRM_FAKE_OP_IMPORT, err, errlen);
	if (pread(fd, &rec, sizeof(rec), 0) != (ssize_t)sizeof(rec) ||
	    rec.magic != EXPORT_MAGIC) {
		snprintf(err, errlen, "fake backend: not an export descriptor");
		return (NVRM_E_RM);
	}
	nvrm_fake_mem_lock();
	for (o = c->dev->objs; o != NULL && o->serial != rec.serial;
	    o = o->next)
		;
	nvrm_fake_mem_unlock();
	if (rec.dev != c->dev->id || o == NULL || !o->exported) {
		snprintf(err, errlen, "fake backend: the exported object is "
		    "not on this GPU, is gone, or was never exported");
		return (NVRM_E_RM);
	}
	m = NVRM_CALLOC(1, sizeof(*m));
	if (m == NULL) {
		snprintf(err, errlen, "out of memory");
		return (NVRM_E_NOMEM);
	}
	o->refs++;
	m->c = c;
	m->o = o;
	m->serial = nvrm_fake_mem_st.next_wrapper++;
	m->bytes = o->bytes;
	nvrm_fake_mem_wrapper_add(c, m);
	out->bytes = o->bytes;
	out->page_size = o->page_size;
	out->place = o->place;
	out->handle = o->serial;
	/* An imported object was made elsewhere: this client made no
	 * request for it, so it reports no page kind and no compression
	 * policy of its own. */
	out->pte_kind = NVRM_PTE_KIND_DEFAULT;
	out->compress = NVRM_COMPRESS_NONE;
	*mp = m;
	return (NVRM_OK);
}
