/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifndef _VT_SHARE_CORE_INTERNAL_H_
#define _VT_SHARE_CORE_INTERNAL_H_

#include "vt_share_core.h"

#ifndef _KERNEL
#include <errno.h>
#endif

/* Shared between the files of this module. */
int vsc_space(char c);
int vsc_digit(char c);

#endif
