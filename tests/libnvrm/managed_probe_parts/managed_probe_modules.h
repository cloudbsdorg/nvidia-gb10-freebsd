/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_probe_modules.h - which kernel modules answered: a recording of the
 * probe says what it was made against.  Included by managed_probe.c; not a
 * file of its own.
 *
 * nvidia.ko has a version sysctl.  nvidia-uvm.ko has none, so its version is
 * told as not exposed; the path and the SHA-256 of the file identify it.  The
 * file is the one the module was loaded from, read now.
 */
#include <sys/param.h>
#include <sys/linker.h>
#include <sys/sysctl.h>

#include <sha256.h>

#define MODULE_VERSION_LEN	64
#define MODULE_SHA256_LEN	(SHA256_DIGEST_LENGTH * 2 + 1)

/* The system's answers, as a table: the test puts scripted ones there. */
typedef struct module_calls {
	int	(*find)(const char *file);
	int	(*stat)(int id, struct kld_file_stat *st);
	int	(*sysctl_text)(const char *name, char *text, size_t len);
	char	*(*sha256_file)(const char *path, char *hex);
} module_calls;

static int
module_real_sysctl(const char *name, char *text, size_t len)
{
	return (sysctlbyname(name, text, &len, NULL, 0));
}

static module_calls module_sys = {
	.find = kldfind, .stat = kldstat, .sysctl_text = module_real_sysctl,
	.sha256_file = SHA256_File,
};

typedef struct probe_module {
	const char	*name;
	const char	*file;
	const char	*sysctl;	/* of the version, or NULL */
	int		loaded;
	char		version[MODULE_VERSION_LEN];	/* "": none */
	char		path[MAXPATHLEN];
	char		sha256[MODULE_SHA256_LEN];	/* "": not readable */
} probe_module;

static probe_module modules[] = {
	{ .name = "nvidia", .file = "nvidia.ko",
	  .sysctl = "hw.nvidia.version_string" },
	{ .name = "nvidia-uvm", .file = "nvidia-uvm.ko" },
};

#define NMODULES	(sizeof(modules) / sizeof(modules[0]))

/* Time: O(the size of the files); Space: O(1). */
static void
modules_read(void)
{
	struct kld_file_stat st;
	probe_module *m;
	int id;

	for (m = modules; m < modules + NMODULES; m++) {
		m->version[0] = m->path[0] = m->sha256[0] = '\0';
		memset(&st, 0, sizeof(st));
		st.version = sizeof(st);
		id = module_sys.find(m->file);
		m->loaded = id >= 0 && module_sys.stat(id, &st) == 0;
		if (!m->loaded)
			continue;
		(void)snprintf(m->path, sizeof(m->path), "%s", st.pathname);
		if (module_sys.sha256_file(m->path, m->sha256) == NULL)
			m->sha256[0] = '\0';
		if (m->sysctl != NULL && module_sys.sysctl_text(m->sysctl,
		    m->version, sizeof(m->version)) != 0)
			m->version[0] = '\0';
		m->version[sizeof(m->version) - 1] = '\0';
	}
}

static void
modules_print(void)
{
	const probe_module *m;

	for (m = modules; m < modules + NMODULES; m++) {
		if (!m->loaded) {
			printf("INFO module %s: not loaded\n", m->name);
			continue;
		}
		printf("INFO module %s: version %s, %s, sha256 %s\n", m->name,
		    m->version[0] != '\0' ? m->version : m->sysctl == NULL ?
		    "not exposed" : "not readable",
		    m->path, m->sha256[0] != '\0' ? m->sha256 : "not readable");
	}
}

/* One member of a module's object, left out when there is no value. */
static void
module_json_member(const char *name, const char *value)
{
	if (value[0] == '\0')
		return;
	printf(",\"%s\":", name);
	probe_json_string(value);
}

/* The member "modules" of the document. */
static void
modules_json(void)
{
	const probe_module *m;

	printf("\"modules\":[");
	for (m = modules; m < modules + NMODULES; m++) {
		printf("%s{\"name\":", m == modules ? "" : ",");
		probe_json_string(m->name);
		printf(",\"loaded\":%s", m->loaded ? "true" : "false");
		module_json_member("version", m->version);
		module_json_member("path", m->path);
		module_json_member("sha256", m->sha256);
		printf("}");
	}
	printf("]");
}
