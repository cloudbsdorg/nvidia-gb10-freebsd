/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_internal.h - the backend provider table and the library's internals.
 */
#ifndef _NVRM_INTERNAL_H_
#define _NVRM_INTERNAL_H_

#include <sys/types.h>

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <time.h>

#include <nvrm/nvrm.h>
#include <nvrm/nvrm_chan.h>
#include <nvrm/nvrm_event.h>
#include <nvrm/nvrm_monitor.h>
#include <nvrm/nvrm_sem.h>

#include "nvrm_chip.h"
#include "nvrm_platform.h"
#include "nvrm_methods.h"

#include "nvrm_fake.h"

#include "nvrm_backend.h"
#include "nvrm_mem_ops.h"
#include "nvrm_chan_ops.h"
#include "nvrm_client.h"
#include "nvrm_support.h"

#endif /* _NVRM_INTERNAL_H_ */
