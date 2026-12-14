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

struct djv *
dg_record_child(struct dg_ctx *ctx, unsigned uid, int granted, int jsonl)
{
	struct dg_node_ref nodes[DG_MAX_NODES];
	struct djv *doc = document_new(ctx);
	struct djv *node_array = djv_get(doc, "nodes");
	int n, i;

	(void)jsonl;	/* the child always prints one document */
	n = dg_find_nodes(ctx, nodes, DG_MAX_NODES);
	if (n < 0)
		n = 0;
	for (i = 0; i < n; i++) {
		struct djv *node = djv_obj();
		struct djv *ids = djv_put_arr(node, "identities");

		djv_put_str(node, "name", nodes[i].name);
		djv_put_str(node, "path", nodes[i].path);
		djv_put_uint(node, "owner", nodes[i].uid);
		djv_put_uint(node, "group", nodes[i].gid);
		djv_put_uint(node, "mode", nodes[i].mode);
		djv_push(ids, dg_record_identity(ctx, &nodes[i], uid, granted));
		djv_push(node_array, node);
	}
	return (doc);
}

/* Run one identity as a child and parse the document it prints. */
static struct djv *
run_child(struct dg_ctx *ctx, enum dg_identity id, unsigned uid,
    const char *user, int fake, int *status)
{
	const char *argv[14];
	char *cmd = NULL;
	char numbuf[16], uidbuf[16];
	struct djv **values = NULL;
	struct djv *doc = NULL;
	char err[128];
	int pipefd[2], child_status, nargs = 0;
	long parsed;
	pid_t pid;

	snprintf(numbuf, sizeof(numbuf), "%d", ctx->modeset);
	snprintf(uidbuf, sizeof(uidbuf), "%u", uid);
	argv[nargs++] = dg_prog;
	argv[nargs++] = "record";
	argv[nargs++] = "--pci-busid";
	argv[nargs++] = ctx->busid;
	argv[nargs++] = "--identity";
	argv[nargs++] = dg_identity_name(id);
	argv[nargs++] = "--modeset";
	argv[nargs++] = numbuf;
	argv[nargs++] = "--uid";
	argv[nargs++] = uidbuf;
	if (fake)
		argv[nargs++] = "--fake";
	argv[nargs] = NULL;

	if (pipe(pipefd) != 0) {
		*status = 2;
		return (NULL);
	}
	pid = fork();
	if (pid < 0) {
		close(pipefd[0]);
		close(pipefd[1]);
		*status = 2;
		return (NULL);
	}
	if (pid == 0) {
		dup2(pipefd[1], STDOUT_FILENO);
		close(pipefd[0]);
		close(pipefd[1]);
		if (!fake && id != DG_ID_ROOT && user != NULL) {
			/* su(1) switches identity, as the seat harness does. */
			size_t len = 2;
			int k;

			for (k = 0; k < nargs; k++)
				len += strlen(argv[k]) + 4;
			cmd = malloc(len);
			if (cmd == NULL)
				_exit(2);
			cmd[0] = '\0';
			for (k = 0; k < nargs; k++) {
				strcat(cmd, "'");
				strcat(cmd, argv[k]);
				strcat(cmd, "' ");
			}
			execlp("su", "su", user, "-c", cmd, (char *)NULL);
			_exit(2);
		}
		execv(dg_prog, (char *const *)argv);
		_exit(2);
	}
	close(pipefd[1]);
	{
		FILE *in = fdopen(pipefd[0], "r");

		if (in == NULL) {
			close(pipefd[0]);
			waitpid(pid, &child_status, 0);
			*status = 2;
			return (NULL);
		}
		parsed = djv_parse_file(in, &values, err, sizeof(err));
		fclose(in);
	}
	waitpid(pid, &child_status, 0);
	if (!WIFEXITED(child_status) || WEXITSTATUS(child_status) != 0 ||
	    parsed != 1) {
		*status = 2;
		free(cmd);
		if (parsed > 0)
			djv_free_list(values, (size_t)parsed);
		return (NULL);
	}
	doc = values[0];
	free(values);
	free(cmd);
	*status = 0;
	return (doc);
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

struct djv *
dg_record_document(struct dg_ctx *ctx, const char *user, const char *seat_tool,
    int jsonl, int *status)
{
	struct djv *dst = document_new(ctx);
	struct djv *child;
	enum dg_identity plan[DG_MAX_CHILDREN];
	unsigned uid;
	int nplan = 0, i;
	struct passwd *pw = NULL;

	*status = 0;
	uid = (unsigned)getuid();
	if (user != NULL) {
		if (!ctx->ops->fake && getuid() != 0) {
			*status = 2;
			return (NULL);
		}
		pw = getpwnam(user);
		if (pw == NULL) {
			*status = 2;
			return (NULL);
		}
		uid = (unsigned)pw->pw_uid;
		plan[nplan++] = DG_ID_UNGRANTED;
		plan[nplan++] = DG_ID_GRANTED;
		plan[nplan++] = DG_ID_ROOT;
	} else {
		plan[nplan++] = getuid() == 0 ? DG_ID_ROOT : DG_ID_UNGRANTED;
	}

	for (i = 0; i < nplan; i++) {
		enum dg_identity id = plan[i];
		int child_status = 0;

		ctx->identity = id;
		if (id == DG_ID_GRANTED) {
			if (run_seat(seat_tool, "grant", uid) != 0) {
				add_unavailable_to_nodes(dst, id, uid,
				    seat_tool == NULL ? "no-seat-tool" :
				    "seat-grant-failed");
				continue;
			}
		}
		child = run_child(ctx, id, uid, user, ctx->ops->fake,
		    &child_status);
		if (child == NULL) {
			add_unavailable_to_nodes(dst, id, uid,
			    "child-failed");
			if (id == DG_ID_GRANTED)
				(void)run_seat(seat_tool, "revoke", uid);
			continue;
		}
		merge_child(dst, child);
		djv_free(child);
		if (id == DG_ID_GRANTED)
			(void)run_seat(seat_tool, "revoke", uid);
	}
	{
		struct djv *nodes = djv_get(dst, "nodes");

		if (nodes == NULL || nodes->u.arr.n == 0)
			*status = 2;
	}
	(void)jsonl;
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
