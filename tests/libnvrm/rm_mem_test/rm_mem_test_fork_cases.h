/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * rm_mem_test_fork_cases.h - 3 test cases: fork_child, chan_create, chan_params of rm_mem_test.  Included by rm_mem_test.c, in order; not a file of its own.
 */

/* A forked child shares the descriptor, and with it the RM client: every
 * call that would act on it is refused; releases stay local to the child. */
static void
test_fork_child(void)
{
	nvrm_client *cl, *cl2;
	NVOS00_PARAMETERS parent_free;
	nvrm_mem *m, *m2, *x;
	nvrm_va_params vp = { 0, 0, 1 * MiB, 0, 0 };
	nvrm_mem_params mp = { 0, NVRM_MEM_SYSMEM, 0, 0, 4096, 0, 0 };
	nvrm_gpu_map_params gp;
	static char pages[65536] __attribute__((aligned(65536)));
	uint64_t va, va2;
	int fd, frees, opens, parent_fd, munmaps;
	void *p;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	va = reserve(cl, 2 * MiB, 0);
	CHECK_EQ(alloc(cl, NVRM_MEM_SYSMEM, 64 * KiB, 0, &m), NVRM_OK);
	CHECK_EQ(map_gpu(m, va, 0), NVRM_OK);
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &p), NVRM_OK);
	/* Leave a second client's memory and reservation for the close loops. */
	cl2 = client(0);
	parent_fd = M.session_fd;
	(void)reserve(cl2, 2 * MiB, 0);
	CHECK_EQ(alloc(cl2, NVRM_MEM_SYSMEM, 64 * KiB, 0, &m2), NVRM_OK);
	frees = M.nmine_free;
	opens = M.open_calls;
	nvrm_getpid_hook = other_pid;
	CHECK_EQ(nvrm_va_reserve(cl, &vp, &va2), NVRM_E_DENIED);
	HAS(cl, "fork() child");
	CHECK_EQ(nvrm_mem_alloc(cl, &mp, &x), NVRM_E_DENIED);
	CHECK_EQ(nvrm_mem_register_user(cl, pages, 65536, &x), NVRM_E_DENIED);
	gp = (nvrm_gpu_map_params){ 0, 0, va + 1 * MiB, 0, 0 };
	CHECK_EQ(nvrm_mem_map_gpu(m, &gp), NVRM_E_DENIED);
	CHECK_EQ(nvrm_mem_export_fd(m, &fd), NVRM_E_DENIED);
	CHECK_EQ(nvrm_mem_import_fd(cl, 0, &x), NVRM_E_DENIED);
	munmaps = M.nmunmap;
	CHECK_EQ(nvrm_mem_unmap_cpu(m), NVRM_OK);
	CHECK_EQ(M.nmunmap, munmaps + 1); /* the child's own mapping is removed */
	CHECK_EQ(M.nunmapmem, 0);	/* but the parent's RM mapping is not */
	CHECK_EQ(nvrm_mem_map_cpu(m, NVRM_CPU_READ, &p), NVRM_E_DENIED);
	CHECK_EQ(nvrm_mem_unmap_gpu(m, va), NVRM_OK);
	nvrm_mem_free(m);
	CHECK_EQ(nvrm_va_release(cl, va), NVRM_OK);
	CHECK_EQ(failed(cl), 0);
	CHECK_EQ(M.nmine_free, frees);	/* the child freed nothing */
	CHECK_EQ(M.nunmapdma, 0);
	CHECK_EQ(M.nunmapmem, 0);
	/* The core refuses every create/act call before desc_open: the child
	 * makes no descriptor open, whether from a spare or directly. */
	CHECK_EQ(M.open_calls, opens);
	/* Closing another child client releases its records without an RM free. */
	nvrm_client_close(cl2);
	CHECK_EQ(M.nmine_free, frees);
	CHECK_EQ(M.nunmapdma, 0);
	CHECK_EQ(M.nunmapmem, 0);
	/* This in-process simulation must also close the second RM session as
	 * its parent; a real fork parent still has its own client core. */
	nvrm_getpid_hook = NULL;
	/* The second session's client must still be there: the child close
	 * freed none of it, so the hand free below frees it and not nothing. */
	CHECK(live_in_session(parent_fd) > 0);
	memset(&parent_free, 0, sizeof(parent_free));
	parent_free.hObjectOld = CLIENT;
	CHECK_EQ(m_ioctl(parent_fd, IOC_RM_FREE, &parent_free), 0);
	CHECK_EQ(live_in_session(parent_fd), 0);
	nvrm_client_close(cl);
	down("fork child");
}

/* ---- the channel backend ------------------------------------------------- */

/* The GPFIFO control words of the channel, in the userd page, and the
 * doorbell, in the usermode page. */
#define GP_GET_OFF	0x88
#define GP_PUT_OFF	0x8c
#define DOORBELL_OFF	0x90

/* The descriptor a CPU mapping was made on: the test maps it too, as the
 * GPU would. */
static int
map_fd(NvHandle h)
{
	int i;

	for (i = 0; i < M.nmaps; i++)
		if (M.maps[i].h == h)
			return (M.maps[i].fd);
	return (-1);
}

/* The test's own mapping of a page the model was given. */
static void *
map_page(NvHandle h, size_t len)
{
	int fd = map_fd(h);
	void *p;

	if (fd < 0) {
		bad("no descriptor was given for the mapping");
		return (NULL);
	}
	p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (p == MAP_FAILED) {
		bad("cannot map the page the model was given");
		return (NULL);
	}
	return (p);
}

/* The work submit token the RM issues: the RM writes it into the channel's
 * error notifier, in the notification slot the RM names
 * NV_CHANNELGPFIFO_NOTIFICATION_TYPE_WORK_SUBMIT_TOKEN, and the client
 * reads it from there before every kickoff.  The token the RM returned when
 * the channel was made is the first one only. */
static void
set_token(void *notif, uint32_t token)
{
	volatile NvNotification *n = notif;

	n[NV_CHANNELGPFIFO_NOTIFICATION_TYPE_WORK_SUBMIT_TOKEN].info32 =
	    (NvV32)token;
}

/* The handle of the ring: the client's memory object of the ring's size. */
static NvHandle
ring_handle(int fd, uint64_t bytes)
{
	int i;

	for (i = 0; i < M.n; i++)
		if (M.o[i].fd == fd && M.o[i].live &&
		    M.o[i].cls == NV01_MEMORY_SYSTEM && M.o[i].size == bytes)
			return (M.o[i].h);
	return (0);
}

/* The objects of a class the model made. */
static int
count_class(uint32_t cls)
{
	int i, n = 0;

	for (i = 0; i < M.n; i++)
		if (M.o[i].cls == cls)
			n++;
	return (n);
}

/* The parameters of a channel with the compute engine. */
static const nvrm_chan_params p_compute = { 0, NVRM_ENG_COMPUTE, 0, 0 };

/* A channel with one engine: the compute engine. */
static nvrm_chan *
make_chan(nvrm_client *cl, uint32_t engines)
{
	nvrm_chan_params p = { 0, engines, 0, 0 };
	nvrm_chan *ch = NULL;

	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	return (ch);
}

static void
test_chan_create(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_info info = { 0 };
	int fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	/* the channel's own pages (userd, error notifier) ask the RM for the
	 * pitch layout and no compression: what the backend sends is the
	 * defaults, not what the stack held */
	CHECK(M.npage_attr >= 2);
	for (unsigned i = 0; i < 2 && i < M.npage_attr; i++) {
		CHECK_EQ(DRF_VAL(OS32, _ATTR, _FORMAT, M.page_attr[i]),
		    NVOS32_ATTR_FORMAT_PITCH);
		CHECK_EQ(DRF_VAL(OS32, _ATTR, _COMPR, M.page_attr[i]),
		    NVOS32_ATTR_COMPR_NONE);
	}
	/* the group names the graphics engine of the runlist */
	CHECK_EQ(M.tsg_engine, NV2080_ENGINE_TYPE_GRAPHICS);
	/* the classes bound: the channel and the compute engine */
	CHECK_EQ(M.chan_cls, CLS_GPFIFO_B);
	CHECK_EQ(M.eng_cls[1], CLS_COMPUTE_B);
	CHECK_EQ(M.chan_entries, NVRM_CHAN_ENTRIES_DEFAULT);
	/* the group was enabled */
	CHECK_EQ(M.sched_enable, NV_TRUE);
	/* the information reports exactly the granted classes */
	CHECK_EQ(nvrm_chan_info_get(ch, &info), NVRM_OK);
	CHECK_EQ(info.engines, NVRM_ENG_COMPUTE);
	CHECK_EQ(info.runlist, NVRM_RUNLIST_GRAPHICS);
	CHECK_EQ(info.entries, NVRM_CHAN_ENTRIES_DEFAULT);
	CHECK_EQ(info.cls_gpfifo, CLS_GPFIFO_B);
	CHECK_EQ(info.subch_class[0], 0);
	CHECK_EQ(info.subch_class[1], CLS_COMPUTE_B);
	CHECK_EQ(info.subch_class[2], 0);
	CHECK_EQ(info.subch_class[3], 0);
	CHECK_EQ(info.subch_class[4], 0);
	/* the backend adds no escape to the session */
	CHECK(session_allows(fd, IOC_MAP_MEMORY_T));
	CHECK(session_allows(fd, IOC_UNMAP_MEMORY_T));
	nvrm_chan_destroy(ch);
	/* the client keeps its own objects: the device, the VA space, the
	 * subdevice and the usermode object */
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan create");
}

/*
 * The RM's answer to a channel allocation with these parameters: the
 * request is made as the library would make it, with the parameters the
 * caller wants the RM to judge.
 */
static NvU32
chan_alloc_refused(int fd, const NV_CHANNEL_ALLOC_PARAMS *a)
{
	NVOS21_PARAMETERS p;

	memset(&p, 0, sizeof(p));
	p.hRoot = CLIENT;
	p.hObjectParent = M.tsg_h;
	p.hObjectNew = 0xd1a0ffff;
	p.hClass = M.chan_cls;
	p.pAllocParms = NV_PTR_TO_NvP64(a);
	p.paramsSize = sizeof(*a);
	(void)m_ioctl(fd, NV_ESC_RM_ALLOC, &p);
	return (p.status);
}

/*
 * The parameters the RM is given for a channel: the ones the RM's own rules
 * ask for, and the refusal of the ones they refuse.  The old parameters (a
 * channel that names a VA space) are what a live driver refused with
 * NV_ERR_INVALID_ARGUMENT.
 */
static void
test_chan_params(void)
{
	NV_CHANNEL_ALLOC_PARAMS a;
	nvrm_chan_params pc = { 0, NVRM_ENG_COPY, 0, 0 };
	nvrm_chan_alloc al = { 0 };
	nvrm_client *cl;
	nvrm_chan *ch, *ch2 = NULL;
	int fd, live_before;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	/* a client that submitted no channel allocation is told so: the
	 * answer is not the same as "the RM was given zeros" */
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_E_NOENT);
	CHECK(strstr(nvrm_client_errmsg(cl), "submitted no channel allocation")
	    != NULL);
	/* the structure is left as the caller had it */
	CHECK_EQ(al.size, 0);
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	CHECK(ch != NULL);
	live_before = live_in_session(fd);
	/* the parameters the library sent */
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_OK);
	CHECK_EQ(al.h_vaspace, 0);
	CHECK(al.gp_fifo_offset != 0);	/* the GPU address of the ring */
	CHECK_EQ(al.gp_fifo_entries, NVRM_CHAN_ENTRIES_DEFAULT);
	CHECK_EQ(al.h_userd_memory[0], M.chan_userd);
	CHECK_EQ(al.h_object_error, M.chan_notif);
	CHECK_EQ(al.engine_type, NV2080_ENGINE_TYPE_GRAPHICS);
	CHECK_EQ(al.flags, 0);
	CHECK_EQ(al.h_context_share, 0);
	CHECK_EQ(al.userd_offset[0], 0);
	CHECK_EQ(al.size, sizeof(al));

	/* the RM refuses a channel that names a VA space */
	memset(&a, 0, sizeof(a));
	a.hObjectError = M.chan_notif;
	a.gpFifoEntries = NVRM_CHAN_ENTRIES_DEFAULT;
	a.hVASpace = S[sess_index(fd)].vaspace;
	a.hUserdMemory[0] = M.chan_userd;
	a.engineType = NV2080_ENGINE_TYPE_GRAPHICS;
	CHECK_EQ(chan_alloc_refused(fd, &a), NV_ERR_INVALID_ARGUMENT);

	/* the RM refuses a channel whose engine is not the engine of its
	 * group */
	memset(&a, 0, sizeof(a));
	a.hObjectError = M.chan_notif;
	a.gpFifoEntries = NVRM_CHAN_ENTRIES_DEFAULT;
	a.hUserdMemory[0] = M.chan_userd;
	a.engineType = NV2080_ENGINE_TYPE_COPY0;
	CHECK_EQ(chan_alloc_refused(fd, &a), NV_ERR_INVALID_ARGUMENT);

	/* The RM refuses an allocation the library made: the parameters the
	 * RM was given are still reported, so the boot log says what the RM
	 * saw (a regression that records them only after the RM took them
	 * would lose exactly this). */
	M.refuse_chan = 1;
	CHECK(nvrm_chan_create(cl, &pc, &ch2) != NVRM_OK);
	CHECK(ch2 == NULL);
	M.refuse_chan = 0;
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_OK);
	CHECK_EQ(al.engine_type, NV2080_ENGINE_TYPE_COPY0);
	CHECK_EQ(al.h_vaspace, 0);
	CHECK_EQ(al.gp_fifo_entries, NVRM_CHAN_ENTRIES_DEFAULT);

	/* A create that fails before the allocation reaches the RM submits
	 * nothing: the parameters of the last request the RM did get are
	 * still the ones reported. */
	M.fail_cls = CLS_GROUP;
	ch2 = NULL;
	CHECK(nvrm_chan_create(cl, &p_compute, &ch2) != NVRM_OK);
	CHECK(ch2 == NULL);
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_OK);
	CHECK_EQ(al.engine_type, NV2080_ENGINE_TYPE_COPY0);

	/* the refused allocations left the channel alone */
	CHECK_EQ(live_in_session(fd), live_before);
	nvrm_chan_destroy(ch);
	/* the client keeps its own objects: the device, the VA space, the
	 * subdevice and the usermode object */
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);

	/* A client whose first create fails before the allocation submits
	 * nothing: the getter says so, and it does not answer with a zeroed
	 * structure that reads like "the RM was given zeros". */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	M.fail_cls = CLS_GROUP;
	ch = NULL;
	CHECK(nvrm_chan_create(cl, &p_compute, &ch) != NVRM_OK);
	CHECK(ch == NULL);
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_E_NOENT);
	nvrm_client_close(cl);
	down("chan params");
}
