/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The output of cublas-conf: the table a person reads, the JSON document
 * and the JSON lines.  Both JSON forms are the schema cublas-conf/1
 * (schema/cublas-conf-1.schema.json); every version is a string and three
 * integers.
 */
#include <stdio.h>
#include <string.h>

#include "conf.h"

#define ESCAPE_CONTROL 0x20

static void
json_string(const char *s)
{
	putchar('"');
	for (; *s != '\0'; s++) {
		unsigned char ch = (unsigned char)*s;

		if (ch == '"' || ch == '\\')
			printf("\\%c", ch);
		else if (ch < ESCAPE_CONTROL)
			printf("\\u%04x", ch);
		else
			putchar(ch);
	}
	putchar('"');
}

void
conf_totals(const conf_ctx *ctx, unsigned *cases, unsigned *passed)
{
	int i;

	*cases = *passed = 0;
	for (i = 0; i < E_COUNT; i++) {
		*cases += ctx->entry[i].cases;
		*passed += ctx->entry[i].passed;
	}
}

static const char *
entry_status(const conf_entry *e)
{
	if (!e->present)
		return ("missing");
	if (e->cases == 0)
		return ("skipped");
	return (e->passed == e->cases ? "pass" : "fail");
}

void
conf_print_table(const conf_ctx *ctx)
{
	unsigned cases, passed;
	int i;

	printf("library: %s  memory: %s\n", ctx->lib_path, ctx->mem.name);
	printf("%-34s %-12s %6s %6s  %s\n", "ENTRY POINT", "KIND", "CASES",
	    "PASSED", "STATUS");
	for (i = 0; i < E_COUNT; i++) {
		const conf_entry *e = &ctx->entry[i];

		printf("%-34s %-12s %6u %6u  %s\n", e->name,
		    e->refused ? "refused" : "implemented", e->cases, e->passed,
		    entry_status(e));
		if (e->first[0] != '\0')
			printf("    first failure: %s\n", e->first);
	}
	conf_totals(ctx, &cases, &passed);
	printf("%u cases, %u passed, %u failed\n", cases, passed,
	    cases - passed);
}

static void
json_version(void)
{
	printf("{\"string\":\"%s\",\"major\":%d,\"minor\":%d,\"patch\":%d}",
	    CONF_VERSION_STRING, CONF_VERSION_MAJOR, CONF_VERSION_MINOR,
	    CONF_VERSION_PATCH);
}

static void
json_entry(const conf_entry *e)
{
	printf("{\"name\":");
	json_string(e->name);
	printf(",\"kind\":\"%s\",\"cases\":%u,\"passed\":%u,\"failed\":%u,"
	    "\"status\":\"%s\",\"first_failure\":", e->refused ? "refused" :
	    "implemented", e->cases, e->passed, e->cases - e->passed,
	    entry_status(e));
	if (e->first[0] != '\0')
		json_string(e->first);
	else
		printf("null");
	putchar('}');
}

static void
json_head(const conf_ctx *ctx, const char *kind)
{
	printf("{\"schema\":\"%s\",\"kind\":\"%s\",\"tool\":\"cublas-conf\","
	    "\"version\":", CONF_SCHEMA, kind);
	json_version();
	printf(",\"library\":");
	json_string(ctx->lib_path);
	printf(",\"memory\":");
	json_string(ctx->mem.name);
}

void
conf_print_json(const conf_ctx *ctx, int lines)
{
	unsigned cases, passed;
	int i;

	conf_totals(ctx, &cases, &passed);
	if (lines) {
		json_head(ctx, "header");
		printf("}\n");
		for (i = 0; i < E_COUNT; i++) {
			printf("{\"schema\":\"%s\",\"kind\":\"entry\",\"entry\":",
			    CONF_SCHEMA);
			json_entry(&ctx->entry[i]);
			printf("}\n");
		}
		printf("{\"schema\":\"%s\",\"kind\":\"total\",\"cases\":%u,"
		    "\"passed\":%u,\"failed\":%u,\"ok\":%s}\n", CONF_SCHEMA,
		    cases, passed, cases - passed,
		    cases == passed ? "true" : "false");
		return;
	}
	json_head(ctx, "document");
	printf(",\"entries\":[");
	for (i = 0; i < E_COUNT; i++) {
		if (i > 0)
			putchar(',');
		json_entry(&ctx->entry[i]);
	}
	printf("],\"cases\":%u,\"passed\":%u,\"failed\":%u,\"ok\":%s}\n",
	    cases, passed, cases - passed, cases == passed ? "true" : "false");
}
