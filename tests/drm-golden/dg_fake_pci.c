/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_fake_pci.c - what the scripted layer answers about a node's card
 * (Track #2381): GET_UNIQUE, which the real nvidia-drm answers with an empty
 * string, and the PCI id the host exposes for a node and for a bus location.
 */

#include "dg.h"
#include "dg_fake.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#define FAKE_PCI_NVIDIA		"10de:24b7"
#define FAKE_PCI_OTHER		"1002:73ff"
#define FAKE_UNIQUE_PREFIX	"pci:"

/* The real nvidia-drm answers length 0 on both passes on a card node, and a
 * render node refuses GET_UNIQUE (EACCES, as read
 * on freedev001). */
int
fake_get_unique(struct drm_unique *u, const struct fake_node *node)
{
	const char *text = fake.empty_unique ? "" : node->unique;

	if (fake.empty_unique && node->render) {
		errno = EACCES;
		return (-1);
	}
	if (u->unique == NULL || u->unique_len == 0) {
		u->unique_len = fake.empty_unique ? 0 : strlen(text) + 1;
		return (0);
	}
	strncpy(u->unique, text, u->unique_len - 1);
	u->unique[u->unique_len - 1] = '\0';
	u->unique_len = strlen(text);
	return (0);
}

/* The PCI id of a node's card: the other card is the NVIDIA id when twinned. */
static const char *
card_pci_id(const struct fake_node *node)
{
	return (node->nvidia || fake.twin_cards ? FAKE_PCI_NVIDIA :
	    FAKE_PCI_OTHER);
}

int
fake_node_pci_id(const char *path, char *out, size_t outlen)
{
	const struct fake_node *node = fake_node_by_path(path);

	if (node == NULL)
		return (-1);
	snprintf(out, outlen, "%s", card_pci_id(node));
	return (0);
}

int
fake_bus_pci_id(const char *busid, char *out, size_t outlen, int *same)
{
	char unique[DG_MAX_NAME];
	const struct fake_node *card = NULL;
	int i;

	snprintf(unique, sizeof(unique), "%s%s", FAKE_UNIQUE_PREFIX, busid);
	for (i = 0; i < FAKE_NODES; i++)
		if (!fake_nodes[i].render && strcmp(fake_nodes[i].unique, unique) == 0)
			card = &fake_nodes[i];
	if (card == NULL)
		return (-1);
	snprintf(out, outlen, "%s", card_pci_id(card));
	*same = 0;
	for (i = 0; i < FAKE_NODES; i++)
		if (!fake_nodes[i].render &&
		    strcmp(card_pci_id(&fake_nodes[i]), out) == 0)
			(*same)++;
	if (fake.hide_twin)
		*same = 1;
	return (0);
}
