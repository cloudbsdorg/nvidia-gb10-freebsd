/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * conf.h - what the files of cublas-conf share: the table of the entry
 * points, the memory of the run, the problem of one GEMM case and the
 * results.  The checker loads the library under test by name (dlopen,
 * dlsym), so the same program checks the fake library of the tests, the
 * host backend of libcublas and the library on a device.
 */
#ifndef CUBLAS_CONF_H_
#define CUBLAS_CONF_H_

#include <stddef.h>
#include <stdint.h>

#include <cublasLt.h>
#include <cublas_v2.h>

/* The release of the checker, as numbers. */
#define CONF_VERSION_MAJOR 1
#define CONF_VERSION_MINOR 0
#define CONF_VERSION_PATCH 0
#define CONF_VERSION_STRING "1.0.0"
#define CONF_SCHEMA "cublas-conf/1"

/* The entry points the checker knows, in the order of the table. */
enum conf_entry_id {
	E_CREATE, E_DESTROY, E_GETVERSION, E_SETSTREAM, E_SETMATH,
	E_SETWORKSPACE, E_STATUSSTRING, E_SGEMM, E_SGEMM_BATCHED,
	E_SGEMM_STRIDED, E_GEMMEX, E_GEMMBATCHEDEX, E_GEMMSTRIDEDEX,
	E_LT_CREATE, E_LT_DESTROY, E_LT_DESC_CREATE,
	E_LT_DESC_DESTROY, E_LT_DESC_SET, E_LT_LAYOUT_CREATE,
	E_LT_LAYOUT_DESTROY, E_LT_LAYOUT_SET, E_LT_PREF_CREATE,
	E_LT_PREF_DESTROY, E_STRSM, E_LT_HEURISTIC, E_LT_MATMUL, E_COUNT
};

#define CONF_FIRST_LEN 200

typedef struct conf_entry {
	const char *name;
	int refused;		/* the entry point answers NOT_SUPPORTED */
	int present;		/* the library exports the name */
	unsigned cases;
	unsigned passed;
	char first[CONF_FIRST_LEN];	/* the first failure, or empty */
} conf_entry;

/* The memory of the run: host memory against the host backend and the fake
 * library, device memory through the runtime against a device. */
typedef struct conf_mem {
	const char *name;
	void *(*alloc)(size_t bytes);
	void (*put)(void *dev, const void *host, size_t bytes);
	void (*get)(void *host, const void *dev, size_t bytes);
	void (*release)(void *dev);
	void (*sync)(void);
} conf_mem;

typedef struct conf_ctx {
	void *lib;
	const char *lib_path;
	void *fn[E_COUNT];
	conf_entry entry[E_COUNT];
	conf_mem mem;
	unsigned large;		/* also run the large sizes */
	int only;		/* one entry point, or -1 for all */
	cublasHandle_t handle;	/* the handle the cases share */
} conf_ctx;

/* The storage types of a matrix. */
typedef enum conf_ty { TY_F32, TY_F16, TY_BF16, TY_COUNT } conf_ty;
size_t conf_ty_size(conf_ty ty);
cudaDataType conf_ty_cuda(conf_ty ty);
uint32_t conf_encode(conf_ty ty, double value);
double conf_decode(conf_ty ty, uint32_t bits);
uint32_t conf_nan_bits(conf_ty ty);

/* The fixed vectors: a deterministic generator, the same on every run. */
uint32_t conf_next(uint32_t *state);
double conf_value(uint32_t *state);

/* The arguments of one call of a GEMM entry point. */
typedef struct conf_call {
	int entry;
	cublasHandle_t h;
	int ta, tb, m, n, k, lda, ldb, ldc;
	const void *alpha, *beta;
	const void *A, *B;
	void *C;
	const void *const *Aarr, *const *Barr;
	void *const *Carr;
	int at, bt, ct, compute, algo;
	long long sa, sb, sc;
	int batch;
} conf_call;

cublasStatus_t conf_invoke(const conf_ctx *ctx, const conf_call *call);

/* The forms of the GEMM entry points. */
static inline int
conf_entry_is_ptrs(int entry)
{
	return (entry == E_SGEMM_BATCHED || entry == E_GEMMBATCHEDEX);
}

static inline int
conf_entry_is_strided(int entry)
{
	return (entry == E_SGEMM_STRIDED || entry == E_GEMMSTRIDEDEX);
}

static inline int
conf_entry_is_batched(int entry)
{
	return (conf_entry_is_ptrs(entry) || conf_entry_is_strided(entry));
}

/* The extended forms take the types and the algorithm as arguments. */
static inline int
conf_entry_is_ex(int entry)
{
	return (entry == E_GEMMEX || entry == E_GEMMBATCHEDEX ||
	    entry == E_GEMMSTRIDEDEX);
}

/* The name of a status, as the reference prints it, or "unknown". */
const char *conf_status_name(cublasStatus_t status);
/* The name of a storage type. */
const char *conf_ty_name(conf_ty ty);

/* Record one case of an entry point: ok or the failure text.  A case of an
 * entry point the run did not select is dropped. */
void conf_record(conf_ctx *ctx, int entry, int ok, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));
/* Check a status: record the case. */
void conf_expect(conf_ctx *ctx, int entry, cublasStatus_t got,
    cublasStatus_t want, const char *what);

/* The groups of cases. */
void conf_run_handle(conf_ctx *ctx);
void conf_run_status_string(conf_ctx *ctx);
void conf_run_lt(conf_ctx *ctx);
void conf_run_refused(conf_ctx *ctx);
void conf_run_gemm_positive(conf_ctx *ctx, int entry);
void conf_run_gemm_negative(conf_ctx *ctx, int entry);

/* The memory models. */
int conf_mem_select(conf_mem *mem, const char *name);

/* The output. */
void conf_totals(const conf_ctx *ctx, unsigned *cases, unsigned *passed);
void conf_print_table(const conf_ctx *ctx);
void conf_print_json(const conf_ctx *ctx, int lines);

#endif /* CUBLAS_CONF_H_ */
