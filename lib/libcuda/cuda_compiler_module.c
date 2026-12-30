/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The module data of the compiler's answer (NVPTXIMG 2): the lines of the
 * answer that carry numbers, read strictly, and the "module" and "var" lines
 * that describe the region of the .global objects of the module.  The
 * grammar is in cuda_compiler.c and in nvptx-compile(1) of the Mesa fork;
 * the region is placed by cuda_module_build.c.
 *
 * Every limit below is the limit the compiler writes under (ptx_launch.h of
 * the fork): an answer past one is refused, so that a damaged or hostile
 * answer cannot make libcuda allocate what the compiler would never ask for.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "cuda_compiler_internal.h"
#include "cuda_internal.h"

#define MODULE_MAX_BYTES CUDA_COMPILER_REGION_MAX_BYTES
#define MODULE_MAX_VARS 65536U
#define MODULE_MAX_ALIGN 4096UL
/* The most digits of a number of a line: it cannot wrap an unsigned long. */
#define NUMBER_DIGITS_MAX 18

/*
 * Read the numbers of a line: WORD, then (when name is not null) one name
 * with no space, then n numbers.  The separators are single spaces, a number
 * is decimal digits only and the line ends after the last one.  0, or -1.
 */
int
cuda_code_fields(const char *line, const char *word, char *name,
    unsigned long *numbers, unsigned n)
{
	size_t wl = strlen(word), len;
	const char *p = line, *blank;
	unsigned i;

	if (strncmp(p, word, wl) != 0 || p[wl] != ' ')
		return (-1);
	p += wl + 1;
	if (name != NULL) {
		blank = strchr(p, ' ');
		if (blank == NULL || blank == p)
			return (-1);
		len = (size_t)(blank - p);
		if (len >= CUDA_PTX_NAME_MAX)
			return (-1);
		memcpy(name, p, len);
		name[len] = '\0';
		p = blank + 1;
	}
	for (i = 0; i < n; i++) {
		unsigned long v = 0;
		unsigned digits = 0;

		while (*p >= '0' && *p <= '9' && digits < NUMBER_DIGITS_MAX) {
			v = v * 10 + (unsigned long)(*p++ - '0');
			digits++;
		}
		if (digits == 0 || (i + 1 < n ? *p != ' ' : *p != '\0'))
			return (-1);
		numbers[i] = v;
		if (i + 1 < n)
			p++;
	}
	return (0);
}

void
cuda_code_module_free(cuda_code *code)
{
	unsigned i;

	for (i = 0; i < code->nvars; i++)
		free(code->vars[i].init);
	free(code->vars);
	code->vars = NULL;
	code->nvars = 0;
	code->module_bytes = 0;
	code->module_align = 0;
}

/* Add the name of the variable just read to the set of the names of the
 * region, an open-addressing table of 1 + the index of a variable (0 is a
 * free slot), so that a name twice is found without a scan of all of them.
 * 1, or 0 when the name is there already. */
static int
name_add(const cuda_code *code, unsigned *set, size_t mask)
{
	const char *name = code->vars[code->nvars].name;
	size_t h = 14695981039346656037ULL, i;

	for (i = 0; name[i] != '\0'; i++)
		h = (h ^ (unsigned char)name[i]) * 1099511628211ULL;
	for (i = h & mask; set[i] != 0; i = (i + 1) & mask)
		if (strcmp(code->vars[set[i] - 1].name, name) == 0)
			return (0);
	set[i] = code->nvars + 1;
	return (1);
}

/* One var line, checked against the region, and its bytes when it has any.
 * pos is the first byte after the line; it moves past the bytes. */
static const char *
var_read(cuda_code *code, const char *line, const unsigned char *data,
    size_t len, size_t *pos, size_t end, unsigned *set, size_t mask)
{
	cuda_code_var *v = &code->vars[code->nvars];
	unsigned long n[3];

	if (cuda_code_fields(line, "var", v->name, n, 3) != 0)
		return ("the compiler's answer has a bad var line");
	v->offset = n[0];
	v->size = n[1];
	if (v->size == 0 || v->offset < end ||
	    v->offset > code->module_bytes ||
	    v->size > code->module_bytes - v->offset)
		return ("the compiler's answer has a var that does not fit "
		    "its region");
	if (n[2] != 0 && n[2] != n[1])
		return ("the compiler's answer has a var whose values are not "
		    "its size");
	if (!name_add(code, set, mask))
		return ("the compiler's answer has two vars of one name");
	if (n[2] != 0) {
		if (n[2] > len - *pos || len - *pos - n[2] < 1 ||
		    data[*pos + n[2]] != '\n')
			return ("the compiler's answer is shorter than its var "
			    "says");
		v->init = malloc((size_t)n[2]);
		if (v->init == NULL)
			return ("no memory is left");
		memcpy(v->init, data + *pos, (size_t)n[2]);
		*pos += (size_t)n[2] + 1;
	}
	code->nvars++;
	return (NULL);
}

/*
 * The block of the module line and its var lines, which stands before the
 * first entry of a version 2 answer.  line is the module line, pos the first
 * byte after it.  NULL when the block is good, else the reason it is not;
 * the variables read so far stay in code (cuda_code_free frees them).
 */
const char *
cuda_code_module_read(cuda_code *code, const char *line,
    const unsigned char *data, size_t len, size_t *pos)
{
	unsigned long n[3];
	char text[CUDA_PTX_NAME_MAX + 96];
	size_t end = 0, mask;
	long used;
	unsigned i, *set;
	const char *why = NULL;

	if (cuda_code_fields(line, "module", NULL, n, 3) != 0)
		return ("the compiler's answer has a bad module line");
	if (n[2] == 0 || n[2] > MODULE_MAX_VARS || n[0] == 0 ||
	    n[0] > MODULE_MAX_BYTES || n[1] == 0 || n[1] > MODULE_MAX_ALIGN ||
	    (n[1] & (n[1] - 1)) != 0)
		return ("the compiler's answer has a module line out of range");
	code->module_bytes = n[0];
	code->module_align = (unsigned)n[1];
	code->vars = calloc(n[2], sizeof(*code->vars));
	/* the set of names: twice the variables rounded to a power of two */
	for (mask = 1; mask < 2 * n[2]; mask <<= 1)
		;
	set = calloc(mask, sizeof(*set));
	if (code->vars == NULL || set == NULL) {
		free(set);
		return ("no memory is left");
	}
	mask--;
	for (i = 0; why == NULL && i < n[2]; i++) {
		used = cuda_code_line(data, len, *pos, text, sizeof(text));
		if (used < 0) {
			why = "the compiler's answer ends inside a line";
			break;
		}
		*pos += (size_t)used;
		why = var_read(code, text, data, len, pos, end, set, mask);
		if (why == NULL)
			end = code->vars[code->nvars - 1].offset +
			    code->vars[code->nvars - 1].size;
	}
	free(set);
	return (why);
}
