/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * managed_probe_test_modules_cases.h - what the probe says of the loaded
 * modules, on a scripted system.  Included by managed_probe_test.c; not a file
 * of its own.
 */

enum { KLD_NVIDIA = 14, KLD_UVM = 15 };
#define SCRIPT_SHA256	"5e9f0c"

static struct {
	int	unloaded;	/* kldfind(2) finds neither */
	int	gone;		/* unloaded between the two calls */
	int	unreadable;	/* the file cannot be hashed */
	int	no_version;	/* no version sysctl */
} mods;

static int
mods_find(const char *file)
{
	if (mods.unloaded)
		return (-1);
	return (strcmp(file, "nvidia.ko") == 0 ? KLD_NVIDIA : KLD_UVM);
}

static int
mods_stat(int id, struct kld_file_stat *st)
{
	CHECK(st->version == sizeof(*st));
	(void)snprintf(st->pathname, sizeof(st->pathname), "/m/%d.ko", id);
	return (mods.gone ? -1 : 0);
}

static int
mods_sysctl(const char *name, char *text, size_t len)
{
	CHECK(strcmp(name, "hw.nvidia.version_string") == 0);
	(void)snprintf(text, len, "580.1.2");
	return (mods.no_version ? -1 : 0);
}

static char *
mods_sha256(const char *path, char *hex)
{
	CHECK(strncmp(path, "/m/", strlen("/m/")) == 0);
	if (mods.unreadable)
		return (NULL);
	(void)strcpy(hex, SCRIPT_SHA256);
	return (hex);
}

static void
test_modules(void)
{
	const probe_module *nv = &modules[0], *uvm = &modules[1];
	module_calls real = module_sys;

	module_sys = (module_calls){ .find = mods_find, .stat = mods_stat,
	    .sysctl_text = mods_sysctl, .sha256_file = mods_sha256 };
	modules_read();
	CHECK(nv->loaded && uvm->loaded);
	CHECK(strcmp(nv->version, "580.1.2") == 0);
	CHECK(strcmp(nv->path, "/m/14.ko") == 0);
	CHECK(strcmp(nv->sha256, SCRIPT_SHA256) == 0);
	/* nvidia-uvm.ko has no version to read, and none is made up */
	CHECK(strcmp(uvm->version, "") == 0);
	CHECK(strcmp(uvm->path, "/m/15.ko") == 0);
	mods.unreadable = mods.no_version = 1;
	modules_read();
	CHECK(nv->loaded && nv->sha256[0] == '\0' && nv->version[0] == '\0');
	/* nothing of the last answer stays */
	mods.gone = 1;
	modules_read();
	CHECK(!nv->loaded && nv->path[0] == '\0');
	mods.unloaded = 1;
	modules_read();
	CHECK(!nv->loaded && !uvm->loaded);
	/* the lines of a version that could not be read and of one that does
	 * not exist, and the document with both modules: the suite reads them */
	memset(&mods, 0, sizeof(mods));
	mods.no_version = 1;
	modules_read();
	modules_print();
	mods.no_version = 0;
	modules_read();
	probe_json_member = modules_json;
	(void)snprintf(probe_backend, sizeof(probe_backend), "rm");
	run_subdev(RM_GOOD);
	probe_json_doc("managed-probe/1", &rec, 1, sizeof(rec), json_tail);
	probe_json_member = NULL;
	module_sys = real;
}
