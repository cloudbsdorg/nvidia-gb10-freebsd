/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * ptxas_input.c - read the PTX and check what ptxas needs of it before the
 * helper runs: one .target that equals --gpu-name, and a .version line.
 * The helper does the rest of the checking; these two facts also go into
 * the header of the cubin.  It also notes whether the module has a kernel
 * (a .entry outside a comment): ptxas_run.c does not ask the helper about a
 * module with none.
 */
#include <stdlib.h>
#include <string.h>

#include "cntool.h"
#include "ptxas.h"

#define DIRECTIVE_TARGET ".target"
#define DIRECTIVE_VERSION ".version"
#define DIRECTIVE_ENTRY ".entry"

/* Is the line (not ended by a newline) the directive, after blanks? */
static const char *
directive_value(const char *line, size_t len, const char *directive)
{
	size_t dlen = strlen(directive), i = 0;

	while (i < len && (line[i] == ' ' || line[i] == '\t'))
		i++;
	if (len - i <= dlen || strncmp(line + i, directive, dlen) != 0 ||
	    (line[i + dlen] != ' ' && line[i + dlen] != '\t'))
		return NULL;
	i += dlen;
	while (i < len && (line[i] == ' ' || line[i] == '\t'))
		i++;
	return line + i;
}

/* Stop at horizontal whitespace, a comma, a line comment or a line ending. */
static size_t
token_length(const char *text, const char *end)
{
	size_t n = 0;

	while (text + n < end && text[n] != ' ' && text[n] != '\t' &&
	    text[n] != ',' && text[n] != '\r') {
		if (text[n] == '/' && text + n + 1 < end && text[n + 1] == '/')
			break;
		n++;
	}
	return n;
}

/* The ".version M.N" of one line. */
static int
parse_version(const char *value, const char *end, struct ptxas_input *input)
{
	unsigned long major = 0, minor = 0;
	size_t digits = 0;

	while (value < end && *value >= '0' && *value <= '9' && digits < CNCUBIN_VERSION_DIGITS_MAX) {
		major = major * 10 + (unsigned long)(*value++ - '0');
		digits++;
	}
	if (digits == 0 || value >= end || *value != '.')
		return -1;
	value++;
	digits = 0;
	while (value < end && *value >= '0' && *value <= '9' && digits < CNCUBIN_VERSION_DIGITS_MAX) {
		minor = minor * 10 + (unsigned long)(*value++ - '0');
		digits++;
	}
	if (digits == 0)
		return -1;
	if (major > CNCUBIN_PTX_VERSION_PART_MAX ||
	    minor > CNCUBIN_PTX_VERSION_PART_MAX)
		return -1;
	input->ptx_major = (unsigned)major;
	input->ptx_minor = (unsigned)minor;
	return 0;
}

/* Can the character continue a PTX identifier? */
static int
identifier_char(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
	    (c >= '0' && c <= '9') || c == '_' || c == '$';
}

/* The index after the string that starts at TEXT[I] (a quote): "..." with
 * backslash escapes, to the closing quote or the end of the line.
 * Time: O(string).  Space: O(1). */
static size_t
skip_string(const char *text, size_t size, size_t i)
{
	i++;
	while (i < size && text[i] != '"' && text[i] != '\n')
		i += text[i] == '\\' && i + 1 < size && text[i + 1] != '\n' ? 2 : 1;
	return i + 1;
}

/* The index of the end of the line comment that starts at TEXT[I].
 * Time: O(comment).  Space: O(1). */
static size_t
skip_line_comment(const char *text, size_t size, size_t i)
{
	while (i < size && text[i] != '\n')
		i++;
	return i;
}

/* The index after the block comment that starts at TEXT[I]; the end of the
 * text for one that is not closed.  Time: O(comment).  Space: O(1). */
static size_t
skip_block_comment(const char *text, size_t size, size_t i)
{
	i += 2;
	while (i < size && !(text[i] == '*' && i + 1 < size &&
	    text[i + 1] == '/'))
		i++;
	return i + 2;
}

/* Is TEXT[I] the start of the two-character mark MARK? */
static int
mark_at(const char *text, size_t size, size_t i, const char *mark)
{
	return i + 1 < size && text[i] == mark[0] && text[i + 1] == mark[1];
}

/* Is the directive at TEXT[I], with a word boundary after it? */
static int
entry_at(const char *text, size_t size, size_t i)
{
	static const char entry[] = DIRECTIVE_ENTRY;
	size_t elen = sizeof(entry) - 1;

	return size - i >= elen && memcmp(text + i, entry, elen) == 0 &&
	    (size - i == elen || !identifier_char(text[i + elen]));
}

/* Does the PTX hold a .entry directive outside its comments (// to the end
 * of the line, and from the opening to the closing mark of a block comment)
 * and outside its strings?  A comment mark inside a string (a .file path) is
 * no comment.  A .entry that follows another directive without a blank
 * counts, and so does one that ends a file.  Time: O(bytes).  Space: O(1). */
static int
text_has_entry(const char *text, size_t size)
{
	size_t i = 0;

	while (i < size) {
		if (text[i] == '"')
			i = skip_string(text, size, i);
		else if (mark_at(text, size, i, "//"))
			i = skip_line_comment(text, size, i);
		else if (mark_at(text, size, i, "/*"))
			i = skip_block_comment(text, size, i);
		else if (entry_at(text, size, i))
			return 1;
		else
			i++;
	}
	return 0;
}

/* What the lines of the PTX say about the target and the version. */
struct ptx_facts {
	unsigned targets;
	char target[CNFATBIN_ARCH_MAX];
	int have_version;
	int bad_version;
};

/* Time: O(bytes).  Space: O(1). */
static void
scan_lines(struct ptxas_input *input, struct ptx_facts *facts)
{
	const char *p = input->text, *end = input->text + input->size;

	memset(facts, 0, sizeof(*facts));
	while (p < end) {
		const char *nl = memchr(p, '\n', (size_t)(end - p));
		const char *line_end = nl != NULL ? nl : end, *value;
		size_t n;

		value = directive_value(p, (size_t)(line_end - p),
		    DIRECTIVE_TARGET);
		if (value != NULL) {
			facts->targets++;
			n = token_length(value, line_end);
			if (facts->targets == 1 && n < sizeof(facts->target)) {
				memcpy(facts->target, value, n);
				facts->target[n] = '\0';
			} else if (facts->targets == 1) {
				snprintf(facts->target, sizeof(facts->target),
				    "%s", "?");
			}
		}
		value = directive_value(p, (size_t)(line_end - p),
		    DIRECTIVE_VERSION);
		if (value != NULL && !facts->have_version &&
		    !facts->bad_version) {
			if (parse_version(value, line_end, input) == 0)
				facts->have_version = 1;
			else
				facts->bad_version = 1;
		}
		p = nl != NULL ? nl + 1 : end;
	}
}

/* Time: O(file bytes).  Space: O(file bytes). */
void
ptxas_read_input(const struct ptxas_options *options,
    struct ptxas_input *input)
{
	enum cntool_read_result reason;
	struct ptx_facts facts;
	unsigned sm;
	char suffix;
	uint8_t *bytes = NULL;

	memset(input, 0, sizeof(*input));
	if (cncubin_parse_arch(options->gpu_name, &sm, &suffix) != 0)
		ptxas_fail(PTXAS_EXIT_REFUSED, "--gpu-name must be sm_<N> with "
		    "an optional a or f suffix: %s", options->gpu_name);
	reason = cntool_read_file(options->input, &bytes, &input->size);
	if (reason != CNTOOL_READ_OK)
		ptxas_fail(PTXAS_EXIT_FAILED, "cannot read a nonempty PTX "
		    "input: %s: %s", options->input, cntool_read_reason(reason));
	if (input->size > CNCUBIN_PTX_MAX) {
		free(bytes);
		ptxas_fail(PTXAS_EXIT_FAILED, "the PTX input is larger than "
		    "the %u bytes a cubin holds: %s", CNCUBIN_PTX_MAX,
		    options->input);
	}
	if (memchr(bytes, '\0', input->size) != NULL) {
		free(bytes);
		ptxas_fail(PTXAS_EXIT_FAILED, "the PTX input has a NUL byte "
		    "in it: %s", options->input);
	}
	input->text = (char *)bytes;
	scan_lines(input, &facts);
	input->has_entry = text_has_entry(input->text, input->size);
	if (facts.targets == 0)
		ptxas_fail(PTXAS_EXIT_FAILED, "input has no .target line: %s",
		    options->input);
	if (facts.targets > 1)
		ptxas_fail(PTXAS_EXIT_FAILED, "input has multiple .target "
		    "lines: %s", options->input);
	if (strcmp(facts.target, options->gpu_name) != 0)
		ptxas_fail(PTXAS_EXIT_FAILED, ".target %s does not match "
		    "--gpu-name %s", facts.target, options->gpu_name);
	if (facts.bad_version)
		ptxas_fail(PTXAS_EXIT_FAILED, "malformed .version line: it "
		    "must be .version <major>.<minor> with numbers up to "
		    "65535: %s", options->input);
	if (!facts.have_version)
		ptxas_fail(PTXAS_EXIT_FAILED, "input has no .version line "
		    "(.version <major>.<minor>): %s", options->input);
}
