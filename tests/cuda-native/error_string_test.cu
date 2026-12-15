// Copyright (c) 2026 REVYTECH, Inc.
// SPDX-License-Identifier: BSD-2-Clause
//
// error_string_test.cu - cuda-native SDK test input (Track #2433): the two
// error queries of the Runtime API, in the form the Runtime API reference
// documents and every CUDA program calls:
//
//   const char *cudaGetErrorName(cudaError_t error);
//   const char *cudaGetErrorString(cudaError_t error);
//
// The code that does not exist is answered with the documented text
// "unrecognized error code", never a null pointer: a program prints the
// result without a check.  The host half runs against libcudart.

#include <string.h>
#include <type_traits>

#include <cuda_runtime.h>

#include "check.h"

/* ---- the declarations, checked at compile time --------------------------- */
static_assert(std::is_same<decltype(cudaGetErrorString(cudaSuccess)),
    const char *>::value,
    "cudaGetErrorString returns const char *, the documented form");
static_assert(std::is_same<decltype(cudaGetErrorName(cudaSuccess)),
    const char *>::value,
    "cudaGetErrorName returns const char *, the documented form");

#if !defined(__CUDA_ARCH__)

/* The text the Runtime API reference documents for a code it does not know. */
static const char unknown_text[] = "unrecognized error code";

static void names(void)
{
	truth("the name of cudaSuccess is cudaSuccess",
	    strcmp(cudaGetErrorName(cudaSuccess), "cudaSuccess") == 0);
	truth("the name of cudaErrorInvalidValue is cudaErrorInvalidValue",
	    strcmp(cudaGetErrorName(cudaErrorInvalidValue),
	    "cudaErrorInvalidValue") == 0);
	truth("the name of cudaErrorNotSupported is cudaErrorNotSupported",
	    strcmp(cudaGetErrorName(cudaErrorNotSupported),
	    "cudaErrorNotSupported") == 0);
}

static void texts(void)
{
	const char *s = cudaGetErrorString(cudaErrorNotSupported);

	truth("the text of a known code is a string, not null", s != nullptr);
	truth("the text of cudaErrorNotSupported says it is not supported",
	    s != nullptr && strstr(s, "not supported") != nullptr);
	truth("the text of cudaSuccess is not empty",
	    strlen(cudaGetErrorString(cudaSuccess)) > 0);
}

static void unknown_codes(void)
{
	const cudaError_t bad[] = { (cudaError_t)12345, (cudaError_t)-1 };

	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		const char *n = cudaGetErrorName(bad[i]);
		const char *s = cudaGetErrorString(bad[i]);

		truth("the name of an unknown code is a string, never null",
		    n != nullptr);
		truth("the name of an unknown code is the documented text",
		    n != nullptr && strcmp(n, unknown_text) == 0);
		truth("the text of an unknown code is a string, never null",
		    s != nullptr);
		truth("the text of an unknown code is the documented text",
		    s != nullptr && strcmp(s, unknown_text) == 0);
	}
}

/* The queries are not operations: they leave the error of the thread alone. */
static void state_untouched(void)
{
	(void)cudaGetLastError();	/* clear the state first */
	(void)cudaGetErrorString((cudaError_t)12345);
	(void)cudaGetErrorName((cudaError_t)12345);
	bits("asking about an unknown code does not set the error of the thread",
	    (unsigned int)cudaGetLastError(), (unsigned int)cudaSuccess);
}

int main(void)
{
	names();
	texts();
	unknown_codes();
	state_untouched();
	printf("%d passed, %d failed\n", cn_pass, cn_fail);
	return cn_fail > CN_FAIL_LIMIT ? CN_FAIL_LIMIT : cn_fail;
}

#endif /* !__CUDA_ARCH__ */
