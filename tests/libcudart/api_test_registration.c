/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * api_test_registration.c - the_registration_of_a_fat_binary
 */
static int
registration_mode(int argc, char **argv)
{
	struct fatbin_wrapper wrapper;
	void **handle = NULL;
	void **other = NULL;
	char name[256];
	char buffer[256];
	dim3 grid, block;
	size_t shared = 0;
	void *stream = NULL;
	unsigned count;
	unsigned members = 0;

	(void)argc;
	(void)argv;

	/* The registration contract of clang's CUDA mode. */
	wrapper.magic = FATBIN_WRAPPER_MAGIC;
	wrapper.version = 1;
	wrapper.data = fatbin_body;
	wrapper.unused = NULL;
	handle = __cudaRegisterFatBinary(&wrapper);
	CHECK(handle != NULL);
	CHECK_EQ(cudaNativeKernelCount(), 0);
	CHECK_EQ(cudaNativeFatBinaryCount(), 1);
	CHECK_EQ(cudaNativeFatBinaryMembers(0, &members), 1);
	CHECK_EQ(members, 1);

	/* A kernel of the fat binary. */
	CHECK_EQ(__cudaRegisterFunction(handle, (void *)(uintptr_t)0x1000,
	    "_Z4vaddPfS_Pfi", "vadd", 1024, NULL, NULL, NULL, NULL, NULL), 0);
	CHECK_EQ(cudaNativeKernelCount(), 1);
	CHECK_EQ(cudaNativeKernelName(0, name, sizeof(name)), 1);
	CHECK_STR(name, "vadd");
	/* The lookup by the host stub is how a launch finds its kernel. */
	CHECK_EQ(cudaNativeKernelHostStub((void *)(uintptr_t)0x1000, buffer,
	    sizeof(buffer)), 1);
	CHECK_STR(buffer, "vadd");
	CHECK_EQ(cudaNativeKernelHostStub((void *)(uintptr_t)0x2000, buffer,
	    sizeof(buffer)), 0);
	/* A buffer that cannot hold the whole name gets nothing. */
	CHECK_EQ(cudaNativeKernelHostStub((void *)(uintptr_t)0x1000, buffer, 2), 0);
	CHECK_EQ(cudaNativeKernelName(0, buffer, 2), 0);
	CHECK_EQ(cudaNativeKernelName(1, buffer, sizeof(buffer)), 0);

	/* The image of this fat binary is not PTX: the launch reaches the
	 * driver, the driver refuses the module, and the refusal is the
	 * error of the launch. */
	{
		void *args[] = { NULL };

		CHECK_EQ(cudaLaunchKernel((void *)(uintptr_t)0x1000, dim3_of(1, 1, 1),
		    dim3_of(32, 1, 1), args, 0, 0), cudaErrorInvalidPtx);
		REASON_NAMES("did not load the module");
	}

	/* A pop with nothing pushed is a launch without a configuration. */
	CHECK_EQ(__cudaPopCallConfiguration(&grid, &block, &shared, &stream),
	    cudaErrorInvalidConfiguration);
	REASON_NAMES("no launch configuration");
	CHECK_EQ(cudaGetLastError(), cudaErrorInvalidConfiguration);

	/* The configuration of a launch is per thread. */
	CHECK_EQ(__cudaPushCallConfiguration(dim3_of(2, 1, 1), dim3_of(32, 1, 1), 16,
	    (void *)(uintptr_t)0x1000), 0);
	memset(&grid, 0, sizeof(grid));
	memset(&block, 0, sizeof(block));
	CHECK_EQ(__cudaPopCallConfiguration(&grid, &block, &shared, &stream), 0);
	CHECK_EQ(grid.x, 2);
	CHECK_EQ(grid.y, 1);
	CHECK_EQ(grid.z, 1);
	CHECK_EQ(block.x, 32);
	CHECK_EQ(block.y, 1);
	CHECK_EQ(block.z, 1);
	CHECK_EQ(shared, 16);
	CHECK(stream == (void *)(uintptr_t)0x1000);
	/* The pop takes the configuration: a second pop finds none. */
	CHECK_EQ(__cudaPopCallConfiguration(&grid, &block, &shared, &stream),
	    cudaErrorInvalidConfiguration);
	CHECK_EQ(cudaGetLastError(), cudaErrorInvalidConfiguration);

	/* A fat binary that is not ours is refused. */
	other = __cudaRegisterFatBinary(NULL);
	CHECK(other == NULL);
	wrapper.magic = 0;
	other = __cudaRegisterFatBinary(&wrapper);
	CHECK(other == NULL);
	wrapper.magic = FATBIN_WRAPPER_MAGIC;
	wrapper.data = "not a fat binary";
	other = __cudaRegisterFatBinary(&wrapper);
	CHECK(other == NULL);
	/* A refused fat binary is not a registration. */
	CHECK_EQ(cudaNativeFatBinaryCount(), 1);

	/* The variables, the surfaces and the textures of a module: the
	 * runtime holds none of them, and registering one changes
	 * nothing. */
	__cudaRegisterVar(handle, (void *)(uintptr_t)0x4000, "0x0", "var", 0, 4,
	    0, 1);
	__cudaRegisterManagedVar(handle, (void *)(uintptr_t)0x5000, "0x0",
	    "mvar", 4, 0);
	__cudaRegisterSurface(handle, (void *)(uintptr_t)0x6000, "0x0", "surf",
	    0, 0);
	__cudaRegisterTexture(handle, (void *)(uintptr_t)0x7000, "0x0", "tex",
	    0, 0, 0);
	CHECK_EQ(cudaNativeKernelCount(), 1);

	/* The end of a registration changes nothing. */
	__cudaRegisterFatBinaryEnd(handle);
	count = cudaNativeKernelCount();
	CHECK_EQ(count, 1);

	/* A second fat binary has its own kernels. */
	wrapper.data = fatbin_body;
	handle = __cudaRegisterFatBinary(&wrapper);
	CHECK(handle != NULL);
	CHECK_EQ(cudaNativeFatBinaryCount(), 2);
	CHECK_EQ(__cudaRegisterFunction(handle, (void *)(uintptr_t)0x3000,
	    "_Z4subfPfS_Pfi", "sub", 1024, NULL, NULL, NULL, NULL, NULL), 0);
	CHECK_EQ(cudaNativeKernelCount(), 2);
	CHECK_EQ(cudaNativeKernelName(1, name, sizeof(name)), 1);
	CHECK_STR(name, "sub");

	/* The end of the process takes the registrations away. */
	__cudaUnregisterFatBinary(handle);
	count = cudaNativeKernelCount();
	CHECK_EQ(count, 1);

	return (t_done("registration"));
}
