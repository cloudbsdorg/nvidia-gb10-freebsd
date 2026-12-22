/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_rm_test_cases.h - the cases of managed_rm_test.  Included by
 * managed_rm_test.c, in order; not a file of its own.
 */

#define OPS	nvrm_rm_uvm_ops

/* A session with the node open, initialised and bound. */
static nvrm_buvm *
ready_session(void)
{
	char e[200];
	nvrm_buvm *s = NULL;

	CHECK_EQ(OPS.node_open(&s, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(OPS.initialize(s, 0, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(OPS.mm_bind(s, e, sizeof(e)), NVRM_OK);
	return (s);
}

static void
end_session(nvrm_buvm *s)
{
	(void)OPS.mm_unbind(s, 1, NULL, 0);
	(void)OPS.node_close(s, 1, NULL, 0);
}

/* The native request words are the module's, never the Linux numbers. */
static void
test_native_words(void)
{
	/* the module's encoding: IOC_VOID, the number in the low 16 bits;
	 * the initialisation family keeps group byte 0x30 */
	CHECK_EQ(NVRM_UVM_NATIVE(NVRM_UVM_REQ_INITIALIZE),
	    IOC_VOID | 0x3001);
	CHECK_EQ(NVRM_UVM_NATIVE(NVRM_UVM_REQ_REGISTER_GPU), IOC_VOID | 37);
	CHECK_EQ(NVRM_UVM_NATIVE(NVRM_UVM_REQ_MM_INITIALIZE), IOC_VOID | 75);
	CHECK_EQ(decode(NVRM_UVM_NATIVE(NVRM_UVM_REQ_INITIALIZE)),
	    NVRM_UVM_REQ_INITIALIZE);
	CHECK_EQ(decode(NVRM_UVM_NATIVE(NVRM_UVM_REQ_UNREGISTER_CHANNEL)),
	    NVRM_UVM_REQ_UNREGISTER_CHANNEL);
	CHECK_EQ(decode(0x1234), 0);
}

static void
test_node_open(void)
{
	nvrm_buvm *s = NULL;
	char e[200];

	script_reset();
	S.fail_open = ENOENT;
	CHECK_EQ(OPS.node_open(&s, e, sizeof(e)), NVRM_E_OPEN);
	CHECK(strstr(e, NVRM_UVM_PATH) != NULL);
	CHECK(strstr(e, strerror(ENOENT)) != NULL);
	CHECK(strstr(e, "load the nvidia-uvm") != NULL);
	S.fail_open = EACCES;
	CHECK_EQ(OPS.node_open(&s, e, sizeof(e)), NVRM_E_IO);
	CHECK(strstr(e, "permissions") != NULL);
	CHECK(s == NULL);
	fail_calloc_at(1);
	CHECK_EQ(OPS.node_open(&s, e, sizeof(e)), NVRM_E_NOMEM);
	fail_calloc_at(0);
	CHECK_EQ(open_count(), 0);
	CHECK_EQ(OPS.node_open(&s, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(open_count(), 1);
	CHECK_EQ(OPS.node_close(s, 1, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(open_count(), 0);
	script_done();
}

static void
test_initialize(void)
{
	nvrm_buvm *s = NULL;
	char e[200];

	script_reset();
	CHECK_EQ(OPS.node_open(&s, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(OPS.initialize(s, NVRM_UVM_INIT_DISABLE_HMM, e, sizeof(e)),
	    NVRM_OK);
	CHECK_EQ(S.last_cmd, NVRM_UVM_NATIVE(NVRM_UVM_REQ_INITIALIZE));
	CHECK_EQ(S.last_fd, FIRST_FD);
	CHECK_EQ(S.last.init.flags, NVRM_UVM_INIT_DISABLE_HMM);
	/* the system call fails: NVRM_E_IO with the errno, no status */
	S.fail_ioctl_nth = 1;
	S.fail_ioctl_errno = ENOTTY;
	CHECK_EQ(OPS.initialize(s, 0, e, sizeof(e)), NVRM_E_IO);
	CHECK(strstr(e, strerror(ENOTTY)) != NULL);
	CHECK(strstr(e, "UVM_INITIALIZE") != NULL);
	CHECK(strstr(e, "rmStatus") == NULL);
	/* the module refuses: NVRM_E_RM with the status, no errno */
	S.fail_ioctl_nth = 1;
	S.fail_ioctl_errno = 0;
	S.fail_status = NVRM_UVM_ERR_IN_USE;
	CHECK_EQ(OPS.initialize(s, 0, e, sizeof(e)), NVRM_E_RM);
	CHECK(strstr(e, "rmStatus 0x17") != NULL);
	CHECK(strstr(e, "UVM_INITIALIZE") != NULL);
	CHECK(strstr(e, strerror(ENOTTY)) == NULL);
	(void)OPS.node_close(s, 1, e, sizeof(e));
	script_done();
}

static void
test_mm_bind(void)
{
	nvrm_buvm *s = NULL;
	char e[200];

	script_reset();
	CHECK_EQ(OPS.node_open(&s, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(OPS.initialize(s, 0, e, sizeof(e)), NVRM_OK);
	/* the secondary descriptor cannot be opened */
	S.fail_open = EMFILE;		/* a refusal is not a missing node */
	CHECK_EQ(OPS.mm_bind(s, e, sizeof(e)), NVRM_E_IO);
	S.fail_open = EACCES;
	CHECK_EQ(OPS.mm_bind(s, e, sizeof(e)), NVRM_E_IO);
	CHECK_EQ(open_count(), 1);
	/* it opens, and the module refuses the binding: it is closed again */
	S.fail_ioctl_nth = 1;
	S.fail_status = NVRM_UVM_ERR_INVALID_ARGUMENT;
	CHECK_EQ(OPS.mm_bind(s, e, sizeof(e)), NVRM_E_RM);
	CHECK_EQ(open_count(), 1);
	S.fail_ioctl_nth = 1;
	S.fail_ioctl_errno = EBADF;
	CHECK_EQ(OPS.mm_bind(s, e, sizeof(e)), NVRM_E_IO);
	CHECK_EQ(open_count(), 1);
	CHECK_EQ(OPS.mm_bind(s, e, sizeof(e)), NVRM_OK);
	/* the request is on the secondary descriptor and names the primary */
	CHECK_EQ(S.last_cmd, NVRM_UVM_NATIVE(NVRM_UVM_REQ_MM_INITIALIZE));
	CHECK_EQ(S.last_fd, FIRST_FD + 1);
	CHECK_EQ(S.last.mm.uvmFd, FIRST_FD);
	CHECK_EQ(open_count(), 2);
	CHECK_EQ(OPS.mm_unbind(s, 1, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(open_count(), 1);
	/* twice: nothing more to close */
	CHECK_EQ(OPS.mm_unbind(s, 1, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(open_count(), 1);
	CHECK_EQ(OPS.node_close(s, 1, e, sizeof(e)), NVRM_OK);
	script_done();
}

static void
test_gpu_uuid(void)
{
	uint8_t u[16];
	char e[200];
	unsigned i;

	script_reset();
	CHECK_EQ(OPS.gpu_uuid(&bc, u, e, sizeof(e)), NVRM_OK);
	for (i = 0; i < 16; i++)
		CHECK_EQ(u[i], i + 1);
	/* the subdevice made for the asking is freed */
	CHECK_EQ(R.frees, 1);
	CHECK_EQ(R.freed, H_SUBDEV);
	R.gid = "GPU-0A0B0C0D-0E0F-1011-1213-141516171819";
	CHECK_EQ(OPS.gpu_uuid(&bc, u, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(u[0], 0x0a);
	CHECK_EQ(u[15], 0x19);
	script_done();
}

static void
test_gpu_uuid_refusals(void)
{
	static const char *const bad[] = {
		"",
		"GPU-01020304-0506-0708-090a-0b0c0d0e0f1",	/* short */
		"GPU-01020304-0506-0708-090a-0b0c0d0e0f100",	/* long */
		"XXX-01020304-0506-0708-090a-0b0c0d0e0f10",	/* prefix */
		"GPU-01020304x0506-0708-090a-0b0c0d0e0f10",	/* dash */
		"GPU-0102030g-0506-0708-090a-0b0c0d0e0f10",	/* not hex */
		"GPU-01020304-0506-0708-090a-0b0c0d0e0f1g",	/* not hex */
	};
	uint8_t u[16];
	char e[200];
	unsigned i;

	script_reset();
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		R.gid = bad[i];
		CHECK_EQ(OPS.gpu_uuid(&bc, u, e, sizeof(e)), NVRM_E_RM);
		CHECK(strstr(e, "not a UUID") != NULL);
	}
	CHECK_EQ(R.frees, i);		/* freed whatever the answer was */
	R.gid = "GPU-01020304-0506-0708-090a-0b0c0d0e0f10";
	R.alloc_status = NV_ERR_GENERIC;
	CHECK_EQ(OPS.gpu_uuid(&bc, u, e, sizeof(e)), NVRM_E_RM);
	CHECK(strstr(e, "subdevice") != NULL);
	R.alloc_status = NV_OK;
	R.fail_ioctl = 1;
	CHECK_EQ(OPS.gpu_uuid(&bc, u, e, sizeof(e)), NVRM_E_IO);
	R.control_status = NV_ERR_GENERIC;
	CHECK_EQ(OPS.gpu_uuid(&bc, u, e, sizeof(e)), NVRM_E_RM);
	CHECK(strstr(e, "GID") != NULL);
	/* a subdevice that cannot be freed is not success, and does not hide
	 * the first error */
	R.control_status = NV_OK;
	R.free_status = NV_ERR_GENERIC;
	CHECK_EQ(OPS.gpu_uuid(&bc, u, e, sizeof(e)), NVRM_E_RM);
	CHECK(strstr(e, "free of the subdevice") != NULL);
	R.control_status = NV_ERR_GENERIC;
	CHECK_EQ(OPS.gpu_uuid(&bc, u, e, sizeof(e)), NVRM_E_RM);
	CHECK(strstr(e, "GID") != NULL);
	script_done();
}

/* The parameters the module reads: the RM's own descriptor and client. */
static void
test_registrations(void)
{
	nvrm_uvm_chan ch = { .b = &chn, .base = 0x10000, .length = 0x3000 };
	nvrm_buvm *s;
	char e[200];

	script_reset();
	s = ready_session();
	CHECK_EQ(OPS.gpu_register(s, &gpu, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(S.last_cmd, NVRM_UVM_NATIVE(NVRM_UVM_REQ_REGISTER_GPU));
	CHECK_EQ(S.last_fd, FIRST_FD);
	CHECK(memcmp(S.last.gpu.gpu_uuid, gpu.uuid, 16) == 0);
	CHECK_EQ(S.last.gpu.rmCtrlFd, RM_FD);
	CHECK_EQ(S.last.gpu.hClient, H_CLIENT);
	CHECK_EQ(S.last.gpu.hSmcPartRef, 0);
	CHECK_EQ(OPS.vaspace_register(s, &gpu, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(S.last_cmd,
	    NVRM_UVM_NATIVE(NVRM_UVM_REQ_REGISTER_GPU_VASPACE));
	CHECK_EQ(S.last.vas.rmCtrlFd, RM_FD);
	CHECK_EQ(S.last.vas.hClient, H_CLIENT);
	CHECK_EQ(S.last.vas.hVaSpace, H_VASPACE);
	CHECK_EQ(OPS.chan_register(s, &gpu, &ch, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(S.last_cmd,
	    NVRM_UVM_NATIVE(NVRM_UVM_REQ_REGISTER_CHANNEL));
	CHECK_EQ(S.last.chan.hChannel, H_CHANNEL);
	CHECK_EQ(S.last.chan.hClient, H_CLIENT);
	CHECK_EQ(S.last.chan.rmCtrlFd, RM_FD);
	CHECK_EQ(S.last.chan.base, 0x10000);
	CHECK_EQ(S.last.chan.length, 0x3000);
	CHECK_EQ(OPS.chan_unregister(s, &gpu, &ch, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(S.last_cmd,
	    NVRM_UVM_NATIVE(NVRM_UVM_REQ_UNREGISTER_CHANNEL));
	CHECK_EQ(S.last.unchan.hClient, H_CLIENT);
	CHECK_EQ(S.last.unchan.hChannel, H_CHANNEL);
	CHECK_EQ(OPS.vaspace_unregister(s, &gpu, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(S.last_cmd,
	    NVRM_UVM_NATIVE(NVRM_UVM_REQ_UNREGISTER_GPU_VASPACE));
	CHECK(memcmp(S.last.uuid.gpu_uuid, gpu.uuid, 16) == 0);
	CHECK_EQ(OPS.gpu_unregister(s, &gpu, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(S.last_cmd, NVRM_UVM_NATIVE(NVRM_UVM_REQ_UNREGISTER_GPU));
	end_session(s);
	CHECK_EQ(open_count(), 0);
	script_done();
}

/* Each request: the system call failing and the module refusing, apart. */
static void
test_registration_failures(void)
{
	nvrm_uvm_chan ch = { .b = &chn, .base = 0x10000, .length = 0x3000 };
	nvrm_buvm *s;
	char e[200];
	int k;

#define BOTH(call)							\
	for (k = 0; k < 2; k++) {					\
		S.fail_ioctl_nth = 1;					\
		S.fail_ioctl_errno = k == 0 ? EPERM : 0;		\
		S.fail_status = NVRM_UVM_ERR_INVALID_ARGUMENT;		\
		CHECK_EQ(call, k == 0 ? NVRM_E_IO : NVRM_E_RM);		\
		CHECK(strstr(e, "rmStatus") == NULL ? k == 0 : k == 1);	\
	}
	script_reset();
	s = ready_session();
	BOTH(OPS.gpu_register(s, &gpu, e, sizeof(e)));
	BOTH(OPS.vaspace_register(s, &gpu, e, sizeof(e)));
	BOTH(OPS.chan_register(s, &gpu, &ch, e, sizeof(e)));
	BOTH(OPS.chan_unregister(s, &gpu, &ch, e, sizeof(e)));
	BOTH(OPS.vaspace_unregister(s, &gpu, e, sizeof(e)));
	BOTH(OPS.gpu_unregister(s, &gpu, e, sizeof(e)));
	end_session(s);
	script_done();
}

static void
test_range_map(void)
{
	nvrm_buvm *s;
	uint64_t got = 0, addr = 0x40000000ULL;
	char e[200];
	size_t page = (size_t)getpagesize();
	void *occ;

	script_reset();
	s = ready_session();
	CHECK_EQ(OPS.range_map(s, addr, 2 * page, &got, e, sizeof(e)),
	    NVRM_OK);
	/* the primary descriptor, the address as the offset, fixed and never
	 * replacing a mapping, shared with the module's pager */
	CHECK_EQ(got, addr);
	CHECK_EQ(S.mmap_fd, FIRST_FD);
	CHECK_EQ((uint64_t)S.mmap_off, addr);
	CHECK_EQ((uint64_t)(uintptr_t)S.mmap_addr, addr);
	CHECK_EQ(S.mmap_len, 2 * page);
	CHECK((S.mmap_flags & (MAP_FIXED | MAP_EXCL | MAP_SHARED)) ==
	    (MAP_FIXED | MAP_EXCL | MAP_SHARED));
	CHECK_EQ(S.mmap_prot, PROT_READ | PROT_WRITE);
	/* the range is taken: the real kernel refuses, NVRM_E_BUSY */
	S.fail_mmap = 0;
	occ = mmap((void *)(uintptr_t)(addr + 8 * page), page,
	    PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE | MAP_FIXED |
	    MAP_EXCL, -1, 0);
	CHECK(occ != MAP_FAILED);
	CHECK_EQ(OPS.range_map(s, addr + 8 * page, page, &got, e,
	    sizeof(e)), NVRM_E_BUSY);
	(void)munmap(occ, page);
	CHECK_EQ(OPS.range_unmap(s, addr, 2 * page, e, sizeof(e)), NVRM_OK);
	end_session(s);
	script_done();
}

static void
test_range_map_failures(void)
{
	nvrm_buvm *s;
	uint64_t got = 0, addr = 0x40000000ULL;
	char e[200];
	size_t page = (size_t)getpagesize();

	script_reset();
	s = ready_session();
	S.fail_mmap = ENOMEM;
	CHECK_EQ(OPS.range_map(s, addr, page, &got, e, sizeof(e)),
	    NVRM_E_BUSY);
	S.fail_mmap = EEXIST;
	CHECK_EQ(OPS.range_map(s, addr, page, &got, e, sizeof(e)),
	    NVRM_E_BUSY);
	S.fail_mmap = EADDRINUSE;		/* the module's address-in-use */
	CHECK_EQ(OPS.range_map(s, addr, page, &got, e, sizeof(e)),
	    NVRM_E_BUSY);
	S.fail_mmap = EINVAL;
	CHECK_EQ(OPS.range_map(s, addr, page, &got, e, sizeof(e)),
	    NVRM_E_IO);
	CHECK(strstr(e, strerror(EINVAL)) != NULL);
	S.fail_mmap = 0;
	/* an address that is not a file offset */
	CHECK_EQ(OPS.range_map(s, (uint64_t)INT64_MAX + 1, page, &got, e,
	    sizeof(e)), NVRM_E_RANGE);
	S.fail_munmap = EINVAL;
	CHECK_EQ(OPS.range_unmap(s, addr, page, e, sizeof(e)), NVRM_E_IO);
	CHECK(strstr(e, "munmap") != NULL);
	end_session(s);
	script_done();
}

static void
test_close_descriptors(void)
{
	nvrm_buvm *s;
	char e[200];

	script_reset();
	s = ready_session();
	CHECK_EQ(open_count(), 2);
	/* a fork child closes its own copies, nothing else */
	CHECK_EQ(OPS.mm_unbind(s, 0, NULL, 0), NVRM_OK);
	CHECK_EQ(OPS.node_close(s, 0, NULL, 0), NVRM_OK);
	CHECK_EQ(open_count(), 0);
	CHECK_EQ(S.closes, 2);
	CHECK_EQ(S.nioctl, 1 + 1);	/* the initialisation and the binding */
	/* a close(2) that fails is told with its errno, and the descriptor is
	 * released all the same: it is not closed twice */
	s = ready_session();
	S.fail_close_errno = EIO;
	CHECK_EQ(OPS.mm_unbind(s, 1, e, sizeof(e)), NVRM_E_IO);
	CHECK(strstr(e, strerror(EIO)) != NULL);
	CHECK(strstr(e, "close(2)") != NULL);
	CHECK_EQ(open_count(), 1);
	CHECK_EQ(OPS.mm_unbind(s, 1, e, sizeof(e)), NVRM_OK);
	S.fail_close_errno = EBADF;
	CHECK_EQ(OPS.node_close(s, 1, e, sizeof(e)), NVRM_E_IO);
	CHECK(strstr(e, strerror(EBADF)) != NULL);
	CHECK_EQ(open_count(), 0);
	script_done();
}

/* The real system calls: the node of a host without the module is missing;
 * a host with it opens and closes it.  Either way the table is the real one. */
static void
test_real_sys(void)
{
	nvrm_buvm *s = NULL;
	char e[200];
	int rc;

	nvrm_uvm_set_sys(NULL);
	rc = OPS.node_open(&s, e, sizeof(e));
	CHECK(rc == NVRM_OK || rc == NVRM_E_OPEN);
	if (rc == NVRM_OK)
		(void)OPS.node_close(s, 1, e, sizeof(e));
	else
		CHECK(strstr(e, NVRM_UVM_PATH) != NULL);
	/* the other entries on a descriptor that is not one */
	CHECK(nvrm_uvm_real_sys.ioctl(-1, NVRM_UVM_NATIVE(NVRM_UVM_REQ_INITIALIZE),
	    NULL) != 0);
	CHECK(nvrm_uvm_real_sys.close(-1) != 0);
	script_done();
}
