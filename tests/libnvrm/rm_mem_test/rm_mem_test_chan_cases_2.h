/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * rm_mem_test_chan_cases_2.h - the test cases chan_alloc_fail, chan_ctl_fail, chan_map_fail, ... of rm_mem_test.  Included by rm_mem_test.c, in order; not a file of its own.
 */

static void
test_chan_alloc_fail(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	int before, fd, n, total;

	up();
	/* one create: count the allocations it makes */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	before = live_in_session(fd);
	n = sess_nalloc(fd);
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	total = sess_nalloc(fd) - n;
	/* the core's VA reservation and its ring, then the subdevice, the
	 * usermode, two pages, the group, the channel and the engine */
	CHECK_EQ(total, 9);
	nvrm_chan_destroy(ch);
	/* the client keeps its own objects: the subdevice and the usermode
	 * object */
	CHECK_EQ(live_in_session(fd), before + 2);
	nvrm_client_close(cl);

	/* every allocation of a create can fail: the create is refused and
	 * nothing is left behind */
	/* Time: O(the allocations of a create).  Space: O(1). */
	for (n = 1; n <= total; n++) {
		cl = client(NVRM_OPEN_ALLOW_MAP);
		fd = M.session_fd;
		before = live_in_session(fd);
		M.fail_alloc_n = sess_nalloc(fd) + n;
		CHECK(nvrm_chan_create(cl, &p, &ch) != NVRM_OK);
		CHECK(ch == NULL);
		CHECK_EQ(live_in_session(fd), before);
		M.fail_alloc_n = 0;
		nvrm_client_close(cl);
	}
	down("chan alloc fail");
}

static void
test_chan_ctl_fail(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	int fd;

	up();
	/* the controls of a create: the class list, the architecture, the work
	 * submit token and the schedule */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	M.fail_ctl_n = sess_nctl(fd) + 2;	/* the architecture */
	CHECK(nvrm_chan_create(cl, &p, &ch) != NVRM_OK);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "MC_GET_ARCH_INFO") != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	nvrm_client_close(cl);

	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	M.fail_ctl_n = sess_nctl(fd) + 3;	/* the token */
	CHECK(nvrm_chan_create(cl, &p, &ch) != NVRM_OK);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "WORK_SUBMIT_TOKEN") != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	nvrm_client_close(cl);

	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	M.fail_ctl_n = sess_nctl(fd) + 4;	/* the schedule */
	CHECK(nvrm_chan_create(cl, &p, &ch) != NVRM_OK);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "GPFIFO_SCHEDULE") != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	nvrm_client_close(cl);

	/* the class list itself fails */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	M.fail_ctl_n = sess_nctl(fd) + 1;
	CHECK(nvrm_chan_create(cl, &p, &ch) != NVRM_OK);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "GET_CLASSLIST") != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	nvrm_client_close(cl);
	down("chan control fail");
}

/* A create whose descriptor cannot be opened: the create is refused,
 * nothing is left behind, and the message says what failed.  n is the
 * control device the backend opens (0 = the first one).  The channel's
 * pages are in system memory, so their mappings are made on the control
 * device. */
/* The kinds of descriptor the channel backend opens: the control device
 * (a system-memory mapping) and the GPU's own device node (the doorbell
 * page, which is in the GPU's BAR). */
#define DESC_CTL	0
#define DESC_GPU	1

/* A create whose descriptor cannot be opened: the create is refused and
 * nothing is left behind.  n counts the opens of the kind (0 is every one
 * of them), dev is the kind of descriptor, what is the name of the object
 * the failure has to name. */
static void
chan_open_fails(int n, int dev, const char *what, const char *text)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	int fd;

	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	if (dev == DESC_GPU) {
		if (n == 0)
			M.fail_map_open = 1;
		else
			M.fail_map_open_n = M.map_opens + n;
	} else if (n == 0)
		M.fail_ctl_open = 1;
	else
		M.fail_ctl_open_n = M.ctl_opens + n;
	CHECK(nvrm_chan_create(cl, &p, &ch) != NVRM_OK);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), text) != NULL);
	/* the failure names the object it was doing */
	CHECK(strstr(nvrm_client_errmsg(cl), what) != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	M.fail_ctl_open = 0;
	M.fail_ctl_open_n = 0;
	M.fail_map_open = 0;
	M.fail_map_open_n = 0;
	nvrm_client_close(cl);
}

/* A create whose mapping fails: the create is refused and nothing is left
 * behind.  n counts the descriptors of the kind, dev is the kind, what is
 * the name of the object the failure has to name. */
static void
chan_mmap_fails(int n, int dev, const char *what, const char *text)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	int fd;

	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	if (dev == DESC_GPU)
		M.map_dev_null_n = M.map_opens + n;
	else
		M.ctl_dev_null_n = M.ctl_opens + n;
	CHECK(nvrm_chan_create(cl, &p, &ch) != NVRM_OK);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), text) != NULL);
	/* the failure names the object it was doing */
	CHECK(strstr(nvrm_client_errmsg(cl), what) != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	M.ctl_dev_null_n = 0;
	M.map_dev_null_n = 0;
	nvrm_client_close(cl);
}

static void
test_chan_map_fail(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	int fd;

	up();
	/* the RM refuses the CPU mapping: the create is refused */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	M.status_nr = NV_ESC_RM_MAP_MEMORY;
	M.status_val = NV_ERR_INVALID_ARGUMENT;
	CHECK(nvrm_chan_create(cl, &p, &ch) != NVRM_OK);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "NV_ESC_RM_MAP_MEMORY") != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	M.status_nr = -1;
	nvrm_client_close(cl);

	/* the RM refuses the mapping of the usermode page: the create is
	 * refused, and the failure names the object it was doing */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	M.fail_usermode_map = 1;
	CHECK(nvrm_chan_create(cl, &p, &ch) != NVRM_OK);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "NV_ESC_RM_MAP_MEMORY") != NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "map USERMODE") != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	M.fail_usermode_map = 0;
	nvrm_client_close(cl);

	/* the GPU's device node cannot be opened: the usermode page cannot
	 * be mapped */
	chan_open_fails(0, DESC_GPU, "map USERMODE",
	    "cannot open /dev/nvidia1");
	/* the control device cannot be opened: the userd page cannot be
	 * mapped */
	chan_open_fails(0, DESC_CTL, "map USERD",
	    "cannot open /dev/nvidiactl");
	/* the second control device the backend opens is the one of the
	 * notifier page */
	chan_open_fails(2, DESC_CTL, "map NOTIFIER",
	    "cannot open /dev/nvidiactl");
	/* the mmap of the usermode page fails */
	chan_mmap_fails(1, DESC_GPU, "map USERMODE",
	    "mmap of the device failed");
	/* the mmap of the userd page fails */
	chan_mmap_fails(1, DESC_CTL, "map USERD", "mmap of the device failed");
	/* the mmap of the notifier page fails */
	chan_mmap_fails(2, DESC_CTL, "map NOTIFIER",
	    "mmap of the device failed");
	down("chan map fail");
}

static void
test_chan_free_refused(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	int fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	/* the RM refuses the first free: the channel is held */
	M.status_nr = NV_ESC_RM_FREE;
	M.status_val = NV_ERR_INVALID_STATE;
	nvrm_chan_destroy(ch);
	CHECK_EQ(failed(cl), 1);
	/* the client close forgets the channel: the RM client takes what
	 * is left */
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan free refused");
}


static void
test_chan_free_failures(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	int fd, n;

	up();
	/* every free of a destroy can be refused: the channel is held and
	 * the client close forgets it */
	/* Time: O(the frees of a destroy).  Space: O(1). */
	for (n = 1; n <= 4; n++) {
		cl = client(NVRM_OPEN_ALLOW_MAP);
		fd = M.session_fd;
		ch = make_chan(cl, NVRM_ENG_COMPUTE);
		M.fail_free_n = sess_nfree(fd) + n;
		nvrm_chan_destroy(ch);
		CHECK_EQ(failed(cl), 1);
		M.fail_free_n = 0;
		nvrm_client_close(cl);
		CHECK_EQ(live_in_session(fd), 0);
	}
	/* the unmap of a page can be refused too */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	M.status_nr = NV_ESC_RM_UNMAP_MEMORY;
	M.status_val = NV_ERR_INVALID_STATE;
	nvrm_chan_destroy(ch);
	CHECK_EQ(failed(cl), 1);
	M.status_nr = -1;
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	/* the RM refuses the free of the userd page: the unmap before it
	 * succeeded, so the failure names the free and not the unmap */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	M.fail_free_h = M.chan_userd;
	M.status_val = NV_ERR_INVALID_STATE;
	nvrm_chan_destroy(ch);
	/* the message is read before the count: the count's call clears it */
	HAS(cl, "free USERD");
	CHECK(strstr(nvrm_client_errmsg(cl), "unmap USERD") == NULL);
	CHECK_EQ(failed(cl), 1);
	M.fail_free_h = 0;
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	/* and the same for the notifier page */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	M.fail_free_h = M.chan_notif;
	M.status_val = NV_ERR_INVALID_STATE;
	nvrm_chan_destroy(ch);
	HAS(cl, "free NOTIFIER");
	CHECK(strstr(nvrm_client_errmsg(cl), "unmap NOTIFIER") == NULL);
	CHECK_EQ(failed(cl), 1);
	M.fail_free_h = 0;
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan free failures");
}

static void
test_chan_no_memory(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	int before, n, rc, total;

	up();
	/* how many allocations a create makes */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	calloc_calls = 0;
	calloc_fail_at = 0;
	CHECK_EQ(nvrm_chan_create(cl, &p_compute, &ch), NVRM_OK);
	total = calloc_calls;
	nvrm_chan_destroy(ch);
	nvrm_client_close(cl);

	/* The record of the backend is the last allocation before it asks
	 * the class list: the first allocation that stops the create
	 * earlier is the one after it. */
	/* Time: O(the allocations of a create).  Space: O(1). */
	for (n = 1; n <= total; n++) {
		cl = client(NVRM_OPEN_ALLOW_MAP);
		calloc_calls = 0;
		calloc_fail_at = n;
		before = sess_nctl(M.session_fd);
		rc = nvrm_chan_create(cl, &p_compute, &ch);
		calloc_fail_at = 0;
		if (sess_nctl(M.session_fd) > before) {
			nvrm_client_close(cl);
			break;
		}
		CHECK_EQ(rc, NVRM_E_NOMEM);
		nvrm_client_close(cl);
	}
	CHECK(n <= total);

	/* the record of the backend fails: the create says no memory */
	cl = client(NVRM_OPEN_ALLOW_MAP);
	calloc_calls = 0;
	calloc_fail_at = n - 1;
	CHECK_EQ(nvrm_chan_create(cl, &p_compute, &ch), NVRM_E_NOMEM);
	CHECK(ch == NULL);
	calloc_fail_at = 0;
	nvrm_client_close(cl);
	down("chan no memory");
}

/* A first channel that fails gives the client's own objects back.  When the
 * RM refuses the free of the subdevice, the client keeps it, and the next
 * channel uses it: a device has one at a time. */
static void
test_chan_subdevice_kept(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	int before, fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	before = live_in_session(fd);
	M.fail_cls = CLS_USERMODE;
	M.fail_free_n = sess_nfree(fd) + 1;	/* the subdevice */
	CHECK(nvrm_chan_create(cl, &p, &ch) != NVRM_OK);
	CHECK(strstr(nvrm_client_errmsg(cl), "usermode") != NULL);
	CHECK_EQ(M.fail_free_n, 0);
	CHECK_EQ(live_in_session(fd), before + 1);
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	nvrm_chan_destroy(ch);
	CHECK_EQ(live_in_session(fd), before + 2);
	nvrm_client_close(cl);
	down("chan subdevice kept");
}
