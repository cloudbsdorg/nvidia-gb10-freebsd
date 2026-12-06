/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * <gpudecide/gpudecide.h> - libgpudecide: the vendor-free device decision
 * core.  See gpu-decide(8).
 *
 * The core never names a chip, a vendor or a family.  It reads PCI identity
 * from pciconf(8) output, asks every provider in the registry which one
 * claims a device, and applies the rules the provider's match result carries:
 * the policy floor (the generation rank against the policy floor), the
 * architectures the candidates and the firmware are built for, and the
 * binding of one backend per device.  Every one of those numbers comes from
 * the provider's record; the core compares them and never interprets them.
 *
 * A provider is a struct dev_provider_ops and one registration in the
 * linker set gpudecide_providers (GPUDECIDE_PROVIDER).  The core iterates
 * the set and never names a provider.  A provider that claims a device with
 * DEV_MINE fills the struct dev_match; the fields the core needs for the
 * policy, architecture and firmware checks are all in it, so the core needs
 * no vendor knowledge of its own.
 *
 * PROVISIONAL: the interface and the structures below are frozen at the
 * first package release and not before.
 */
#ifndef _GPUDECIDE_GPUDECIDE_H_
#define _GPUDECIDE_GPUDECIDE_H_

#include <sys/cdefs.h>
#include <sys/linker_set.h>

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* Library API version (shared object libgpudecide.so.1; symbol version
 * GPUDECIDE_1.0). */
#define GPUDECIDE_API_MAJOR	1
#define GPUDECIDE_API_MINOR	0

/* A selector or a version string is refused when its length is greater than
 * or equal to the buffer size, so the NUL always fits: in a 32 byte buffer
 * 31 characters are accepted and 32 are refused.  The parser errors; it
 * never truncates. */
#define DEV_SELECTOR_MAX	32
#define DEV_VERSION_MAX		32

/* The label of a device in one run ("gpu0"). */
#define GPUDECIDE_LABEL_MAX	16
/* The English line of one device. */
#define GPUDECIDE_ENGLISH_MAX	512

/* The return of match().  DEV_NOT_MINE is a dedicated value, not an errno;
 * any other non-zero value is an error of the provider (provider_error) and
 * never falls through to a lower-scoring provider. */
#define DEV_MINE		0
#define DEV_NOT_MINE		1000

/* The decisions of one device. */
#define GPUDECIDE_SUPPORTED	"supported"
#define GPUDECIDE_REFUSED	"refused"
#define GPUDECIDE_NO_PROVIDER	"no_provider"
#define GPUDECIDE_PROVIDER_ERROR "provider_error"

/* The refusal codes the core emits.  The code names the reason; the text of
 * the reason says which one it was.
 *
 *   below_policy      the generation of the device is below the floor of the
 *                     policy of its provider
 *   unknown_generation the policy of the provider has a floor and the
 *                     provider does not know the generation of the device:
 *                     an unrated device never passes a floor
 *   not_built_<arch>  a backend of ours, or the firmware the device needs, is
 *                     not built for the architecture of the host
 *   no_provider_yet   the record of the provider names the device and offers
 *                     no backend at all
 *   uncovered         the record offers backends, and none of them is built
 *                     for any architecture
 */
#define GPUDECIDE_BELOW_POLICY	"below_policy"
#define GPUDECIDE_UNKNOWN_GENERATION "unknown_generation"
#define GPUDECIDE_NOT_BUILT	"not_built"	/* with _<arch> appended */
#define GPUDECIDE_NO_PROVIDER_YET "no_provider_yet"
#define GPUDECIDE_UNCOVERED	"uncovered"

/* The generation rank and the policy floor of a record that says nothing. */
#define GPUDECIDE_RANK_NONE	(-1)

/* The warnings the core adds when it resolves a tie. */
#define GPUDECIDE_PROVIDER_TIE	"provider_score_tie"
#define GPUDECIDE_CANDIDATE_TIE	"candidate_score_tie"

/* The architectures the records name. */
#define GPUDECIDE_ARCH_AMD64	"amd64"
#define GPUDECIDE_ARCH_ARM64	"arm64"

/* The exit codes of a decide-only run (see gpu-decide(8)). */
#define GPUDECIDE_EXIT_OK	0	/* every claimed device would be served */
#define GPUDECIDE_EXIT_USAGE	2	/* a usage error */
#define GPUDECIDE_EXIT_UNCLAIMED 3	/* nothing claimed */
#define GPUDECIDE_EXIT_NO_LOOK	4	/* could not look: the input is unreadable */
#define GPUDECIDE_EXIT_PARTIAL	6	/* some claimed device is served, some is not */
#define GPUDECIDE_EXIT_NONE	7	/* no claimed device is served */

/* Identity as read from PCI configuration space.  The core reads the
 * numbers and never interprets a vendor field. */
struct dev_id {
	uint16_t vendor, device, subvendor, subdevice, revision;
	uint32_t pci_class;			/* class, subclass, progif */
	char selector[DEV_SELECTOR_MAX];	/* "pci0:0:1:0": the bus address */
};

/* A version, as a string and as its parts. */
struct dev_version {
	char string[DEV_VERSION_MAX];
	uint32_t major, minor, patch;
	int available;				/* 0: the parts could not be read */
	const char *reason;			/* set when !available */
};

/* One entry per feature index the provider's record lists. */
struct dev_feature {
	uint16_t index;
	const char *name;			/* the feature name */
	int available;
	const char *value;			/* NULL unless the feature has one */
	const char *reason;			/* set when !available */
};

/* One candidate backend, with the architectures it is built for.  An empty
 * list of architectures means the backend is built for no architecture. */
struct dev_candidate {
	const char *name;
	const char *const *archs;		/* the architectures it is built for */
	size_t narchs;
	int score;				/* the higher score wins the binding */
	struct dev_version branch;		/* the branch this backend is built from */
};

/* One firmware image a family needs, with the architectures it is built
 * for. */
struct dev_firmware {
	const char *image;
	const char *const *archs;
	size_t narchs;
};

/* The result of match(): everything the core needs to decide. */
struct dev_match {
	const char *family;			/* opaque to the core */
	const char *generation;			/* opaque to the core */
	int generation_rank;			/* the rank of the generation in the
						   provider's generation order; -1 when
						   the provider has no policy */
	int policy_min_rank;			/* the floor of the provider's policy;
						   -1 when the provider has none */
	const struct dev_firmware *firmware;	/* the images the family needs */
	size_t nfirmware;
	const struct dev_candidate *candidates;
	size_t ncandidates;
	const struct dev_feature *features;
	size_t nfeatures;
	const char *refuse_code;		/* non-NULL: claimed, but refused */
	const char *refuse_reason;
	const char *next;			/* what to do about the refusal */
	const char *const *warnings;		/* the warnings the provider adds */
	size_t nwarnings;
};

/* What the provider says about the device, for the English line. */
struct dev_desc {
	const char *name;			/* the name of the device */
	const char *vendor;			/* the name of the vendor */
};

/* The operations of one provider. */
struct dev_provider_ops {
	const char *name;
	int score;				/* the higher score claims a device */
	struct dev_version record_version;
	int (*match)(const struct dev_id *, struct dev_match *);
	int (*describe)(const struct dev_match *, struct dev_desc *);
};

/* The registration of one provider in the linker set. */
struct gpudecide_provider_entry {
	const struct dev_provider_ops *ops;
};

/* Register a provider.  The provider defines
 * static const struct dev_provider_ops gpudecide_provider_name = { ... };
 * and calls GPUDECIDE_PROVIDER(name) once. */
#define GPUDECIDE_PROVIDER(name)					\
	static struct gpudecide_provider_entry				\
	    gpudecide_provider_entry_##name = { &gpudecide_provider_##name }; \
	DATA_SET(gpudecide_providers, gpudecide_provider_entry_##name)

/* The decision of one device. */
struct gpudecide_device {
	char label[GPUDECIDE_LABEL_MAX];	/* "gpu0": the place in this run */
	struct dev_id id;
	const char *decision;			/* one of the decisions above */
	const char *provider;			/* the provider that claimed it */
	const char *family;
	const char *generation;
	int generation_rank;
	const char *backend;			/* the bound candidate */
	const char *name;			/* the name of the device */
	const char *vendor;			/* the name of the vendor, or NULL */
	struct dev_version record_version;	/* the record of the provider */
	const struct dev_feature *features;
	size_t nfeatures;
	const struct dev_firmware *firmware;	/* the images the device needs */
	size_t nfirmware;
	char reason_code[32];			/* set when the device is refused */
	char reason[256];
	char next[256];
	const char **warnings;			/* the provider's warnings and the
						   core's own */
	size_t nwarnings;
	char english[GPUDECIDE_ENGLISH_MAX];	/* the line of the text output */
};

/* The host facts the output carries. */
struct gpudecide_host {
	char arch[16];				/* the host architecture */
	char os[64];				/* the operating system name */
	char os_release[64];			/* the operating system release */
};

/* The result of one run. */
struct gpudecide_run {
	struct gpudecide_device *devices;
	size_t ndevices;
	struct gpudecide_host host;
	int exit_code;				/* one of the exit codes above */
	int error;				/* 0, or an errno: could not look */
	char error_text[256];
};

/* How to run the decision. */
struct gpudecide_config {
	const char *arch;			/* the host architecture ("amd64",
						   "arm64"); required */
	const char *input_path;			/* a pciconf(8) text file; NULL:
						   the default command */
	FILE *input;				/* a stream to read; NULL: the file
						   or the default command */
};

/* Read the devices, decide them and fill the run.  Returns 0, or -1 when
 * the input could not be read or parsed: the run then carries the errno and
 * the text, and the exit code is GPUDECIDE_EXIT_NO_LOOK. */
int gpudecide_run(const struct gpudecide_config *, struct gpudecide_run *);

/* Release the run. */
void gpudecide_run_free(struct gpudecide_run *);

/* The output.  Each returns 0, or -1 when the stream failed (EPIPE
 * included). */
int gpudecide_write_text(const struct gpudecide_run *, FILE *);
int gpudecide_write_json(const struct gpudecide_run *, FILE *);
int gpudecide_write_jsonl(const struct gpudecide_run *, FILE *);

#endif /* _GPUDECIDE_GPUDECIDE_H_ */
