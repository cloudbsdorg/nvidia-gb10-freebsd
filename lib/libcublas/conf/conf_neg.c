/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The negative cases of cublas-conf: every GEMM entry point called with one
 * argument made wrong.  Each case names the status the entry point must
 * answer, and the output must be as the case left it: a refused call writes
 * nothing, and so does a call with an empty product.
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "conf.h"

#define NEG_M 4
#define NEG_N 5
#define NEG_K 6
#define NEG_LD 8
#define NEG_ELEMS (NEG_LD * NEG_LD)
#define NEG_BATCH 2
/* Every buffer holds all the batch members of the strided forms. */
#define NEG_BYTES (NEG_BATCH * NEG_ELEMS * sizeof(float))
#define POISON 0x5au

/* The cases, one string each: name, the entry points it applies to
 * (a: all, x: the extended forms, b: the batched forms), the status
 * wanted (N not initialized, I invalid value, S not supported, O success)
 * and the changes to the valid call, field=value separated by commas, a
 * value of null clearing a pointer.  The status of a call that must not
 * write anything is checked with the output. */
static const char *const cases[] = {
	"null handle|a|N|h=null",
	"m < 0|a|I|m=-1",
	"n < 0|a|I|n=-1",
	"k < 0|a|I|k=-1",
	"lda < m (op N)|a|I|lda=3",
	"lda < k (op T)|a|I|ta=OP_T,lda=5",
	"ldb < k (op N)|a|I|ldb=5",
	"ldb < n (op T)|a|I|tb=OP_T,ldb=4",
	"ldc < m|a|I|ldc=3",
	"transa out of range|a|I|ta=NO_SUCH",
	"transb out of range|a|I|tb=-1",
	"alpha null|a|I|alpha=null",
	"beta null|a|I|beta=null",
	"A null|a|I|A=null,Aarr=null",
	"B null|a|I|B=null,Barr=null",
	"C null|a|I|C=null,Carr=null",
	"batchCount < 0|b|I|batch=-1",
	"A type 64F|x|S|at=R_64F",
	"C type 8I|x|S|ct=R_8I",
	"B type unknown|x|S|bt=NO_SUCH",
	"A 16F with B 32F|x|S|at=R_16F",
	"compute 64F|x|S|compute=C_64F",
	"compute 16F with 32F types|x|S|compute=C_16F",
	"compute type unknown|x|S|compute=NO_SUCH",
	"algorithm unknown|x|I|algo=NO_SUCH",
	"m == 0 is a no-op|a|O|m=0",
	"n == 0 is a no-op|a|O|n=0",
	"batchCount == 0 is a no-op|b|O|batch=0"
};
#define NCASES ((int)(sizeof(cases) / sizeof(cases[0])))

typedef struct field {
	const char *name;
	size_t off;
} field;
#define FIELD_INTS ((int)(sizeof(int_fields) / sizeof(int_fields[0])))
#define FIELD_PTRS ((int)(sizeof(ptr_fields) / sizeof(ptr_fields[0])))
#define OFF(f) offsetof(conf_call, f)
static const field int_fields[] = {
	{ "ta", OFF(ta) }, { "tb", OFF(tb) }, { "m", OFF(m) },
	{ "n", OFF(n) }, { "k", OFF(k) }, { "lda", OFF(lda) },
	{ "ldb", OFF(ldb) }, { "ldc", OFF(ldc) }, { "at", OFF(at) },
	{ "bt", OFF(bt) }, { "ct", OFF(ct) }, { "compute", OFF(compute) },
	{ "algo", OFF(algo) }, { "batch", OFF(batch) }
};
static const field ptr_fields[] = {
	{ "h", OFF(h) }, { "alpha", OFF(alpha) }, { "beta", OFF(beta) },
	{ "A", OFF(A) }, { "B", OFF(B) }, { "C", OFF(C) },
	{ "Aarr", OFF(Aarr) }, { "Barr", OFF(Barr) }, { "Carr", OFF(Carr) }
};

/* The names a value of a case may take: the constants of the reference
 * and a value no enum has. */
#define NO_SUCH_VALUE 12345
typedef struct named {
	const char *name;
	int value;
} named;
static const named values[] = {
	{ "OP_T", CUBLAS_OP_T }, { "R_64F", CUDA_R_64F },
	{ "R_16F", CUDA_R_16F }, { "R_8I", CUDA_R_8I },
	{ "C_64F", CUBLAS_COMPUTE_64F }, { "C_16F", CUBLAS_COMPUTE_16F },
	{ "NO_SUCH", NO_SUCH_VALUE }
};

/* The value of a word of a case: a name, else a number. */
static int
value_of(const char *word)
{
	size_t i;

	for (i = 0; i < sizeof(values) / sizeof(values[0]); i++)
		if (strcmp(values[i].name, word) == 0)
			return (values[i].value);
	return (atoi(word));
}

/* The offset of a field by name, or (size_t)-1. */
static size_t
field_offset(const field *list, int count, const char *name)
{
	int i;

	for (i = 0; i < count; i++)
		if (strcmp(list[i].name, name) == 0)
			return (list[i].off);
	return ((size_t)-1);
}

/* Apply "field=value,field=value" to a call; 0 when a field is unknown. */
static int
apply_changes(conf_call *c, const char *spec)
{
	char copy[CONF_FIRST_LEN], *save = NULL, *item;

	snprintf(copy, sizeof(copy), "%s", spec);
	for (item = strtok_r(copy, ",", &save); item != NULL;
	    item = strtok_r(NULL, ",", &save)) {
		char *eq = strchr(item, '=');
		size_t off;

		if (eq == NULL)
			return (0);
		*eq++ = '\0';
		off = field_offset(ptr_fields, FIELD_PTRS, item);
		if (off != (size_t)-1 && strcmp(eq, "null") == 0) {
			memset((char *)c + off, 0, sizeof(void *));
			continue;
		}
		off = field_offset(int_fields, FIELD_INTS, item);
		if (off == (size_t)-1)
			return (0);
		*(int *)(void *)((char *)c + off) = value_of(eq);
	}
	return (1);
}

/* One case split into its four parts; 0 when the row is malformed. */
typedef struct neg_case {
	char name[CONF_FIRST_LEN];
	char forms;
	cublasStatus_t want;
	char changes[CONF_FIRST_LEN];
} neg_case;

static int
neg_parse(const char *row, neg_case *nc)
{
	char copy[CONF_FIRST_LEN], *save = NULL;
	char *name, *forms, *want, *changes;

	snprintf(copy, sizeof(copy), "%s", row);
	name = strtok_r(copy, "|", &save);
	forms = strtok_r(NULL, "|", &save);
	want = strtok_r(NULL, "|", &save);
	changes = strtok_r(NULL, "|", &save);
	if (changes == NULL)
		return (0);
	snprintf(nc->name, sizeof(nc->name), "%s", name);
	snprintf(nc->changes, sizeof(nc->changes), "%s", changes);
	nc->forms = forms[0];
	nc->want = want[0] == 'N' ? CUBLAS_STATUS_NOT_INITIALIZED :
	    want[0] == 'I' ? CUBLAS_STATUS_INVALID_VALUE :
	    want[0] == 'S' ? CUBLAS_STATUS_NOT_SUPPORTED :
	    CUBLAS_STATUS_SUCCESS;
	return (1);
}

/* Whether the case applies to the entry point. */
static int
applies(char forms, int entry)
{
	return (forms == 'a' || (forms == 'x' && conf_entry_is_ex(entry)) ||
	    (forms == 'b' && conf_entry_is_batched(entry)));
}

/* The memory of the cases: three matrices and the pointer arrays over
 * them, every byte of the output poisoned, so a write shows. */
typedef struct fixture {
	unsigned char poison[NEG_BYTES];
	void *abuf, *bbuf, *cbuf[NEG_BATCH];
	void *aarr, *barr, *carr;
	float alpha, beta;
} fixture;

static void *
put_pointers(const conf_ctx *ctx, void *const *ptrs)
{
	void *dev = ctx->mem.alloc(NEG_BATCH * sizeof(void *));

	ctx->mem.put(dev, ptrs, NEG_BATCH * sizeof(void *));
	return (dev);
}

static void
fixture_make(const conf_ctx *ctx, fixture *f)
{
	void *a[NEG_BATCH], *b[NEG_BATCH], *c[NEG_BATCH];
	int i;

	f->alpha = 1.0f;
	f->beta = 0.0f;
	memset(f->poison, POISON, sizeof(f->poison));
	f->abuf = ctx->mem.alloc(sizeof(f->poison));
	f->bbuf = ctx->mem.alloc(sizeof(f->poison));
	ctx->mem.put(f->abuf, f->poison, sizeof(f->poison));
	ctx->mem.put(f->bbuf, f->poison, sizeof(f->poison));
	for (i = 0; i < NEG_BATCH; i++) {
		f->cbuf[i] = ctx->mem.alloc(sizeof(f->poison));
		ctx->mem.put(f->cbuf[i], f->poison, sizeof(f->poison));
		a[i] = f->abuf;
		b[i] = f->bbuf;
		c[i] = f->cbuf[i];
	}
	f->aarr = put_pointers(ctx, a);
	f->barr = put_pointers(ctx, b);
	f->carr = put_pointers(ctx, c);
}

static void
fixture_free(const conf_ctx *ctx, fixture *f)
{
	int i;

	for (i = 0; i < NEG_BATCH; i++)
		ctx->mem.release(f->cbuf[i]);
	ctx->mem.release(f->aarr);
	ctx->mem.release(f->barr);
	ctx->mem.release(f->carr);
	ctx->mem.release(f->abuf);
	ctx->mem.release(f->bbuf);
}

/* The valid call every case starts from. */
static void
base_call(const conf_ctx *ctx, fixture *f, int entry, conf_call *base)
{
	memset(base, 0, sizeof(*base));
	base->entry = entry;
	base->h = ctx->handle;
	base->m = NEG_M;
	base->n = NEG_N;
	base->k = NEG_K;
	base->lda = base->ldb = base->ldc = NEG_LD;
	base->alpha = &f->alpha;
	base->beta = &f->beta;
	base->A = f->abuf;
	base->B = f->bbuf;
	base->C = f->cbuf[0];
	base->Aarr = f->aarr;
	base->Barr = f->barr;
	base->Carr = f->carr;
	base->at = base->bt = base->ct = CUDA_R_32F;
	base->compute = CUBLAS_COMPUTE_32F;
	base->algo = CUBLAS_GEMM_DEFAULT;
	base->sa = base->sb = base->sc = NEG_ELEMS;
	base->batch = NEG_BATCH;
}

/* Whether the outputs are still the poison. */
static int
outputs_untouched(const conf_ctx *ctx, const fixture *f)
{
	unsigned char back[sizeof(f->poison)];
	int j;

	for (j = 0; j < NEG_BATCH; j++) {
		ctx->mem.get(back, f->cbuf[j], sizeof(back));
		if (memcmp(back, f->poison, sizeof(back)) != 0)
			return (0);
	}
	return (1);
}

void
conf_run_gemm_negative(conf_ctx *ctx, int entry)
{
	fixture f;
	conf_call base;
	int i;

	fixture_make(ctx, &f);
	base_call(ctx, &f, entry, &base);
	for (i = 0; i < NCASES; i++) {
		conf_call c = base;
		neg_case nc;
		cublasStatus_t st;
		int untouched;

		if (!neg_parse(cases[i], &nc)) {
			conf_record(ctx, entry, 0, "case row %d is malformed", i);
			continue;
		}
		if (!applies(nc.forms, entry))
			continue;
		if (!apply_changes(&c, nc.changes)) {
			conf_record(ctx, entry, 0, "%s: unknown field", nc.name);
			continue;
		}
		st = conf_invoke(ctx, &c);
		ctx->mem.sync();
		untouched = outputs_untouched(ctx, &f);
		conf_record(ctx, entry, st == nc.want && untouched,
		    "%s: status %s (%d), want %s (%d)%s", nc.name,
		    conf_status_name(st), (int)st, conf_status_name(nc.want),
		    (int)nc.want, untouched ? "" : ", output written");
	}
	fixture_free(ctx, &f);
}
