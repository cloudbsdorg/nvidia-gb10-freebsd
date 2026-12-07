/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * nv_seat_watch.h - who is told when the seat grant is revoked
 * (Track #2375).
 *
 * The display belongs to the granted session.  The native DRM module takes
 * modeset ownership for that session on its first permitted display write;
 * when the seat daemon revokes the grant, that ownership must be given up
 * at once, so that the console or the next session can take the display.
 * The module registers a callback here (the KAPI member cbsdSeatWatch) and
 * the OS layer calls it after every revoke.
 *
 * Locking: a shared-exclusive lock.  The notification holds it shared while
 * the callbacks run (they may sleep, and call into NVKMS), registration and
 * removal hold it exclusive, so a removal returns only when no call of that
 * entry is running, and a module may be unloaded right after it removed its
 * entry.  Nothing takes this lock while it holds an NVKMS lock, and a
 * callback must not register or remove (it would wait for itself).  The lock
 * order is this lock, then the NVKMS locks: register and remove with no NVKMS
 * lock held.
 */
#ifndef _NV_SEAT_WATCH_H_
#define _NV_SEAT_WATCH_H_

#include <sys/param.h>
#include <sys/errno.h>
#include <sys/sx.h>

/* How many modules may watch the seat (one per native DRM device is enough). */
#define NV_SEAT_WATCH_MAX 8

struct nv_seat_watcher {
	void (*revoked)(void *data, unsigned int epoch);
	void *data;
};

static struct sx nv_seat_watch_lock;
static struct nv_seat_watcher nv_seat_watchers[NV_SEAT_WATCH_MAX];

static void
nv_seat_watch_init(void)
{
	unsigned int i;

	sx_init(&nv_seat_watch_lock, "nv-seat-watch");
	for (i = 0; i < NV_SEAT_WATCH_MAX; i++) {
		nv_seat_watchers[i].revoked = NULL;
		nv_seat_watchers[i].data = NULL;
	}
}

static void
nv_seat_watch_exit(void)
{
	sx_destroy(&nv_seat_watch_lock);
}

/*
 * Register (revoked non-NULL) or remove (revoked NULL) the entry of data.
 * Returns 0 when the registry changed, else why not: EEXIST (an entry of
 * this data exists), ENOSPC (the registry is full), ENOENT (nothing was
 * registered with this data).
 */
static int
nv_seat_watch_set(void (*revoked)(void *data, unsigned int epoch), void *data)
{
	unsigned int i;
	int free_slot = -1;
	int error = revoked != NULL ? ENOSPC : ENOENT;

	sx_xlock(&nv_seat_watch_lock);
	for (i = 0; i < NV_SEAT_WATCH_MAX; i++) {
		if (nv_seat_watchers[i].revoked == NULL) {
			if (free_slot < 0)
				free_slot = (int)i;
		} else if (nv_seat_watchers[i].data == data) {
			if (revoked == NULL) {
				nv_seat_watchers[i].revoked = NULL;
				nv_seat_watchers[i].data = NULL;
				error = 0;
			} else {
				error = EEXIST;
			}
			sx_xunlock(&nv_seat_watch_lock);
			return (error);
		}
	}
	if (revoked != NULL && free_slot >= 0) {
		nv_seat_watchers[free_slot].revoked = revoked;
		nv_seat_watchers[free_slot].data = data;
		error = 0;
	}
	sx_xunlock(&nv_seat_watch_lock);
	return (error);
}

/* The seat daemon revoked the grant (at this epoch): tell every watcher, once. */
static void
nv_seat_watch_notify_revoked(unsigned int epoch)
{
	unsigned int i;

	sx_slock(&nv_seat_watch_lock);
	for (i = 0; i < NV_SEAT_WATCH_MAX; i++) {
		if (nv_seat_watchers[i].revoked != NULL)
			nv_seat_watchers[i].revoked(nv_seat_watchers[i].data, epoch);
	}
	sx_sunlock(&nv_seat_watch_lock);
}

#endif /* _NV_SEAT_WATCH_H_ */
