/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * monitor_check.h - what monitor_test.c and rm_monitor_test.c both ask of a
 * monitor reading: a value is unavailable for one reason, or a group of
 * values is.  Each answers 1 when it holds and 0 when not, so a test can
 * show the helper itself fails on the wrong input.
 */
#ifndef MONITOR_CHECK_H
#define MONITOR_CHECK_H

#include "nvrm_internal.h"

/* 1 when the value is not there and the reason is want. */
static inline int
unavail_is(const nvrm_u64 *v, int want)
{
	return (!NVRM_HAVE(*v) && v->reason == want);
}

/* 1 when no control reports the clocks, the power and the temperature. */
static inline int
no_control_all(const nvrm_monitor_stats *st)
{
	return (unavail_is(&st->clock_sm, NVRM_R_NO_CONTROL) &&
	    unavail_is(&st->clock_memory, NVRM_R_NO_CONTROL) &&
	    unavail_is(&st->clock_video, NVRM_R_NO_CONTROL) &&
	    unavail_is(&st->power_draw, NVRM_R_NO_CONTROL) &&
	    unavail_is(&st->power_limit, NVRM_R_NO_CONTROL) &&
	    unavail_is(&st->temperature_gpu, NVRM_R_NO_CONTROL) &&
	    unavail_is(&st->temperature_memory, NVRM_R_NO_CONTROL));
}

/* 1 when the three memory values are unavailable for the reason. */
static inline int
memory_unavail_is(const nvrm_monitor_stats *st, int want)
{
	return (unavail_is(&st->memory_total, want) &&
	    unavail_is(&st->memory_used, want) &&
	    unavail_is(&st->memory_free, want));
}

/* 1 when the two ECC counters are unavailable for the reason. */
static inline int
ecc_unavail_is(const nvrm_monitor_stats *st, int want)
{
	return (unavail_is(&st->ecc_corrected, want) &&
	    unavail_is(&st->ecc_uncorrected, want));
}

#endif
