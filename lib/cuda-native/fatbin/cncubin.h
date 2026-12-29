/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cncubin.h - the cuda-native cubin, version 2: the compiled image of one
 * architecture.  ptxas writes it, cuda-objdump lists it, and the driver and
 * the runtime read it.  The layout is in cnfatbin_wire.h and in nvptxas(5);
 * it is our own format and has nothing in common with NVIDIA's cubin.
 */
#ifndef CNCUBIN_H
#define CNCUBIN_H

#include <stddef.h>
#include <stdint.h>

#include "cnfatbin.h"
#include "cnfatbin_wire.h"

/* The longest name of a kernel in the answer of the compiler. */
#define CNCUBIN_NAME_MAX 256

/* Every way a cubin can be refused; cncubin_strerror() has the words. */
enum cncubin_error {
	CNCUBIN_OK = 0,
	CNCUBIN_E_SHORT,	/* fewer bytes than a header */
	CNCUBIN_E_MAGIC,	/* not a cubin of this version */
	CNCUBIN_E_HEADER,	/* a header line is missing, bad or out of order */
	CNCUBIN_E_ARCH,		/* the architecture is not sm_<N> with a or f */
	CNCUBIN_E_PTX_VERSION,	/* the PTX version is not <major>.<minor> */
	CNCUBIN_E_SIZES,	/* the sizes do not add up to the bytes given */
	CNCUBIN_E_LIMIT,	/* a part is larger than the format allows */
	CNCUBIN_E_PTX_SHA,	/* the PTX is not the one the header hashed */
	CNCUBIN_E_CODE_SHA,	/* the answer is not the one the header hashed */
	CNCUBIN_E_ANSWER,	/* the answer of the compiler is malformed */
	CNCUBIN_E_NOMEM,
	CNCUBIN_ERROR_COUNT
};

/* What the header says, and where the two parts are in the bytes. */
struct cncubin_info {
	char arch[CNFATBIN_ARCH_MAX];	/* "sm_120a" */
	unsigned sm;			/* 120 */
	char suffix;			/* 'a', 'f' or 0 */
	unsigned ptx_major;		/* the PTX .version of the text */
	unsigned ptx_minor;
	char ptx_sha256[CNFATBIN_SHA256_HEX_MAX + 1];
	char code_sha256[CNFATBIN_SHA256_HEX_MAX + 1];
	char compiler[CNCUBIN_COMPILER_MAX];
	unsigned opt_level;		/* 0 to 3 */
	int debug;
	int lineinfo;
	size_t code_offset;		/* the answer; code_bytes is 0 when none */
	size_t code_bytes;
	size_t ptx_offset;
	size_t ptx_bytes;
};

/* One kernel of the answer: its name and what the compiler said of it. */
struct cncubin_entry {
	char name[CNCUBIN_NAME_MAX + 1];
	unsigned long code_bytes;
	unsigned long gprs;
	unsigned long shared_bytes;
	unsigned long local_bytes;
	unsigned long const_bytes;	/* the constant data of the module (version 2) */
};

const char *cncubin_strerror(enum cncubin_error err);

/* Do the bytes start with the magic line of the cubin? */
int cncubin_has_magic(const uint8_t *data, size_t size);

/*
 * Read a cubin: the header, the sizes, both digests and the framing of the
 * answer are checked, and nothing is read past size.  A cubin with no answer
 * (code_bytes 0) is a PTX-only cubin and is accepted.
 */
enum cncubin_error cncubin_open(const uint8_t *data, size_t size,
    struct cncubin_info *info);

/*
 * The whole length of the cubin that starts at data, from its header alone:
 * avail is the number of bytes of the header that may be read (at least
 * CNCUBIN_HEADER_MAX when the cubin is longer than that).  The driver takes
 * a module image without a length, and this is how it finds the end of one.
 */
enum cncubin_error cncubin_total_size(const uint8_t *data, size_t avail,
    size_t *total);

/*
 * Write a cubin.  The caller fills arch, ptx_major, ptx_minor, compiler,
 * opt_level, debug and lineinfo of info; the digests, the sizes and the
 * offsets are made here, and info comes back complete.  The answer may be
 * empty.  The result is malloc'd; free it with free().
 */
enum cncubin_error cncubin_write(struct cncubin_info *info,
    const uint8_t *code, size_t code_bytes, const uint8_t *ptx,
    size_t ptx_bytes, uint8_t **out, size_t *out_size);

/*
 * The kernels of an answer (NVPTXIMG 1 or 2), checked against its own framing:
 * a version 2 answer may start with the module data region ("module" and
 * "var" lines) and has the size of the constant data on every entry line.
 * entries and count may be NULL to check only; otherwise the list is
 * malloc'd (free it with free()), in the order of the answer.
 */
enum cncubin_error cncubin_answer_entries(const uint8_t *answer, size_t size,
    struct cncubin_entry **entries, size_t *count);

/* The architecture "sm_<N>[a|f]": its number and its suffix. */
int cncubin_parse_arch(const char *arch, unsigned *sm, char *suffix);

#endif /* CNCUBIN_H */
