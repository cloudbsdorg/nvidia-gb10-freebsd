/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * scripted_rm_bad.h - the helpers and the main function of scripted_rm.  Included by scripted_rm.h, in order; not a file of its own.
 */

#define CLIENT		0xc1100001u
#define MAXOBJ		64

static struct {
	/* configuration */
	const char	*version;	/* strict-check module version */
	const char	*banner;	/* hw.nvidia.version */
	const char	*version_string; /* hw.nvidia.version_string */
	const char	*version_suffix; /* hw.nvidia.version_suffix */
	const char	*rm_api_version; /* query reply versionString */
	const char	*gsp_firmware;	/* GSP GET_FEATURES firmwareVersion */
	uint32_t	vbios_revision, vbios_oem_revision;
	int		gsp_valid;	/* GSP GET_FEATURES bValid */
	int		fail_vbios_oem;	/* fail only the OEM-revision control */
	int		version_major, version_minor, version_patch;
	int		version_available;
	int		version_parts;	/* 1 = the version_* sysctls exist */
	int		ngpus;
	uint32_t	gpu_id[2];
	uint32_t	device_instance[2]; /* GET_ID_INFO_V2 deviceInstance */
	int		have_card[2];
	int		fn_wc;		/* sysctl wc value; -1 = sysctl fails */
	int		fn_cache_line;	/* sysctl cache line size; -1 = no answer */
	const char	*device_name;	/* the marketing name of the GPU */
	int		fail_name;		/* the name control fails */
	int		fail_zcull;		/* the zcull control fails */
	uint32_t	max_warps_per_sm;
	uint64_t	vram_size, vram_heap, vram_free;
	int		fn_ver;		/* 1 = hw.nvidia.version works */
	int		fail_banner_read; /* probe succeeds, data read fails */
	int		banner_probe_zero; /* probe reports a zero length */
	int		fn_wc_short;	/* answer with the wrong length */
	int		numa;
	int		soc;
	int		gpu_info_fail_index;	/* an index the RM rejects */
	int		classes_over;	/* report more classes than fit */
	/* failure injection: nth call of kind fails */
	int		fail_open, fail_alloc_class, fail_ctl_cmd;
	int		fail_ctl_status;	/* RM status to return, or 0 */
	int		fail_ioctl_nr;		/* ioctl fails with errno */
	int		fail_probed;
	/* record */
	int		order_ok;
	int		saw_version, saw_version_query;
	int		saw_version_probe, banner_reads;
	int		saw_vbios_revision, saw_vbios_oem_revision, saw_gsp;
	int		saw_card, saw_attach_fd, saw_client;
	int		nalloc, nfree, nctl;
	NvHandle	live[MAXOBJ];
	int		nlive;
	NvHandle	device[2], subdevice[2];
	int		next_dev;
	int		bad;		/* a request the kernel had to refuse */
	char		badmsg[200];
	int		cmds_seen[8];
	int		real_first;	/* run the real ioctl(2) first */
	int		use_pipe;	/* the control fd is a pipe */
	int		real_errno;	/* errno of a refused real ioctl */
	int		last_fd;	/* the control descriptor handed out */
	int		nfd;		/* descriptors opened and not closed */
	int		reply_unrecognized;	/* strict check is not recognized */
	int		query_unrecognized;	/* RM version query is not recognized */
	int		fail_version_query;	/* only the query ioctl fails */
	int		bad_pci_vendor;	/* pciDeviceId vendor half differs from the card */
	int		bad_pci_device;	/* pciDeviceId device half differs from the card */
	int		swap_pci;	/* pciDeviceId with vendor and device swapped */
	/* dev.nvidia.<unit>.%location of each unit (NULL: no such unit) */
	/* what the test sets and a fresh kernel must keep (see check_function) */
	struct {
		const char	*unit_loc[8];
		int		unit_err[8];	/* errno of a unit's location read */
		/* any other dev.* sysctl (a parent's %location, a %parent):
		 * key, text, and the errno its read fails with (0 = none);
		 * not listed: ENOENT */
		struct { const char *key, *val; int err; } sys[16];
		int		card_domain, card_bus;	/* the card's PCI location */
	} in;
	int		saw_unit_loc;	/* a dev.* sysctl was read with success */
	/* the monitor: what the RM answers about the GPU now */
	int		mon_no_sample;	/* the perfmon ring is empty */
	int		mon_two_processes;	/* a second process on the card */
	int		mon_util_old;	/* the utilization of the older sample */
	int		mon_util_new;	/* the utilization of the newer sample */
	int		mon_pstate;
	int		mon_ecc_corrected, mon_ecc_uncorrected;
	int		mon_ecc_volatile;
	unsigned	mon_mem_total_kb, mon_mem_usable_kb, mon_mem_free_kb;
	int		saw_perfmon, saw_pstate, saw_ecc, saw_ecc_volatile;
	int		saw_fb_total, saw_fb_usable, saw_fb_free;
} K;

static void
bad(const char *msg)
{
	K.bad++;
	snprintf(K.badmsg, sizeof(K.badmsg), "%s", msg);
}

static void
reset_kernel(void)
{
	memset(&K, 0, sizeof(K));
	K.version = NVRM_RM_VERSION;
	K.banner = "NVIDIA UNIX Open Kernel Module for aarch64  "
	    "580.178.04  Release Build  (cloudbsd@build)  "
	    "Sun Nov 22 06:36:44 UTC 2026";
	K.version_string = NVRM_RM_VERSION;
	K.version_suffix = "";
	K.rm_api_version = NVRM_RM_VERSION;
	K.gsp_firmware = NVRM_RM_VERSION;
	K.vbios_revision = 0x96061e00;
	K.vbios_oem_revision = 0x4a;
	K.gsp_valid = 1;
	K.version_major = 580;
	K.version_minor = 178;
	K.version_patch = 4;
	K.version_available = 1;
	K.ngpus = 1;
	K.gpu_id[0] = 0x0d00;
	K.gpu_id[1] = 0x0e00;
	K.device_instance[0] = 0;
	K.device_instance[1] = 1;
	K.have_card[0] = K.have_card[1] = 1;
	K.fn_wc = 1;
	K.fn_cache_line = 64;
	K.device_name = "NVIDIA Test Graphics Adapter";
	K.max_warps_per_sm = 48;
	K.vram_heap = 16 * 1024 * 1024;
	K.vram_size = K.vram_heap;
	K.vram_free = 12 * 1024 * 1024;
	K.fn_ver = 1;
	K.numa = -1;
	K.gpu_info_fail_index = -1;
	/* the card is at 0000:0d:00 (domain 0, bus 13, slot 0); the unit is
	 * not unit 0 and its function is not 0, so neither is assumed */
	K.in.card_bus = 13;
	/* as on the real host: nvidia attaches under vgapci, its own %location
	 * is empty and the location is on the parent */
	K.in.unit_loc[2] = "";
	K.in.sys[0].key = "dev.nvidia.2.%parent";
	K.in.sys[0].val = "vgapci1";
	K.in.sys[1].key = "dev.vgapci.1.%location";
	K.in.sys[1].val = "slot=0 function=3 dbsf=pci0:13:0:3";
	K.fail_alloc_class = -1;
	K.fail_ctl_cmd = -1;
	K.fail_ioctl_nr = -1;
	/* the monitor: a card with 16 GiB of video memory, half of it free */
	K.mon_two_processes = 0;
	K.mon_util_old = 1000;		/* 10 % on the older sample */
	K.mon_util_new = 5000;		/* 50 % on the newer one */
	K.mon_pstate = 0;
	K.mon_ecc_corrected = 3;
	K.mon_ecc_uncorrected = 0;
	K.mon_ecc_volatile = 0;
	K.mon_mem_total_kb = 16 * 1024 * 1024;
	K.mon_mem_usable_kb = 16702464;
	K.mon_mem_free_kb = 12 * 1024 * 1024;
}

static int
k_open(const char *path, int flags)
{
	int fd;

	if (K.fail_open) {
		errno = ENOENT;
		return (-1);
	}
	if (strcmp(path, "/dev/nvidiactl") != 0)
		bad("opened something other than /dev/nvidiactl");
	if ((flags & O_RDWR) == 0)
		bad("control device not opened read-write");
	if (K.use_pipe) {
		int pp[2];

		if (pipe2(pp, O_CLOEXEC) != 0)
			return (-1);
		close(pp[1]);
		K.last_fd = pp[0];
		K.nfd++;
		return (pp[0]);
	}
	/*
	 * The control device is a node a mapping can be made of: the RM
	 * keeps the CPU mapping of system memory on it (the OS layer's
	 * nvidia_mmap_ctl_single), so the scripted node must be one.
	 */
	fd = shm_open(SHM_ANON, O_RDWR | O_CLOEXEC, 0600);
	if (fd >= 0 && ftruncate(fd, 64 * 1024 * 1024) != 0) {
		close(fd);
		fd = -1;
	}
	if (fd >= 0)
		K.nfd++;
	return (fd);
}

/* Counts results, not calls: a failed open is no descriptor, and a close that
 * fails (a double close, -1) neither frees one nor hides a leak. */
static int
k_close(int fd)
{
	int r = close(fd);

	if (r == 0 && --K.nfd < 0)
		bad("closed a descriptor that was not open");
	return (r);
}

static int
k_access(const char *path)
{
	return (strcmp(path, "/dev/nvidiactl") == 0 ? 0 : -1);
}

static int
k_sysctl_string(void *old, size_t *len, const char *value)
{
	size_t need = strlen(value) + 1;

	if (old == NULL) {
		*len = need;
		return (0);
	}
	if (*len < need) {
		*len = need;
		errno = ENOMEM;
		return (-1);
	}
	memcpy(old, value, need);
	*len = need;
	return (0);
}

static int
k_sysctl_int(void *old, size_t *len, int value)
{
	if (old == NULL) {
		*len = sizeof(value);
		return (0);
	}
	if (*len < sizeof(value)) {
		*len = sizeof(value);
		errno = ENOMEM;
		return (-1);
	}
	memcpy(old, &value, sizeof(value));
	*len = sizeof(value);
	return (0);
}

/* The sysctl is not one of ours: the caller says so. */
enum { K_SYSCTL_OTHER = -2 };

/* The version banner: the string the RM driver prints. */
static int
k_sysctl_banner(void *old, size_t *len)
{
	if (!K.fn_ver) {
		errno = ENOENT;
		return (-1);
	}
	if (old == NULL) {
		K.saw_version_probe++;
		if (K.banner_probe_zero) {
			*len = 0;
			return (0);
		}
	} else {
		K.banner_reads++;
		if (K.fail_banner_read) {
			errno = EIO;
			return (-1);
		}
	}
	return (k_sysctl_string(old, len, K.banner));
}

/* The parts of the version: its string and its numbers. */
static int
k_sysctl_version_part(const char *name, void *old, size_t *len)
{
	if (!K.version_parts) {
		errno = ENOENT;
		return (-1);
	}
	if (strcmp(name, "hw.nvidia.version_string") == 0)
		return (k_sysctl_string(old, len, K.version_string));
	if (strcmp(name, "hw.nvidia.version_major") == 0)
		return (k_sysctl_int(old, len, K.version_major));
	if (strcmp(name, "hw.nvidia.version_minor") == 0)
		return (k_sysctl_int(old, len, K.version_minor));
	if (strcmp(name, "hw.nvidia.version_patch") == 0)
		return (k_sysctl_int(old, len, K.version_patch));
	if (strcmp(name, "hw.nvidia.version_suffix") == 0)
		return (k_sysctl_string(old, len, K.version_suffix));
	if (strcmp(name, "hw.nvidia.version_available") == 0)
		return (k_sysctl_int(old, len, K.version_available));
	return (K_SYSCTL_OTHER);
}

/* The write-combining flag of the device. */
static int
k_sysctl_wc(void *old, size_t *len)
{
	if (K.fn_wc < 0) {
		errno = ENOENT;
		return (-1);
	}
	if (K.fn_wc_short) {
		int v = K.fn_wc;

		memcpy(old, &v, *len < sizeof(v) ? *len : sizeof(v));
		*len = 2;
		return (0);
	}
	return (k_sysctl_int(old, len, K.fn_wc));
}

/* The cache line size of the CPU. */
static int
k_sysctl_cache_line(void *old, size_t *len)
{
	if (K.fn_cache_line < 0) {
		errno = ENOENT;
		return (-1);
	}
	return (k_sysctl_int(old, len, K.fn_cache_line));
}

/* dev.nvidia.<unit>.%location, and every other dev.* node of the table. */
static int
k_sysctl_dev(const char *name, void *old, size_t *len)
{
	unsigned unit;
	char tail[16];
	size_t i;

	if (sscanf(name, "dev.nvidia.%u.%15s", &unit, tail) == 2 &&
	    strcmp(tail, "%location") == 0 &&
	    unit < sizeof(K.in.unit_loc) / sizeof(K.in.unit_loc[0])) {
		if (K.in.unit_err[unit] != 0) {
			errno = K.in.unit_err[unit];
			return (-1);
		}
		if (K.in.unit_loc[unit] != NULL) {
			K.saw_unit_loc++;
			return (k_sysctl_string(old, len, K.in.unit_loc[unit]));
		}
	}
	for (i = 0; i < sizeof(K.in.sys) / sizeof(K.in.sys[0]); i++) {
		if (K.in.sys[i].key == NULL || strcmp(K.in.sys[i].key, name) != 0)
			continue;
		if (K.in.sys[i].err != 0) {
			errno = K.in.sys[i].err;
			return (-1);
		}
		K.saw_unit_loc++;
		return (k_sysctl_string(old, len, K.in.sys[i].val));
	}
	errno = ENOENT;
	return (-1);
}
