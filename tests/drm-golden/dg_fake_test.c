/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * dg_fake_test.c - drives the scripted ioctl layer of drm-golden(8) directly
 * (Track #2381), as the real kernel is driven: the answers it gives must be
 * the ones the DRM uAPI defines, or a recorder tested against it proves
 * nothing.  Run by tests/drm_golden_test.sh; each check prints "ok" or
 * "FAIL" and the exit status is the number of failures.
 */

#include "dg.h"
#include "dg_fake.h"
#include "dg_legacy.h"
#include "nvidia-drm-ioctl.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

const struct dg_ops *dg_ops_now;
enum dg_identity dg_identity_now = DG_ID_ROOT;
int dg_modeset_override = -1;

#define CANARY		0xa5
#define GUARD		16
#define FAKE_BLOB_ROOM	4096
#define NVIDIA_NODE	"/dev/dri/card1"
#define OTHER_NODE	"/dev/dri/card0"

static int failures;

static void
check(int good, const char *what)
{
	printf("%s %s\n", good ? "ok  " : "FAIL", what);
	if (!good)
		failures++;
}

static int
call(int fd, unsigned long req, void *arg)
{
	return (dg_fake_ops.ioctl(fd, req, arg));
}

/* A call that must fail with ERR. */
static int
fails_with(int fd, unsigned long req, void *arg, int err)
{
	return (call(fd, req, arg) == -1 && errno == err);
}

/* A buffer of N bytes of canary after which nothing may have been written. */
static int
untouched(const unsigned char *buf, size_t from, size_t to)
{
	size_t i;

	for (i = from; i < to; i++)
		if (buf[i] != CANARY)
			return (0);
	return (1);
}

static void
test_legacy(int fd)
{
	unsigned char arg[256] = { 0 };

	check(fails_with(fd, DRM_IOCTL_GET_MAP, arg, EOPNOTSUPP),
	    "a legacy ioctl returns -1 with EOPNOTSUPP");
}

static void
test_node_scope(int nv, int other)
{
	struct drm_nvidia_get_dev_info_params info;

	memset(&info, 0, sizeof(info));
	check(call(nv, DRM_IOCTL_NVIDIA_GET_DEV_INFO, &info) == 0,
	    "an NVIDIA ioctl is answered on the NVIDIA node");
	check(fails_with(other, DRM_IOCTL_NVIDIA_GET_DEV_INFO, &info, ENOTTY),
	    "an NVIDIA ioctl is not answered on another node");
}

static void
test_property_room(int fd)
{
	struct drm_mode_get_property p;
	unsigned char area[sizeof(uint64_t) + GUARD];

	memset(&p, 0, sizeof(p));
	memset(area, CANARY, sizeof(area));
	p.prop_id = FAKE_PROP_MAX_BPC;	/* two values */
	p.values_ptr = (uint64_t)(uintptr_t)area;
	p.count_values = 1;
	check(call(fd, DRM_IOCTL_MODE_GETPROPERTY, &p) == 0 &&
	    p.count_values == 2 && untouched(area, sizeof(uint64_t),
	    sizeof(area)), "a property writes no more values than the room");
}

static void
test_connector_room(int fd)
{
	struct drm_mode_get_connector c;
	unsigned char area[GUARD];

	memset(&c, 0, sizeof(c));
	memset(area, CANARY, sizeof(area));
	c.connector_id = FAKE_CONNECTOR_ID;
	c.modes_ptr = c.encoders_ptr = c.props_ptr = c.prop_values_ptr =
	    (uint64_t)(uintptr_t)area;
	check(call(fd, DRM_IOCTL_MODE_GETCONNECTOR, &c) == 0 &&
	    c.count_modes == 1 && c.count_encoders == 1 && c.count_props == 3 &&
	    untouched(area, 0, sizeof(area)),
	    "a connector reports its real counts and writes nothing without room");
}

static void
test_object_properties(int fd)
{
	struct drm_mode_obj_get_properties p;
	uint32_t ids[3];
	uint64_t values[3];

	memset(&p, 0, sizeof(p));
	p.obj_id = FAKE_CONNECTOR_ID;
	p.obj_type = DRM_MODE_OBJECT_CONNECTOR;
	p.props_ptr = (uint64_t)(uintptr_t)ids;
	p.prop_values_ptr = (uint64_t)(uintptr_t)values;
	p.count_props = 3;
	check(call(fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &p) == 0 &&
	    ids[0] == FAKE_PROP_EDID && ids[1] == FAKE_PROP_DPMS &&
	    ids[2] == FAKE_PROP_MAX_BPC && values[0] == FAKE_BLOB_EDID,
	    "object properties keep the u32 id and u64 value strides");
}

static void
test_in_formats_layout(int fd)
{
	struct drm_mode_get_blob b;
	struct drm_format_modifier_blob head;
	unsigned char data[FAKE_BLOB_ROOM];

	memset(&b, 0, sizeof(b));
	b.blob_id = FAKE_BLOB_IN_FORMATS;
	call(fd, DRM_IOCTL_MODE_GETPROPBLOB, &b);
	b.data = (uint64_t)(uintptr_t)data;
	call(fd, DRM_IOCTL_MODE_GETPROPBLOB, &b);
	memcpy(&head, data, sizeof(head));
	check(head.formats_offset + head.count_formats * sizeof(uint32_t) <=
	    head.modifiers_offset && head.modifiers_offset % sizeof(uint64_t) == 0 &&
	    head.modifiers_offset + head.count_modifiers *
	    sizeof(struct drm_format_modifier) == b.length,
	    "the IN_FORMATS blob has the exact header and modifier layout");
}

static void
test_fd_table(void)
{
	struct drm_set_client_cap set;
	struct drm_nvidia_get_client_capability_params get;
	int fd;

	check(fails_with(FAKE_FD_BASE + 7, DRM_IOCTL_VERSION, NULL, EBADF),
	    "an ioctl on an fd that was never opened is EBADF");
	fd = dg_fake_ops.open(NVIDIA_NODE);
	memset(&set, 0, sizeof(set));
	set.capability = DRM_CLIENT_CAP_UNIVERSAL_PLANES;
	set.value = 1;
	call(fd, DRM_IOCTL_SET_CLIENT_CAP, &set);
	dg_fake_ops.close(fd);
	check(fails_with(fd, DRM_IOCTL_VERSION, NULL, EBADF),
	    "an ioctl on a closed fd is EBADF");
	fd = dg_fake_ops.open(NVIDIA_NODE);
	memset(&get, 0, sizeof(get));
	get.capability = DRM_CLIENT_CAP_UNIVERSAL_PLANES;
	call(fd, DRM_IOCTL_NVIDIA_GET_CLIENT_CAPABILITY, &get);
	check(get.value == 0, "a reopened slot starts with no state");
	dg_fake_ops.close(fd);
}

static void
test_short_read(void)
{
	unsigned char buf[GUARD];
	long n;
	int fd = dg_fake_ops.open(NVIDIA_NODE);

	fake.short_read = 1;
	memset(buf, CANARY, sizeof(buf));
	n = dg_fake_ops.read(fd, buf, sizeof(buf));
	check(n == FAKE_SHORT_READ && untouched(buf, (size_t)n, sizeof(buf)),
	    "a short read reports only the bytes it wrote");
	fake.short_read = 0;
	dg_fake_ops.close(fd);
}

static void
test_no_modeset(int fd)
{
	struct drm_nvidia_get_dpy_id_for_connector_id_params p;

	memset(&p, 0, sizeof(p));
	p.connectorId = FAKE_CONNECTOR_ID;
	dg_modeset_override = 0;
	check(fails_with(fd, DRM_IOCTL_NVIDIA_GET_DPY_ID_FOR_CONNECTOR_ID, &p,
	    EOPNOTSUPP), "with modeset off a modeset call is EOPNOTSUPP");
	dg_modeset_override = -1;
}

/* The host strings the real node lookup reads, as vgapci prints them. */
static void
test_pci_strings(void)
{
	unsigned d = 9, b = 9, s = 9, f = 9, v = 0;
	const char loc[] = "slot=0 function=0 dbsf=pci0:1:0:0 handle=\\_SB_.PC00";
	const char pnp[] = "vendor=0x10de device=0x24b7 subvendor=0x1028 class=0x030000";
	const char only_sub[] = "subvendor=0x1028 device=0x24b7";

	check(dg_pci_location_parse(loc, &d, &b, &s, &f) == 0 &&
	    d == 0 && b == 1 && s == 0 && f == 0,
	    "a vgapci location is read as domain, bus, slot and function");
	check(dg_pci_location_parse("slot=0 function=0", &d, &b, &s, &f) == -1,
	    "a location without a dbsf is refused");
	check(dg_pnp_field(pnp, "vendor", &v) == 0 && v == 0x10de,
	    "the vendor of a pnpinfo is read, not the subvendor");
	check(dg_pnp_field(pnp, "device", &v) == 0 && v == 0x24b7,
	    "the device of a pnpinfo is read");
	check(dg_pnp_field(only_sub, "vendor", &v) == -1,
	    "a pnpinfo with only a subvendor has no vendor");
}

int
main(void)
{
	int nv, other;

	dg_backend_init(&dg_ops_now, 1);
	nv = dg_fake_ops.open(NVIDIA_NODE);
	other = dg_fake_ops.open(OTHER_NODE);
	test_legacy(nv);
	test_node_scope(nv, other);
	test_property_room(nv);
	test_connector_room(nv);
	test_object_properties(nv);
	test_in_formats_layout(nv);
	test_no_modeset(nv);
	dg_fake_ops.close(other);
	dg_fake_ops.close(nv);
	test_fd_table();
	test_short_read();
	test_pci_strings();
	printf("dg_fake_test: %d failure(s)\n", failures);
	return (failures);
}
