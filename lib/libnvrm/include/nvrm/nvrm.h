/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <nvrm/nvrm.h> - libnvrm: device discovery, GPU memory and virtual address
 * space over the NVIDIA Resource Manager.  See nvrm(3), nvrm_mem(3) and
 * nvrm(7).
 *
 * The library never names a chip: values come from the RM, and the chip
 * specific numbers (class ids, page sizes) from a chip family table keyed by
 * class ids.  Backends are providers in a registry: "rm" (the kernel driver)
 * and "fake" (no hardware; NVRM_BACKEND=fake).
 *
 * Every value is either available or carries a reason it is not: nothing is
 * ever reported as a made-up number.
 *
 * Threads and fork: a context and its devices are not safe for concurrent
 * use (nvrm_device_refresh rewrites in place the information that
 * nvrm_device_info_get handed out); use one context per thread, or your own
 * lock.  Only the registry of backends is shared by every context: it is
 * filled once, however many threads reach it first; nothing else is promised
 * across threads.
 * The calls of one client (the memory and the virtual address calls of
 * nvrm_mem(3)) take the client's own lock, so several threads may use one
 * client at the same time.  The calls of a context (nvrm_enumerate,
 * nvrm_device_refresh) do not, and nvrm_close must not race with them.
 * The fake backend keeps process-wide test state: use it from one thread.
 * After
 * fork() the child must not use a context except to call nvrm_close(), which
 * then releases only the child's copy of the descriptor and the memory: the
 * RM client belongs to the parent.
 */
#ifndef _NVRM_NVRM_H_
#define _NVRM_NVRM_H_

#include <sys/cdefs.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include <nvrm/nvrm_version.h>

/* The RM version this library is built against (open-gpu-kernel-modules). */
#define NVRM_RM_VERSION		"580.178.04"
/* Library API version (shared object nvrm.so.1; symbol versions NVRM_1.0 for
 * discovery, NVRM_1.1 for memory and VA, NVRM_1.2 for version numbers,
 * NVRM_1.3 for channels, NVRM_2.0 for the published chip family names,
 * NVRM_2.1 for the extended device, memory and compute calls,
 * NVRM_2.2 for the monitor, NVRM_2.3 for semaphores and events,
 * NVRM_2.4 for current device memory, the RM device instance and the
 * managed session, NVRM_2.5 for the limit of a VA reservation and the address
 * limits of the classes, NVRM_2.6 for the source of the compute capability).
 * PROVISIONAL: the interface and the structures below are frozen at the first
 * package release and not before; a future version may still reshape them. */
#define NVRM_API_MAJOR		2
#define NVRM_API_MINOR		6

#include <nvrm/nvrm_info.h>
#include <nvrm/nvrm_device.h>
#include <nvrm/nvrm_mem.h>
#include <nvrm/nvrm_fields.h>

#endif /* _NVRM_NVRM_H_ */
