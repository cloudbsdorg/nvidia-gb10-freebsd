/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * scripted_mem_chan.h - the helpers and the main function of scripted_mem.  Included by scripted_mem.h, in order; not a file of its own.
 */

/* The usermode object: under the subdevice, where the doorbell is. */
static void
chan_alloc_usermode(int fd, NVOS21_PARAMETERS *p)
{
	mobj *par;

	par = find(fd, p->hObjectParent);
	if (par == NULL || par->cls != NV20_SUBDEVICE_0)
		bad("the usermode object is not under the subdevice");
	M.um_h = p->hObjectNew;
}

/* An engine object: under the channel, in its subchannel slot. */
static void
chan_alloc_engine(int fd, NVOS21_PARAMETERS *p, int slot)
{
	mobj *par;

	par = find(fd, p->hObjectParent);
	if (par == NULL || (par->cls != CLS_GPFIFO_A &&
	    par->cls != CLS_GPFIFO_B))
		bad("the engine object is not under the channel");
	M.eng_cls[slot] = p->hClass;
}

/* The channel model: what the RM backend makes for a channel.  The checks
 * are the ones the RM itself would make. */
static void
chan_alloc(int fd, NVOS21_PARAMETERS *p)
{
	int slot;

	if (p->hClass == NV20_SUBDEVICE_0)
		chan_alloc_subdevice(fd, p);
	else if (p->hClass == CLS_GROUP)
		chan_alloc_group(fd, p);
	else if (p->hClass == CLS_GPFIFO_A || p->hClass == CLS_GPFIFO_B)
		chan_alloc_channel(fd, p);
	else if (p->hClass == CLS_USERMODE)
		chan_alloc_usermode(fd, p);
	else if ((slot = engine_slot(p->hClass)) >= 0)
		chan_alloc_engine(fd, p, slot);
	else {
		bad("a class the channel backend should not allocate");
		p->status = NV_ERR_INVALID_CLASS;
		return;
	}
	if (p->status != NV_OK)
		return;
	/* The usermode page is not system memory: it is in the GPU's BAR,
	 * like video memory, so the RM maps it through the device node. */
	add(fd, p->hObjectNew, p->hClass);
}

static void
m_alloc(int fd, NVOS21_PARAMETERS *p)
{
	int n;

	p->status = NV_OK;
	if (p->hClass == M.fail_cls) {
		M.fail_cls = NOVERRIDE;
		p->status = NV_ERR_NO_MEMORY;
		return;
	}
	n = ++S[sess_index(fd)].nalloc;
	if (M.fail_alloc_n > 0 && M.fail_alloc_n == n) {
		M.fail_alloc_n = 0;
		p->status = NV_ERR_INSUFFICIENT_RESOURCES;
		return;
	}
	switch (p->hClass) {
	case NV01_DEVICE_0:
		m_alloc_device(fd, p);
		return;
	case FERMI_VASPACE_A:
		m_alloc_vaspace(fd, p);
		return;
	case NV50_MEMORY_VIRTUAL:
	case NV01_MEMORY_LOCAL_USER:
	case NV01_MEMORY_SYSTEM:
		alloc_memory(fd, p);
		return;
	case NV01_MEMORY_SYSTEM_OS_DESCRIPTOR:
		m_alloc_osdesc(fd, p);
		return;
	default:
		chan_alloc(fd, p);
		return;
	}
}

/* ---- controls --------------------------------------------------------------- */

/* The page size, in bytes, that an attribute word names; 0 when it names
 * none. */
static uint64_t
page_bytes(NvU32 attr)
{
	switch (DRF_VAL(OS32, _ATTR, _PAGE_SIZE, attr)) {
	case NVOS32_ATTR_PAGE_SIZE_4KB:
		return (4096);
	case NVOS32_ATTR_PAGE_SIZE_BIG:
		return (65536);
	case NVOS32_ATTR_PAGE_SIZE_HUGE:
		return (2097152);
	default:
		return (0);
	}
}

/* The page size the RM's own query answers for an object: the override
 * when there is one, else the size the object was allocated with.  The
 * answer never depends on the surface info: the query and the surface
 * info are two different answers, and for an import the query is the one
 * that counts. */
static uint64_t
page_size_answered(const mobj *o)
{
	if (M.page_size != NOVERRIDE)
		return (M.page_size);
	return (page_bytes(o->attr));
}

/* #lizard forgives -- the scripted kernel mirrors the RM control switch, one case per control (as scripted_rm.h) */
static int
m_control(int fd, NVOS54_PARAMETERS *p)
{
	mobj *o;
	int i, n;

	n = ++S[sess_index(fd)].nctl;
	if (M.fail_ctl_n > 0 && M.fail_ctl_n == n) {
		M.fail_ctl_n = 0;
		p->status = M.status_val != NV_OK ? M.status_val :
		    NV_ERR_INVALID_STATE;
		return (1);
	}
	if (p->cmd == M.fail_ctl) {
		M.fail_ctl = NOVERRIDE;
		p->status = M.status_val;
		return (1);
	}
	p->status = NV_OK;
	switch (p->cmd) {
	case NV0000_CTRL_CMD_OS_UNIX_EXPORT_OBJECT_TO_FD: {
		NV0000_CTRL_OS_UNIX_EXPORT_OBJECT_TO_FD_PARAMS *a =
		    NvP64_VALUE(p->params);

		if (p->paramsSize != sizeof(*a) || p->hObject != CLIENT ||
		    a->object.type != NV0000_CTRL_OS_UNIX_EXPORT_OBJECT_TYPE_RM)
			bad("export parameters");
		o = find(fd, a->object.data.rmObject.hObject);
		if (o == NULL || a->fd < 0) {
			bad("export of an object that is not live");
			p->status = NV_ERR_INVALID_OBJECT_HANDLE;
			return (1);
		}
		M.ex[M.nex].fd = a->fd;
		M.ex[M.nex++].obj = (int)(o - M.o);
		M.nexport++;
		return (1);
	}
	case NV0000_CTRL_CMD_OS_UNIX_IMPORT_OBJECT_FROM_FD: {
		NV0000_CTRL_OS_UNIX_IMPORT_OBJECT_FROM_FD_PARAMS *a =
		    NvP64_VALUE(p->params);
		mobj *src, *n;

		if (p->paramsSize != sizeof(*a) || p->hObject != CLIENT)
			bad("import parameters");
		for (i = M.nex - 1; i >= 0 && M.ex[i].fd != a->fd; i--)
			;
		if (i < 0) {
			p->status = NV_ERR_INVALID_ARGUMENT;
			return (1);
		}
		src = &M.o[M.ex[i].obj];
		n = add(fd, a->object.data.rmObject.hObject, src->cls);
		n->size = src->size;
		n->attr = src->attr;
		n->attr2 = src->attr2;
		/* An imported object is a reference to another client's
		 * object: its surface is the import, not the pages. */
		n->imported = 1;
		M.nimport++;
		return (1);
	}
	case NV0041_CTRL_CMD_GET_SURFACE_INFO: {
		NV0041_CTRL_GET_SURFACE_INFO_PARAMS *a = NvP64_VALUE(p->params);
		NV0041_CTRL_SURFACE_INFO *l = NvP64_VALUE(a->surfaceInfoList);
		uint64_t size;

		o = find(fd, p->hObject);
		if (p->paramsSize != sizeof(*a) || o == NULL) {
			bad("surface info parameters, or not on a live object");
			p->status = NV_ERR_INVALID_OBJECT_HANDLE;
			return (1);
		}
		M.nsurf++;
		size = M.surf_size != 0 ? M.surf_size : o->size;
		for (i = 0; i < (int)a->surfaceInfoListSize; i++)
			switch (l[i].index) {
			case NV0041_CTRL_SURFACE_INFO_INDEX_PHYS_SIZE_LO:
				l[i].data = (NvU32)size;
				break;
			case NV0041_CTRL_SURFACE_INFO_INDEX_PHYS_SIZE_HI:
				l[i].data = (NvU32)(size >> 32);
				break;
			case NV0041_CTRL_SURFACE_INFO_INDEX_PHYS_ATTR:
				l[i].data = M.surf_attr != NOVERRIDE ?
				    M.surf_attr : o->attr;
				break;
			case NV0041_CTRL_SURFACE_INFO_INDEX_ADDR_SPACE_TYPE:
				l[i].data = M.surf_space != NOVERRIDE ?
				    M.surf_space : o->cls ==
				    NV01_MEMORY_LOCAL_USER ?
				    NV0000_CTRL_CMD_CLIENT_GET_ADDR_SPACE_TYPE_VIDMEM :
				    NV0000_CTRL_CMD_CLIENT_GET_ADDR_SPACE_TYPE_SYSMEM;
				break;
			default:
				bad("a surface info index not asked for");
			}
		return (1);
	}
	case NV0041_CTRL_CMD_GET_MEM_PAGE_SIZE: {
		NV0041_CTRL_GET_MEM_PAGE_SIZE_PARAMS *a = NvP64_VALUE(p->params);

		o = find(fd, p->hObject);
		if (p->paramsSize != sizeof(*a) || o == NULL) {
			bad("the page size is not asked of a live object");
			p->status = NV_ERR_INVALID_OBJECT_HANDLE;
			return (1);
		}
		M.npagesize++;
		if (M.no_page_query) {
			/* an RM without that query */
			p->status = NV_ERR_NOT_SUPPORTED;
			return (1);
		}
		a->pageSize = page_size_answered(o);
		return (1);
	}
	case NV0080_CTRL_CMD_GPU_GET_CLASSLIST_V2: {
		NV0080_CTRL_GPU_GET_CLASSLIST_V2_PARAMS *a =
		    NvP64_VALUE(p->params);

		if (p->paramsSize != sizeof(*a) ||
		    p->hObject != S[sess_index(fd)].device)
			bad("the class list is not asked of the device");
		a->numClasses = M.nclasses;
		/* The count is the RM's own: it may claim more classes than
		 * the control holds (an RM that lies), and then the library
		 * must refuse the list instead of taking the first part of
		 * it.  Only what the control holds is written. */
		/* Time: O(the classes the device lists).  Space: O(1). */
		for (i = 0; i < (int)M.nclasses && i < (int)CLS_MAX; i++)
			a->classList[i] = M.classes[i];
		return (1);
	}
	case NV0080_CTRL_CMD_DMA_ADV_SCHED_GET_VA_CAPS: {
		NV0080_CTRL_DMA_ADV_SCHED_GET_VA_CAPS_PARAMS *a =
		    NvP64_VALUE(p->params);

		if (p->paramsSize != sizeof(*a) ||
		    p->hObject != S[sess_index(fd)].device)
			bad("the VA caps are not asked of the device");
		M.nva_caps++;
		if (M.va_caps_fail) {
			p->status = NV_ERR_GENERIC;
			return (1);
		}
		a->bigPageSize = M.va_big != 0 ? M.va_big : 64 * 1024;
		a->compressionPageSize = M.va_comp != 0 ? M.va_comp : 128 * 1024;
		return (1);
	}
	case NV2080_CTRL_CMD_MC_GET_ARCH_INFO: {
		NV2080_CTRL_MC_GET_ARCH_INFO_PARAMS *a = NvP64_VALUE(p->params);

		if (p->paramsSize != sizeof(*a))
			bad("the architecture is not asked with its structure");
		M.narch++;
		a->architecture = M.arch;
		a->implementation = M.impl;
		return (1);
	}
	case NVC36F_CTRL_CMD_GPFIFO_GET_WORK_SUBMIT_TOKEN: {
		NVC36F_CTRL_CMD_GPFIFO_GET_WORK_SUBMIT_TOKEN_PARAMS *a =
		    NvP64_VALUE(p->params);

		if (p->paramsSize != sizeof(*a) || p->hObject != M.chan_h)
			bad("the work submit token is not asked of the "
			    "channel");
		M.token = 0x1234 + M.ntoken++;
		a->workSubmitToken = M.token;
		return (1);
	}
	case NVA06C_CTRL_CMD_GPFIFO_SCHEDULE: {
		NVA06C_CTRL_GPFIFO_SCHEDULE_PARAMS *a = NvP64_VALUE(p->params);

		if (p->paramsSize != sizeof(*a) || p->hObject != M.tsg_h)
			bad("the schedule is not asked of the channel group");
		M.sched_enable = a->bEnable;
		return (1);
	}
	default:
		return (0);	/* discovery: scripted_rm.h */
	}
}

/* Is the object system memory?  The RM's own word for it: the location in
 * the allocation's attributes.  The usermode page is not system memory: it
 * is in the GPU's BAR, like video memory, and the RM maps it through the
 * device node. */
static int
is_sysmem(const mobj *o)
{
	if (o->cls == CLS_USERMODE)
		return (0);
	return (DRF_VAL(OS32, _ATTR, _LOCATION, o->attr) ==
	    NVOS32_ATTR_LOCATION_PCI);
}

/* Is the descriptor one of the control device's? */
static int
is_ctl_fd(int fd)
{
	int i;

	/* Time: O(the descriptors of the test).  Space: O(1). */
	for (i = 0; i < M.nctl_fds; i++)
		if (M.ctl_fds[i] == fd)
			return (1);
	return (0);
}
