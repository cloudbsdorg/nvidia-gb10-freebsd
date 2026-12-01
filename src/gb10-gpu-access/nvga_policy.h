/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * nvga_policy.h - the policy of the GPU access check (Track #2374) and of
 * the wired GPU memory accounting (Track #2376), as pure logic.
 *
 * No kernel type appears in this file: the decisions are taken from plain
 * facts about a credential (uid, groups, jail) and from the rules the
 * administrator set.  tests/gpu_access_test.sh compiles this file in
 * userland against fakes of the kernel and runs it, so every rule here is
 * exercised without a GPU and without a jail.
 *
 * The rules, in one place:
 *
 *   - The RM nodes are owned by one group (the group that owns the device
 *     nodes, "video" by default) and their mode is 0660, so the rule for
 *     using a GPU is the node's own permission test: a credential outside a
 *     jail may use a GPU when it is in that group.  The host root may use
 *     every GPU.
 *   - A credential in a jail may use a GPU only when the administrator
 *     granted that jail that GPU (hw.nvidia.gpu_access_jails).  A jail is
 *     granted nothing by default: the grant is the explicit decision, and
 *     the jail's own devfs rules decide which nodes the jail can see.
 *   - The wired memory of the GPU is charged to the credential that asked
 *     for it, per uid and per jail, and an allocation over a limit is
 *     refused before the memory is handed out.
 */
#ifndef NVGA_POLICY_H_
#define NVGA_POLICY_H_

#include <sys/types.h>
#include <sys/stdint.h>

/* the jails that can hold a grant at once */
#define	NVGA_MAX_JAILS		16
/* the GPU units one jail can hold at once */
#define	NVGA_MAX_UNITS		64
/*
 * The clients one GPU can hold at once (one per open of the control node):
 * the size of the table, and the most the administrator can set
 * hw.nvidia.gpu_access_max_clients to.  The least is one: a GPU that holds
 * no client could not be used at all.
 */
#define	NVGA_MAX_CLIENTS	32
#define	NVGA_MIN_CLIENTS	1
/* the uids whose wired total is tracked at once */
#define	NVGA_UID_SLOTS		128

/*
 * The size of the buffer the two string sysctls are read into.
 *
 * The size is derived from the longest string either of them can hold, so
 * that a read never cuts a string in half.
 *
 * The list of the totals: two tables of NVGA_UID_SLOTS entries, each
 * entry a separator, a mark, a number of ten digits, a colon and a number
 * of twenty digits.
 *
 * The list of the grants: NVGA_MAX_JAILS grants, each a separator, a jail
 * number of ten digits, a colon and NVGA_MAX_UNITS unit numbers of ten
 * digits, each with its separator.
 */
#define	NVGA_MAX_UID_DIGITS	10
#define	NVGA_MAX_BYTES_DIGITS	20
#define	NVGA_TOTAL_ENTRY_MAX						\
	(1 + 1 + NVGA_MAX_UID_DIGITS + 1 + NVGA_MAX_BYTES_DIGITS)
#define	NVGA_TOTALS_SIZE	(2 * NVGA_UID_SLOTS * NVGA_TOTAL_ENTRY_MAX + 1)
#define	NVGA_GRANT_ENTRY_MAX						\
	(1 + NVGA_MAX_UID_DIGITS + 1 +					\
	    NVGA_MAX_UNITS * (NVGA_MAX_UID_DIGITS + 1))
#define	NVGA_GRANTS_SIZE	(NVGA_MAX_JAILS * NVGA_GRANT_ENTRY_MAX + 1)
#define	NVGA_FMT_SIZE							\
	(NVGA_TOTALS_SIZE > NVGA_GRANTS_SIZE ? NVGA_TOTALS_SIZE :	\
	    NVGA_GRANTS_SIZE)

/*
 * The units the access check is asked about.  The control device is not a
 * GPU and is allowed.  A question about a device whose unit cannot be told
 * is not a question about the control device: it is refused, so a caller
 * that cannot name the GPU never gets one by default.
 */
#define	NVGA_UNIT_CONTROL	(-1)	/* the control device: allowed */
#define	NVGA_UNIT_UNKNOWN	(-2)	/* a device with no unit: refused */

/* the answer of the access check */
#define	NVGA_ALLOW		0	/* the credential may use the GPU */
#define	NVGA_DENY_JAIL		1	/* the jail was not granted the GPU */
#define	NVGA_DENY_GROUP		2	/* the credential is not in the group */
#define	NVGA_DENY_NO_UNIT	3	/* there is no such GPU */
#define	NVGA_DENY_NOCRED	4	/* no credential to decide with */

/* the reason an allocation was refused */
#define	NVGA_REFUSE_NONE	0	/* nothing refused it */
#define	NVGA_REFUSE_USER	1	/* the limit of one credential */
#define	NVGA_REFUSE_JAIL	2	/* the limit of one jail */
#define	NVGA_REFUSE_HOST	3	/* the limit of the whole host */
#define	NVGA_REFUSE_RCTL	4	/* the rule of rctl(8) */
#define	NVGA_REFUSE_SIZE	5	/* the size of the request does not fit */
#define	NVGA_REFUSE_TABLE	6	/* the table of the totals is full */

/*
 * The rctl rule does not name the resource: nothing holds the request
 * back.  The kernel answers UINT64_MAX (or INT64_MAX) when no rule names
 * it, and the driver keeps that answer as it is.
 */
#define	NVGA_RCTL_NO_RULE	UINT64_MAX

/* the facts about a credential the policy needs */
struct nvga_cred {
	uint32_t	uid;		/* the effective uid: the access */
	uint32_t	ruid;		/* the real uid: the accounting */
	uint32_t	egid;		/* the effective gid */
	const uint32_t	*groups;	/* the supplementary groups of the credential */
	int		ngroups;	/* how many of them there are */
	int		jail_id;	/* -1: not in a jail */
	uint64_t	jail_gen;	/* which jail of that id: 0 when none was told */
};

/* what one jail may use */
struct nvga_jail_grant {
	int	jail_id;
	uint64_t gen;		/* the jail the grant was written for; 0 binds none */
	int	nunits;
	int	units[NVGA_MAX_UNITS];
};

/* the rules in force */
struct nvga_rules {
	uint32_t		node_gid;	/* the group that owns the nodes */
	int			allow_root;	/* 1: the host root may use every GPU */
	int			njails;
	struct nvga_jail_grant	jails[NVGA_MAX_JAILS];
};

/* the limits of the wired memory accounting */
struct nvga_limits {
	uint64_t	per_credential;	/* 0: unlimited */
	uint64_t	total;		/* 0: unlimited */
	uint64_t	rctl_available;	/* what the rctl rule lets the process keep */
};

/* one tracked total (per uid or per jail) */
struct nvga_counter {
	uint32_t	uid;		/* the uid, or the jail id */
	uint64_t	bytes;
	int		used;
};

/*
 * nvga_gate_unit - the unit the RM's gate asks the policy about.
 *
 * The control state is the one state that is not a GPU: it is
 * NVGA_UNIT_CONTROL, and nothing else is.  A state with no device, or a
 * device whose unit the kernel could not tell (a negative number, which
 * includes the kernel's own "no unit" value, -1), is NVGA_UNIT_UNKNOWN, so
 * a raw unit can never be taken for the control device.
 */
static inline int
nvga_gate_unit(int is_control, int has_device, int raw_unit)
{
	if (is_control)
		return (NVGA_UNIT_CONTROL);
	if (!has_device || raw_unit < 0)
		return (NVGA_UNIT_UNKNOWN);
	return (raw_unit);
}

/*
 * nvga_cred_in_group - is the credential in this group?
 *
 * The effective gid counts as a group of its own: the kernel's own access
 * test for the node counts it too, and a credential whose group list is
 * full must not lose it.  The list of the supplementary groups is the one
 * of the credential itself: it is not copied and not cut short, so the
 * answer cannot drift from the kernel's own.
 */
static inline int
nvga_cred_in_group(const struct nvga_cred *cred, uint32_t gid)
{
	int i;

	if (cred->egid == gid)
		return (1);
	for (i = 0; i < cred->ngroups; i++) {
		if (cred->groups[i] == gid)
			return (1);
	}
	return (0);
}

/*
 * nvga_jail_granted - did the jail get this unit?
 *
 * A jail id is not a jail: the kernel hands the id of a jail that was
 * removed to the next jail that asks for it.  A grant therefore names the
 * jail it was written for by its generation as well, and it does not apply
 * to a jail with the same id and another generation.  A grant that was
 * written for no running jail (generation 0) applies to none.
 */
static inline int
nvga_jail_granted(const struct nvga_rules *rules, int jail_id,
    uint64_t jail_gen, int unit)
{
	int j, u;

	for (j = 0; j < rules->njails; j++) {
		if (rules->jails[j].jail_id != jail_id)
			continue;
		if (rules->jails[j].gen == 0 || rules->jails[j].gen != jail_gen)
			return (0);
		for (u = 0; u < rules->jails[j].nunits; u++) {
			if (rules->jails[j].units[u] == unit)
				return (1);
		}
		return (0);
	}
	return (0);
}

/*
 * nvga_may_use - may this credential use this GPU unit?
 *
 * The control device (NVGA_UNIT_CONTROL) is not a GPU, and is allowed.  Any
 * other unit below zero is a device whose unit is not known, and it is
 * refused: the check fails closed.
 * A credential in a jail is decided by the jail's grant alone: the jail's
 * root is not the host root, and the jail's devfs rules decide which nodes
 * the jail can see at all.
 * Outside a jail the host root may use every GPU, and every other
 * credential may use a GPU when it is in the group that owns the nodes.
 * Everything else is refused.
 */
static inline int
nvga_may_use(const struct nvga_cred *cred, int unit, const struct nvga_rules *rules)
{
	if (unit == NVGA_UNIT_CONTROL)
		return (NVGA_ALLOW);
	if (unit < NVGA_UNIT_CONTROL)
		return (NVGA_DENY_NO_UNIT);
	if (cred->jail_id >= 0) {
		if (nvga_jail_granted(rules, cred->jail_id, cred->jail_gen, unit))
			return (NVGA_ALLOW);
		return (NVGA_DENY_JAIL);
	}
	if (rules->allow_root && cred->uid == 0)
		return (NVGA_ALLOW);
	if (nvga_cred_in_group(cred, rules->node_gid))
		return (NVGA_ALLOW);
	return (NVGA_DENY_GROUP);
}

/*
 * nvga_fmt_add - add this text to the string in the buffer.
 *
 * The text is added only when it fits whole: a string that is cut in half
 * is a lie twice over (the reader sees a grant that is not there, and a
 * read followed by a write would drop the grant that did not fit), and the
 * length the caller reports must never be longer than the buffer that
 * holds the string.  *full is set when the text did not fit, and nothing
 * more is added after that.
 *
 * The rule lives here, and not in the glue, because it is a rule about a
 * buffer and a length: the harness calls it with a buffer that is too
 * small and watches it refuse to write past the end.
 */
static inline size_t
nvga_fmt_add(char *buf, size_t len, size_t off, int *full, const char *text)
{
	size_t slen;

	if (*full)
		return (off);
	slen = strlen(text);
	if (slen + 1 > len - off) {		/* it does not fit */
		*full = 1;
		return (off);
	}
	memcpy(buf + off, text, slen + 1);
	return (off + slen);
}

/*
 * nvga_over - would this request go over a limit?  The sums are computed
 * without an addition that can wrap: a request that does not fit in the
 * limit is over it.
 */
static inline int
nvga_over(uint64_t total, uint64_t bytes, uint64_t limit)
{
	if (limit == 0)
		return (0);
	if (total > limit)
		return (1);
	return (bytes > limit - total);
}

/*
 * nvga_clients_limit_valid - may hw.nvidia.gpu_access_max_clients be set to
 * this value?  The accepted values are the whole numbers from
 * NVGA_MIN_CLIENTS to NVGA_MAX_CLIENTS; anything else is refused whole.
 */
static inline int
nvga_clients_limit_valid(int64_t value)
{
	return (value >= NVGA_MIN_CLIENTS && value <= NVGA_MAX_CLIENTS);
}

/*
 * nvga_rctl_over - would this request go over what the rctl rule of the
 * process still allows?
 *
 * The rule is about the memory the subject holds, and the kernel's own
 * answer already takes the memory the subject holds into account.  The
 * answer is what the process may still keep: a request that is bigger
 * than that is over the rule.  A rule of zero is a rule of zero (rctl -r
 * user:foo memorylocked:deny=0 denies every amount), so the answer is
 * never read as "no limit" when it is zero.
 */
static inline int
nvga_rctl_over(uint64_t bytes, uint64_t available)
{
	if (available == NVGA_RCTL_NO_RULE)
		return (0);
	return (bytes > available);
}

/*
 * nvga_wired_refused_by - may this allocation of this many bytes go
 * ahead, and what refused it when it may not?
 *
 * The user's own total (the uid, whether or not the caller is in a jail),
 * the jail's own total (when the caller is in one), the host's total and
 * the rctl rule are all checked; the first one that the request goes over
 * refuses it, and the answer says which one it was.
 *
 * Inside a jail both the user and the jail are checked: the limit is about
 * what one user may hold and about what one jail may hold, and the
 * tighter of the two holds.
 */
static inline int
nvga_wired_refused_by(uint64_t cred_total, uint64_t jail_total, int in_jail,
    uint64_t total, uint64_t bytes, const struct nvga_limits *limits)
{
	if (nvga_over(cred_total, bytes, limits->per_credential))
		return (NVGA_REFUSE_USER);
	if (in_jail && nvga_over(jail_total, bytes, limits->per_credential))
		return (NVGA_REFUSE_JAIL);
	if (nvga_over(total, bytes, limits->total))
		return (NVGA_REFUSE_HOST);
	if (nvga_rctl_over(bytes, limits->rctl_available))
		return (NVGA_REFUSE_RCTL);
	return (NVGA_REFUSE_NONE);
}

/*
 * nvga_counter_find - the slot of this uid, or a free slot when create is
 * set.  Returns -1 when the table is full: the caller refuses the
 * allocation rather than lose the total.
 *
 * A slot that holds nothing is free: a charge that was given back leaves
 * the slot empty, and the next uid takes it.  A table of 128 slots must
 * not fill up with the uids that have held memory once, or the accounting
 * would refuse every allocation of the host for good.
 */
static inline int
nvga_counter_find(struct nvga_counter *table, int slots, uint32_t uid, int create)
{
	int i, free_slot = -1;

	for (i = 0; i < slots; i++) {
		if (table[i].used && table[i].uid == uid)
			return (i);
		if (free_slot < 0 && (!table[i].used || table[i].bytes == 0))
			free_slot = i;
	}
	if (create && free_slot >= 0) {
		table[free_slot].used = 1;
		table[free_slot].uid = uid;
		table[free_slot].bytes = 0;
		return (free_slot);
	}
	return (-1);
}

/*
 * nvga_counter_release - give the slot back when it holds nothing.
 *
 * The slot of a uid whose memory is all given back is free again: the uid
 * may come back later, and the table must not fill up.
 */
static inline void
nvga_counter_release(struct nvga_counter *table, int slot)
{
	if (slot < 0)
		return;
	if (table[slot].bytes == 0)
		table[slot].used = 0;
}

/*
 * nvga_skip_sep - move past the separators between the grants.
 *
 * The separators are the ';', the spaces and the tabs, and they may stand
 * anywhere between two grants.
 */
static inline const char *
nvga_skip_sep(const char *p)
{
	while (*p == ';' || *p == ' ' || *p == '\t')
		p++;
	return (p);
}

/*
 * nvga_grant_is_all - is this the "all" of a grant?
 *
 * "all" grants every unit.  Only the word itself and the end of the grant
 * may follow it, so that a unit whose name begins with the letters of the
 * word ("alley") is not read as "all".
 */
static inline int
nvga_grant_is_all(const char *p)
{
	if (strncmp(p, "all", 3) != 0)
		return (0);
	if (p[3] == '\0' || p[3] == ';' || p[3] == ' ')
		return (1);
	return (0);
}

/*
 * nvga_parse_jail_id - read the jail id of one grant.
 *
 * The id is a number, and the ':' that follows it; both are consumed.  A
 * grant without a number, or without the ':', is refused (-1).
 */
static inline int
nvga_parse_jail_id(const char **pp, int *jail_id)
{
	const char *p = *pp;
	char *end;
	long id;

	id = strtol(p, &end, 10);
	if (end == p || id < 0 || id > 0x7fffffff)
		return (-1);
	if (*end != ':')
		return (-1);
	*jail_id = (int)id;
	*pp = end + 1;
	return (0);
}

/*
 * nvga_parse_grant_units - read the units of one grant.
 *
 * The units are "all", or a list of unit numbers separated by ','.  The
 * pointer is left on the first character that is not part of the units.
 * A malformed list is refused (-1): a grant without a unit grants
 * nothing, and a ',' that is not followed by a unit is a separator
 * without a second half.
 */
static inline int
nvga_parse_grant_units(const char **pp, struct nvga_jail_grant *grant)
{
	const char *p = *pp;
	long unit;
	char *end;
	int n;

	grant->nunits = 0;
	if (nvga_grant_is_all(p)) {
		for (n = 0; n < NVGA_MAX_UNITS; n++)
			grant->units[n] = n;
		grant->nunits = NVGA_MAX_UNITS;
		*pp = p + 3;
		return (0);
	}
	while (*p != '\0' && *p != ';') {
		if (*p == ' ' || *p == '\t') {
			p++;
			continue;
		}
		unit = strtol(p, &end, 10);
		if (end == p || unit < 0 || unit >= NVGA_MAX_UNITS)
			return (-1);
		p = end;
		if (grant->nunits >= NVGA_MAX_UNITS)
			return (-1);
		/* a unit named twice is a mistake the administrator should see */
		for (n = 0; n < grant->nunits; n++) {
			if (grant->units[n] == (int)unit)
				return (-1);
		}
		grant->units[grant->nunits++] = (int)unit;
		if (*p == ',') {
			/* a separator must be followed by a unit */
			p++;
			if (*p < '0' || *p > '9')
				return (-1);
		} else if (*p != '\0' && *p != ';') {
			return (-1);
		}
	}
	if (grant->nunits == 0)
		return (-1);		/* a grant without a unit grants nothing */
	*pp = p;
	return (0);
}

/*
 * nvga_jail_seen - was this jail already granted something?
 *
 * A jail has one grant: a second grant for the same jail would leave the
 * administrator guessing which of the two is in force, so it is refused.
 */
static inline int
nvga_jail_seen(const struct nvga_rules *rules, int njails, int jail_id)
{
	int j;

	for (j = 0; j < njails; j++) {
		if (rules->jails[j].jail_id == jail_id)
			return (1);
	}
	return (0);
}

/*
 * nvga_parse_jails - read the jail grants from a string.
 *
 * The string is a list of grants separated by ';', each grant a jail id
 * and the units it may use separated by ':' and ','.  "3:0" grants unit 0
 * to jail 3, "3:0,1" grants units 0 and 1, "3:all" grants every unit.
 * An empty string grants nothing.  A malformed string is refused whole:
 * the rules in force stay the ones that were there.
 *
 * The reading is in four parts, so that no one of them holds the whole
 * grammar: the separators between the grants, the jail id of a grant, the
 * units of a grant, and the check that a jail is not granted twice.
 */
static inline int
nvga_parse_jails(const char *s, struct nvga_rules *rules)
{
	struct nvga_rules parsed;
	const char *p;
	int njails = 0;

	if (s == NULL)
		return (-1);
	parsed = *rules;
	parsed.njails = 0;
	p = s;

	for (;;) {
		p = nvga_skip_sep(p);
		if (*p == '\0')
			break;
		if (njails >= NVGA_MAX_JAILS)
			return (-1);
		if (nvga_parse_jail_id(&p, &parsed.jails[njails].jail_id) != 0)
			return (-1);
		/* the caller binds the grant to the jail that is running */
		parsed.jails[njails].gen = 0;
		if (nvga_parse_grant_units(&p, &parsed.jails[njails]) != 0)
			return (-1);
		if (nvga_jail_seen(&parsed, njails, parsed.jails[njails].jail_id))
			return (-1);
		njails++;
	}
	parsed.njails = njails;
	*rules = parsed;
	return (0);
}

#endif /* NVGA_POLICY_H_ */
