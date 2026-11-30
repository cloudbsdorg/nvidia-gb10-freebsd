/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * scripted_mem.h - the memory model of the scripted kernel: several RM
 * sessions (one per descriptor, as the RM has them), the VA space, virtual
 * and physical memory objects, GPU and CPU mappings and export and import by
 * descriptor, built from NVIDIA's own structures and checking every
 * request.  The discovery escapes are the ones of scripted_rm.h.
 *
 * The model is shared: the RM memory test drives it, and the libcuda test
 * stands the same kernel in front of libnvrm so that the native provider of
 * libcuda is tested against the resource manager and not against hardware.
 * Include it once, after the NVIDIA and libnvrm headers and after
 * scripted_rm.h.
 */
#ifndef _SCRIPTED_MEM_H_
#define _SCRIPTED_MEM_H_

#define KiB		1024ULL
#define MiB		(1024ULL * KiB)
#define GPU_MINOR	1
#define COOKIE		0x7000000000ULL
#define MOBJ		256
#define NOVERRIDE	0xffffffffu

/* The classes the RM backend binds for a channel (the RM's own names, as
 * numbers: the model is the RM, not the library). */
#define CLS_GROUP	0xa06c		/* the channel group */
#define CLS_GPFIFO_A	0xc96f		/* the channel, first kind */
#define CLS_GPFIFO_B	0xca6f		/* the channel, second kind */
#define CLS_3D		0xce97		/* the 3D engine */
#define CLS_COMPUTE_A	0xcdc0		/* the compute engine, first kind */
#define CLS_COMPUTE_B	0xcec0		/* the compute engine, second kind */
#define CLS_I2M		0xcd40		/* the inline-to-memory engine */
#define CLS_2D		0x902d		/* the 2D engine */
#define CLS_COPY	0xcab5		/* the copy engine */
#define CLS_USERMODE	0xc761		/* the usermode object */
#define CLS_MAX		200		/* the class list of a device */
_Static_assert(CLS_MAX == NV0080_CTRL_GPU_CLASSLIST_MAX_SIZE,
    "the model's class list must be as long as the RM's own control holds");
#define MAPS_MAX	32
#define SESS_MAX	32

/* ---- the memory model of the scripted kernel ---------------------------- */

typedef struct mobj {
	int		fd;		/* the session */
	NvHandle	h;
	NvU32		cls;
	uint64_t	size, offset;
	NvU32		attr, attr2, flags;
	int		live;		/* not freed yet */
	int		explicit_free;	/* freed by RM_FREE of the object itself */
	int		imported;	/* an import of another client's object */
} mobj;

static struct {
	int		enum_fd;	/* the enumeration's session */
	mobj		o[MOBJ];
	int		n;
	/* configuration */
	NvU64		va_base, va_size;
	/* The low part of the VA space the RM reserves: 0 is always reserved
	 * to represent NULL pointers (nvos.h, NV_VASPACE_ALLOCATION_PARAMETERS,
	 * "vaBase"), and the RM hands out nothing below it. */
	NvU64		va_low;
	NvU32		wb_page, wb_huge;	/* page size written back, or NOVERRIDE */
	NvU32		surf_attr, surf_space;	/* surface info answers, or NOVERRIDE */
	uint64_t	surf_size;
	uint64_t	page_size;	/* the page size query answers, or NOVERRIDE */
	int		no_page_query;	/* the RM has no page size query */
	int		npagesize;	/* the page size query was asked */
	int		fail_map_open;	/* opening /dev/nvidiaN fails */
	int		map_dev_null;	/* /dev/nvidiaN is a node that cannot be mapped */
	int		ctl_dev_null;	/* /dev/nvidiactl is a node that cannot be mapped */
	int		ctl_dev_null_n;	/* the Nth /dev/nvidiactl cannot be mapped */
	int		fail_usermode_map;	/* the usermode page cannot be mapped */
	int		map_dev_null_n;	/* the Nth /dev/nvidiaN cannot be mapped */
	int		fail_map_open_n;	/* the Nth /dev/nvidiaN cannot be opened */
	int		fail_ctl_open;	/* opening /dev/nvidiactl fails */
	int		fail_ctl_open_n;	/* the Nth /dev/nvidiactl cannot be opened */
	/* hand out a descriptor limited already to less than the library
	 * limits it to, so that its limit fails (rights only narrow) */
	int		prelimit_session, prelimit_map;
	/* failure injection: the next escape nr fails; its ioctl(2) or its
	 * RM status */
	int		fail_nr;
	int		status_nr;
	NvU32		status_val;
	NvU32		fail_cls;	/* allocation of this class fails */
	NvU32		fail_ctl;	/* this control fails with status_val */
	/* record */
	int		session_fd;	/* the last session's descriptor */
	int		nversion, ndevice, nvaspace, nvirtual, nvid, nsys, nos;
	int		nmapdma, nunmapdma, nmapmem, nunmapmem, nmunmap;
	int		nexport, nimport, nsurf, nmine_free, map_opens, open_calls;
	int		ctl_fds[128];	/* the control-device descriptors */
	int		nctl_fds;
	int		ctl_opens;	/* the control device opened this often */
	NVOS46_PARAMETERS last46;
	NV_MEMORY_ALLOCATION_PARAMS last_alloc;
	/* the attribute word of every one-page allocation, in order (the
	 * channel's userd page and error notifier are two of them) */
	NvU32		page_attr[8];
	unsigned	npage_attr;
	char		last_map_path[64];
	struct { int fd; int obj; } ex[32];
	int		nex;
	/* the channel model */
	uint32_t	classes[CLS_MAX];	/* the class list of the device */
	unsigned	nclasses;
	uint32_t	want_entries;	/* the ring size the test asks for */
	uint32_t	token;		/* the work submit token answered */
	int		ntoken;
	int		sched_enable;	/* the schedule asked to enable */
	int		fail_alloc_n;	/* the Nth allocation of the session fails */
	int		fail_ctl_n;	/* the Nth control of the session fails */
	int		fail_free_n;	/* the Nth free of the session fails */
	NvHandle	fail_free_h;	/* the free of this handle fails */
	uint32_t	tsg_engine;	/* the engine type of the group */
	int		refuse_chan;	/* the RM refuses a channel allocation */
	NvHandle	tsg_h, chan_h;
	uint32_t	chan_cls;	/* the class of the channel */
	uint32_t	chan_entries;	/* the ring size the channel was given */
	NvHandle	chan_userd, chan_notif, um_h;
	uint32_t	eng_cls[8];
	struct { int fd; uint64_t length; NvHandle h; } maps[MAPS_MAX];
	int		nmaps;
} M;

/* The counters of one session: the allocations and the controls it has
 * seen, and the objects it owns.  The failure seams count with them. */
static struct {
	int	fd;
	int	nalloc;
	int	nctl;
	int	nfree;
	NvHandle	device, vaspace;
} S[SESS_MAX];
static int nS;

static int
sess_index(int fd)
{
	int i;

	/* Time: O(the sessions of the test).  Space: O(1). */
	for (i = 0; i < nS; i++)
		if (S[i].fd == fd)
			return (i);
	if (nS == SESS_MAX) {
		bad("too many sessions");
		return (0);
	}
	S[nS].fd = fd;
	S[nS].nalloc = 0;
	S[nS].nctl = 0;
	S[nS].nfree = 0;
	S[nS].device = 0;
	S[nS].vaspace = 0;
	return (nS++);
}

static int
sess_nalloc(int fd)
{
	return (S[sess_index(fd)].nalloc);
}

static int
sess_nctl(int fd)
{
	return (S[sess_index(fd)].nctl);
}

static int
sess_nfree(int fd)
{
	return (S[sess_index(fd)].nfree);
}

/* The class list of the device: 126 classes, the shape of a GB20x, with
 * the channel's class past the first 64 entries (a list of 64 cut it, and
 * the channel could not be made).  The other values are filler: the backend
 * binds the classes it knows, wherever the device lists them. */
static void
device_class_list(void)
{
	int i;

	/* Time: O(the classes of the device).  Space: O(1). */
	for (i = 0; i < CLS_MAX; i++)
		M.classes[i] = 0x1000 + (uint32_t)i;
	M.classes[65] = CLS_3D;
	M.classes[66] = CLS_COMPUTE_B;
	M.classes[67] = CLS_COMPUTE_A;
	M.classes[68] = CLS_GPFIFO_A;
	M.classes[69] = CLS_GPFIFO_B;
	M.classes[70] = CLS_COPY;
	M.classes[71] = CLS_I2M;
	M.classes[72] = CLS_2D;
	M.nclasses = 126;
}

/* A new session on a descriptor: its counters start again (a descriptor
 * that was closed may be given out again). */
static void
sess_new(int fd)
{
	int i = sess_index(fd);

	S[i].nalloc = 0;
	S[i].nctl = 0;
	S[i].nfree = 0;
	S[i].device = 0;
	S[i].vaspace = 0;
}

static void
reset_all(void)
{
	reset_kernel();
	K.have_card[0] = 1;
	memset(&M, 0, sizeof(M));
	memset(S, 0, sizeof(S));
	nS = 0;
	M.enum_fd = -1;
	M.va_base = 0x100000;
	M.va_size = 1ULL << 40;
	M.wb_page = M.wb_huge = NOVERRIDE;
	M.surf_attr = M.surf_space = NOVERRIDE;
	M.page_size = NOVERRIDE;
	M.fail_nr = M.status_nr = -1;
	M.fail_cls = NOVERRIDE;
	M.fail_ctl = NOVERRIDE;
	/* the class list of a GB20x: every class the backend binds, and the
	 * shape of the real device (the channel's class past the first 64
	 * entries) */
	device_class_list();
	M.want_entries = NVRM_CHAN_ENTRIES_DEFAULT;
	M.token = 0x1234;
}

/* Interpose the memory backend's process-local unmap as part of mem_sys. */
int
munmap(void *addr, size_t len)
{
	M.nmunmap++;
	return (syscall(SYS_munmap, addr, len));
}

static mobj *
find(int fd, NvHandle h)
{
	int i;

	for (i = 0; i < M.n; i++)
		if (M.o[i].fd == fd && M.o[i].h == h && M.o[i].live)
			return (&M.o[i]);
	return (NULL);
}

/* How many objects of a session are still live in the scripted kernel. */
static int
live_in_session(int fd)
{
	int i, n = 0;

	for (i = 0; i < M.n; i++)
		n += M.o[i].fd == fd && M.o[i].live;
	return (n);
}

static mobj *
add(int fd, NvHandle h, NvU32 cls)
{
	mobj *o;

	if (find(fd, h) != NULL)
		bad("a handle allocated twice in one session");
	if (M.n == MOBJ) {
		bad("too many objects");
		return (&M.o[0]);
	}
	o = &M.o[M.n++];
	memset(o, 0, sizeof(*o));
	o->fd = fd;
	o->h = h;
	o->cls = cls;
	o->live = 1;
	return (o);
}

/* Objects of the memory classes still live, explicitly or not freed. */
static int
live_memory(void)
{
	int i, n = 0;

	for (i = 0; i < M.n; i++)
		if (M.o[i].live && M.o[i].cls != NV01_DEVICE_0 &&
		    M.o[i].cls != FERMI_VASPACE_A)
			n++;
	return (n);
}

/* Memory objects the library let the client's free take with it. */
static int
not_freed_explicitly(void)
{
	int i, n = 0;

	for (i = 0; i < M.n; i++)
		if (!M.o[i].explicit_free && M.o[i].cls != NV01_DEVICE_0 &&
		    M.o[i].cls != FERMI_VASPACE_A)
			n++;
	return (n);
}

static int
fails_now(int nr)
{
	if (M.fail_nr != nr)
		return (0);
	M.fail_nr = -1;
	errno = EIO;
	return (1);
}

static NvU32
status_now(int nr)
{
	if (M.status_nr != nr)
		return (NV_OK);
	M.status_nr = -1;
	return (M.status_val);
}

/* The control device: the RM keeps the mapping of system memory on it, so
 * the kernel must know which descriptors are control-device ones. */
static int
m_open_ctl(int flags)
{
	int fd;

	M.ctl_opens++;
	if (M.fail_ctl_open || M.fail_ctl_open_n == M.ctl_opens) {
		errno = EACCES;
		return (-1);
	}
	fd = k_open("/dev/nvidiactl", flags);
	if (fd >= 0 && (M.ctl_dev_null || M.ctl_dev_null_n == M.ctl_opens)) {
		/* the control device cannot be mapped */
		close(fd);
		fd = open("/dev/null", O_RDWR | O_CLOEXEC);
	}
	if (M.enum_fd < 0)
		M.enum_fd = fd;
	else if (M.prelimit_session && fd >= 0) {
		cap_rights_t r;

		M.prelimit_session = 0;
		cap_rights_init(&r, CAP_READ);
		if (cap_rights_limit(fd, &r) != 0)
			bad("cannot pre-limit a session descriptor");
	}
	if (fd >= 0 && M.nctl_fds < (int)nitems(M.ctl_fds))
		M.ctl_fds[M.nctl_fds++] = fd;
	return (fd);
}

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
va_place(int fd, uint64_t bytes, uint64_t lo, uint64_t hi, uint64_t *out)
{
	const uint64_t align = 65536;	/* the big page */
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
	if (!va_place(fd, a->size, lo, hi, &at))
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

	if (p->paramsSize != sizeof(*a) || a->subDeviceId != 0)
		bad("the subdevice allocation parameters");
	par = find(fd, p->hObjectParent);
	if (par == NULL || par->cls != NV01_DEVICE_0)
		bad("the subdevice is not under the device");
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

/* ---- the escapes ------------------------------------------------------------- */

/* #lizard forgives -- the scripted kernel mirrors the escape switch, one case per escape */
static int
m_ioctl(int fd, unsigned long cmd, void *arg)
{
	int nr = cmd & 0xff;
	int mine = fd != M.enum_fd;

	if (fails_now(nr))
		return (-1);
	switch (nr) {
	case NV_ESC_CHECK_VERSION_STR:
		if (mine) {
			nv_ioctl_rm_api_version_t *v = arg;

			if (v->cmd == NV_RM_API_VERSION_CMD_QUERY) {
				/* the RM API version query of the session
				 * (nvrm_rm_api_version(3)): not the check */
				v->reply = NV_RM_API_VERSION_REPLY_RECOGNIZED;
				snprintf(v->versionString,
				    sizeof(v->versionString), "%s",
				    NVRM_RM_VERSION);
				return (0);
			}
			if (v->cmd != NV_RM_API_VERSION_CMD_STRICT ||
			    strcmp(v->versionString, NVRM_RM_VERSION) != 0)
				bad("session version check");
			v->reply = NV_RM_API_VERSION_REPLY_RECOGNIZED;
			M.nversion++;
			M.session_fd = fd;
			sess_new(fd);
			return (0);
		}
		break;
	case NV_ESC_IOCTL_XFER_CMD: {
		nv_ioctl_xfer_t *x = arg;
		nv_ioctl_card_info_t *ci;
		int rc = k_ioctl(fd, cmd, arg);

		ci = NvP64_VALUE(x->ptr);
		if (rc == 0 && ci[0].valid)
			ci[0].minor_number = GPU_MINOR;
		return (rc);
	}
	case NV_ESC_RM_ALLOC: {
		NVOS21_PARAMETERS *p = arg;

		if (mine && p->hClass != NV01_ROOT &&
		    p->hClass != NV01_ROOT_CLIENT) {
			m_alloc(fd, p);
			return (0);
		}
		break;
	}
	case NV_ESC_RM_CONTROL:
		if (mine && m_control(fd, arg))
			return (0);
		break;
	case NV_ESC_RM_FREE: {
		NVOS00_PARAMETERS *p = arg;
		mobj *o;
		int i, n;

		if (!mine)
			break;
		if (p->hObjectOld == CLIENT) {
			/* the client takes everything of its session */
			for (i = 0; i < M.n; i++)
				if (M.o[i].fd == fd)
					M.o[i].live = 0;
			break;
		}
		o = find(fd, p->hObjectOld);
		if (o == NULL) {
			bad("free of a handle that is not live in the session");
			p->status = NV_ERR_INVALID_OBJECT_HANDLE;
			return (0);
		}
		if (p->hRoot != CLIENT)
			bad("free without the session's client");
		n = ++S[sess_index(fd)].nfree;
		if (M.fail_free_n > 0 && M.fail_free_n == n) {
			M.fail_free_n = 0;
			p->status = M.status_val != NV_OK ? M.status_val :
			    NV_ERR_INVALID_STATE;
			M.nmine_free++;
			return (0);
		}
		if (M.fail_free_h != 0 && p->hObjectOld == M.fail_free_h) {
			p->status = M.status_val != NV_OK ? M.status_val :
			    NV_ERR_INVALID_STATE;
			M.nmine_free++;
			return (0);
		}
		p->status = status_now(nr);
		if (p->status == NV_OK) {
			o->live = 0;
			o->explicit_free = 1;
		}
		M.nmine_free++;
		return (0);
	}
	case NV_ESC_RM_MAP_MEMORY_DMA: {
		NVOS46_PARAMETERS *p = arg;
		mobj *dma = find(fd, p->hDma), *mem = find(fd, p->hMemory);

		if (IOCPARM_LEN(cmd) != sizeof(*p) || p->hClient != CLIENT ||
		    dma == NULL || dma->cls != NV50_MEMORY_VIRTUAL ||
		    mem == NULL || mem->cls == NV50_MEMORY_VIRTUAL)
			bad("GPU map parameters");
		if (DRF_VAL(OS46, _FLAGS, _DMA_OFFSET_FIXED, p->flags) !=
		    NVOS46_FLAGS_DMA_OFFSET_FIXED_TRUE)
			bad("GPU map not at a fixed address");
		if (dma != NULL && (p->dmaOffset < dma->offset ||
		    p->dmaOffset + p->length > dma->offset + dma->size))
			bad("GPU map outside its reservation");
		M.last46 = *p;
		M.nmapdma++;
		p->status = status_now(nr);
		return (0);
	}
	case NV_ESC_RM_UNMAP_MEMORY_DMA: {
		NVOS47_PARAMETERS *p = arg;

		if (IOCPARM_LEN(cmd) != sizeof(*p) || p->hClient != CLIENT ||
		    find(fd, p->hDma) == NULL || find(fd, p->hMemory) == NULL)
			bad("GPU unmap parameters");
		M.nunmapdma++;
		p->status = status_now(nr);
		return (0);
	}
	case NV_ESC_RM_MAP_MEMORY: {
		nv_ioctl_nvos33_parameters_with_fd *p = arg;
		mobj *mem;

		if (IOCPARM_LEN(cmd) != sizeof(*p) || p->params.hClient !=
		    CLIENT || find(fd, p->params.hMemory) == NULL ||
		    p->fd < 0 || p->params.length == 0)
			bad("CPU map parameters");
		mem = find(fd, p->params.hMemory);
		M.nmapmem++;
		/* The RM refuses the mapping of the usermode page. */
		if (M.fail_usermode_map && mem->cls == CLS_USERMODE) {
			M.nunmapmem++;
			p->params.status = NV_ERR_INVALID_ARGUMENT;
			return (0);
		}
		/*
		 * The RM's rule: a CPU mapping of system memory belongs to
		 * the control device and one of video memory to the GPU's
		 * device node.  The RM maps the memory either way, and the
		 * OS layer then refuses to keep the mapping on any other
		 * file, so the RM undoes the map and answers
		 * NV_ERR_INVALID_ARGUMENT.
		 */
		if (is_sysmem(mem) != is_ctl_fd(p->fd)) {
			M.nunmapmem++;
			p->params.status = NV_ERR_INVALID_ARGUMENT;
			return (0);
		}
		/* The descriptor the mapping was made on: the test maps it
		 * too, as the GPU would. */
		if (M.nmaps < MAPS_MAX) {
			M.maps[M.nmaps].fd = p->fd;
			M.maps[M.nmaps].length = p->params.length;
			M.maps[M.nmaps].h = p->params.hMemory;
			M.nmaps++;
		}
		p->params.status = status_now(nr);
		p->params.pLinearAddress = NV_PTR_TO_NvP64((void *)(uintptr_t)
		    (COOKIE + M.nmapmem));
		return (0);
	}
	case NV_ESC_RM_UNMAP_MEMORY: {
		NVOS34_PARAMETERS *p = arg;

		if (IOCPARM_LEN(cmd) != sizeof(*p) || p->hClient != CLIENT ||
		    find(fd, p->hMemory) == NULL ||
		    (uintptr_t)NvP64_VALUE(p->pLinearAddress) <= COOKIE)
			bad("CPU unmap parameters");
		M.nunmapmem++;
		p->status = status_now(nr);
		return (0);
	}
	default:
		break;
	}
	return (k_ioctl(fd, cmd, arg));
}

static const nvrm_rm_sys mem_sys = { m_open, k_close, m_ioctl, k_sysctl,
    k_access };

/* The escapes a session descriptor may issue after its limit. */
static int
session_allows(int fd, unsigned long cmd)
{
	unsigned long cmds[16];
	ssize_t n;
	int i;

	n = cap_ioctls_get(fd, cmds, nitems(cmds));
	for (i = 0; i < n; i++)
		if (cmds[i] == cmd)
			return (1);
	return (0);
}

#define IOC_MAP_MEMORY_T	_IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_MAP_MEMORY, \
				    nv_ioctl_nvos33_parameters_with_fd)
#define IOC_MAP_DMA_T		_IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_MAP_MEMORY_DMA, \
				    NVOS46_PARAMETERS)
#define IOC_UNMAP_MEMORY_T	_IOWR(NV_IOCTL_MAGIC, NV_ESC_RM_UNMAP_MEMORY, \
				    NVOS34_PARAMETERS)
#define IOC_UNMAP_DMA_T		_IOWR(NV_IOCTL_MAGIC, \
				    NV_ESC_RM_UNMAP_MEMORY_DMA, NVOS47_PARAMETERS)

/* What every client keeps, with or without the CPU mapping opt-in. */
static const unsigned long base_escapes[] = {
	IOC_RM_ALLOC, IOC_RM_CONTROL, IOC_RM_FREE, IOC_MAP_DMA_T, IOC_UNMAP_DMA_T
};
#endif /* _SCRIPTED_MEM_H_ */
