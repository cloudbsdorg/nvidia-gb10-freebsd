/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvkms_test_names_and_faults_cases.h - the cases of the names, the failures the fake backend injects and the JSON document.
 *
 * Part of tests/libnvkms/nvkms_test.c, which includes them in order: the
 * parts are the text of one program, not separate objects.
 */

static void
check_named_values(const char *domain, int count, int unknown,
    const char *(*name_for)(int), const char *(*text_for)(int))
{
	int i;

	for (i = 0; i < count; i++) {
		char name[64];

		(void)snprintf(name, sizeof(name),
		    "the %s %d has a name and a text", domain, i);
		check(name_for(i)[0] != '\0', name);
		check(text_for(i)[0] != '\0', name);
		if (i == unknown)
			continue;
		check(strcmp(name_for(i), "unknown") != 0, name);
		check(strcmp(text_for(i), "unknown") != 0, name);
	}
}

static void
test_names(void)
{
	int i;

	for (i = 0; i < NVKMS_E__COUNT; i++) {
		char name[64];

		(void)snprintf(name, sizeof(name), "the error code %d has a name",
		    i);
		check(strcmp(nvkms_error_id(i), "unknown") != 0, name);
		check(strcmp(nvkms_strerror(i), "unknown") != 0, name);
	}
	check(strcmp(nvkms_error_id(NVKMS_E_NOENT), "nothing_to_report") == 0,
	    "the error code has its name");
	check(strcmp(nvkms_strerror(NVKMS_E_NOENT),
	    "there is nothing to report") == 0,
	    "the error code has its sentence");
	check(strcmp(nvkms_error_id(NVKMS_E__COUNT), "unknown") == 0,
	    "an error code this version does not know is named unknown");
	check(strcmp(nvkms_strerror(NVKMS_E__COUNT), "unknown") == 0,
	    "an error code this version does not know has the text unknown");
	check_named_values("connector type", NVKMS_CONN_TYPE__COUNT,
	    NVKMS_CONN_TYPE_UNKNOWN, nvkms_connector_type_name,
	    nvkms_connector_type_text);
	check_named_values("signal format", NVKMS_SIG_FORMAT__COUNT,
	    NVKMS_SIG_FORMAT_UNKNOWN, nvkms_signal_format_name,
	    nvkms_signal_format_text);
	check_named_values("mode source", NVKMS_MODE_SOURCE__COUNT,
	    NVKMS_MODE_SOURCE_UNKNOWN, nvkms_mode_source_name,
	    nvkms_mode_source_text);
	check(strcmp(nvkms_connector_type_name(NVKMS_CONN_TYPE_DP), "dp") == 0,
	    "the DisplayPort connector type is named dp");
	check(strcmp(nvkms_connector_type_text(NVKMS_CONN_TYPE_DP),
	    "DisplayPort") == 0, "the DisplayPort connector type reads well");
	check(strcmp(nvkms_connector_type_name(NVKMS_CONN_TYPE__COUNT),
	    "unknown") == 0,
	    "a connector type this version does not know is named unknown");
}

/* ---- the failures the fake backend injects -------------------------------- */

static void
test_faults(void)
{
	static const struct {
		const char	*fault;
		int		code;
		const char	*what;
	} faults[] = {
		{ "open", NVKMS_E_OPEN, "the open of the display device" },
		{ "list", NVKMS_E_IO, "the listing of the GPUs" },
		{ "version", NVKMS_E_VERSION, "the version handshake" },
		{ "alloc", NVKMS_E_IO, "the allocation of the display device" },
		{ "disp", NVKMS_E_IO, "the query of the disp" },
		{ "connector", NVKMS_E_IO, "the query of the connector" },
		{ "dpy", NVKMS_E_IO, "the query of the display" },
		{ "modes", NVKMS_E_IO, "the query of the modes" },
	};
	nvkms_ctx *ctx = NULL;
	nvkms_device *dev = NULL;
	nvkms_open_opts opts;
	char err[256];
	unsigned i;

	memset(&opts, 0, sizeof(opts));
	opts.backend = "fake";

	/* The open fails: the context is not made. */
	(void)setenv("NVKMS_FAKE_FAIL", "open", 1);
	err[0] = '\0';
	check(nvkms_open(&ctx, &opts, err, sizeof(err)) == NVKMS_E_OPEN,
	    "the fake backend refuses to open (injected)");
	check(ctx == NULL, "a refused open leaves no context");
	check(strstr(err, "injected") != NULL,
	    "the message about an injected failure says so");

	/* An unknown fault is refused, and the message names the known ones. */
	(void)setenv("NVKMS_FAKE_FAIL", "nosuchfault", 1);
	err[0] = '\0';
	check(nvkms_open(&ctx, &opts, err, sizeof(err)) == NVKMS_E_INVAL,
	    "the fake backend refuses an unknown fault");
	check(strstr(err, "open") != NULL && strstr(err, "modes") != NULL,
	    "the message about an unknown fault names the known ones");

	for (i = 0; i < sizeof(faults) / sizeof(faults[0]); i++) {
		char name[128];
		int rc;

		(void)setenv("NVKMS_FAKE_FAIL", faults[i].fault, 1);
		err[0] = '\0';
		ctx = NULL;
		dev = NULL;
		(void)snprintf(name, sizeof(name),
		    "the injected failure of %s is reported", faults[i].what);
		rc = nvkms_open(&ctx, &opts, err, sizeof(err));
		if (rc != NVKMS_OK) {
			check(rc == faults[i].code, name);
			check(strstr(err, "injected") != NULL,
			    "the message about an injected failure says so");
			nvkms_close(ctx);
			continue;
		}
		rc = nvkms_device_alloc(ctx, 0, &dev, err, sizeof(err));
		check(rc == faults[i].code, name);
		check(strstr(err, "injected") != NULL,
		    "the message about an injected failure says so");
		check(dev == NULL, "a refused allocation leaves no device");
		nvkms_close(ctx);
	}

	/* No GPU at all is a result, not a failure. */
	(void)setenv("NVKMS_FAKE_FAIL", "nogpu", 1);
	err[0] = '\0';
	ctx = NULL;
	check(nvkms_open(&ctx, &opts, err, sizeof(err)) == NVKMS_OK,
	    "the fake backend opens without a GPU");
	check(ctx != NULL && nvkms_gpu_count(ctx) == 0,
	    "the fake backend lists no GPU");
	nvkms_close(ctx);

	(void)unsetenv("NVKMS_FAKE_FAIL");
}

/* ---- the JSON document ---------------------------------------------------- */

static void
test_json(void)
{
	nvkms_ctx *ctx;
	nvkms_device *dev = NULL;
	nvkms_disp *disp = NULL;
	FILE *fp;
	char err[256];
	char buf[4096];
	size_t n;

	ctx = open_fake(err, sizeof(err));
	check(ctx != NULL, "the fake backend opens for the JSON test");
	if (ctx == NULL)
		return;
	fp = tmpfile();
	check(fp != NULL, "a temporary file for the document");
	if (fp == NULL) {
		nvkms_close(ctx);
		return;
	}
	nvkms_json_header(fp, ctx);
	check(nvkms_device_alloc(ctx, 0, &dev, err, sizeof(err)) == NVKMS_OK,
	    "the display device is allocated for the JSON test");
	{
		nvkms_gpu gpu;

		(void)nvkms_gpu_get(ctx, 0, &gpu);
		nvkms_json_gpu(fp, 0, &gpu, 1, "");
	}
	if (dev != NULL) {
		(void)nvkms_device_disp_get(dev, 0, &disp);
		nvkms_json_disp(fp, 0, disp);
		(void)nvkms_device_free(dev);
	}
	nvkms_json_gpu_end(fp);
	nvkms_json_end(fp);
	rewind(fp);
	n = fread(buf, 1, sizeof(buf) - 1, fp);
	buf[n] = '\0';
	(void)fclose(fp);
	check(strstr(buf, "\"tool\": \"nvkms-info\"") != NULL,
	    "the document names the tool");
	check(strstr(buf, "\"schema\": \"nvkms-info/2\"") != NULL,
	    "the document names its contract");
	check(strstr(buf, "\"backend\": \"fake\"") != NULL,
	    "the document names the backend");
	check(strstr(buf, "\"parts\": [580, 178, 4]") != NULL,
	    "the document carries the integer parts of a version");
	check(strstr(buf, "\"manufacturer\": \"DEL\"") != NULL,
	    "the document carries the manufacturer of the EDID");
	check(strstr(buf, "\"product\": \"DELL U2415\"") != NULL,
	    "the document carries the product of the EDID");
	check(strstr(buf, "\"preferred_mode\"") != NULL,
	    "the document carries the preferred mode");
	check(strstr(buf, "\"mode_count\": 3") != NULL,
	    "the document carries the mode count");
	check(strstr(buf, "\"connected\": true") != NULL,
	    "the document says a display is attached");
	nvkms_close(ctx);
}
