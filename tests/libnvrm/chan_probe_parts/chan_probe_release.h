/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_probe_release.h - the helpers and the main function of chan_probe.  Included by chan_probe.c, in order; not a file of its own.
 */

/*
 * Push one semaphore release through the channel of the context and wait for
 * it.  The payload must come back: the reason is in why.  Returns 0 when it
 * did, the error code otherwise.
 */
static int
release_once(gpu_ctx *g, uint64_t payload, char *why, size_t whylen,
    uint64_t wait_ns)
{
	push_result p;
	uint64_t value = 0;
	int rc;

	push_release(g, payload, wait_ns, &p);
	if (p.rc != NVRM_OK) {
		capture_failure(why, whylen, g, &p, payload);
		if (p.stage != STAGE_FRAME) {
			log_submit(g, "submit", p.e.va, p.off, payload, 1);
			g->submits++;
		}
		return (p.rc);
	}
	log_submit(g, "submit", p.e.va, p.off, payload, 0);
	g->submits++;
	rc = nvrm_mem_read(g->sem.mem, 0, &value, sizeof(value));
	if (rc != NVRM_OK) {
		snprintf(why, whylen, "read back: %s",
		    nvrm_client_errmsg(g->cl));
		return (rc);
	}
	if (value != payload) {
		snprintf(why, whylen, "the semaphore 0x%016jx holds 0x%016jx, not "
		    "the payload 0x%016jx", (uintmax_t)g->sem.va,
		    (uintmax_t)value, (uintmax_t)payload);
		return (NVRM_E_RM);
	}
	return (0);
}

/* Every field the RM was given for the channel: the boot log says what the
 * RM was given.  The parameters do not say which field the RM refused. */
static void
print_alloc(nvrm_client *cl)
{
	nvrm_chan_alloc a = { 0 };
	char users[128], offs[256];
	unsigned i;
	int rc;

	rc = nvrm_chan_alloc_get(cl, &a);
	if (rc == NVRM_E_NOENT) {
		probe_info("alloc", "no channel allocation was submitted to the "
		    "RM: the create failed before it reached the RM");
		return;
	}
	if (rc != NVRM_OK) {
		probe_info("alloc", "the parameters are not available: %s",
		    nvrm_client_errmsg(cl));
		return;
	}
	probe_info("alloc", "hObjectError 0x%x hObjectEccError 0x%x "
	    "hObjectBuffer 0x%x", a.h_object_error, a.h_object_ecc_error,
	    a.h_object_buffer);
	probe_info("alloc", "gpFifoOffset 0x%jx gpFifoEntries %u flags 0x%x "
	    "hContextShare 0x%x hVASpace 0x%x", (uintmax_t)a.gp_fifo_offset,
	    a.gp_fifo_entries, a.flags, a.h_context_share, a.h_vaspace);
	users[0] = '\0';
	offs[0] = '\0';
	for (i = 0; i < NVRM_CHAN_ALLOC_USERDS; i++) {
		(void)snprintf(users + strlen(users),
		    sizeof(users) - strlen(users), "%s0x%x",
		    i == 0 ? "" : " ", a.h_userd_memory[i]);
		(void)snprintf(offs + strlen(offs), sizeof(offs) - strlen(offs),
		    "%s0x%jx", i == 0 ? "" : " ", (uintmax_t)a.userd_offset[i]);
	}
	probe_info("alloc", "hUserdMemory %s", users);
	probe_info("alloc", "userdOffset %s", offs);
	probe_info("alloc", "engineType 0x%x cid %u subDeviceId 0x%x "
	    "internalFlags 0x%x", a.engine_type, a.cid, a.sub_device_id,
	    a.internal_flags);
}

/* a: create the channel and tell what it is. */
static int
step_create(gpu_ctx *g)
{
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	nvrm_chan_info info = { 0 };
	nvrm_chan *ch = NULL;
	char created[256];
	int rc;

	rc = nvrm_chan_create(g->cl, &p, &ch);
	/* The error of the create is copied out before the diagnostic call:
	 * the call clears the client's message, so the reason the RM gave
	 * would be lost. */
	(void)snprintf(created, sizeof(created), "%s", rc == NVRM_OK ? "" :
	    nvrm_client_errmsg(g->cl));
	/* the parameters the RM was given, whether it took them or not */
	print_alloc(g->cl);
	if (!probe_line(rc == NVRM_OK, "create", "%s", rc == NVRM_OK ?
	    "a compute GPFIFO channel with the default entry count" :
	    created))
		return (0);
	g->ch[g->nch++] = ch;
	rc = nvrm_chan_info_get(ch, &info);
	if (rc != NVRM_OK) {
		probe_info("chan_info", "%s", nvrm_client_errmsg(g->cl));
		return (1);
	}
	g->chan_sem_va = info.sem_va;
	probe_info("chan_info", "cls_gpfifo %u, runlist %s, subch_class %s, "
	    "sem_va 0x%jx", info.cls_gpfifo,
	    info.runlist == NVRM_RUNLIST_GRAPHICS ? "graphics" : "copy",
	    probe_classes_text(info.subch_class), (uintmax_t)info.sem_va);
	return (1);
}

/* b: one semaphore release through the channel, and the payload read back. */
static int
step_release(gpu_ctx *g)
{
	char why[DETAIL_LEN];

	if (release_once(g, RELEASE_PAYLOAD, why, sizeof(why), wait_ns) != 0) {
		probe_line(0, "release", "%s", why);
		return (0);
	}
	probe_line(1, "release", "the GPU wrote the payload 0x%016jx into the "
	    "semaphore and the wait returned", (uintmax_t)RELEASE_PAYLOAD);
	return (1);
}

/* c: a thousand releases, and the time each of them took.  The step has a
 * deadline of its own: a wait that never returns must not keep the step (or
 * the boot) running. */
static int
step_latency(gpu_ctx *g)
{
	uint64_t samples[LATENCY_SAMPLES];
	uint64_t t1, deadline;
	push_result p;
	unsigned i, failed = 0, done = 0;
	char why[DETAIL_LEN], err[DETAIL_LEN];
	int rc, timed_out = 0;

	snprintf(err, sizeof(err), "none");
	deadline = now_ns() + step_ns;
	/* Time: O(LATENCY_SAMPLES) submissions; Space: O(LATENCY_SAMPLES). */
	for (i = 0; i < LATENCY_SAMPLES; i++) {
		if (now_ns() >= deadline) {
			timed_out = 1;
			break;
		}
		push_release(g, (uint64_t)i + 1, wait_ns, &p);
		rc = p.rc;
		t1 = now_ns();
		/* a failed frame write timed no submit: it is no sample */
		if (p.stage != STAGE_FRAME)
			samples[done++] = t1 - p.t0;
		if (rc != NVRM_OK) {
			failed++;
			if (failed == 1)
				capture_failure(err, sizeof(err), g, &p,
				    (uint64_t)i + 1);
			log_submit(g, "latency", p.e.va, p.off, (uint64_t)i + 1,
			    1);
			g->submits++;
			/* the channel is not answering: the step stops here
			 * instead of waiting a thousand times more */
			break;
		}
		log_submit(g, "latency", p.e.va, p.off, (uint64_t)i + 1, 0);
		g->submits++;
	}
	qsort(samples, done, sizeof(samples[0]), probe_cmp_u64);
	if (done != 0) {
		cur->lat_p50 = samples[(done - 1) / 2];
		cur->lat_p99 = samples[(done * 99) / 100];
		cur->lat_max = samples[done - 1];
	}
	if (timed_out)
		snprintf(why, sizeof(why), "timed out after %u of %u waits: %s",
		    done, LATENCY_SAMPLES, failed != 0 ? err : "none failed");
	else if (failed != 0)
		snprintf(why, sizeof(why), "%u of %u waits failed: %s", failed,
		    done, err);
	else
		snprintf(why, sizeof(why), "%u waits returned 0", done);
	probe_line(failed == 0 && !timed_out, "latency", "%s", why);
	probe_info("latency_ns", "p50 %ju ns, p99 %ju ns, max %ju ns",
	    (uintmax_t)cur->lat_p50, (uintmax_t)cur->lat_p99,
	    (uintmax_t)cur->lat_max);
	return (failed == 0 && !timed_out);
}

/* d: the stress loop, as long as the environment asks for. */
static int
step_stress(gpu_ctx *g)
{
	uint64_t planned = env_u64("BOOT_CHAN_STRESS", STRESS_DEFAULT);
	uint64_t seconds = env_u64("BOOT_CHAN_STRESS_SECONDS",
	    STRESS_SECONDS_DEFAULT);
	uint64_t deadline, start, done = 0, failed = 0;
	push_result p;
	char why[DETAIL_LEN], err[DETAIL_LEN];
	int rc;

	snprintf(err, sizeof(err), "none failed");
	start = now_ns();
	deadline = start + seconds * 1000000000ULL;
	/* Time: O(planned) submissions; Space: O(1). */
	while (done < planned && now_ns() < deadline) {
		push_release(g, RELEASE_PAYLOAD, wait_ns, &p);
		rc = p.rc;
		if (rc != NVRM_OK && failed == 0)
			capture_failure(err, sizeof(err), g, &p,
			    RELEASE_PAYLOAD);
		log_submit(g, "stress", p.e.va, p.off, RELEASE_PAYLOAD,
		    rc != NVRM_OK);
		g->submits++;
		done++;
		if (rc != NVRM_OK) {
			failed++;
			/* the channel is not answering: the step stops here */
			break;
		}
	}
	cur->st_done = done;
	cur->st_planned = planned;
	cur->st_seconds = (now_ns() - start) / 1000000000ULL;
	if (failed != 0)
		snprintf(why, sizeof(why), "%ju of %ju waits failed: %s",
		    (uintmax_t)failed, (uintmax_t)done, err);
	else
		snprintf(why, sizeof(why), "every wait returned 0");
	probe_line(failed == 0, "stress", "done %ju/%ju in %ju s, %s",
	    (uintmax_t)done, (uintmax_t)planned, (uintmax_t)cur->st_seconds,
	    why);
	return (failed == 0);
}

/* e: a bad push kills one channel, the other one keeps working. */
static int
step_isolation(gpu_ctx *g)
{
	nvrm_chan_params p = { 0, NVRM_ENG_COMPUTE, 0, 0 };
	nvrm_va_params vp = { 0, 0, ISOLATION_VA_BYTES, 0, 0 };
	nvrm_gp_entry e;
	nvrm_submit_opts o;
	nvrm_submit_result r;
	nvrm_chan_status st = { 0 };
	nvrm_chan *ch2 = NULL, *ch3 = NULL;
	char dead_text[DETAIL_LEN], live_text[DETAIL_LEN], detail[DETAIL_LEN];
	char why[DETAIL_LEN];
	uint64_t bad_va = 0;
	int rc, wrc, dead, live, third;

	rc = nvrm_chan_create(g->cl, &p, &ch2);
	if (rc != NVRM_OK) {
		probe_line(0, "isolation", "the second channel: %s",
		    nvrm_client_errmsg(g->cl));
		return (0);
	}
	g->ch[g->nch++] = ch2;
	rc = nvrm_va_reserve(g->cl, &vp, &bad_va);
	if (rc != NVRM_OK) {
		probe_line(0, "isolation", "the reservation: %s",
		    nvrm_client_errmsg(g->cl));
		return (0);
	}
	g->bad_va = bad_va;
	e.va = bad_va;
	e.dwords = ISOLATION_DWORDS;
	e.flags = 0;
	o.size = sizeof(o);
	o.flags = 0;
	o.timeout_ns = SUBMIT_TIMEOUT_DEFAULT_NS;
	r.size = sizeof(r);
	rc = nvrm_chan_submit(ch2, &e, 1, &o, &r);
	wrc = nvrm_chan_wait(ch2, r.point, wait_ns);
	(void)nvrm_chan_status_get(ch2, &st);
	/* The channel is dead when the wait says so, or when it timed out and
	 * the status says the channel died with an error.  A backend that
	 * reports the loss at the submit is the same death. */
	dead = (wrc == NVRM_E_LOST) ||
	    (wrc == NVRM_E_TIMEOUT && st.state == NVRM_CHAN_DEAD &&
	    st.error != 0) ||
	    (rc == NVRM_E_LOST && st.state == NVRM_CHAN_DEAD &&
	    st.error != 0);
	snprintf(dead_text, sizeof(dead_text), "%s (%s)",
	    dead ? "the second channel died" :
	    "the second channel is alive", chan_status_text(ch2, &st));
	if (release_once(g, RELEASE_PAYLOAD, why, sizeof(why), wait_ns) == 0) {
		live = 1;
		snprintf(live_text, sizeof(live_text), "%s",
		    "the first channel still released the payload");
	} else {
		live = 0;
		snprintf(live_text, sizeof(live_text),
		    "the first channel failed: %s", why);
	}
	third = 0;
	if (nvrm_chan_create(g->cl, &p, &ch3) == NVRM_OK) {
		nvrm_chan_destroy(ch3);
		third = 1;
	}
	snprintf(detail, sizeof(detail), "%s; %s; %s", dead_text, live_text,
	    third ? "a third channel was created and destroyed" :
	    "the third channel was refused");
	return (probe_line(dead && live && third, "isolation", "%s", detail));
}

/* f: nothing left behind. */
static int
step_cleanup(gpu_ctx *g)
{
	unsigned i;

	/* Time: O(channels); Space: O(1). */
	for (i = 0; i < g->nch; i++) {
		if (g->ch[i] != NULL) {
			nvrm_chan_destroy(g->ch[i]);
			g->ch[i] = NULL;
		}
	}
	mem_release(g->cl, &g->sem);
	mem_release(g->cl, &g->pb);
	if (g->bad_va != 0) {
		(void)nvrm_va_release(g->cl, g->bad_va);
		g->bad_va = 0;
	}
	return (probe_cleanup_line(g->cl));
}
