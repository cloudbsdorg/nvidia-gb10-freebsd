/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The NVKMS KAPI structures are large and they grow between driver
 * releases: one mode-set request is kilobytes on its own.  A copy of one
 * in a kernel stack frame is an overflow waiting for the next driver bump,
 * so every KAPI structure that stays on the stack has to fit
 * NVC_MAX_STACK_KAPI_BYTES, and the build says so out loud when one does
 * not.  A structure that does not fit is allocated on the heap instead, or
 * kept in module storage.
 *
 * This header is kernel-only: it needs the NVKMS KAPI header, which is
 * not part of the user space half of this module.
 */

#ifndef _NVIDIA_CONSOLE_KAPI_GUARD_H_
#define _NVIDIA_CONSOLE_KAPI_GUARD_H_

#include <sys/param.h>
#include <nvkms-kapi.h>

/*
 * The largest NVKMS KAPI structure that may live in a kernel stack frame.
 */
#define NVC_MAX_STACK_KAPI_BYTES	256

/*
 * The structures that live in a stack frame, and the guard that keeps them
 * there.  A driver release that grows one of them past the limit fails the
 * build instead of overflowing the stack at run time; the diagnostic says
 * where the structure has to go instead.  The structures that live on the
 * heap or in module storage are not checked here: the limit is about the
 * stack frame, not about the structure.
 */
_Static_assert(sizeof(struct NvKmsKapiAllocateDeviceParams) <=
    NVC_MAX_STACK_KAPI_BYTES,
    "NvKmsKapiAllocateDeviceParams exceeds NVC_MAX_STACK_KAPI_BYTES; "
    "allocate it on the heap");
_Static_assert(sizeof(struct NvKmsKapiAllocateMemoryParams) <=
    NVC_MAX_STACK_KAPI_BYTES,
    "NvKmsKapiAllocateMemoryParams exceeds NVC_MAX_STACK_KAPI_BYTES; "
    "allocate it on the heap");
_Static_assert(sizeof(struct NvKmsKapiCreateSurfaceParams) <=
    NVC_MAX_STACK_KAPI_BYTES,
    "NvKmsKapiCreateSurfaceParams exceeds NVC_MAX_STACK_KAPI_BYTES; "
    "allocate it on the heap");
_Static_assert(sizeof(struct NvKmsKapiDisplayMode) <=
    NVC_MAX_STACK_KAPI_BYTES,
    "NvKmsKapiDisplayMode exceeds NVC_MAX_STACK_KAPI_BYTES; "
    "allocate it on the heap");
_Static_assert(sizeof(struct NvKmsKapiModeSetReplyConfig) <=
    NVC_MAX_STACK_KAPI_BYTES,
    "NvKmsKapiModeSetReplyConfig exceeds NVC_MAX_STACK_KAPI_BYTES; "
    "allocate it on the heap");

#endif /* _NVIDIA_CONSOLE_KAPI_GUARD_H_ */
