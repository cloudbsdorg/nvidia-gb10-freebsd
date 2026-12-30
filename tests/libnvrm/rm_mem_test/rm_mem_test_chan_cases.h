/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * rm_mem_test_chan_cases.h - 9 test cases: chan_copy, chan_engines, chan_submit, ... of rm_mem_test.  Included by rm_mem_test.c, in order; not a file of its own.
 */

static void
test_chan_copy(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_info info = { 0 };
	int fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COPY);
	/* a copy runlist: the group names the copy engine */
	CHECK_EQ(M.tsg_engine, NV2080_ENGINE_TYPE_COPY0);
	CHECK_EQ(M.eng_cls[4], CLS_COPY);
	CHECK_EQ(nvrm_chan_info_get(ch, &info), NVRM_OK);
	CHECK_EQ(info.runlist, NVRM_RUNLIST_COPY);
	CHECK_EQ(info.subch_class[4], CLS_COPY);
	CHECK_EQ(info.subch_class[1], 0);
	nvrm_chan_destroy(ch);
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan copy");
}

static void
test_chan_engines(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_3D | NVRM_ENG_COMPUTE |
	    NVRM_ENG_I2M | NVRM_ENG_2D, 0, 0 };
	nvrm_chan_info info = { 0 };
	int fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	/* one engine object per engine of the mask, in the subchannel
	 * order of the RM */
	CHECK_EQ(M.eng_cls[0], CLS_3D);
	CHECK_EQ(M.eng_cls[1], CLS_COMPUTE_B);
	CHECK_EQ(M.eng_cls[2], CLS_I2M);
	CHECK_EQ(M.eng_cls[3], CLS_2D);
	CHECK_EQ(M.eng_cls[4], 0);
	CHECK_EQ(nvrm_chan_info_get(ch, &info), NVRM_OK);
	CHECK_EQ(info.subch_class[0], CLS_3D);
	CHECK_EQ(info.subch_class[1], CLS_COMPUTE_B);
	CHECK_EQ(info.subch_class[2], CLS_I2M);
	CHECK_EQ(info.subch_class[3], CLS_2D);
	CHECK_EQ(info.subch_class[4], 0);
	nvrm_chan_destroy(ch);
	/* the copy class is not bound on a graphics runlist: the backend
	 * does not do that pairing */
	p.engines = NVRM_ENG_3D | NVRM_ENG_COPY;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(ch == NULL);
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan engines");
}

static void
test_chan_submit(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_gp_entry e[1] = { { 0x1000, 4, 0 } };
	nvrm_submit_opts so = { 0, 0, 0 };
	nvrm_submit_result sr = { 0 };
	nvrm_chan_status st = { 0 };
	volatile uint32_t *userd, *um;
	volatile NvNotification *notif;
	int fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	/* the pages the GPU sees: the userd page and the usermode page */
	userd = map_page(M.chan_userd, 4096);
	um = map_page(M.um_h, 65536);
	notif = map_page(M.chan_notif, 4096);
	CHECK(userd != NULL && um != NULL && notif != NULL);
	/* the RM wrote the token it issued into the notifier */
	set_token(notif, M.token);
	/* the submit publishes the put offset and rings the doorbell */
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, &so, &sr), NVRM_OK);
	CHECK_EQ(sr.accepted, 1);
	CHECK_EQ(sr.point, 1);
	CHECK_EQ(userd[GP_PUT_OFF / 4], 2);
	CHECK_EQ(um[DOORBELL_OFF / 4], M.token);
	/* the channel reports the put offset it published */
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.state, NVRM_CHAN_ALIVE);
	CHECK_EQ(st.gp_put, 2);
	CHECK_EQ(st.gp_get, 0);
	CHECK_EQ(st.submitted, 1);
	nvrm_chan_destroy(ch);
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan submit");
}

/* The doorbell must carry the token the RM has issued NOW.  The token the
 * RM returned when the channel was made is the first one only: the RM
 * issues a new token every time the channel has taken one, and a doorbell
 * rung with a spent token does not start new work, so the second
 * submission of a channel would never be picked up.  The RM writes each
 * token it issues into the channel's error notifier, and the client reads
 * it from there before every kickoff. */
static void
test_chan_token(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_gp_entry e[1] = { { 0x1000, 4, 0 } };
	nvrm_submit_opts so = { 0, 0, 0 };
	nvrm_submit_result sr = { 0 };
	volatile uint32_t *um;
	volatile NvNotification *notif;
	uint32_t first, second;
	int fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	um = map_page(M.um_h, 65536);
	notif = map_page(M.chan_notif, 4096);
	CHECK(um != NULL && notif != NULL);
	/* the token the RM issued for the channel */
	first = M.token;
	set_token(notif, first);
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, &so, &sr), NVRM_OK);
	CHECK_EQ(um[DOORBELL_OFF / 4], first);
	/* the RM issues the next token when the channel has taken the first
	 * one: it writes it into the notifier */
	second = first + 0x1000;
	set_token(notif, second);
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, &so, &sr), NVRM_OK);
	CHECK_EQ(sr.point, 2);
	/* the doorbell carries the token the RM has issued now */
	CHECK_EQ(um[DOORBELL_OFF / 4], second);
	nvrm_chan_destroy(ch);
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan token");
}

static void
test_chan_wait(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_gp_entry e[1] = { { 0x1000, 4, 0 } };
	nvrm_submit_opts so = { 0, 0, 0 };
	nvrm_submit_result sr = { 0 };
	volatile uint32_t *userd;
	volatile uint64_t *sem;
	void *ring;
	int fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	userd = map_page(M.chan_userd, 4096);
	ring = map_page(ring_handle(fd, NVRM_CHAN_BYTES(M.want_entries)),
	    NVRM_CHAN_BYTES(M.want_entries));
	CHECK(userd != NULL && ring != NULL);
	sem = (volatile uint64_t *)((char *)ring +
	    NVRM_CHAN_SEM_OFF(M.want_entries));
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, &so, &sr), NVRM_OK);
	/* the GPU fetched the entry: the get offset moves */
	userd[GP_GET_OFF / 4] = 1;
	/* the progress semaphore did not: the wait times out */
	CHECK_EQ(nvrm_chan_wait(ch, 1, 1000000), NVRM_E_TIMEOUT);
	/* the semaphore reaches the point: the wait is satisfied */
	*sem = 1;
	CHECK_EQ(nvrm_chan_wait(ch, 1, 1000000), NVRM_OK);
	nvrm_chan_destroy(ch);
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan wait");
}

static void
test_chan_error(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_gp_entry e[1] = { { 0x1000, 4, 0 } };
	nvrm_submit_opts so = { 0, 0, 0 };
	nvrm_submit_result sr = { 0 };
	nvrm_chan_status st = { 0 };
	volatile NvNotification *notif;
	int fd;

	up();
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	ch = make_chan(cl, NVRM_ENG_COMPUTE);
	notif = map_page(M.chan_notif, 4096);
	CHECK(notif != NULL);
	CHECK_EQ(nvrm_chan_submit(ch, e, 1, &so, &sr), NVRM_OK);
	/* the RM writes the error in the notifier: the channel is dead */
	notif->status = 0x1234;
	CHECK_EQ(nvrm_chan_wait(ch, 1, 1000000), NVRM_E_LOST);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	CHECK_EQ(st.state, NVRM_CHAN_DEAD);
	CHECK_EQ(st.error, 0x1234);
	nvrm_chan_destroy(ch);
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	CHECK_EQ(live_in_session(fd), 0);
	down("chan error");
}

static void
test_chan_class(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	int fd, i;

	up();
	/* the device lists no usermode class of a chip of the library: refused by name, before any channel object */
	M.nclasses = 1;
	M.classes[0] = 0x2080;
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "the device lists no usermode class") != NULL);
	nvrm_client_close(cl);

	/* the device lists a usermode class and no class of ours for the channel */
	M.nclasses = 2;
	M.classes[0] = 0x2080;
	M.classes[1] = CLS_USERMODE;
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "class for gpfifo not in the "
	    "class list") != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	nvrm_client_close(cl);

	/* the channel's class is there, the 3D engine's is not */
	M.nclasses = 2;
	M.classes[0] = CLS_GPFIFO_B;
	M.classes[1] = CLS_USERMODE;
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	p.engines = NVRM_ENG_3D | NVRM_ENG_COMPUTE;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(ch == NULL);
	CHECK(strstr(nvrm_client_errmsg(cl), "class for 3D not in the class "
	    "list") != NULL);
	CHECK_EQ(live_in_session(fd), 2);
	nvrm_client_close(cl);

	/* the second candidate of the channel's class is used when the
	 * first is not listed */
	M.nclasses = 3;
	M.classes[0] = CLS_GPFIFO_A;
	M.classes[1] = CLS_COMPUTE_B;
	M.classes[2] = CLS_USERMODE;
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	p.engines = NVRM_ENG_COMPUTE;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	CHECK_EQ(M.chan_cls, CLS_GPFIFO_A);
	nvrm_chan_destroy(ch);
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);

	/* a device with more classes than the library keeps */
	M.nclasses = CLS_MAX;
	/* Time: O(the classes of the device).  Space: O(1). */
	for (i = 0; i < (int)CLS_MAX; i++)
		M.classes[i] = 0x2080;
	M.classes[0] = CLS_GPFIFO_B;
	M.classes[1] = CLS_COMPUTE_B;
	M.classes[2] = CLS_USERMODE;
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	CHECK_EQ(M.chan_cls, CLS_GPFIFO_B);
	nvrm_chan_destroy(ch);
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	down("chan class");
}

/* The device lists more classes than the first 64 entries: the channel's
 * class is among them, and the backend must find it there. */
static void
test_chan_class_long(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	int fd;

	up();
	CHECK_EQ(M.nclasses, 126);
	cl = client(NVRM_OPEN_ALLOW_MAP);
	fd = M.session_fd;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	CHECK(ch != NULL);
	/* the first of the two candidates the device lists */
	CHECK_EQ(M.chan_cls, CLS_GPFIFO_B);
	nvrm_chan_destroy(ch);
	CHECK_EQ(live_in_session(fd), 4);
	nvrm_client_close(cl);
	down("chan class long");
}

/* A device that lists more classes than the class-list control holds is
 * refused, by name and with both numbers: the list is never cut. */
static void
test_chan_class_over(void)
{
	nvrm_client *cl;
	nvrm_chan *ch;
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	char want[128];

	up();
	/* the RM claims more classes than its own control holds */
	M.nclasses = 500;
	cl = client(NVRM_OPEN_ALLOW_MAP);
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(ch == NULL);
	snprintf(want, sizeof(want), "the device lists %u classes, the most "
	    "the library holds is %d", 500, CLS_MAX);
	CHECK(strstr(nvrm_client_errmsg(cl), want) != NULL);
	nvrm_client_close(cl);
	down("chan class over");
}
