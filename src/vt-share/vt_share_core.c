/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_core_internal.h"

/* The grammar of a stable output id: efi/efifb, or
 * pci<domain>:<bus>:<slot>:<function>/<connector>. */
#define VSC_ID_PCI_PREFIX		"pci"
#define VSC_ID_PCI_PREFIX_LENGTH	3
#define VSC_ID_PCI_MIN_LENGTH		12
#define VSC_ID_BUS_MAX			255
#define VSC_ID_SLOT_MAX			31
#define VSC_ID_FUNCTION_MAX		7

/* A version is three decimal parts, each at most 65535. */
#define VSC_VERSION_PARTS		3
#define VSC_VERSION_PART_MAX		65535

int
vsc_backend_release(int held, int (*release)(void *), void *arg)
{

	if (!held || release == NULL)
		return (0);
	return (release(arg));
}

void
vsc_gate_init(struct vsc_gate *gate, const struct vsc_gate_ops *ops, void *ctx)
{

	gate->ops = ops;
	gate->ctx = ctx;
	gate->closed = 0;
	gate->refused = 0;
}

void
vsc_gate_close(struct vsc_gate *gate)
{

	gate->ops->lock(gate->ctx);
	gate->closed = 1;
	gate->ops->unlock(gate->ctx);
}

unsigned int
vsc_gate_open(struct vsc_gate *gate)
{
	unsigned int refused;

	gate->ops->lock(gate->ctx);
	gate->closed = 0;
	refused = gate->refused;
	gate->refused = 0;
	gate->ops->unlock(gate->ctx);
	return (refused);
}

int
vsc_gate_closed(struct vsc_gate *gate)
{
	int closed;

	if (gate->ops == NULL)
		return (1);
	gate->ops->lock(gate->ctx);
	closed = gate->closed;
	gate->ops->unlock(gate->ctx);
	return (closed);
}

/* 0 when the work was queued, ESHUTDOWN when the gate is closed. */
int
vsc_gate_submit(struct vsc_gate *gate, void *work)
{
	int error;

	if (gate->ops == NULL)
		return (ESHUTDOWN);
	gate->ops->lock(gate->ctx);
	error = gate->closed ? ESHUTDOWN : 0;
	if (error == 0)
		gate->ops->enqueue(work);
	else if (gate->refused != VSC_GATE_REFUSED_MAX)
		gate->refused++;	/* saturates: a refusal is never forgotten */
	gate->ops->unlock(gate->ctx);
	return (error);
}

int
vsc_space(char c)
{

	return (c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
	    c == '\f' || c == '\v');
}

int
vsc_digit(char c)
{

	return (c >= '0' && c <= '9');
}

int
vsc_decimal(const char *start, const char *end, uint32_t maximum,
    uint32_t *value)
{
	uint32_t result;
	unsigned int digit;

	if (start == end)
		return (EINVAL);
	result = 0;
	/* Time: O(number of digits). Space: O(1). */
	while (start < end) {
		if (!vsc_digit(*start))
			return (EINVAL);
		digit = (unsigned int)(*start - '0');
		if (result > maximum / VSC_RADIX ||
		    (result == maximum / VSC_RADIX && digit > maximum % VSC_RADIX))
			return (EINVAL);
		result = result * VSC_RADIX + digit;
		start++;
	}
	*value = result;
	return (0);
}

int
vsc_version_parse(const char *s, uint32_t *maj, uint32_t *min, uint32_t *pat)
{
	const char *start, *p;
	uint32_t parts[VSC_VERSION_PARTS];
	unsigned int part;

	if (s == NULL || maj == NULL || min == NULL || pat == NULL)
		return (EINVAL);
	p = s;
	/* Time: O(version string length). Space: O(1). */
	for (part = 0; part < VSC_VERSION_PARTS; part++) {
		start = p;
		while (vsc_digit(*p))
			p++;
		if (vsc_decimal(start, p, VSC_VERSION_PART_MAX, &parts[part]) != 0)
			return (EINVAL);
		if (part < VSC_VERSION_PARTS - 1) {
			if (*p != '.')
				return (EINVAL);
			p++;
		} else if (*p != '\0') {
			return (EINVAL);
		}
	}
	*maj = parts[0];
	*min = parts[1];
	*pat = parts[2];
	return (0);
}

static int
vsc_id_number(const char *start, const char *end, uint32_t maximum,
    int bounded)
{
	uint32_t value;

	if (start == end)
		return (0);
	if (end - start > 1 && *start == '0')
		return (0);
	if (bounded)
		return (vsc_decimal(start, end, maximum, &value) == 0);
	/* Time: O(number of domain digits). Space: O(1). */
	while (start < end) {
		if (!vsc_digit(*start))
			return (0);
		start++;
	}
	return (1);
}

static int
vsc_id_field(const char **cursor, char separator, uint32_t maximum,
    int bounded)
{
	const char *start, *p;

	p = *cursor;
	start = p;
	while (vsc_digit(*p))
		p++;
	if (*p != separator || !vsc_id_number(start, p, maximum, bounded))
		return (0);
	*cursor = p + 1;
	return (1);
}

int
vsc_connector_char(char c)
{

	return ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
	    vsc_digit(c) || c == '.' || c == '_' || c == '-');
}

static int
vsc_connector_valid(const char *p, const char *end)
{
	size_t length;

	length = (size_t)(end - p);
	if (length < 1 || length > VSC_CONNECTOR_LENGTH_MAX)
		return (0);
	/* Time: O(connector length). Space: O(1). */
	while (p < end) {
		if (!vsc_connector_char(*p))
			return (0);
		p++;
	}
	return (1);
}

int
vsc_connector_name_valid(const char *name)
{
	size_t length;

	if (name == NULL)
		return (0);
	length = 0;
	/* Time: O(connector length limit). Space: O(1). */
	while (length <= VSC_CONNECTOR_LENGTH_MAX && name[length] != '\0')
		length++;
	if (length > VSC_CONNECTOR_LENGTH_MAX)
		return (0);
	return (vsc_connector_valid(name, name + length));
}

int
vsc_id_valid(const char *id)
{
	const char *p;
	size_t length;

	if (id == NULL)
		return (0);
	length = 0;
	/* Time: O(VSC_ID_MAX). Space: O(1). */
	while (length < VSC_ID_MAX && id[length] != '\0')
		length++;
	if (length == 0 || length >= VSC_ID_MAX)
		return (0);
	if (strcmp(id, VSC_ID_FIRMWARE) == 0)
		return (1);
	if (length < VSC_ID_PCI_MIN_LENGTH ||
	    strncmp(id, VSC_ID_PCI_PREFIX, VSC_ID_PCI_PREFIX_LENGTH) != 0)
		return (0);
	p = id + VSC_ID_PCI_PREFIX_LENGTH;
	if (!vsc_id_field(&p, ':', 0, 0) ||
	    !vsc_id_field(&p, ':', VSC_ID_BUS_MAX, 1) ||
	    !vsc_id_field(&p, ':', VSC_ID_SLOT_MAX, 1) ||
	    !vsc_id_field(&p, '/', VSC_ID_FUNCTION_MAX, 1))
		return (0);
	return (vsc_connector_valid(p, id + length));
}
