/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * scripted_mem_sess.h - the helpers and the main function of scripted_mem.  Included by scripted_mem.h, in order; not a file of its own.
 */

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
	NvU32		va_big, va_comp;	/* the big page size and the compression page size it reports (0: 64 KiB, 128 KiB) */
	int		va_caps_fail;	/* the VA caps control fails */
	int		nva_caps;	/* the VA caps were asked */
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
	uint64_t	arch, impl;	/* what the RM reports the device is */
	unsigned	narch;	/* how often it was asked */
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
	M.classes[73] = CLS_USERMODE;	/* the library asks for the usermode class of the device's own list */
	M.nclasses = 126;
	M.arch = NV2080_CTRL_MC_ARCH_INFO_ARCHITECTURE_GB200;
	M.impl = NV2080_CTRL_MC_ARCH_INFO_IMPLEMENTATION_GB206;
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

/* A device node was opened on this number: a control descriptor that had it
 * was closed. */
static void
forget_ctl_fd(int fd)
{
	int i;

	/* Time: O(the control descriptors opened).  Space: O(1). */
	for (i = 0; i < M.nctl_fds; i++)
		if (M.ctl_fds[i] == fd)
			M.ctl_fds[i] = -1;
}
