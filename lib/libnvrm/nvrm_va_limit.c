/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvrm_va_limit.c - how many bits of address the field of a class holds.
 *
 * An address that goes into a field narrower than the VA space is cut when it
 * does not fit: a semaphore release lands at another address, a wait never
 * ends, a launch reads another QMD.  A caller that places such an address
 * asks here, by the class that takes it, and reserves below the limit
 * (nvrm_va_params.limit).  Every row says the header it was read from; a
 * class the rows do not name is refused (NVRM_E_NOTSUP), never guessed.
 *
 * The rows, from the class headers of open-gpu-kernel-modules (the host
 * classes in clNNNf.h, the compute classes in clNNNc0.h, the copy classes in
 * clNNNb5.h):
 *   pushbuffer       GP_ENTRY1_GET_HI 7:0 with GP_ENTRY0_GET 31:2: 40 bits, in
 *                    every host header cl506f.h to clca6f.h.
 *   host semaphore   SEM_ADDR_HI_OFFSET 7:0 (40 bits) in clc36f.h, clc46f.h,
 *                    clc56f.h; 24:0 (57 bits) in clc86f.h, clc96f.h, clca6f.h.
 *   report semaphore SET_REPORT_SEMAPHORE_A_OFFSET_UPPER 7:0 (40 bits) in the
 *                    compute headers cla0c0.h to clc7c0.h.  The headers of the
 *                    later compute classes (clc9c0.h, clcbc0.h, clcdc0.h,
 *                    clcec0.h) hold the class number only: 40 bits is carried
 *                    over for them until a source says more.
 *   QMD address      SEND_PCAS_A_QMD_ADDRESS_SHIFTED8 31:0 (the address shifted
 *                    right by 8): 40 bits, in cla0c0.h to clc7c0.h and
 *                    carried over for the later classes as above.
 *   program          the program, constant buffer and local memory addresses
 *                    of the QMD: 49 bits (the QMD layouts, chips/shared).
 *   copy             OFFSET_IN_UPPER_UPPER 16:0 (49 bits) up to clc7b5.h,
 *                    24:0 (57 bits) from clc8b5.h on.
 */
#include <stdint.h>

#include <nvrm/nvrm.h>

#include "nvrm_va_limit.h"

enum class_kind {
	KIND_HOST = 0x6f,	/* the low byte of a host (GPFIFO) class */
	KIND_COMPUTE = 0xc0,
	KIND_COPY = 0xb5,
	KIND_MASK = 0xff
};

struct va_rule {
	enum nvrm_va_use use;
	enum class_kind	kind;
	uint32_t	first, last;	/* the classes of the row */
	unsigned	bits;
};

enum {
	CLASS_HOST_FIRST = 0x506f, CLASS_HOST_LAST = 0xca6f,
	CLASS_HOST_WIDE_SEMAPHORE = 0xc86f,	/* the first with 25 bits */
	CLASS_COMPUTE_FIRST = 0xa0c0, CLASS_COMPUTE_LAST = 0xcec0,
	CLASS_COPY_FIRST = 0x90b5, CLASS_COPY_LAST = 0xcab5,
	CLASS_COPY_WIDE = 0xc8b5,		/* the first with 25 bits */
	BITS_40 = 40, BITS_49 = 49, BITS_57 = 57
};

static const struct va_rule rules[] = {
	{ NVRM_VA_USE_PUSHBUFFER, KIND_HOST, CLASS_HOST_FIRST,
	    CLASS_HOST_LAST, BITS_40 },
	{ NVRM_VA_USE_HOST_SEMAPHORE, KIND_HOST, CLASS_HOST_FIRST,
	    CLASS_HOST_WIDE_SEMAPHORE - 1, BITS_40 },
	{ NVRM_VA_USE_HOST_SEMAPHORE, KIND_HOST, CLASS_HOST_WIDE_SEMAPHORE,
	    CLASS_HOST_LAST, BITS_57 },
	{ NVRM_VA_USE_REPORT_SEMAPHORE, KIND_COMPUTE, CLASS_COMPUTE_FIRST,
	    CLASS_COMPUTE_LAST, BITS_40 },
	{ NVRM_VA_USE_QMD, KIND_COMPUTE, CLASS_COMPUTE_FIRST,
	    CLASS_COMPUTE_LAST, BITS_40 },
	{ NVRM_VA_USE_PROGRAM, KIND_COMPUTE, CLASS_COMPUTE_FIRST,
	    CLASS_COMPUTE_LAST, BITS_49 },
	{ NVRM_VA_USE_COPY, KIND_COPY, CLASS_COPY_FIRST,
	    CLASS_COPY_WIDE - 1, BITS_49 },
	{ NVRM_VA_USE_COPY, KIND_COPY, CLASS_COPY_WIDE, CLASS_COPY_LAST,
	    BITS_57 },
};

int
nvrm_class_va_limit(uint32_t cls, enum nvrm_va_use use, uint64_t *limit)
{
	unsigned i;

	if (limit == NULL)
		return (NVRM_E_INVAL);
	for (i = 0; i < sizeof(rules) / sizeof(rules[0]); i++) {
		const struct va_rule *r = &rules[i];

		if (r->use != use || (cls & KIND_MASK) != (uint32_t)r->kind ||
		    cls < r->first || cls > r->last)
			continue;
		*limit = 1ULL << r->bits;
		return (NVRM_OK);
	}
	return (NVRM_E_NOTSUP);
}

/*
 * The limit a client of this device uses: the class of the device that takes
 * the address, and the narrowest field known when the device does not name
 * it or the class has no row (an address below it fits every field).
 */
uint64_t
nvrm_va_limit_of_use(const uint32_t classes[NVRM_VA_CLASSES],
    enum nvrm_va_use use)
{
	static const struct { enum nvrm_va_use use; unsigned slot; } by_use[] = {
		{ NVRM_VA_USE_PUSHBUFFER, NVRM_VA_CLASS_HOST },
		{ NVRM_VA_USE_HOST_SEMAPHORE, NVRM_VA_CLASS_HOST },
		{ NVRM_VA_USE_REPORT_SEMAPHORE, NVRM_VA_CLASS_COMPUTE },
		{ NVRM_VA_USE_QMD, NVRM_VA_CLASS_COMPUTE },
		{ NVRM_VA_USE_PROGRAM, NVRM_VA_CLASS_COMPUTE },
		{ NVRM_VA_USE_COPY, NVRM_VA_CLASS_COPY },
	};
	uint64_t limit;
	unsigned i;

	for (i = 0; i < sizeof(by_use) / sizeof(by_use[0]); i++)
		if (by_use[i].use == use &&
		    nvrm_class_va_limit(classes[by_use[i].slot], use,
		    &limit) == NVRM_OK)
			return (limit);
	return (1ULL << BITS_40);
}
