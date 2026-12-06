/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gpudecide_core.c - the registry, the factory and the decision pipeline.
 *
 * The registry is the linker set gpudecide_providers: every provider in it
 * is asked, for every device, whether it claims that device.  The core
 * never names a provider; it only compares the numbers the providers
 * return.
 *
 * The pipeline of one device, in the order of the design (6.3):
 *   1. enumerate (the parser, in gpudecide_parse.c)
 *   2. match: the factory; the highest provider score claims the device, a
 *      tie is broken by the provider name, a provider error never falls
 *      through to a lower-scoring provider
 *   3. the policy check: the generation rank against the policy floor
 *   4. the per-arch check: the candidates and the firmware against the
 *      host architecture
 *   5. the core arch filter
 *   6. the binding: the highest candidate score, a tie is broken by the name
 *
 * Every one of those steps reads only struct dev_match, so the core needs
 * no vendor knowledge.
 */
#include <sys/cdefs.h>
#include <sys/linker_set.h>
#include <sys/wait.h>

#include <errno.h>
#include <spawn.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "gpudecide_internal.h"

/* The default input: the device list of the running system.  The command
 * is a fixed path and a fixed argument list; no shell is involved, so no
 * user input can reach it.  The test build names its own path (the stub in
 * tests/gpu_decide/), so the failure paths of the command can be driven. */
#ifndef GPUDECIDE_PCICONF_PATH
#define GPUDECIDE_PCICONF_PATH	"/usr/sbin/pciconf"
#endif

extern char **environ;

SET_DECLARE(gpudecide_providers, struct gpudecide_provider_entry);

/* One claim: a provider and what it said about the device. */
struct gpudecide_claim {
	const struct dev_provider_ops *ops;
	struct dev_match match;
};

/* What the factory decided about one device. */
enum factory_outcome {
	FACTORY_ERROR,		/* a provider failed */
	FACTORY_NONE,		/* no provider names the device */
	FACTORY_CLAIMED		/* a provider claims it */
};

struct factory_result {
	enum factory_outcome outcome;
	const struct gpudecide_claim *winner;	/* the provider that claims it */
	int tie;			/* another provider has the same score */
	const char *failed;			/* the provider that failed */
	int error;				/* the errno of the failure */
};

/* ---- helpers ------------------------------------------------------------ */

/* Is the host architecture one of the architectures of a list? */
static int
arch_in(const char *const *archs, size_t narchs, const char *arch)
{
	size_t i;

	for (i = 0; i < narchs; i++) {
		if (archs[i] != NULL && strcmp(archs[i], arch) == 0)
			return (1);
	}
	return (0);
}

/* Set the refusal of a device: its decision, its code, its reason and the
 * step that would change it. */
static void
set_refusal(struct gpudecide_device *dev, const char *decision,
    const char *code, const char *reason, const char *next)
{
	dev->decision = decision;
	snprintf(dev->reason_code, sizeof(dev->reason_code), "%s", code);
	snprintf(dev->reason, sizeof(dev->reason), "%s", reason);
	snprintf(dev->next, sizeof(dev->next), "%s", next);
}

/* The refusal of a device that is not built for the host: the plain reason
 * names which one it was. */
static void
set_not_built(struct gpudecide_device *dev, const char *what, const char *arch)
{
	char code[32];
	char why[256];
	char next[256];

	if (what == NULL)
		what = "unknown";
	snprintf(code, sizeof(code), "%s_%s", GPUDECIDE_NOT_BUILT, arch);
	snprintf(why, sizeof(why), "%s is not built for %s", what, arch);
	snprintf(next, sizeof(next),
	    "build %s for %s, or use a host it is built for", what, arch);
	set_refusal(dev, GPUDECIDE_REFUSED, code, why, next);
}

/* ---- the factory -------------------------------------------------------- */

/* The name of a provider or of a candidate, or the empty string when there
 * is none: a comparison never dereferences a NULL. */
static const char *
name_or_empty(const char *s)
{
	return (s != NULL ? s : "");
}

/* The provider that claims the device: the highest score wins, and a tie is
 * broken by the provider name. */
static const struct gpudecide_claim *
pick_claim(struct gpudecide_claim *claims, size_t nclaims, int *tie)
{
	size_t i, best = 0;

	for (i = 1; i < nclaims; i++) {
		if (claims[i].ops->score > claims[best].ops->score ||
		    (claims[i].ops->score == claims[best].ops->score &&
		    strcmp(name_or_empty(claims[i].ops->name),
		    name_or_empty(claims[best].ops->name)) < 0))
			best = i;
	}
	for (i = 0; i < nclaims; i++) {
		if (i != best && claims[i].ops->score == claims[best].ops->score)
			*tie = 1;
	}
	return (&claims[best]);
}

/* Ask every provider whether it claims the device. */
static struct factory_result
run_factory(const struct dev_id *id, struct gpudecide_claim *claims,
    size_t maxclaims)
{
	struct factory_result fr;
	struct gpudecide_provider_entry **e;
	size_t nclaims = 0;

	fr.outcome = FACTORY_NONE;
	fr.winner = NULL;
	fr.tie = 0;
	fr.failed = NULL;
	fr.error = 0;

	SET_FOREACH(e, gpudecide_providers) {
		const struct dev_provider_ops *p;
		struct dev_match cm;
		int rc;

		if (*e == NULL || (*e)->ops == NULL)
			continue;
		p = (*e)->ops;
		if (p->match == NULL)
			continue;
		memset(&cm, 0, sizeof(cm));
		cm.generation_rank = GPUDECIDE_RANK_NONE;
		cm.policy_min_rank = GPUDECIDE_RANK_NONE;
		rc = p->match(id, &cm);
		if (rc == DEV_NOT_MINE)
			continue;
		if (rc != DEV_MINE) {
			/* An error of a provider is a decision of its own; it
			 * never falls through to a lower-scoring provider. */
			if (fr.failed == NULL) {
				fr.failed = p->name;
				fr.error = rc;
				fr.outcome = FACTORY_ERROR;
			}
			continue;
		}
		if (nclaims == maxclaims) {
			if (fr.failed == NULL) {
				fr.failed = p->name;
				fr.error = E2BIG;
				fr.outcome = FACTORY_ERROR;
			}
			continue;
		}
		claims[nclaims].ops = p;
		claims[nclaims].match = cm;
		nclaims++;
	}
	if (fr.outcome == FACTORY_ERROR || nclaims == 0)
		return (fr);

	fr.outcome = FACTORY_CLAIMED;
	fr.winner = pick_claim(claims, nclaims, &fr.tie);
	return (fr);
}

/* ---- the decision of one device ----------------------------------------- */

/* Is the rank one a provider set?  GPUDECIDE_RANK_NONE says it did not. */
static int
rank_known(int rank)
{
	return (rank > GPUDECIDE_RANK_NONE);
}

/* 3. the policy check comes before every architecture check. */
static int
policy_refuses(const struct dev_match *m, struct gpudecide_device *dev)
{
	char why[256];

	/* A floor with no known generation fails closed: an unrated device
	 * never passes a floor. */
	if (rank_known(m->policy_min_rank) && !rank_known(m->generation_rank)) {
		snprintf(why, sizeof(why),
		    "the generation of the device is not known, so it cannot "
		    "be checked against the policy floor (rank %d)",
		    m->policy_min_rank);
		set_refusal(dev, GPUDECIDE_REFUSED,
		    GPUDECIDE_UNKNOWN_GENERATION, why,
		    "update the provider record for this device");
		return (1);
	}
	if (rank_known(m->generation_rank) && rank_known(m->policy_min_rank) &&
	    m->generation_rank < m->policy_min_rank) {
		snprintf(why, sizeof(why),
		    "generation %s is below the policy floor (rank %d of %d)",
		    m->generation != NULL ? m->generation : "unknown",
		    m->generation_rank, m->policy_min_rank);
		set_refusal(dev, GPUDECIDE_REFUSED, GPUDECIDE_BELOW_POLICY, why,
		    "use a device of a newer generation");
		return (1);
	}
	return (0);
}

/* 4. the per-arch build check: a candidate that covers the host
 * architecture, and the firmware the device needs, built for it. */
static int
arch_refuses(const struct dev_match *m, const char *arch,
    struct gpudecide_device *dev)
{
	size_t i;
	int covered = 0, anyarch = 0;

	for (i = 0; i < m->ncandidates; i++) {
		const struct dev_candidate *c = &m->candidates[i];

		if (arch_in(c->archs, c->narchs, arch))
			covered = 1;
		if (c->narchs > 0)
			anyarch = 1;
	}
	if (!covered) {
		if (!anyarch) {
			/* The record offers candidates, and none of them
			 * is built for any architecture: the policy admits
			 * the device and no backend of ours covers it. */
			set_refusal(dev, GPUDECIDE_REFUSED, GPUDECIDE_UNCOVERED,
			    "no backend of ours covers this device",
			    "a backend for this device is not built yet");
			return (1);
		}
		for (i = 0; i < m->ncandidates; i++) {
			if (!arch_in(m->candidates[i].archs,
			    m->candidates[i].narchs, arch))
				break;
		}
		set_not_built(dev, m->candidates[i].name, arch);
		return (1);
	}
	for (i = 0; i < m->nfirmware; i++) {
		const struct dev_firmware *f = &m->firmware[i];

		if (arch_in(f->archs, f->narchs, arch))
			continue;
		set_not_built(dev, f->image, arch);
		return (1);
	}
	return (0);
}

/* Can the candidate be bound on this host: it has a name and covers the
 * architecture.  Both loops of bind_backend use this one test. */
static int
candidate_binds(const struct dev_candidate *c, const char *arch)
{
	return (c->name != NULL && arch_in(c->archs, c->narchs, arch));
}

/* 5 and 6. the core arch filter and the binding: the highest candidate
 * score that covers the host wins, a tie is broken by the name (the name
 * that sorts first).  A candidate with no name cannot be bound and takes no
 * part in the tie: a record that names nothing offers nothing to load. */
static int
bind_backend(const struct dev_match *m, const char *arch,
    struct gpudecide_device *dev, int *tie)
{
	size_t i, best = 0;
	int nbind = 0;

	for (i = 0; i < m->ncandidates; i++) {
		const struct dev_candidate *c = &m->candidates[i];

		if (!candidate_binds(c, arch))
			continue;
		if (nbind == 0) {
			best = i;
			nbind = 1;
			continue;
		}
		if (c->score > m->candidates[best].score ||
		    (c->score == m->candidates[best].score &&
		    strcmp(c->name, m->candidates[best].name) < 0))
			best = i;
	}
	if (nbind == 0) {
		set_refusal(dev, GPUDECIDE_REFUSED, GPUDECIDE_UNCOVERED,
		    "no backend of ours covers this device",
		    "a backend for this device is not built yet");
		return (1);
	}
	for (i = 0; i < m->ncandidates; i++) {
		const struct dev_candidate *c = &m->candidates[i];

		if (i == best || !candidate_binds(c, arch))
			continue;
		if (c->score == m->candidates[best].score)
			*tie = 1;
	}
	dev->backend = m->candidates[best].name;
	dev->decision = GPUDECIDE_SUPPORTED;
	return (0);
}

/* Copy what the provider said about the device into the device. */
static void
copy_match(struct gpudecide_device *dev, const struct gpudecide_claim *win)
{
	const struct dev_match *m = &win->match;
	struct dev_desc desc;

	dev->provider = win->ops->name;
	dev->family = m->family;
	dev->generation = m->generation;
	dev->generation_rank = m->generation_rank;
	dev->record_version = win->ops->record_version;
	/* A count without the list it counts is not a list: the core keeps
	 * the count of the list it was given, never a count of its own. */
	dev->features = m->features;
	dev->nfeatures = (m->features != NULL) ? m->nfeatures : 0;
	dev->firmware = m->firmware;
	dev->nfirmware = (m->firmware != NULL) ? m->nfirmware : 0;

	memset(&desc, 0, sizeof(desc));
	if (win->ops->describe != NULL && win->ops->describe(m, &desc) != 0) {
		desc.name = NULL;
		desc.vendor = NULL;
	}
	dev->name = desc.name;
	dev->vendor = desc.vendor;
}

/* 4. a refusal the provider sets itself. */
static int
provider_refuses(const struct dev_match *m, struct gpudecide_device *dev)
{
	if (m->refuse_code == NULL)
		return (0);
	set_refusal(dev, GPUDECIDE_REFUSED, m->refuse_code,
	    m->refuse_reason != NULL ? m->refuse_reason :
	    "the provider refused this device",
	    m->next != NULL ? m->next : "none, the provider refused it");
	return (1);
}

/* Returns 0, or -1 when the warnings of the device could not be stored: a
 * decision whose warnings are lost is not reported. */
static int
decide_device(struct gpudecide_device *dev, const char *arch)
{
	struct gpudecide_claim claims[GPUDECIDE_MAX_PROVIDERS];
	struct factory_result fr;
	const struct dev_match *m;
	const char *warnings[GPUDECIDE_MAX_WARNINGS];
	size_t nwarnings = 0;
	size_t i;
	int candidate_tie = 0;

	/* No provider named the device yet: there is no generation, so
	 * there is no rank either. */
	dev->generation_rank = -1;

	/* 2. the factory. */
	fr = run_factory(&dev->id, claims, GPUDECIDE_MAX_PROVIDERS);
	if (fr.outcome == FACTORY_ERROR) {
		char why[256];

		snprintf(why, sizeof(why), "the provider %s failed: %s",
		    fr.failed != NULL ? fr.failed : "unknown",
		    strerror(fr.error));
		dev->provider = fr.failed;
		set_refusal(dev, GPUDECIDE_PROVIDER_ERROR,
		    GPUDECIDE_PROVIDER_ERROR, why, "none, the provider failed");
		goto done;
	}
	if (fr.outcome == FACTORY_NONE) {
		/* Nothing anywhere names this device. */
		set_refusal(dev, GPUDECIDE_NO_PROVIDER, GPUDECIDE_NO_PROVIDER,
		    "no record names this device", "none, it is never loaded");
		goto done;
	}
	m = &fr.winner->match;
	copy_match(dev, fr.winner);

	for (i = 0; i < m->nwarnings && nwarnings < GPUDECIDE_MAX_WARNINGS; i++)
		warnings[nwarnings++] = m->warnings[i];
	if (fr.tie && nwarnings < GPUDECIDE_MAX_WARNINGS)
		warnings[nwarnings++] = GPUDECIDE_PROVIDER_TIE;

	/* 3. the policy check. */
	if (policy_refuses(m, dev))
		goto done;

	/* 4. a refusal the provider sets itself. */
	if (provider_refuses(m, dev))
		goto done;

	/* 5. the record names the device and offers no candidate at all. */
	if (m->ncandidates == 0) {
		set_refusal(dev, GPUDECIDE_REFUSED, GPUDECIDE_NO_PROVIDER_YET,
		    "the record names this device and offers no backend",
		    "a backend for this device is not built yet");
		goto done;
	}

	/* 6. the per-arch check, the arch filter and the binding. */
	if (arch_refuses(m, arch, dev))
		goto done;
	if (bind_backend(m, arch, dev, &candidate_tie))
		goto done;
	if (candidate_tie && nwarnings < GPUDECIDE_MAX_WARNINGS)
		warnings[nwarnings++] = GPUDECIDE_CANDIDATE_TIE;

done:
	if (nwarnings > 0) {
		dev->warnings = GPUDECIDE_CALLOC(nwarnings,
		    sizeof(*dev->warnings));
		if (dev->warnings == NULL) {
			dev->nwarnings = 0;
			return (-1);
		}
		memcpy(dev->warnings, warnings, nwarnings * sizeof(*warnings));
		dev->nwarnings = nwarnings;
	}
	return (0);
}

/* ---- the input ---------------------------------------------------------- */

/* Run the device list command and return the read end of its output.  The
 * command is a fixed path with a fixed argument list: no shell runs, and
 * nothing a person typed can reach it. */
static int
spawn_pciconf(pid_t *child)
{
	int pfd[2];
	posix_spawn_file_actions_t actions;
	static char arg0[] = "pciconf";
	static char arg1[] = "-l";
	char *argv[3];
	int rc;

	if (pipe(pfd) != 0)
		return (-1);
	posix_spawn_file_actions_init(&actions);
	posix_spawn_file_actions_adddup2(&actions, pfd[1], STDOUT_FILENO);
	posix_spawn_file_actions_addclose(&actions, pfd[0]);
	posix_spawn_file_actions_addclose(&actions, pfd[1]);
	argv[0] = arg0;
	argv[1] = arg1;
	argv[2] = NULL;
	rc = posix_spawn(child, GPUDECIDE_PCICONF_PATH, &actions, NULL, argv,
	    environ);
	posix_spawn_file_actions_destroy(&actions);
	close(pfd[1]);
	if (rc != 0) {
		close(pfd[0]);
		errno = rc;
		return (-1);
	}
	return (pfd[0]);
}

/* Open the device list of the run.  Returns 0, or -1 when it could not be
 * opened: the run then carries the errno and the text. */
static int
open_input(const struct gpudecide_config *cfg, FILE **fpp, int *ownp,
    pid_t *childp, struct gpudecide_run *run)
{
	FILE *fp;
	int fd;

	*fpp = NULL;
	*ownp = 0;
	*childp = -1;

	if (cfg->input != NULL) {
		*fpp = cfg->input;
		return (0);
	}
	if (cfg->input_path != NULL) {
		fp = fopen(cfg->input_path, "r");
		if (fp == NULL) {
			run->error = errno;
			snprintf(run->error_text, sizeof(run->error_text),
			    "%s: %s", cfg->input_path, strerror(errno));
			return (-1);
		}
		*fpp = fp;
		*ownp = 1;
		return (0);
	}
	fd = spawn_pciconf(childp);
	if (fd < 0) {
		run->error = errno;
		snprintf(run->error_text, sizeof(run->error_text), "%s: %s",
		    GPUDECIDE_PCICONF_PATH, strerror(errno));
		return (-1);
	}
	fp = GPUDECIDE_FDOPEN(fd, "r");
	if (fp == NULL) {
		int err = errno;

		/* The child and the pipe are ours: close the read end (the
		 * child then ends on SIGPIPE or EOF) and reap it. */
		close(fd);
		(void)waitpid(*childp, NULL, 0);
		*childp = -1;
		run->error = err;
		snprintf(run->error_text, sizeof(run->error_text), "%s: %s",
		    GPUDECIDE_PCICONF_PATH, strerror(err));
		return (-1);
	}
	*fpp = fp;
	*ownp = 1;
	return (0);
}

/* Read the devices of the list and decide each one. */
static int
read_devices(FILE *fp, const char *arch, struct gpudecide_run *run)
{
	char *line = NULL;
	size_t linesz = 0;
	ssize_t len;
	unsigned long lineno = 0;

	while ((len = getline(&line, &linesz, fp)) > 0) {
		struct dev_id id;
		struct gpudecide_device *dev;
		char err[256];
		int prc;

		lineno++;
		err[0] = '\0';
		prc = gpudecide_parse_line(line, &id, err, sizeof(err));
		if (prc < 0) {
			run->error = EINVAL;
			snprintf(run->error_text, sizeof(run->error_text),
			    "line %lu: %s", lineno, err);
			free(line);
			return (-1);
		}
		if (prc == 1)
			continue;		/* not a display device */
		if (run->ndevices == GPUDECIDE_MAX_DEVICES) {
			run->error = E2BIG;
			snprintf(run->error_text, sizeof(run->error_text),
			    "too many devices");
			free(line);
			return (-1);
		}
		dev = &run->devices[run->ndevices];
		memset(dev, 0, sizeof(*dev));
		dev->id = id;
		snprintf(dev->label, sizeof(dev->label), "gpu%zu",
		    run->ndevices);
		run->ndevices++;	/* counted first: the free reaches it */
		if (decide_device(dev, arch) != 0) {
			run->error = ENOMEM;
			snprintf(run->error_text, sizeof(run->error_text),
			    "cannot allocate the warnings of a device");
			free(line);
			return (-1);
		}
	}
	free(line);
	if (ferror(fp)) {
		run->error = errno;
		snprintf(run->error_text, sizeof(run->error_text),
		    "the device list could not be read: %s", strerror(errno));
		return (-1);
	}
	return (0);
}

/* The exit code of the run.  It counts the claimed devices only: a device
 * no provider names is not claimed, and it does not make the run a partial
 * one. */
static int
exit_code_of(const struct gpudecide_run *run)
{
	size_t i;
	size_t claimed = 0, served = 0;

	for (i = 0; i < run->ndevices; i++) {
		const struct gpudecide_device *d = &run->devices[i];

		if (strcmp(d->decision, GPUDECIDE_NO_PROVIDER) == 0)
			continue;
		claimed++;
		if (strcmp(d->decision, GPUDECIDE_SUPPORTED) == 0)
			served++;
	}
	if (claimed == 0)
		return (GPUDECIDE_EXIT_UNCLAIMED);
	if (served == claimed)
		return (GPUDECIDE_EXIT_OK);
	if (served == 0)
		return (GPUDECIDE_EXIT_NONE);
	return (GPUDECIDE_EXIT_PARTIAL);
}

/* Wait for the device list command and check what it said.  A command that
 * failed is "could not look", not "no device". */
static int
wait_input(pid_t child, int rc, struct gpudecide_run *run)
{
	int status = 0;

	if (waitpid(child, &status, 0) < 0) {
		if (rc != 0)
			return (rc);
		run->error = errno;
		snprintf(run->error_text, sizeof(run->error_text), "%s: %s",
		    GPUDECIDE_PCICONF_PATH, strerror(errno));
		return (-1);
	}
	if (rc != 0)
		return (rc);
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
		run->error = EIO;
		snprintf(run->error_text, sizeof(run->error_text),
		    "%s failed", GPUDECIDE_PCICONF_PATH);
		return (-1);
	}
	return (0);
}

int
gpudecide_run(const struct gpudecide_config *cfg, struct gpudecide_run *run)
{
	FILE *fp = NULL;
	pid_t child = -1;
	int own_fp = 0;
	int rc = 0;
	size_t i;

	if (cfg == NULL || run == NULL)
		return (-1);
	memset(run, 0, sizeof(*run));

	if (cfg->arch == NULL || cfg->arch[0] == '\0') {
		run->error = EINVAL;
		snprintf(run->error_text, sizeof(run->error_text),
		    "no host architecture");
		run->exit_code = GPUDECIDE_EXIT_NO_LOOK;
		return (-1);
	}

	run->devices = GPUDECIDE_CALLOC(GPUDECIDE_MAX_DEVICES,
	    sizeof(*run->devices));
	if (run->devices == NULL) {
		run->error = ENOMEM;
		snprintf(run->error_text, sizeof(run->error_text),
		    "cannot allocate the device list");
		run->exit_code = GPUDECIDE_EXIT_NO_LOOK;
		return (-1);
	}

	gpudecide_host(&run->host, cfg->arch);

	if (open_input(cfg, &fp, &own_fp, &child, run) != 0) {
		run->exit_code = GPUDECIDE_EXIT_NO_LOOK;
		return (-1);
	}
	if (read_devices(fp, cfg->arch, run) != 0)
		rc = -1;

	/* The stream is closed before the child is waited for: a child that
	 * is still writing would block on a pipe nobody reads. */
	if (own_fp) {
		fclose(fp);
		fp = NULL;
	}
	if (child > 0)
		rc = wait_input(child, rc, run);
	if (rc != 0) {
		run->exit_code = GPUDECIDE_EXIT_NO_LOOK;
		return (-1);
	}

	run->exit_code = exit_code_of(run);
	for (i = 0; i < run->ndevices; i++)
		gpudecide_build_english(&run->devices[i]);

	return (0);
}

void
gpudecide_run_free(struct gpudecide_run *run)
{
	size_t i;

	if (run == NULL)
		return;
	for (i = 0; i < run->ndevices; i++)
		free(run->devices[i].warnings);
	free(run->devices);
	memset(run, 0, sizeof(*run));
}
