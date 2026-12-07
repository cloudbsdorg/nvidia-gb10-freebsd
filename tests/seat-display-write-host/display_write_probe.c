/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * display_write_probe.c - send one of the six display write commands of
 * /dev/nvidia-modeset (Track #2375), or the seat control ioctl, and print
 * the answer as one JSON line.
 *
 *   display_write_probe [-n NODE] COMMAND
 *   display_write_probe [-n NODE] grant UID | revoke
 *
 * COMMAND is one of set-cursor-image, move-cursor, set-dpy-attribute,
 * set-layer-position, enable-vblank-sync-object, vrr-signal-semaphore.
 * The parameters are zero, with the size the core expects, so a caller the
 * core lets through fails on its own handles, and a caller it refuses gets
 * EPERM from the check before anything is looked up: both answer EPERM on
 * the wire, which is why the run script reads the module's log line
 * "display write refused for uid N" as well.  The probe changes nothing on
 * the display: every handle is zero.
 *
 * Output: {"command":"move-cursor","ioctl":-1,"errno":1}
 * Exit: 0 the ioctl was sent (whatever it answered), 2 usage, 3 no node.
 */
#include <sys/ioctl.h>
#include <sys/types.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "nvkms-api.h"
#include "nvkms-ioctl.h"

#define EXIT_SENT	0
#define EXIT_USAGE	2
#define EXIT_NO_NODE	3

#define DEFAULT_NODE	"/dev/nvidia-modeset"
#define MAX_PARAMS_BYTES	(1024 * 1024)

struct probe_command {
	const char	*name;
	NvU32		cmd;
	size_t		size;
};

static const struct probe_command commands[] = {
	{ "set-cursor-image", NVKMS_IOCTL_SET_CURSOR_IMAGE,
	    sizeof(struct NvKmsSetCursorImageParams) },
	{ "move-cursor", NVKMS_IOCTL_MOVE_CURSOR,
	    sizeof(struct NvKmsMoveCursorParams) },
	{ "set-dpy-attribute", NVKMS_IOCTL_SET_DPY_ATTRIBUTE,
	    sizeof(struct NvKmsSetDpyAttributeParams) },
	{ "set-layer-position", NVKMS_IOCTL_SET_LAYER_POSITION,
	    sizeof(struct NvKmsSetLayerPositionParams) },
	{ "enable-vblank-sync-object", NVKMS_IOCTL_ENABLE_VBLANK_SYNC_OBJECT,
	    sizeof(struct NvKmsEnableVblankSyncObjectParams) },
	{ "vrr-signal-semaphore", NVKMS_IOCTL_VRR_SIGNAL_SEMAPHORE,
	    sizeof(struct NvKmsVrrSignalSemaphoreParams) },
};

static void
usage(void)
{
	fprintf(stderr,
	    "usage: display_write_probe [-n NODE] COMMAND\n"
	    "       display_write_probe [-n NODE] grant UID | revoke\n"
	    "COMMAND: set-cursor-image move-cursor set-dpy-attribute\n"
	    "         set-layer-position enable-vblank-sync-object\n"
	    "         vrr-signal-semaphore\n");
}

static int
seat_op(int fd, const char *op, NvU32 uid)
{
	struct NvKmsCbsdSeatParams p;
	int rc;

	memset(&p, 0, sizeof(p));
	p.op = strcmp(op, "grant") == 0 ? NVKMS_CBSD_SEAT_GRANT :
	    NVKMS_CBSD_SEAT_REVOKE;
	p.uid = uid;
	rc = ioctl(fd, NVKMS_IOCTL_CBSD_SEAT, &p);
	printf("{\"command\":\"%s\",\"ioctl\":%d,\"errno\":%d}\n", op, rc,
	    rc == 0 ? 0 : errno);
	return EXIT_SENT;
}

int
main(int argc, char **argv)
{
	const char *node = DEFAULT_NODE;
	const struct probe_command *c = NULL;
	struct NvKmsIoctlParams ip;
	void *params;
	int fd, rc, ch;
	size_t i;

	while ((ch = getopt(argc, argv, "n:")) != -1) {
		if (ch != 'n') {
			usage();
			return EXIT_USAGE;
		}
		node = optarg;
	}
	argc -= optind;
	argv += optind;
	if (argc < 1) {
		usage();
		return EXIT_USAGE;
	}

	if (strcmp(argv[0], "grant") == 0 || strcmp(argv[0], "revoke") == 0) {
		char *end = NULL;
		unsigned long uid = 0;

		if (argv[0][0] == 'g') {
			if (argc != 2) {
				usage();
				return EXIT_USAGE;
			}
			uid = strtoul(argv[1], &end, 10);
			if (*argv[1] == '\0' || *end != '\0') {
				usage();
				return EXIT_USAGE;
			}
		} else if (argc != 1) {
			usage();
			return EXIT_USAGE;
		}
		fd = open(node, O_RDWR);
		if (fd < 0) {
			fprintf(stderr, "display_write_probe: %s: %s\n", node,
			    strerror(errno));
			return EXIT_NO_NODE;
		}
		rc = seat_op(fd, argv[0], (NvU32)uid);
		close(fd);
		return rc;
	}

	for (i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		if (strcmp(argv[0], commands[i].name) == 0)
			c = &commands[i];
	}
	if (c == NULL || argc != 1) {
		usage();
		return EXIT_USAGE;
	}
	if (c->size > MAX_PARAMS_BYTES) {
		fprintf(stderr, "display_write_probe: parameters too large\n");
		return EXIT_USAGE;
	}

	fd = open(node, O_RDWR);
	if (fd < 0) {
		fprintf(stderr, "display_write_probe: %s: %s\n", node,
		    strerror(errno));
		return EXIT_NO_NODE;
	}
	params = calloc(1, c->size);
	if (params == NULL) {
		close(fd);
		return EXIT_NO_NODE;
	}
	memset(&ip, 0, sizeof(ip));
	ip.cmd = c->cmd;
	ip.size = (NvU32)c->size;
	ip.address = (NvU64)(NvUPtr)params;
	rc = ioctl(fd, NVKMS_IOCTL_IOWR, &ip);
	printf("{\"command\":\"%s\",\"ioctl\":%d,\"errno\":%d}\n", c->name,
	    rc, rc == 0 ? 0 : errno);
	free(params);
	close(fd);
	return EXIT_SENT;
}
