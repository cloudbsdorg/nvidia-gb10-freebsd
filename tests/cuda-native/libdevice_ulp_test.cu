/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * libdevice_ulp_test.cu - the host ULP suite of the cuda-native libdevice
 * (Track #2433, S4b).  Despite the suffix this is a HOST program: it is built
 * as C++ (-x c++ -DCN_LIBDEVICE_HOST) together with the very sources of the
 * device library (lib/cuda-native/libdevice/libdevice.cu and its parts), and
 * cuda_native_host_math.h models the PTX approximations those parts use to
 * their documented error.  The device truth is the libdevice-ulp row of the
 * test boot, which runs libdevice_ulp_device.cu on the GPU.
 *
 *   libdevice_ulp_test [--domain NAME] [--list] [--help]
 *
 * Exit status: 0 every row ok, 1 a row failed, 2 a usage error.
 */
#include "libdevice/harness.h"
#include "libdevice.cu"

#include "libdevice/cases_int.inc"
#include "libdevice/cases_convert.inc"
#include "libdevice/cases_fp64_explog.inc"
#include "libdevice/cases_fp64_trig.inc"
#include "libdevice/cases_fp64_hyper.inc"
#include "libdevice/cases_basic.inc"
#include "libdevice/cases_fp32.inc"
#include "libdevice/cases_erf.inc"
#include "libdevice/cases_special.inc"
#include "libdevice/cases_fast.inc"
#include "libdevice/cases_edges.inc"

#ifdef LIBDEVICE_SELFTEST_BROKEN
/* The checker must fail a function above its bound: this one is one ulp off. */
static float selftest_one_ulp_over(float x) { return std::isfinite(x) ? std::nextafterf(x, INFINITY) : x; }
static float selftest_exact(float x) { return x; }
static void run_selftest()
{
	ld::Range r = {1.0L, 100.0L, ld::CLASS_NORMAL};
	ld::run1<float>("__selftest_one_ulp_over", selftest_one_ulp_over, [](long double x) { return x; }, r, 0.5);
	ld::run1<float>("__selftest_exact", selftest_exact, [](long double x) { return x; }, r, 0.0);
	/* two arguments and double: x is returned where y is expected (asymmetric),
	 * and the product is right */
	ld::run2<double>("__selftest_run2_asym", [](double x, double) { return x; },
	    [](long double, long double y) { return y; }, r, r, 0.5);
	ld::run2<double>("__selftest_run2_ok", [](double x, double y) { return x * y; },
	    [](long double x, long double y) { return x * y; }, r, r, 0.5);
	/* the exact-rounding checker: a sum rounded up where down is expected */
	/* three arguments: the third is returned where the sum is expected */
	ld::run3<float>("__selftest_run3_wrong", [](float, float, float c) { return c; },
	    [](long double a, long double b, long double) { return a + b; }, ld::Range{1.0L, 100.0L, ld::CLASS_NORMAL}, 0.5);
	/* rows of one name length must not share one stream of arguments */
	ld::row_exact("__selftest_seeds_differ", ld::name_seed("__nv_fadd_rn") == ld::name_seed("__nv_fmul_rn"));
	ld::Range w = {-1.0e30L, 1.0e30L, ld::CLASS_ALL};
	ld::rounded2<float>("__selftest_round_wrong", [](float a, float b) { return __nvvm_add_rp_f(a, b); },
	    [](long double a, long double b) { return ld::ext_add(a, b, ld::DIR_RD); }, ld::DIR_RD, w);
	/* a double argument that is not a float: rounding up where down is expected */
	ld::rounded1<float, double>("__selftest_d2f_wrong",
	    [](double a) { return __nvvm_d2f_rp(a); }, [](long double a) { return ld::Ext{a, 0}; }, ld::DIR_RD, w);
	ld::rounded2<float>("__selftest_round_ok", [](float a, float b) { return __nvvm_add_rm_f(a, b); },
	    [](long double a, long double b) { return ld::ext_add(a, b, ld::DIR_RD); }, ld::DIR_RD, w);
}
#endif

struct Domain {
	const char *name;
	void (*run)();
};

static const Domain domains[] = {
	{"int", run_int},
	{"convert", run_convert},
	{"fp64-exp-log", run_fp64_explog},
	{"fp64-trig", run_fp64_trig},
	{"fp64-hyper", run_fp64_hyper},
	{"basic", run_basic},
	{"fp32", run_fp32},
	{"erf", run_erf},
	{"special", run_special},
	{"fast", run_fast},
	{"edges", run_edges},
#ifdef LIBDEVICE_SELFTEST_BROKEN
	{"selftest", run_selftest},
#endif
};
enum { DOMAIN_COUNT = sizeof(domains) / sizeof(domains[0]) };
enum { EXIT_OK = 0, EXIT_ROW_FAILED = 1, EXIT_USAGE = 2 };

static void usage(FILE *f)
{
	std::fprintf(f, "usage: libdevice_ulp_test [--domain NAME] [--list] [--help]\n"
	    "  runs the ULP and equality rows of the libdevice parts built as host code;\n"
	    "  --domain NAME  run one domain (see --list); default every domain\n"
	    "  --list         print the domain names\n"
	    "  exit status: 0 all rows ok, 1 a row failed, 2 usage error\n");
}

int main(int argc, char **argv)
{
	const char *only = nullptr;
	for (int i = 1; i < argc; i++) {
		if (!std::strcmp(argv[i], "--help")) {
			usage(stdout);
			return EXIT_OK;
		} else if (!std::strcmp(argv[i], "--list")) {
			for (int d = 0; d < DOMAIN_COUNT; d++)
				std::printf("%s\n", domains[d].name);
			return EXIT_OK;
		} else if (!std::strcmp(argv[i], "--domain") && i + 1 < argc) {
			only = argv[++i];
		} else {
			std::fprintf(stderr, "libdevice_ulp_test: unknown argument: %s\n", argv[i]);
			usage(stderr);
			return EXIT_USAGE;
		}
	}
	bool found = only == nullptr;
	for (int d = 0; d < DOMAIN_COUNT; d++) {
		if (only && std::strcmp(only, domains[d].name))
			continue;
		found = true;
		std::printf("domain %s\n", domains[d].name);
		domains[d].run();
	}
	if (!found) {
		std::fprintf(stderr, "libdevice_ulp_test: no domain named %s\n", only);
		return EXIT_USAGE;
	}
	std::printf("%d rows, %d failed\n", ld::g_stats.total, ld::g_stats.failed);
	return ld::g_stats.failed ? EXIT_ROW_FAILED : EXIT_OK;
}
