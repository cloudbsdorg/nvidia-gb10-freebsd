/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * scripted_rm_handle_2.h - the helpers and the main function of scripted_rm.  Included by scripted_rm.h, in order; not a file of its own.
 */

static void
handle_alloc(NVOS21_PARAMETERS *p)
{
	K.nalloc++;
	p->status = NV_OK;
	if (K.fail_alloc_class == (int)p->hClass) {
		p->status = NV_ERR_GENERIC;
		return;
	}
	switch (p->hClass) {
	case NV01_ROOT_CLIENT:
	case NV01_ROOT:
		if (p->hRoot != 0 || p->hObjectParent != 0)
			bad("client allocated under a parent");
		p->hObjectNew = CLIENT;
		K.saw_client = 1;
		break;
	case NV01_DEVICE_0: {
		NV0080_ALLOC_PARAMETERS *a = NvP64_VALUE(p->pAllocParms);

		if (p->hRoot != CLIENT || p->hObjectParent != CLIENT)
			bad("device not under the client");
		if (p->paramsSize != sizeof(*a))
			bad("device alloc parameter size");
		if (a->deviceId != K.device_instance[K.next_dev])
			bad("device instance is not the one from ID_INFO");
		K.device[K.next_dev] = p->hObjectNew;
		break;
	}
	case NV20_SUBDEVICE_0: {
		NV2080_ALLOC_PARAMETERS *a = NvP64_VALUE(p->pAllocParms);

		if (p->hObjectParent != K.device[K.next_dev])
			bad("subdevice not under its device");
		if (p->paramsSize != sizeof(*a) || a->subDeviceId != 0)
			bad("subdevice alloc parameters");
		K.subdevice[K.next_dev] = p->hObjectNew;
		K.next_dev++;
		break;
	}
	default:
		bad("unexpected class allocated");
		p->status = NV_ERR_INVALID_CLASS;
		return;
	}
	if (K.nlive < MAXOBJ)
		K.live[K.nlive++] = p->hObjectNew;
}

/* #lizard forgives -- the scripted kernel mirrors the escape switch, one case per escape */
static int
k_ioctl(int fd, unsigned long cmd, void *arg)
{
	int nr = cmd & 0xff;
	size_t size = IOCPARM_LEN(cmd);

	if (K.real_first) {
		/* The kernel's Capsicum check comes before the driver: a
		 * pipe answers ENOTTY to an unknown command once the check
		 * passes, ENOTCAPABLE when the allow list refuses it. */
		if (ioctl(fd, cmd, arg) == 0 || errno != ENOTTY) {
			K.real_errno = errno;
			return (-1);
		}
	}

	if (K.fail_ioctl_nr == nr) {
		errno = EIO;
		return (-1);
	}
	if ((cmd >> 8 & 0xff) != 'F')
		bad("ioctl group is not 'F'");
	if (!(cmd & IOC_IN) || !(cmd & IOC_OUT))
		bad("ioctl is not read-write");
	switch (nr) {
	case NV_ESC_CHECK_VERSION_STR: {
		nv_ioctl_rm_api_version_t *v = arg;

		if (size != sizeof(*v))
			bad("version ioctl size");
		if (v->cmd == NV_RM_API_VERSION_CMD_QUERY) {
			if (!K.saw_version || K.nalloc != 0 || K.saw_card)
				bad("version query was not after the strict check");
			K.saw_version_query++;
			if (K.fail_version_query) {
				errno = EIO;
				return (-1);
			}
			v->reply = K.query_unrecognized ?
			    NV_RM_API_VERSION_REPLY_UNRECOGNIZED :
			    NV_RM_API_VERSION_REPLY_RECOGNIZED;
			snprintf(v->versionString, sizeof(v->versionString), "%s",
			    K.rm_api_version);
			return (0);
		}
		if (v->cmd != NV_RM_API_VERSION_CMD_STRICT)
			bad("version check is not strict or a query");
		if (K.nalloc != 0 || K.saw_card)
			bad("version check was not the first call");
		K.saw_version = 1;
		if (strcmp(v->versionString, K.version) != 0) {
			errno = EINVAL;
			return (-1);
		}
		v->reply = K.reply_unrecognized ?
		    NV_RM_API_VERSION_REPLY_UNRECOGNIZED :
		    NV_RM_API_VERSION_REPLY_RECOGNIZED;
		return (0);
	}
	case NV_ESC_IOCTL_XFER_CMD: {
		nv_ioctl_xfer_t *x = arg;
		nv_ioctl_card_info_t *ci;
		int i;

		if (size != sizeof(*x))
			bad("xfer size");
		if (x->cmd != NV_ESC_CARD_INFO ||
		    x->size < sizeof(*ci) * NV_MAX_DEVICES)
			bad("xfer is not a full card info request");
		ci = NvP64_VALUE(x->ptr);
		memset(ci, 0, x->size);
		for (i = 0; i < K.ngpus; i++) {
			if (!K.have_card[i])
				continue;
			ci[i].valid = NV_TRUE;
			ci[i].gpu_id = K.gpu_id[i];
			ci[i].pci_info.domain = K.in.card_domain;
			ci[i].pci_info.bus = K.in.card_bus;
			ci[i].pci_info.slot = 0;
			ci[i].pci_info.vendor_id = 0x10de;
			ci[i].pci_info.device_id = 0x2d04;
		}
		K.saw_card = 1;
		return (0);
	}
	case NV_ESC_ATTACH_GPUS_TO_FD: {
		NvU32 *ids = arg;
		size_t n = size / sizeof(NvU32), i, want = 0;

		for (i = 0; i < (size_t)K.ngpus; i++)
			want += K.have_card[i];
		if (n != want || size % sizeof(NvU32) != 0)
			bad("ATTACH_GPUS_TO_FD size is not the card count");
		for (i = 0; i < n && i < 2; i++)
			if (ids[i] != K.gpu_id[i])
				bad("ATTACH_GPUS_TO_FD id");
		K.saw_attach_fd = 1;
		return (0);
	}
	case NV_ESC_RM_ALLOC:
		if (size != sizeof(NVOS21_PARAMETERS))
			bad("alloc ioctl size");
		handle_alloc(arg);
		return (0);
	case NV_ESC_RM_CONTROL:
		if (size != sizeof(NVOS54_PARAMETERS))
			bad("control ioctl size");
		handle_control(arg);
		return (0);
	case NV_ESC_RM_FREE: {
		NVOS00_PARAMETERS *p = arg;
		int i;

		if (size != sizeof(*p))
			bad("free ioctl size");
		K.nfree++;
		i = inst(p->hObjectOld, K.live, K.nlive);
		if (i < 0)
			bad("free of a handle that is not live");
		else
			K.live[i] = K.live[--K.nlive];
		p->status = NV_OK;
		return (0);
	}
	default:
		bad("unexpected ioctl number");
		errno = ENOTTY;
		return (-1);
	}
}

static const nvrm_rm_sys scripted = { k_open, k_close, k_ioctl, k_sysctl,
    k_access };
