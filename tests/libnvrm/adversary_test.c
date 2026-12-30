#include <sys/types.h>
#include <sys/wait.h>

#include <inttypes.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <nvrm/nvrm_chan.h>

#include "nvtypes.h"
#include "class/cl906f.h"
#include "class/clc86f.h"
#include "nvmisc.h"

#include "nvrm_internal.h"
#include "nvrm_barrier.h"
#include "nvrm_methods.h"
#include "nvrm_fake.h"
#include "t.h"
#include "fault_calloc.h"

#include "chan_test/chan_test_support.h"
#include "chan_test/chan_test_support_chan.h"

static unsigned
chan_error(nvrm_chan *ch)
{
	nvrm_chan_status st = { .size = sizeof(st) };

	(void)nvrm_chan_status_get(ch, &st);
	return ((unsigned)st.error);
}

/* A program that is wrong gets a fault, not a result: each case below is a
 * mistake a real program can make; the fake should refuse it as a card does. */
static void
adv_copy(const char *what, nvrm_client *cl, test_buf *pb, uint64_t in,
    uint64_t out, uint32_t length, uint32_t want_error)
{
	nvrm_submit_result r = { .size = sizeof(r) };
	nvrm_gp_entry e;
	nvrm_chan *ch;
	nvrm_chan_params p = { .engines = NVRM_ENG_COPY, .entries = 8 };
	unsigned pos;
	nvrm_fake_chan_counts_t c;

	CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
	put_inc(pb, 0, 4, NVRM_MTHD_SET_OBJECT, 1);
	put_word(pb, 1, NVRM_FAKE_CLASS_COPY);
	pos = put_copy_frame(pb, 2, &(copy_frame){ .in = in, .out = out,
	    .pitch_in = length, .pitch_out = length, .length = length,
	    .lines = 1, .launch = LAUNCH_PIPELINED_PITCH });
	e = (nvrm_gp_entry){ .va = pb->va, .dwords = pos };
	CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
	CHECK_EQ(nvrm_fake_chan_step(ch, 1), NVRM_OK);
	c = nvrm_fake_chan_counts(ch);
	printf("%s: copies=%d bytes=%d error=%u\n", what, (int)c.copies,
	    (int)c.bytes_copied, chan_error(ch));
	check_dead(ch, want_error);
	nvrm_chan_destroy(ch);
}

int
main(void)
{
	nvrm_client *cl;
	test_buf pb, src, dst, gone, tail, hole;

	setup();
	cl = open_client();
	nvrm_fake_chan_manual(1);
	CHECK_EQ(buf_init(cl, &pb, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &src, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &dst, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &gone, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &tail, 4096), NVRM_OK);
	CHECK_EQ(buf_init(cl, &hole, 4096), NVRM_OK);
	CHECK_EQ(nvrm_mem_unmap_gpu(hole.mem, hole.va), NVRM_OK);
	printf("va pb %#jx src %#jx dst %#jx gone %#jx tail %#jx\n", (uintmax_t)pb.va, (uintmax_t)src.va, (uintmax_t)dst.va, (uintmax_t)gone.va, (uintmax_t)tail.va);
	memset(src.cpu, 0x5a, 4096);
	adv_copy("past end of destination", cl, &pb, src.va, tail.va, 8192,
	    NVRM_FAKE_CHAN_ERR_MMU);
	adv_copy("past end of source", cl, &pb, tail.va + 2048, dst.va, 4096,
	    NVRM_FAKE_CHAN_ERR_MMU);
	adv_copy("source runs into an unmapped page", cl, &pb, tail.va + 2048, dst.va,
	    4096, NVRM_FAKE_CHAN_ERR_MMU);
	adv_copy("destination runs into an unmapped page", cl, &pb, src.va, tail.va + 2048,
	    4096, NVRM_FAKE_CHAN_ERR_MMU);
	adv_copy("source 8192 from tail", cl, &pb, tail.va, dst.va, 8192,
	    NVRM_FAKE_CHAN_ERR_MMU);
	adv_copy("source 4096 from tail+1", cl, &pb, tail.va + 1, dst.va, 4096,
	    NVRM_FAKE_CHAN_ERR_MMU);
	adv_copy("unmapped source", cl, &pb, 0x7000000, dst.va, 64,
	    NVRM_FAKE_CHAN_ERR_MMU);
	adv_copy("unmapped destination", cl, &pb, src.va, 0x7000000, 64,
	    NVRM_FAKE_CHAN_ERR_MMU);
	CHECK_EQ(nvrm_mem_unmap_gpu(gone.mem, gone.va), NVRM_OK);
	adv_copy("destination unmapped after use", cl, &pb, src.va, gone.va, 64,
	    NVRM_FAKE_CHAN_ERR_MMU);
	{
		nvrm_submit_result r = { .size = sizeof(r) };
		nvrm_gp_entry e;
		nvrm_chan *ch;
		nvrm_chan_params p = { .engines = NVRM_ENG_COPY, .entries = 8 };
		uint32_t classes[] = { 0xc7b5, 0xc5b5, 0xa0b5 };

		for (unsigned i = 0; i < 3; i++) {
			CHECK_EQ(nvrm_chan_create(cl, &p, &ch), NVRM_OK);
			e = put_bound_copy(&pb, classes[i], &src, &dst);
			CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
			CHECK_EQ(nvrm_fake_chan_step(ch, 1), NVRM_OK);
			printf("class %#x bound: copies=%d error=%u\n", classes[i],
			    (int)nvrm_fake_chan_counts(ch).copies, chan_error(ch));
			CHECK(chan_error(ch) != 0);
			nvrm_chan_destroy(ch);
		}
	}
	{
		nvrm_submit_result r = { .size = sizeof(r) };
		nvrm_gp_entry e;
		nvrm_chan *ch;
		nvrm_fake_chan_counts_t c;

		ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
		/* an unmodelled method of the compute subchannel, no bind */
		put_inc(&pb, 0, 1, 0x1f00, 1);
		put_word(&pb, 1, 0x1234);
		e = (nvrm_gp_entry){ .va = pb.va, .dwords = 2 };
		CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
		CHECK_EQ(nvrm_fake_chan_step(ch, 1), NVRM_OK);
		c = nvrm_fake_chan_counts(ch);
		printf("unmodelled compute method, nothing bound: ignored=%d error=%u\n",
		    (int)c.ignored, chan_error(ch));
		CHECK(chan_error(ch) != 0);
		nvrm_chan_destroy(ch);
		ch = make_chan(cl, NVRM_ENG_COMPUTE, 8);
		/* a method on a subchannel nothing was ever bound to */
		put_inc(&pb, 0, 6, 0x0100, 1);
		put_word(&pb, 1, 0x1);
		e = (nvrm_gp_entry){ .va = pb.va, .dwords = 2 };
		CHECK_EQ(nvrm_chan_submit(ch, &e, 1, NULL, &r), NVRM_OK);
		CHECK_EQ(nvrm_fake_chan_step(ch, 1), NVRM_OK);
		c = nvrm_fake_chan_counts(ch);
		printf("method on a subchannel with no object: ignored=%d error=%u\n",
		    (int)c.ignored, chan_error(ch));
		CHECK(chan_error(ch) != 0);
		nvrm_chan_destroy(ch);
	}
	return (t_done("adversary"));
}
