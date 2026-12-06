/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_test.h"

unsigned int checks;

unsigned int failures;

const char *json_path;

const char *escape_path;

void
check(int condition, const char *expression, unsigned int line,
    const char *message)
{

	checks++;
	if (!condition) {
		failures++;
		printf("FAIL line %u: %s (%s)\n", line, expression, message);
	}
}

void
group_ok(unsigned int before, const char *name)
{

	if (failures == before)
		printf("ok   %s\n", name);
}

int
config_same(const struct vsc_config *a, const struct vsc_config *b)
{

	return (memcmp(a, b, sizeof(*a)) == 0);
}

struct vsc_output
make_output(const char *id)
{
	struct vsc_output o;

	memset(&o, 0, sizeof(o));
	snprintf(o.id, sizeof(o.id), "%s", id);
	snprintf(o.provider, sizeof(o.provider), "provider");
	o.registered = 1;
	o.width = 1920;
	o.height = 1080;
	o.bpp = 32;
	o.stride = o.width * 4;
	o.roff = 16;
	o.goff = 8;
	o.boff = 0;
	o.rlen = 8;
	o.glen = 8;
	o.blen = 8;
	return (o);
}

struct vsc_output *
find_output(struct vsc_output *outs, unsigned int n, const char *id)
{
	unsigned int i;

	/* Time: O(n). Space: O(1). */
	for (i = 0; i < n; i++) {
		if (strcmp(outs[i].id, id) == 0)
			return (&outs[i]);
	}
	return (NULL);
}
