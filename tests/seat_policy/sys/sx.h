/*
 * Tiny user-space shared-exclusive lock KPI fake (nv_seat_watch.h).  It
 * counts the holders, so a test can see that a callback ran under the shared
 * lock and that a change took the exclusive one.
 */
#ifndef _FAKE_SYS_SX_H_
#define _FAKE_SYS_SX_H_

struct sx {
	int	shared;		/* holders of the shared lock */
	int	exclusive;	/* 1 while held exclusive */
	int	destroyed;
	const char *name;
};

void fake_sx_init(struct sx *, const char *);
void fake_sx_slock(struct sx *);
void fake_sx_sunlock(struct sx *);
void fake_sx_xlock(struct sx *);
void fake_sx_xunlock(struct sx *);
void fake_sx_destroy(struct sx *);

#define sx_init(s, n)		fake_sx_init((s), (n))
#define sx_slock(s)		fake_sx_slock(s)
#define sx_sunlock(s)		fake_sx_sunlock(s)
#define sx_xlock(s)		fake_sx_xlock(s)
#define sx_xunlock(s)		fake_sx_xunlock(s)
#define sx_destroy(s)		fake_sx_destroy(s)

#endif /* _FAKE_SYS_SX_H_ */
