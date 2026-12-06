/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#ifdef _KERNEL
#include <sys/param.h>
#include <sys/systm.h>
#else
#include <errno.h>
#include <string.h>
#endif

#include "nvidia_console_policy.h"
#include "vt_share_core.h"

/* One decimal number at the cursor, at most maximum; advances the cursor. */
static int
ncp_decimal(const char **cursor, uint32_t maximum, uint32_t *value)
{
	const char *p;

	p = *cursor;
	while (*p >= '0' && *p <= '9')
		p++;
	if (vsc_decimal(*cursor, p, maximum, value) != 0)
		return (EINVAL);
	*cursor = p;
	return (0);
}

enum ncp_rescan_action
ncp_rescan_plan(int have_device, int have_pci, unsigned int yielded)
{

	if (have_device && yielded != 0)
		return (NCP_RESCAN_DEFER);
	if (!have_device)
		return (have_pci ? NCP_RESCAN_RETRY : NCP_RESCAN_NONE);
	return (NCP_RESCAN_RESTART);
}

unsigned int
ncp_replay_plan(int have_device, unsigned int yielded, int lost_rescan,
    int lost_reclaim)
{
	unsigned int plan;

	if (!have_device)
		return (NCP_REPLAY_NONE);
	plan = NCP_REPLAY_NONE;
	if (lost_rescan)
		plan |= NCP_REPLAY_RESCAN;
	if (lost_reclaim && yielded != 0)
		plan |= NCP_REPLAY_RECLAIM;
	return (plan);
}

int
ncp_parse_enable(const char *s, enum ncp_enable *state)
{

	if (s == NULL || state == NULL)
		return (EINVAL);
	if (strcmp(s, "off") == 0)
		*state = NCP_ENABLE_OFF;
	else if (strcmp(s, "on") == 0)
		*state = NCP_ENABLE_ON;
	else
		return (EINVAL);
	return (0);
}

int
ncp_parse_mode(const char *s, struct ncp_mode_req *req)
{
	struct ncp_mode_req parsed;
	const char *p;

	if (s == NULL || req == NULL)
		return (EINVAL);
	memset(&parsed, 0, sizeof(parsed));
	if (strcmp(s, "auto") == 0) {
		parsed.kind = NCP_MODE_AUTO;
	} else if (strcmp(s, "native") == 0) {
		parsed.kind = NCP_MODE_NATIVE;
	} else if (strcmp(s, "firmware") == 0) {
		parsed.kind = NCP_MODE_FIRMWARE;
	} else {
		p = s;
		parsed.kind = NCP_MODE_REQUESTED;
		if (ncp_decimal(&p, NCP_MODE_DIMENSION_MAX, &parsed.w) != 0 || *p != 'x')
			return (EINVAL);
		p++;
		if (ncp_decimal(&p, NCP_MODE_DIMENSION_MAX, &parsed.h) != 0 || *p != '\0' ||
		    parsed.w == 0 || parsed.h == 0)
			return (EINVAL);
	}
	*req = parsed;
	return (0);
}

static int
ncp_find_size(const struct ncp_mode *modes, unsigned int n, uint32_t w,
    uint32_t h, unsigned int *idx)
{
	unsigned int i;
	int found;

	found = 0;
	/* Time: O(number of modes). Space: O(1). */
	for (i = 0; i < n; i++) {
		if (!modes[i].valid || modes[i].w != w || modes[i].h != h)
			continue;
		if (!found || modes[i].refresh_mhz > modes[*idx].refresh_mhz) {
			*idx = i;
			found = 1;
		}
	}
	return (found ? 0 : ENOENT);
}

static int
ncp_find_preferred(const struct ncp_mode *modes, unsigned int n,
    unsigned int *idx)
{
	unsigned int i;

	/* Time: O(number of modes). Space: O(1). */
	for (i = 0; i < n; i++) {
		if (modes[i].valid && modes[i].preferred) {
			*idx = i;
			return (0);
		}
	}
	return (ENOENT);
}

static int
ncp_find_largest(const struct ncp_mode *modes, unsigned int n, int capped,
    unsigned int *idx)
{
	uint64_t area, best_area;
	unsigned int i;
	int found;

	found = 0;
	best_area = 0;
	/* Time: O(number of modes). Space: O(1). */
	for (i = 0; i < n; i++) {
		if (!modes[i].valid || (capped && (modes[i].w > NCP_MODE_CAP_W ||
		    modes[i].h > NCP_MODE_CAP_H)))
			continue;
		area = (uint64_t)modes[i].w * modes[i].h;
		if (!found || area > best_area) {
			best_area = area;
			*idx = i;
			found = 1;
		}
	}
	return (found ? 0 : ENOENT);
}

static int
ncp_choose_default(const struct ncp_mode *modes, unsigned int n, int fw_w,
    int fw_h, int is_fw_gpu, int use_firmware, unsigned int *idx,
    const char **why)
{

	if (use_firmware && is_fw_gpu && fw_w > 0 && fw_h > 0 &&
	    ncp_find_size(modes, n, (uint32_t)fw_w, (uint32_t)fw_h, idx) == 0) {
		if (why != NULL)
			*why = "firmware";
		return (0);
	}
	if (ncp_find_preferred(modes, n, idx) == 0) {
		if (why != NULL)
			*why = "preferred";
		return (0);
	}
	if (ncp_find_largest(modes, n, 1, idx) == 0 ||
	    ncp_find_largest(modes, n, 0, idx) == 0) {
		if (why != NULL)
			*why = "largest";
		return (0);
	}
	return (ENOENT);
}

int
ncp_choose_mode(const struct ncp_mode_req *req, const struct ncp_mode *modes,
    unsigned int n, int fw_w, int fw_h, int is_fw_gpu, unsigned int *idx,
    const char **why)
{

	if (req == NULL || idx == NULL || (modes == NULL && n != 0))
		return (EINVAL);
	*idx = 0;
	if (why != NULL)
		*why = NULL;
	switch (req->kind) {
	case NCP_MODE_AUTO:
		return (ncp_choose_default(modes, n, fw_w, fw_h, is_fw_gpu, 1,
		    idx, why));
	case NCP_MODE_NATIVE:
		return (ncp_choose_default(modes, n, fw_w, fw_h, is_fw_gpu, 0,
		    idx, why));
	case NCP_MODE_FIRMWARE:
		if (fw_w <= 0 || fw_h <= 0 ||
		    ncp_find_size(modes, n, (uint32_t)fw_w, (uint32_t)fw_h,
		    idx) != 0)
			return (ENOENT);
		if (why != NULL)
			*why = "firmware";
		return (0);
	case NCP_MODE_REQUESTED:
		if (ncp_find_size(modes, n, req->w, req->h, idx) == 0) {
			if (why != NULL)
				*why = "requested";
			return (0);
		}
		return (ncp_choose_default(modes, n, fw_w, fw_h, is_fw_gpu, 1,
		    idx, why));
	default:
		return (EINVAL);
	}
}

int
ncp_assign_heads(const uint32_t *head_masks, unsigned int ndisplays,
    unsigned int nheads, int *head_out)
{
	uint32_t available, free_mask, used;
	unsigned int display;
	int head;

	if (nheads > NCP_MAX_HEADS || (ndisplays != 0 &&
	    (head_masks == NULL || head_out == NULL)))
		return (EINVAL);
	available = nheads == NCP_MAX_HEADS ? UINT32_MAX :
	    ((uint32_t)1 << nheads) - 1;
	used = 0;
	/* Time: O(ndisplays * nheads). Space: O(1). */
	for (display = 0; display < ndisplays; display++) {
		free_mask = head_masks[display] & available & ~used;
		if (free_mask == 0) {
			head_out[display] = -1;
			continue;
		}
		head = 0;
		while ((free_mask & NCP_LOWEST_HEAD_BIT) == 0) {
			free_mask >>= 1;
			head++;
		}
		head_out[display] = head;
		used |= (uint32_t)1 << head;
	}
	return (0);
}

static int
ncp_name_put(char *buf, size_t len, size_t *used, char c)
{

	if (!vsc_connector_char(c))
		c = '_';
	if (*used >= VSC_CONNECTOR_LENGTH_MAX || *used + 1 >= len)
		return (EINVAL);
	buf[*used] = c;
	(*used)++;
	buf[*used] = '\0';
	return (0);
}

static int
ncp_name_add(char *buf, size_t len, size_t *used, const char *text)
{

	/* Time: O(text length). Space: O(1). */
	while (*text != '\0') {
		if (ncp_name_put(buf, len, used, *text) != 0)
			return (EINVAL);
		text++;
	}
	return (0);
}

static int
ncp_name_index(char *buf, size_t len, size_t *used, unsigned int index)
{
	char digits[NCP_UINT_DIGITS];
	unsigned int n;

	n = 0;
	/* Time: O(number of decimal digits). Space: O(1), fixed digits. */
	do {
		digits[n++] = (char)('0' + index % NCP_RADIX);
		index /= NCP_RADIX;
	} while (index != 0);
	while (n != 0) {
		n--;
		if (ncp_name_put(buf, len, used, digits[n]) != 0)
			return (EINVAL);
	}
	return (0);
}

int
ncp_connector_name(char *buf, size_t len, const char *type,
    unsigned int physical_index, const char *dp_address)
{
	size_t used;

	if (buf == NULL || len == 0 || type == NULL || *type == '\0')
		return (EINVAL);
	buf[0] = '\0';
	used = 0;
	if (ncp_name_add(buf, len, &used, type) != 0 ||
	    ncp_name_put(buf, len, &used, '-') != 0 ||
	    ncp_name_index(buf, len, &used, physical_index) != 0)
		goto invalid;
	if (dp_address != NULL && *dp_address != '\0' &&
	    (ncp_name_put(buf, len, &used, '-') != 0 ||
	    ncp_name_add(buf, len, &used, dp_address) != 0))
		goto invalid;
	return (0);
invalid:
	buf[0] = '\0';
	return (EINVAL);
}

uint32_t
ncp_pitch(uint32_t width, uint32_t bytespp, uint32_t align)
{
	uint64_t pitch;

	if (align == 0)
		align = NCP_PITCH_ALIGN_DEFAULT;
	if ((align & (align - 1)) != 0)
		return (0);
	pitch = (uint64_t)width * bytespp;
	pitch = (pitch + align - 1) & ~((uint64_t)align - 1);
	if (pitch > UINT32_MAX)
		return (0);
	return ((uint32_t)pitch);
}

/*
 * The head slots: the handles a GPU holds for its registered outputs.  A
 * yield reaches them from the NVKMS callback while a stop unregisters and
 * frees them, so both go through the one lock the ops name, and a handle
 * is detached from its slot before it is retired: the yield never sees a
 * handle that is being freed.
 */
void
ncp_slots_yield(struct ncp_slots *slots)
{
	void **slot;
	unsigned int i;

	slots->ops->lock(slots->ctx);
	/* Time: O(slots). Space: O(1). */
	for (i = 0; i < slots->n; i++) {
		slot = slots->ops->slot(slots->ctx, i);
		if (*slot != NULL)
			slots->ops->park(*slot);
	}
	slots->yielded = 1;
	slots->ops->unlock(slots->ctx);
}

void
ncp_slots_reclaim(struct ncp_slots *slots)
{
	void **slot;
	unsigned int i;

	slots->ops->lock(slots->ctx);
	/* Time: O(slots). Space: O(1). */
	for (i = 0; i < slots->n; i++) {
		slot = slots->ops->slot(slots->ctx, i);
		if (*slot != NULL)
			slots->ops->unpark(*slot);
	}
	slots->yielded = 0;
	slots->ops->unlock(slots->ctx);
}

void
ncp_slots_attach(struct ncp_slots *slots, unsigned int index, void *handle)
{

	slots->ops->lock(slots->ctx);
	*slots->ops->slot(slots->ctx, index) = handle;
	/* A client may have taken the GPU before this head was attached. */
	if (slots->yielded)
		slots->ops->park(handle);
	slots->ops->unlock(slots->ctx);
}

int
ncp_slots_retire(struct ncp_slots *slots)
{
	void **slot;
	void *handle;
	unsigned int i;
	int busy;

	busy = 0;
	/* Time: O(slots). Space: O(1). */
	for (i = 0; i < slots->n; i++) {
		slots->ops->lock(slots->ctx);
		slot = slots->ops->slot(slots->ctx, i);
		handle = *slot;
		*slot = NULL;
		slots->ops->unlock(slots->ctx);
		if (handle == NULL)
			continue;
		if (slots->ops->unregister(handle, i) == 0)
			continue;
		/* Still registered: take it back, and park it if a client
		 * took the GPU while it was detached. */
		slots->ops->lock(slots->ctx);
		*slot = handle;
		if (slots->yielded)
			slots->ops->park(handle);
		slots->ops->unlock(slots->ctx);
		busy = 1;
	}
	return (busy ? EBUSY : 0);
}
