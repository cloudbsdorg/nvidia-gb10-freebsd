/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_profile_cases.h - the classes a fake GPU grants follow its
 * profile: every class of the list of the profile that names an engine is
 * granted on that engine's subchannel and can be bound, and a class of
 * another generation cannot.  The class numbers are the public ones of the
 * class headers of each generation (the 97, c0, 40, 2d, b5 and 6f families).
 */

enum { PROFILE_ENGINES = NVRM_ENG_3D | NVRM_ENG_COMPUTE | NVRM_ENG_I2M |
    NVRM_ENG_2D | NVRM_ENG_COPY, PROFILE_SUBCHANNELS = 5 };

struct profile_grant {
	const char	*profile;
	uint32_t	gpfifo;
	uint32_t	subch[PROFILE_SUBCHANNELS];	/* 3D, compute, I2M, 2D, copy */
	uint32_t	foreign;			/* a class of another generation */
};

static const struct profile_grant profile_grants[] = {
	/* GB20x: Blackwell consumer classes */
	{ "discrete", 0xca6f, { 0xce97, 0xcec0, 0xcd40, 0x902d, 0xcab5 }, 0xcd97 },
	{ "unified", 0xca6f, { 0xce97, 0xcec0, 0xcd40, 0x902d, 0xcab5 }, 0xcd97 },
	/* GB100: Blackwell data center classes */
	{ "gb100", 0xc96f, { 0xcd97, 0xcdc0, 0xcd40, 0x902d, 0xc9b5 }, 0xce97 },
};

static void
setup_profile(const char *name)
{
	nvrm_enum_opts o = { .backend = "fake" };
	char err[200];

	setup();
	nvrm_close(ctx);
	ctx = NULL;
	setenv("NVRM_FAKE_PROFILE", name, 1);
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
}

/* Bind `cls` on `subch` of a new channel: 1 when the channel is alive after
 * the method ran, 0 when the fake faulted it. */
static int
bind_class(nvrm_client *cl, unsigned subch, uint32_t cls)
{
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_chan_status st = { .size = sizeof(st) };
	nvrm_gp_entry e;
	test_buf pb;
	nvrm_chan *ch;
	int alive;

	ch = make_chan(cl, PROFILE_ENGINES, 8);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	put_inc(&pb, 0, subch, NVRM_MTHD_SET_OBJECT, 1);
	put_word(&pb, 1, cls);
	e = (nvrm_gp_entry){ .va = pb.va, .dwords = 2 };
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(ch, 1), NVRM_OK);
	CHECK_EQ(nvrm_chan_status_get(ch, &st), NVRM_OK);
	alive = st.state == NVRM_CHAN_ALIVE;
	nvrm_chan_destroy(ch);
	buf_release(cl, &pb);
	return (alive);
}

static void
test_profile_classes(void)
{
	nvrm_chan_info info = { .size = sizeof(info) };
	nvrm_client *cl;
	nvrm_chan *ch;
	unsigned i, s;

	for (i = 0; i < sizeof(profile_grants) / sizeof(profile_grants[0]); i++) {
		const struct profile_grant *g = &profile_grants[i];

		setup_profile(g->profile);
		cl = open_client();
		nvrm_fake_chan_manual(1);
		ch = make_chan(cl, PROFILE_ENGINES, 8);
		CHECK_EQ(nvrm_chan_info_get(ch, &info), NVRM_OK);
		CHECK_EQ(info.cls_gpfifo, g->gpfifo);
		for (s = 0; s < PROFILE_SUBCHANNELS; s++)
			CHECK_EQ(info.subch_class[s], g->subch[s]);
		nvrm_chan_destroy(ch);
		for (s = 0; s < PROFILE_SUBCHANNELS; s++) {
			CHECK(bind_class(cl, s, g->subch[s]));
			CHECK(!bind_class(cl, s, g->foreign));
		}
		teardown(cl);
	}
}

/* The fake is as strict as the RM backend by default: the copy class cannot
 * be bound on a graphics channel; a test that wants the other asks. */
static int default_copy_on_graphics = -1;

static void
test_copy_on_graphics_default(void)
{
	nvrm_chan_params p = { .engines = NVRM_ENG_3D | NVRM_ENG_COPY, .entries = 8 };
	nvrm_chan *ch = NULL;
	nvrm_client *cl;

	CHECK_EQ(default_copy_on_graphics, 0);
	setup();
	cl = open_client();
	nvrm_fake_chan_ops.copy_on_graphics = default_copy_on_graphics;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(strstr(nvrm_client_errmsg(cl), "copy class") != NULL);
	nvrm_fake_chan_ops.copy_on_graphics = 1;
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	nvrm_chan_destroy(ch);
	teardown(cl);
}

/* As the RM backend: an engine whose class the device does not list refuses
 * the create (the "unknown" profile lists no engine class). */
static void
test_engine_class_missing(void)
{
	nvrm_chan_params p = { .engines = NVRM_ENG_COMPUTE, .entries = 8 };
	nvrm_chan *ch = NULL;
	nvrm_client *cl;

	setup_profile("unknown");
	cl = open_client();
	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_E_NOTSUP);
	CHECK(strstr(nvrm_client_errmsg(cl), "not in the class list") != NULL);
	teardown(cl);
}
