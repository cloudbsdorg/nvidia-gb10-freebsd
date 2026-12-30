/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * red_probe.c - the engine of the red set (see run.sh for the format).
 *
 * usage: red_probe LIBDIR TABLE...
 *        red_probe --selftest TABLE...
 *
 * A table entry names one function, the reason it is red today and a
 * contract: the calls a program makes and what the public documentation says
 * must come back.  The contract is run against the library; the entry is
 * red for its recorded reason, or it is not.  With --selftest the same
 * contract is run against four models of the function instead of the
 * library: one that does it right (the contract must pass), one that returns
 * success and does nothing, one that returns the right codes and writes
 * wrong values, and one that answers an error to the function itself and
 * writes nothing (the contract must fail on all three).  A contract that every model
 * satisfies judges nothing.
 *
 * The functions are called through dlsym with up to sixteen integer-class
 * arguments, so no declaration of the interface is needed and a function that
 * is absent is a NULL pointer, not a build error.
 *
 * Exit status: 0 every entry is red for its reason (or skipped with a stated
 * reason), 1 an entry now passes or is red for another reason, 2 an error: a
 * table or a contract that cannot be read, a library that cannot be opened,
 * a contract that cannot tell right from wrong.
 */
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MAX_VARS = 16, VAR_BYTES = 4096, MAX_ARGS = 20, MAX_ASSERTS = 64,
    TEXT_BYTES = 2048, LINE_BYTES = 2 * TEXT_BYTES + 64, NAME_BYTES = 40, WHY_BYTES = 200, STRING_POOL = 1024,
    MAX_FIELDS = 6, NOT_SUPPORTED_CODE = 801, CUBLAS_NOT_SUPPORTED_CODE = 15, FAIL_CODE = 1, VAR_ALIGN = 64, KILO = 1024 };

enum verdict { V_PASS, V_NOTSUP, V_OTHER, V_ABSENT, V_ERROR, V_REFUSED };
enum mode { M_REAL, M_GOOD, M_ZERO, M_SKEW, M_FAIL };

/* The functions are called through a pointer with twenty integer-class
 * arguments: the widest entry point of the libraries the tables cover takes
 * eighteen (cublasUint8gemmBias), and the rest are padded with the values
 * the caller leaves in the registers. */
typedef long (*fn20)(long, long, long, long, long, long, long, long,
    long, long, long, long, long, long, long, long, long, long, long, long);

struct var {
	char name[NAME_BYTES];
	unsigned char data[VAR_BYTES] __attribute__((aligned(VAR_ALIGN)));
};

struct assertion {
	char var[NAME_BYTES];
	unsigned width, off;
	int op;			/* '=' equal, '!' not equal, 'G' at least */
	long value;
	int call;		/* the call that wrote the variable last, -1 none */
};

struct run {
	void *lib;
	enum mode mode;
	const char *primary;
	int primary_called, primary_seen, call_index, too_many;
	/* set X+k = &Y: a call that gets &X writes Y through it */
	char alias_from[MAX_VARS][NAME_BYTES], alias_to[MAX_VARS][NAME_BYTES];
	int naliases;
	struct var vars[MAX_VARS];
	int nvars;
	struct assertion asserts[MAX_ASSERTS];
	int nasserts;
	char strings[STRING_POOL];
	size_t string_used;
	char why[WHY_BYTES];
};

static const struct { const char *name; long value; } constants[] = {
	/* the status codes of the runtime and the driver, public values */
	{ "OK", 0 }, { "INVALID_VALUE", 1 }, { "NO_MEMORY", 2 },
	{ "INVALID_DEVICE_POINTER", 17 }, { "INVALID_SYMBOL", 13 },
	{ "INVALID_DEVICE", 101 }, { "INVALID_HANDLE", 400 },
	{ "INVALID_IMAGE", 200 }, { "INVALID_CONTEXT", 201 },
	{ "PEER_ACCESS_UNSUPPORTED", 217 }, { "FILE_NOT_FOUND", 301 },
	{ "ILLEGAL_STATE", 401 }, { "NOT_FOUND", 500 },
	{ "PEER_ACCESS_ALREADY_ENABLED", 704 }, { "PEER_ACCESS_NOT_ENABLED", 705 },
	{ "NOT_READY", 600 }, { "NOT_SUPPORTED", NOT_SUPPORTED_CODE },
	/* limits, cache and shared memory configurations, stream flags */
	{ "LimitStackSize", 0 }, { "LimitPrintfFifoSize", 1 },
	{ "LimitMallocHeapSize", 2 }, { "LimitDevRuntimeSyncDepth", 3 },
	{ "CachePreferNone", 0 }, { "CachePreferShared", 1 },
	{ "CachePreferL1", 2 }, { "CachePreferEqual", 3 },
	{ "BankSizeDefault", 0 }, { "BankSizeFourByte", 1 },
	{ "BankSizeEightByte", 2 }, { "StreamDefault", 0 },
	{ "MemcpyHostToDevice", 1 }, { "MemcpyDeviceToHost", 2 },
	{ "HostAllocPortable", 1 }, { "HostAllocMapped", 2 },
	{ "StreamNonBlocking", 1 }, { "EventDefault", 0 },
	{ "EventBlockingSync", 1 }, { "EventDisableTiming", 2 },
	{ "EventInterprocess", 4 },
	{ "MemAttachGlobal", 1 },
	{ "NULL", 0 }, { "ANY", 0 },
	/* the status codes of cuBLAS and cuBLASLt, public values */
	{ "CUBLAS_SUCCESS", 0 }, { "CUBLAS_NOT_INITIALIZED", 1 },
	{ "CUBLAS_ALLOC_FAILED", 3 }, { "CUBLAS_INVALID_VALUE", 7 },
	{ "CUBLAS_ARCH_MISMATCH", 8 }, { "CUBLAS_MAPPING_ERROR", 11 },
	{ "CUBLAS_EXECUTION_FAILED", 13 }, { "CUBLAS_INTERNAL_ERROR", 14 },
	{ "CUBLAS_NOT_SUPPORTED", 15 }, { "CUBLAS_LICENSE_ERROR", 16 },
	/* the modes of cuBLAS, public values */
	{ "CUBLAS_OP_N", 0 }, { "CUBLAS_OP_T", 1 }, { "CUBLAS_OP_C", 2 },
	{ "CUBLAS_OP_HERMITAN", 2 }, { "CUBLAS_OP_CONJG", 3 },
	{ "CUBLAS_FILL_MODE_LOWER", 0 }, { "CUBLAS_FILL_MODE_UPPER", 1 },
	{ "CUBLAS_FILL_MODE_FULL", 2 },
	{ "CUBLAS_DIAG_NON_UNIT", 0 }, { "CUBLAS_DIAG_UNIT", 1 },
	{ "CUBLAS_SIDE_LEFT", 0 }, { "CUBLAS_SIDE_RIGHT", 1 },
	{ "CUBLAS_POINTER_MODE_HOST", 0 }, { "CUBLAS_POINTER_MODE_DEVICE", 1 },
	{ "CUBLAS_EMULATION_STRATEGY_DEFAULT", 0 },
	{ "CUBLAS_EMULATION_STRATEGY_PERFORMANT", 1 },
	{ "CUBLAS_EMULATION_STRATEGY_EAGER", 2 },
	/* the data types of the runtime, public values */
	{ "CUDA_R_32F", 0 }, { "CUDA_R_64F", 1 }, { "CUDA_R_16F", 2 },
	{ "CUDA_C_32F", 4 }, { "CUDA_C_64F", 5 },
	/* the logging levels and masks of cuBLASLt, public values */
	{ "CUBLASLT_LOG_LEVEL_OFF", 0 }, { "CUBLASLT_LOG_LEVEL_ERROR", 1 },
	{ "CUBLASLT_LOG_LEVEL_TRACE", 2 }, { "CUBLASLT_LOG_LEVEL_HINTS", 3 },
	{ "CUBLASLT_LOG_LEVEL_INFO", 4 },
	{ "CUBLASLT_LOG_LEVEL_API_TRACE", 5 },
	{ "CUBLASLT_LOG_MASK_OFF", 0 }, { "CUBLASLT_LOG_MASK_ERROR", 1 },
	{ "CUBLASLT_LOG_MASK_TRACE", 2 }, { "CUBLASLT_LOG_MASK_HINTS", 4 },
	{ "CUBLASLT_LOG_MASK_INFO", 8 },
	{ "CUBLASLT_LOG_MASK_API_TRACE", 16 },
	/* one past the values the documentation names: the logger refuses
	 * them, and a number without a name is a number without a name */
	{ "CUBLASLT_LOG_LEVEL_OUT_OF_RANGE", 6 },
	{ "CUBLASLT_LOG_MASK_OUT_OF_RANGE", 32 },
};

static char *next_statement(char **cursor);

/* Functions of the engine that a contract can hand to the library as callbacks:
 * each adds one to the 32-bit counter that its user data points at. */
static void
count_stream_callback(void *stream, int status, int *counter)
{
	(void)stream;
	(void)status;
	__atomic_add_fetch(counter, 1, __ATOMIC_SEQ_CST);
}

static void
count_host_function(int *counter)
{
	__atomic_add_fetch(counter, 1, __ATOMIC_SEQ_CST);
}


/* ---- small readers ------------------------------------------------------ */

static void
skip_space(const char **p)
{
	while (**p == ' ' || **p == '\t')
		(*p)++;
}

static int
is_name_char(int c)
{
	return ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
	    (c >= '0' && c <= '9') || c == '_');
}

static size_t
read_name(const char **p, char *out, size_t size)
{
	size_t n = 0;

	skip_space(p);
	while (is_name_char(**p) && n + 1 < size)
		out[n++] = *(*p)++;
	out[n] = '\0';
	return (n);
}

static int
lookup_constant(const char *name, long *value)
{
	size_t i;

	if (strcmp(name, "CallbackCount") == 0)
		return (*value = (long)(intptr_t)count_stream_callback, 1);
	if (strcmp(name, "HostFuncCount") == 0)
		return (*value = (long)(intptr_t)count_host_function, 1);
	for (i = 0; i < sizeof(constants) / sizeof(constants[0]); i++)
		if (strcmp(constants[i].name, name) == 0) {
			*value = constants[i].value;
			return (1);
		}
	return (0);
}

/* A number with an optional sign and a k, m or g suffix (powers of 1024),
 * that fits a long and is not followed by more name. */
static int
read_number(const char **p, long *value)
{
	char *end;
	long v, scale = 1;

	skip_space(p);
	errno = 0;
	v = strtol(*p, &end, 0);
	if (end == *p || errno == ERANGE)
		return (0);
	*p = end;
	if (**p == 'k' || **p == 'K')
		scale = KILO;
	else if (**p == 'm' || **p == 'M')
		scale = (long)KILO * KILO;
	else if (**p == 'g' || **p == 'G')
		scale = (long)KILO * KILO * KILO;
	if (scale != 1) {
		(*p)++;
		if (v > LONG_MAX / scale || v < LONG_MIN / scale)
			return (0);
		v *= scale;
	}
	if (is_name_char(**p))
		return (0);
	*value = v;
	return (1);
}

/* A value: a number, or the name of a constant. */
static int
read_value(const char **p, long *value)
{
	char name[NAME_BYTES];
	const char *save;

	skip_space(p);
	save = *p;
	if (read_number(p, value))
		return (1);
	*p = save;
	if (read_name(p, name, sizeof(name)) > 0 && lookup_constant(name, value))
		return (1);
	*p = save;
	return (0);
}

/* ---- variables ---------------------------------------------------------- */

static struct var *
find_var(struct run *r, const char *name)
{
	int i;

	for (i = 0; i < r->nvars; i++)
		if (strcmp(r->vars[i].name, name) == 0)
			return (&r->vars[i]);
	if (r->nvars == MAX_VARS)
		return (NULL);
	snprintf(r->vars[r->nvars].name, NAME_BYTES, "%s", name);
	return (&r->vars[r->nvars++]);
}

/* NAME[:WIDTH][+OFFSET] */
static int
read_place(const char **p, char *name, unsigned *width, unsigned *off)
{
	long v;

	*width = 8;
	*off = 0;
	if (read_name(p, name, NAME_BYTES) == 0)
		return (0);
	if (**p == ':') {
		(*p)++;
		if (!read_number(p, &v) || (v != 1 && v != 2 && v != 4 && v != 8))
			return (0);
		*width = (unsigned)v;
	}
	if (**p == '+') {
		(*p)++;
		if (!read_number(p, &v) || v < 0 || v > VAR_BYTES - (long)*width)
			return (0);
		*off = (unsigned)v;
	}
	return (1);
}

static long
load_value(const struct var *v, unsigned width, unsigned off)
{
	long value = 0;

	memcpy(&value, v->data + off, width);	/* little endian hosts */
	if (width == 4)
		value = (int32_t)value;		/* the C types are signed unless 8 */
	else if (width == 2)
		value = (int16_t)value;
	else if (width == 1)
		value = (int8_t)value;
	return (value);
}

static void
store_value(struct var *v, unsigned width, unsigned off, long value)
{
	memcpy(v->data + off, &value, width);
}

/* ---- arguments ---------------------------------------------------------- */

static int
read_string(struct run *r, const char **p, long *value)
{
	const char *start = ++(*p);
	size_t n;

	while (**p != '"' && **p != '\0')
		(*p)++;
	if (**p != '"')
		return (0);
	n = (size_t)(*p - start);
	if (r->string_used + n + 1 > STRING_POOL)
		return (0);
	memcpy(r->strings + r->string_used, start, n);
	r->strings[r->string_used + n] = '\0';
	*value = (long)(intptr_t)(r->strings + r->string_used);
	r->string_used += n + 1;
	(*p)++;
	return (1);
}

static int
read_variable_arg(struct run *r, const char **p, int address, long *value)
{
	char name[NAME_BYTES];
	unsigned width, off;
	struct var *v;

	(*p)++;
	if (!read_place(p, name, &width, &off))
		return (0);
	v = find_var(r, name);
	if (v == NULL)
		return (0);
	/* &x+OFF is the address of the byte OFF into the variable (the width of
	 * an address is not given: &x:4 is an error); $x:W+OFF is the value in it */
	if (address && width != 8)
		return (0);
	*value = address ? (long)(intptr_t)(v->data + off) : load_value(v, width, off);
	return (1);
}

static int
read_arg(struct run *r, const char **p, long *value)
{
	skip_space(p);
	if (**p == '"')
		return (read_string(r, p, value));
	if (**p == '&' || **p == '$')
		return (read_variable_arg(r, p, **p == '&', value));
	return (read_value(p, value));
}

/* ---- the assertions the models of the function answer to ---------------- */

static void
note_assertion(struct run *r, const char *var, unsigned width, unsigned off,
    int op, long value, int call)
{
	struct assertion *a;

	if (r->nasserts == MAX_ASSERTS) {
		r->too_many = 1;
		return;
	}
	a = &r->asserts[r->nasserts++];
	a->call = call;
	snprintf(a->var, NAME_BYTES, "%s", var);
	a->width = width;
	a->off = off;
	a->op = op;
	a->value = value;
}

/* A value other than v, without overflow. */
static long
other_than(long v)
{
	return (v == LONG_MAX ? v - 1 : v + 1);
}

/* What a model writes into an output: right, or wrong on purpose.  Where no
 * wrong value exists (at least LONG_MIN) the model cannot be wrong, and the
 * self-test says that the contract cannot tell. */
static long
model_value(const struct assertion *a, enum mode mode)
{
	if (mode == M_GOOD)
		return (a->op == '!' ? other_than(a->value) : a->value);	/* G, L, = */
	if (a->op == '=')
		return (other_than(a->value));
	if (a->op == 'G')
		return (a->value == LONG_MIN ? a->value : a->value - 1);
	if (a->op == 'L')
		return (a->value == LONG_MAX ? a->value : a->value + 1);
	return (a->value);
}

static void
model_outputs(struct run *r, const char *var, struct var *v)
{
	int i;

	for (i = 0; i < r->nasserts; i++)
		if (strcmp(r->asserts[i].var, var) == 0 &&
		    r->asserts[i].call == r->call_index)
			store_value(v, r->asserts[i].width, r->asserts[i].off,
			    model_value(&r->asserts[i], r->mode == M_FAIL ? M_GOOD : r->mode));
}

/* ---- statements --------------------------------------------------------- */

struct call {
	char symbol[NAME_BYTES];
	long arg[MAX_ARGS];
	int nargs;
	char outs[MAX_ARGS][NAME_BYTES];
	int nouts;
	int expect_any, expect_nonzero;
	long expect;
};

static int
read_call_args(struct run *r, const char **p, struct call *c)
{
	long v;

	skip_space(p);
	while (**p != ')') {
		if (c->nargs == MAX_ARGS)
			return (0);
		skip_space(p);
		if (**p == '&')
			snprintf(c->outs[c->nouts++], NAME_BYTES, "%s", *p + 1);
		if (!read_arg(r, p, &v))
			return (0);
		c->arg[c->nargs++] = v;
		skip_space(p);
		if (**p == ',')
			(*p)++;
		else if (**p != ')')
			return (0);
	}
	(*p)++;
	return (1);
}

/* the name after an & is cut at the end of the name */
static void
trim_name(char *s)
{
	size_t n = 0;

	while (is_name_char(s[n]))
		n++;
	s[n] = '\0';
}

static int
read_expect(const char **p, struct call *c)
{
	skip_space(p);
	if (strncmp(*p, "==", 2) != 0)
		return (0);
	*p += 2;
	skip_space(p);
	if (**p == '*') {
		c->expect_any = 1;
		(*p)++;
		return (1);
	}
	if (**p == '!') {
		c->expect_nonzero = 1;
		(*p)++;
		return (read_number(p, &c->expect) && c->expect == 0);
	}
	return (read_value(p, &c->expect));
}

static int
parse_call(struct run *r, const char *symbol, const char **p, struct call *c)
{
	int i;

	memset(c, 0, sizeof(*c));
	snprintf(c->symbol, sizeof(c->symbol), "%s", symbol);
	if (!read_call_args(r, p, c) || !read_expect(p, c))
		return (0);
	for (i = 0; i < c->nouts; i++)
		trim_name(c->outs[i]);
	return (1);
}

static long
model_call(struct run *r, const struct call *c)
{
	int i, a;
	struct var *v;

	if (r->mode == M_ZERO)
		return (0);
	/* the stub: the function of the entry answers an error and writes
	 * nothing; the calls that only set the scene behave */
	if (r->mode == M_FAIL && r->primary != NULL &&
	    strcmp(c->symbol, r->primary) == 0)
		return (FAIL_CODE);
	for (i = 0; i < c->nouts; i++) {
		v = find_var(r, c->outs[i]);
		if (v != NULL)
			model_outputs(r, c->outs[i], v);
		for (a = 0; a < r->naliases; a++)
			if (strcmp(r->alias_from[a], c->outs[i]) == 0 &&
			    (v = find_var(r, r->alias_to[a])) != NULL)
				model_outputs(r, r->alias_to[a], v);
	}
	if (c->expect_any)
		return (0);
	return (c->expect_nonzero ? 1 : c->expect);
}

/* A function by its name, or by the name of a later version of it
 * (name_v2, name_v3): the documentation names the first. */
static void *
resolve_symbol(void *lib, const char *name)
{
	char versioned[NAME_BYTES + 4];
	void *fn = dlsym(lib, name);
	int v;

	for (v = 2; fn == NULL && v <= 4; v++) {
		snprintf(versioned, sizeof(versioned), "%s_v%d", name, v);
		fn = dlsym(lib, versioned);
	}
	return (fn);
}

static long
real_call(struct run *r, const struct call *c, int *absent)
{
	fn20 fn = (fn20)resolve_symbol(r->lib, c->symbol);

	*absent = fn == NULL;
	if (fn == NULL)
		return (0);
	return (fn(c->arg[0], c->arg[1], c->arg[2], c->arg[3], c->arg[4],
	    c->arg[5], c->arg[6], c->arg[7], c->arg[8], c->arg[9],
	    c->arg[10], c->arg[11], c->arg[12], c->arg[13], c->arg[14],
	    c->arg[15], c->arg[16], c->arg[17], c->arg[18], c->arg[19]));
}

static int
rc_matches(const struct call *c, long rc)
{
	if (c->expect_any)
		return (1);
	if (c->expect_nonzero)
		return (rc != 0);
	return (rc == c->expect);
}

static enum verdict
run_call(struct run *r, const char *symbol, const char **p)
{
	struct call c;
	long rc;
	int absent = 0, primary;

	if (!parse_call(r, symbol, p, &c)) {
		snprintf(r->why, WHY_BYTES, "cannot read the call of %s", symbol);
		return (V_ERROR);
	}
	skip_space(p);
	if (**p != '\0') {
		snprintf(r->why, WHY_BYTES, "text after the call of %s: %s", symbol, *p);
		return (V_ERROR);
	}
	r->call_index++;
	primary = r->primary != NULL && strcmp(symbol, r->primary) == 0;
	r->primary_seen |= primary;
	rc = r->mode == M_REAL ? real_call(r, &c, &absent) : model_call(r, &c);
	if (absent) {
		snprintf(r->why, WHY_BYTES, "%s is absent", symbol);
		return (primary ? V_ABSENT : V_OTHER);
	}
	/* the function that answers not-supported is red for that, whatever
	 * the contract expects of it (unless the contract expects exactly that).
	 * The runtime and the driver answer 801, cuBLAS and cuBLASLt answer 15. */
	if (primary && (rc == NOT_SUPPORTED_CODE ||
	    rc == CUBLAS_NOT_SUPPORTED_CODE) && !(!c.expect_any &&
	    !c.expect_nonzero && (c.expect == NOT_SUPPORTED_CODE ||
	    c.expect == CUBLAS_NOT_SUPPORTED_CODE))) {
		snprintf(r->why, WHY_BYTES, "%s answered not-supported", symbol);
		return (V_NOTSUP);
	}
	if (rc_matches(&c, rc)) {
		r->primary_called |= primary;
		return (V_PASS);
	}
	snprintf(r->why, WHY_BYTES, "%s returned %ld, the documentation says %s%ld",
	    symbol, rc, c.expect_nonzero ? "not " : "", c.expect);
	/* The function is there and answers a code of its own: the row is red
	 * for that, not for a missing symbol. */
	return (primary ? V_REFUSED : V_OTHER);
}

static int
read_op(const char **p)
{
	skip_space(p);
	if (strncmp(*p, "==", 2) == 0)
		return (*p += 2, '=');
	if (strncmp(*p, "!=", 2) == 0)
		return (*p += 2, '!');
	if (strncmp(*p, ">=", 2) == 0)
		return (*p += 2, 'G');
	if (strncmp(*p, "<=", 2) == 0)
		return (*p += 2, 'L');
	return (0);
}

static int
holds(int op, long actual, long wanted)
{
	if (op == '=')
		return (actual == wanted);
	if (op == '!')
		return (actual != wanted);
	if (op == 'L')
		return (actual <= wanted);
	return (actual >= wanted);
}

/* NAME[:W][+OFF] OP NUMBER  (an assertion) or  set NAME[:W][+OFF] = NUMBER */
static enum verdict
run_place(struct run *r, const char **p, int is_set)
{
	char name[NAME_BYTES];
	unsigned width, off;
	long wanted;
	struct var *v;
	int op;

	if (!read_place(p, name, &width, &off))
		return (snprintf(r->why, WHY_BYTES, "cannot read a place"), V_ERROR);
	v = find_var(r, name);
	op = is_set ? (skip_space(p), *(*p)++ == '=' ? '=' : 0) : read_op(p);
	if (v == NULL || op == 0 || !(is_set ? read_arg(r, p, &wanted) :
	    read_value(p, &wanted)))
		return (snprintf(r->why, WHY_BYTES, "cannot read %s", name), V_ERROR);
	skip_space(p);
	if (**p != '\0')
		return (snprintf(r->why, WHY_BYTES, "text after the value of %s: %s", name, *p),
		    V_ERROR);
	if (is_set)
		return (store_value(v, width, off, wanted), V_PASS);
	if (holds(op, load_value(v, width, off), wanted))
		return (V_PASS);
	snprintf(r->why, WHY_BYTES, "%s is %ld, the documentation says %s%ld", name,
	    load_value(v, width, off), op == 'G' ? "at least " : op == 'L' ? "at most " : op == '!' ? "not " : "",
	    wanted);
	return (V_OTHER);
}

static enum verdict
run_statement(struct run *r, const char *text)
{
	const char *p = text;
	char name[NAME_BYTES];

	if (read_name(&p, name, sizeof(name)) == 0)
		return (snprintf(r->why, WHY_BYTES, "cannot read: %s", text), V_ERROR);
	skip_space(&p);
	if (*p == '(') {
		p++;
		return (run_call(r, name, &p));
	}
	if (strcmp(name, "set") == 0)
		return (run_place(r, &p, 1));
	p = text;
	return (run_place(r, &p, 0));
}

/* A statement is a call when a ( follows its first name; the text of a
 * string is not looked at. */
static int
is_call_statement(const char *s)
{
	const char *p = s;
	char name[NAME_BYTES];

	if (read_name(&p, name, sizeof(name)) == 0 || strcmp(name, "set") == 0)
		return (0);
	skip_space(&p);
	return (*p == '(');
}

/* The next & outside quotes from q on, NULL when none. */
static const char *
next_ampersand(const char *q)
{
	int quoted = 0;

	for (; *q != '\0'; q++) {
		if (*q == '"')
			quoted = !quoted;
		else if (*q == '&' && !quoted)
			return (q);
	}
	return (NULL);
}

/* A variable written through another: the call that gets the other writes it. */
static void
note_alias_writes(struct run *r, const char *name, int call, char last[][NAME_BYTES],
    int *last_call, int *nlast)
{
	int a, i;

	for (a = 0; a < r->naliases; a++) {
		if (strcmp(r->alias_from[a], name) != 0 || *nlast >= MAX_VARS)
			continue;
		for (i = 0; i < *nlast && strcmp(last[i], r->alias_to[a]) != 0; i++)
			;
		snprintf(last[i], NAME_BYTES, "%s", r->alias_to[a]);
		last_call[i] = call;
		if (i == *nlast)
			(*nlast)++;
	}
}

/* One statement of the dry pass: a place with an operator and a value is an
 * assertion, tied to the call that wrote its variable. */
static void
note_alias(struct run *r, const char *from, const char *to)
{
	if (r->naliases == MAX_VARS)
		return;
	snprintf(r->alias_from[r->naliases], NAME_BYTES, "%s", from);
	snprintf(r->alias_to[r->naliases], NAME_BYTES, "%s", to);
	r->naliases++;
}

/* set NAME[...] = &OTHER: remember that OTHER is written through NAME. */
static void
collect_alias(struct run *r, const char *p)
{
	char name[NAME_BYTES], other[NAME_BYTES];
	unsigned width, off;
	const char *q;

	p += 4;
	if (!read_place(&p, name, &width, &off))
		return;
	skip_space(&p);
	if (*p++ != '=')
		return;
	skip_space(&p);
	q = p;
	if (*q++ == '&' && read_name(&q, other, sizeof(other)) > 0)
		note_alias(r, name, other);
}

static void
collect_statement(struct run *r, const char *s, int calls, char last[][NAME_BYTES],
    int *last_call, int *nlast)
{
	const char *p = s;
	char name[NAME_BYTES];
	unsigned width, off;
	long value;
	int op, i, call = -1;

	skip_space(&p);
	if (strncmp(p, "set ", 4) != 0 && is_call_statement(s)) {
		const char *q;

		for (q = next_ampersand(s); q != NULL; q = next_ampersand(q + 1)) {
			const char *n = q + 1;

			if (read_name(&n, name, sizeof(name)) == 0 || *nlast >= MAX_VARS)
				continue;
			for (i = 0; i < *nlast && strcmp(last[i], name) != 0; i++)
				;
			snprintf(last[i], NAME_BYTES, "%s", name);
			last_call[i] = calls - 1;
			if (i == *nlast)
				(*nlast)++;
			note_alias_writes(r, name, calls - 1, last, last_call, nlast);
		}
		return;
	}
	if (strncmp(p, "set ", 4) == 0) {
		collect_alias(r, p);
		return;
	}
	if (!read_place(&p, name, &width, &off))
		return;
	for (i = 0; i < *nlast; i++)
		if (strcmp(last[i], name) == 0)
			call = last_call[i];
	op = read_op(&p);
	if (op != 0 && read_value(&p, &value))
		note_assertion(r, name, width, off, op, value, call);
}

/* Collect the assertions of a contract for the models: a dry pass. */
static void
collect_assertions(struct run *r, const char *contract)
{
	char *buf = strdup(contract), *cursor = buf, *s;
	char last[MAX_VARS][NAME_BYTES];
	int last_call[MAX_VARS], nlast = 0, calls = 0;

	if (buf == NULL)
		return;
	while ((s = next_statement(&cursor)) != NULL) {
		if (is_call_statement(s))
			calls++;
		collect_statement(r, s, calls, last, last_call, &nlast);
	}
	free(buf);
}

/* The next statement of a contract: up to a ; that is not inside quotes. */
static char *
next_statement(char **cursor)
{
	char *start = *cursor, *q;
	int quoted = 0;

	if (start == NULL || *start == '\0')
		return (NULL);
	for (q = start; *q != '\0'; q++) {
		if (*q == '"')
			quoted = !quoted;
		else if (*q == ';' && !quoted)
			break;
	}
	*cursor = *q == '\0' ? q : q + 1;
	*q = '\0';
	return (start);
}

/* Run a contract: statements separated by ; */
static enum verdict
run_contract(struct run *r, const char *contract)
{
	char *buf = strdup(contract), *cursor = buf, *s;
	enum verdict v = V_PASS;

	if (buf == NULL)
		return (snprintf(r->why, WHY_BYTES, "out of memory"), V_ERROR);
	while (v == V_PASS && (s = next_statement(&cursor)) != NULL) {
		while (*s == ' ' || *s == '\t')
			s++;
		if (*s != '\0')
			v = run_statement(r, s);
	}
	free(buf);
	return (v);
}

/* ---- tables ------------------------------------------------------------- */

struct table {
	char area[NAME_BYTES], lib[NAME_BYTES * 2], prelude[TEXT_BYTES];
	char profile[NAME_BYTES * 2];	/* read by run.sh, which sets the fake devices */
};

struct entry {
	char *field[MAX_FIELDS];	/* id symbol reason section promise contract */
};

static void
trim_end(char *s)
{
	size_t n = strlen(s);

	while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\n' || s[n - 1] == '\r'))
		s[--n] = '\0';
}

static int
split_entry(char *line, struct entry *e)
{
	int i;
	char *p = line;

	for (i = 0; i < MAX_FIELDS - 1; i++) {
		char *bar = strchr(p, '|');

		if (bar == NULL)
			return (0);
		*bar = '\0';
		e->field[i] = p;
		p = bar + 1;
	}
	e->field[MAX_FIELDS - 1] = p;
	for (i = 0; i < MAX_FIELDS; i++) {
		while (*e->field[i] == ' ')
			e->field[i]++;
		trim_end(e->field[i]);
	}
	return (1);
}

static void
begin_run(struct run *r, void *lib, enum mode mode, const char *primary)
{
	memset(r, 0, sizeof(*r));
	r->lib = lib;
	r->mode = mode;
	r->primary = primary;
	r->call_index = -1;
}

/* The prelude and then the contract, on a fresh set of variables. */
static enum verdict
judge(const struct table *t, const struct entry *e, void *lib, enum mode mode,
    char *why)
{
	struct run *r = aligned_alloc(VAR_ALIGN, sizeof(*r));
	enum verdict v;
	char *all;
	size_t size = strlen(t->prelude) + strlen(e->field[5]) + 2;

	if (r != NULL)
		memset(r, 0, sizeof(*r));
	if (r == NULL)
		return (snprintf(why, WHY_BYTES, "out of memory"), V_ERROR);
	if ((all = malloc(size)) == NULL) {
		free(r);
		return (snprintf(why, WHY_BYTES, "out of memory"), V_ERROR);
	}
	begin_run(r, lib, mode, e->field[1]);
	snprintf(all, size, "%s;%s", t->prelude, e->field[5]);
	collect_assertions(r, all);
	v = r->too_many ? V_ERROR : run_contract(r, all);
	if (r->too_many)
		snprintf(r->why, WHY_BYTES, "more than %d checks in one contract", MAX_ASSERTS);
	if (v == V_PASS && !r->primary_seen) {
		snprintf(r->why, WHY_BYTES, "the contract does not call %s", e->field[1]);
		v = V_ERROR;
	}
	snprintf(why, WHY_BYTES, "%s", r->why);
	free(all);
	free(r);
	return (v);
}

static const char *
observed_name(enum verdict v)
{
	return (v == V_ABSENT ? "symbol-absent" : v == V_NOTSUP ? "not-supported" :
	    v == V_REFUSED ? "refused" : "other");
}

/* A row without a red test says why in one sentence: no-known-path,
 * needs-hardware, or row-wrong (the inventory names a function the public
 * documentation does not have).  Such an entry is not run. */
static int
is_exempt(const char *reason)
{
	return (strncmp(reason, "no-known-path:", 14) == 0 ||
	    strncmp(reason, "needs-hardware:", 15) == 0 ||
	    strncmp(reason, "row-wrong:", 10) == 0);
}

/* The reasons a function is red for: a fixed list.  The engine of the
 * libraries can meet the first two; form-refused, type-absent and effect-absent belong to
 * the compiler runner. */
static int
is_reason_code(const char *reason)
{
	return (strcmp(reason, "symbol-absent") == 0 ||
	    strcmp(reason, "not-supported") == 0 ||
	    strcmp(reason, "refused") == 0 ||
	    strcmp(reason, "form-refused") == 0 ||
	    strcmp(reason, "type-absent") == 0 ||
	    strcmp(reason, "effect-absent") == 0);
}

/* What kind of contract an entry has, found by the models. */
struct kinds {
	int refusal_only;	/* the promise starts with "refusal-only" */
	int weak;		/* no written value and no state is asserted */
};

static int models_check(const struct table *t, const struct entry *e, char *why,
    struct kinds *kinds);

/* The entry against the library. 0 fine, 1 a finding, 2 an error. */
static int
judge_real(const struct table *t, const struct entry *e, void *lib)
{
	char why[WHY_BYTES] = "";
	enum verdict v;
	struct kinds kinds = { 0, 0 };
	const char *reason = e->field[2];

	if (is_exempt(reason)) {
		printf("skipped %s %s (%s)\n", e->field[0], e->field[1], reason);
		return (0);
	}
	if (!is_reason_code(reason)) {
		printf("error %s the reason %s is not one of symbol-absent, "
		    "not-supported, form-refused, type-absent, effect-absent, no-known-path:, "
		    "needs-hardware:, row-wrong:\n", e->field[0], reason);
		return (2);
	}
	/* a contract that cannot be read or cannot judge is an error, also for
	 * a function that is absent */
	if (models_check(t, e, why, &kinds) != 0) {
		printf("error %s %s\n", e->field[0], why);
		return (2);
	}
	/* the function itself comes first: when it is absent nothing else
	 * the contract needs matters */
	v = resolve_symbol(lib, e->field[1]) == NULL ? V_ABSENT :
	    judge(t, e, lib, M_REAL, why);
	if (v == V_ERROR) {
		printf("error %s %s\n", e->field[0], why);
		return (2);
	}
	if (v == V_PASS && kinds.refusal_only) {
		/* only the refusals are known for this row: the function itself
		 * is not judged, so the row does not move to covered */
		printf("refusals-there %s %s: the refusals are there, the function "
		    "itself is not judged\n", e->field[0], e->field[1]);
		return (1);
	}
	if (v == V_PASS) {
		printf("now-passes %s %s: move the row to covered\n", e->field[0],
		    e->field[1]);
		return (1);
	}
	if (strcmp(observed_name(v), reason) == 0 && kinds.refusal_only) {
		printf("refusal-only-ok %s %s (%s)\n", e->field[0], e->field[1],
		    reason);
		return (0);
	}
	if (strcmp(observed_name(v), reason) == 0) {
		printf("red-ok %s %s (%s)\n", e->field[0], e->field[1], reason);
		return (0);
	}
	printf("wrong-reason %s %s recorded=%s observed=%s (%s)\n", e->field[0],
	    e->field[1], reason, observed_name(v), why);
	return (1);
}

/* The models: right passes, the three wrong ones fail.  0 fine, 2 with the
 * reason in why.  A refusal-only entry is the exception to the stub that
 * always answers an error: it must be satisfied by it (else the word is not
 * true and has to go). */
static int
models_check(const struct table *t, const struct entry *e, char *why,
    struct kinds *kinds)
{
	char other[WHY_BYTES] = "";
	enum verdict good, zero, skew, fail;
	struct run *probe;
	int with_values;

	if (is_exempt(e->field[2]))
		return (strlen(strchr(e->field[2], ':') + 1) < 3 ?
		    snprintf(why, WHY_BYTES, "an exemption needs its sentence after the colon"), 2 : 0);
	good = judge(t, e, NULL, M_GOOD, why);
	zero = judge(t, e, NULL, M_ZERO, other);
	skew = judge(t, e, NULL, M_SKEW, other);
	fail = judge(t, e, NULL, M_FAIL, other);
	/* a row for which only refusals can be known says so in its promise */
	kinds->refusal_only = strncmp(e->field[4], "refusal-only", 12) == 0;
	probe = calloc(1, sizeof(*probe));
	if (probe == NULL)
		return (snprintf(why, WHY_BYTES, "out of memory"), 2);
	collect_assertions(probe, e->field[5]);
	with_values = probe->nasserts > 0;
	free(probe);
	/* only a contract with a step that works can be met by a function that
	 * does nothing and says OK */
	kinds->weak = !with_values && !kinds->refusal_only &&
	    (strstr(e->field[5], "==OK") != NULL || strstr(e->field[5], "== OK") != NULL);
	if (good == V_PASS && kinds->refusal_only && fail != V_PASS) {
		snprintf(why, WHY_BYTES, "the promise says refusal-only, but the contract "
		    "has a step that works (a stub that always answers an error fails it): "
		    "drop the word");
		return (2);
	}
	if (good == V_PASS && zero != V_PASS && (kinds->refusal_only || fail != V_PASS) &&
	    (!with_values || skew != V_PASS))
		return (0);
	if (good == V_PASS)
		snprintf(why, WHY_BYTES, "the contract cannot tell right from wrong "
		    "(nothing=%d wrongvalues=%d alwayserror=%d)", zero, skew, fail);
	return (2);
}

static int
judge_models(const struct table *t, const struct entry *e)
{
	char why[WHY_BYTES] = "";
	struct kinds kinds = { 0, 0 };

	if (models_check(t, e, why, &kinds) != 0) {
		printf("error %s %s\n", e->field[0], why);
		return (2);
	}
	if (is_exempt(e->field[2])) {
		printf("selftest-ok %s (exempt: %s)\n", e->field[0], e->field[2]);
		return (0);
	}
	printf("selftest-ok %s\n", e->field[0]);
	/* a contract that asserts no written value and no state is satisfied by
	 * a function that says OK to good arguments, an error to bad ones, and
	 * does nothing: it is listed, not refused */
	if (kinds.weak)
		printf("weak-contract %s %s: no written value and no state is asserted\n",
		    e->field[0], e->field[1]);
	return (0);
}

static int
read_directive(struct table *t, char *line)
{
	char *rest = strchr(line, ' ');
	char *field;
	size_t size;

	if (rest == NULL)
		return (0);
	*rest++ = '\0';
	if (strcmp(line, "@area") == 0)
		field = t->area, size = sizeof(t->area);
	else if (strcmp(line, "@lib") == 0)
		field = t->lib, size = sizeof(t->lib);
	else if (strcmp(line, "@prelude") == 0)
		field = t->prelude, size = sizeof(t->prelude);
	else if (strcmp(line, "@profile") == 0)
		field = t->profile, size = sizeof(t->profile);
	else
		return (0);
	if (strlen(rest) >= size)
		return (0);
	snprintf(field, size, "%s", rest);
	return (1);
}

struct options {
	int selftest;
	const char *libdir;
};

static void *
open_library(const struct options *o, const struct table *t)
{
	char path[1024];

	if (o->selftest)
		return (NULL);
	snprintf(path, sizeof(path), "%s/%s", o->libdir, t->lib);
	return (dlopen(path, RTLD_NOW | RTLD_GLOBAL));
}

static int
handle_entry(const struct options *o, const struct table *t, char *line, void *lib)
{
	struct entry e;

	if (!split_entry(line, &e)) {
		printf("error %s: an entry has six fields separated by |\n", line);
		return (2);
	}
	return (o->selftest ? judge_models(t, &e) : judge_real(t, &e, lib));
}

/* One line of a table: 0 fine, 1 skip it, 2 an error already told. */
static int
table_line(const struct options *o, struct table *t, char *line, const char *where,
    void **lib, int *entries)
{
	if (line[0] == '\0' || line[0] == '#')
		return (0);
	if (line[0] == '@') {
		char word[NAME_BYTES];

		snprintf(word, sizeof(word), "%s", line);
		if (read_directive(t, line))
			return (0);
		return (printf("error %s: unknown directive, or a value too long: %s\n",
		    where, strtok(word, " ")), 2);
	}
	if (*lib == NULL && !o->selftest && (*lib = open_library(o, t)) == NULL)
		return (printf("error %s: cannot open %s: %s\n", where, t->lib, dlerror()), 3);
	(*entries)++;
	return (handle_entry(o, t, line, *lib) + 10);
}

static int
run_table_lines(const struct options *o, struct table *t, FILE *f, char *line,
    const char *path, void **lib, int *entries)
{
	char where[512];
	int worst = 0, rc, lineno = 0;

	while (fgets(line, LINE_BYTES, f) != NULL) {
		snprintf(where, sizeof(where), "%s:%d", path, ++lineno);
		if (strlen(line) == LINE_BYTES - 1 && line[LINE_BYTES - 2] != '\n') {
			printf("error %s: the line is too long\n", where);
			return (2);
		}
		trim_end(line);
		rc = table_line(o, t, line, where, lib, entries);
		if (rc == 3)
			return (2);
		rc = rc >= 10 ? rc - 10 : rc;
		worst = rc > worst ? rc : worst;
	}
	return (worst);
}

static int
run_table(const struct options *o, const char *path)
{
	struct table t;
	char *line = malloc(LINE_BYTES);
	int worst, entries = 0;
	void *lib = NULL;
	FILE *f = line != NULL ? fopen(path, "r") : NULL;

	if (f == NULL) {
		free(line);
		return (printf("error cannot read %s\n", path), 2);
	}
	memset(&t, 0, sizeof(t));
	worst = run_table_lines(o, &t, f, line, path, &lib, &entries);
	fclose(f);
	free(line);
	if (worst != 2 && entries == 0) {
		printf("error %s: the table has no entry\n", path);
		return (2);
	}
	return (worst);
}

int
main(int argc, char **argv)
{
	struct options o = { 0, NULL };
	int i = 1, worst = 0, rc;

	if (i < argc && strcmp(argv[i], "--selftest") == 0) {
		o.selftest = 1;
		i++;
	}
	if (argc - i < (o.selftest ? 1 : 2)) {
		fprintf(stderr, "usage: red_probe LIBDIR TABLE...\n"
		    "       red_probe --selftest TABLE...\n");
		return (2);
	}
	if (!o.selftest)
		o.libdir = argv[i++];
	for (; i < argc; i++) {
		rc = run_table(&o, argv[i]);
		worst = rc > worst ? rc : worst;
	}
	return (worst);
}
