/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * offload_growth.c - the count of the registrations that stay behind
 */
#ifdef COUNT_ALLOC
static void
cycle(int times)
{
	struct fatbin_wrapper w;
	int i;

	w.magic = FATBIN_WRAPPER_MAGIC;
	w.version = 1;
	w.data = image;
	w.unused = NULL;
	for (i = 0; i < times; i++) {
		void **handle = __cudaRegisterFatBinary(&w);

		if (handle != NULL) {
			(void)__cudaRegisterFunction(handle,
			    (void *)(uintptr_t)0x9000, "vadd", "vadd", 1, NULL,
			    NULL, NULL, NULL, NULL);
			__cudaUnregisterFatBinary(handle);
		}
		if (getenv("OFFLOAD_PLANT_LEAK") != NULL)
			(void)malloc(8);	/* the planted leak: the check must fail */
		/* a refusal, on the error path, allocates and frees too */
		{
			uint8_t keep = image[0];

			image[0] ^= 0x33;
			(void)__cudaRegisterFatBinary(&w);
			image[0] = keep;
		}
	}
}

static int
growth_mode(void)
{
	static uint8_t good[IMAGE_MAX];
	long base, after_n, after_10n;
	size_t size = build(1, good, sizeof(good));
	const int n = 500;

	CHECK(size > 0);
	memcpy(image, good, size);
	cycle(50);	/* warm-up: one-time setup is done */
	/* the cubin-only path: register, launch refused, unregister */
	{
		long b0, i;

		CHECK(cubin_only(image, sizeof(image)) > 0);
		/* one call is the warm-up; the baseline follows it, and each
		 * call must be the refusal of the launch, not a failure of
		 * the registration */
		CHECK_EQ(cubin_launch_once(), cudaErrorNoKernelImageForDevice);
		b0 = atomic_load(&live_blocks);
		for (i = 0; i < 2200; i++)
			if (cubin_launch_once() !=
			    cudaErrorNoKernelImageForDevice) {
				CHECK(0);
				break;
			}
		CHECK_EQ(atomic_load(&live_blocks), b0);
		CHECK_EQ(cudaNativeFatBinaryCount(), 0);
		CHECK_EQ(cudart_kernel_count(), 0);
		memcpy(image, good, size);
	}
	base = atomic_load(&live_blocks);
	cycle(n);
	after_n = atomic_load(&live_blocks);
	cycle(10 * n);
	after_10n = atomic_load(&live_blocks);
	printf("growth: warm %ld, after N %ld, after 10N %ld live blocks\n",
	    base, after_n, after_10n);
	CHECK_EQ(after_n, base);
	CHECK_EQ(after_10n, base);
	CHECK_EQ(cudaNativeFatBinaryCount(), 0);
	return (t_done("growth"));
}
#endif
