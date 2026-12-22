/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * cnfatbin_wire.h - the byte-level helpers the reader and the writer of the
 * container share: little-endian fields, range checks and alignment.  The
 * header is internal to the cuda-native fatbin sources; no tool includes it.
 */
#ifndef CNFATBIN_WIRE_H
#define CNFATBIN_WIRE_H

#include <stdint.h>

/* The number of strings every entry carries: triple, arch and our two. */
#define CNFATBIN_STRINGS_PER_ENTRY 4

/*
 * The cuda-native cubin, version 2: what ptxas writes and what the driver
 * loads.  It is a text header of "key=value" lines in the order below, the
 * separator line, the answer of nvptx-compile verbatim (NVPTXIMG 1, the code
 * of every kernel; empty in a PTX-only cubin), and the PTX text.  The header
 * names the sizes, so a reader takes the two parts without searching.
 *
 *	CUDA-NATIVE-CUBIN 2
 *	arch=sm_120
 *	ptx-version=8.7
 *	ptx-sha256=<64 hex digits of the PTX>
 *	code-sha256=<64 hex digits of the answer>
 *	compiler=nvptx-compile
 *	opt-level=3
 *	debug=0
 *	lineinfo=0
 *	ptx-bytes=<length of the PTX>
 *	code-bytes=<length of the answer>
 *	---
 *
 * The PTX stays in the cubin so that the loader can compile it again for
 * another chip or a newer compiler.
 */
#define CNCUBIN_FORMAT_VERSION		2u
#define CNCUBIN_MAGIC_LINE		"CUDA-NATIVE-CUBIN 2\n"
#define CNCUBIN_SEPARATOR_LINE		"---\n"
/* The first line of the answer of nvptx-compile. */
#define CNCUBIN_ANSWER_MAGIC		"NVPTXIMG 1\n"
#define CNCUBIN_ANSWER_MAGIC_2		"NVPTXIMG 2\n"
#define CNCUBIN_ANSWER_END_LINE		"end\n"
/* The keys of the header, in the order they are written and read. */
#define CNCUBIN_KEY_ARCH		"arch"
#define CNCUBIN_KEY_PTX_VERSION		"ptx-version"
#define CNCUBIN_KEY_PTX_SHA256		"ptx-sha256"
#define CNCUBIN_KEY_CODE_SHA256		"code-sha256"
#define CNCUBIN_KEY_COMPILER		"compiler"
#define CNCUBIN_KEY_OPT_LEVEL		"opt-level"
#define CNCUBIN_KEY_DEBUG		"debug"
#define CNCUBIN_KEY_LINEINFO		"lineinfo"
#define CNCUBIN_KEY_PTX_BYTES		"ptx-bytes"
#define CNCUBIN_KEY_CODE_BYTES		"code-bytes"
/* The whole header, magic line to separator, stays under this. */
#define CNCUBIN_HEADER_MAX		1024u
/* The longest line of the header, newline included. */
#define CNCUBIN_LINE_MAX		160u
#define CNCUBIN_COMPILER_MAX		64
/* The highest optimisation level the header records (-O0 to -O3). */
#define CNCUBIN_OPT_LEVEL_MAX		3u
/* The largest answer and the largest PTX one cubin holds. */
#define CNCUBIN_CODE_MAX		(64u * 1024u * 1024u)
#define CNCUBIN_PTX_MAX			(256u * 1024u * 1024u)
/* A thread has at most this many registers; an entry of the answer says more. */
#define CNCUBIN_GPRS_MAX		255u
/* The limits of version 2 of the answer: the constant data of a module (one
 * constant buffer), its data region and the variables in it (ptx_launch.h of
 * the compiler). */
#define CNCUBIN_CONST_MAX		65536u
#define CNCUBIN_MODULE_MAX		(1ul << 30)
#define CNCUBIN_ALIGN_MAX		4096ul
#define CNCUBIN_VARS_MAX		65536ul
/* Each part of the PTX version "major.minor" fits in 16 bits. */
#define CNCUBIN_PTX_VERSION_PART_MAX	0xffffu
/* The most digits of a decimal number of the header, and of one part of the
 * PTX version (65535 has five) and of the number of an architecture. */
#define CNCUBIN_NUMBER_DIGITS_MAX	10u
#define CNCUBIN_VERSION_DIGITS_MAX	5u
#define CNCUBIN_SM_DIGITS_MAX		4u
/* The words a line of the cubin starts with. */
#define CNCUBIN_ARCH_PREFIX		"sm_"
#define CNCUBIN_ENTRY_PREFIX		"entry "
/* The printable bytes of a header line run from a blank to a tilde; a control
 * byte (below the blank, or the delete byte) ends a line early. */
#define CNCUBIN_PRINTABLE_FIRST		0x20u
#define CNCUBIN_DELETE_BYTE		0x7fu

/* Is the byte a control byte, which a header line may not hold? */
static inline int
cncubin_is_control(unsigned char c)
{
	return c < CNCUBIN_PRINTABLE_FIRST || c == CNCUBIN_DELETE_BYTE;
}

static inline uint16_t
read_le16(const uint8_t *p)
{
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t
read_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	    ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint64_t
read_le64(const uint8_t *p)
{
	return (uint64_t)read_le32(p) | ((uint64_t)read_le32(p + 4) << 32);
}

static inline void
write_le16(uint8_t *p, uint16_t value)
{
	p[0] = (uint8_t)(value & 0xff);
	p[1] = (uint8_t)((value >> 8) & 0xff);
}

static inline void
write_le32(uint8_t *p, uint32_t value)
{
	p[0] = (uint8_t)(value & 0xff);
	p[1] = (uint8_t)((value >> 8) & 0xff);
	p[2] = (uint8_t)((value >> 16) & 0xff);
	p[3] = (uint8_t)((value >> 24) & 0xff);
}

static inline void
write_le64(uint8_t *p, uint64_t value)
{
	write_le32(p, (uint32_t)(value & 0xffffffffu));
	write_le32(p + 4, (uint32_t)((value >> 32) & 0xffffffffu));
}

/*
 * Is the half-open range [offset, offset + length) inside [0, total)?
 * The subtraction never overflows, so the answer is always correct.
 */
static inline int
in_range(uint64_t offset, uint64_t length, uint64_t total)
{
	if (offset > total)
		return 0;
	if (length > total - offset)
		return 0;
	return 1;
}

static inline uint64_t
align_up(uint64_t value, uint64_t alignment)
{
	uint64_t rest = value % alignment;

	if (rest == 0)
		return value;
	return value + (alignment - rest);
}

#endif /* CNFATBIN_WIRE_H */
