/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_identity.c - the three identity runs of a phase-0 recording, for
 * drm-golden(8) (Track #2381).  A run is the same tool re-executed as one
 * identity: root directly, a user through su(1) as tests/seat-drm-host/run.sh
 * switches identity, and the granted run with the seat tool's grant before it
 * and revoke after it.  The child prints one document; the parent merges the
 * children's nodes and identities into one fixture.
 */

#include "dg.h"

#include <sys/types.h>
#include <sys/wait.h>

#include <errno.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

const char *dg_prog;

#define DG_NUM_BUF	16
#define DG_ARGV_MAX	(12 + 2 * DG_MAX_NODES)

static struct djv *
tool_version(void)
{
	struct djv *obj = djv_obj();

	djv_put_str(obj, "string", DG_VERSION_STRING);
	djv_put_int(obj, "major", DG_VERSION_MAJOR);
	djv_put_int(obj, "minor", DG_VERSION_MINOR);
	djv_put_int(obj, "patch", DG_VERSION_PATCH);
	return (obj);
}

static struct djv *
document_new(struct dg_ctx *ctx)
{
	struct djv *doc = djv_obj();

	djv_put_str(doc, "schema", DG_SCHEMA);
	djv_put_str(doc, "kind", "document");
	djv_put(doc, "tool", tool_version());
	djv_put_str(doc, "busid", ctx->busid);
	djv_put_int(doc, "modeset", ctx->modeset);
	djv_put_arr(doc, "nodes");
	return (doc);
}

/* A node entry of the document: its host facts and an empty identity list. */
static struct djv *
node_json(const struct dg_node_ref *ref)
{
	struct djv *node = djv_obj();

	djv_put_str(node, "name", ref->name);
	djv_put_str(node, "path", ref->path);
	djv_put_uint(node, "owner", ref->uid);
	djv_put_uint(node, "group", ref->gid);
	djv_put_uint(node, "mode", ref->mode);
	djv_put_arr(node, "identities");
	return (node);
}

struct djv *
dg_record_child(struct dg_ctx *ctx, unsigned uid, int granted, int jsonl)
{
	struct djv *doc = document_new(ctx);
	struct djv *node_array = djv_get(doc, "nodes");
	int i;

	(void)jsonl;	/* the child always prints one document */
	for (i = 0; i < ctx->nnodes; i++) {
		struct djv *node = node_json(&ctx->nodes[i]);

		djv_push(djv_get(node, "identities"),
		    dg_record_identity(ctx, &ctx->nodes[i], uid, granted));
		djv_push(node_array, node);
	}
	return (doc);
}

/* The uid an identity runs as: root is root, the others are the user. */
unsigned
dg_identity_uid(enum dg_identity id, unsigned user_uid)
{
	return (id == DG_ID_ROOT ? 0 : user_uid);
}

/* The command line of one identity run; returns the argument count. */
static int
child_argv(const struct dg_ctx *ctx, enum dg_identity id, unsigned uid,
    int fake, const char **argv, char *numbuf, char *uidbuf)
{
	int n = 0, i;

	snprintf(numbuf, DG_NUM_BUF, "%d", ctx->modeset);
	snprintf(uidbuf, DG_NUM_BUF, "%u", uid);
	argv[n++] = dg_prog;
	argv[n++] = "record";
	argv[n++] = "--pci-busid";
	argv[n++] = ctx->busid;
	argv[n++] = "--identity";
	argv[n++] = dg_identity_name(id);
	argv[n++] = "--modeset";
	argv[n++] = numbuf;
	argv[n++] = "--uid";
	argv[n++] = uidbuf;
	for (i = 0; i < ctx->nnodes; i++) {
		argv[n++] = "--node";
		argv[n++] = ctx->nodes[i].path;
	}
	if (fake)
		argv[n++] = "--fake";
	argv[n] = NULL;
	return (n);
}

/* The su(1) command line that runs ARGV as another user, as the seat harness
 * does; NULL when out of memory. */
static char *
su_command(const char **argv, int nargs)
{
	size_t len = 2;
	char *cmd;
	int k;

	for (k = 0; k < nargs; k++)
		len += strlen(argv[k]) + 4;
	cmd = malloc(len);
	if (cmd == NULL)
		return (NULL);
	cmd[0] = '\0';
	for (k = 0; k < nargs; k++) {
		strcat(cmd, "'");
		strcat(cmd, argv[k]);
		strcat(cmd, "' ");
	}
	return (cmd);
}

/* In the forked child: become the identity's process, never returns. */
static void
exec_child(const char **argv, int nargs, int use_su, const char *user)
{
	char *cmd;

	if (use_su) {
		cmd = su_command(argv, nargs);
		if (cmd == NULL)
			_exit(2);
		execlp("su", "su", user, "-c", cmd, (char *)NULL);
		_exit(2);
	}
	execv(dg_prog, (char *const *)argv);
	_exit(2);
}

/* Read the one document the child printed and wait for it; NULL on failure. */
static struct djv *
read_child(int fd, pid_t pid)
{
	struct djv **values = NULL;
	struct djv *doc = NULL;
	char err[128];
	int child_status;
	long parsed = -1;
	FILE *in = fdopen(fd, "r");

	if (in != NULL) {
		parsed = djv_parse_file(in, &values, err, sizeof(err));
		fclose(in);
	} else
		close(fd);
	waitpid(pid, &child_status, 0);
	if (in != NULL && WIFEXITED(child_status) &&
	    WEXITSTATUS(child_status) == 0 && parsed == 1) {
		doc = values[0];
		free(values);
		return (doc);
	}
	if (parsed > 0)
		djv_free_list(values, (size_t)parsed);
	return (NULL);
}

/* Run one identity as a child and parse the document it prints. */
static struct djv *
run_child(const struct dg_ctx *ctx, enum dg_identity id, unsigned uid,
    const char *user, int fake)
{
	const char *argv[DG_ARGV_MAX];
	char numbuf[DG_NUM_BUF], uidbuf[DG_NUM_BUF];
	int pipefd[2], nargs;
	pid_t pid;

	nargs = child_argv(ctx, id, uid, fake, argv, numbuf, uidbuf);
	if (pipe(pipefd) != 0)
		return (NULL);
	pid = fork();
	if (pid < 0) {
		close(pipefd[0]);
		close(pipefd[1]);
		return (NULL);
	}
	if (pid == 0) {
		dup2(pipefd[1], STDOUT_FILENO);
		close(pipefd[0]);
		close(pipefd[1]);
		exec_child(argv, nargs, !fake && id != DG_ID_ROOT &&
		    user != NULL, user);
	}
	close(pipefd[1]);
	return (read_child(pipefd[0], pid));
}

static int
run_seat(const char *tool, const char *verb, unsigned uid)
{
	pid_t pid;
	int status;
	char uidbuf[16];

	if (tool == NULL || tool[0] == '\0')
		return (-1);
	snprintf(uidbuf, sizeof(uidbuf), "%u", uid);
	pid = fork();
	if (pid < 0)
		return (-1);
	if (pid == 0) {
		execl(tool, tool, verb, uidbuf, (char *)NULL);
		_exit(127);
	}
	if (waitpid(pid, &status, 0) < 0)
		return (-1);
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
		return (-1);
	return (0);
}

static void
merge_child(struct djv *dst, struct djv *child)
{
	struct djv *dnodes = djv_get(dst, "nodes");
	struct djv *cnodes = djv_get(child, "nodes");
	size_t i, j;

	if (dnodes == NULL || cnodes == NULL)
		return;
	for (i = 0; i < cnodes->u.arr.n; i++) {
		struct djv *node = cnodes->u.arr.v[i];
		const char *name;
		struct djv *match = NULL;

		if (node == NULL)
			continue;
		name = djv_get_str(node, "name");
		for (j = 0; j < dnodes->u.arr.n; j++)
			if (strcmp(djv_get_str(dnodes->u.arr.v[j], "name"),
			    name) == 0) {
				match = dnodes->u.arr.v[j];
				break;
			}
		if (match == NULL) {
			/* Move the whole node into the merged document. */
			djv_push(dnodes, node);
			cnodes->u.arr.v[i] = NULL;
			continue;
		}
		{
			struct djv *cids = djv_get(node, "identities");
			struct djv *dids = djv_get(match, "identities");
			size_t k;

			for (k = 0; k < cids->u.arr.n; k++) {
				djv_push(dids, cids->u.arr.v[k]);
				cids->u.arr.v[k] = NULL;
			}
			cnodes->u.arr.v[i] = NULL;
		}
	}
}

static struct djv *
unavailable_identity(enum dg_identity id, unsigned uid, const char *reason)
{
	struct djv *obj = djv_obj();

	djv_put_str(obj, "name", dg_identity_name(id));
	djv_put_uint(obj, "uid", uid);
	djv_put_bool(obj, "granted", 0);
	djv_put_obj(obj, "open");
	djv_put_int(djv_get(obj, "open"), "rc", -2);
	djv_put_int(djv_get(obj, "open"), "errno", 0);
	djv_put_str(djv_get(obj, "open"), "errno_name", "0");
	{
		struct djv *u = djv_put_obj(obj, "unavailable");

		djv_put_str(u, "reason", reason);
	}
	djv_put_null(obj, "version");
	djv_put_null(obj, "unique");
	djv_put_arr(obj, "caps");
	djv_put_arr(obj, "client_caps");
	djv_put_null(obj, "resources");
	djv_put_arr(obj, "dumb");
	djv_put_arr(obj, "nvidia");
	djv_put_arr(obj, "legacy");
	djv_put_null(obj, "flip");
	djv_put_null(obj, "session");
	return (obj);
}

static void
add_unavailable_to_nodes(struct djv *dst, enum dg_identity id, unsigned uid,
    const char *reason)
{
	struct djv *nodes = djv_get(dst, "nodes");
	size_t i;

	if (nodes == NULL)
		return;
	for (i = 0; i < nodes->u.arr.n; i++) {
		struct djv *ids = djv_get(nodes->u.arr.v[i], "identities");

		if (ids != NULL)
			djv_push(ids, unavailable_identity(id, uid, reason));
	}
}

static void
fail(struct dg_ctx *ctx, const char *what, const char *arg)
{
	snprintf(ctx->failure, sizeof(ctx->failure), "%s%s%s", what,
	    arg != NULL ? " " : "", arg != NULL ? arg : "");
}

/* The identities this run records: the three with --user, else the caller's. */
static int
plan_identities(int with_user, enum dg_identity *plan)
{
	if (with_user) {
		plan[0] = DG_ID_UNGRANTED;
		plan[1] = DG_ID_GRANTED;
		plan[2] = DG_ID_ROOT;
		return (3);
	}
	plan[0] = getuid() == 0 ? DG_ID_ROOT : DG_ID_UNGRANTED;
	return (1);
}

/* The uid of USER, which only root can switch to; -1 when it cannot be. */
static int
resolve_user(const struct dg_ctx *ctx, const char *user, unsigned *uid)
{
	struct passwd *pw;

	if (!ctx->ops->fake && getuid() != 0)
		return (-1);
	pw = getpwnam(user);
	if (pw == NULL)
		return (-1);
	*uid = (unsigned)pw->pw_uid;
	return (0);
}

/* The document's node entries, from the nodes found once. */
static void
add_nodes(struct djv *dst, const struct dg_ctx *ctx)
{
	struct djv *nodes = djv_get(dst, "nodes");
	int i;

	for (i = 0; i < ctx->nnodes; i++)
		djv_push(nodes, node_json(&ctx->nodes[i]));
}

/*
 * One identity: its seat grant, its run, its merge and its revoke.  0 when it
 * was recorded (or honestly unavailable: no seat tool), -1 with the failure
 * set when the run or the revoke failed.
 */
static int
record_identity_run(struct dg_ctx *ctx, struct djv *dst, enum dg_identity id,
    unsigned user_uid, const char *user, const char *seat_tool)
{
	unsigned run_uid = dg_identity_uid(id, user_uid);
	struct djv *child;
	int rc = 0;

	ctx->identity = id;
	if (id == DG_ID_GRANTED && run_seat(seat_tool, "grant", user_uid) != 0) {
		add_unavailable_to_nodes(dst, id, run_uid, seat_tool == NULL ?
		    "no-seat-tool" : "seat-grant-failed");
		/* A tool that half applied the grant must not leave it. */
		if (seat_tool != NULL &&
		    run_seat(seat_tool, "revoke", user_uid) != 0) {
			fail(ctx, "the seat revoke failed after a failed grant",
			    NULL);
			return (-1);
		}
		return (0);
	}
	child = run_child(ctx, id, run_uid, user, ctx->ops->fake);
	if (child == NULL) {
		fail(ctx, "the identity run failed:", dg_identity_name(id));
		rc = -1;
	} else {
		merge_child(dst, child);
		djv_free(child);
	}
	if (id == DG_ID_GRANTED &&
	    run_seat(seat_tool, "revoke", user_uid) != 0) {
		if (rc == 0)
			fail(ctx, "the seat revoke failed after the granted run",
			    NULL);
		rc = -1;
	}
	return (rc);
}

struct djv *
dg_record_document(struct dg_ctx *ctx, const char *user, const char *seat_tool,
    int jsonl, int *status)
{
	struct djv *dst = document_new(ctx);
	enum dg_identity plan[DG_MAX_CHILDREN];
	unsigned uid = (unsigned)getuid();
	int nplan, i;

	(void)jsonl;
	*status = 2;
	if (user != NULL && resolve_user(ctx, user, &uid) != 0) {
		fail(ctx, "cannot switch to user", user);
		djv_free(dst);
		return (NULL);
	}
	ctx->nnodes = dg_find_nodes(ctx, ctx->nodes, DG_MAX_NODES);
	if (ctx->nnodes <= 0) {
		ctx->nnodes = 0;
		fail(ctx, "no /dev/dri node answers bus id", ctx->busid);
		return (dst);
	}
	add_nodes(dst, ctx);
	nplan = plan_identities(user != NULL, plan);
	for (i = 0; i < nplan; i++)
		if (record_identity_run(ctx, dst, plan[i], uid, user,
		    seat_tool) != 0)
			return (dst);
	*status = 0;
	return (dst);
}

void
dg_document_to_jsonl(const struct djv *document, FILE *out)
{
	struct djv *header = djv_obj();
	struct djv *nodes = djv_get(document, "nodes");
	size_t i, j;

	djv_put_str(header, "schema", DG_SCHEMA);
	djv_put_str(header, "kind", "header");
	djv_put(header, "tool", tool_version());
	djv_put_str(header, "busid", djv_get_str(document, "busid"));
	{
		struct djv *m = djv_get(document, "modeset");

		djv_put_int(header, "modeset",
		    m != NULL && m->type == DJV_INT ? m->u.i : 0);
	}
	{
		struct djv *ids = djv_put_arr(header, "identities");
		struct djv *first = nodes != NULL && nodes->u.arr.n > 0 ?
		    djv_get(nodes->u.arr.v[0], "identities") : NULL;

		if (first != NULL)
			for (j = 0; j < first->u.arr.n; j++)
				djv_push(ids, djv_str(djv_get_str(
				    first->u.arr.v[j], "name")));
	}
	djv_write(header, out, 0);
	fputc('\n', out);
	djv_free(header);
	if (nodes == NULL)
		return;
	for (i = 0; i < nodes->u.arr.n; i++) {
		struct djv *node = nodes->u.arr.v[i];
		struct djv *ids = djv_get(node, "identities");

		for (j = 0; ids != NULL && j < ids->u.arr.n; j++) {
			struct djv *record = djv_obj();
			struct djv *node_obj = djv_obj();

			djv_put_str(record, "schema", DG_SCHEMA);
			djv_put_str(record, "kind", "record");
			djv_put_str(node_obj, "name", djv_get_str(node, "name"));
			djv_put_str(node_obj, "path", djv_get_str(node, "path"));
			djv_put_uint(node_obj, "owner",
			    djv_get_uint(node, "owner"));
			djv_put_uint(node_obj, "group",
			    djv_get_uint(node, "group"));
			djv_put_uint(node_obj, "mode",
			    djv_get_uint(node, "mode"));
			djv_put(record, "node", node_obj);
			djv_put(record, "identity", ids->u.arr.v[j]);
			ids->u.arr.v[j] = NULL;
			djv_write(record, out, 0);
			fputc('\n', out);
			djv_free(record);
		}
	}
}
