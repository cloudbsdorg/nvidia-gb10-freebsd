/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * scripted_rm.h - a stand-in for /dev/nvidiactl: the RM escapes implemented
 * with NVIDIA's own structures, checking every request and answering from a
 * table shaped like the RTX 5060 Ti.  Shared by rm_test.c and cap_test.c.
 * Include once, after the NVIDIA and libnvrm headers.
 */
#ifndef _SCRIPTED_RM_H_
#define _SCRIPTED_RM_H_

/* The controls the scripted kernel answers, with NVIDIA's own headers. */
#include <ctrl/ctrl2080/ctrl2080ecc.h>
#include <ctrl/ctrl2080/ctrl2080gpumon.h>
#include <ctrl/ctrl2080/ctrl2080perf.h>
#include <sys/mman.h>

#include "scripted_rm/scripted_rm_bad.h"

#include "scripted_rm/scripted_rm_k.h"

#include "scripted_rm/scripted_rm_handle.h"

#include "scripted_rm/scripted_rm_handle_2.h"



#endif
