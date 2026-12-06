/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gpudecide_parse.c - the parser of the device list of pciconf(8).
 *
 * One line of pciconf -l output looks like this:
 *
 *	vgapci0@pci12:3:0:0:	class=0x030000 rev=0xcf hdr=0x00 \
 *		vendor=0xabcd device=0x1234 subvendor=0x0000 subdevice=0x0000
 *
 * The selector of a device is its bus address: the text after the "@" of
 * the first word, without the trailing colon.  A line written without the
 * device name is read the same way.  The rest of the line is a list of
 * key=value words.  A word the parser does not know is ignored; a word
 * that does not fit its buffer is an error: the parser never truncates.
 */
#include <sys/cdefs.h>

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "gpudecide_internal.h"

/* The display class: 0x03xxxx. */
#define GPUDECIDE_CLASS_DISPLAY	0x030000
#define GPUDECIDE_CLASS_MASK		0xff0000

/* The values of one line, and the ones that have to be there. */
struct pciconf_values {
	uint32_t cls, vendor, device, subvendor, subdevice, revision;
	int have_class, have_vendor, have_device;
};

/* Parse a hexadecimal value.  Returns 0, or -1 when the text is not a
 * number. */
static int
parse_hex(const char *s, uint32_t *out)
{
	char *end;
	unsigned long v;

	if (s == NULL || *s == '\0')
		return (-1);
	errno = 0;
	v = strtoul(s, &end, 16);
	if (errno != 0 || end == s || *end != '\0')
		return (-1);
	if (v > UINT32_MAX)
		return (-1);
	*out = (uint32_t)v;
	return (0);
}

/* The first word of the line: the device name and the bus address.  The
 * address is the text after the "@", without the trailing colon. */
static int
parse_selector(const char *line, char *selector, size_t sellen_max, char *err,
    size_t errlen)
{
	const char *tok = line;
	const char *at;
	size_t toklen, sellen;

	while (*tok != '\0' && *tok != ' ' && *tok != '\t' && *tok != '\n')
		tok++;
	toklen = (size_t)(tok - line);
	if (toklen >= GPUDECIDE_TOKEN_MAX) {
		snprintf(err, errlen,
		    "a word is longer than %d bytes", GPUDECIDE_TOKEN_MAX - 1);
		return (-1);
	}

	at = memchr(line, '@', toklen);
	if (at != NULL) {
		sellen = toklen - (size_t)(at - line) - 1;
		tok = at + 1;
	} else
		sellen = toklen;
	while (sellen > 0 && tok[sellen - 1] == ':')
		sellen--;
	if (sellen == 0) {
		snprintf(err, errlen, "the line has no bus address");
		return (-1);
	}
	if (sellen >= sellen_max) {
		snprintf(err, errlen,
		    "the selector is longer than %d bytes", (int)sellen_max - 1);
		return (-1);
	}
	memcpy(selector, tok, sellen);
	selector[sellen] = '\0';
	return (0);
}

/* Parse one key=value word into the values.  Returns 0 when the word is
 * known, 1 when it is not (a word the parser does not know is ignored), and
 * -1 when the value is not a number. */
static int
parse_value(char *word, struct pciconf_values *v)
{
	char *eq = strchr(word, '=');
	uint32_t *slot;

	if (eq == NULL)
		return (1);			/* not a key=value word */
	*eq = '\0';
	eq++;
	if (strcmp(word, "class") == 0)
		slot = &v->cls;
	else if (strcmp(word, "vendor") == 0)
		slot = &v->vendor;
	else if (strcmp(word, "device") == 0)
		slot = &v->device;
	else if (strcmp(word, "subvendor") == 0)
		slot = &v->subvendor;
	else if (strcmp(word, "subdevice") == 0)
		slot = &v->subdevice;
	else if (strcmp(word, "rev") == 0)
		slot = &v->revision;
	else
		return (1);			/* a word the parser ignores */
	if (parse_hex(eq, slot) != 0)
		return (-1);
	if (slot == &v->cls)
		v->have_class = 1;
	else if (slot == &v->vendor)
		v->have_vendor = 1;
	else if (slot == &v->device)
		v->have_device = 1;
	return (0);
}

/* The key=value words of the line, after the first one. */
static int
parse_fields(const char *p, struct pciconf_values *v, char *err,
    size_t errlen)
{
	char word[GPUDECIDE_TOKEN_MAX];

	while (*p != '\0' && *p != '\n') {
		const char *tok;
		size_t toklen;
		int rc;

		while (*p == ' ' || *p == '\t')
			p++;
		if (*p == '\0' || *p == '\n')
			break;
		tok = p;
		while (*p != '\0' && *p != ' ' && *p != '\t' && *p != '\n')
			p++;
		toklen = (size_t)(p - tok);
		if (toklen >= sizeof(word)) {
			snprintf(err, errlen,
			    "a word is longer than %d bytes",
			    (int)sizeof(word) - 1);
			return (-1);
		}
		memcpy(word, tok, toklen);
		word[toklen] = '\0';
		rc = parse_value(word, v);
		if (rc < 0) {
			snprintf(err, errlen, "the value of %s is not a number",
			    word);
			return (-1);
		}
	}
	return (0);
}

/* The values of one line, and whether they are in range. */
static int
parse_values(struct pciconf_values *v, char *err, size_t errlen)
{
	if (!v->have_class || !v->have_vendor || !v->have_device) {
		snprintf(err, errlen,
		    "the line has no class, vendor and device");
		return (-1);
	}
	if (v->vendor > UINT16_MAX || v->device > UINT16_MAX ||
	    v->subvendor > UINT16_MAX || v->subdevice > UINT16_MAX ||
	    v->revision > UINT16_MAX) {
		snprintf(err, errlen, "an identity value is out of range");
		return (-1);
	}
	return (0);
}

int
gpudecide_parse_line(const char *line, struct dev_id *id, char *err,
    size_t errlen)
{
	struct pciconf_values v;
	char selector[DEV_SELECTOR_MAX];
	const char *p = line;

	memset(id, 0, sizeof(*id));
	memset(&v, 0, sizeof(v));

	while (*p == ' ' || *p == '\t')
		p++;
	if (*p == '\0' || *p == '\n')
		return (1);			/* no device on this line */

	if (parse_selector(p, selector, sizeof(selector), err, errlen) != 0)
		return (-1);
	if (parse_fields(p, &v, err, errlen) != 0)
		return (-1);
	if (parse_values(&v, err, errlen) != 0)
		return (-1);

	id->vendor = (uint16_t)v.vendor;
	id->device = (uint16_t)v.device;
	id->subvendor = (uint16_t)v.subvendor;
	id->subdevice = (uint16_t)v.subdevice;
	id->revision = (uint16_t)v.revision;
	id->pci_class = v.cls;
	memcpy(id->selector, selector, sizeof(selector));

	if ((v.cls & GPUDECIDE_CLASS_MASK) != GPUDECIDE_CLASS_DISPLAY)
		return (1);			/* not a display device */
	return (0);
}
