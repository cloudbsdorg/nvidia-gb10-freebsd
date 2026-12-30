/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * core_test_page_cases.h - the page sizes a device reports (its chip family
 * row, capped by what the RM says is usable) are all sizes the RM backend can
 * ask for.  The RM's table is nvrm_rm_mem_surface.c page_attrs: 4 KiB, 64 KiB,
 * 2 MiB and 512 MiB; a size the core accepted and the table lacks would be
 * refused by the RM with NOTSUP after the fake had taken it.
 */
#include "nvrm_rm_mem_priv.h"

static void
test_page_sizes_are_rm_sizes(void)
{
	static const char *const profiles[] = { "discrete", "unified", "gb100",
	    "altra" };
	nvrm_ctx *ctx;
	const nvrm_device_info *i;
	unsigned p, k;

	for (p = 0; p < sizeof(profiles) / sizeof(profiles[0]); p++) {
		reset_env();
		ctx = must_enum(profiles[p]);
		i = info_of(ctx, 0);
		CHECK(NVRM_HAVE(i->page_sizes));
		CHECK(i->page_sizes.count >= 3);
		for (k = 0; k < i->page_sizes.count; k++)
			CHECK(nvrm_rmm_page_size_known(i->page_sizes.value[k]));
		/* the ones that are not in the table are not in the list */
		for (k = 0; k < i->page_sizes.count; k++)
			CHECK(i->page_sizes.value[k] != 8192 &&
			    i->page_sizes.value[k] != (1ULL << 30));
		nvrm_close(ctx);
	}
}
