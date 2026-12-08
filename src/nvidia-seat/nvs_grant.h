/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvs_grant.h - how the daemon gives the grant to the driver.
 *
 * The driver takes the grant through the seat control ioctl of
 * /dev/nvidia-modeset (nvs_seat.h) and reports the grant in force through
 * its sysctls (hw.nvidiamodeset.seat_granted and its neighbours).  The daemon
 * talks to the driver through this interface, so the rule (nvs_follow.h) can
 * be tested without a driver: the test uses a sink of its own that records
 * what it was asked to do.
 */
#ifndef _NVS_GRANT_H_
#define _NVS_GRANT_H_

#include "nvs_follow.h"

struct nvs_grant_sink;

/*
 * open: take the node of the driver (0 when it worked, -1 when it did not).
 * current: the grant in force, as the driver reports it.  The daemon reads
 * it when it starts: a daemon that starts again finds the grant the driver
 * still holds and does not take it away from the session that has it.
 * grant: give the display to the credential.  have_gid says that the gid
 * names a group the display is given to as well.
 * revoke: the display is the seat daemon's alone again.
 * close: give the sink back.
 * Every one of them returns 0 when it worked and -1 when it did not; the
 * daemon then says so and stops: a grant that did not reach the driver is
 * not a grant.
 */
struct nvs_grant_sink_ops {
	int	(*open)(struct nvs_grant_sink *sink);
	int	(*current)(struct nvs_grant_sink *sink,
		    struct nvs_grant_state *out);
	int	(*grant)(struct nvs_grant_sink *sink, unsigned int uid,
		    int have_gid, unsigned int gid);
	int	(*revoke)(struct nvs_grant_sink *sink);
	void	(*close)(struct nvs_grant_sink *sink);
};

struct nvs_grant_sink {
	const struct nvs_grant_sink_ops	*ops;
	void					*priv;
};

#endif /* _NVS_GRANT_H_ */
