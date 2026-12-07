/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * gb10smmu_evtq_test.c - the event-queue read order and the coherency
 * check of the gb10smmu module, with a fake SMMU.
 *
 * IHI 0070: the SMMU writes an event entry and then advances the queue's
 * PROD; software reads PROD, then the entries, then writes CONS.  Every
 * one of those steps is ordered by a load barrier, or the CPU can read an
 * entry from before the SMMU wrote it.  The fake logs every register
 * access, every entry read and every barrier in one list, and the test
 * checks the order.  The second part drives gb10smmu_check_coherent() with
 * a fake whose IDR0.COHACC is clear.
 *
 * The code under test is the module's own evtq_poll() and
 * gb10smmu_check_coherent(), taken out of driver/platform/nvidia/gb10/smmu/gb10smmu_*.c into
 * gb10smmu_evtq_case.inc beside this file.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef unsigned int u_int;
typedef int64_t sbintime_t;
#define	SBT_1S		((sbintime_t)1 << 32)
#define	SBT_1US		(SBT_1S / 1000000)
#define	ENTRIES		1024

#define	R_IDR0		0x000
#define	R_EVENTQ_PROD	0x100a8
#define	R_EVENTQ_CONS	0x100ac
#define	IDR0_COHACC	(1u << 4)
#define	EVTQ_LOG2	10
#define	NSAVED		256
#define	EVENTS_PRINTED_MAX	48
#define	EVTQ_OVFLG	0x80000000u
#define	EVT_DWORDS	4
#define	EVT_BYTES	(EVT_DWORDS * sizeof(uint64_t))
#define	ACPI_IORT_SMMU_V3_COHACC_OVERRIDE	(1)

static struct {
	int		enabled;
	uint64_t	*evtq;
	uint64_t	nevents, noverflow;
	u_int		nsaved, nprinted;
	uint64_t	saved[NSAVED][4];
	sbintime_t	saved_t[NSAVED];
	uint32_t	iort_flags;
	int		co;
} sc;

/* The fake SMMU. */
static uint32_t f_idr0, f_prod, f_cons;
static char log_[256];

static void
lg(char c)
{
	size_t n = strlen(log_);

	if (n + 1 < sizeof(log_)) {
		log_[n] = c;
		log_[n + 1] = '\0';
	}
}

static uint32_t
rd4(u_int off)
{
	switch (off) {
	case R_IDR0:
		return (f_idr0);
	case R_EVENTQ_PROD:
		lg('P');
		return (f_prod);
	case R_EVENTQ_CONS:
		return (f_cons);
	}
	return (0);
}

static void
wr4(u_int off, uint32_t v)
{
	if (off == R_EVENTQ_CONS) {
		lg('C');
		f_cons = v;
	}
}

static void
rmb(void)
{
	lg('B');
}

static sbintime_t
sbinuptime(void)
{
	return (0);
}

static void
print_event(u_int i)
{
	(void)i;
}

static void
callout_schedule_(void)
{
	sc.co++;
}
#define	callout_schedule(c, t)	callout_schedule_()

#include "gb10smmu_evtq_case.inc"

static int failures;

static void
check(int ok, const char *what)
{
	if (ok) {
		printf("ok   %s\n", what);
		return;
	}
	failures++;
	printf("FAIL %s\n", what);
}

static void
reset(void)
{
	static uint64_t q[ENTRIES * 4];

	memset(&sc, 0, sizeof(sc));
	memset(q, 0, sizeof(q));
	sc.evtq = q;
	log_[0] = '\0';
	f_idr0 = IDR0_COHACC;
}

int
main(void)
{
	/* Two events: the barrier sits between the PROD read and the
	 * entries, and the entries are read before CONS is written. */
	reset();
	sc.evtq[0] = 0x11;
	sc.evtq[4] = 0x22;
	f_prod = 2;
	f_cons = 0;
	evtq_poll(NULL);
	check(strcmp(log_, "PBBC") == 0,
	    "order: PROD read, barrier, (entries), barrier, CONS write");
	check(sc.nevents == 2 && sc.saved[0][0] == 0x11 &&
	    sc.saved[1][0] == 0x22, "both entries are taken");
	check(f_cons == 2, "CONS is advanced past what was read");

	/* Empty queue: the PROD barrier is still taken, nothing is written. */
	reset();
	f_prod = 5;
	f_cons = 5;
	evtq_poll(NULL);
	check(log_[0] == 'P' && log_[1] == 'B' && strchr(log_, 'C') == NULL,
	    "empty queue: barrier after PROD, no CONS write");

	/* Wrap and overflow flag. */
	reset();
	f_prod = 0x80000000u | 1;
	f_cons = 1;
	evtq_poll(NULL);
	check(sc.noverflow == 1, "an overflow is counted");
	check(strchr(log_, 'C') != NULL, "an overflow is acknowledged");

	/* COHACC. */
	reset();
	f_idr0 = 0;
	check(gb10smmu_check_coherent() == ENODEV,
	    "COHACC clear, no IORT override: refused with ENODEV");
	f_idr0 = 0xffffffffu & ~IDR0_COHACC;
	check(gb10smmu_check_coherent() == ENODEV,
	    "COHACC clear among other IDR0 bits: refused");
	sc.iort_flags = 0xfffffffeu;
	check(gb10smmu_check_coherent() == ENODEV,
	    "other IORT flag bits do not stand for the override: refused");
	sc.iort_flags = ACPI_IORT_SMMU_V3_COHACC_OVERRIDE;
	check(gb10smmu_check_coherent() == 0,
	    "COHACC clear, IORT override set: accepted");
	sc.iort_flags = 0;
	f_idr0 = IDR0_COHACC;
	check(gb10smmu_check_coherent() == 0, "COHACC set: accepted");
	f_idr0 = 0xffffffffu;
	check(gb10smmu_check_coherent() == 0,
	    "all IDR0 bits set: accepted");

	printf("%d failure(s)\n", failures);
	return (failures != 0);
}
