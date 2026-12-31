/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * The calls of basalt (the LLM runtime) with the types, modes and attributes it uses, on the host backend, as basalt
 * makes them: every case is expected to be accepted, and a case that is not is a gap of the library, written as a line "gap".
 * Each GEMM is checked bit for bit against a reference that adds in the order of the library: one thread for each cell, the products
 * in ascending order of the shared index with one fused multiply-add each (the single precision sum of the 16-bit types too), so that
 * the same row has the same bits at every width and cut, and cublasGemmEx and cublasLtMatmul give the same bits.  A faster kernel can
 * come in only if it keeps that order or is chosen by name.
 *
 *   basalt_calls_test LIBCUBLASLT LIBCUBLAS      (run with CUBLAS_NATIVE_BACKEND=host)
 */
#include <dlfcn.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <cublasLt.h>
#include <cublas_v2.h>

static int gaps;
static const char *const names[] = { "SUCCESS", "NOT_INITIALIZED", "ALLOC_FAILED", "INVALID_VALUE", "ARCH_MISMATCH", "MAPPING_ERROR",
	"EXECUTION_FAILED", "INTERNAL_ERROR", "NOT_SUPPORTED", "LICENSE_ERROR" };

static const char *
status_name(cublasStatus_t s)
{
	return ((unsigned)s < sizeof(names) / sizeof(names[0]) ? names[s] : "OTHER");
}

static void
expect(cublasStatus_t got, const char *call, const char *what)
{
	if (got == CUBLAS_STATUS_SUCCESS) {
		printf("ok   %-34s %s\n", call, what);
		return;
	}
	printf("gap  %-34s %s: %s (%d)\n", call, what, status_name(got), (int)got);
	gaps++;
}

static void
check(int ok, const char *call, const char *what)
{
	printf("%s %-34s %s\n", ok ? "ok  " : "gap ", call, what);
	gaps += !ok;
}

/* 16-bit formats by their bits, the way the library reads them. */
static uint16_t
to_half(float f)
{
	uint32_t x;
	uint32_t sign, exp, mant;
	int he;

	memcpy(&x, &f, sizeof(x));
	sign = (x >> 16) & 0x8000u;
	exp = (x >> 23) & 0xff;
	mant = x & 0x7fffffu;
	he = (int)exp - 127 + 15;
	if (exp == 0 || he <= 0)
		return ((uint16_t)sign);
	if (he >= 31)
		return ((uint16_t)(sign | 0x7bffu));
	return ((uint16_t)(sign | ((uint32_t)he << 10) | (mant >> 13)));
}

static float
from_half(uint16_t h)
{
	uint32_t sign = ((uint32_t)h & 0x8000u) << 16, exp = (h >> 10) & 0x1f, mant = h & 0x3ffu, bits;
	float v;

	if (exp == 0) {
		v = (float)mant * 5.9604644775390625e-8f;
		return (sign ? -v : v);
	}
	bits = sign | ((exp + 127 - 15) << 23) | (mant << 13);
	memcpy(&v, &bits, sizeof(v));
	return (v);
}

static uint16_t
to_bf16(float f)
{
	uint32_t x;

	memcpy(&x, &f, sizeof(x));
	return ((uint16_t)((x + 0x7fffu + ((x >> 16) & 1u)) >> 16));
}

static float
from_bf16(uint16_t b)
{
	uint32_t x = (uint32_t)b << 16;
	float v;

	memcpy(&v, &x, sizeof(v));
	return (v);
}

struct kind {
	const char *name;
	cudaDataType type;
	size_t size;
};
static const struct kind K32 = { "32F", CUDA_R_32F, 4 }, K16 = { "16F", CUDA_R_16F, 2 }, KBF = { "16BF", CUDA_R_16BF, 2 };

static float
get(const struct kind *k, const void *p, size_t i)
{
	if (k->type == CUDA_R_16F)
		return (from_half(((const uint16_t *)p)[i]));
	if (k->type == CUDA_R_16BF)
		return (from_bf16(((const uint16_t *)p)[i]));
	return (((const float *)p)[i]);
}

static void
put(const struct kind *k, void *p, size_t i, float v)
{
	if (k->type == CUDA_R_16F)
		((uint16_t *)p)[i] = to_half(v);
	else if (k->type == CUDA_R_16BF)
		((uint16_t *)p)[i] = to_bf16(v);
	else
		((float *)p)[i] = v;
}

static uint32_t seed = 12345;
static float
rnd(void)
{
	seed = seed * 1664525u + 1013904223u;
	return ((float)((int)(seed >> 9) - (1 << 22)) / (float)(1 << 22));
}

/* One GEMM problem: A is op(A) m x k, B op(B) k x n, C m x n, column-major with leading dimensions that are larger than needed. */
struct gemm {
	const struct kind *a, *c;
	int m, n, k, ta, tb, lda, ldb, ldc;
	size_t stride_a, stride_b, stride_c;
	int batch;
	void *A, *B, *C0;
};

static size_t
at(int row, int col, int ld, int trans)
{
	return (trans ? (size_t)col + (size_t)row * (size_t)ld : (size_t)row + (size_t)col * (size_t)ld);
}

struct shape {
	const struct kind *a, *c;
	int m, n, k, ta, tb, pad, batch, smalls;
};

static void
make_geometry(struct gemm *g, const struct shape *s)
{
	size_t arows = s->ta ? (size_t)s->k : (size_t)s->m, acols = s->ta ? (size_t)s->m : (size_t)s->k;
	size_t brows = s->tb ? (size_t)s->n : (size_t)s->k, bcols = s->tb ? (size_t)s->k : (size_t)s->n;

	memset(g, 0, sizeof(*g));
	g->a = s->a; g->c = s->c; g->m = s->m; g->n = s->n; g->k = s->k; g->ta = s->ta; g->tb = s->tb; g->batch = s->batch;
	g->lda = (int)arows + s->pad; g->ldb = (int)brows + s->pad; g->ldc = s->m + s->pad;
	g->stride_a = s->smalls ? (size_t)s->k : (size_t)g->lda * acols;
	g->stride_b = (size_t)g->ldb * bcols;
	g->stride_c = (size_t)g->ldc * (size_t)s->n;
	if (s->batch > 1 && s->smalls) {
		/* heads interleaved: the leading dimension is the width of all the heads, the stride one head */
		g->lda = s->m * s->batch + s->pad; g->stride_a = (size_t)s->m;
	}
}

static void
fill(const struct kind *k, void *p, size_t n)
{
	for (size_t i = 0; i < n; i++)
		put(k, p, i, rnd());
}

static void
make(struct gemm *g, const struct shape *s)
{
	size_t acols = s->ta ? (size_t)s->m : (size_t)s->k, bcols = s->tb ? (size_t)s->k : (size_t)s->n;
	size_t na, nb, nc;

	make_geometry(g, s);
	na = (s->batch > 1 ? (size_t)(s->batch - 1) * g->stride_a : 0) + (size_t)g->lda * acols + 1;
	nb = (s->batch > 1 ? (size_t)(s->batch - 1) * g->stride_b : 0) + (size_t)g->ldb * bcols + 1;
	nc = (size_t)s->batch * g->stride_c + 1;
	g->A = calloc(na, s->a->size);
	g->B = calloc(nb, s->a->size);
	g->C0 = calloc(nc, s->c->size);
	fill(s->a, g->A, na);
	fill(s->a, g->B, nb);
	fill(s->c, g->C0, nc);
}

/* The reference: one cell, ascending order, one fused multiply-add for each product. */
static void
reference(const struct gemm *g, float alpha, float beta, int b, void *C)
{
	const char *A = (const char *)g->A + (size_t)b * g->stride_a * g->a->size;
	const char *B = (const char *)g->B + (size_t)b * g->stride_b * g->a->size;
	char *Cb = (char *)C + (size_t)b * g->stride_c * g->c->size;

	for (int j = 0; j < g->n; j++)
		for (int i = 0; i < g->m; i++) {
			float acc = 0.0f, out;
			size_t ci = (size_t)i + (size_t)j * (size_t)g->ldc;

			for (int p = 0; p < g->k; p++)
				acc = fmaf(get(g->a, A, at(i, p, g->lda, g->ta)), get(g->a, B, at(p, j, g->ldb, g->tb)), acc);
			out = alpha * acc;
			if (beta != 0.0f) {
				volatile float t = beta * get(g->c, Cb, ci);

				out += t;
			}
			put(g->c, Cb, ci, out);
		}
}

static int
same(const struct gemm *g, const void *x, const void *y)
{
	size_t n = (size_t)g->batch * g->stride_c * g->c->size;

	for (int b = 0; b < g->batch; b++)
		for (int j = 0; j < g->n; j++)
			for (int i = 0; i < g->m; i++) {
				size_t at_ = ((size_t)b * g->stride_c + (size_t)i + (size_t)j * (size_t)g->ldc) * g->c->size;

				if (memcmp((const char *)x + at_, (const char *)y + at_, g->c->size) != 0)
					return (0);
			}
	(void)n;
	return (1);
}

static cublasHandle_t blas;
static cublasLtHandle_t lt;

static cublasStatus_t
run_gemmex(const struct gemm *g, float alpha, float beta, int algo, void *C)
{
	return (cublasGemmEx(blas, g->ta ? CUBLAS_OP_T : CUBLAS_OP_N, g->tb ? CUBLAS_OP_T : CUBLAS_OP_N, g->m, g->n, g->k, &alpha,
	    g->A, g->a->type, g->lda, g->B, g->a->type, g->ldb, &beta, C, g->c->type, g->ldc, CUBLAS_COMPUTE_32F, (cublasGemmAlgo_t)algo));
}

static void
gemmex_case(const struct kind *a, const struct kind *c, int ta, int tb, int algo, int width)
{
	struct gemm g;
	char what[160];
	void *got, *want;
	float alpha = 1.0f, beta = 0.0f;
	cublasStatus_t s;

	make(&g, &(struct shape){ a, c, 9, width, 40, ta, tb, 3, 1, 0 });
	snprintf(what, sizeof(what), "%s,%s -> %s %c,%c algo %d width %d", a->name, a->name, c->name, ta ? 'T' : 'N', tb ? 'T' : 'N', algo, width);
	got = malloc((size_t)g.stride_c * c->size + 8);
	want = malloc((size_t)g.stride_c * c->size + 8);
	memcpy(got, g.C0, (size_t)g.stride_c * c->size);
	memcpy(want, g.C0, (size_t)g.stride_c * c->size);
	s = run_gemmex(&g, alpha, beta, algo, got);
	if (s != CUBLAS_STATUS_SUCCESS) {
		expect(s, "cublasGemmEx", what);
	} else {
		reference(&g, alpha, beta, 0, want);
		check(same(&g, got, want), "cublasGemmEx", what);
	}
	free(got); free(want); free(g.A); free(g.B); free(g.C0);
}




/* The same rows have the same bits at every width and cut: the 64-wide product and each narrower one, and the product cut in two
 * halves along the width, agree cell by cell (the property qwen4exp selects its algo by). */
static void
width_property(const struct kind *a)
{
	static const int widths[] = { 1, 7, 16, 17, 25, 32 }, cuts[] = { 1, 9, 31, 63 };
	struct gemm g;
	void *wide, *narrow;
	int bad = 0;
	float alpha = 1.0f, beta = 0.0f;
	char what[96];

	make(&g, &(struct shape){ a, &K32, 9, 64, 40, 1, 0, 3, 1, 0 });
	wide = malloc((size_t)g.stride_c * 4 + 8);
	narrow = malloc((size_t)g.stride_c * 4 + 8);
	memcpy(wide, g.C0, (size_t)g.stride_c * 4);
	run_gemmex(&g, alpha, beta, CUBLAS_GEMM_DEFAULT, wide);
	for (size_t w = 0; w < sizeof(widths) / sizeof(widths[0]); w++) {
		struct gemm h = g;

		h.n = widths[w];
		memcpy(narrow, g.C0, (size_t)g.stride_c * 4);
		run_gemmex(&h, alpha, beta, CUBLAS_GEMM_DEFAULT, narrow);
		bad += !same(&h, narrow, wide);
	}
	for (size_t c = 0; c < sizeof(cuts) / sizeof(cuts[0]); c++) {
		/* columns [cut, 64) alone: B and C start cut columns later */
		struct gemm h = g;
		size_t off = (size_t)cuts[c] * (size_t)g.ldb;

		h.n = 64 - cuts[c];
		h.B = (char *)g.B + off * a->size;
		memcpy(narrow, g.C0, (size_t)g.stride_c * 4);
		run_gemmex(&h, alpha, beta, CUBLAS_GEMM_DEFAULT, (char *)narrow + (size_t)cuts[c] * (size_t)g.ldc * 4);
		for (int j = cuts[c]; j < 64; j++)
			for (int i = 0; i < g.m; i++) {
				size_t ci = (size_t)i + (size_t)j * (size_t)g.ldc;

				bad += memcmp((char *)narrow + ci * 4, (char *)wide + ci * 4, 4) != 0;
			}
	}
	snprintf(what, sizeof(what), "%s,%s -> 32F: widths 1..64 and four cuts, same bits", a->name, a->name);
	check(bad == 0, "same rows at every width", what);
	free(wide); free(narrow); free(g.A); free(g.B); free(g.C0);
}

/* cublasGemmStridedBatchedEx: heads interleaved (ld = all the heads, stride = one head) or plain matrices. */
static void
batched_case(const struct kind *a, const struct kind *c, int ta, int tb, int smalls)
{
	struct gemm g;
	char what[160];
	float alpha = 1.0f, beta = 0.0f;
	void *got, *want;
	cublasStatus_t s;
	size_t bytes;

	make(&g, &(struct shape){ a, c, 8, 11, 40, ta, tb, 2, 3, smalls });
	snprintf(what, sizeof(what), "%s,%s -> %s %c,%c %s", a->name, a->name, c->name, ta ? 'T' : 'N', tb ? 'T' : 'N',
	    smalls ? "stride below one matrix" : "plain strides");
	bytes = ((size_t)g.batch * g.stride_c + 1) * c->size;
	got = malloc(bytes);
	want = malloc(bytes);
	memcpy(got, g.C0, bytes);
	memcpy(want, g.C0, bytes);
	s = cublasGemmStridedBatchedEx(blas, ta ? CUBLAS_OP_T : CUBLAS_OP_N, tb ? CUBLAS_OP_T : CUBLAS_OP_N, g.m, g.n, g.k, &alpha,
	    g.A, a->type, g.lda, (long long)g.stride_a, g.B, a->type, g.ldb, (long long)g.stride_b, &beta, got, c->type, g.ldc,
	    (long long)g.stride_c, g.batch, CUBLAS_COMPUTE_32F, CUBLAS_GEMM_DEFAULT);
	if (s != CUBLAS_STATUS_SUCCESS) {
		expect(s, "cublasGemmStridedBatchedEx", what);
	} else {
		for (int b = 0; b < g.batch; b++)
			reference(&g, alpha, beta, b, want);
		check(same(&g, got, want), "cublasGemmStridedBatchedEx", what);
	}
	free(got); free(want); free(g.A); free(g.B); free(g.C0);
}

/*
 * cublasLtMatmul as basalt calls it: COMPUTE_32F, scale 32F, TRANSA = T, TRANSB = N (also the other three), 16-bit A and B, C and D 32F
 * (also 16F, 16BF) the same buffer, no workspace, POINTER_MODE host or device.  One algo is taken from the heuristic of the first
 * width, copied by value, checked and run at every width of the probe list of hy4flash (1, 7, 16, 17, 25, 32, 64 up to 2048): split-K
 * 1, no reduction scheme, workspace zero, and the same bits as the reference, as cublasGemmEx and for every cut of the width.
 */
static const int lt_widths[] = { 1, 7, 16, 17, 25, 32, 64, 128, 256, 512, 1024, 2048 };

struct lt_layouts {
	cublasLtMatrixLayout_t a, b, c;
};

/* One Lt problem family: the descriptor, the preference and the algo of the first width. */
struct lt_family {
	cublasLtMatmulDesc_t desc;
	cublasLtMatmulPreference_t pref;
	cublasLtMatmulAlgo_t algo;
	int found;
	char kind[120];
};

static void
lt_open(struct lt_family *f, const struct kind *a, const struct kind *c, int ta, int tb, int device_mode)
{
	int op_a = ta ? CUBLAS_OP_T : CUBLAS_OP_N, op_b = tb ? CUBLAS_OP_T : CUBLAS_OP_N;
	int ptr = device_mode ? CUBLASLT_POINTER_MODE_DEVICE : CUBLASLT_POINTER_MODE_HOST;
	size_t maxws = 0;

	f->found = 0;
	snprintf(f->kind, sizeof(f->kind), "%s,%s -> %s %c,%c %s pointers", a->name, a->name, c->name, ta ? 'T' : 'N', tb ? 'T' : 'N',
	    device_mode ? "device" : "host");
	expect(cublasLtMatmulDescCreate(&f->desc, CUBLAS_COMPUTE_32F, CUDA_R_32F), "cublasLtMatmulDescCreate", f->kind);
	expect(cublasLtMatmulDescSetAttribute(f->desc, CUBLASLT_MATMUL_DESC_TRANSA, &op_a, sizeof(op_a)), "cublasLtMatmulDescSetAttribute", "TRANSA");
	expect(cublasLtMatmulDescSetAttribute(f->desc, CUBLASLT_MATMUL_DESC_TRANSB, &op_b, sizeof(op_b)), "cublasLtMatmulDescSetAttribute", "TRANSB");
	expect(cublasLtMatmulDescSetAttribute(f->desc, CUBLASLT_MATMUL_DESC_POINTER_MODE, &ptr, sizeof(ptr)), "cublasLtMatmulDescSetAttribute", "POINTER_MODE");
	expect(cublasLtMatmulPreferenceCreate(&f->pref), "cublasLtMatmulPreferenceCreate", "preference");
	expect(cublasLtMatmulPreferenceSetAttribute(f->pref, CUBLASLT_MATMUL_PREF_MAX_WORKSPACE_BYTES, &maxws, sizeof(maxws)),
	    "cublasLtMatmulPreferenceSetAttribute", "MAX_WORKSPACE_BYTES 0");
}

/* split-K 1 and no reduction scheme: what hy4flash asks of the algo it takes */
static void
lt_algo_config(const cublasLtMatmulAlgo_t *algo)
{
	unsigned split = 99, red = 99;
	int id = -1;
	size_t written = 0;

	expect(cublasLtMatmulAlgoConfigGetAttribute(algo, CUBLASLT_ALGO_CONFIG_ID, &id, sizeof(id), &written), "cublasLtMatmulAlgoConfigGetAttribute", "ID");
	expect(cublasLtMatmulAlgoConfigGetAttribute(algo, CUBLASLT_ALGO_CONFIG_SPLITK_NUM, &split, sizeof(split), &written), "cublasLtMatmulAlgoConfigGetAttribute", "SPLITK_NUM");
	expect(cublasLtMatmulAlgoConfigGetAttribute(algo, CUBLASLT_ALGO_CONFIG_REDUCTION_SCHEME, &red, sizeof(red), &written), "cublasLtMatmulAlgoConfigGetAttribute", "REDUCTION_SCHEME");
	check(split <= 1 && red == CUBLASLT_REDUCTION_SCHEME_NONE, "algo", "split-K 1 and no reduction scheme (hy4flash)");
}

/* the algo of the first width, copied by value, checked and run at this width: the bits are the reference's and cublasGemmEx's */
static void
lt_run(struct lt_family *f, const struct gemm *g, const struct lt_layouts *l, const char *what)
{
	cublasLtMatmulAlgo_t copy;
	cublasLtMatmulHeuristicResult_t chk;
	float alpha = 1.0f, beta = 0.0f;
	size_t bytes = (size_t)g->stride_c * g->c->size;
	void *got = malloc(bytes + 8), *want = malloc(bytes + 8), *viaex = malloc(bytes + 8);

	memcpy(&copy, &f->algo, sizeof(copy));
	memset(&chk, 0, sizeof(chk));
	expect(cublasLtMatmulAlgoCheck(lt, f->desc, l->a, l->b, l->c, l->c, &copy, &chk), "cublasLtMatmulAlgoCheck", what);
	check(chk.state == CUBLAS_STATUS_SUCCESS && chk.workspaceSize == 0, "AlgoCheck result", "state SUCCESS, workspaceSize 0");
	memcpy(got, g->C0, bytes);
	memcpy(want, g->C0, bytes);
	memcpy(viaex, g->C0, bytes);
	expect(cublasLtMatmul(lt, f->desc, &alpha, g->A, l->a, g->B, l->b, &beta, got, l->c, got, l->c, &copy, NULL, 0, NULL), "cublasLtMatmul", what);
	reference(g, alpha, beta, 0, want);
	check(same(g, got, want), "cublasLtMatmul", "same bits as the reference at this width");
	if (run_gemmex(g, alpha, beta, CUBLAS_GEMM_DEFAULT, viaex) == CUBLAS_STATUS_SUCCESS)
		check(same(g, got, viaex), "cublasLtMatmul", "same bits as cublasGemmEx at this width");
	free(got); free(want); free(viaex);
}

static void
lt_width(struct lt_family *f, const struct shape *s, int requested)
{
	cublasLtMatmulHeuristicResult_t res[32];
	struct lt_layouts l;
	struct gemm g;
	char what[160];
	int returned = 0;

	make(&g, s);
	snprintf(what, sizeof(what), "%s width %d", f->kind, s->n);
	/* the layouts are the matrices as stored: op(A) is m x k, op(B) is k x n */
	cublasLtMatrixLayoutCreate(&l.a, s->a->type, s->ta ? g.k : g.m, s->ta ? g.m : g.k, g.lda);
	cublasLtMatrixLayoutCreate(&l.b, s->a->type, s->tb ? g.n : g.k, s->tb ? g.k : g.n, g.ldb);
	cublasLtMatrixLayoutCreate(&l.c, s->c->type, g.m, g.n, g.ldc);
	expect(cublasLtMatmulAlgoGetHeuristic(lt, f->desc, l.a, l.b, l.c, l.c, f->pref, requested, res, &returned), "cublasLtMatmulAlgoGetHeuristic", what);
	check(returned == 1, "cublasLtMatmulAlgoGetHeuristic", "returns the one candidate it has, also when 16 or 32 are asked for");
	if (returned >= 1) {
		check(res[0].state == CUBLAS_STATUS_SUCCESS && res[0].workspaceSize == 0, "AlgoGetHeuristic result", "state SUCCESS, workspaceSize 0");
		if (!f->found) {
			f->algo = res[0].algo;
			lt_algo_config(&f->algo);
			f->found = 1;
		}
		lt_run(f, &g, &l, what);
	}
	cublasLtMatrixLayoutDestroy(l.a); cublasLtMatrixLayoutDestroy(l.b); cublasLtMatrixLayoutDestroy(l.c);
	free(g.A); free(g.B); free(g.C0);
}

static void
lt_case(const struct kind *a, const struct kind *c, int ta, int tb, int device_mode)
{
	struct lt_family f;

	lt_open(&f, a, c, ta, tb, device_mode);
	for (size_t w = 0; w < sizeof(lt_widths) / sizeof(lt_widths[0]); w++)
		lt_width(&f, &(struct shape){ a, c, 9, lt_widths[w], 40, ta, tb, 3, 1, 0 }, w == 0 ? 1 : (w % 2 ? 16 : 32));
	cublasLtMatmulPreferenceDestroy(f.pref);
	cublasLtMatmulDescDestroy(f.desc);
}

/* AlgoCheck refuses what the algo cannot run: another input type, another output type, a shape that does not fit. */
static void
lt_refusals(void)
{
	cublasLtMatmulDesc_t desc;
	cublasLtMatrixLayout_t a16, abf, c32, c16, bad;
	cublasLtMatmulPreference_t pref;
	cublasLtMatmulHeuristicResult_t res, chk;
	int op_t = CUBLAS_OP_T, op_n = CUBLAS_OP_N, returned = 0;
	size_t zero = 0;
	void *buf = calloc(1 << 16, 1);
	float alpha = 1.0f, beta = 0.0f;
	cublasStatus_t s;

	cublasLtMatmulDescCreate(&desc, CUBLAS_COMPUTE_32F, CUDA_R_32F);
	cublasLtMatmulDescSetAttribute(desc, CUBLASLT_MATMUL_DESC_TRANSA, &op_t, sizeof(op_t));
	cublasLtMatmulDescSetAttribute(desc, CUBLASLT_MATMUL_DESC_TRANSB, &op_n, sizeof(op_n));
	cublasLtMatmulPreferenceCreate(&pref);
	cublasLtMatmulPreferenceSetAttribute(pref, CUBLASLT_MATMUL_PREF_MAX_WORKSPACE_BYTES, &zero, sizeof(zero));
	cublasLtMatrixLayoutCreate(&a16, CUDA_R_16F, 40, 9, 40);
	cublasLtMatrixLayoutCreate(&abf, CUDA_R_16BF, 40, 9, 40);
	cublasLtMatrixLayoutCreate(&c32, CUDA_R_32F, 9, 7, 9);
	cublasLtMatrixLayoutCreate(&c16, CUDA_R_16F, 9, 7, 9);
	cublasLtMatrixLayoutCreate(&bad, CUDA_R_16F, 41, 7, 41);
	/* B for 16F is 40 x 7 */
	{
		cublasLtMatrixLayout_t b16, bbf;

		cublasLtMatrixLayoutCreate(&b16, CUDA_R_16F, 40, 7, 40);
		cublasLtMatrixLayoutCreate(&bbf, CUDA_R_16BF, 40, 7, 40);
		cublasLtMatmulAlgoGetHeuristic(lt, desc, a16, b16, c32, c32, pref, 1, &res, &returned);
		memset(&chk, 0, sizeof(chk));
		s = cublasLtMatmulAlgoCheck(lt, desc, abf, bbf, c32, c32, &res.algo, &chk);
		check(s != CUBLAS_STATUS_SUCCESS, "cublasLtMatmulAlgoCheck", "an algo of 16F is refused for 16BF layouts");
		s = cublasLtMatmulAlgoCheck(lt, desc, a16, b16, c16, c16, &res.algo, &chk);
		check(s != CUBLAS_STATUS_SUCCESS, "cublasLtMatmulAlgoCheck", "an algo bound to 32F output is refused for 16F output");
		s = cublasLtMatmulAlgoCheck(lt, desc, a16, bad, c32, c32, &res.algo, &chk);
		check(s != CUBLAS_STATUS_SUCCESS, "cublasLtMatmulAlgoCheck", "layouts of another shape are refused");
		s = cublasLtMatmul(lt, desc, &alpha, buf, a16, buf, bbf, &beta, buf, c32, buf, c32, &res.algo, NULL, 0, NULL);
		check(s != CUBLAS_STATUS_SUCCESS, "cublasLtMatmul", "A of 16F with B of 16BF is refused");
		s = cublasLtMatmulAlgoGetHeuristic(lt, desc, a16, bbf, c32, c32, pref, 1, &res, &returned);
		check(s != CUBLAS_STATUS_SUCCESS || returned == 0, "cublasLtMatmulAlgoGetHeuristic", "mixed 16F and 16BF has no candidate");
		cublasLtMatrixLayoutDestroy(b16); cublasLtMatrixLayoutDestroy(bbf);
	}
	cublasLtMatmulPreferenceDestroy(pref);
	cublasLtMatmulDescDestroy(desc);
	free(buf);
}

int
main(int argc, char **argv)
{
	void *ltlib, *cblib;
	static const int widths[] = { 1, 7, 16, 17, 25, 32, 64 };

	if (argc < 3)
		return (2);
	ltlib = dlopen(argv[1], RTLD_NOW | RTLD_GLOBAL);
	cblib = dlopen(argv[2], RTLD_NOW | RTLD_GLOBAL);
	if (ltlib == NULL || cblib == NULL) {
		printf("gap  dlopen %s\n", dlerror());
		return (1);
	}
	expect(cublasCreate_v2(&blas), "cublasCreate_v2", "handle");
	expect(cublasLtCreate(&lt), "cublasLtCreate", "handle");
	expect(cublasSetStream_v2(blas, NULL), "cublasSetStream_v2", "the default stream");
	expect(cublasSetMathMode(blas, CUBLAS_DEFAULT_MATH), "cublasSetMathMode", "DEFAULT_MATH");
	expect(cublasSetPointerMode_v2(blas, CUBLAS_POINTER_MODE_HOST), "cublasSetPointerMode_v2", "HOST");
	{
		int v = 0;

		expect(cublasGetProperty(MAJOR_VERSION, &v), "cublasGetProperty", "MAJOR_VERSION");
		check(v == 13, "cublasGetProperty", "MAJOR_VERSION is 13");
	}
	{
		void *ws = malloc(32u << 20);

		expect(cublasSetWorkspace_v2(blas, ws, 32u << 20), "cublasSetWorkspace_v2", "32 MiB");
		expect(cublasSetWorkspace_v2(blas, ws, 4u << 20), "cublasSetWorkspace_v2", "4 MiB");
		expect(cublasSetWorkspace_v2(blas, NULL, 0), "cublasSetWorkspace_v2", "nullptr, 0 gives it back");
		free(ws);
	}
	for (size_t w = 0; w < sizeof(widths) / sizeof(widths[0]); w++) {
		gemmex_case(&K32, &K32, 1, 0, CUBLAS_GEMM_DEFAULT, widths[w]);
		gemmex_case(&K16, &K32, 1, 0, CUBLAS_GEMM_DEFAULT, widths[w]);
		gemmex_case(&K16, &K32, 1, 0, CUBLAS_GEMM_DEFAULT_TENSOR_OP, widths[w]);
		gemmex_case(&KBF, &K32, 1, 0, CUBLAS_GEMM_DEFAULT, widths[w]);
		gemmex_case(&KBF, &KBF, 1, 0, CUBLAS_GEMM_DEFAULT, widths[w]);
	}
	gemmex_case(&K32, &K32, 0, 0, CUBLAS_GEMM_DEFAULT, 7);
	width_property(&K16);
	width_property(&KBF);
	batched_case(&KBF, &K32, 1, 0, 0);
	batched_case(&KBF, &KBF, 0, 0, 1);
	batched_case(&K16, &K32, 0, 0, 0);
	batched_case(&K16, &K32, 1, 0, 0);
	{
		/* Sgemm T,N */
		float a_[12 * 5] = {0}, b_[12 * 3] = {0}, c_[5 * 3] = {0}, al = 1.0f, be = 0.0f;

		expect(cublasSgemm_v2(blas, CUBLAS_OP_T, CUBLAS_OP_N, 5, 3, 12, &al, a_, 12, b_, 12, &be, c_, 5), "cublasSgemm_v2", "T,N");
	}
	{
		float *al = NULL, *be = NULL;

		expect(cublasSetPointerMode_v2(blas, CUBLAS_POINTER_MODE_DEVICE), "cublasSetPointerMode_v2", "DEVICE");
		(void)al; (void)be;
		cublasSetPointerMode_v2(blas, CUBLAS_POINTER_MODE_HOST);
	}
	lt_case(&K16, &K32, 1, 0, 0);
	lt_case(&KBF, &K32, 1, 0, 0);
	lt_case(&KBF, &K32, 1, 0, 1);
	lt_case(&K16, &K32, 1, 0, 1);
	lt_case(&KBF, &KBF, 1, 0, 0);
	lt_case(&K16, &K32, 0, 0, 0);
	lt_case(&KBF, &K32, 0, 1, 0);
	lt_refusals();
	printf("gaps: %d\n", gaps);
	return (gaps != 0);
}
