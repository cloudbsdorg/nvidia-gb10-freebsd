/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The driver seam: the table of the driver functions the runtime calls,
 * filled by dlopen and dlsym on first use.  The shared library and the
 * static archive are the same objects, and neither names libcuda in its
 * link line: the program that links the archive needs -lrt -lpthread -ldl
 * and nothing else, and the driver is found when the first runtime call
 * needs it.
 *
 * The driver library is libcuda.so.1.  CUDA_NATIVE_DRIVER_LIBRARY names
 * another one (a path, or a name the loader resolves); a set-id program
 * never reads the variable.
 *
 * A build with CUDART_DRIVER_DIRECT fills the table from the driver
 * functions the program links itself, so a test can put the driver and the
 * runtime in one program.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef CUDART_DRIVER_DIRECT
#include <dlfcn.h>
#endif

#include "cudart_driver.h"

/* The name the loader is asked for, and the variable that replaces it. */
#define CUDART_DRIVER_LIBRARY_DEFAULT "libcuda.so.1"
#define CUDART_DRIVER_LIBRARY_VARIABLE "CUDA_NATIVE_DRIVER_LIBRARY"

struct cudart_driver_table cudart_driver_api;

#ifdef CUDART_DRIVER_DIRECT

int
cudart_driver_load(char *reason, size_t size)
{
	(void)reason;
	(void)size;
#define CUDART_DRIVER_FILL(name) cudart_driver_api.name = name;
	CUDART_DRIVER_FUNCTIONS(CUDART_DRIVER_FILL)
	CUDART_DRIVER_OPTIONAL_FUNCTIONS(CUDART_DRIVER_FILL)
#undef CUDART_DRIVER_FILL
	return (0);
}

#else /* !CUDART_DRIVER_DIRECT */

/* The library asked for: the variable's value unless the program is set-id
 * or the value is empty. */
static const char *
library_name(int *from_variable)
{
	const char *value = NULL;

	*from_variable = 0;
	if (!issetugid())
		value = getenv(CUDART_DRIVER_LIBRARY_VARIABLE);
	if (value == NULL || value[0] == '\0')
		return (CUDART_DRIVER_LIBRARY_DEFAULT);
	*from_variable = 1;
	return (value);
}

/* Say that the library could not be opened.  The reason starts with the
 * name of the driver library, the one the user knows, and carries the
 * loader's words and what to do. */
static void
open_failure(char *reason, size_t size, const char *name, int from_variable,
    const char *loader)
{
	if (from_variable)
		(void)snprintf(reason, size,
		    "%s not found: cannot open %s, named by %s (the loader "
		    "said: %s); name an existing driver library or unset %s",
		    CUDART_DRIVER_LIBRARY_DEFAULT, name,
		    CUDART_DRIVER_LIBRARY_VARIABLE,
		    loader != NULL ? loader : "no reason",
		    CUDART_DRIVER_LIBRARY_VARIABLE);
	else
		(void)snprintf(reason, size,
		    "%s not found: the loader said: %s; install the driver "
		    "library or set %s to its path",
		    CUDART_DRIVER_LIBRARY_DEFAULT,
		    loader != NULL ? loader : "no reason",
		    CUDART_DRIVER_LIBRARY_VARIABLE);
}

/* Time: O(slots).  Space: O(1). */
int
cudart_driver_load(char *reason, size_t size)
{
	struct cudart_driver_table table;
	const char *name;
	const char *missing = NULL;
	void *handle;
	int from_variable;

	memset(&table, 0, sizeof(table));
	name = library_name(&from_variable);
	handle = dlopen(name, RTLD_NOW | RTLD_LOCAL);
	if (handle == NULL) {
		open_failure(reason, size, name, from_variable, dlerror());
		return (-1);
	}
	/* The driver functions are required; a missing one refuses the
	 * library and names the function. */
#define CUDART_DRIVER_RESOLVE(name_)					\
	if (missing == NULL) {						\
		table.name_ = (__typeof__(table.name_))			\
		    dlsym(handle, #name_);				\
		if (table.name_ == NULL)				\
			missing = #name_;				\
	}
	CUDART_DRIVER_FUNCTIONS(CUDART_DRIVER_RESOLVE)
#undef CUDART_DRIVER_RESOLVE
	if (missing != NULL) {
		(void)snprintf(reason, size,
		    "%s lacks %s; it is not a CUDA driver library of this SDK; "
		    "%s", name, missing, from_variable ?
		    "point " CUDART_DRIVER_LIBRARY_VARIABLE " at the SDK's "
		    CUDART_DRIVER_LIBRARY_DEFAULT " or unset it" :
		    "put the SDK's " CUDART_DRIVER_LIBRARY_DEFAULT " first in "
		    "the loader path or set " CUDART_DRIVER_LIBRARY_VARIABLE
		    " to its path");
		(void)dlclose(handle);
		return (-1);
	}
	/* Missing optional entry points leave their slots empty. */
#define CUDART_DRIVER_OPTIONAL(name_)					\
	table.name_ = (__typeof__(table.name_)) dlsym(handle, #name_);
	CUDART_DRIVER_OPTIONAL_FUNCTIONS(CUDART_DRIVER_OPTIONAL)
#undef CUDART_DRIVER_OPTIONAL
	cudart_driver_api = table;
	return (0);
}

#endif /* CUDART_DRIVER_DIRECT */

const char *
cudart_driver_failure_reason(void)
{
	if (cudart_driver_api.cudaNativeFailureReason == NULL)
		return (NULL);
	return (cudart_driver_api.cudaNativeFailureReason());
}

const char *
cudart_driver_provider_in_use(void)
{
	if (cudart_driver_api.cudaNativeProviderInUse == NULL)
		return (NULL);
	return (cudart_driver_api.cudaNativeProviderInUse());
}

int
cudart_driver_provider_hint(const char *name, char *buffer, size_t size)
{
	if (cudart_driver_api.cudaNativeProviderHint == NULL)
		return (0);
	return (cudart_driver_api.cudaNativeProviderHint(name, buffer, size));
}
