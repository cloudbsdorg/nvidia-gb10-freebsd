/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * scripted_mem.h - the memory model of the scripted kernel: several RM
 * sessions (one per descriptor, as the RM has them), the VA space, virtual
 * and physical memory objects, GPU and CPU mappings and export and import by
 * descriptor, built from NVIDIA's own structures and checking every
 * request.  The discovery escapes are the ones of scripted_rm.h.
 *
 * The model is shared: the RM memory test drives it, and the libcuda test
 * stands the same kernel in front of libnvrm so that the native provider of
 * libcuda is tested against the resource manager and not against hardware.
 * Include it once, after the NVIDIA and libnvrm headers and after
 * scripted_rm.h.
 */
#ifndef _SCRIPTED_MEM_H_
#define _SCRIPTED_MEM_H_

#include <ctrl/ctrl0080/ctrl0080dma.h>

#include "scripted_mem/scripted_mem_sess.h"

#include "scripted_mem/scripted_mem_m.h"

#include "scripted_mem/scripted_mem_chan.h"

#include "scripted_mem/scripted_mem_m_2.h"

#endif /* _SCRIPTED_MEM_H_ */
