/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * offload_handles.c - the stale foreign and double freed handles
 */
static int
handles_mode(void)
{
	static uint8_t good[IMAGE_MAX];
	struct fatbin_wrapper w;
	void **a, **b;
	size_t size = build(0, good, sizeof(good));

	CHECK(size > 0);
	memcpy(image, good, size);
	w.magic = FATBIN_WRAPPER_MAGIC;
	w.version = 1;
	w.data = image;
	w.unused = NULL;
	a = __cudaRegisterFatBinary(&w);
	b = __cudaRegisterFatBinary(&w);
	CHECK(a != NULL && b != NULL && a != b);
	CHECK_EQ(__cudaRegisterFunction(a, (void *)(uintptr_t)0x1000, "vadd",
	    "vadd", 1, NULL, NULL, NULL, NULL, NULL), 0);
	/* A kernel of the first is not the second's: unregister the first and
	 * the second keeps its own. */
	CHECK_EQ(__cudaRegisterFunction(b, (void *)(uintptr_t)0x2000, "vadd",
	    "vadd", 1, NULL, NULL, NULL, NULL, NULL), 0);
	__cudaUnregisterFatBinary(a);
	CHECK(cudart_kernel_lookup((void *)(uintptr_t)0x1000) == NULL);
	CHECK(cudart_kernel_lookup((void *)(uintptr_t)0x2000) != NULL);
	/* A double unregister, a stale handle, a foreign handle and a handle
	 * that is not a registration at all. */
	__cudaUnregisterFatBinary(a);
	CHECK_EQ(__cudaRegisterFunction(a, (void *)(uintptr_t)0x3000, "k", "k",
	    1, NULL, NULL, NULL, NULL, NULL), 1);
	CHECK(cudart_kernel_lookup((void *)(uintptr_t)0x3000) == NULL);
	{
		static void *foreign[2];

		__cudaUnregisterFatBinary(foreign);
		CHECK_EQ(__cudaRegisterFunction(foreign,
		    (void *)(uintptr_t)0x4000, "k", "k", 1, NULL, NULL, NULL,
		    NULL, NULL), 1);
	}
	CHECK(cudart_kernel_lookup((void *)(uintptr_t)0x2000) != NULL);
	__cudaUnregisterFatBinary(b);
	CHECK_EQ(cudart_kernel_count(), 0);
	CHECK_EQ(cudaNativeFatBinaryCount(), 0);
	return (t_done("handles"));
}
