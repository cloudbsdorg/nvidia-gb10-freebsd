/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * drm_seat_probe.c - send one DRM request to /dev/dri/card0 (Track #2375)
 * and print the answer as one JSON line.
 *
 *   drm_seat_probe [-h] [-n NODE] COMMAND...
 *
 * COMMAND is one of set-master, setcrtc, atomic-test, cursor, setgamma,
 * obj-setproperty, crc, getfb, mmap-fb, probe, enumerate.  Several commands run
 * in order on one descriptor (set-master setcrtc), because DRM master belongs
 * to the open file.  Nothing visible
 * changes whatever the answer: SETCRTC re-sets the mode and the framebuffer
 * the CRTC has now, ATOMIC is a test-only update with no object, CURSOR
 * carries no flag (it sets nothing), SETGAMMA writes back the ramp it just
 * read, OBJ_SETPROPERTY writes back the value the first property of the CRTC
 * has, GETFB asks for the active framebuffer and mmap-fb maps its first
 * page for reading.  probe is GETCONNECTOR with a mode count of zero (a
 * forced probe when the caller is DRM master), enumerate is the same call
 * with room for the modes (a read of the topology).
 *
 * The seat refuses with EPERM before the request is looked at, so the
 * script that runs this reads the module's log line as well.
 *
 * Output: {"command":"setcrtc","ioctl":-1,"errno":1}
 * Exit: 0 the request was sent (whatever it answered), 2 usage, 3 no node,
 *       4 no CRTC with a mode to work with.
 */
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/types.h>

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <drm.h>
#include <drm_mode.h>

#include "nvidia-drm-ioctl.h"

#define EXIT_SENT	0
#define EXIT_USAGE	2
#define EXIT_NO_NODE	3
#define EXIT_NO_CRTC	4

#define USAGE	"usage: drm_seat_probe [-h] [-n NODE] COMMAND...\n" \
	"commands: set-master setcrtc atomic-test cursor setgamma obj-setproperty\n" \
	"          crc getfb mmap-fb probe enumerate\n"

#define DEFAULT_NODE	"/dev/dri/card0"
#define MAX_OBJECTS	32
#define MAX_MODES	512
#define MAX_RAMP	4096
#define MAP_LENGTH	4096
#define NO_RESULT	(-2)
#define CONNECTOR_CONNECTED	1	/* the value of the connection field when a display is attached */

struct probe_ctx {
	int	fd;
	uint32_t crtc_id;
	uint32_t connector_id;
	struct drm_mode_crtc crtc;
	uint32_t crtcs[MAX_OBJECTS];
	uint32_t connectors[MAX_OBJECTS];
	struct drm_mode_modeinfo modes[MAX_MODES];
};

static int
drm_call(int fd, unsigned long req, void *arg)
{
	int rc;

	do {
		rc = ioctl(fd, req, arg);
	} while (rc == -1 && errno == EINTR);
	return rc;
}

/* Find a CRTC that shows something, and a connector that is connected. */
static int
find_output(struct probe_ctx *p)
{
	struct drm_mode_card_res res;
	uint32_t i;

	memset(&res, 0, sizeof(res));
	res.crtc_id_ptr = (uintptr_t)p->crtcs;
	res.count_crtcs = MAX_OBJECTS;
	res.connector_id_ptr = (uintptr_t)p->connectors;
	res.count_connectors = MAX_OBJECTS;
	if (drm_call(p->fd, DRM_IOCTL_MODE_GETRESOURCES, &res) != 0)
		return -1;
	if (res.count_crtcs > MAX_OBJECTS)
		res.count_crtcs = MAX_OBJECTS;
	if (res.count_connectors > MAX_OBJECTS)
		res.count_connectors = MAX_OBJECTS;

	for (i = 0; i < res.count_crtcs; i++) {
		memset(&p->crtc, 0, sizeof(p->crtc));
		p->crtc.crtc_id = p->crtcs[i];
		if (drm_call(p->fd, DRM_IOCTL_MODE_GETCRTC, &p->crtc) == 0 &&
		    p->crtc.mode_valid && p->crtc.fb_id != 0) {
			p->crtc_id = p->crtcs[i];
			break;
		}
	}
	if (p->crtc_id == 0)
		return -1;

	for (i = 0; i < res.count_connectors; i++) {
		struct drm_mode_get_connector c;

		/* room for the modes: not a forced probe, so any caller may ask */
		memset(&c, 0, sizeof(c));
		c.connector_id = p->connectors[i];
		c.modes_ptr = (uintptr_t)p->modes;
		c.count_modes = MAX_MODES;
		if (drm_call(p->fd, DRM_IOCTL_MODE_GETCONNECTOR, &c) == 0 &&
		    c.connection == CONNECTOR_CONNECTED && c.encoder_id != 0) {
			struct drm_mode_get_encoder e;

			/* the connector this CRTC drives now, never another one */
			memset(&e, 0, sizeof(e));
			e.encoder_id = c.encoder_id;
			if (drm_call(p->fd, DRM_IOCTL_MODE_GETENCODER, &e) == 0 &&
			    e.crtc_id == p->crtc_id) {
				p->connector_id = p->connectors[i];
				break;
			}
		}
	}
	return p->connector_id != 0 ? 0 : -1;
}

static void
report(const char *command, int rc, int err)
{
	printf("{\"command\":\"%s\",\"ioctl\":%d,\"errno\":%d}\n", command,
	    rc, rc == 0 ? 0 : err);
}

static int
cmd_setcrtc(struct probe_ctx *p)
{
	struct drm_mode_crtc c = p->crtc;
	uint32_t conn = p->connector_id;

	c.set_connectors_ptr = (uintptr_t)&conn;
	c.count_connectors = 1;
	return drm_call(p->fd, DRM_IOCTL_MODE_SETCRTC, &c);
}

static int
cmd_atomic_test(struct probe_ctx *p)
{
	struct drm_set_client_cap cap = { .capability = DRM_CLIENT_CAP_ATOMIC, .value = 1 };
	struct drm_mode_atomic a;

	(void)drm_call(p->fd, DRM_IOCTL_SET_CLIENT_CAP, &cap);
	memset(&a, 0, sizeof(a));
	a.flags = DRM_MODE_ATOMIC_TEST_ONLY;
	return drm_call(p->fd, DRM_IOCTL_MODE_ATOMIC, &a);
}

static int
cmd_cursor(struct probe_ctx *p)
{
	struct drm_mode_cursor c;

	memset(&c, 0, sizeof(c));
	c.crtc_id = p->crtc_id;
	return drm_call(p->fd, DRM_IOCTL_MODE_CURSOR, &c);
}

static int
cmd_setgamma(struct probe_ctx *p)
{
	static uint16_t ramp[3][MAX_RAMP];
	struct drm_mode_crtc_lut l;

	if (p->crtc.gamma_size == 0 || p->crtc.gamma_size > MAX_RAMP)
		return NO_RESULT;
	memset(&l, 0, sizeof(l));
	l.crtc_id = p->crtc_id;
	l.gamma_size = p->crtc.gamma_size;
	l.red = (uintptr_t)ramp[0];
	l.green = (uintptr_t)ramp[1];
	l.blue = (uintptr_t)ramp[2];
	if (drm_call(p->fd, DRM_IOCTL_MODE_GETGAMMA, &l) != 0)
		return NO_RESULT;
	return drm_call(p->fd, DRM_IOCTL_MODE_SETGAMMA, &l);
}

static int
cmd_obj_setproperty(struct probe_ctx *p)
{
	uint32_t ids[MAX_OBJECTS];
	uint64_t values[MAX_OBJECTS];
	struct drm_mode_obj_get_properties g;
	struct drm_mode_obj_set_property s;

	memset(&g, 0, sizeof(g));
	g.obj_id = p->crtc_id;
	g.obj_type = DRM_MODE_OBJECT_CRTC;
	g.props_ptr = (uintptr_t)ids;
	g.prop_values_ptr = (uintptr_t)values;
	g.count_props = MAX_OBJECTS;
	if (drm_call(p->fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &g) != 0 ||
	    g.count_props == 0)
		return NO_RESULT;
	memset(&s, 0, sizeof(s));
	s.obj_id = p->crtc_id;
	s.obj_type = DRM_MODE_OBJECT_CRTC;
	s.prop_id = ids[0];
	s.value = values[0];
	return drm_call(p->fd, DRM_IOCTL_MODE_OBJ_SETPROPERTY, &s);
}

static int
cmd_crc(struct probe_ctx *p)
{
	struct drm_nvidia_get_crtc_crc32_params c;

	memset(&c, 0, sizeof(c));
	c.crtc_id = p->crtc_id;
	return drm_call(p->fd, DRM_IOCTL_NVIDIA_GET_CRTC_CRC32, &c);
}

static int
cmd_getfb(struct probe_ctx *p, uint32_t *handle)
{
	struct drm_mode_fb_cmd f;
	int rc;

	memset(&f, 0, sizeof(f));
	f.fb_id = p->crtc.fb_id;
	rc = drm_call(p->fd, DRM_IOCTL_MODE_GETFB, &f);
	if (rc == 0 && handle != NULL)
		*handle = f.handle;
	return rc;
}

static int
cmd_mmap_fb(struct probe_ctx *p)
{
	struct drm_nvidia_gem_map_offset_params m;
	uint32_t handle = 0;
	void *map;

	if (cmd_getfb(p, &handle) != 0)
		return -1;
	memset(&m, 0, sizeof(m));
	m.handle = handle;
	if (drm_call(p->fd, DRM_IOCTL_NVIDIA_GEM_MAP_OFFSET, &m) != 0)
		return -1;
	map = mmap(NULL, MAP_LENGTH, PROT_READ, MAP_SHARED, p->fd, (off_t)m.offset);
	if (map == MAP_FAILED)
		return -1;
	munmap(map, MAP_LENGTH);
	return 0;
}

static int
cmd_connector(struct probe_ctx *p, int with_room)
{
	struct drm_mode_get_connector c;

	memset(&c, 0, sizeof(c));
	c.connector_id = p->connector_id;
	if (with_room) {
		c.modes_ptr = (uintptr_t)p->modes;
		c.count_modes = MAX_MODES;
	}
	return drm_call(p->fd, DRM_IOCTL_MODE_GETCONNECTOR, &c);
}

struct probe_command {
	const char	*name;
	int		needs_output;	/* needs a CRTC and a connector */
	int		(*run)(struct probe_ctx *);
};

static int run_set_master(struct probe_ctx *p) { return drm_call(p->fd, DRM_IOCTL_SET_MASTER, NULL); }
static int run_setcrtc(struct probe_ctx *p) { return cmd_setcrtc(p); }
static int run_atomic_test(struct probe_ctx *p) { return cmd_atomic_test(p); }
static int run_cursor(struct probe_ctx *p) { return cmd_cursor(p); }
static int run_setgamma(struct probe_ctx *p) { return cmd_setgamma(p); }
static int run_obj_setproperty(struct probe_ctx *p) { return cmd_obj_setproperty(p); }
static int run_crc(struct probe_ctx *p) { return cmd_crc(p); }
static int run_getfb(struct probe_ctx *p) { return cmd_getfb(p, NULL); }
static int run_mmap_fb(struct probe_ctx *p) { return cmd_mmap_fb(p); }
static int run_probe(struct probe_ctx *p) { return cmd_connector(p, 0); }
static int run_enumerate(struct probe_ctx *p) { return cmd_connector(p, 1); }

static const struct probe_command commands[] = {
	{ "set-master", 0, run_set_master },
	{ "setcrtc", 1, run_setcrtc },
	{ "atomic-test", 1, run_atomic_test },
	{ "cursor", 1, run_cursor },
	{ "setgamma", 1, run_setgamma },
	{ "obj-setproperty", 1, run_obj_setproperty },
	{ "crc", 1, run_crc },
	{ "getfb", 1, run_getfb },
	{ "mmap-fb", 1, run_mmap_fb },
	{ "probe", 1, run_probe },
	{ "enumerate", 1, run_enumerate },
};
#define NCOMMANDS (sizeof(commands) / sizeof(commands[0]))

static const struct probe_command *
find_command(const char *name)
{
	size_t i;

	for (i = 0; i < NCOMMANDS; i++)
		if (strcmp(commands[i].name, name) == 0)
			return &commands[i];
	return NULL;
}

int
main(int argc, char **argv)
{
	struct probe_ctx *p;
	const char *node = DEFAULT_NODE;
	int ch, i, rc, err, found_output = 0;

	while ((ch = getopt(argc, argv, "hn:")) != -1) {
		if (ch == 'h') {
			fputs(USAGE, stdout);
			return EXIT_SENT;
		}
		if (ch != 'n') {
			fputs(USAGE, stderr);
			return EXIT_USAGE;
		}
		node = optarg;
	}
	if (optind >= argc) {
		fputs(USAGE, stderr);
		return EXIT_USAGE;
	}
	/* every command is checked before the node is opened */
	for (i = optind; i < argc; i++) {
		if (find_command(argv[i]) == NULL) {
			fprintf(stderr, "drm_seat_probe: unknown command %s\n", argv[i]);
			fputs(USAGE, stderr);
			return EXIT_USAGE;
		}
	}

	p = calloc(1, sizeof(*p));
	if (p == NULL)
		return EXIT_USAGE;
	p->fd = open(node, O_RDWR);
	if (p->fd < 0) {
		fprintf(stderr, "drm_seat_probe: %s: %s\n", node, strerror(errno));
		return EXIT_NO_NODE;
	}

	/* the commands run in order on one descriptor, so set-master can precede setcrtc */
	for (i = optind; i < argc; i++) {
		const struct probe_command *c = find_command(argv[i]);

		if (c->needs_output && !found_output) {
			if (find_output(p) != 0) {
				fprintf(stderr, "drm_seat_probe: no CRTC that shows a framebuffer on a connected connector\n");
				return EXIT_NO_CRTC;
			}
			found_output = 1;
		}
		errno = 0;
		rc = c->run(p);
		err = errno;
		if (rc == NO_RESULT)
			printf("{\"command\":\"%s\",\"ioctl\":null,\"errno\":0}\n", c->name);
		else
			report(c->name, rc, err);
	}
	close(p->fd);
	free(p);
	return EXIT_SENT;
}
