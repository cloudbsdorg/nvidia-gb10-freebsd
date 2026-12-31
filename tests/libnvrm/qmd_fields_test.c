/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * qmd_fields_test.c - the launch layouts of every compute class the library
 * serves, field by field against the table qmd_fields.tab: the table holds
 * the name and the bit range each field has in the public class header of the
 * class (MIT notice, pinned revision and SHA-256 in the table), and
 * qmd_fields_check.sh proves the table against those headers.  Here the table is proved
 * against the library: a field in the library that the table does not list,
 * a field the table lists that the library lacks, a position, a name, a
 * stride, a shift or a version that differs is a failure.  The values the
 * encoder writes for the fields that carry an enumerated value are read back
 * from a launch description.  Lines the table marks "unproven" are printed,
 * they are not checks.
 * Built with the library sources; run: qmd_fields_test TABLE.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvrm_internal.h"
#include "nvrm_cs.h"
#include "qmd_layout.h"
#include "t.h"
#include "fault_calloc.h"

#define MAX_LINE	256
#define MAX_TOKENS	12
#define MAX_LAYOUTS	8
#define MAX_CLASSES	4
#define NAME_BYTES	40
#define CB_STRIDE_BITS	64U
#define ROLE_NONE	(-1)
#define PROBE_GPRS	40U
#define PROBE_BARRIERS	3U
#define PROBE_CBUF_VA	0x30000000ULL
#define PROBE_CBUF_BYTES 0x100U
#define PROBE_CODE_VA	0x20000000ULL

/* The roles of a layout, in the order of the table's role names. */
enum role {
	R_MAJOR, R_MINOR, R_CALL_LIMIT, R_GLOBAL_CACHE, R_TYPE, R_GROUP,
	R_PROGRAM_LO, R_PROGRAM_HI, R_GRID0, R_GRID1, R_GRID2, R_THREADS0,
	R_THREADS1, R_THREADS2, R_REGISTERS, R_BARRIERS, R_SHARED, R_MIN_SM,
	R_MAX_SM, R_TARGET_SM, R_CB_LO, R_CB_HI, R_CB_SIZE, R_CB_VALID, R_LOCAL_LOW,
	R_LOCAL_HIGH, R_COUNT
};

static const char *const role_names[R_COUNT] = {
	"major", "minor", "call_limit", "global_cache", "type", "group",
	"program_lo", "program_hi", "grid0", "grid1", "grid2", "threads0",
	"threads1", "threads2", "registers", "barriers", "shared", "min_sm",
	"max_sm", "target_sm", "cb_lo", "cb_hi", "cb_size", "cb_valid",
	"local_low", "local_high"
};

struct layout_rec {
	char id[NAME_BYTES];
	unsigned major, minor, nclasses;
	uint32_t classes[MAX_CLASSES];
	int listed[R_COUNT];
};

static struct layout_rec layouts[MAX_LAYOUTS];
static unsigned nlayouts;
static unsigned unproven_lines;

static int
role_find(const char *name)
{
	int r;

	for (r = 0; r < R_COUNT; r++)
		if (strcmp(role_names[r], name) == 0)
			return (r);
	return (ROLE_NONE);
}

static const nvrm_qmd_field *
role_field(const nvrm_qmd_layout *l, int role)
{
	const nvrm_qmd_field *table[R_COUNT] = {
		&l->major, &l->minor, &l->call_limit, &l->global_cache,
		&l->type, &l->group, &l->program_lo, &l->program_hi,
		&l->grid[0], &l->grid[1], &l->grid[2], &l->threads[0],
		&l->threads[1], &l->threads[2], &l->registers, &l->barriers,
		&l->shared, &l->min_sm, &l->max_sm, &l->target_sm, &l->cb_lo,
		&l->cb_hi, &l->cb_size, &l->cb_valid, &l->local_low, &l->local_high
	};

	return (table[role]);
}

static struct layout_rec *
layout_find(const char *id)
{
	unsigned i;

	for (i = 0; i < nlayouts; i++)
		if (strcmp(layouts[i].id, id) == 0)
			return (&layouts[i]);
	return (NULL);
}

/* The shift a field name carries: SHIFTED<n> at its end, else none. */
static unsigned
name_shift(const char *name)
{
	const char *p = strstr(name, "_SHIFTED");

	return (p == NULL ? 0 : (unsigned)strtoul(p + strlen("_SHIFTED"), NULL, 10));
}

static unsigned
role_shift(const nvrm_qmd_layout *l, int role)
{
	switch (role) {
	case R_PROGRAM_LO: case R_PROGRAM_HI:
		return (l->program_shift);
	case R_SHARED:
		return (l->shared_shift);
	case R_LOCAL_LOW: case R_LOCAL_HIGH:
		return (l->local_shift);
	case R_CB_LO: case R_CB_HI:
		return (l->cb_shift);
	case R_CB_SIZE:
		return (NVRM_QMD_CBUF_SIZE_SHIFT);
	default:
		return (0);
	}
}

static unsigned
role_stride(const nvrm_qmd_layout *l, int role)
{
	switch (role) {
	case R_CB_LO: case R_CB_HI: case R_CB_SIZE:
		return (cb_field(*role_field(l, role), 1, CB_STRIDE_BITS).lo -
		    role_field(l, role)->lo);
	case R_CB_VALID:
		return (l->valid_stride);
	default:
		return (0);
	}
}

/* One field of the table against every class of its layout. */
static void
check_field(const struct layout_rec *rec, int role, const char *name,
    unsigned hi, unsigned lo, unsigned stride)
{
	unsigned c;

	for (c = 0; c < rec->nclasses; c++) {
		const nvrm_cs_class *row = nvrm_cs_class_find(rec->classes[c]);
		const nvrm_qmd_field *f;

		CHECK(row != NULL);
		if (row == NULL)
			continue;
		f = role_field(row->layout, role);
		CHECK(f->name != NULL);
		if (f->name == NULL)
			continue;
		if (strcmp(f->name, name) != 0 || f->hi != hi || f->lo != lo)
			printf("FAIL %s class %#x %s: library %s %u:%u, header "
			    "%s %u:%u\n", rec->id, rec->classes[c],
			    role_names[role], f->name, f->hi, f->lo, name, hi,
			    lo);
		CHECK_STR(f->name, name);
		CHECK_EQ(f->hi, hi);
		CHECK_EQ(f->lo, lo);
		CHECK_EQ(role_stride(row->layout, role), stride);
		CHECK_EQ(role_shift(row->layout, role), name_shift(name));
	}
}

static void
read_layout(char *const *tok, int n)
{
	struct layout_rec *rec;
	int i;

	CHECK(n >= 5 && nlayouts < MAX_LAYOUTS);
	if (n < 5 || nlayouts >= MAX_LAYOUTS)
		return;
	rec = &layouts[nlayouts++];
	snprintf(rec->id, sizeof(rec->id), "%s", tok[1]);
	rec->major = (unsigned)strtoul(tok[2], NULL, 10);
	rec->minor = (unsigned)strtoul(tok[3], NULL, 10);
	for (i = 4; i < n && rec->nclasses < MAX_CLASSES; i++)
		rec->classes[rec->nclasses++] =
		    (uint32_t)strtoul(tok[i], NULL, 16);
	for (i = 0; i < (int)rec->nclasses; i++) {
		const nvrm_cs_class *row = nvrm_cs_class_find(rec->classes[i]);

		CHECK(row != NULL);
		if (row == NULL)
			continue;
		CHECK_EQ(row->qmd_major, rec->major);
		CHECK_EQ(row->qmd_minor, rec->minor);
	}
}

static void
read_field(char *const *tok, int n)
{
	struct layout_rec *rec = n >= 7 ? layout_find(tok[1]) : NULL;
	int role = n >= 7 ? role_find(tok[2]) : ROLE_NONE;

	CHECK(rec != NULL && role != ROLE_NONE);
	if (rec == NULL || role == ROLE_NONE)
		return;
	rec->listed[role] = 1;
	check_field(rec, role, tok[3], (unsigned)strtoul(tok[4], NULL, 10),
	    (unsigned)strtoul(tok[5], NULL, 10),
	    n >= 7 ? (unsigned)strtoul(tok[6], NULL, 10) : 0);
}

/* A field the library has and the table does not list is a field nobody
 * proved. */
static void
check_unlisted(void)
{
	unsigned i, c;
	int role;

	for (i = 0; i < nlayouts; i++)
		for (c = 0; c < layouts[i].nclasses; c++) {
			const nvrm_cs_class *row =
			    nvrm_cs_class_find(layouts[i].classes[c]);

			if (row == NULL)
				continue;
			for (role = 0; role < R_COUNT; role++) {
				if (role_field(row->layout, role)->name == NULL)
					continue;
				if (!layouts[i].listed[role])
					printf("FAIL %s class %#x: %s is in the "
					    "library and not in the table\n",
					    layouts[i].id, layouts[i].classes[c],
					    role_names[role]);
				CHECK(layouts[i].listed[role]);
			}
		}
}

/* The value a launch writes into a field, read back. */
static uint64_t
launch_value(const nvrm_cs_class *row, uint32_t cls, int role,
    unsigned cbuf_index)
{
	nvrm_compute_desc k;
	uint32_t q[NVRM_QMD_DWORDS];

	memset(&k, 0, sizeof(k));
	memset(q, 0, sizeof(q));
	k.code_va = PROBE_CODE_VA;
	k.num_gprs = PROBE_GPRS;
	k.barriers = PROBE_BARRIERS;
	k.block[0] = k.block[1] = k.block[2] = 1;
	k.grid[0] = k.grid[1] = k.grid[2] = 1;
	k.ncbufs = 1;
	k.cbufs[0].index = cbuf_index;
	k.cbufs[0].va = PROBE_CBUF_VA;
	k.cbufs[0].size = PROBE_CBUF_BYTES;
	nvrm_cs_build(row, cls, &k, q);
	if (role == R_CB_VALID)
		return (nvrm_qmd_get(q, cb_field(*role_field(row->layout, role),
		    cbuf_index, row->layout->valid_stride)));
	return (nvrm_qmd_get(q, *role_field(row->layout, role)));
}

static void
read_value(char *const *tok, int n)
{
	struct layout_rec *rec = n >= 5 ? layout_find(tok[1]) : NULL;
	int role = n >= 5 ? role_find(tok[2]) : ROLE_NONE;
	unsigned c, want = n >= 5 ? (unsigned)strtoul(tok[4], NULL, 10) : 0;

	CHECK(rec != NULL && role != ROLE_NONE);
	if (rec == NULL || role == ROLE_NONE)
		return;
	for (c = 0; c < rec->nclasses; c++) {
		const nvrm_cs_class *row = nvrm_cs_class_find(rec->classes[c]);

		CHECK(row != NULL);
		if (row != NULL)
			CHECK_EQ(launch_value(row, rec->classes[c], role, 0),
			    want);
	}
}

static void
read_line(char *line)
{
	char *tok[MAX_TOKENS], *save, *p;
	char text[MAX_LINE];
	int n = 0;

	snprintf(text, sizeof(text), "%s", line);
	text[strcspn(text, "\n")] = '\0';

	for (p = strtok_r(line, " \t\n", &save); p != NULL && n < MAX_TOKENS;
	    p = strtok_r(NULL, " \t\n", &save))
		tok[n++] = p;
	if (n == 0 || tok[0][0] == '#')
		return;
	if (strcmp(tok[0], "layout") == 0)
		read_layout(tok, n);
	else if (strcmp(tok[0], "f") == 0)
		read_field(tok, n);
	else if (strcmp(tok[0], "value") == 0)
		read_value(tok, n);
	else if (strcmp(tok[0], "unproven") == 0) {
		unproven_lines++;
		printf("unproven: %s\n", text + strlen("unproven "));
	}
}

int
main(int argc, char **argv)
{
	char line[MAX_LINE];
	FILE *fp;

	CHECK(argc == 2);
	if (argc != 2)
		return (t_done("qmd_fields_test"));
	fp = fopen(argv[1], "r");
	CHECK(fp != NULL);
	if (fp == NULL)
		return (t_done("qmd_fields_test"));
	while (fgets(line, sizeof(line), fp) != NULL)
		read_line(line);
	fclose(fp);
	CHECK(nlayouts >= 4);
	check_unlisted();
	CHECK(unproven_lines > 0);
	printf("qmd_fields_test: %u layouts, %u unproven items in the table\n",
	    nlayouts, unproven_lines);
	return (t_done("qmd_fields_test"));
}
