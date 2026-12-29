/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * scripted_mem_m.h - the helpers and the main function of scripted_mem.  Included by scripted_mem.h, in order; not a file of its own.
 */

/* The GPU's own device node: the RM maps video memory through it. */
static int
m_open_dev(const char *path, int flags)
{
	char want[32];
	int fd;

	snprintf(want, sizeof(want), "/dev/nvidia%u", GPU_MINOR);
	snprintf(M.last_map_path, sizeof(M.last_map_path), "%s", path);
	if (strcmp(path, want) != 0)
		bad("opened a device node that is not the GPU's");
	if ((flags & O_RDWR) == 0)
		bad("device node not opened read-write");
	M.map_opens++;
	if (M.fail_map_open || M.fail_map_open_n == M.map_opens) {
		errno = EACCES;
		return (-1);
	}
	if (M.map_dev_null || M.map_dev_null_n == M.map_opens)
		return (open("/dev/null", O_RDWR | O_CLOEXEC));
	fd = shm_open(SHM_ANON, O_RDWR | O_CLOEXEC, 0600);
	forget_ctl_fd(fd);
	if (fd >= 0 && ftruncate(fd, 64 * MiB) != 0)
		bad("cannot size the stand-in device node");
	if (M.prelimit_map && fd >= 0) {
		cap_rights_t r;

		M.prelimit_map = 0;
		cap_rights_init(&r, CAP_READ);
		if (cap_rights_limit(fd, &r) != 0)
			bad("cannot pre-limit a device node");
	}
	return (fd);
}

static int
m_open(const char *path, int flags)
{
	M.open_calls++;
	if (strcmp(path, "/dev/nvidiactl") == 0)
		return (m_open_ctl(flags));
	return (m_open_dev(path, flags));
}

/* ---- allocations ---------------------------------------------------------- */

/*
 * The range the RM hands out VA in: the space's own range, less the low
 * part it reserves.
 */
static uint64_t
va_usable_lo(void)
{
	return (M.va_base + M.va_low);
}

static uint64_t
va_usable_hi(void)
{
	return (M.va_base + M.va_size - 1);
}

/* The address the RM places a VA at: the first free address of the range,
 * aligned as the RM aligns a VA (the big page). */
static int
va_place(int fd, uint64_t bytes, uint64_t lo, uint64_t hi, uint64_t hint,
    uint64_t *out)
{
	/* The big page, or the alignment the caller hinted when it is larger:
	 * the RM raises a hint to its own policy and never lowers it. */
	const uint64_t align = hint > 65536 ? hint : 65536;
	uint64_t a;
	int i;

	if (lo < align)
		lo = align;
	a = (lo + align - 1) & ~(align - 1);
	while (a + bytes - 1 <= hi) {
		int busy = 0;

		for (i = 0; i < M.n; i++) {
			mobj *o = &M.o[i];

			if (o->fd != fd || o->cls != NV50_MEMORY_VIRTUAL || !o->live)
				continue;
			if (a < o->offset + o->size && o->offset < a + bytes) {
				busy = 1;
				break;
			}
		}
		if (!busy) {
			*out = a;
			return (1);
		}
		a += align;
	}
	return (0);
}

/*
 * The RM places the VA inside its own range, the way NVIDIA's own kernel
 * client has it done (the address comes back in the params, and the client
 * reads it there: nv_gpu_ops.c, "memDesc->address = (NvU64)
 * memAllocParams.offset").  A fixed address outside the range is refused,
 * the way the RM refuses it: "VA Space alloc failed!", and the client sees
 * NV_ERR_INSUFFICIENT_RESOURCES (0x1a) for the RM's own
 * NV_ERR_INVALID_ARGUMENT (0x1f).
 */
static NvU32
place_va(int fd, NV_MEMORY_ALLOCATION_PARAMS *a)
{
	uint64_t lo = va_usable_lo(), hi = va_usable_hi();
	uint64_t at;

	if (a->flags & NVOS32_ALLOC_FLAGS_FIXED_ADDRESS_ALLOCATE) {
		if (a->offset < lo || a->offset + a->size - 1 > hi)
			return (NV_ERR_INSUFFICIENT_RESOURCES);
		return (NV_OK);
	}
	if (a->flags & NVOS32_ALLOC_FLAGS_USE_BEGIN_END) {
		/* The range of the request, clipped to the range the RM holds. */
		if (a->rangeLo > lo)
			lo = a->rangeLo;
		if (a->rangeHi < hi)
			hi = a->rangeHi;
	}
	if (!va_place(fd, a->size, lo, hi,
	    (a->flags & NVOS32_ALLOC_FLAGS_ALIGNMENT_HINT) != 0 ?
	    a->alignment : 0, &at))
		return (NV_ERR_INSUFFICIENT_RESOURCES);
	a->offset = at;
	return (NV_OK);
}

static void
check_memory_class(int fd, NVOS21_PARAMETERS *p,
    NV_MEMORY_ALLOCATION_PARAMS *a)
{
	mobj *vas;

	if (p->hClass == NV50_MEMORY_VIRTUAL) {
		vas = find(fd, a->hVASpace);
		if (vas == NULL || vas->cls != FERMI_VASPACE_A)
			bad("virtual memory not in the session's VA space");
		if ((a->flags & NVOS32_ALLOC_FLAGS_VIRTUAL) == 0)
			bad("virtual memory not virtual");
		if ((a->flags & NVOS32_ALLOC_FLAGS_ALIGNMENT_HINT) != 0 &&
		    (a->alignment & (a->alignment - 1)) != 0)
			bad("the alignment hint is not a power of two");
		M.nvirtual++;
	} else if (p->hClass == NV01_MEMORY_LOCAL_USER) {
		if (DRF_VAL(OS32, _ATTR, _LOCATION, a->attr) !=
		    NVOS32_ATTR_LOCATION_VIDMEM)
			bad("video memory without the video memory location");
		M.nvid++;
	} else {
		if (DRF_VAL(OS32, _ATTR, _LOCATION, a->attr) !=
		    NVOS32_ATTR_LOCATION_PCI)
			bad("system memory without the PCI location");
		M.nsys++;
	}
}

static void
alloc_memory(int fd, NVOS21_PARAMETERS *p)
{
	NV_MEMORY_ALLOCATION_PARAMS *a = NvP64_VALUE(p->pAllocParms);
	mobj *o;

	if (p->paramsSize != sizeof(*a)) {
		bad("memory allocation parameter size");
		p->status = NV_ERR_INVALID_PARAM_STRUCT;
		return;
	}
	M.last_alloc = *a;
	if (a->size == 4096 && M.npage_attr < 8)
		M.page_attr[M.npage_attr++] = a->attr;
	if (find(fd, p->hObjectParent) == NULL ||
	    find(fd, p->hObjectParent)->cls != NV01_DEVICE_0)
		bad("memory not allocated under the session's device");
	if (a->owner == 0 || a->size == 0)
		bad("memory allocation without owner or size");
	check_memory_class(fd, p, a);
	if (p->hClass == NV50_MEMORY_VIRTUAL) {
		p->status = place_va(fd, a);
		if (p->status != NV_OK)
			return;
	}
	if (M.wb_page != NOVERRIDE)
		a->attr = FLD_SET_DRF_NUM(OS32, _ATTR, _PAGE_SIZE, M.wb_page,
		    a->attr);
	if (M.wb_huge != NOVERRIDE)
		a->attr2 = FLD_SET_DRF_NUM(OS32, _ATTR2, _PAGE_SIZE_HUGE,
		    M.wb_huge, a->attr2);
	o = add(fd, p->hObjectNew, p->hClass);
	o->size = a->size;
	o->offset = a->offset;
	o->attr = a->attr;
	o->attr2 = a->attr2;
	o->flags = a->flags;
	/* The last allocation is the RM's answer, the address it placed
	 * included. */
	M.last_alloc = *a;
}

static void
m_alloc_device(int fd, NVOS21_PARAMETERS *p)
{
	NV0080_ALLOC_PARAMETERS *a = NvP64_VALUE(p->pAllocParms);

	if (p->hRoot != CLIENT || p->hObjectParent != CLIENT)
		bad("device not under the session's client");
	if (p->paramsSize != sizeof(*a) || a->deviceId != 0 ||
	    a->vaMode != NV_DEVICE_ALLOCATION_VAMODE_MULTIPLE_VASPACES)
		bad("device allocation parameters");
	add(fd, p->hObjectNew, p->hClass);
	S[sess_index(fd)].device = p->hObjectNew;
	M.ndevice++;
}

static void
m_alloc_vaspace(int fd, NVOS21_PARAMETERS *p)
{
	NV_VASPACE_ALLOCATION_PARAMETERS *v = NvP64_VALUE(p->pAllocParms);

	if (p->paramsSize != sizeof(*v) ||
	    v->index != NV_VASPACE_ALLOCATION_INDEX_GPU_NEW)
		bad("VA space allocation parameters");
	if (find(fd, p->hObjectParent) == NULL)
		bad("VA space not under the session's device");
	v->vaBase = M.va_base;
	v->vaSize = M.va_size;
	add(fd, p->hObjectNew, p->hClass);
	S[sess_index(fd)].vaspace = p->hObjectNew;
	M.nvaspace++;
}

static void
m_alloc_osdesc(int fd, NVOS21_PARAMETERS *p)
{
	NV_OS_DESC_MEMORY_ALLOCATION_PARAMS *d =
	    NvP64_VALUE(p->pAllocParms);
	mobj *o;

	if (p->paramsSize != sizeof(*d) ||
	    d->descriptorType != NVOS32_DESCRIPTOR_TYPE_VIRTUAL_ADDRESS ||
	    NvP64_VALUE(d->descriptor) == NULL)
		bad("user pages allocation parameters");
	o = add(fd, p->hObjectNew, p->hClass);
	o->size = d->limit + 1;
	o->attr = d->attr;
	M.nos++;
}

/* The subchannel slot of an engine class, or -1 when the class is not an
 * engine class. */
static int
engine_slot(uint32_t cls)
{
	switch (cls) {
	case CLS_3D:
		return (0);
	case CLS_COMPUTE_A:
	case CLS_COMPUTE_B:
		return (1);
	case CLS_I2M:
		return (2);
	case CLS_2D:
		return (3);
	case CLS_COPY:
		return (4);
	default:
		return (-1);
	}
}

/* A live system memory object of the session. */
static int
live_system(int fd, NvHandle h)
{
	mobj *o = find(fd, h);

	return (o != NULL && o->cls == NV01_MEMORY_SYSTEM);
}

/* The subdevice of the client: the parent of the usermode object. */
static void
chan_alloc_subdevice(int fd, NVOS21_PARAMETERS *p)
{
	NV2080_ALLOC_PARAMETERS *a = NvP64_VALUE(p->pAllocParms);
	mobj *par;
	int i;

	if (p->paramsSize != sizeof(*a) || a->subDeviceId != 0)
		bad("the subdevice allocation parameters");
	par = find(fd, p->hObjectParent);
	if (par == NULL || par->cls != NV01_DEVICE_0)
		bad("the subdevice is not under the device");
	/* a device has one subdevice of an instance at a time (a session has
	 * one device); the status is hand-written, not a recorded answer */
	for (i = 0; i < M.n; i++)
		if (M.o[i].fd == fd && M.o[i].live &&
		    M.o[i].cls == NV20_SUBDEVICE_0)
			p->status = NV_ERR_INSUFFICIENT_RESOURCES;
}

/* The channel group: one per channel, the parent of the channel. */
static void
chan_alloc_group(int fd, NVOS21_PARAMETERS *p)
{
	NV_CHANNEL_GROUP_ALLOCATION_PARAMETERS *a =
	    NvP64_VALUE(p->pAllocParms);
	mobj *par;

	if (p->paramsSize != sizeof(*a))
		bad("the channel group allocation parameter size");
	par = find(fd, p->hObjectParent);
	if (par == NULL || par->cls != NV01_DEVICE_0)
		bad("the channel group is not under the device");
	if (a->hVASpace != S[sess_index(fd)].vaspace)
		bad("the channel group is not in the session's VA space");
	if (a->engineType != NV2080_ENGINE_TYPE_GRAPHICS &&
	    a->engineType != NV2080_ENGINE_TYPE_COPY0)
		bad("the channel group's engine type");
	if (!live_system(fd, a->hObjectError))
		bad("the channel group's error notifier is not live");
	M.tsg_engine = a->engineType;
	M.tsg_h = p->hObjectNew;
}

/* The channel itself: under the group, with the ring and the pages. */
static void
chan_alloc_channel(int fd, NVOS21_PARAMETERS *p)
{
	NV_CHANNEL_ALLOC_PARAMS *a = NvP64_VALUE(p->pAllocParms);
	mobj *par;

	if (p->paramsSize != sizeof(*a))
		bad("the channel allocation parameter size");
	par = find(fd, p->hObjectParent);
	if (par == NULL || par->cls != CLS_GROUP)
		bad("the channel is not under a channel group");
	if (a->gpFifoEntries != M.want_entries ||
	    (a->gpFifoEntries & (a->gpFifoEntries - 1)) != 0)
		bad("the channel's ring size");
	if (!live_system(fd, a->hUserdMemory[0]))
		bad("the channel's userd memory is not live");
	if (!live_system(fd, a->hObjectError))
		bad("the channel's error notifier is not live");
	/* The injected refusal: the RM says no to a channel allocation it
	 * would otherwise take, so that a caller can see what it was given
	 * when the RM refuses. */
	if (M.refuse_chan) {
		p->status = NV_ERR_INVALID_ARGUMENT;
		return;
	}
	/* The rules the RM applies to a channel under a channel group: the
	 * channel names no VA space (the group carries it) and its engine is
	 * the engine of the group.  The RM refuses such a channel with
	 * NV_ERR_INVALID_ARGUMENT. */
	if (a->hVASpace != 0) {
		p->status = NV_ERR_INVALID_ARGUMENT;
		return;
	}
	if (a->engineType != M.tsg_engine) {
		p->status = NV_ERR_INVALID_ARGUMENT;
		return;
	}
	M.chan_cls = p->hClass;
	M.chan_entries = a->gpFifoEntries;
	M.chan_userd = a->hUserdMemory[0];
	M.chan_notif = a->hObjectError;
	M.chan_h = p->hObjectNew;
}
