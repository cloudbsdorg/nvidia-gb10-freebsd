/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * rm_mem_test_map_cases.h - 3 test cases: map_cpu, map_cpu_kind, share of rm_mem_test.  Included by rm_mem_test.c, in order; not a file of its own.
 */

static void
test_map_cpu(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	void *p;
	uint32_t v = 0x12345678, back = 0;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	CHECK_EQ(alloc(cl, NVRM_MEM_SYSMEM, 64 * KiB, 0, &m), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE, &p), NVRM_OK);
	CHECK_EQ(M.nmapmem, 1);
	CHECK_EQ(nvrm_mem_write(m, 128, &v, sizeof(v)), NVRM_OK);
	CHECK_EQ(nvrm_mem_read(m, 128, &back, sizeof(back)), NVRM_OK);
	CHECK_EQ(back, v);
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_OK);
	CHECK_EQ(M.nunmapmem, 1);
	/* read-only, and write-only */
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &p), NVRM_OK);
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_WRITE, &p), NVRM_OK);
	CHECK_EQ(nvrm_mem_write(m, 0, &v, sizeof(v)), NVRM_OK);
	CHECK_EQ(nvrm_mem_read(m, 0, &back, sizeof(back)), NVRM_E_DENIED);
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_OK);
	/* the RM refuses the mapping, or the call fails */
	M.status_nr = NV_ESC_RM_MAP_MEMORY;
	M.status_val = NV_ERR_INVALID_ARGUMENT;
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &p), NVRM_E_RM);
	HAS(cl, "NV_ESC_RM_MAP_MEMORY failed (RM status");
	M.fail_nr = NV_ESC_RM_MAP_MEMORY;
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &p), NVRM_E_IO);
	/* the RM side mapped but the mmap(2) fails: the RM side is undone,
	 * and the mmap error is the one reported.  A mapping of system
	 * memory is made on the control device, so that is the node that
	 * cannot be mapped here. */
	M.ctl_dev_null = 1;
	nvrm_client_close(cl);
	cl = client(NVRM_OPEN_ALLOW_MAP);
	CHECK_EQ(alloc(cl, NVRM_MEM_SYSMEM, 64 * KiB, 0, &m), NVRM_OK);
	M.nunmapmem = 0;
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE, &p), NVRM_E_IO);
	HAS(cl, "mmap of the device failed");
	CHECK_EQ(M.nunmapmem, 1);
	M.status_nr = NV_ESC_RM_UNMAP_MEMORY;	/* the undo refused too */
	M.status_val = NV_ERR_INVALID_OBJECT;
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE, &p), NVRM_E_IO);
	HAS(cl, "mmap of the device failed");
	M.ctl_dev_null = 0;
	nvrm_client_close(cl);
	/* and the same for a mapping of video memory, which is made on the
	 * device node */
	M.map_dev_null = 1;
	cl = client(NVRM_OPEN_ALLOW_MAP);
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 64 * KiB, 0, &m), NVRM_OK);
	M.nunmapmem = 0;
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE, &p), NVRM_E_IO);
	HAS(cl, "mmap of the device failed");
	CHECK_EQ(M.nunmapmem, 1);
	M.map_dev_null = 0;
	nvrm_client_close(cl);
	/* an unmap the RM refuses, or whose call fails */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	CHECK_EQ(alloc(cl, NVRM_MEM_SYSMEM, 64 * KiB, 0, &m), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &p), NVRM_OK);
	M.status_nr = NV_ESC_RM_UNMAP_MEMORY;
	M.status_val = NV_ERR_INVALID_OBJECT;
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_E_RM);
	HAS(cl, "NV_ESC_RM_UNMAP_MEMORY failed (RM status");
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &p), NVRM_OK);
	M.fail_nr = NV_ESC_RM_UNMAP_MEMORY;
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_E_IO);
	CHECK_EQ(failed(cl), 2);
	nvrm_mem_free(m);
	CHECK_EQ(not_freed_explicitly(), 0);
	nvrm_client_close(cl);
	down("map cpu");
}

/*
 * The request the RM refused on the GPU: a CPU mapping of system memory
 * named on the GPU's device node.  The RM maps the memory, the OS layer then
 * refuses to keep the mapping on that file, so the RM undoes the map and
 * answers NV_ERR_INVALID_ARGUMENT (0x1f).  A mapping of system memory
 * belongs to the control device; a mapping of video memory belongs to the
 * device node.
 */
static void
test_map_cpu_kind(void)
{
	nvrm_client *cl;
	nvrm_mem *m;
	void *p;
	nv_ioctl_nvos33_parameters_with_fd mp;
	int devfd, maps;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	CHECK_EQ(alloc(cl, NVRM_MEM_SYSMEM, 64 * KiB, 0, &m), NVRM_OK);
	/* The exact request RM rejected, sent by hand. */
	devfd = m_open("/dev/nvidia1", O_RDWR);
	CHECK(devfd >= 0);
	memset(&mp, 0, sizeof(mp));
	mp.params.hClient = CLIENT;
	mp.params.hDevice = S[sess_index(M.session_fd)].device;
	mp.params.hMemory = nvrm_rmm_handle(m->b);
	mp.params.length = 64 * KiB;
	mp.fd = devfd;
	CHECK_EQ(m_ioctl(M.session_fd, IOC_MAP_MEMORY_T, &mp), 0);
	CHECK_EQ(mp.params.status, NV_ERR_INVALID_ARGUMENT);
	CHECK_EQ(M.nmapmem, 1);		/* the RM mapped it */
	CHECK_EQ(M.nunmapmem, 1);	/* and undid the map */
	/* The library's own mapping of the same object: the control device. */
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE, &p),
	    NVRM_OK);
	CHECK_EQ(M.nmapmem, 2);
	CHECK_EQ(M.nmaps, 1);
	CHECK(is_ctl_fd(M.maps[0].fd));
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_OK);
	nvrm_mem_free(m);
	/* A mapping of video memory is made on the device node. */
	CHECK_EQ(alloc(cl, NVRM_MEM_VRAM, 64 * KiB, 0, &m), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ | NVRM_CPU_WRITE, &p),
	    NVRM_OK);
	CHECK_EQ(M.nmapmem, 3);
	CHECK_EQ(M.nmaps, 2);
	CHECK(!is_ctl_fd(M.maps[1].fd));
	/* The RM refuses the other way round as well: video memory named on
	 * the control device. */
	memset(&mp, 0, sizeof(mp));
	mp.params.hClient = CLIENT;
	mp.params.hDevice = S[sess_index(M.session_fd)].device;
	mp.params.hMemory = nvrm_rmm_handle(m->b);
	mp.params.length = 64 * KiB;
	mp.fd = M.session_fd;
	maps = M.nmaps;
	CHECK_EQ(m_ioctl(M.session_fd, IOC_MAP_MEMORY_T, &mp), 0);
	CHECK_EQ(mp.params.status, NV_ERR_INVALID_ARGUMENT);
	CHECK_EQ(M.nmaps, maps);
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_OK);
	nvrm_mem_free(m);
	nvrm_client_close(cl);
	down("map cpu kind");
}

/* ---- sharing ------------------------------------------------------------------- */

/* An import as the scripted RM answers it: the surface info names the
 * attribute, the space and the size of the import, and the RM's own query
 * for the page size answers with the page given here (NOVERRIDE: with the
 * page size the object was allocated with). */
static int
import_with(nvrm_client *b, int fd, NvU32 attr, NvU32 space, uint64_t size,
    uint64_t page, nvrm_mem **im)
{
	M.surf_attr = attr;
	M.surf_space = space;
	M.surf_size = size;
	M.page_size = page;
	*im = NULL;
	return (nvrm_mem_import_fd(b, fd, im));
}

#define ATTR(page, coh)	(DRF_NUM(OS32, _ATTR, _PAGE_SIZE, (page)) | \
			 DRF_NUM(OS32, _ATTR, _COHERENCY, (coh)))
#define VID	NV0000_CTRL_CMD_CLIENT_GET_ADDR_SPACE_TYPE_VIDMEM
#define SYSM	NV0000_CTRL_CMD_CLIENT_GET_ADDR_SPACE_TYPE_SYSMEM

static void
test_share_import_page_sizes(nvrm_client *b, int fd)
{
	nvrm_mem *im;
	int npagesize;

	/* an RM without the page-size query: the import is refused, and the
	 * refusal says the query is the missing part */
	M.no_page_query = 1;
	im = NULL;
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_E_NOTSUP);
	HAS(b, "does not support NV0041_CTRL_CMD_GET_MEM_PAGE_SIZE");
	CHECK(im == NULL);
	M.no_page_query = 0;
	/* the page-size query refused: the import keeps its own status */
	M.fail_ctl = NV0041_CTRL_CMD_GET_MEM_PAGE_SIZE;
	M.status_val = NV_ERR_INVALID_OBJECT;
	im = NULL;
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_E_RM);
	HAS(b, "GET_MEM_PAGE_SIZE failed");
	CHECK(im == NULL);
	M.fail_ctl = NOVERRIDE;
	/* a page size the library does not know: the import is refused, and
	 * the refusal says which size was reported */
	M.page_size = 256ULL << 20;
	im = NULL;
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_E_NOTSUP);
	HAS(b, "reported an unsupported page size");
	HAS(b, "268435456");
	CHECK(im == NULL);
	M.page_size = NOVERRIDE;
	/* the query is the authority: the surface info of the import says
	 * 4 KiB and the query answers 64 KiB, so the import has 64 KiB and
	 * the query was asked */
	M.surf_attr = ATTR(NVOS32_ATTR_PAGE_SIZE_4KB, 1);
	M.page_size = 64 * KiB;
	npagesize = M.npagesize;
	im = NULL;
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_OK);
	CHECK_EQ(M.npagesize, npagesize + 1);
	CHECK_EQ(info_of(im).page_size, 64 * KiB);
	nvrm_mem_free(im);
	M.surf_attr = M.surf_space = NOVERRIDE;
	M.page_size = NOVERRIDE;
	/* page sizes: the query answers them.  4 KiB, and a huge page of
	 * 2 MiB. */
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_4KB, 1), VID, 0,
	    4 * KiB, &im), NVRM_OK);
	CHECK_EQ(info_of(im).page_size, 4 * KiB);
	nvrm_mem_free(im);
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_HUGE, 1), VID,
	    6 * MiB, 2 * MiB, &im), NVRM_OK);
	CHECK_EQ(info_of(im).page_size, 2 * MiB);
	nvrm_mem_free(im);
	/* a huge page of 512 MiB: the query answers it and the import has
	 * it, so a mapping that does not fit such a page is the RM's to
	 * refuse */
	npagesize = M.npagesize;
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_HUGE, 1), VID,
	    1024 * MiB, 512 * MiB, &im), NVRM_OK);
	CHECK_EQ(M.npagesize, npagesize + 1);
	CHECK_EQ(info_of(im).page_size, 512 * MiB);
	nvrm_mem_free(im);
	/* no page size named: refused, and the imported handle freed */
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_DEFAULT, 1), VID,
	    0, 0, &im), NVRM_E_NOTSUP);
	HAS(b, "did not report a page size");
	CHECK(im == NULL);
}

static void
test_share(void)
{
	nvrm_client *a, *b;
	nvrm_mem *m, *im;
	nvrm_mem_info mi;
	int fd;

	up();
	a = client(0);
	b = client(NVRM_OPEN_ALLOW_MAP);
	im = NULL;
	CHECK_EQ(alloc(a, NVRM_MEM_VRAM, 1 * MiB, 64 * KiB, &m), NVRM_OK);
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_OK);
	CHECK_EQ(M.nexport, 1);
	/* as the RM reports it: size, page size, place.  The page size of an
	 * imported object is the one the RM's own query answers; the surface
	 * info of an import names the import, not the pages. */
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_OK);
	CHECK_EQ(M.nimport, 1);
	CHECK_EQ(M.nsurf, 1);
	CHECK_EQ(M.npagesize, 1);
	mi = im != NULL ? info_of(im) : (nvrm_mem_info){ 0 };
	CHECK_EQ(mi.kind, NVRM_MEM_IMPORTED);
	CHECK_EQ(mi.bytes, 1 * MiB);
	CHECK_EQ(mi.page_size, 64 * KiB);
	CHECK_EQ(mi.place, NVRM_PLACE_VIDMEM);
	if (im != NULL)
		nvrm_mem_free(im);
	test_share_import_page_sizes(b, fd);
	/* system memory: the CPU attribute follows the coherency the RM keeps */
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_4KB, NVOS32_ATTR_COHERENCY_CACHED), SYSM, 0,
	    NOVERRIDE, &im), NVRM_OK);
	CHECK_EQ(info_of(im).place, NVRM_PLACE_SYSMEM);
	CHECK_EQ(info_of(im).cpu_attr, NVRM_ATTR_CACHED);
	nvrm_mem_free(im);
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_4KB, NVOS32_ATTR_COHERENCY_WRITE_BACK), SYSM, 0,
	    NOVERRIDE, &im), NVRM_OK);
	CHECK_EQ(info_of(im).cpu_attr, NVRM_ATTR_CACHED);
	nvrm_mem_free(im);
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_4KB, NVOS32_ATTR_COHERENCY_WRITE_COMBINE), SYSM, 0,
	    NOVERRIDE, &im), NVRM_OK);
	CHECK_EQ(info_of(im).cpu_attr, NVRM_ATTR_WC);
	nvrm_mem_free(im);
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_4KB, NVOS32_ATTR_COHERENCY_UNCACHED), SYSM, 0,
	    NOVERRIDE, &im), NVRM_OK);
	CHECK_EQ(info_of(im).cpu_attr, NVRM_ATTR_DEVICE);
	nvrm_mem_free(im);
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_4KB, NVOS32_ATTR_COHERENCY_WRITE_THROUGH), SYSM, 0,
	    NOVERRIDE, &im), NVRM_OK);
	CHECK_EQ(info_of(im).cpu_attr, NVRM_ATTR_DEVICE);
	nvrm_mem_free(im);
	/* neither video nor system memory */
	CHECK_EQ(import_with(b, fd, ATTR(NVOS32_ATTR_PAGE_SIZE_4KB, 1),
	    NV0000_CTRL_CMD_CLIENT_GET_ADDR_SPACE_TYPE_FABRIC, 0, NOVERRIDE,
	    &im), NVRM_E_RM);
	HAS(b, "neither video nor system memory");
	M.surf_attr = M.surf_space = NOVERRIDE;
	M.surf_size = 0;
	/* the surface info refused: the import is undone */
	M.fail_ctl = NV0041_CTRL_CMD_GET_SURFACE_INFO;
	M.status_val = NV_ERR_INVALID_OBJECT;
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_E_RM);
	has_surface_error(b);
	/* the import refused, and allocation failures */
	M.fail_ctl = NV0000_CTRL_CMD_OS_UNIX_IMPORT_OBJECT_FROM_FD;
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_E_RM);
	HAS(b, "IMPORT_OBJECT_FROM_FD failed");
	fail_calloc_at(1);
	CHECK_EQ(nvrm_mem_import_fd(b, fd, &im), NVRM_E_NOMEM);
	fail_calloc_at(0);
	close(fd);
	/* the export refused */
	M.fail_ctl = NV0000_CTRL_CMD_OS_UNIX_EXPORT_OBJECT_TO_FD;
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_E_RM);
	HAS(a, "EXPORT_OBJECT_TO_FD failed");
	nvrm_mem_free(m);
	CHECK_EQ(not_freed_explicitly(), 0);
	nvrm_client_close(a);
	nvrm_client_close(b);
	down("share");
}

/* ---- fork ---------------------------------------------------------------------- */

static pid_t
other_pid(void)
{
	return (getpid() + 1);
}
