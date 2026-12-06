/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * core_test.c - the decision core, driven with the test provider and fake
 * device lists (Track #2455, phase 2 slice 1).
 *
 * The program takes the directory of the fixtures and runs every case of the
 * design (section 14) that this slice covers.  Every check prints "ok" or
 * "FAIL"; the exit status is the number of failures.
 */
#include <sys/cdefs.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <gpudecide/gpudecide.h>

#define FIXTURE_PATH_MAX	1024
#define REASON_MAX		256

static int failures;

static void
ok(const char *name)
{
	printf("ok   %s\n", name);
}

static void
bad(const char *name, const char *why)
{
	printf("FAIL %s: %s\n", name, why);
	failures++;
}

/* The same text is the reason of every failure. */
static void
badf(const char *name, const char *fmt, ...)
{
	char why[REASON_MAX];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(why, sizeof(why), fmt, ap);
	va_end(ap);
	bad(name, why);
}

/* Is the field the text?  A NULL field is never the text. */
static int
is(const char *got, const char *want)
{
	return (got != NULL && strcmp(got, want) == 0);
}

/* Does the list of warnings hold the code? */
static int
has_warning(const struct gpudecide_device *d, const char *code)
{
	size_t i;

	for (i = 0; i < d->nwarnings; i++) {
		if (is(d->warnings[i], code))
			return (1);
	}
	return (0);
}

/* Run one fixture.  Returns the return of gpudecide_run(). */
static int
run_fixture(const char *dir, const char *file, const char *arch,
    struct gpudecide_run *run)
{
	struct gpudecide_config cfg;
	char path[FIXTURE_PATH_MAX];

	snprintf(path, sizeof(path), "%s/%s", dir, file);
	memset(&cfg, 0, sizeof(cfg));
	memset(run, 0, sizeof(*run));
	cfg.arch = arch;
	cfg.input_path = path;
	return (gpudecide_run(&cfg, run));
}

/* The decision of one device: the decision, the provider and the code. */
static int
device_is(const struct gpudecide_device *d, const char *decision,
    const char *provider, const char *code, char *why, size_t whylen)
{
	if (!is(d->decision, decision)) {
		snprintf(why, whylen, "decision %s, want %s",
		    d->decision != NULL ? d->decision : "(null)", decision);
		return (0);
	}
	if (provider != NULL && !is(d->provider, provider)) {
		snprintf(why, whylen, "provider %s, want %s",
		    d->provider != NULL ? d->provider : "(null)", provider);
		return (0);
	}
	if (code != NULL && !is(d->reason_code, code)) {
		snprintf(why, whylen, "code %s, want %s", d->reason_code,
		    code);
		return (0);
	}
	return (1);
}

/* Run one fixture and require exactly one device; 0 on success. */
static int
run_one(const char *dir, const char *file, const char *arch,
    const char *label, struct gpudecide_run *run)
{
	char what[REASON_MAX];

	snprintf(what, sizeof(what), "%s: the run", label);
	if (run_fixture(dir, file, arch, run) != 0) {
		bad(what, run->error_text);
		return (-1);
	}
	if (run->ndevices != 1) {
		snprintf(what, sizeof(what), "%s: one device", label);
		badf(what, "%zu devices", run->ndevices);
		gpudecide_run_free(run);
		return (-1);
	}
	return (0);
}

/* Record the decision of the one device of a run under "<label>: <what>". */
static void
check_decision(const struct gpudecide_run *run, const char *name,
    const char *decision, const char *provider, const char *code)
{
	char why[REASON_MAX];

	if (device_is(&run->devices[0], decision, provider, code, why,
	    sizeof(why)))
		ok(name);
	else
		bad(name, why);
}

/* ---- the cases ---------------------------------------------------------- */

static void
case_features(const char *dir)
{
	struct gpudecide_run run;
	const struct dev_feature *f;

	if (run_fixture(dir, "supported.txt", GPUDECIDE_ARCH_ARM64, &run) != 0) {
		bad("the features of the record: the run", run.error_text);
		return;
	}
	if (run.ndevices != 1) {
		badf("the features of the record: one device", "%zu devices",
		    run.ndevices);
		gpudecide_run_free(&run);
		return;
	}
	if (run.devices[0].nfeatures == 3) {
		ok("supported card: every feature of the record appears");
		f = run.devices[0].features;
		if (f[0].index == 101 && f[0].available && is(f[0].name,
		    "fake_display") && f[0].value == NULL)
			ok("supported card: the first feature is available");
		else
			bad("supported card: the first feature is available",
			    "wrong index, state or name");
		if (f[1].index == 102 && f[1].available && is(f[1].value, "K"))
			ok("supported card: the second feature carries a value");
		else
			bad("supported card: the second feature carries a value",
			    "wrong index, state or value");
		if (f[2].index == 103 && !f[2].available && f[2].reason != NULL)
			ok("supported card: the third feature has a reason");
		else
			bad("supported card: the third feature has a reason",
			    "wrong index, state or reason");
	} else {
		badf("supported card: every feature of the record appears",
		    "%zu features", run.devices[0].nfeatures);
	}
	gpudecide_run_free(&run);
}

static void
case_supported(const char *dir)
{
	struct gpudecide_run run;

	if (run_one(dir, "supported.txt", GPUDECIDE_ARCH_ARM64, "supported card",
	    &run) != 0)
		return;
	ok("supported card: one device");
	check_decision(&run, "supported card: the decision",
	    GPUDECIDE_SUPPORTED, "fake", NULL);
	if (is(run.devices[0].family, "fake_new"))
		ok("supported card: the family");
	else
		badf("supported card: the family", "%s", run.devices[0].family);
	if (is(run.devices[0].generation, "gen3") &&
	    run.devices[0].generation_rank == 3)
		ok("supported card: the generation and its rank");
	else
		badf("supported card: the generation and its rank", "%s rank %d",
		    run.devices[0].generation, run.devices[0].generation_rank);
	if (is(run.devices[0].backend, "fake-a"))
		ok("supported card: the bound backend");
	else
		badf("supported card: the bound backend", "%s",
		    run.devices[0].backend);
	if (run.exit_code == GPUDECIDE_EXIT_OK)
		ok("supported card: the exit code is 0");
	else
		badf("supported card: the exit code is 0", "%d", run.exit_code);
	if (run.devices[0].nfirmware == 1 &&
	    is(run.devices[0].firmware[0].image, "fw_x") &&
	    run.devices[0].firmware[0].narchs == 2)
		ok("supported card: the firmware it needs");
	else
		badf("supported card: the firmware it needs", "%zu images",
		    run.devices[0].nfirmware);
	if (has_warning(&run.devices[0], GPUDECIDE_PROVIDER_TIE))
		ok("supported card: the provider tie is reported");
	else
		bad("supported card: the provider tie is reported", "no warning");
	if (strstr(run.devices[0].english, "supported") != NULL &&
	    strstr(run.devices[0].english, "fake-a") != NULL)
		ok("supported card: the English line");
	else
		badf("supported card: the English line", "%s",
		    run.devices[0].english);
	gpudecide_run_free(&run);
}

static void
case_refused(const char *dir, const char *file, const char *arch,
    const char *code, const char *want_reason, int want_exit,
    const char *name)
{
	struct gpudecide_run run;

	if (run_one(dir, file, arch, name, &run) != 0)
		return;
	check_decision(&run, name, GPUDECIDE_REFUSED, "fake", code);
	if (want_reason != NULL &&
	    strstr(run.devices[0].reason, want_reason) != NULL)
		ok("the refusal names the reason");
	else
		badf("the refusal names the reason", "%s",
		    run.devices[0].reason);
	if (run.devices[0].next[0] != '\0')
		ok("the refusal carries the next step");
	else
		bad("the refusal carries the next step", "empty");
	if (run.exit_code == want_exit)
		ok("the exit code of the refusal");
	else
		badf("the exit code of the refusal", "%d, want %d",
		    run.exit_code, want_exit);
	gpudecide_run_free(&run);
}

/* A score tie where one candidate has no name: the unnamed candidate cannot
 * be bound and takes no part in the tie, so the named one is bound and no
 * tie is reported. */
static void
case_unnamed(const char *dir)
{
	struct gpudecide_run run;

	if (run_one(dir, "unnamed.txt", GPUDECIDE_ARCH_ARM64, "unnamed tie",
	    &run) != 0)
		return;
	check_decision(&run, "unnamed tie: the decision",
	    GPUDECIDE_SUPPORTED, "fake", NULL);
	if (is(run.devices[0].backend, "fake-named"))
		ok("unnamed tie: the named candidate is bound");
	else
		bad("unnamed tie: the named candidate is bound", "wrong backend");
	if (!has_warning(&run.devices[0], GPUDECIDE_CANDIDATE_TIE))
		ok("unnamed tie: no tie is reported");
	else
		bad("unnamed tie: no tie is reported", "a tie warning");
	gpudecide_run_free(&run);
}

static void
case_no_provider(const char *dir)
{
	struct gpudecide_run run;

	if (run_one(dir, "no_provider.txt", GPUDECIDE_ARCH_ARM64, "no provider",
	    &run) != 0)
		return;
	ok("no provider: one device");
	check_decision(&run, "no provider: the decision",
	    GPUDECIDE_NO_PROVIDER, NULL, GPUDECIDE_NO_PROVIDER);
	if (run.devices[0].provider == NULL && run.devices[0].family == NULL &&
	    run.devices[0].backend == NULL)
		ok("no provider: no provider, no family and no backend");
	else
		bad("no provider: no provider, no family and no backend",
		    "a field is set");
	if (run.devices[0].nfeatures == 0)
		ok("no provider: no features");
	else
		badf("no provider: no features", "%zu features",
		    run.devices[0].nfeatures);
	if (run.exit_code == GPUDECIDE_EXIT_UNCLAIMED)
		ok("no provider: the exit code is 3");
	else
		badf("no provider: the exit code is 3", "%d", run.exit_code);
	gpudecide_run_free(&run);
}

static void
case_provider_error(const char *dir)
{
	struct gpudecide_run run;

	if (run_fixture(dir, "provider_error.txt", GPUDECIDE_ARCH_ARM64,
	    &run) != 0) {
		bad("provider error: the run", run.error_text);
		return;
	}
	check_decision(&run, "provider error: the decision",
	    GPUDECIDE_PROVIDER_ERROR, "fake", NULL);
	if (is(run.devices[0].provider, "fake") &&
	    !is(run.devices[0].provider, "fake_low"))
		ok("provider error: the lower provider did not serve it");
	else
		bad("provider error: the lower provider did not serve it",
		    "wrong provider");
	if (run.devices[0].backend == NULL)
		ok("provider error: no backend is bound");
	else
		bad("provider error: no backend is bound", "a backend is bound");
	if (run.exit_code == GPUDECIDE_EXIT_NONE)
		ok("provider error: the exit code is 7");
	else
		badf("provider error: the exit code is 7", "%d", run.exit_code);
	gpudecide_run_free(&run);
}

static void
case_warnings(const char *dir)
{
	struct gpudecide_run run;

	if (run_fixture(dir, "decorated.txt", GPUDECIDE_ARCH_ARM64, &run) != 0) {
		bad("decorator: the run", run.error_text);
		return;
	}
	check_decision(&run, "decorator: the device is supported",
	    GPUDECIDE_SUPPORTED, "fake", NULL);
	if (has_warning(&run.devices[0], "board_decorated"))
		ok("decorator: the warning of the decorator");
	else
		bad("decorator: the warning of the decorator", "no warning");
	if (strstr(run.devices[0].english, "warning: board_decorated") != NULL)
		ok("decorator: the English line carries the warning");
	else
		badf("decorator: the English line carries the warning", "%s",
		    run.devices[0].english);
	gpudecide_run_free(&run);

	if (run_fixture(dir, "candidate_tie.txt", GPUDECIDE_ARCH_ARM64, &run) !=
	    0) {
		bad("candidate tie: the run", run.error_text);
		return;
	}
	if (is(run.devices[0].backend, "fake-tie-a"))
		ok("candidate tie: the name breaks the tie");
	else
		badf("candidate tie: the name breaks the tie", "%s",
		    run.devices[0].backend);
	if (has_warning(&run.devices[0], GPUDECIDE_CANDIDATE_TIE))
		ok("candidate tie: the tie is reported");
	else
		bad("candidate tie: the tie is reported", "no warning");
	gpudecide_run_free(&run);
}

static void
case_two_cards(const char *dir)
{
	struct gpudecide_run a, b;
	const char *decision_a[2], *decision_b[2];
	size_t i, j;

	if (run_fixture(dir, "two_cards.txt", GPUDECIDE_ARCH_AMD64, &a) != 0) {
		bad("two cards: the first run", a.error_text);
		return;
	}
	if (run_fixture(dir, "two_cards_shuffled.txt", GPUDECIDE_ARCH_AMD64,
	    &b) != 0) {
		bad("two cards: the shuffled run", b.error_text);
		gpudecide_run_free(&a);
		return;
	}
	if (a.ndevices == 2 && b.ndevices == 2)
		ok("two cards: two devices in each order");
	else {
		badf("two cards: two devices in each order", "%zu and %zu",
		    a.ndevices, b.ndevices);
		gpudecide_run_free(&a);
		gpudecide_run_free(&b);
		return;
	}
	for (i = 0; i < 2; i++) {
		decision_a[i] = NULL;
		for (j = 0; j < 2; j++) {
			if (strcmp(a.devices[i].id.selector,
			    b.devices[j].id.selector) == 0)
				decision_a[i] = a.devices[i].decision;
		}
		if (decision_a[i] == NULL) {
			bad("two cards: the selector is in both orders",
			    "a selector is missing");
			gpudecide_run_free(&a);
			gpudecide_run_free(&b);
			return;
		}
		for (j = 0; j < 2; j++) {
			if (strcmp(a.devices[i].id.selector,
			    b.devices[j].id.selector) == 0)
				decision_b[i] = b.devices[j].decision;
		}
	}
	ok("two cards: the selector is in both orders");
	for (i = 0; i < 2; i++) {
		if (is(decision_a[i], decision_b[i]))
			ok("two cards: the same decision for the same selector");
		else
			badf("two cards: the same decision for the same selector",
			    "%s and %s", decision_a[i], decision_b[i]);
	}
	if (a.exit_code == GPUDECIDE_EXIT_OK &&
	    b.exit_code == GPUDECIDE_EXIT_OK)
		ok("two cards: the exit code does not depend on the order");
	else
		badf("two cards: the exit code does not depend on the order",
		    "%d and %d", a.exit_code, b.exit_code);
	gpudecide_run_free(&a);
	gpudecide_run_free(&b);
}

static void
case_seven(const char *dir)
{
	struct gpudecide_run run;
	size_t i;

	if (run_fixture(dir, "seven.txt", GPUDECIDE_ARCH_ARM64, &run) != 0) {
		bad("seven cards: the run", run.error_text);
		return;
	}
	if (run.ndevices == 7)
		ok("seven cards: seven records");
	else {
		badf("seven cards: seven records", "%zu records", run.ndevices);
		gpudecide_run_free(&run);
		return;
	}
	for (i = 0; i < run.ndevices; i++) {
		char label[GPUDECIDE_LABEL_MAX];

		snprintf(label, sizeof(label), "gpu%zu", i);
		if (is(run.devices[i].label, label))
			ok("seven cards: every record has its own label");
		else
			badf("seven cards: every record has its own label",
			    "%s, want %s", run.devices[i].label, label);
	}
	if (run.exit_code == GPUDECIDE_EXIT_PARTIAL)
		ok("seven cards: the exit code is 6");
	else
		badf("seven cards: the exit code is 6", "%d", run.exit_code);
	if (run.devices[0].decision != NULL &&
	    is(run.devices[0].decision, GPUDECIDE_SUPPORTED) &&
	    is(run.devices[1].decision, GPUDECIDE_REFUSED))
		ok("seven cards: each card is decided on its own");
	else
		bad("seven cards: each card is decided on its own",
		    "the decisions are not the ones of the fixture");
	gpudecide_run_free(&run);
}

static void
case_selectors(const char *dir)
{
	struct gpudecide_run run;

	if (run_fixture(dir, "selector31.txt", GPUDECIDE_ARCH_ARM64, &run) != 0) {
		bad("a selector of 31 characters: the run", run.error_text);
		return;
	}
	if (run.ndevices == 1 &&
	    strlen(run.devices[0].id.selector) == 31)
		ok("a selector of 31 characters is accepted");
	else
		badf("a selector of 31 characters is accepted", "%zu devices, "
		    "selector %s", run.ndevices, run.devices[0].id.selector);
	gpudecide_run_free(&run);

	if (run_fixture(dir, "selector32.txt", GPUDECIDE_ARCH_ARM64, &run) == 0) {
		bad("a selector of 32 characters is rejected", "the run "
		    "succeeded");
		gpudecide_run_free(&run);
		return;
	}
	if (run.exit_code == GPUDECIDE_EXIT_NO_LOOK)
		ok("a selector of 32 characters is rejected");
	else
		badf("a selector of 32 characters is rejected", "exit %d",
		    run.exit_code);
	if (strstr(run.error_text, "selector") != NULL)
		ok("a selector of 32 characters: the error names the selector");
	else
		badf("a selector of 32 characters: the error names the selector",
		    "%s", run.error_text);
	gpudecide_run_free(&run);
}

static void
case_no_look(const char *dir)
{
	struct gpudecide_run run;

	(void)dir;
	if (run_fixture(dir, "no-such-file.txt", GPUDECIDE_ARCH_ARM64, &run) ==
	    0) {
		bad("an unreadable device list: the run", "the run succeeded");
		gpudecide_run_free(&run);
		return;
	}
	if (run.exit_code == GPUDECIDE_EXIT_NO_LOOK)
		ok("an unreadable device list: the exit code is 4");
	else
		badf("an unreadable device list: the exit code is 4", "%d",
		    run.exit_code);
	gpudecide_run_free(&run);
}

static void
case_no_devices(const char *dir)
{
	struct gpudecide_run run;

	if (run_fixture(dir, "no_devices.txt", GPUDECIDE_ARCH_ARM64, &run) !=
	    0) {
		bad("no display device: the run", run.error_text);
		return;
	}
	if (run.ndevices == 0)
		ok("no display device: no device is decided");
	else
		badf("no display device: no device is decided", "%zu devices",
		    run.ndevices);
	if (run.exit_code == GPUDECIDE_EXIT_UNCLAIMED)
		ok("no display device: the exit code is 3");
	else
		badf("no display device: the exit code is 3", "%d",
		    run.exit_code);
	gpudecide_run_free(&run);
}

static void
case_stream(const char *dir)
{
	struct gpudecide_config cfg;
	struct gpudecide_run run;
	char path[FIXTURE_PATH_MAX];
	FILE *fp;

	snprintf(path, sizeof(path), "%s/supported.txt", dir);
	fp = fopen(path, "r");
	if (fp == NULL) {
		bad("a device list from a stream: the file", "cannot open it");
		return;
	}
	memset(&cfg, 0, sizeof(cfg));
	memset(&run, 0, sizeof(run));
	cfg.arch = GPUDECIDE_ARCH_ARM64;
	cfg.input = fp;
	if (gpudecide_run(&cfg, &run) != 0) {
		bad("a device list from a stream: the run", run.error_text);
		fclose(fp);
		return;
	}
	if (run.ndevices == 1 && run.exit_code == GPUDECIDE_EXIT_OK)
		ok("a device list from a stream is decided");
	else
		bad("a device list from a stream is decided",
		    "wrong count or exit code");
	fclose(fp);
	gpudecide_run_free(&run);
}

int
main(int argc, char *argv[])
{
	const char *dir;

	if (argc != 2) {
		fprintf(stderr, "usage: core_test FIXTUREDIR\n");
		return (2);
	}
	dir = argv[1];

	case_supported(dir);
	case_features(dir);
	case_refused(dir, "below_policy.txt", GPUDECIDE_ARCH_ARM64,
	    GPUDECIDE_BELOW_POLICY, "gen1", GPUDECIDE_EXIT_NONE,
	    "below the policy floor: the decision");
	case_refused(dir, "no_provider_yet.txt", GPUDECIDE_ARCH_ARM64,
	    GPUDECIDE_NO_PROVIDER_YET, "no backend", GPUDECIDE_EXIT_NONE,
	    "no backend yet: the decision");
	case_refused(dir, "not_built_arm64.txt", GPUDECIDE_ARCH_ARM64,
	    "not_built_arm64", "fw_amd", GPUDECIDE_EXIT_NONE,
	    "not built for arm64: the decision");
	case_refused(dir, "uncovered.txt", GPUDECIDE_ARCH_ARM64,
	    GPUDECIDE_UNCOVERED, "no backend of ours", GPUDECIDE_EXIT_NONE,
	    "uncovered: the decision");
	case_refused(dir, "unrated.txt", GPUDECIDE_ARCH_ARM64,
	    GPUDECIDE_UNKNOWN_GENERATION, "not known", GPUDECIDE_EXIT_NONE,
	    "unknown generation under a floor: the decision");
	case_refused(dir, "unnamed_only.txt", GPUDECIDE_ARCH_ARM64,
	    GPUDECIDE_UNCOVERED, "no backend of ours", GPUDECIDE_EXIT_NONE,
	    "only a candidate with no name: the decision");
	case_unnamed(dir);
	case_no_provider(dir);
	case_provider_error(dir);
	case_warnings(dir);
	case_two_cards(dir);
	case_seven(dir);
	case_selectors(dir);
	case_no_look(dir);
	case_no_devices(dir);
	case_stream(dir);

	/* The same firmware on amd64 is built: the device is served. */
	{
		struct gpudecide_run run;
		char why[REASON_MAX];

		if (run_fixture(dir, "not_built_arm64.txt",
		    GPUDECIDE_ARCH_AMD64, &run) != 0) {
			bad("the same card on amd64: the run", run.error_text);
		} else {
			if (device_is(&run.devices[0], GPUDECIDE_SUPPORTED,
			    "fake", NULL, why, sizeof(why)) &&
			    run.exit_code == GPUDECIDE_EXIT_OK)
				ok("the same card on amd64 is supported");
			else
				bad("the same card on amd64 is supported",
				    "the decision or the exit code is wrong");
			gpudecide_run_free(&run);
		}
	}

	printf("failures: %d\n", failures);
	return (failures);
}
