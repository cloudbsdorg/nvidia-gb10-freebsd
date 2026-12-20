/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <nvkms/nvkms.h> - libnvkms: the NVIDIA display interface (NVKMS) over
 * /dev/nvidia-modeset.  See nvkms(3) and nvkms(7).
 *
 * The library reads the display and nothing else: it allocates no mode, it
 * takes no ownership of the display and it sets no mode.  A caller that
 * wants the display changed asks the driver for it, through its own calls.
 *
 * Every value is either available or carries a reason it is not: nothing is
 * ever reported as a made-up number.
 *
 * Threads and fork: a context and the devices it holds are not safe for
 * concurrent use; use one context per thread, or your own lock.  The fake
 * backend keeps process-wide test state: use it from one thread.  After
 * fork() the child must not use a context except to call nvkms_close(),
 * which then releases only the child's copy of the descriptor and the
 * memory: the driver handle belongs to the parent.
 */
#ifndef _NVKMS_NVKMS_H_
#define _NVKMS_NVKMS_H_

#include <sys/cdefs.h>
#include <stddef.h>
#include <stdint.h>

#include <nvrm/nvrm_version.h>

/* The driver version this library is built against (open-gpu-kernel-modules).
 * The NVKMS version handshake is made with it: the driver refuses a request
 * that carries another version. */
#define NVKMS_BUILT_FOR_VERSION	"580.178.04"
/* Library API version (shared object nvkms.so.1; symbol versions NVKMS_1.0
 * for the discovery, the device, the disp, the connector, the head, the EDID
 * and the mode calls).
 * PROVISIONAL: the interface and the structures below are frozen at the first
 * package release and not before; a future version may still reshape them. */
#define NVKMS_API_MAJOR		1
#define NVKMS_API_MINOR		0

#include <nvkms/nvkms_info.h>
#include <nvkms/nvkms_device.h>

#endif /* _NVKMS_NVKMS_H_ */
