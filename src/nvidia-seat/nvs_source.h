/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nvs_source.h - where the daemon learns which session is in front.
 *
 * A source answers two questions: which session is in front on the seat
 * now, and when does that change.  Every source of the tree (the session
 * manager on the bus, the seat that the console is on) is behind this
 * interface, so the daemon itself does not know where the answer comes from
 * and the test can drive it with a source of its own.
 *
 * The sources live in their own directories under this one; the list of them
 * is in nvs_source_list.c, the one place that names them.
 */
#ifndef _NVS_SOURCE_H_
#define _NVS_SOURCE_H_

#include "nvs_follow.h"

/* What a source says. */
enum nvs_source_result {
	NVS_SOURCE_ERROR = -1,	/* the source failed; the daemon says so */
	NVS_SOURCE_CHANGED = 0,	/* the session in front is known */
	NVS_SOURCE_TIMEOUT = 1,	/* nothing happened in the time given */
	NVS_SOURCE_NO_SESSION = 2	/* nobody is in front */
};

struct nvs_source;

/*
 * open: 0 when the source is there, NVS_SOURCE_ERROR when it is not.
 * active: fills the session in front, or says that nobody is.
 * wait: waits for the session in front to change and says that it did.  A
 * timeout is not a change, but the daemon looks again all the same: a
 * change the source did not report must not leave the grant with the wrong
 * user.
 * close: gives the source back.
 */
struct nvs_source_ops {
	const char	*name;
	int		(*open)(struct nvs_source *source);
	int		(*active)(struct nvs_source *source,
		    struct nvs_session *out);
	int		(*wait)(struct nvs_source *source,
		    struct nvs_session *out, int timeout_ms);
	void		(*close)(struct nvs_source *source);
};

struct nvs_source {
	const struct nvs_source_ops	*ops;
	void				*priv;
};

/* How long the daemon waits for a change before it looks again. */
#define NVS_WAIT_TIMEOUT_MS	1000

#endif /* _NVS_SOURCE_H_ */
