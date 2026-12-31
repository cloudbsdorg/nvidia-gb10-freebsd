/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * chan_test_errmsg_cases.h - 3 test cases: errmsg_race, lock_order, chan_alloc of chan_test.  Included by chan_test.c, in order; not a file of its own.
 */

/* Failing waits and failing status queries: each clears and writes the
 * client's message.  Run under ThreadSanitizer, no race may be reported. */
static void *
race_thread(void *arg)
{
	race_arg *a = arg;
	nvrm_chan_status st = { .size = 1 };
	nvrm_chan_info info = { .size = 1 };
	unsigned i, space;

	for (i = 0; i < 3000; i++) {
		if (a->kind == 0) {
			(void)nvrm_chan_wait(a->ch, 99, 0);
			(void)nvrm_chan_info_get(a->ch, &info);
		} else {
			(void)nvrm_chan_status_get(a->ch, &st);
			(void)nvrm_chan_gp_space(a->ch, &space);
		}
	}
	return (NULL);
}

static void
test_errmsg_race(void)
{
	race_arg a[2];
	pthread_t tid[2];
	nvrm_client *cl;
	nvrm_chan *ch;
	unsigned i;

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	for (i = 0; i < 2; i++) {
		a[i] = (race_arg){ .ch = ch, .kind = (int)i };
		CHECK_EQ(pthread_create(&tid[i], NULL, race_thread, &a[i]), 0);
	}
	for (i = 0; i < 2; i++)
		CHECK_EQ(pthread_join(tid[i], NULL), 0);
	nvrm_chan_destroy(ch);
	teardown(cl);
}

/*
 * The one lock order: a channel's lock, then the client's lock (errlock).
 * Thread F takes the channel's lock and then the client's, the way every
 * failing channel call does (nvrm_client_fail() under the channel's lock);
 * thread C makes and destroys another channel of the same client and
 * allocates and frees memory, which hold the client's lock for the whole call
 * and never take a channel's lock.  A barrier starts both at once; each is
 * given a deadline, because a lock cycle between them is a hang, not a
 * failure the test could count.
 *
 * What the test cannot do is destroy the very channel whose lock the other
 * thread holds: the handle is gone after the destroy, and the other thread's
 * unlock would be a use after free.  That nvrm_chan_destroy() and
 * nvrm_client_close() take no channel's lock is therefore a property of their
 * code (nvrm_internal.h), and the test pins the order of the calls that can
 * run side by side.
 */
typedef struct order_arg {
	nvrm_client		*cl;
	nvrm_chan		*ch;
	pthread_barrier_t	*bar;
	int			done;
	unsigned		bad;
} order_arg;

#define ORDER_ROUNDS	300		/* of the client thread; the failing thread runs four times as many */
#define ORDER_FAIL_ROUNDS	(4 * ORDER_ROUNDS)
#define ORDER_DEADLINE_MS	10000	/* a cycle is a hang: this is how long to wait for one */
#define SHORT_WAIT_NS	1000000ULL

static void *
order_fail_thread(void *arg)
{
	order_arg *a = arg;
	unsigned i;

	(void)pthread_barrier_wait(a->bar);
	for (i = 0; i < ORDER_FAIL_ROUNDS; i++) {
		/* a real failing channel call: the wait for a point that was
		 * never submitted fails under the channel's lock and writes the
		 * client's message (the client's lock, taken second) */
		if (nvrm_chan_wait(a->ch, 1000000, SHORT_WAIT_NS) != NVRM_E_INVAL)
			a->bad++;
		/* and the same order made by hand, one call to the client's
		 * message from inside the channel's lock */
		(void)pthread_mutex_lock(&a->ch->lock);
		(void)nvrm_client_fail(a->cl, NVRM_E_INVAL, "round %u", i);
		(void)pthread_mutex_unlock(&a->ch->lock);
	}
	__atomic_store_n(&a->done, 1, __ATOMIC_RELEASE);
	return (NULL);
}

static void *
order_client_thread(void *arg)
{
	order_arg *a = arg;
	nvrm_mem_params mp = { .kind = NVRM_MEM_SYSMEM, .bytes = 4096 };
	nvrm_chan_params cp = { .engines = NVRM_ENG_COMPUTE, .entries = 8 };
	unsigned i;

	(void)pthread_barrier_wait(a->bar);
	for (i = 0; i < ORDER_ROUNDS; i++) {
		nvrm_chan *c2 = NULL;
		nvrm_mem *m = NULL;

		if (nvrm_chan_create(a->cl, &cp, &c2) == NVRM_OK)
			nvrm_chan_destroy(c2);
		if (nvrm_mem_alloc(a->cl, &mp, &m) == NVRM_OK)
			nvrm_mem_free(m);
	}
	__atomic_store_n(&a->done, 1, __ATOMIC_RELEASE);
	return (NULL);
}

static void
test_lock_order(void)
{
	order_arg f, c;
	pthread_barrier_t bar;
	pthread_t tf, tc;
	nvrm_client *cl;
	nvrm_chan *ch;
	unsigned i;

	setup();
	cl = open_client();
	ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
	CHECK_EQ(pthread_barrier_init(&bar, NULL, 2), 0);
	f = (order_arg){ .cl = cl, .ch = ch, .bar = &bar };
	c = (order_arg){ .cl = cl, .ch = ch, .bar = &bar };
	CHECK_EQ(pthread_create(&tf, NULL, order_fail_thread, &f), 0);
	CHECK_EQ(pthread_create(&tc, NULL, order_client_thread, &c), 0);
	for (i = 0; i < ORDER_DEADLINE_MS && (!__atomic_load_n(&f.done, __ATOMIC_ACQUIRE) ||
	    !__atomic_load_n(&c.done, __ATOMIC_ACQUIRE)); i++)
		usleep(1000);
	if (!__atomic_load_n(&f.done, __ATOMIC_ACQUIRE) ||
	    !__atomic_load_n(&c.done, __ATOMIC_ACQUIRE)) {
		CHECK(0 && "lock cycle: the channel and the client calls hang");
		exit(1);
	}
	CHECK_EQ(pthread_join(tf, NULL), 0);
	CHECK_EQ(pthread_join(tc, NULL), 0);
	CHECK_EQ(pthread_barrier_destroy(&bar), 0);
	CHECK_EQ(f.bad, 0);	/* every failing call failed the way it should */
	nvrm_chan_destroy(ch);
	teardown(cl);
}

/* NVRM_TEST_ONLY=name runs the one test test_name (the ThreadSanitizer run
 * of the message lock uses errmsg_race); without it every test runs. */
#define RUN(fn) do { \
	if (only == NULL || strcmp(only, &#fn[5]) == 0) \
		fn(); \
} while (0)

static void
run_queue_tests(const char *only)
{
	RUN(test_create_smoke);
	RUN(test_no_completion_event);
	RUN(test_golden_words);
	RUN(test_incomplete_waits);
	RUN(test_one_batch);
	RUN(test_split_in_order);
	RUN(test_incomplete_limits);
	RUN(test_ticket_order);
	RUN(test_ticket_timeout);
	RUN(test_queued_deadline);
	RUN(test_queue_handoff);
	RUN(test_queue_death);
	RUN(test_waiter_wake);
	RUN(test_wait_concurrency);
}

static void
run_semantic_tests(const char *only)
{
	RUN(test_auto_rescan);
	RUN(test_auto_fault_scan);
	RUN(test_no_kick_space);
	RUN(test_lost_wakeup);
	RUN(test_deadline_sleep);
	RUN(test_flush_order);
	RUN(test_semaphores);
	RUN(test_create_arguments);
	RUN(test_submit_arguments);
	RUN(test_fork_and_close);
	RUN(test_fork_no_backend);
	RUN(test_create_failures);
}

/*
 * A backend that keeps the parameters of a channel allocation.
 */
static int
alloc_get_ok(nvrm_bclient *bc, nvrm_chan_alloc *out)
{
	(void)bc;
	memset(out, 0, sizeof(*out));
	out->size = sizeof(*out);
	out->gp_fifo_entries = 512;
	out->h_vaspace = 0;
	return (NVRM_OK);
}

/*
 * A backend that has nothing to report: the client submitted nothing.
 */
static int
alloc_get_none(nvrm_bclient *bc, nvrm_chan_alloc *out)
{
	(void)bc;
	(void)out;
	return (NVRM_E_NOENT);
}

/*
 * A backend that fails for another reason.
 */
static int
alloc_get_failed(nvrm_bclient *bc, nvrm_chan_alloc *out)
{
	(void)bc;
	(void)out;
	return (NVRM_E_IO);
}

/*
 * The parameters of a channel allocation: the core asks the backend for
 * them, and a backend that keeps none says so.
 */
static void
test_chan_alloc(void)
{
	const nvrm_backend_ops *saved;
	nvrm_backend_ops be;
	nvrm_chan_ops co;
	nvrm_chan_alloc al = { 0 };
	nvrm_client *cl;

	setup();
	cl = open_client();

	/* the size of the structure is checked */
	al.size = sizeof(al) + 1;
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "nvrm_chan_alloc.size") != NULL);

	/* a null structure is refused, not a crash */
	CHECK_EQ(nvrm_chan_alloc_get(cl, NULL), NVRM_E_INVAL);
	CHECK(strstr(nvrm_client_errmsg(cl), "wants a structure") != NULL);

	/* the fake backend talks to no RM: it has no parameters to give */
	al.size = 0;
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_E_NOTSUP);
	CHECK(strstr(nvrm_client_errmsg(cl), "does not record") != NULL);

	/* a backend without the operation, and one without channels */
	saved = cl->ops;
	co = nvrm_fake_chan_ops;
	co.alloc_get = NULL;
	be = *saved;
	be.chan = &co;
	cl->ops = &be;
	al.size = 0;
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_E_NOTSUP);
	CHECK(strstr(nvrm_client_errmsg(cl), "does not record") != NULL);
	be.chan = NULL;
	cl->ops = &be;
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_E_NOTSUP);

	/* a backend that has nothing to report says so, and the caller's
	 * structure is left alone */
	co = nvrm_fake_chan_ops;
	co.alloc_get = alloc_get_none;
	be.chan = &co;
	cl->ops = &be;
	al.size = 0;
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_E_NOENT);
	CHECK(strstr(nvrm_client_errmsg(cl), "submitted no channel allocation")
	    != NULL);
	CHECK_EQ(al.size, 0);

	/* a backend that fails for another reason says so too */
	co.alloc_get = alloc_get_failed;
	be.chan = &co;
	cl->ops = &be;
	al.size = 0;
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_E_IO);
	CHECK(strstr(nvrm_client_errmsg(cl), "did not give the parameters")
	    != NULL);

	/* a backend that keeps them */
	co = nvrm_fake_chan_ops;
	co.alloc_get = alloc_get_ok;
	be.chan = &co;
	cl->ops = &be;
	al.size = 0;
	CHECK_EQ(nvrm_chan_alloc_get(cl, &al), NVRM_OK);
	CHECK_EQ(al.gp_fifo_entries, 512);
	CHECK_EQ(al.h_vaspace, 0);
	CHECK_EQ(al.size, sizeof(al));
	cl->ops = saved;
	teardown(cl);
}

/* The tests of the channel and the fake as a table of functions and one list
 * of their names: the names are read back from the same macro, so a name and
 * its function cannot differ. */
#define TEST_PREFIX_LEN 5	/* the length of "test_" */
#define HK_TESTS test_copy_needs_bind, test_profile_classes, \
	test_copy_on_graphics_default, test_engine_class_missing, \
	test_copy_queue_wait, test_copy_layer_lines, test_copy_remap_constants, \
	test_copy_launch_semaphore, test_copy_remap_uvm_memsets, \
	test_submit_fails_after_point, test_fake_sees_busy_free, \
	test_fail_list_unknown_name, test_copy_unmodelled_launch_bits, \
	test_copy_remap_bad_selector, test_copy_remap_unmapped, \
	test_copy_semaphore_unmapped, test_bound_2d_method_ignored, \
	test_fake_env_refused, test_engine_class_missing_per_engine, \
	test_profile_without_class_list, test_fake_env_taken, \
	test_progress_thread_manual, test_max_channels_empty, \
	test_busy_release_waiting_pushbuffer, test_foreign_option_values, \
	test_set_object_zero_and_unknown_class, \
	test_progress_thread_cannot_start, \
	test_fork_child_destroy_takes_no_lock, test_fail_list_combined, \
	test_progress_thread, test_fail_report_at_exit, test_max_channels, \
	test_pushbuffer_addresses_below_2_40
#define NAMES_OF_(...) #__VA_ARGS__
#define NAMES_OF(...) NAMES_OF_(__VA_ARGS__)

static void (*const hk_fn[])(void) = { HK_TESTS };

/* Run the functions of the table in order; NVRM_TEST_ONLY=name picks the one
 * named test_name.  The names are the list "a, b, c" the macro made. */
static void
run_listed(const char *only, void (*const *fn)(void), size_t count,
    const char *names)
{
	size_t i, len;

	for (i = 0; i < count; i++) {
		len = strcspn(names, ",");
		if (only == NULL || (len > TEST_PREFIX_LEN &&
		    strlen(only) == len - TEST_PREFIX_LEN &&
		    strncmp(only, names + TEST_PREFIX_LEN,
		    len - TEST_PREFIX_LEN) == 0))
			fn[i]();
		names += len;
		names += strspn(names, ", ");
	}
}

static void
run_review_tests(const char *only)
{
	RUN(test_method_faults);
	RUN(test_method_matrix);
	RUN(test_set_object_grant);
	RUN(test_load_entry_failures);
	RUN(test_faults);
	RUN(test_ring_read_only);
	RUN(test_semaphore_sanity);
	RUN(test_destroy_failure);
	RUN(test_refused_destroy_running);
	RUN(test_quiesce_success_at_close);
	RUN(test_quiesce_refused_at_close);
	RUN(test_deferred_release);
	RUN(test_deferred_release_missing_records);
	RUN(test_release_segment_reuse);
	RUN(test_ring_wrap_without_get);
	RUN(test_fill_without_wait_no_get);
	RUN(test_stall_per_channel);
	RUN(test_stalled_doorbell);
	RUN(test_fetch_read_failure);
	RUN(test_submit_waits_for_space);
	RUN(test_create_without_forget);
	RUN(test_fork_child_release_held);
	RUN(test_fork_child_scan);
	RUN(test_wait_rules);
	RUN(test_wait_default_deadline);
	RUN(test_copy);
	RUN(test_lifetime);
	RUN(test_errmsg_race);
	RUN(test_lock_order);
	RUN(test_chan_alloc);
	run_listed(only, hk_fn, sizeof(hk_fn) / sizeof(*hk_fn), NAMES_OF(HK_TESTS));
}

int
main(void)
{
	const char *only = getenv("NVRM_TEST_ONLY");

	default_copy_on_graphics = nvrm_fake_chan_ops.copy_on_graphics;
	run_queue_tests(only);
	run_semantic_tests(only);
	run_review_tests(only);
	return (t_done("chan_test"));
}
