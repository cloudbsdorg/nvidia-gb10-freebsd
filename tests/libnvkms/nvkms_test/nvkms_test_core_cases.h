/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_test_core_cases.h - the cases of the context, the GPUs, the device, the disps, the heads and the versions.
 *
 * Part of tests/libnvkms/nvkms_test.c, which includes them in order: the
 * parts are the text of one program, not separate objects.
 */

static void
test_open(void)
{
	nvkms_open_opts opts;
	nvkms_ctx *ctx = NULL;
	char err[256];

	err[0] = '\0';
	memset(&opts, 0, sizeof(opts));
	opts.backend = "fake";
	check(nvkms_open(&ctx, &opts, err, sizeof(err)) == NVKMS_OK,
	    "the fake backend opens");
	check(ctx != NULL, "the fake backend gives a context");
	check(strcmp(nvkms_backend_name(ctx), "fake") == 0,
	    "the context names its backend");
	nvkms_close(ctx);

	/* An unknown backend: refused, and the message names the known ones. */
	err[0] = '\0';
	ctx = NULL;
	memset(&opts, 0, sizeof(opts));
	opts.backend = "nosuch";
	check(nvkms_open(&ctx, &opts, err, sizeof(err)) == NVKMS_E_INVAL,
	    "an unknown backend is refused");
	check(ctx == NULL, "an unknown backend leaves no context");
	check(strstr(err, "nvkms") != NULL && strstr(err, "fake") != NULL,
	    "the message about an unknown backend names the known ones");

	opts.backend = "";
	check(nvkms_open(&ctx, &opts, err, sizeof(err)) == NVKMS_E_INVAL,
	    "an explicitly empty backend is refused");
	check(ctx == NULL, "an explicitly empty backend leaves no context");

	/* Unknown flags and options of another version: refused. */
	err[0] = '\0';
	ctx = NULL;
	memset(&opts, 0, sizeof(opts));
	opts.backend = "fake";
	opts.flags = 0x8000;
	check(nvkms_open(&ctx, &opts, err, sizeof(err)) == NVKMS_E_INVAL,
	    "unknown open flags are refused");
	check(strstr(err, "flags") != NULL,
	    "the message about unknown flags names the flags");
	err[0] = '\0';
	ctx = NULL;
	memset(&opts, 0, sizeof(opts));
	opts.backend = "fake";
	opts.reserved[0] = 1;
	check(nvkms_open(&ctx, &opts, err, sizeof(err)) == NVKMS_E_INVAL,
	    "options built for another version are refused");
	check(strstr(err, "reserved") != NULL,
	    "the message about the reserved members names them");

	/* Closing nothing is not a crash. */
	nvkms_close(NULL);
	check(1, "closing no context is not a crash");
}

/* ---- the GPUs ------------------------------------------------------------ */

static void
test_gpus(void)
{
	nvkms_ctx *ctx;
	nvkms_gpu gpu;
	char err[256];

	ctx = open_fake(err, sizeof(err));
	check(ctx != NULL, "the fake backend opens for the GPU test");
	check(nvkms_open(NULL, NULL, err, sizeof(err)) == NVKMS_E_INVAL,
	    "open needs an output");
	check(nvkms_device_alloc(ctx, 0, NULL, err, sizeof(err)) == NVKMS_E_INVAL,
	    "allocate needs an output");
	if (ctx == NULL)
		return;
	check(nvkms_gpu_count(ctx) == 2, "the fake backend lists two GPUs");
	check(nvkms_gpu_get(ctx, 0, &gpu) == NVKMS_OK,
	    "the first GPU is readable");
	check(gpu.rm_gpu_id == 0, "the first GPU has the RM device id 0");
	check(strcmp(gpu.name, "made-up display adapter") == 0,
	    "the first GPU has its name");
	check(strncmp(gpu.uuid, "GPU-", 4) == 0, "the first GPU has its UUID");
	check(nvkms_gpu_get(ctx, 1, &gpu) == NVKMS_OK,
	    "the second GPU is readable");
	check(gpu.rm_gpu_id == 1, "the second GPU has the RM device id 1");
	check(nvkms_gpu_get(ctx, 2, &gpu) == NVKMS_E_NODEV,
	    "a GPU out of range is refused");
	check(nvkms_gpu_get(ctx, 0, NULL) == NVKMS_E_INVAL,
	    "a null GPU out is refused");
	nvkms_close(ctx);
}

/* ---- the device, the disps, the connectors and the heads ---------------- */

static void
test_device(void)
{
	nvkms_ctx *ctx;
	nvkms_device *dev = NULL;
	nvkms_disp *disp = NULL;
	nvkms_connector *conn = NULL;
	nvkms_head *head = NULL;
	char err[256];

	ctx = open_fake(err, sizeof(err));
	check(ctx != NULL, "the fake backend opens for the device test");
	if (ctx == NULL)
		return;
	check(nvkms_device_alloc(ctx, 0, &dev, err, sizeof(err)) == NVKMS_OK,
	    "the display device of a GPU is allocated");
	check(dev != NULL, "the allocated device is not null");
	if (dev == NULL) {
		nvkms_close(ctx);
		return;
	}
	check(nvkms_device_disp_count(dev) == 1, "the device has one disp");
	check(nvkms_device_disp_get(dev, 0, &disp) == NVKMS_OK,
	    "the disp is readable");
	check(nvkms_device_disp_get(dev, 1, &disp) == NVKMS_E_NODEV,
	    "a disp out of range is refused");
	check(nvkms_device_disp_get(dev, 0, NULL) == NVKMS_E_INVAL,
	    "a null disp out is refused");
	check(nvkms_disp_handle(disp) == 1, "the disp has the handle 1");
	check(strcmp(nvkms_disp_gpu_string(disp), "fake gpu 0") == 0,
	    "the disp names its GPU");
	check(nvkms_disp_connector_count(disp) == 3,
	    "the disp has three connectors");
	check(nvkms_disp_connector_get(disp, 0, &conn) == NVKMS_OK,
	    "the first connector is readable");
	check(nvkms_disp_connector_get(disp, 3, &conn) == NVKMS_E_NODEV,
	    "a connector out of range is refused");
	check(nvkms_disp_connector_get(disp, 0, NULL) == NVKMS_E_INVAL,
	    "a null connector out is refused");
	check(nvkms_connector_handle(conn) == 1,
	    "the first connector has the handle 1");
	check(nvkms_disp_head_count(disp) == 2, "the disp has two heads");
	check(nvkms_disp_head_get(disp, 0, &head) == NVKMS_OK,
	    "the first head is readable");
	check(nvkms_disp_head_get(disp, 2, &head) == NVKMS_E_NODEV,
	    "a head out of range is refused");
	check(nvkms_disp_head_get(disp, 0, NULL) == NVKMS_E_INVAL,
	    "a null head out is refused");
	check(nvkms_head_index(head) == 0, "the first head is the head 0");
	check(nvkms_head_dpy_id(head) == NVKMS_DPY_UNKNOWN,
	    "the first head has no known active display");
	check(nvkms_head_connector_index(head) == NVKMS_CONNECTOR_UNKNOWN,
	    "the first head has no known active connector");
	check(nvkms_disp_head_get(disp, 1, &head) == NVKMS_OK,
	    "the second head is readable");
	check(nvkms_head_index(head) == 1, "the second head is the head 1");
	check(nvkms_head_dpy_id(head) == NVKMS_DPY_UNKNOWN,
	    "the second head has no known active display");
	check(nvkms_head_connector_index(head) == NVKMS_CONNECTOR_UNKNOWN,
	    "the second head has no known active connector");
	check(nvkms_device_free(dev) == NVKMS_OK, "the device is freed");
	check(nvkms_device_free(NULL) == NVKMS_E_INVAL,
	    "freeing no device is refused");
	nvkms_close(ctx);
}

/* ---- the connectors ------------------------------------------------------ */

static void
test_versions(void)
{
	nvkms_ctx *ctx;
	const nvrm_version *v;
	char err[256];

	ctx = open_fake(err, sizeof(err));
	check(ctx != NULL, "the fake backend opens for the version test");
	if (ctx == NULL)
		return;
	v = nvkms_library_version();
	check(v->available == 1, "the library version is available");
	check(strcmp(v->string, "1.0.0") == 0,
	    "the library version is 1.0.0");
	check(v->nparts == 3, "the library version has three parts");
	check(v->parts[0] == 1 && v->parts[1] == 0 && v->parts[2] == 0,
	    "the library version has its integer parts");
	v = nvkms_built_for_version();
	check(v->available == 1, "the built-for version is available");
	check(v->nparts == 3, "the built-for version has three parts");
	check(v->parts[0] == 580 && v->parts[1] == 178 && v->parts[2] == 4,
	    "the built-for version has its integer parts");
	v = nvkms_driver_version(ctx);
	check(v->available == 1, "the driver version is available");
	check(strcmp(v->string, "580.178.04") == 0,
	    "the fake driver speaks the version the library was built for");
	check(v->parts[0] == 580, "the driver version has its integer parts");
	nvkms_close(ctx);
}

/* ---- the names ----------------------------------------------------------- */
