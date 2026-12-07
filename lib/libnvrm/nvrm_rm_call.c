/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_rm_call.c - the RM backend's system call table, RM calls and handles.
 */
#include <sys/ioctl.h>
#include <sys/sysctl.h>

#include <fcntl.h>
#include <nvos.h>
#include <nvstatus.h>
#include <nvtypes.h>
#include <string.h>
#include <unistd.h>

#include <class/cla06c.h>

#include "nvrm_internal.h"
#include "nvrm_rm_sys.h"
#include "nvrm_rm_priv.h"

#include "nvrm_rm_ops_priv.h"

/* ---- system call table ------------------------------------------------- */

static int
real_open(const char *path, int flags)
{
	return (open(path, flags));
}

static int
real_close(int fd)
{
	return (close(fd));
}

static int
real_ioctl(int fd, unsigned long cmd, void *arg)
{
	return (ioctl(fd, cmd, arg));
}

static int
real_sysctlbyname(const char *name, void *old, size_t *oldlen)
{
	return (sysctlbyname(name, old, oldlen, NULL, 0));
}

static int
real_access(const char *path)
{
	return (access(path, F_OK));
}

const nvrm_rm_sys nvrm_rm_real_sys = {
	real_open, real_close, real_ioctl, real_sysctlbyname, real_access
};
static const nvrm_rm_sys *sys = &nvrm_rm_real_sys;

const nvrm_rm_sys *
nvrm_rm_get_sys(void)
{
	return (sys);
}

void
nvrm_rm_set_sys(const nvrm_rm_sys *s)
{
	sys = s != NULL ? s : &nvrm_rm_real_sys;
}

/* ---- RM calls ---------------------------------------------------------- */

/* Returns the RM status; a failed ioctl(2) is IOCTL_FAILED. */
NvU32
nvrm_rm_alloc(nvrm_backend *be, NvHandle parent, NvHandle *hnew, NvU32 cls,
    void *params, NvU32 size)
{
	NVOS21_PARAMETERS p;

	memset(&p, 0, sizeof(p));
	p.hRoot = parent == 0 ? 0 : be->client;
	p.hObjectParent = parent;
	p.hObjectNew = *hnew;
	p.hClass = cls;
	p.pAllocParms = NV_PTR_TO_NvP64(params);
	p.paramsSize = size;
	if (SYS->ioctl(be->fd, IOC_RM_ALLOC, &p) != 0)
		return (IOCTL_FAILED);
	*hnew = p.hObjectNew;
	return (p.status);
}

NvU32
nvrm_rm_free(nvrm_backend *be, NvHandle parent, NvHandle obj)
{
	NVOS00_PARAMETERS p;

	memset(&p, 0, sizeof(p));
	p.hRoot = be->client;
	p.hObjectParent = parent;
	p.hObjectOld = obj;
	if (SYS->ioctl(be->fd, IOC_RM_FREE, &p) != 0)
		return (IOCTL_FAILED);
	return (p.status);
}

NvU32
nvrm_rm_control(nvrm_backend *be, NvHandle obj, NvU32 cmd, void *params,
    NvU32 size)
{
	NVOS54_PARAMETERS p;

	memset(&p, 0, sizeof(p));
	p.hClient = be->client;
	p.hObject = obj;
	p.cmd = cmd;
	p.params = NV_PTR_TO_NvP64(params);
	p.paramsSize = size;
	if (SYS->ioctl(be->fd, IOC_RM_CONTROL, &p) != 0)
		return (IOCTL_FAILED);
	return (p.status);
}

int
nvrm_rm_status_reason(NvU32 st)
{
	if (st == IOCTL_FAILED)
		return (NVRM_R_OS_CALL_FAILED);
	return (st == NV_ERR_NOT_SUPPORTED ? NVRM_R_RM_UNSUPPORTED :
	    NVRM_R_RM_FAILED);
}

NvHandle
nvrm_rm_new_handle(nvrm_backend *be)
{
	return (HANDLE_BASE + be->next_handle++);
}
