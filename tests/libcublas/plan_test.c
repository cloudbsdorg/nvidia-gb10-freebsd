/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * plan_test.c - the runs a batch is split into for the device launches
 * (cb_run_count of cublas_backend.h): contiguous, none longer than the
 * limit, together exactly the batch.
 */
#include <limits.h>
#include <stdio.h>

#include "cublas_backend.h"

/* The batch sizes around the limit of a run. */
static const int batches[] = {
	0, 1, CB_RUN_MAX - 1, CB_RUN_MAX, CB_RUN_MAX + 1, 2 * CB_RUN_MAX,
	2 * CB_RUN_MAX + 1, 1000000, INT_MAX - CB_RUN_MAX + 1, INT_MAX - 1,
	INT_MAX
};

/* Whether the runs of a batch tile it: the first starts at zero, each starts
 * where the last ended, none is empty or too long, the sum is the batch. */
static int
tiles_batch(int batch)
{
	long long first, covered = 0;

	for (first = 0; first < batch; first += CB_RUN_MAX) {
		int count = cb_run_count(batch, (int)first);

		if (count <= 0 || count > CB_RUN_MAX || first != covered)
			return (0);
		covered += count;
	}
	return (covered == (batch > 0 ? batch : 0));
}

int
main(void)
{
	unsigned i, failures = 0;

	for (i = 0; i < sizeof(batches) / sizeof(batches[0]); i++)
		if (!tiles_batch(batches[i])) {
			printf("FAIL: batch %d is not tiled by its runs\n",
			    batches[i]);
			failures++;
		}
	printf("plan_test: %u failures\n", failures);
	return (failures != 0);
}
