/*
 * Copyright (c) 2026 SkunkWerks, GmbH
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gb10smmu_queue.c - the command queue, the event queue and the state dump
 */
#include "gb10smmu_priv.h"
#include "gb10smmu_board.h"

int
cr0_set(uint32_t v)
{
	int i;

	wr4(R_CR0, v);
	for (i = 0; i < POLL_TRIES; i++) {
		if (rd4(R_CR0ACK) == v)
			return (0);
		DELAY(1);
	}
	printf("gb10smmu: CR0 %#x not acknowledged (CR0ACK %#x)\n", v,
	    rd4(R_CR0ACK));
	return (ETIMEDOUT);
}

void
cmd_put(uint64_t w0, uint64_t w1)
{
	u_int idx = sc.cmd_prod & ((1u << CMDQ_LOG2) - 1);

	sc.cmdq[idx * CMD_DWORDS] = w0;
	sc.cmdq[idx * CMD_DWORDS + 1] = w1;
	sc.cmd_prod = (sc.cmd_prod + 1) & ((1u << (CMDQ_LOG2 + 1)) - 1);
}

int
cmd_flush(void)
{
	uint32_t cons;
	int i;

	cmd_put(CMD_SYNC, 0);			/* no signal */
	wmb();
	wr4(R_CMDQ_PROD, sc.cmd_prod);
	for (i = 0; i < POLL_TRIES; i++) {
		cons = rd4(R_CMDQ_CONS);
		if ((cons & ((1u << (CMDQ_LOG2 + 1)) - 1)) == sc.cmd_prod &&
		    ((rd4(R_GERROR) ^ rd4(R_GERRORN)) & 1) == 0)
			return (0);
		DELAY(1);
	}
	printf("gb10smmu: command queue stuck: PROD %#x CONS %#x GERROR %#x "
	    "GERRORN %#x\n", rd4(R_CMDQ_PROD), rd4(R_CMDQ_CONS),
	    rd4(R_GERROR), rd4(R_GERRORN));
	return (ETIMEDOUT);
}

static u_int
evt_type(const uint64_t *e)
{
	return ((u_int)(e[0] & EVT_TYPE_MASK));
}

static u_int
evt_sid(const uint64_t *e)
{
	return ((u_int)(e[0] >> EVT_SID_SHIFT));
}

static void
print_event(u_int i)
{
	uint64_t *e = sc.saved[i];

	printf("gb10smmu: ev[%u] t=%jd.%06jd type %#x sid %#x %s%s addr "
	    "%#018jx ipa %#018jx raw %016jx %016jx\n", i,
	    (intmax_t)(sc.saved_t[i] / SBT_1S),
	    (intmax_t)((sc.saved_t[i] % SBT_1S) / SBT_1US),
	    evt_type(e), evt_sid(e),
	    evt_type(e) == EVT_TYPE_ATS_TREQ ? "ATS-TREQ" :
	    (e[1] & EVT1_RNW) ? "read" : "write",
	    (e[1] & EVT1_S2) ? " S2" : "",
	    (uintmax_t)e[2], (uintmax_t)e[3], (uintmax_t)e[0],
	    (uintmax_t)e[1]);
}

void
evtq_poll(void *arg)
{
	const uint32_t imask = (1u << EVTQ_LOG2) - 1;
	const uint32_t wmask = (1u << (EVTQ_LOG2 + 1)) - 1;
	uint32_t prod, cons;
	uint64_t *e;
	u_int n = 0;

	prod = rd4(R_EVENTQ_PROD);
	cons = rd4(R_EVENTQ_CONS);
	/*
	 * The SMMU writes an entry and then advances PROD (IHI 0070, the
	 * event queue); the entries are read only after PROD says they are
	 * there.  The PROD read is a Device load and the entry reads are
	 * Normal loads: nothing orders them unless software does, so a
	 * load barrier sits between them or an entry could be read from
	 * before the SMMU wrote it.
	 */
	rmb();
	if ((prod ^ cons) & EVTQ_OVFLG)
		sc.noverflow++;
	while ((prod & wmask) != (cons & wmask)) {
		e = &sc.evtq[(cons & imask) * EVT_DWORDS];
		sc.nevents++;
		if (sc.nsaved < NSAVED) {
			memcpy(sc.saved[sc.nsaved], e, EVT_BYTES);
			sc.saved_t[sc.nsaved] = sbinuptime();
			sc.nsaved++;
		}
		cons = (cons + 1) & wmask;
		n++;
	}
	/*
	 * Writing CONS hands the slots back to the SMMU, which may then
	 * overwrite them: every read of an entry has to be complete first.
	 */
	rmb();
	if (n != 0 || ((prod ^ rd4(R_EVENTQ_CONS)) & EVTQ_OVFLG))
		wr4(R_EVENTQ_CONS, cons | (prod & EVTQ_OVFLG));
	/* Print the first few as they arrive; the rest on demand. */
	while (sc.nprinted < sc.nsaved && sc.nprinted < EVENTS_PRINTED_MAX)
		print_event(sc.nprinted++);
	if (sc.enabled)
		callout_schedule(&sc.co, 1);
}

void
dump_state(void)
{
	u_int i;

	printf("gb10smmu: mode %d CR0 %#x CR0ACK %#x GBPA %#x GERROR %#x "
	    "GERRORN %#x CMDQ P/C %#x/%#x EVQ P/C %#x/%#x\n", sc.mode,
	    rd4(R_CR0), rd4(R_CR0ACK), rd4(R_GBPA), rd4(R_GERROR),
	    rd4(R_GERRORN), rd4(R_CMDQ_PROD), rd4(R_CMDQ_CONS),
	    rd4(R_EVENTQ_PROD), rd4(R_EVENTQ_CONS));
	printf("gb10smmu: events %ju (saved %u), overflows seen %ju\n",
	    (uintmax_t)sc.nevents, sc.nsaved, (uintmax_t)sc.noverflow);
	printf("gb10smmu: IORT: base %#lx, SMMU node %#x, holder node %#x "
	    "type %#x, requester IDs %#x-%#x, %d RMR regions\n",
	    (u_long)sc.iort_base, sc.iort_node, sc.iort_holder,
	    sc.iort_holder_type, sc.iort_rid_lo, sc.iort_rid_hi, sc.nrmrs);
	for (i = 0; i < (u_int)sc.nsid; i++)
		printf("gb10smmu: IORT ID mapping %u: stream IDs %#x-%#x\n", i,
		    sc.sid[i].lo, sc.sid[i].hi);
	for (i = 0; i < (u_int)sc.nrmrs; i++)
		printf("gb10smmu: IORT RMR %u: %#jx+%#jx\n", i,
		    (uintmax_t)sc.rmrs[i].base, (uintmax_t)sc.rmrs[i].length);
	for (i = 0; i < sc.nsaved; i++)
		print_event(i);
}

static int
sysctl_dump(SYSCTL_HANDLER_ARGS)
{
	int error, v = 0;

	error = sysctl_handle_int(oidp, &v, 0, req);
	if (error != 0 || req->newptr == NULL)
		return (error);
	if (v != 0 && sc.va != NULL)
		dump_state();
	return (0);
}

static SYSCTL_NODE(_debug, OID_AUTO, gb10smmu, CTLFLAG_RD | CTLFLAG_MPSAFE, 0,
    "gb10smmu");
SYSCTL_PROC(_debug_gb10smmu, OID_AUTO, dump,
    CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_MPSAFE, NULL, 0, sysctl_dump, "I",
    "write 1 to print the SMMU state and the saved events");
SYSCTL_U64(_debug_gb10smmu, OID_AUTO, events, CTLFLAG_RD, &sc.nevents, 0,
    "events taken from the event queue");
SYSCTL_INT(_debug_gb10smmu, OID_AUTO, mode, CTLFLAG_RD, &sc.mode, 0,
    "1 = trap, 2 = identity");

