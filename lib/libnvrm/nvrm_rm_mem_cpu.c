/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_mem_cpu.c - CPU mappings of the RM memory backend.
 */
#include <sys/ioctl.h>
#include <sys/mman.h>

#include <nv-unix-nvos-params-wrappers.h>

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "nvrm_rm_priv.h"

#include "nvrm_rm_mem_priv.h"

/* ---- CPU mappings -------------------------------------------------------- */

/* The RM's name for a memory object. */
NvHandle
nvrm_rmm_handle(const nvrm_bmem *m)
{
	return (m->h);
}

/* A CPU mapping of an RM object by handle: the RM names the address, the
 * OS layer maps the descriptor.  The cookie is the RM's address for the
 * mapping.  A fixed address asks for the mapping at that address, never
 * over another mapping (MAP_EXCL: the kernel refuses an occupied range
 * and the check and the map are one step); 0 lets the kernel pick. */
int
nvrm_rmm_map_handle(nvrm_bclient *c, const struct nvrm_rm_map_req *req,
    struct nvrm_rm_map *map, char *err, size_t errlen)
{
	const NvHandle h = req->h;
	const uint64_t bytes = req->bytes, fixed = req->fixed;
	const unsigned prot = req->prot;
	const int fd = req->fd;
	nv_ioctl_nvos33_parameters_with_fd p;
	char scratch[8];
	void *a;
	int flags = MAP_SHARED;

	memset(&p, 0, sizeof(p));
	p.params.hClient = c->s->client;
	p.params.hDevice = c->device;
	p.params.hMemory = h;
	p.params.offset = 0;
	p.params.length = bytes;
	p.fd = fd;
	if (nvrm_rmm_sys()->ioctl(c->s->fd, IOC_MAP_MEMORY, &p) != 0)
		return (nvrm_rmm_status_fail(err, errlen,
		    "NV_ESC_RM_MAP_MEMORY",
		    IOCTL_FAILED));
	if (p.params.status != NV_OK)
		return (nvrm_rmm_status_fail(err, errlen,
		    "NV_ESC_RM_MAP_MEMORY",
		    p.params.status));
	map->cookie = p.params.pLinearAddress;
	/* The OS layer set the mapping context on this descriptor; the
	 * offset is not used (nvidia_mmap_dev_single). */
	if (fixed != 0)
		flags |= MAP_FIXED | MAP_EXCL;
	a = mmap(fixed != 0 ? (void *)(uintptr_t)fixed : NULL, bytes,
	    ((prot & NVRM_CPU_READ) ? PROT_READ : 0) |
	    ((prot & NVRM_CPU_WRITE) ? PROT_WRITE : 0), flags, fd, 0);
	if (a == MAP_FAILED) {
		int e = errno;
		int rc = NVRM_E_IO;

		if (nvrm_mmap_range_taken(fixed, e)) {
			/* The kernel refuses an occupied range
			 * (MAP_FIXED|MAP_EXCL), with ENOMEM on FreeBSD and
			 * EEXIST elsewhere: the range is taken, and the
			 * mapping that is there stays. */
			snprintf(err, errlen, "the range at 0x%jx is already "
			    "mapped or the address space is exhausted "
			    "(errno %d)",
			    (uintmax_t)fixed, e);
			rc = NVRM_E_BUSY;
		} else
			snprintf(err, errlen, "mmap of the device failed: %s",
			    strerror(e));
		/* The driver made a mapping for this descriptor: it must
		 * not keep it.  The mmap error is the one to report. */
		(void)nvrm_rmm_unmap_handle(c, h, map->cookie, NULL, bytes,
		    scratch, sizeof(scratch));
		return (rc);
	}
	map->addr = a;
	return (NVRM_OK);
}

/* The RM's unmap of a CPU mapping: the address it gave, and the mapping
 * itself when the caller had one (NULL when it never came about). */
int
nvrm_rmm_unmap_handle(nvrm_bclient *c, NvHandle h, NvP64 cookie, void *addr,
    uint64_t bytes, char *err, size_t errlen)
{
	NVOS34_PARAMETERS p;

	if (addr != NULL)
		munmap(addr, bytes);
	memset(&p, 0, sizeof(p));
	p.hClient = c->s->client;
	p.hDevice = c->device;
	p.hMemory = h;
	p.pLinearAddress = cookie;
	if (nvrm_rmm_sys()->ioctl(c->s->fd, IOC_UNMAP_MEMORY, &p) != 0)
		return (nvrm_rmm_status_fail(err, errlen,
		    "NV_ESC_RM_UNMAP_MEMORY",
		    IOCTL_FAILED));
	return (p.status == NV_OK ? NVRM_OK : nvrm_rmm_status_fail(err, errlen,
	    "NV_ESC_RM_UNMAP_MEMORY", p.status));
}

/* Tell the driver to forget the CPU mapping it made. */
static int
rm_forget_mapping(nvrm_bclient *c, NvHandle h, uint64_t cookie, char *err,
    size_t errlen)
{
	return (nvrm_rmm_unmap_handle(c, h, (NvP64)cookie, NULL, 0, err,
	    errlen));
}

int
nvrm_rmm_map_cpu(nvrm_bmem *m, int fd, unsigned prot, uint64_t fixed,
    void **addr,
    uint64_t *cookie, char *err, size_t errlen)
{
	struct nvrm_rm_map map;
	int rc;

	const struct nvrm_rm_map_req req = {
		.h = m->h, .bytes = m->bytes, .prot = prot, .fixed = fixed,
		.fd = fd,
	};

	rc = nvrm_rmm_map_handle(m->c, &req, &map, err, errlen);
	if (rc == NVRM_OK) {
		*cookie = (uint64_t)map.cookie;
		*addr = map.addr;
	}
	return (rc);
}

int
nvrm_rmm_unmap_cpu(nvrm_bmem *m, void *addr, uint64_t cookie, int owner,
    char *err,
    size_t errlen)
{
	munmap(addr, m->bytes);
	if (!owner)
		return (NVRM_OK);
	return (rm_forget_mapping(m->c, m->h, cookie, err, errlen));
}

/*
 * Replace the CPU mapping with anonymous memory, in place.  The range is
 * replaced first, so that it stays mapped and no other thread can take
 * the address in between; then the driver is told to forget the mapping
 * it made, without the range being unmapped.
 *
 * The driver may refuse to forget the mapping.  Then the original mapping
 * is put back over the anonymous memory, so that the range is what it was
 * (the documented behaviour of a refused overmap).  If that fails too, the
 * range holds memory that is not the object's any more: *replaced says so,
 * and the caller drops the record of the mapping.
 */
int
nvrm_rmm_overmap_cpu(nvrm_bmem *m, const nvrm_cmap_info *cm, void *addr,
    int *replaced, char *err, size_t errlen)
{
	nvrm_bclient *c = m->c;
	void *a;
	int rc;

	*replaced = 0;
	a = mmap(addr, cm->length, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_ANON,
	    -1, 0);
	if (a == MAP_FAILED) {
		snprintf(err, errlen, "the anonymous mapping failed: %s",
		    strerror(errno));
		return (NVRM_E_IO);
	}
	rc = rm_forget_mapping(c, m->h, cm->cookie, err, errlen);
	if (rc == NVRM_OK) {
		*replaced = 1;
		return (NVRM_OK);
	}
	/* The driver refused: put the original mapping back.  The same
	 * mapping as the one that was there: shared, as the mapping of the
	 * object was. */
	a = mmap(addr, cm->length,
	    ((cm->prot & NVRM_CPU_READ) ? PROT_READ : 0) |
	    ((cm->prot & NVRM_CPU_WRITE) ? PROT_WRITE : 0),
	    MAP_SHARED | MAP_FIXED, cm->fd, 0);
	if (a == MAP_FAILED) {
		/* The range holds anonymous memory now: the caller must not
		 * use it as the object's memory any more. */
		*replaced = 1;
		snprintf(err, errlen, "the driver refused to forget the "
		    "mapping and the original mapping could not be put back: "
		    "%s", strerror(errno));
		return (rc);
	}
	/* The range is the object's again: the refusal is what the caller
	 * is told about, and the record stays.  The driver still holds the
	 * mapping it refused to forget, so nothing is told to it. */
	return (rc);
}
