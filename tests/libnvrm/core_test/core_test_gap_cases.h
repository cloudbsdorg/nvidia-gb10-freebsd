/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * core_test_gap_cases.h - the open of the fake backend refuses a list of
 * injections with a name it does not know and a progress or channel limit it
 * cannot take, and says so; no client and no context is left behind.
 * Included by core_test.c, in order; not a file of its own.
 */

static void
gap_open_refused(const char *name, const char *value, const char *words)
{
	nvrm_enum_opts o = { .backend = "fake" };
	nvrm_ctx *ctx = NULL;
	char err[240] = "";
	int rc;

	reset_env();
	setenv("NVRM_BACKEND", "fake", 1);
	setenv("NVRM_FAKE_PROFILE", "discrete", 1);
	setenv(name, value, 1);
	rc = nvrm_enumerate(&ctx, &o, err, sizeof(err));
	unsetenv(name);
	CHECK(rc != NVRM_OK);
	CHECK(ctx == NULL);
	CHECK(strstr(err, words) != NULL);
	reset_env();
}

static void
test_fake_open_refusals(void)
{
	gap_open_refused("NVRM_FAKE_FAIL", "nosuchname", "not an injection");
	gap_open_refused("NVRM_FAKE_PROGRESS", "bogus", "NVRM_FAKE_PROGRESS");
	gap_open_refused("NVRM_FAKE_MAX_CHANNELS", "0", "NVRM_FAKE_MAX_CHANNELS");
}
