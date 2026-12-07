/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nvga_sysctl.inc - the sysctls of the jail grants, the client limit and the uids, and the registration of every sysctl
 *
 * Part of nvga_glue.c: it is included there, inside the one translation
 * unit, so the state stays static and the module exports the same symbols.
 */

/*
 * nvga_sysctl_jails - the jail grants, in the string form the policy reads:
 * "3:0" grants unit 0 to jail 3, "3:0,1" grants units 0 and 1, "3:all"
 * grants every unit.  A string that does not parse is refused whole: the
 * grants in force stay the ones that were there.
 *
 * The buffer is taken from the kernel's memory, not from the stack: the
 * form of the grants is longer than a page, and a read must bring all of
 * it, or a read followed by a write would drop the grants that did not
 * fit.
 */
static int
nvga_sysctl_jails(SYSCTL_HANDLER_ARGS)
{
	char *buf;
	struct nvga_rules parsed;
	int error, j;
	size_t len, newlen;

	(void)oidp;
	(void)arg1;
	(void)arg2;
	buf = malloc(NVGA_FMT_SIZE, M_NVIDIA, M_WAITOK);
	if (buf == NULL)
		return (ENOMEM);
	len = (size_t)nvga_jails_format(buf, NVGA_FMT_SIZE);
	error = SYSCTL_OUT(req, buf, len + 1);
	if (error != 0 || req->newptr == NULL) {
		free(buf, M_NVIDIA);
		return (error);
	}

	if (req->newidx > req->newlen) {		/* no length to read */
		free(buf, M_NVIDIA);
		return (EINVAL);
	}
	newlen = req->newlen - req->newidx;
	if (newlen >= NVGA_FMT_SIZE) {
		free(buf, M_NVIDIA);
		return (EINVAL);
	}
	memset(buf, 0, NVGA_FMT_SIZE);
	error = SYSCTL_IN(req, buf, newlen);
	if (error != 0) {
		free(buf, M_NVIDIA);
		return (error);
	}
	buf[newlen] = '\0';

	error = nvga_sysctl_write_allowed();
	if (error != 0) {
		free(buf, M_NVIDIA);
		return (error);
	}

	mtx_lock(&nvga_mtx);
	parsed = nvga_rules;
	mtx_unlock(&nvga_mtx);
	if (nvga_parse_jails(buf, &parsed) != 0) {
		free(buf, M_NVIDIA);
		return (EINVAL);
	}
	/*
	 * Each grant is bound to the jail that is running now with that id,
	 * and to no other jail that takes the id later.  A jail that is not
	 * running leaves its grant bound to nothing: it applies to nobody.
	 */
	for (j = 0; j < parsed.njails; j++) {
		error = nvga_jail_stamp(parsed.jails[j].jail_id,
		    &parsed.jails[j].gen);
		if (error != 0) {
			free(buf, M_NVIDIA);
			return (error);
		}
	}
	mtx_lock(&nvga_mtx);
	nvga_rules = parsed;
	mtx_unlock(&nvga_mtx);
	free(buf, M_NVIDIA);
	return (0);
}

/*
 * nvga_sysctl_max_clients - how many clients (open control nodes) one GPU
 * holds at most.
 *
 * The accepted values are the whole numbers from NVGA_MIN_CLIENTS to
 * NVGA_MAX_CLIENTS (hw.nvidia.gpu_access_max_clients_values says so).  A
 * write of any other size, or of a value outside the range, is refused
 * whole and changes nothing.  A lower limit does not detach the clients
 * that are already there; it holds the next attach.
 */
static int
nvga_sysctl_max_clients(SYSCTL_HANDLER_ARGS)
{
	int value, error;

	(void)oidp;
	(void)arg1;
	(void)arg2;
	if (req->newptr == NULL) {
		mtx_lock(&nvga_mtx);
		value = nvga_max_clients;
		mtx_unlock(&nvga_mtx);
		return (SYSCTL_OUT(req, &value, sizeof(value)));
	}
	error = nvga_sysctl_write_allowed();
	if (error != 0)
		return (error);
	if (req->newlen - req->newidx != sizeof(value))
		return (EINVAL);
	error = SYSCTL_IN(req, &value, sizeof(value));
	if (error)
		return (error);
	if (!nvga_clients_limit_valid(value))
		return (EINVAL);
	mtx_lock(&nvga_mtx);
	nvga_max_clients = value;
	mtx_unlock(&nvga_mtx);
	return (0);
}

/*
 * nvga_sysctl_max_clients_values - the accepted values of the limit above,
 * as the text a person reads: "1-32".
 */
static int
nvga_sysctl_max_clients_values(SYSCTL_HANDLER_ARGS)
{
	char text[24];

	(void)oidp;
	(void)arg1;
	(void)arg2;
	snprintf(text, sizeof(text), "%d-%d", NVGA_MIN_CLIENTS, NVGA_MAX_CLIENTS);
	return (SYSCTL_OUT(req, text, strlen(text) + 1));
}

/*
 * nvga_sysctl_uids - the wired memory per uid and per jail, as text.
 */
static int
nvga_sysctl_uids(SYSCTL_HANDLER_ARGS)
{
	char *buf;
	int len, error;

	(void)oidp;
	(void)arg1;
	(void)arg2;
	buf = malloc(NVGA_FMT_SIZE, M_NVIDIA, M_WAITOK);
	if (buf == NULL)
		return (ENOMEM);
	len = nvga_uids_format(buf, NVGA_FMT_SIZE);
	error = SYSCTL_OUT(req, buf, (size_t)len + 1);
	free(buf, M_NVIDIA);
	return (error);
}

/*
 * nvga_sysctl_init - the state sysctls, under the hw.nvidia node.  The type
 * and the access of each are constants, as the kernel's macro needs them.
 */
#define	NVGA_SYSCTL(name, access, handler, fmt, desc)			\
	SYSCTL_ADD_PROC(ctx, SYSCTL_CHILDREN(parent), OID_AUTO, name,	\
	    (access) | CTLFLAG_DYN, NULL, 0, handler, fmt, desc)

void
nvga_sysctl_init(struct sysctl_ctx_list *ctx, struct sysctl_oid *parent)
{
	NVGA_SYSCTL("gpu_access", CTLTYPE_INT | CTLFLAG_RD,
	    nvga_sysctl_access, "I",
	    "GPU access check: 1 when the check is in force");
	NVGA_SYSCTL("gpu_kernel_accounting", CTLTYPE_INT | CTLFLAG_RD,
	    nvga_sysctl_kernel_accounting, "I",
	    "1 when GPU wired memory is charged to the kernel's accounting "
	    "(RACCT: rctl(8) rules apply); 0 when this build has none");
	NVGA_SYSCTL("gpu_access_group", CTLTYPE_INT | CTLFLAG_RD,
	    nvga_sysctl_group, "I",
	    "The group that owns the RM device nodes");
	NVGA_SYSCTL("gpu_access_denied", CTLTYPE_LONG | CTLFLAG_RD,
	    nvga_sysctl_denied, "L",
	    "The number of GPU attaches that were refused");
	NVGA_SYSCTL("gpu_access_jails", CTLTYPE_STRING | CTLFLAG_RW,
	    nvga_sysctl_jails, "A",
	    "The GPUs each jail may use, as jailid:unit[,unit] separated by ';'");
	NVGA_SYSCTL("gpu_access_max_clients", CTLTYPE_INT | CTLFLAG_RW,
	    nvga_sysctl_max_clients, "I",
	    "The clients (open control nodes) one GPU holds at most; the "
	    "accepted values are in gpu_access_max_clients_values");
	NVGA_SYSCTL("gpu_access_max_clients_values", CTLTYPE_STRING | CTLFLAG_RD,
	    nvga_sysctl_max_clients_values, "A",
	    "The accepted values of gpu_access_max_clients, as a range");
	NVGA_SYSCTL("gpu_wired_bytes", CTLTYPE_LONG | CTLFLAG_RD,
	    nvga_sysctl_wired_bytes, "L",
	    "The wired memory of the GPU charged in total, in bytes; the "
	    "driver's own allocations are part of it");
	NVGA_SYSCTL("gpu_wired_limit", CTLTYPE_LONG | CTLFLAG_RW,
	    nvga_sysctl_wired_limit, "L",
	    "The wired memory of the GPU one user (or one jail) may hold, in "
	    "bytes; 0 is no limit");
	NVGA_SYSCTL("gpu_wired_total_limit", CTLTYPE_LONG | CTLFLAG_RW,
	    nvga_sysctl_wired_total_limit, "L",
	    "The wired memory of the GPU the whole host may hold, in bytes; "
	    "0 is no limit");
	NVGA_SYSCTL("gpu_wired_refused", CTLTYPE_LONG | CTLFLAG_RD,
	    nvga_sysctl_wired_refused, "L",
	    "The number of GPU allocations that were refused");
	NVGA_SYSCTL("gpu_wired_uids", CTLTYPE_STRING | CTLFLAG_RD,
	    nvga_sysctl_uids, "A",
	    "The wired memory of the GPU per user and per jail, in bytes");
}
#undef	NVGA_SYSCTL

/*
 * nvga_sysctl_exit - the state is gone with the node.
 */
void
nvga_sysctl_exit(void)
{
	mtx_lock(&nvga_mtx);
	nvga_rules.njails = 0;
	mtx_unlock(&nvga_mtx);
}
