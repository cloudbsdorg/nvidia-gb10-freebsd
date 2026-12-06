/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * tool_test.c - the pieces the tools share: the common options, the check
 * that the modes fit, the opening of the GPUs in capability mode, and the two
 * JSON helpers the schema and the documents of both tools are built from.
 * Every helper has a case that must succeed and one that must fail.
 */
#include <sys/types.h>
#include <sys/wait.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvrm_internal.h"
#include "nvrm_tool.h"
#include "t.h"
#include "fault_calloc.h"

static void
test_option_positive(void)
{
	enum nvrm_tool_mode mode = NVRM_TOOL_TEXT;
	nvrm_enum_opts opts = { .backend = NULL };
	int nmodes = 0;

	CHECK_EQ(nvrm_tool_option('j', NULL, &mode, &nmodes, &opts), 1);
	CHECK_EQ(mode, NVRM_TOOL_JSON);
	CHECK_EQ(nvrm_tool_option('l', NULL, &mode, &nmodes, &opts), 1);
	CHECK_EQ(mode, NVRM_TOOL_JSONL);
	CHECK_EQ(nvrm_tool_option('s', NULL, &mode, &nmodes, &opts), 1);
	CHECK_EQ(mode, NVRM_TOOL_SCHEMA);
	CHECK_EQ(nmodes, 3);
	CHECK_EQ(nvrm_tool_option('b', "fake", &mode, &nmodes, &opts), 1);
	CHECK_STR(opts.backend, "fake");
	CHECK_EQ(nmodes, 3);	/* a backend is not a mode */
}

static void
test_option_negative(void)
{
	enum nvrm_tool_mode mode = NVRM_TOOL_TEXT;
	nvrm_enum_opts opts = { .backend = NULL };
	int nmodes = 0;

	/* an option the tools do not share changes nothing */
	CHECK_EQ(nvrm_tool_option('w', NULL, &mode, &nmodes, &opts), 0);
	CHECK_EQ(nvrm_tool_option('x', "y", &mode, &nmodes, &opts), 0);
	CHECK_EQ(mode, NVRM_TOOL_TEXT);
	CHECK_EQ(nmodes, 0);
	CHECK(opts.backend == NULL);
}

static void
test_modes_fit(void)
{
	nvrm_enum_opts none = { .backend = NULL };
	nvrm_enum_opts fake = { .backend = "fake" };

	/* positive: no mode, one mode, a schema without a backend */
	CHECK_EQ(nvrm_tool_modes_fit("t", NVRM_TOOL_TEXT, 0, &fake), 0);
	CHECK_EQ(nvrm_tool_modes_fit("t", NVRM_TOOL_JSON, 1, &fake), 0);
	CHECK_EQ(nvrm_tool_modes_fit("t", NVRM_TOOL_SCHEMA, 1, &none), 0);
	/* negative: two modes, a schema with a backend */
	CHECK_EQ(nvrm_tool_modes_fit("t", NVRM_TOOL_JSONL, 2, &none), -1);
	CHECK_EQ(nvrm_tool_modes_fit("t", NVRM_TOOL_SCHEMA, 1, &fake), -1);
}

/* Run nvrm_tool_open in a child: it enters capability mode for good. */
static int
open_in_child(const char *backend, int *code_ok, int *msg_ok)
{
	nvrm_enum_opts opts = { .backend = backend };
	nvrm_ctx *ctx = NULL;
	const char *code = NULL;
	char msg[256] = "";
	int st, rc;
	pid_t pid;

	fflush(stdout);
	pid = fork();
	if (pid == 0) {
		rc = nvrm_tool_open(&ctx, &opts, "tool", &code, msg,
		    sizeof(msg));
		if (rc == 0) {
			unsigned n = nvrm_device_count(ctx);

			nvrm_close(ctx);
			_exit(n > 0 ? 0 : 3);
		}
		_exit((code != NULL && code[0] != '\0' ? 10 : 0) +
		    (msg[0] != '\0' ? 20 : 0) + 1);
	}
	CHECK(pid > 0);
	if (pid < 0)
		return (-1);
	CHECK_EQ(waitpid(pid, &st, 0), pid);
	rc = WIFEXITED(st) ? WEXITSTATUS(st) : 255;
	*code_ok = rc >= 11;
	*msg_ok = rc == 31 || rc == 21;
	return (rc);
}

static void
test_open(void)
{
	int code_ok, msg_ok, rc;

	setenv("NVRM_FAKE_PROFILE", "discrete", 1);
	/* positive: the fake backend opens, enters capability mode, refreshes */
	rc = open_in_child("fake", &code_ok, &msg_ok);
	CHECK_EQ(rc, 0);
	/* negative: an unknown backend fails with a machine id and a message
	 * that does not name the --backend hint (a backend was asked for) */
	rc = open_in_child("no-such-backend", &code_ok, &msg_ok);
	CHECK_EQ(rc, 31);
	CHECK(code_ok);
	CHECK(msg_ok);
}

static char *
capture(void (*fn)(FILE *), size_t *len)
{
	char *buf = NULL;
	FILE *fp = open_memstream(&buf, len);

	CHECK(fp != NULL);
	if (fp == NULL)
		return (NULL);
	fn(fp);
	fclose(fp);
	return (buf);
}

static void
schema_common(FILE *fp)
{
	nvrm_json_schema_common(fp);
}

static void
test_schema_common(void)
{
	size_t len = 0;
	char *buf = capture(schema_common, &len);

	if (buf == NULL)
		return;
	/* positive: the enums, the unavailable shape and the versions */
	CHECK(strstr(buf, "\"source\": { \"enum\": [") != NULL);
	CHECK(strstr(buf, "\"reason_id\": { \"enum\": [") != NULL);
	CHECK(strstr(buf, "\"unavailable\": {") != NULL);
	CHECK(strstr(buf, "\"version_part\": {") != NULL);
	CHECK(strstr(buf, "\"versions\": {") != NULL);
	/* negative: it is a fragment of the $defs, not a whole schema, and it
	 * carries nothing of either tool */
	CHECK(strstr(buf, "\"$schema\"") == NULL);
	CHECK(strstr(buf, "\"group_") == NULL);
	CHECK(len > 0 && buf[len - 1] == '\n');
	free(buf);
}

static void
test_put_versions(void)
{
	nvrm_enum_opts o = { .backend = "fake" };
	nvrm_ctx *ctx;
	char err[200], *buf = NULL;
	size_t len = 0;
	FILE *fp;

	setenv("NVRM_FAKE_PROFILE", "discrete", 1);
	CHECK_EQ(nvrm_enumerate(&ctx, &o, err, sizeof(err)), NVRM_OK);
	fp = open_memstream(&buf, &len);
	CHECK(fp != NULL);
	if (fp == NULL) {
		nvrm_close(ctx);
		return;
	}
	nvrm_json_put_versions(ctx, fp);
	fclose(fp);
	/* positive: the six versions, in an object, each with integer parts */
	CHECK(buf[0] == ',');
	CHECK(strstr(buf, ",\"versions\":{\"driver\":") == buf);
	CHECK(strstr(buf, "\"rm_api\":") != NULL);
	CHECK(strstr(buf, "\"built_for\":") != NULL);
	CHECK(strstr(buf, "\"library\":") != NULL);
	CHECK(strstr(buf, "\"library_symbols\":") != NULL);
	CHECK(strstr(buf, "\"schema\":") != NULL);
	CHECK(strstr(buf, "\"major\":") != NULL);
	CHECK(buf[len - 1] == '}');
	/* negative: nothing of the head in it */
	CHECK(strstr(buf, "\"kind\"") == NULL);
	CHECK(strstr(buf, "\"backend\"") == NULL);
	free(buf);
	nvrm_close(ctx);
}

static void
schema_u64(FILE *fp)
{
	nvrm_json_schema_value(fp, "u64", "{ \"type\": \"integer\" }", 0);
}

static void
schema_list(FILE *fp)
{
	nvrm_json_schema_value(fp, "list", NULL, 1);
}

static void
test_schema_value(void)
{
	size_t len = 0;
	char *buf = capture(schema_u64, &len);

	if (buf == NULL)
		return;
	/* positive: the named shape, a number or an unavailable reason */
	CHECK(strstr(buf, "    \"u64\": {") == buf);
	CHECK(strstr(buf, "\"value\": { \"type\": \"integer\" },") != NULL);
	CHECK(strstr(buf, "{ \"$ref\": \"#/$defs/unavailable\" }") != NULL);
	/* negative: a number shape is not an array shape */
	CHECK(strstr(buf, "\"array\"") == NULL);
	free(buf);
	buf = capture(schema_list, &len);
	if (buf == NULL)
		return;
	CHECK(strstr(buf, "    \"list\": {") == buf);
	CHECK(strstr(buf, "\"type\": \"array\"") != NULL);
	CHECK(strstr(buf, "\"value\": { \"type\": \"integer\" }") == NULL);
	free(buf);
}

static void
schema_group_one(FILE *fp)
{
	nvrm_json_schema_group_begin(fp, "g");
	nvrm_json_schema_group_name(fp, 0, "a");
	nvrm_json_schema_group_name(fp, 1, "b");
	nvrm_json_schema_group_props(fp);
	nvrm_json_schema_group_prop(fp, 0, "a", "u64", "first");
	nvrm_json_schema_group_prop(fp, 1, "b", "text", "second");
	nvrm_json_schema_group_end(fp);
}

static void
schema_group_empty(FILE *fp)
{
	nvrm_json_schema_group_begin(fp, "e");
	nvrm_json_schema_group_props(fp);
	nvrm_json_schema_group_end(fp);
}

static void
test_schema_group(void)
{
	size_t len = 0;
	char *buf = capture(schema_group_one, &len);

	if (buf == NULL)
		return;
	/* positive: names separated, properties separated, closed */
	CHECK(strstr(buf, "    \"group_g\": {") == buf);
	CHECK(strstr(buf, "\"required\": [\"a\", \"b\"],") != NULL);
	CHECK(strstr(buf, "\"a\": { \"$ref\": \"#/$defs/u64\", "
	    "\"description\": \"first\" },\n") != NULL);
	CHECK(strstr(buf, "\"b\": { \"$ref\": \"#/$defs/text\"") != NULL);
	CHECK(strstr(buf, "\n      }\n    },\n") != NULL);
	free(buf);
	/* negative: a group with no names has an empty list and no property */
	buf = capture(schema_group_empty, &len);
	if (buf == NULL)
		return;
	CHECK(strstr(buf, "\"required\": [],") != NULL);
	CHECK(strstr(buf, "$ref") == NULL);
	CHECK(strstr(buf, ", \"") == NULL);
	free(buf);
}

int
main(void)
{
	test_option_positive();
	test_option_negative();
	test_modes_fit();
	test_open();
	test_schema_common();
	test_put_versions();
	test_schema_value();
	test_schema_group();
	return (t_done("tool_test"));
}
