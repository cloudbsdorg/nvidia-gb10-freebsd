/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_rm_test_uuid_cases.h - the GPU's UUID on a client that has, or then
 * makes, a subdevice of its own.  Included by managed_rm_test.c, in order,
 * after managed_rm_test_cases.h; not a file of its own.
 */

/* What the client's first channel makes: a subdevice and the usermode object
 * under it.  Made by the channel backend's own call, so that a handle it did
 * not keep in the client would show here. */
static void
client_makes_channel_objects(void)
{
	char e[200] = "";

	bc.usermode = 0;
	CHECK_EQ(nvrm_rm_usermode_alloc(&bc, e, sizeof(e)), NVRM_OK);
	CHECK_STR(e, "");
	CHECK(bc.subdevice != 0);
	CHECK_EQ(bc.subdevice, R.live);
	CHECK_EQ(bc.usermode, H_USERMODE);
}

/* The bug this is for: a second subdevice asked of a device that has one is
 * refused by the RM, so a GPU with a channel could not join a session. */
static void
test_gpu_uuid_with_channel(void)
{
	uint8_t u[NVRM_UVM_UUID_BYTES];
	char e[200] = "";
	unsigned i;

	script_reset();
	client_makes_channel_objects();
	CHECK_EQ(OPS.gpu_uuid(&bc, u, e, sizeof(e)), NVRM_OK);
	CHECK_STR(e, "");
	for (i = 0; i < sizeof(u); i++)
		CHECK_EQ(u[i], i + 1);
	/* the client's own is asked, and it is left to the client */
	CHECK_EQ(R.asked, H_SUBDEV);
	CHECK_EQ(R.allocs, 1);		/* the channel's, and no second */
	CHECK_EQ(R.frees, 0);
	CHECK_EQ(R.live, H_SUBDEV);
	CHECK_EQ(bc.subdevice, H_SUBDEV);
	script_done();
}

/* A refusal on the client's own subdevice does not free it either. */
static void
test_gpu_uuid_with_channel_refusals(void)
{
	uint8_t u[NVRM_UVM_UUID_BYTES];
	char e[200] = "";

	script_reset();
	client_makes_channel_objects();
	R.control_status = NV_ERR_GENERIC;
	CHECK_EQ(OPS.gpu_uuid(&bc, u, e, sizeof(e)), NVRM_E_RM);
	CHECK(strstr(e, "GID") != NULL);
	R.control_status = NV_OK;
	R.gid = "not a UUID";
	CHECK_EQ(OPS.gpu_uuid(&bc, u, e, sizeof(e)), NVRM_E_RM);
	CHECK(strstr(e, "not a UUID") != NULL);
	CHECK_EQ(R.frees, 0);
	CHECK_EQ(bc.subdevice, H_SUBDEV);
	script_done();
}

/* The other order: the one made for the asking is gone afterwards, so the
 * client's first channel can make its own. */
static void
test_gpu_uuid_then_channel(void)
{
	uint8_t u[NVRM_UVM_UUID_BYTES];
	char e[200] = "";

	script_reset();
	CHECK_EQ(OPS.gpu_uuid(&bc, u, e, sizeof(e)), NVRM_OK);
	CHECK_EQ(R.allocs, 1);
	CHECK_EQ(R.live, 0);
	CHECK_EQ(bc.subdevice, 0);
	client_makes_channel_objects();
	CHECK_EQ(R.allocs, 2);
	script_done();
}

/* The bug this is for: the RM refuses the free of the one made for the
 * asking, and its handle is forgotten.  The device still has it, so every
 * later question and the client's first channel would be refused. */
static void
test_gpu_uuid_free_refused(void)
{
	uint8_t u[NVRM_UVM_UUID_BYTES];
	char e[200] = "";

	script_reset();
	R.free_status = NV_ERR_GENERIC;
	CHECK_EQ(OPS.gpu_uuid(&bc, u, e, sizeof(e)), NVRM_E_RM);
	CHECK(strstr(e, "free of the subdevice") != NULL);
	CHECK_EQ(bc.subdevice, H_SUBDEV);	/* the client's from now on */
	e[0] = '\0';
	CHECK_EQ(OPS.gpu_uuid(&bc, u, e, sizeof(e)), NVRM_OK);
	CHECK_STR(e, "");
	client_makes_channel_objects();
	CHECK_EQ(R.allocs, 1);
	CHECK_EQ(R.frees, 1);
	script_done();
}

/* The channel backend gives the client's objects back after a first channel
 * that failed.  A subdevice whose free the RM refuses is still the device's:
 * it stays the client's, so that the next channel uses it. */
static void
test_client_release_free_refused(void)
{
	uint8_t u[NVRM_UVM_UUID_BYTES];
	char e[200] = "";

	script_reset();
	bc.usermode_fd = -1;		/* the page was never mapped */
	client_makes_channel_objects();
	R.free_status = NV_ERR_GENERIC;
	nvrm_rm_chan_client_release(&bc);
	CHECK_EQ(R.live, H_SUBDEV);
	CHECK_EQ(bc.subdevice, H_SUBDEV);
	CHECK_EQ(OPS.gpu_uuid(&bc, u, e, sizeof(e)), NVRM_OK);
	CHECK_STR(e, "");
	client_makes_channel_objects();
	CHECK_EQ(R.allocs, 1);
	/* the RM takes it back: nothing is kept */
	R.free_status = NV_OK;
	nvrm_rm_chan_client_release(&bc);
	CHECK_EQ(R.live, 0);
	CHECK_EQ(bc.subdevice, 0);
	bc.usermode = 0;
	script_done();
}
