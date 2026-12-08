/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * launch_test_launch.c - the launch of a kernel: the vector add through the
 * whole path, the layout of the parameters, the refusals of the arguments
 * and the table of the configurations of a launch.
 */
#include <stddef.h>
#include <string.h>

#include "cuda_internal.h"
#include "t_shared.h"
#include "launch_test_internal.h"

static unsigned
vecadd_mismatches(const float *a, const float *b, const float *c)
{
	unsigned i, bad = 0;

	for (i = 0; i < 300; i++)
		if (c[i] != a[i] + b[i])
			bad++;
	return (bad);
}

/* Vector add through the whole path, in both forms of the parameters. */
void
check_vecadd(void)
{
	float ha[300], hb[300], hc[300];
	unsigned char buf[28];
	void *extra[5];
	size_t sz = sizeof(buf);
	unsigned i, before = cuda_fake_launch_count();

	LAUNCH_TEST_T_DONE_IS_USED();
	CHECK_EQ(cuMemAlloc(&fx.da, sizeof(ha)), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&fx.db, sizeof(hb)), CUDA_SUCCESS);
	CHECK_EQ(cuMemAlloc(&fx.dc, sizeof(hc)), CUDA_SUCCESS);
	for (i = 0; i < 300; i++) {
		ha[i] = (float)i;
		hb[i] = (float)(2 * i + 1);
		hc[i] = -1.0f;
	}
	CHECK_EQ(cuMemcpyHtoD(fx.da, ha, sizeof(ha)), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoD(fx.db, hb, sizeof(hb)), CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyHtoD(fx.dc, hc, sizeof(hc)), CUDA_SUCCESS);
	fx.pa = fx.da; fx.pb = fx.db; fx.pc = fx.dc;
	seen.run_vecadd = 1;
	CHECK_EQ(LAUNCH(fx.f, 2, 1, 1, 256, 1, 1, 0, NULL, fx.kp, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(cuda_fake_launch_count(), before + 1);
	CHECK_EQ(seen.grid[0], 2);
	CHECK_EQ(seen.block[0], 256);
	CHECK_EQ(seen.param_bytes, 28);
	CHECK_EQ(cuMemcpyDtoH(hc, fx.dc, sizeof(hc)), CUDA_SUCCESS);
	CHECK_EQ(vecadd_mismatches(ha, hb, hc), 0);
	/* the same launch through the packed buffer ("extra") */
	memset(hc, 0, sizeof(hc));
	CHECK_EQ(cuMemcpyHtoD(fx.dc, hc, sizeof(hc)), CUDA_SUCCESS);
	memcpy(buf + 0, &fx.pa, 8);
	memcpy(buf + 8, &fx.pb, 8);
	memcpy(buf + 16, &fx.pc, 8);
	memcpy(buf + 24, &fx.pn, 4);
	extra[0] = CU_LAUNCH_PARAM_BUFFER_POINTER;
	extra[1] = buf;
	extra[2] = CU_LAUNCH_PARAM_BUFFER_SIZE;
	extra[3] = &sz;
	extra[4] = CU_LAUNCH_PARAM_END;
	CHECK_EQ(LAUNCH(fx.f, 2, 1, 1, 256, 1, 1, 0, NULL, NULL, extra),
	    CUDA_SUCCESS);
	CHECK_EQ(cuMemcpyDtoH(hc, fx.dc, sizeof(hc)), CUDA_SUCCESS);
	CHECK_EQ(vecadd_mismatches(ha, hb, hc), 0);
	seen.run_vecadd = 0;
	CHECK_EQ(cuMemFree(fx.da), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(fx.db), CUDA_SUCCESS);
	CHECK_EQ(cuMemFree(fx.dc), CUDA_SUCCESS);
}

/* The no-argument and the packed kernels: what reaches the executor. */
void
check_param_layouts(void)
{
	unsigned char pack[24], flag = 0xee;
	uint64_t ptr = 0x1122334455667788ULL;
	void *pk[3], *extra[1];

	CHECK_EQ(OK_LAUNCH(fx.fnoargs, NULL), CUDA_SUCCESS);
	CHECK_EQ(seen.param_bytes, 0);
	CHECK_EQ(OK_LAUNCH(fx.fnoargs, fx.kp), CUDA_SUCCESS);
	extra[0] = CU_LAUNCH_PARAM_END;
	CHECK_EQ(LAUNCH(fx.fnoargs, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, extra),
	    CUDA_SUCCESS);
	memset(pack, 0xab, sizeof(pack));
	pk[0] = pack; pk[1] = &flag; pk[2] = &ptr;
	CHECK_EQ(LAUNCH(fx.fpacked, 1, 1, 1, 32, 1, 1, 128, NULL, pk, NULL),
	    CUDA_SUCCESS);
	CHECK_EQ(seen.param_bytes, 40);
	CHECK_EQ(seen.params[0], 0xab);
	CHECK_EQ(seen.params[23], 0xab);
	CHECK_EQ(seen.params[24], 0xee);
	CHECK_EQ(seen.params[25], 0);
	CHECK(memcmp(seen.params + 32, &ptr, 8) == 0);
	CHECK_EQ(seen.shared, 128);
	/* the executor's failure is the launch's failure */
	seen.result = CUDA_ERROR_LAUNCH_FAILED;
	CHECK_EQ(OK_LAUNCH(fx.fnoargs, NULL), CUDA_ERROR_LAUNCH_FAILED);
	seen.result = CUDA_SUCCESS;
}

/* The "extra" list, each way it can be wrong. */
static void
check_extra_refusals(void)
{
	unsigned char buf[28], padded[32];
	size_t sz = 28;
	void *extra[5], *endless[18];
	unsigned j;
	static const struct {
		size_t size;
		int null_buffer, key2_end, key2_unknown, size_null;
	} cases[] = {
		{ 27, 0, 0, 0, 0 },	/* too small */
		{ 28, 1, 0, 0, 0 },	/* a null buffer */
		{ 28, 0, 1, 0, 0 },	/* a pointer and no size */
		{ 28, 0, 0, 0, 1 },	/* a size that is not there */
		{ 28, 0, 0, 1, 0 }	/* an unknown key */
	};
	size_t i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		sz = cases[i].size;
		extra[0] = CU_LAUNCH_PARAM_BUFFER_POINTER;
		extra[1] = cases[i].null_buffer ? NULL : buf;
		extra[2] = cases[i].key2_end ? CU_LAUNCH_PARAM_END :
		    cases[i].key2_unknown ? (void *)(uintptr_t)0x77 :
		    CU_LAUNCH_PARAM_BUFFER_SIZE;
		extra[3] = cases[i].size_null ? NULL : &sz;
		extra[4] = CU_LAUNCH_PARAM_END;
		CHECK_EQ(LAUNCH(fx.f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, extra),
		    CUDA_ERROR_INVALID_VALUE);
	}
	extra[0] = CU_LAUNCH_PARAM_END;	/* nothing given at all */
	CHECK_EQ(LAUNCH(fx.f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, extra),
	    CUDA_ERROR_INVALID_VALUE);
	/* a buffer padded past the last parameter is a struct's size: fine */
	sz = 32;
	extra[0] = CU_LAUNCH_PARAM_BUFFER_POINTER;
	extra[1] = padded;
	extra[2] = CU_LAUNCH_PARAM_BUFFER_SIZE;
	extra[3] = &sz;
	extra[4] = CU_LAUNCH_PARAM_END;
	CHECK_EQ(LAUNCH(fx.f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, extra),
	    CUDA_SUCCESS);
	CHECK_EQ(seen.param_bytes, 28);
	sz = 28;
	for (j = 0; j < 18; j += 2) {
		endless[j] = CU_LAUNCH_PARAM_BUFFER_SIZE;
		endless[j + 1] = &sz;
	}
	CHECK_EQ(LAUNCH(fx.f, 1, 1, 1, 1, 1, 1, 0, NULL, NULL, endless),
	    CUDA_ERROR_INVALID_VALUE);	/* no end */
}

void
check_param_refusals(void)
{
	void *kp[4];

	CHECK_EQ(OK_LAUNCH(fx.f, NULL), CUDA_ERROR_INVALID_VALUE);
	memcpy(kp, fx.kp, sizeof(kp));
	kp[2] = NULL;	/* a null element */
	CHECK_EQ(OK_LAUNCH(fx.f, kp), CUDA_ERROR_INVALID_VALUE);
	/* both forms */
	CHECK_EQ(LAUNCH(fx.f, 1, 1, 1, 1, 1, 1, 0, NULL, fx.kp, kp),
	    CUDA_ERROR_INVALID_VALUE);
	check_extra_refusals();
}

/* Each launch configuration: the function it names and what comes back. */
static void
check_config_table(void)
{
	static const struct {
		unsigned gx, gy, gz, bx, by, bz, shared;
		int noargs;
		CUresult want;
	} t[] = {
		{ 0, 1, 1, 1, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 0, 1, 1, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 0, 1, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 0, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 1, 0, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 1, 1, 0, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 0x80000000U, 1, 1, 1, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 65536, 1, 1, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 65536, 1, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 1025, 1, 1, 0, 1, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 1, 1025, 1, 0, 1, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 1, 1, 65, 0, 1, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 64, 64, 1, 0, 1, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 0xffffffffU, 0xffffffffU, 64, 0, 1,
		    CUDA_ERROR_INVALID_VALUE },	/* no overflow */
		{ 1, 1, 1, 257, 1, 1, 0, 0, CUDA_ERROR_INVALID_VALUE },
		{ 1, 1, 1, 256, 1, 1, 0, 0, CUDA_SUCCESS },	/* .maxntid */
		{ 1, 1, 1, 1024, 1, 1, 0, 1, CUDA_SUCCESS },	/* device's */
		{ 1, 1, 1, 1, 1, 1, 100 * 1024, 1,
		    CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES },
		{ 1, 1, 1, 1, 1, 1, 99 * 1024 - 1024 + 1, 0,
		    CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES },	/* static counts */
		{ 1, 1, 1, 1, 1, 1, 99 * 1024 - 1024, 0, CUDA_SUCCESS },
		{ 1, 1, 1, 1, 1, 1, 0xffffffffU, 1,
		    CUDA_ERROR_LAUNCH_OUT_OF_RESOURCES }
	};
	size_t i;

	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
		CUresult r = LAUNCH(t[i].noargs ? fx.fnoargs : fx.f, t[i].gx,
		    t[i].gy, t[i].gz, t[i].bx, t[i].by, t[i].bz, t[i].shared,
		    NULL, t[i].noargs ? NULL : fx.kp, NULL);

		if (r != t[i].want)
			printf("FAIL config row %zu: %d, want %d\n", i, (int)r,
			    (int)t[i].want);
		CHECK_EQ(r, t[i].want);
	}
}

void
check_config_refusals(void)
{
	unsigned before;
	size_t sz;

	check_config_table();
	CHECK_EQ(LAUNCH(fx.fnoargs, 1, 1, 1, 1, 1, 65, 0, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "blockDimZ is 65") != NULL);
	CHECK_EQ(LAUNCH(fx.fnoargs, 1, 0, 1, 1, 1, 1, 0, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "gridDimY is zero") != NULL);
	CHECK_EQ(LAUNCH(fx.fnoargs, 1, 1, 1, 64, 64, 1, 0, NULL, NULL, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK(strstr(cudaNativeFailureReason(), "more threads than the "
	    "device") != NULL);
	CHECK_EQ(LAUNCH(fx.fnoargs, 1, 1, 1, 1, 1, 1, 0,
	    (CUstream)(void *)&sz, NULL, NULL), CUDA_ERROR_NOT_SUPPORTED);
	/* a refused launch reaches no executor */
	before = cuda_fake_launch_count();
	CHECK_EQ(LAUNCH(fx.f, 0, 1, 1, 1, 1, 1, 0, NULL, fx.kp, NULL),
	    CUDA_ERROR_INVALID_VALUE);
	CHECK_EQ(cuda_fake_launch_count(), before);
}
