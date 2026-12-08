/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * api_test_container.c - the_container_of_the_fat_binary
 */
/* The container of the fat binary: what the registration accepts. */
static int
container_mode(int argc, char **argv)
{
	/* The scan of a header reads up to the limit of the header: the buffer
	 * is as long as the limit, and zeroed. */
	static char data[70000];
	struct fatbin_wrapper wrapper;
	void **handle;
	unsigned members = 0;
	size_t i;
	int length;

	(void)argc;
	(void)argv;

	wrapper.magic = FATBIN_WRAPPER_MAGIC;
	wrapper.version = 1;
	wrapper.data = data;
	wrapper.unused = NULL;

	/* Two members: an ELF image first, the PTX second.  Both count. */
	length = snprintf(data, sizeof(data), FATBIN_MAGIC
	    "member kind=elf sm=120 size=4 sha256=00\n"
	    "member kind=ptx sm=120 size=%zu sha256=00\n---\nELF!%s",
	    strlen(vadd_ptx), vadd_ptx);
	CHECK(length > 0);
	handle = __cudaRegisterFatBinary(&wrapper);
	CHECK(handle != NULL);
	CHECK_EQ(cudaNativeFatBinaryMembers(cudaNativeFatBinaryCount() - 1,
	    &members), 1);
	CHECK_EQ(members, 2);
	CHECK_EQ(__cudaRegisterFunction(handle, (void *)(uintptr_t)0x6000,
	    "vadd", "vadd", 1024, NULL, NULL, NULL, NULL, NULL), 0);
	{
		int n = 1;
		void *a = NULL;
		void *args[4];

		CHECK_EQ(cudaMalloc(&a, 64), cudaSuccess);
		args[0] = args[1] = args[2] = &a;
		args[3] = &n;
		/* The PTX member is found behind the image of the first. */
		CHECK_EQ(cudaLaunchKernel((void *)(uintptr_t)0x6000,
		    dim3_of(1, 1, 1), dim3_of(1, 1, 1), args, 0, 0), cudaSuccess);
		CHECK_EQ(cudaFree(a), cudaSuccess);
	}
	__cudaUnregisterFatBinary(handle);

	/* A line that is not a member line, a size that is not a number, a
	 * member with no size, a size over the limit, a line without its end,
	 * a header without its terminator. */
	{
		static const char *const bad[] = {
			FATBIN_MAGIC "nonsense\n---\n",
			FATBIN_MAGIC "member kind=ptx sm=120 size=x\n---\n",
			FATBIN_MAGIC "member kind=ptx sm=120\n---\n",
			FATBIN_MAGIC "member kind=ptx sm=120 size=999999999999\n---\n",
			FATBIN_MAGIC "member kind=ptx sm=120 size=4",
			FATBIN_MAGIC "member kind=ptx sm=120 size=4\n"
			    "member kind=ptx sm=120 size=4\n"
		};

		for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
			memset(data, 0, sizeof(data));
			memcpy(data, bad[i], strlen(bad[i]));
			handle = __cudaRegisterFatBinary(&wrapper);
			CHECK(handle == NULL);
		}
	}
	/* A line longer than the runtime reads. */
	memset(data, 'a', sizeof(data));
	memcpy(data, FATBIN_MAGIC "member kind=ptx sm=120 size=4 sha256=",
	    strlen(FATBIN_MAGIC "member kind=ptx sm=120 size=4 sha256="));
	data[300] = '\n';
	data[301] = '\0';
	handle = __cudaRegisterFatBinary(&wrapper);
	CHECK(handle == NULL);
	/* A wrapper that carries no data. */
	wrapper.data = NULL;
	handle = __cudaRegisterFatBinary(&wrapper);
	CHECK(handle == NULL);
	/* A fat binary without a PTX image registers; its launch has no image. */
	wrapper.data = data;
	memset(data, 0, sizeof(data));
	memcpy(data, FATBIN_MAGIC "member kind=elf sm=120 size=2 sha256=00\n---\nEL",
	    strlen(FATBIN_MAGIC "member kind=elf sm=120 size=2 sha256=00\n---\nEL"));
	handle = __cudaRegisterFatBinary(&wrapper);
	CHECK(handle != NULL);
	__cudaUnregisterFatBinary(handle);
	/* An unknown handle is not a registration; a null one neither. */
	__cudaUnregisterFatBinary(NULL);
	CHECK_EQ(__cudaRegisterFunction(NULL, (void *)(uintptr_t)0x7000, "k",
	    "k", 1, NULL, NULL, NULL, NULL, NULL), 1);
	CHECK_EQ(__cudaRegisterFunction((void **)(uintptr_t)0x10,
	    (void *)(uintptr_t)0x7000, "k", "k", 1, NULL, NULL, NULL, NULL,
	    NULL), 1);

	return (t_done("container"));
}
