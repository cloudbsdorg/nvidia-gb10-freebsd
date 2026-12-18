/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * PTX module initializers, read back through the provider's device memory.
 */
/* Leave two full zero-fill chunks and one trailing byte after the value. */
#define INIT_PARTIAL_BYTES 8194
#define INIT_STRINGIFY(n) #n
#define INIT_EXTENT(n) INIT_STRINGIFY(n)
#define INIT_PROLOGUE ".version 8.0\n.target sm_120\n"

static void
check_initializer_bytes(CUmodule module, const char *name, const void *want,
    size_t size)
{
	CUdeviceptr ptr = 0;
	size_t bytes = 0;
	void *got = calloc(1, size);

	CHECK(got != NULL);
	if (got == NULL)
		return;
	CHECK_EQ(cuModuleGetGlobal(&ptr, &bytes, module, name), CUDA_SUCCESS);
	CHECK_EQ(bytes, size);
	CHECK_EQ(cuMemcpyDtoH(got, ptr, size), CUDA_SUCCESS);
	CHECK(memcmp(got, want, size) == 0);
	free(got);
}

static void
check_initializers(void)
{
	static const char text[] = INIT_PROLOGUE
	    ".visible .global .align 4 .b8 lut[6] = {1, /* byte */ 0xff, 3};\n"
	    ".const .s16 coeff[] = {-1, +2, -32768};\n"
	    ".global .u8 octets[] = {0b101U, 010, 0xFF};\n"
	    ".global .u8 partial[" INIT_EXTENT(INIT_PARTIAL_BYTES) "] = {1};\n"
	    ".global .u32 count = 5;\n"
	    ".global .u64 mask = 0xffffffffffffffffU;\n"
	    ".const .f32 weights[3] = {0f3F800000, -2.5, 1.25e-1};\n"
	    ".global .f64 scale = 0d3ff0000000000000;\n"
	    ".entry k() { ret; }\n";
	static const uint8_t lut[] = {1, UINT8_MAX, 3, 0, 0, 0};
	static const int16_t coeff[] = {-1, 2, INT16_MIN};
	static const uint8_t octets[] = {5, 8, UINT8_MAX};
	/* Span several provider writes and a final partial block. */
	static const uint8_t partial[INIT_PARTIAL_BYTES] = {1};
	static const uint32_t count = 5;
	static const uint64_t mask = UINT64_MAX;
	static const float weights[] = {1, -2.5f, 0.125f};
	static const double scale = 1;
	static const char *const malformed[] = {
		INIT_PROLOGUE ".global .u32 x = ;",
		INIT_PROLOGUE ".global .u32 x = {1};",
		INIT_PROLOGUE ".global .u32 x[1] = 1;",
		INIT_PROLOGUE ".global .u32 x = 0b;",
		INIT_PROLOGUE ".global .u32 x = 0b2;",
		INIT_PROLOGUE ".global .u32 x = 0b+1;",
		INIT_PROLOGUE ".shared .u32 x = 1;",
		INIT_PROLOGUE ".entry k() { .shared .u32 x = 1; ret; }",
		INIT_PROLOGUE ".global .f32 x = 0f+1234567;",
		INIT_PROLOGUE ".global .f32 x = 0x1p0;",
		INIT_PROLOGUE ".global .f32 x = 1.0e+foo;",
		INIT_PROLOGUE ".global .f64 x = 1.0e+;",
		INIT_PROLOGUE ".global .b8 x[] = {1,2} junk;",
		INIT_PROLOGUE ".global .b8 x[1] = {1 /*",
		INIT_PROLOGUE ".global .b8 x[1] = {1} /*",
		INIT_PROLOGUE ".global .b8 x[1] = { /*",
		INIT_PROLOGUE ".global .u32 x = 1",
		INIT_PROLOGUE ".global .u32 x = 1, 2;",
		INIT_PROLOGUE ".const .b8 x[1] = {1,2};",
		INIT_PROLOGUE ".const .b8 x[2] = {1 2};",
		INIT_PROLOGUE ".global .b8 x[] = {};",
		INIT_PROLOGUE ".global .b8 x[2] = {1,;",
		INIT_PROLOGUE ".global .b8 x[2] = {1,2;",
		INIT_PROLOGUE ".extern .global .u32 x = 1;",
		INIT_PROLOGUE ".global .u64 x = some_symbol;",
		INIT_PROLOGUE ".global .u64 x = 18446744073709551616;",
		INIT_PROLOGUE ".global .u32 x = 0x12x;",
		INIT_PROLOGUE ".global .u32 x = 1.5;",
		INIT_PROLOGUE ".global .u32 x = -;",
		INIT_PROLOGUE ".global .f32 x = 0fzzzzzzzz;",
		INIT_PROLOGUE ".global .f32 x = 0f123;",
		INIT_PROLOGUE ".global .f32 x = 0d3ff0000000000000;",
		INIT_PROLOGUE ".global .f32 x = 1.5e-;",
		INIT_PROLOGUE ".global .f32 x = 1.5foo;",
		INIT_PROLOGUE ".global .f32 x = nan;",
		INIT_PROLOGUE ".global .f16 x = 1.0;",
		INIT_PROLOGUE ".global .u32 x = 3; .global .u32 x = 4;",
		INIT_PROLOGUE ".global .u32 x = /*"
	};
	CUmodule module = NULL;
	size_t i;

	cuda_fake_set_poison(1);
	CHECK_EQ(cuModuleLoadData(&module, text), CUDA_SUCCESS);
	cuda_fake_set_poison(0);
	if (module != NULL) {
		check_initializer_bytes(module, "lut", lut, sizeof(lut));
		check_initializer_bytes(module, "coeff", coeff, sizeof(coeff));
		check_initializer_bytes(module, "octets", octets, sizeof(octets));
		check_initializer_bytes(module, "partial", partial, sizeof(partial));
		check_initializer_bytes(module, "count", &count, sizeof(count));
		check_initializer_bytes(module, "mask", &mask, sizeof(mask));
		check_initializer_bytes(module, "weights", weights, sizeof(weights));
		check_initializer_bytes(module, "scale", &scale, sizeof(scale));
		CHECK_EQ(cuModuleUnload(module), CUDA_SUCCESS);
	}
	for (i = 0; i < sizeof(malformed) / sizeof(malformed[0]); i++) {
		module = NULL;
		CHECK_EQ(cuModuleLoadData(&module, malformed[i]),
		    CUDA_ERROR_INVALID_PTX);
		CHECK(module == NULL);
		if (module != NULL)
			CHECK_EQ(cuModuleUnload(module), CUDA_SUCCESS);
	}
}
#undef INIT_PROLOGUE
#undef INIT_EXTENT
#undef INIT_STRINGIFY
#undef INIT_PARTIAL_BYTES
