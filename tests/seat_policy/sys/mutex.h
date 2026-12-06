/* Tiny user-space mutex KPI fake for seat_policy_test.sh. */
#ifndef _FAKE_SYS_MUTEX_H_
#define _FAKE_SYS_MUTEX_H_

#define MTX_SPIN	0x0001
#define MTX_DEF		0x0000

struct mtx {
	int	locked;
	int	depth;
	int	flags;
	int	destroyed;
	const char *name;
};

void fake_mtx_init(struct mtx *, const char *, int);
void fake_mtx_lock(struct mtx *);
void fake_mtx_unlock(struct mtx *);
void fake_mtx_destroy(struct mtx *);

#define mtx_init(m, n, t, f)	fake_mtx_init((m), (n), (f))
#define mtx_lock(m)		fake_mtx_lock(m)
#define mtx_unlock(m)		fake_mtx_unlock(m)
#define mtx_destroy(m)		fake_mtx_destroy(m)

#endif /* _FAKE_SYS_MUTEX_H_ */
