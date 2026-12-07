/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_json_schema.c - the JSON schema of the output of nvrm-info, generated
 * from the field table.  It describes what the emitter of nvrm_json.c writes:
 * the two change together, and the suite validates every output against it.
 * Every function returns 0, or -1 when the stream failed.
 */

#include <stdio.h>
#include <string.h>

#include "nvrm_json_priv.h"

/* ---- schema generator -------------------------------------------------- */

void
nvrm_json_schema_value(FILE *fp, const char *name, const char *vtype,
    int is_list)
{
	fprintf(fp, "    \"%s\": {\n      \"oneOf\": [\n"
	    "        {\n"
	    "          \"type\": \"object\",\n"
	    "          \"additionalProperties\": false,\n"
	    "          \"required\": [\"available\", \"value\", \"source\"],\n"
	    "          \"properties\": {\n"
	    "            \"available\": { \"const\": true },\n", name);
	if (is_list)
		fputs("            \"value\": { \"type\": \"array\", "
		    "\"items\": { \"type\": \"integer\", \"minimum\": 0 } },\n",
		    fp);
	else
		fprintf(fp, "            \"value\": %s,\n", vtype);
	fputs("            \"source\": { \"$ref\": \"#/$defs/source\" }\n"
	    "          }\n"
	    "        },\n"
	    "        { \"$ref\": \"#/$defs/unavailable\" }\n"
	    "      ]\n"
	    "    },\n", fp);
}

/* The opening of one group of values, up to the list of its names. */
void
nvrm_json_schema_group_begin(FILE *fp, const char *group)
{
	fprintf(fp, "    \"group_%s\": {\n"
	    "      \"type\": \"object\",\n"
	    "      \"additionalProperties\": false,\n"
	    "      \"required\": [", group);
}

/* A name in the required list (n counts from 0). */
void
nvrm_json_schema_group_name(FILE *fp, unsigned n, const char *name)
{
	fprintf(fp, "%s\"%s\"", n != 0 ? ", " : "", name);
}

/* The end of the required list and the start of the properties. */
void
nvrm_json_schema_group_props(FILE *fp)
{
	fputs("],\n      \"properties\": {\n", fp);
}

/* One property of a group: a reference to a shape, and what it is. */
void
nvrm_json_schema_group_prop(FILE *fp, unsigned n, const char *name,
    const char *ref, const char *desc)
{
	fprintf(fp, "%s        \"%s\": { \"$ref\": \"#/$defs/%s\", "
	    "\"description\": \"%s\" }", n != 0 ? ",\n" : "", name, ref, desc);
}

/* The closing of the group. */
void
nvrm_json_schema_group_end(FILE *fp)
{
	fputs("\n      }\n    },\n", fp);
}

/* The JSON schema of a field: the shape of its value.  A chip family value
 * (the family of a GPU) has a schema of its own, which pins the names it
 * may carry; every other value has the shape of its kind.  The decision is
 * the kind of the field and its flag, never its name: a field named
 * "family" in another group is a string like any other. */
const char *
nvrm_field_schema(const nvrm_field *f)
{
	if (f->chip_family)
		return ("chip_family");
	switch (f->kind) {
	case NVRM_K_U64:
		return ("u64");
	case NVRM_K_STR:
		return ("text");
	case NVRM_K_LIST:
		return ("list");
	default:
		return ("version");
	}
}

static void
schema_group(FILE *fp, const char *group)
{
	unsigned i, n = 0;

	nvrm_json_schema_group_begin(fp, group);
	for (i = 0; i < nvrm_nfields; i++)
		if (strcmp(nvrm_fields[i].group, group) == 0)
			nvrm_json_schema_group_name(fp, n++,
			    nvrm_fields[i].name);
	nvrm_json_schema_group_props(fp);
	for (i = 0, n = 0; i < nvrm_nfields; i++) {
		const nvrm_field *f = &nvrm_fields[i];

		if (strcmp(f->group, group) != 0)
			continue;
		nvrm_json_schema_group_prop(fp, n++, f->name,
		    nvrm_field_schema(f), f->desc);
	}
	nvrm_json_schema_group_end(fp);
}

/* The enums, the unavailable shape and the version shapes both schemas share.
 * */
void
nvrm_json_schema_common(FILE *fp)
{
	unsigned i;

	fputs("    \"source\": { \"enum\": [", fp);
	for (i = 0; i < NVRM_S__COUNT; i++)
		fprintf(fp, "%s\"%s\"", i != 0 ? ", " : "",
		    nvrm_source_name(i));
	fputs("] },\n    \"reason_id\": { \"enum\": [", fp);
	for (i = 1; i < NVRM_R__COUNT; i++)
		fprintf(fp, "%s\"%s\"", i != 1 ? ", " : "", nvrm_reason_id(i));
	fputs("] },\n"
	    "    \"unavailable\": {\n"
	    "      \"type\": \"object\",\n"
	    "      \"additionalProperties\": false,\n"
	    "      \"required\": [\"available\", \"reason_id\", \"reason\", "
	    "\"source\"],\n"
	    "      \"properties\": {\n"
	    "        \"available\": { \"const\": false },\n"
	    "        \"reason_id\": { \"$ref\": \"#/$defs/reason_id\" },\n"
	    "        \"reason\": { \"type\": \"string\" },\n"
	    "        \"source\": { \"$ref\": \"#/$defs/source\" }\n"
	    "      }\n"
	    "    },\n", fp);
	fputs("    \"version_part\": { \"type\": \"integer\", \"minimum\": 0, "
	    "\"maximum\": 4294967295 },\n"
	    "    \"version\": {\n"
	    "      \"oneOf\": [\n"
	    "        {\n"
	    "          \"type\": \"object\",\n"
	    "          \"additionalProperties\": false,\n"
	    "          \"required\": [\"available\", \"string\", \"major\", "
	    "\"minor\", \"patch\", \"parts\", \"source\"],\n"
	    "          \"properties\": {\n"
	    "            \"available\": { \"const\": true },\n"
	    "            \"string\": { \"type\": \"string\" },\n"
	    "            \"major\": { \"$ref\": \"#/$defs/version_part\" },\n"
	    "            \"minor\": { \"$ref\": \"#/$defs/version_part\" },\n"
	    "            \"patch\": { \"$ref\": \"#/$defs/version_part\" },\n"
	    "            \"parts\": { \"type\": \"array\", \"minItems\": 1, "
	    "\"maxItems\": 6, \"items\": { \"$ref\": "
	    "\"#/$defs/version_part\" } },\n"
	    "            \"suffix\": { \"type\": \"string\" },\n"
	    "            \"source\": { \"$ref\": \"#/$defs/source\" }\n"
	    "          }\n"
	    "        },\n"
	    "        {\n"
	    "          \"type\": \"object\",\n"
	    "          \"additionalProperties\": false,\n"
	    "          \"required\": [\"available\", \"string\", "
	    "\"reason_id\", \"reason\", \"source\"],\n"
	    "          \"properties\": {\n"
	    "            \"available\": { \"const\": false },\n"
	    "            \"string\": { \"type\": \"string\" },\n"
	    "            \"reason_id\": { \"$ref\": \"#/$defs/reason_id\" },\n"
	    "            \"reason\": { \"type\": \"string\" },\n"
	    "            \"source\": { \"$ref\": \"#/$defs/source\" }\n"
	    "          }\n"
	    "        }\n"
	    "      ]\n"
	    "    },\n"
	    "    \"versions\": {\n"
	    "      \"type\": \"object\",\n"
	    "      \"additionalProperties\": false,\n"
	    "      \"required\": [\"driver\", \"rm_api\", \"built_for\", "
	    "\"library\", \"library_symbols\", \"schema\"],\n"
	    "      \"properties\": {\n"
	    "        \"driver\": { \"$ref\": \"#/$defs/version\" },\n"
	    "        \"rm_api\": { \"$ref\": \"#/$defs/version\" },\n"
	    "        \"built_for\": { \"$ref\": \"#/$defs/version\" },\n"
	    "        \"library\": { \"$ref\": \"#/$defs/version\" },\n"
	    "        \"library_symbols\": { \"$ref\": \"#/$defs/version\" },\n"
	    "        \"schema\": { \"$ref\": \"#/$defs/version\" }\n"
	    "      }\n"
	    "    },\n", fp);
}

/* The header of the schema, the enums and the unavailable shape. */
static void
schema_prelude(FILE *fp)
{
	fprintf(fp, "{\n"
	    "  \"$schema\": \"https://json-schema.org/draft/2020-12/schema\",\n"
	    "  \"$id\": \"urn:cloudbsd:nvrm:schema:%s\",\n"
	    "  \"title\": \"nvrm-info output, major version %d, minor %d\",\n"
	    "  \"description\": \"One schema for every nvrm-info mode: "
	    "--json prints one document; --jsonl prints a header, one device "
	    "per line and an end record; a failure prints an error. Major 2 "
	    "names the chip family of a GPU by its chip family and pins those "
	    "names; the documents of major 1 (with the older generation "
	    "names) are described by nvrm-info-1.schema.json. Generated by "
	    "nvrm-info --schema from the library's field table; do not edit.\",\n"
	    "  \"oneOf\": [\n"
	    "    { \"$ref\": \"#/$defs/document\" },\n"
	    "    { \"$ref\": \"#/$defs/header\" },\n"
	    "    { \"$ref\": \"#/$defs/device_record\" },\n"
	    "    { \"$ref\": \"#/$defs/end\" },\n"
	    "    { \"$ref\": \"#/$defs/error\" }\n"
	    "  ],\n"
	    "  \"$defs\": {\n", SCHEMA_ID, SCHEMA_MAJOR, SCHEMA_MINOR);
	nvrm_json_schema_common(fp);
}

/* The three value shapes, the capability flag and the field groups. */
static void
schema_values(FILE *fp)
{
	const nvrm_family *rows;
	unsigned i, j, n, nrows;

	rows = nvrm_family_rows(&nrows);

	nvrm_json_schema_value(fp, "u64",
	    "{ \"type\": \"integer\", \"minimum\": 0 }", 0);
	nvrm_json_schema_value(fp, "text", "{ \"type\": \"string\" }", 0);
	nvrm_json_schema_value(fp, "list", NULL, 1);
	/*
	 * The chip family of a GPU: the name of the row of the chip family
	 * table that matched it, so the schema pins the names it may carry
	 * and a name from an older interface is refused.  A family with
	 * more than one row (one family has a row for the data centre chip
	 * and one for the rest) is named once.
	 */
	fputs("    \"chip_family\": {\n"
	    "      \"oneOf\": [\n"
	    "        {\n"
	    "          \"type\": \"object\",\n"
	    "          \"additionalProperties\": false,\n"
	    "          \"required\": [\"available\", \"value\", \"source\"],\n"
	    "          \"properties\": {\n"
	    "            \"available\": { \"const\": true },\n"
	    "            \"value\": { \"enum\": [", fp);
	for (i = 0, n = 0; i < nrows; i++) {
		for (j = 0; j < i; j++)
			if (strcmp(rows[j].name,
			    rows[i].name) == 0)
				break;
		if (j < i)
			continue;	/* already named */
		fprintf(fp, "%s\"%s\"", n++ != 0 ? ", " : "",
		    rows[i].name);
	}
	fputs("] },\n"
	    "            \"source\": { \"$ref\": \"#/$defs/source\" }\n"
	    "          }\n"
	    "        },\n"
	    "        { \"$ref\": \"#/$defs/unavailable\" }\n"
	    "      ]\n"
	    "    },\n", fp);
	fputs("    \"capability\": {\n"
	    "      \"oneOf\": [\n"
	    "        {\n"
	    "          \"type\": \"object\",\n"
	    "          \"additionalProperties\": false,\n"
	    "          \"required\": [\"index\", \"name\", \"available\", "
	    "\"value\", \"source\"],\n"
	    "          \"properties\": {\n"
	    "            \"index\": { \"type\": \"integer\", \"minimum\": 0 },\n"
	    "            \"name\": { \"type\": \"string\" },\n"
	    "            \"available\": { \"const\": true },\n"
	    "            \"value\": { \"type\": \"boolean\" },\n"
	    "            \"source\": { \"$ref\": \"#/$defs/source\" }\n"
	    "          }\n"
	    "        },\n"
	    "        {\n"
	    "          \"type\": \"object\",\n"
	    "          \"additionalProperties\": false,\n"
	    "          \"required\": [\"index\", \"name\", \"available\", "
	    "\"reason_id\", \"reason\", \"source\"],\n"
	    "          \"properties\": {\n"
	    "            \"index\": { \"type\": \"integer\", \"minimum\": 0 },\n"
	    "            \"name\": { \"type\": \"string\" },\n"
	    "            \"available\": { \"const\": false },\n"
	    "            \"reason_id\": { \"$ref\": \"#/$defs/reason_id\" },\n"
	    "            \"reason\": { \"type\": \"string\" },\n"
	    "            \"source\": { \"$ref\": \"#/$defs/source\" }\n"
	    "          }\n"
	    "        }\n"
	    "      ]\n"
	    "    },\n", fp);
	for (i = 0; i < nvrm_ngroups; i++)
		schema_group(fp, nvrm_group_names[i]);
}

/* One device: groups, capabilities, decorators. */
static void
schema_device(FILE *fp)
{
	unsigned i;

	fprintf(fp, "    \"device\": {\n"
	    "      \"type\": \"object\",\n"
	    "      \"additionalProperties\": false,\n"
	    "      \"required\": [\"index\"");
	for (i = 0; i < nvrm_ngroups; i++)
		fprintf(fp, ", \"%s\"", nvrm_group_names[i]);
	fputs(", \"capabilities\", \"decorators\"],\n"
	    "      \"properties\": {\n"
	    "        \"index\": { \"type\": \"integer\", \"minimum\": 0 },\n",
	        fp);
	for (i = 0; i < nvrm_ngroups; i++)
		fprintf(fp,
		    "        \"%s\": { \"$ref\": \"#/$defs/group_%s\" },\n",
		    nvrm_group_names[i], nvrm_group_names[i]);
	/* The capability flags are pinned by position: index i is the name
	 * nvrm_cap_name(i), as a constant, so a rename or a reorder is a
	 * schema change and not a silent one. */
	fprintf(fp, "        \"capabilities\": {\n"
	    "          \"type\": \"array\",\n"
	    "          \"minItems\": %d,\n"
	    "          \"maxItems\": %d,\n"
	    "          \"prefixItems\": [\n", NVRM_NCAPS_ALL, NVRM_NCAPS_ALL);
	for (i = 0; i < NVRM_NCAPS_ALL; i++)
		fprintf(fp, "            { \"$ref\": \"#/$defs/capability\", "
		    "\"properties\": { \"index\": { \"const\": %u }, "
		    "\"name\": { \"const\": \"%s\" } } }%s\n", i,
		    nvrm_cap_name(i), i + 1 != NVRM_NCAPS_ALL ? "," : "");
	fprintf(fp, "          ]\n"
	    "        },\n"
	    "        \"decorators\": {\n"
	    "          \"type\": \"array\",\n"
	    "          \"maxItems\": %d,\n"
	    "          \"items\": { \"type\": \"string\" }\n"
	    "        }\n"
	    "      }\n"
	    "    },\n", NVRM_MAX_DECORATORS);
}

/* The document, header and device records. */
static void
schema_documents(FILE *fp)
{
	fprintf(fp, "    \"document\": {\n"
	    "      \"type\": \"object\",\n"
	    "      \"additionalProperties\": false,\n"
	    "      \"required\": [\"schema\", \"schema_minor\", \"kind\", "
	    "\"backend\", \"built_for_rm_version\", \"running_rm_version\", "
	    "\"versions\", \"devices\"],\n"
	    "      \"properties\": {\n"
	    "        \"schema\": { \"const\": \"%s\" },\n"
	    "        \"schema_minor\": { \"const\": %d },\n"
	    "        \"kind\": { \"const\": \"document\" },\n"
	    "        \"backend\": { \"type\": \"string\" },\n"
	    "        \"built_for_rm_version\": { \"type\": \"string\" },\n"
	    "        \"running_rm_version\": { \"$ref\": \"#/$defs/text\" },\n"
	    "        \"versions\": { \"$ref\": \"#/$defs/versions\" },\n"
	    "        \"devices\": {\n"
	    "          \"type\": \"array\",\n"
	    "          \"minItems\": 0,\n"
	    "          \"maxItems\": %d,\n"
	    "          \"items\": { \"$ref\": \"#/$defs/device\" }\n"
	    "        }\n"
	    "      }\n"
	    "    },\n", SCHEMA_ID, SCHEMA_MINOR, NVRM_MAX_GPUS);
	fprintf(fp, "    \"header\": {\n"
	    "      \"type\": \"object\",\n"
	    "      \"additionalProperties\": false,\n"
	    "      \"required\": [\"schema\", \"schema_minor\", \"kind\", "
	    "\"backend\", \"built_for_rm_version\", \"running_rm_version\", "
	    "\"versions\"],\n"
	    "      \"properties\": {\n"
	    "        \"schema\": { \"const\": \"%s\" },\n"
	    "        \"schema_minor\": { \"const\": %d },\n"
	    "        \"kind\": { \"const\": \"header\" },\n"
	    "        \"backend\": { \"type\": \"string\" },\n"
	    "        \"built_for_rm_version\": { \"type\": \"string\" },\n"
	    "        \"running_rm_version\": { \"$ref\": \"#/$defs/text\" },\n"
	    "        \"versions\": { \"$ref\": \"#/$defs/versions\" }\n"
	    "      }\n"
	    "    },\n", SCHEMA_ID, SCHEMA_MINOR);
	fprintf(fp, "    \"device_record\": {\n"
	    "      \"type\": \"object\",\n"
	    "      \"additionalProperties\": false,\n"
	    "      \"required\": [\"schema\", \"schema_minor\", \"kind\", "
	    "\"device\"],\n"
	    "      \"properties\": {\n"
	    "        \"schema\": { \"const\": \"%s\" },\n"
	    "        \"schema_minor\": { \"const\": %d },\n"
	    "        \"kind\": { \"const\": \"device\" },\n"
	    "        \"device\": { \"$ref\": \"#/$defs/device\" }\n"
	    "      }\n"
	    "    },\n", SCHEMA_ID, SCHEMA_MINOR);
}

/* The end and error records, and the close of the schema. */
static void
schema_closing(FILE *fp)
{
	unsigned i;

	fprintf(fp, "    \"end\": {\n"
	    "      \"type\": \"object\",\n"
	    "      \"additionalProperties\": false,\n"
	    "      \"required\": [\"schema\", \"schema_minor\", \"kind\", "
	    "\"count\"],\n"
	    "      \"properties\": {\n"
	    "        \"schema\": { \"const\": \"%s\" },\n"
	    "        \"schema_minor\": { \"const\": %d },\n"
	    "        \"kind\": { \"const\": \"end\" },\n"
	    "        \"count\": { \"type\": \"integer\", \"minimum\": 0 }\n"
	    "      }\n"
	    "    },\n", SCHEMA_ID, SCHEMA_MINOR);
	fprintf(fp, "    \"error\": {\n"
	    "      \"type\": \"object\",\n"
	    "      \"additionalProperties\": false,\n"
	    "      \"required\": [\"schema\", \"schema_minor\", \"kind\", "
	    "\"error\"],\n"
	    "      \"properties\": {\n"
	    "        \"schema\": { \"const\": \"%s\" },\n"
	    "        \"schema_minor\": { \"const\": %d },\n"
	    "        \"kind\": { \"const\": \"error\" },\n"
	    "        \"error\": {\n"
	    "          \"type\": \"object\",\n"
	    "          \"additionalProperties\": false,\n"
	    "          \"required\": [\"code\", \"message\"],\n"
	    "          \"properties\": {\n"
	    "            \"code\": { \"enum\": [", SCHEMA_ID, SCHEMA_MINOR);
	for (i = 1; i < NVRM_E__COUNT; i++)
		fprintf(fp, "%s\"%s\"", i != 1 ? ", " : "", nvrm_error_id(i));
	fputs("] },\n"
	    "            \"message\": { \"type\": \"string\" }\n"
	    "          }\n"
	    "        }\n"
	    "      }\n"
	    "    }\n"
	    "  }\n"
	    "}\n", fp);
}

int
nvrm_json_schema(FILE *fp)
{
	schema_prelude(fp);
	schema_values(fp);
	schema_device(fp);
	schema_documents(fp);
	schema_closing(fp);
	if (fflush(fp) != 0 || (ferror)(fp))
		return (-1);
	return (0);
}
