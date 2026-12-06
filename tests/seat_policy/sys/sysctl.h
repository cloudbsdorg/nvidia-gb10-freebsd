/* Tiny user-space sysctl KPI fake for seat_policy_test.sh.
 *
 * Every leaf the glue registers is recorded with the pointer it was given,
 * so the harness reads the value the leaf would report at that moment.
 */
#ifndef _FAKE_SYS_SYSCTL_H_
#define _FAKE_SYS_SYSCTL_H_

#include <stddef.h>
#include <stdbool.h>

#define CTLTYPE		0xf
#define CTLTYPE_INT	2
#define CTLTYPE_STRING	3
#define CTLFLAG_RD	0x80000000
#define CTLFLAG_DYN	0x00010000
#define OID_AUTO	0

#define FAKE_SYSCTL_MAX_LEAVES	16

struct sysctl_ctx_list {
	int	freed;
	int	entries;
};

struct sysctl_oid {
	const char *name;
	struct sysctl_ctx_list *ctx;
};

struct fake_sysctl_leaf {
	const char	*name;
	int		*arg;
	char		*sarg;
	const char	*descr;
};

extern struct sysctl_oid fake_hw;
extern struct fake_sysctl_leaf fake_sysctl_leaves[FAKE_SYSCTL_MAX_LEAVES];
extern int fake_sysctl_leaf_count;
extern int fake_sysctl_ctx_frees;

#define _hw	(&fake_hw)

#define SYSCTL_CHILDREN(oid)		((struct sysctl_oid *)(oid))
#define SYSCTL_STATIC_CHILDREN(oid)	(oid)

struct sysctl_oid *fake_sysctl_add_node(struct sysctl_ctx_list *,
    struct sysctl_oid *, const char *, int, const char *);
struct sysctl_oid *fake_sysctl_add_string(struct sysctl_ctx_list *,
    struct sysctl_oid *, const char *, int, char *, size_t, const char *);
struct sysctl_oid *fake_sysctl_add_int(struct sysctl_ctx_list *,
    struct sysctl_oid *, const char *, int, int *, const char *);
void fake_sysctl_ctx_free(struct sysctl_ctx_list *);

#define SYSCTL_ADD_NODE(ctx, parent, nbr, name, flags, arg, desc) \
	fake_sysctl_add_node((ctx), (parent), (name), (flags), (desc))
#define SYSCTL_ADD_STRING(ctx, parent, nbr, name, flags, arg, len, desc) \
	fake_sysctl_add_string((ctx), (parent), (name), (flags), (arg), (len), \
	    (desc))
#define SYSCTL_ADD_INT(ctx, parent, nbr, name, flags, arg, len, desc) \
	fake_sysctl_add_int((ctx), (parent), (name), (flags), (arg), (desc))
#define sysctl_ctx_init(ctx)		((ctx)->freed = 0)
#define sysctl_ctx_free(ctx)		fake_sysctl_ctx_free(ctx)

#endif /* _FAKE_SYS_SYSCTL_H_ */
