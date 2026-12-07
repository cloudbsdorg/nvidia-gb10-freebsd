/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nvga_glue.h - the interface of the GPU access check (Track #2374) and of
 * the wired GPU memory accounting (Track #2376).
 *
 * The rules are in nvga_policy.h (no kernel type appears there); the
 * implementation is in nvga_glue.c, which is compiled into nvidia.ko.
 * scripts/prepare-tree.sh copies these files into TREE/nvidia/.
 *
 * The callers:
 *   - nvidia_subr.c asks nvga_check_attach() before the RM attaches a GPU,
 *     and asks nvga_may_use_unit() when the RM asks whether it may use a
 *     GPU.
 *   - nvidia_subr.c asks nvga_wired_alloc() and nvga_wired_free() in the
 *     RM's allocation path, where the size of the memory is known.
 *   - nvidia_dev.c and nvidia_ctl.c ask nvga_device_gid() and
 *     nvga_device_mode() for the group and the mode of the RM nodes.
 *   - nvidia_sysctl.c asks nvga_sysctl_init() and nvga_sysctl_exit() for
 *     the state sysctls.
 */
#ifndef NVGA_GLUE_H_
#define NVGA_GLUE_H_

#include <sys/types.h>

#include "nvga_policy.h"

/*
 * nvga_init - the rules in force: the group that owns the RM nodes and the
 * host root's right to use every GPU.  Called when the driver attaches.
 */
void nvga_init(void);

/*
 * nvga_fini - the state of the check and of the accounting is gone with the
 * driver.  Called when the driver is unloaded.
 */
void nvga_fini(void);

/*
 * nvga_client_forget - the client of this GPU is gone.
 *
 * The owner (the open file of the client) is the one that was given to
 * nvga_check_attach().  A detach by an owner that does not hold the GPU
 * changes nothing.
 */
void nvga_client_forget(uint32_t gpu_id, const void *owner);

/*
 * nvga_check_attach - may the caller attach this RM GPU?
 *
 * 0 when it may; when it may not, the reason: EACCES for a credential
 * outside the group of the nodes, EPERM for a jail that was not granted
 * the GPU (or a caller without a credential), ENODEV for a GPU that is not
 * there.  The GPU is named by the id the RM
 * gave it; the unit of its device node is looked up, never assumed.  The
 * credential of the caller becomes a client of that GPU, held by the
 * owner (the open file of the caller), so that the RM's own question is
 * asked about every client; EBUSY when the GPU holds as many clients as it
 * can.
 */
int nvga_check_attach(uint32_t gpu_id, const void *owner);

/*
 * nvga_may_use_unit - may the caller, or the clients of this GPU unit
 * when the caller is a thread of the driver or of the kernel, use it?
 *
 * NVGA_ALLOW when it may, the reason it may not otherwise.  A user's
 * thread is asked about its own credential.  A thread without a
 * credential, or one of a system process, is the RM's own: the question is
 * then about every client that holds the GPU, and one that is no longer
 * allowed refuses it.  A question with no client behind it is refused.
 */
int nvga_may_use_unit(int unit);

/*
 * nvga_wired_alloc - charge the wired memory of this many pages of this
 * size to the calling credential.
 *
 * 0 when the memory may be handed out, ENOMEM when it may not: the caller
 * must then give the memory back and fail the allocation.
 */
int nvga_wired_alloc(uint64_t count, uint64_t page_size, void *private);

/*
 * nvga_wired_free - give the wired memory back.
 */
void nvga_wired_free(void *private);

/*
 * nvga_device_gid - the group that owns the RM device nodes.
 */
gid_t nvga_device_gid(void);

/*
 * nvga_device_mode - the mode of the RM device nodes.
 */
mode_t nvga_device_mode(void);

/*
 * nvga_sysctl_init - the state sysctls, under the hw.nvidia node.
 */
void nvga_sysctl_init(struct sysctl_ctx_list *ctx, struct sysctl_oid *parent);

/*
 * nvga_sysctl_exit - the state is gone with the node.
 */
void nvga_sysctl_exit(void);

#endif /* NVGA_GLUE_H_ */
