#!/bin/sh
# Copyright (c) 2026 REVYTECH, Inc.
# SPDX-License-Identifier: BSD-3-Clause
#
# pageimport_test.sh, part 2 of 3: controls
# Sourced by pageimport_test.sh; not a program of its own.
#

cc_prog() {
	# cc_prog <header-dir> <out>
	cc -std=c99 -Wall -Wextra -Wno-unused-parameter -Werror -O1 -I"$1" -o "$2" "$TESTROOT/pi_test.c" 2> "$TESTROOT/cc.err"
}

mkdir -p "$TESTROOT/good"
cp "$HEADER" "$TESTROOT/good/nv_pageimport.h"
if cc_prog "$TESTROOT/good" "$TESTROOT/pi_good"; then
	ok "the test program compiles against the header (-Wall -Wextra -Werror)"
else
	fail "the test program does not compile: $(head -5 "$TESTROOT/cc.err" | tr '\n' ' ')"
	echo "pageimport_test: FAIL (passed $PASSED, failed $FAILED)"
	exit 1
fi

if "$TESTROOT/pi_good" > "$TESTROOT/good.out" 2>&1; then
	ok "every conversion, balance and SGT check passes ($(grep -c '^ok' "$TESTROOT/good.out") checks)"
else
	fail "the header fails its own tests:"
	grep '^FAIL' "$TESTROOT/good.out" | head -20
fi

# --- controls: each mutant of the header must fail the program ------------
# mutate <name> <sed-script>: apply the script to a copy of the header, make
# sure the copy differs, build the program against it and expect a failure.
mutate() {
	_n=$1
	_d="$TESTROOT/m-$_n"
	mkdir -p "$_d"
	sed -e "$2" "$HEADER" > "$_d/nv_pageimport.h"
	if cmp -s "$HEADER" "$_d/nv_pageimport.h"; then
		fail "control $_n: the mutation did not change the header (stale test)"
		return
	fi
	if ! cc_prog "$_d" "$_d/prog"; then
		fail "control $_n: the mutant does not compile: $(head -3 "$TESTROOT/cc.err" | tr '\n' ' ')"
		return
	fi
	if "$_d/prog" > "$_d/out" 2>&1; then
		fail "control $_n: the mutant PASSED - the test cannot see this defect"
	else
		ok "control $_n: the mutant is caught ($(grep -c '^FAIL' "$_d/out") checks fail)"
	fi
}

mutate no-overflow-check       's/if (segs\[i\].length > size - sum)/if (0)/'
mutate no-oversize-limit       's/if (size > NVPI_MAX_BYTES)/if (0)/'
mutate no-offset-check         's/if (segs\[i\].offset != 0)/if (0)/'
mutate no-sum-check            's/if (sum != size)/if (0)/'
mutate no-ram-check            's/if (pg == NULL)/if (0)/'
mutate no-page-check           's/if (segs\[i\].first == NULL)/if (0)/'
mutate no-capacity-check       's/if (cap < total)/if (0)/'
mutate no-rollback             's/while (i-- > 0)/while (0)/'
mutate unwire-is-noop          's/ops->unwire(ctx, pages\[k\]);/;/'
mutate register-fills-nothing  's/phys_out\[i\] = ops->phys(ctx, d->pages\[i\]);/;/'
mutate register-skips-count    's/d->count != page_count/0/'
mutate register-skips-magic    's/d->magic != NVPI_DESC_MAGIC)$/0)/'
mutate import-skips-validation 's/if (!nvpi_desc_ok(d))$/if (0)/'
mutate release-never-called    's/\td->release(d->ctx);/\t;/'
mutate release-without-hold-counts 's/		if (h <= 0)/		if (0)/'
mutate held-is-a-flag          's/__atomic_add_fetch(&d->held, 1, __ATOMIC_SEQ_CST);/d->held = 1;/'
mutate import-does-not-mark-held 's/^	__atomic_add_fetch(&d->held, 1, __ATOMIC_SEQ_CST);$/	;/'
mutate hold-never-called       's/if (d->hold(d->ctx) != 0)/if (0)/'
mutate register-wires-nothing  's/rc = nvpi_wire_mode(d->pages, d->count, ops, ctx, d->imported != 0);/rc = NVPI_OK;/'
mutate register-always-first-wire-rule 's/nvpi_wire_mode(d->pages, d->count, ops, ctx, d->imported != 0)/nvpi_wire_mode(d->pages, d->count, ops, ctx, 0)/'
mutate register-ignores-imported-flag 's/nvpi_wire_mode(d->pages, d->count, ops, ctx, d->imported != 0)/nvpi_wire_mode(d->pages, d->count, ops, ctx, 1)/'
mutate rewire-ignores-fictitious 's/if (!(rewire ? ops->rewire_ok(ctx, pages\[i\]) :/if (!(rewire ? 1 :/'
mutate claimable-ignores-object 's/return (is_managed_ram \&\& !is_fictitious \&\& !has_object);/return (is_managed_ram \&\& !is_fictitious);/'
mutate claimable-ignores-fictitious 's/return (is_managed_ram \&\& !is_fictitious \&\& !has_object);/return (is_managed_ram \&\& !has_object);/'
mutate claimable-ignores-ram   's/return (is_managed_ram \&\& !is_fictitious \&\& !has_object);/return (!is_fictitious \&\& !has_object);/'
mutate dirty-unbusies-foreign-lock 's/^\tif (busied)$/\tif (busied || !obj)/'
mutate dirty-budget-cap-plus-one 's/\*budget > 0 \&\&/*budget >= 0 \&\&/'
mutate dirty-budget-cap-minus-one 's/\*budget > 0 \&\&/*budget > 1 \&\&/'
mutate dirty-spins-without-object 's/obj = o->has_object(ctx, page);/obj = 1;/'
mutate recheck-before-busy 's/if (ops->try_busy(ctx, pages\[i\]) != 0) {/if (!(rewire ? ops->rewire_ok(ctx, pages[i]) : ops->claimable(ctx, pages[i]))) { rc = NVPI_PAGE_CHANGED; goto undo; } if (ops->try_busy(ctx, pages[i]) != 0) {/'
mutate dirty-fallback-uncounted 's/act = NVPI_DIRTY_FALLBACK;/;/'
mutate dirty-never-unbusies    's/^\t\to->unbusy(ctx, page);$/\t\t;/'
mutate dirty-needs-busy-to-dirty 's/^\tif (act == NVPI_DIRTY_DO)$/\tif (act == NVPI_DIRTY_DO \&\& busied)/'
mutate wire-unbusies-foreign-busy 's/^\t\tif (ops->try_busy(ctx, pages\[i\]) != 0) {$/\t\tif (ops->try_busy(ctx, pages[i]) != 0) { ops->unbusy(ctx, pages[i]);/'
mutate messages-duplicated     's/"out of memory"/"empty buffer"/'
mutate life-ignores-held       's/if (l == NULL || l->held || l->hold == NULL/if (l == NULL || l->hold == NULL/'
mutate gate-drop-sets-one      's/__atomic_sub_fetch(&g->holds, 1, __ATOMIC_SEQ_CST);/__atomic_store_n(\&g->holds, 1, __ATOMIC_SEQ_CST);/'
mutate gate-quiesce-ignores-holds 's/if (__atomic_load_n(&g->holds, __ATOMIC_SEQ_CST) > 0 ||/if (0 ||/'
mutate release-reads-descriptor-after 's/^\tg = d->gate;.*$/\tg = NULL;/;s/^\td->release(d->ctx);$/\td->release(d->ctx); g = d->gate;/'
mutate gate-keep-is-ignored    's/\t    __atomic_load_n(&g->kept, __ATOMIC_SEQ_CST))/\t    0)/'
mutate gate-keep-sets-nothing  's/__atomic_store_n(&g->kept, 1, __ATOMIC_SEQ_CST);/;/'
mutate gate-quiesce-never-closes 's/__atomic_store_n(&g->closing, 1, __ATOMIC_SEQ_CST);/;/'
mutate gate-hold-ignores-closing 's/if (__atomic_load_n(&g->closing, __ATOMIC_SEQ_CST))/if (0)/'
mutate gate-hold-not-counted   's/__atomic_add_fetch(&g->holds, 1, __ATOMIC_SEQ_CST);/;/'
mutate gate-counts-down-before-release 's/^\td->release(d->ctx);$/\tif (g != NULL) nvpi_gate_drop(g); d->release(d->ctx); g = NULL;/'
mutate gate-refused-hold-imports 's/if (d->hold(d->ctx) != 0)/if (d->hold(d->ctx) != 0 \&\& 0)/'
mutate wire-no-recheck         's/ops->claimable(ctx, pages\[i\])/1/'
mutate wire-no-busy            's/if (ops->try_busy(ctx, pages\[i\]) != 0) {/if (0) {/'
mutate busy-reported-as-changed 's/rc = NVPI_PAGE_BUSY;/rc = NVPI_PAGE_CHANGED;/'
mutate wire-leaves-busy        's/^\t\tops->unbusy(ctx, pages\[i\]);$/\t\t;/'
mutate wire-no-wire-fail-unbusy 's/if (ops->wire(ctx, pages\[i\]) != 0) {/if (0) {/'
mutate dirty-always            's/return (all_valid ? NVPI_DIRTY_DO : NVPI_DIRTY_REFUSE);/return (NVPI_DIRTY_DO);/'
mutate dirty-no-object-check   's/if (!has_object)/if (0)/'
mutate dirty-refuse-is-skip     's/NVPI_DIRTY_DO : NVPI_DIRTY_REFUSE/NVPI_DIRTY_DO : NVPI_DIRTY_SKIP/'
mutate array-cap-plus-one      's/count <= NVPI_MAX_BYTES \/ page_size/count <= NVPI_MAX_BYTES \/ page_size + 1/'
mutate array-cap-minus-one     's/count <= NVPI_MAX_BYTES \/ page_size/count < NVPI_MAX_BYTES \/ page_size/'
mutate array-accepts-zero      's/page_size == 0 || count == 0/page_size == 0/'
mutate no-index0-check         's/if (j == 0 \&\& pg != segs\[i\].first)/if (0)/'
mutate index0-check-every-page 's/if (j == 0 \&\& pg != segs\[i\].first)/if (pg != segs[i].first)/'
mutate life-never-takes        's/^\tl->hold(l->ctx);$/\t;/'
mutate life-never-drops        's/^\tl->release(l->ctx);$/\t;/'
mutate life-drops-twice        's/^\tl->held = 0;$/\t;/'

