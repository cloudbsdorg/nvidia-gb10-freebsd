/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_main.c - the command line of drm-golden(8) (Track #2381).
 */

#include "dg.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

const struct dg_ops *dg_ops_now;
enum dg_identity dg_identity_now = DG_ID_COUNT;	/* none: not a child run */
int dg_modeset_override = -1;

#define EXIT_OK		0
#define EXIT_DIFF	1
#define EXIT_USAGE	2
#define EXIT_NO_NODE	3

static const char usage_text[] =
    "usage: drm-golden record [--json|--jsonl] --pci-busid ID\n"
    "                        [--user USER] [--seat-tool PATH] [--modeset N]\n"
    "       drm-golden compare A B\n"
    "       drm-golden --help\n"
    "\n"
    "record   record what today's nvidia-drm answers, as a golden fixture.\n"
    "         --pci-busid ID   the NVIDIA card, dddd:bb:ss.f (a pci: prefix is\n"
    "                          accepted); the /dev/dri nodes are found by this\n"
    "                          id, never by number.\n"
    "         --json           one JSON document (the default).\n"
    "         --jsonl          one JSON object per line: a header, then one\n"
    "                          record per node and identity.\n"
    "         --user USER      record the three identities: USER without a\n"
    "                          grant, USER with the seat grant, and root.  Run\n"
    "                          as root; the identity is switched through su(1),\n"
    "                          as tests/seat-drm-host/run.sh does.\n"
    "         --seat-tool PATH the display-write probe's grant and revoke\n"
    "                          (tests/seat-display-write-host); without it the\n"
    "                          granted identity is recorded as unavailable.\n"
    "         --modeset N      record as if hw.nvidiadrm.modeset were N (for a\n"
    "                          no-modeset golden); without it the knob is read.\n"
    "\n"
    "compare  compare two fixtures.  Exit 0 when they are equal, 1 when any\n"
    "         value differs; each difference prints its JSON path.\n"
    "\n"
    "Exit: 0 done, 1 compare found a difference, 2 usage, a setup problem, a\n"
    "      failed identity run or a failed seat revoke (no fixture is written).\n"
    "\n"
    "The schema is drm-golden-2 (schema/drm-golden-2.schema.json).\n";

static int
parse_identity(const char *name, enum dg_identity *out)
{
	if (strcmp(name, "ungranted") == 0)
		*out = DG_ID_UNGRANTED;
	else if (strcmp(name, "granted") == 0)
		*out = DG_ID_GRANTED;
	else if (strcmp(name, "root") == 0)
		*out = DG_ID_ROOT;
	else
		return (-1);
	return (0);
}

/* Parse the fixture at PATH into *LIST; its length, or -1 with a message. */
static long
load_fixture(const char *path, struct djv ***list)
{
	char err[128];
	long n;
	FILE *in = fopen(path, "r");

	if (in == NULL) {
		fprintf(stderr, "drm-golden: %s: %s\n", path, strerror(errno));
		return (-1);
	}
	n = djv_parse_file(in, list, err, sizeof(err));
	fclose(in);
	if (n <= 0) {
		fprintf(stderr, "drm-golden: %s: %s\n", path,
		    n == 0 ? "no JSON value" : err);
		return (-1);
	}
	return (n);
}

static size_t
diff_lists(struct djv **a, long na, struct djv **b, long nb)
{
	size_t diffs = 0;
	char path[32];
	long i;

	if (na == 1 && nb == 1)
		return (djv_diff(a[0], b[0], "$", stdout));
	if (na != nb) {
		printf("diff $[%ld].length: %ld != %ld\n", na, na, nb);
		diffs++;
	}
	for (i = 0; i < na && i < nb; i++) {
		snprintf(path, sizeof(path), "$[%ld]", i);
		diffs += djv_diff(a[i], b[i], path, stdout);
	}
	return (diffs);
}

static int
cmd_compare(const char *a_path, const char *b_path)
{
	struct djv **a = NULL, **b = NULL;
	long na, nb;
	size_t diffs;

	na = load_fixture(a_path, &a);
	if (na < 0)
		return (EXIT_USAGE);
	nb = load_fixture(b_path, &b);
	if (nb < 0) {
		djv_free_list(a, (size_t)na);
		return (EXIT_USAGE);
	}
	diffs = diff_lists(a, na, b, nb);
	djv_free_list(a, (size_t)na);
	djv_free_list(b, (size_t)nb);
	return (diffs == 0 ? EXIT_OK : EXIT_DIFF);
}

/* The options of the record command. */
struct record_opts {
	const char	*busid;
	const char	*user;
	const char	*seat_tool;
	const char	*identity;
	int		jsonl;
	int		fake;
	int		modeset;
	int		uid;
	const char	*nodes[DG_MAX_NODES];
	int		nnodes;
};

/* An option that takes a value: its value, or NULL when ARGV[*I] is not it. */
static const char *
option_value(int argc, char **argv, int *i, const char *name)
{
	if (strcmp(argv[*i], name) != 0 || *i + 1 >= argc)
		return (NULL);
	return (argv[++*i]);
}

/* One --node PATH; -2 when there are more than a recording can hold. */
static int
add_node_option(struct record_opts *o, const char *path)
{
	if (o->nnodes >= DG_MAX_NODES)
		return (-2);
	o->nodes[o->nnodes++] = path;
	return (0);
}

/* Parse one option at ARGV[*I]; 0, or -1 when it is not an option. */
static int
parse_record_option(int argc, char **argv, int *i, struct record_opts *o)
{
	const char *v;

	if (strcmp(argv[*i], "--json") == 0)
		o->jsonl = 0;
	else if (strcmp(argv[*i], "--jsonl") == 0)
		o->jsonl = 1;
	else if (strcmp(argv[*i], "--fake") == 0)
		o->fake = 1;
	else if ((v = option_value(argc, argv, i, "--pci-busid")) != NULL)
		o->busid = v;
	else if ((v = option_value(argc, argv, i, "--user")) != NULL)
		o->user = v;
	else if ((v = option_value(argc, argv, i, "--seat-tool")) != NULL)
		o->seat_tool = v;
	else if ((v = option_value(argc, argv, i, "--modeset")) != NULL)
		o->modeset = atoi(v);
	else if ((v = option_value(argc, argv, i, "--identity")) != NULL)
		o->identity = v;
	else if ((v = option_value(argc, argv, i, "--uid")) != NULL)
		o->uid = atoi(v);
	else if ((v = option_value(argc, argv, i, "--node")) != NULL)
		return (add_node_option(o, v));
	else
		return (-1);
	return (0);
}

/*
 * The hidden --identity run is the recorder's own child.  A caller must not be
 * able to label a recording with a user it is not, so the real tool accepts the
 * identity only when the effective user is the one the label names: root for
 * "root", the given uid for the others.  Whether "granted" has a seat grant is
 * not known here; the recorder that assembles a fixture is the only trusted
 * source of that label.
 */
static int
identity_permitted(const struct record_opts *o, enum dg_identity id)
{
	if (dg_ops_now->fake)
		return (1);
	if (id == DG_ID_ROOT)
		return (geteuid() == 0 && (o->uid < 0 || o->uid == 0));
	return (o->uid >= 0 && geteuid() == (uid_t)o->uid);
}

/* Hand the nodes the parent found to the child's context; 0, or -1. */
static int
load_nodes(struct dg_ctx *ctx, const struct record_opts *o)
{
	int i;

	for (i = 0; i < o->nnodes; i++) {
		if (dg_node_from_path(ctx, o->nodes[i], &ctx->nodes[i]) != 0) {
			fprintf(stderr, "drm-golden: %s is not a DRM node\n",
			    o->nodes[i]);
			return (-1);
		}
	}
	ctx->nnodes = o->nnodes;
	return (0);
}

/* One identity run of a child process: the document goes to stdout. */
static int
run_identity(struct dg_ctx *ctx, const struct record_opts *o)
{
	unsigned uid;
	struct djv *doc;

	if (parse_identity(o->identity, &ctx->identity) != 0) {
		fprintf(stderr, "drm-golden: unknown identity %s\n",
		    o->identity);
		return (EXIT_USAGE);
	}
	if (!identity_permitted(o, ctx->identity)) {
		fprintf(stderr, "drm-golden: --identity %s is refused: it is "
		    "the recorder's own child run and effective uid %u does "
		    "not match\n", o->identity, (unsigned)geteuid());
		return (EXIT_USAGE);
	}
	if (o->nnodes == 0) {
		fprintf(stderr, "drm-golden: --identity needs --node\n");
		return (EXIT_USAGE);
	}
	if (load_nodes(ctx, o) != 0)
		return (EXIT_USAGE);
	dg_identity_now = ctx->identity;
	uid = dg_identity_uid(ctx->identity,
	    o->uid >= 0 ? (unsigned)o->uid : (unsigned)getuid());
	doc = dg_record_child(ctx, uid, ctx->identity != DG_ID_UNGRANTED,
	    o->jsonl);
	if (dg_refused) {
		djv_free(doc);
		return (EXIT_USAGE);
	}
	djv_write(doc, stdout, 0);
	fputc('\n', stdout);
	djv_free(doc);
	return (EXIT_OK);
}

static int
cmd_record(int argc, char **argv)
{
	struct record_opts o;
	char busid[DG_MAX_NAME];
	int i, rc, status;
	struct dg_ctx ctx;
	struct djv *doc;

	memset(&o, 0, sizeof(o));
	o.modeset = -1;
	o.uid = -1;
	for (i = 2; i < argc; i++) {
		rc = parse_record_option(argc, argv, &i, &o);
		if (rc != 0) {
			fprintf(stderr, rc == -2 ?
			    "drm-golden: too many --node options\n" :
			    "drm-golden: unknown option %s\n", argv[i]);
			return (EXIT_USAGE);
		}
	}
	if (o.busid == NULL) {
		fprintf(stderr, "drm-golden: --pci-busid is required\n");
		return (EXIT_USAGE);
	}
	if (dg_busid_normalise(o.busid, busid, sizeof(busid)) != 0) {
		fprintf(stderr, "drm-golden: %s is not a PCI bus id "
		    "(dddd:bb:ss.f)\n", o.busid);
		return (EXIT_USAGE);
	}
	dg_backend_init(&dg_ops_now, o.fake);
	if (dg_ops_now == NULL) {
		fprintf(stderr, "drm-golden: this build has no fake ioctl "
		    "layer\n");
		return (EXIT_USAGE);
	}
	if (o.modeset >= 0)
		dg_modeset_override = o.modeset;
	memset(&ctx, 0, sizeof(ctx));
	ctx.ops = dg_ops_now;
	ctx.busid = busid;
	ctx.modeset = dg_modeset_knob();
	dg_modeset_override = o.modeset;
	if (o.identity != NULL)
		return (run_identity(&ctx, &o));

	doc = dg_record_document(&ctx, o.user, o.seat_tool, o.jsonl, &status);
	if (doc == NULL || status != 0) {
		fprintf(stderr, "drm-golden: %s\n", ctx.failure);
		if (doc != NULL)
			djv_free(doc);
		return (EXIT_USAGE);
	}
	if (o.jsonl)
		dg_document_to_jsonl(doc, stdout);
	else
		djv_write(doc, stdout, 1);
	djv_free(doc);
	return (EXIT_OK);
}

int
main(int argc, char **argv)
{
	char self[PATH_MAX];

	if (argc < 2 || strcmp(argv[1], "--help") == 0 ||
	    strcmp(argv[1], "-h") == 0) {
		fputs(usage_text, stdout);
		return (argc < 2 ? EXIT_USAGE : EXIT_OK);
	}
	dg_prog = realpath(argv[0], self) != NULL ? self : argv[0];
	if (strcmp(argv[1], "compare") == 0) {
		if (argc != 4) {
			fputs(usage_text, stderr);
			return (EXIT_USAGE);
		}
		return (cmd_compare(argv[2], argv[3]));
	}
	if (strcmp(argv[1], "record") != 0) {
		fputs(usage_text, stderr);
		return (EXIT_USAGE);
	}
	return (cmd_record(argc, argv));
}
