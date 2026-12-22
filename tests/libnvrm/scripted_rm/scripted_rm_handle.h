/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * scripted_rm_handle.h - the helpers and the main function of scripted_rm.  Included by scripted_rm.h, in order; not a file of its own.
 */

/* #lizard forgives -- the scripted kernel mirrors the RM control switch, one case per control */
static void
handle_control(NVOS54_PARAMETERS *p)
{
	NvU32 cmd = p->cmd;
	int g;

	K.nctl++;
	p->status = NV_OK;
	if (p->hClient != CLIENT) {
		bad("control with a wrong client handle");
		p->status = NV_ERR_INVALID_CLIENT;
		return;
	}
	if (K.fail_ctl_cmd == (int)cmd && K.fail_ctl_status != 0) {
		p->status = K.fail_ctl_status;
		return;
	}
#define NEED(obj, T)	do {						\
	if (p->paramsSize != sizeof(T)) {				\
		bad("wrong parameter size for " #T);			\
		p->status = NV_ERR_INVALID_PARAM_STRUCT;		\
		return;							\
	}								\
	(void)(obj);							\
} while (0)
	switch (cmd) {
	case NV0000_CTRL_CMD_GPU_GET_PROBED_IDS: {
		NV0000_CTRL_GPU_GET_PROBED_IDS_PARAMS *a = NvP64_VALUE(p->params);
		int i;

		NEED(0, NV0000_CTRL_GPU_GET_PROBED_IDS_PARAMS);
		if (p->hObject != CLIENT)
			bad("PROBED_IDS not on the client");
		if (K.fail_probed) {
			p->status = NV_ERR_GENERIC;
			return;
		}
		for (i = 0; i < NV0000_CTRL_GPU_MAX_PROBED_GPUS; i++)
			a->gpuIds[i] = NV0000_CTRL_GPU_INVALID_ID;
		for (i = 0; i < K.ngpus; i++)
			a->gpuIds[i] = K.gpu_id[i];
		return;
	}
	case NV0000_CTRL_CMD_GPU_ATTACH_IDS: {
		NV0000_CTRL_GPU_ATTACH_IDS_PARAMS *a = NvP64_VALUE(p->params);
		int i;

		NEED(0, NV0000_CTRL_GPU_ATTACH_IDS_PARAMS);
		/* a prefix of the probed list is legal (the caller had less
		 * room); it must be terminated and start with the probed ids */
		for (i = 0; i < NV0000_CTRL_GPU_MAX_PROBED_GPUS &&
		    a->gpuIds[i] != NV0000_CTRL_GPU_INVALID_ID; i++)
			if (i >= K.ngpus || a->gpuIds[i] != K.gpu_id[i])
				bad("ATTACH_IDS list differs from probed");
		if (i == 0)
			bad("ATTACH_IDS list is empty");
		K.cmds_seen[0]++;
		return;
	}
	case NV0000_CTRL_CMD_GPU_GET_ID_INFO_V2: {
		NV0000_CTRL_GPU_GET_ID_INFO_V2_PARAMS *a = NvP64_VALUE(p->params);

		NEED(0, NV0000_CTRL_GPU_GET_ID_INFO_V2_PARAMS);
		g = a->gpuId == K.gpu_id[0] ? 0 : 1;
		a->deviceInstance = K.device_instance[g];
		a->subDeviceInstance = 0;
		a->numaId = K.numa;
		a->gpuFlags = K.soc ? (1u << 5) : 0;
		return;
	}
	default:
		break;
	}

	/* everything else is on a device or subdevice */
	g = inst(p->hObject, K.subdevice, 2);
	if (cmd == NV0080_CTRL_CMD_GPU_GET_CLASSLIST_V2) {
		NV0080_CTRL_GPU_GET_CLASSLIST_V2_PARAMS *a = NvP64_VALUE(p->params);

		NEED(0, NV0080_CTRL_GPU_GET_CLASSLIST_V2_PARAMS);
		if (inst(p->hObject, K.device, 2) < 0)
			bad("classlist not on the device");
		a->numClasses = K.classes_over ? 500 : 3;
		a->classList[0] = 0xcec0;
		a->classList[1] = 0xca6f;
		a->classList[2] = 0x2080;
		return;
	}
	if (g < 0) {
		bad("subdevice control on a handle that is not a subdevice");
		p->status = NV_ERR_INVALID_OBJECT_HANDLE;
		return;
	}
	switch (cmd) {
	case NV2080_CTRL_CMD_BIOS_GET_INFO_V2: {
		NV2080_CTRL_BIOS_GET_INFO_V2_PARAMS *a = NvP64_VALUE(p->params);

		NEED(0, NV2080_CTRL_BIOS_GET_INFO_V2_PARAMS);
		if (a->biosInfoListSize != 1)
			bad("BIOS info asked for more than one index");
		switch (a->biosInfoList[0].index) {
		case NV2080_CTRL_BIOS_INFO_INDEX_REVISION:
			K.saw_vbios_revision++;
			a->biosInfoList[0].data = K.vbios_revision;
			break;
		case NV2080_CTRL_BIOS_INFO_INDEX_OEM_REVISION:
			K.saw_vbios_oem_revision++;
			if (K.fail_vbios_oem) {
				p->status = NV_ERR_GENERIC;
				return;
			}
			a->biosInfoList[0].data = K.vbios_oem_revision;
			break;
		default:
			p->status = NV_ERR_INVALID_ARGUMENT;
		}
		return;
	}
	case NV2080_CTRL_CMD_GSP_GET_FEATURES: {
		NV2080_CTRL_GSP_GET_FEATURES_PARAMS *a = NvP64_VALUE(p->params);

		NEED(0, NV2080_CTRL_GSP_GET_FEATURES_PARAMS);
		K.saw_gsp++;
		a->bValid = K.gsp_valid ? NV_TRUE : NV_FALSE;
		if (a->bValid)
			snprintf((char *)a->firmwareVersion,
			    sizeof(a->firmwareVersion), "%s", K.gsp_firmware);
		return;
	}
	case NV2080_CTRL_CMD_BUS_GET_PCI_INFO: {
		NV2080_CTRL_BUS_GET_PCI_INFO_PARAMS *a = NvP64_VALUE(p->params);

		NEED(0, NV2080_CTRL_BUS_GET_PCI_INFO_PARAMS);
		a->pciDeviceId = K.swap_pci ? 0x10de2d04 :
		    K.bad_pci_device ? 0x111110de :
		    K.bad_pci_vendor ? 0x2d041111 : 0x2d0410de;
		a->pciSubSystemId = 0x53511462;
		a->pciRevisionId = 0xa1;
		return;
	}
	case NV2080_CTRL_CMD_MC_GET_ARCH_INFO: {
		NV2080_CTRL_MC_GET_ARCH_INFO_PARAMS *a = NvP64_VALUE(p->params);

		NEED(0, NV2080_CTRL_MC_GET_ARCH_INFO_PARAMS);
		a->architecture = NV2080_CTRL_MC_ARCH_INFO_ARCHITECTURE_GB200;
		a->implementation = NV2080_CTRL_MC_ARCH_INFO_IMPLEMENTATION_GB206;
		return;
	}
	case NV2080_CTRL_CMD_GR_GET_INFO_V2: {
		NV2080_CTRL_GR_GET_INFO_V2_PARAMS *a = NvP64_VALUE(p->params);

		NEED(0, NV2080_CTRL_GR_GET_INFO_V2_PARAMS);
		if (a->grInfoListSize != 1)
			bad("GR info asked for more than one index");
		switch (a->grInfoList[0].index) {
		case NV2080_CTRL_GR_INFO_INDEX_SM_VERSION:
			a->grInfoList[0].data = NV2080_CTRL_GR_INFO_SM_VERSION_12_00;
			break;
		case NV2080_CTRL_GR_INFO_INDEX_LITTER_NUM_SM_PER_TPC:
			a->grInfoList[0].data = 2;
			break;
		case NV2080_CTRL_GR_INFO_INDEX_MAX_WARPS_PER_SM:
			a->grInfoList[0].data = K.max_warps_per_sm;
			break;
		default:
			p->status = NV_ERR_INVALID_ARGUMENT;
		}
		return;
	}
	case NV2080_CTRL_CMD_GR_GET_GPC_MASK: {
		NV2080_CTRL_GR_GET_GPC_MASK_PARAMS *a = NvP64_VALUE(p->params);

		NEED(0, NV2080_CTRL_GR_GET_GPC_MASK_PARAMS);
		a->gpcMask = 0x7;
		return;
	}
	case NV2080_CTRL_CMD_GR_GET_TPC_MASK: {
		NV2080_CTRL_GR_GET_TPC_MASK_PARAMS *a = NvP64_VALUE(p->params);

		NEED(0, NV2080_CTRL_GR_GET_TPC_MASK_PARAMS);
		a->tpcMask = 0x3f;
		return;
	}
	case NV2080_CTRL_CMD_FB_GET_INFO_V2: {
		NV2080_CTRL_FB_GET_INFO_V2_PARAMS *a = NvP64_VALUE(p->params);
		unsigned i;

		NEED(0, NV2080_CTRL_FB_GET_INFO_V2_PARAMS);
		if (a->fbInfoListSize == 0 ||
		    a->fbInfoListSize > NV2080_CTRL_FB_INFO_MAX_LIST_SIZE)
			bad("FB info asked for a wrong number of indices");
		for (i = 0; i < a->fbInfoListSize; i++) {
			switch (a->fbInfoList[i].index) {
			case NV2080_CTRL_FB_INFO_INDEX_RAM_SIZE:
				a->fbInfoList[i].data = 16 * 1024 * 1024; /* KiB */
				break;
			case NV2080_CTRL_FB_INFO_INDEX_BAR1_SIZE:
				a->fbInfoList[i].data = 8 * 1024 * 1024;
				break;
			case NV2080_CTRL_FB_INFO_INDEX_HEAP_SIZE:
				a->fbInfoList[i].data = K.vram_heap;
				break;
			case NV2080_CTRL_FB_INFO_INDEX_TOTAL_RAM_SIZE:
				K.saw_fb_total++;
				a->fbInfoList[i].data = K.mon_mem_total_kb;
				break;
			case NV2080_CTRL_FB_INFO_INDEX_USABLE_RAM_SIZE:
				K.saw_fb_usable++;
				a->fbInfoList[i].data = K.mon_mem_usable_kb;
				break;
			case NV2080_CTRL_FB_INFO_INDEX_HEAP_FREE:
				K.saw_fb_free++;
				/* the monitor's free memory when a test sets it,
				 * the device information's free heap otherwise */
				a->fbInfoList[i].data = K.mon_mem_free_kb != 0 ?
				    K.mon_mem_free_kb : K.vram_free;
				break;
			default:
				bad("FB info index not expected");
				p->status = NV_ERR_INVALID_ARGUMENT;
				return;
			}
		}
		return;
	}
	case NV2080_CTRL_CMD_PERF_GET_GPUMON_PERFMON_UTIL_SAMPLES_V2: {
		NV2080_CTRL_PERF_GET_GPUMON_PERFMON_UTIL_SAMPLES_V2_PARAMS *a =
		    NvP64_VALUE(p->params);

		NEED(0, NV2080_CTRL_PERF_GET_GPUMON_PERFMON_UTIL_SAMPLES_V2_PARAMS);
		K.saw_perfmon++;
		if (a->type != NV2080_CTRL_GPUMON_SAMPLE_TYPE_PERFMON_UTIL)
			bad("perfmon samples asked for another type");
		if (a->bufSize !=
		    NV2080_CTRL_PERF_GPUMON_PERFMON_UTIL_BUFFER_SIZE)
			bad("perfmon samples asked for a wrong buffer size");
		if (K.mon_no_sample) {
			a->count = 0;
			a->tracker = 0;
			return;
		}
		/* Two samples: the older one and the newer one.  The
		 * library must take the newer one. */
		a->samples[0].base.timeStamp = 1000;
		a->samples[0].gr.util = K.mon_util_old;
		a->samples[0].gr.procId = 4242;
		a->samples[0].fb.util = K.mon_util_old;
		a->samples[0].fb.procId = 4242;
		a->samples[5].base.timeStamp = 5000;
		a->samples[5].gr.util = K.mon_util_new / 2;
		a->samples[5].gr.procId = 4242;
		a->samples[5].fb.util = K.mon_util_new;
		a->samples[5].fb.procId = 4242;
		a->samples[5].nvenc.util = 0;
		a->samples[5].nvenc.procId = 4242;
		a->samples[5].nvdec.util = 2500;
		a->samples[5].nvdec.procId = K.mon_two_processes ? 4343 :
		    NV2080_GPUMON_PID_INVALID;
		/* An older sample: the newest one is the one above. */
		a->samples[10].base.timeStamp = 2000;
		a->samples[10].gr.util = 100;
		a->samples[10].gr.procId = 4242;
		a->count = 3;
		a->tracker = 5;
		return;
	}
	case NV2080_CTRL_CMD_PERF_GET_CURRENT_PSTATE: {
		NV2080_CTRL_PERF_GET_CURRENT_PSTATE_PARAMS *a =
		    NvP64_VALUE(p->params);

		NEED(0, NV2080_CTRL_PERF_GET_CURRENT_PSTATE_PARAMS);
		K.saw_pstate++;
		a->currPstate = K.mon_pstate;
		return;
	}
	case NV2080_CTRL_CMD_ECC_GET_CLIENT_EXPOSED_COUNTERS: {
		NV2080_CTRL_ECC_GET_CLIENT_EXPOSED_COUNTERS_PARAMS *a =
		    NvP64_VALUE(p->params);

		NEED(0, NV2080_CTRL_ECC_GET_CLIENT_EXPOSED_COUNTERS_PARAMS);
		K.saw_ecc++;
		a->sramCorrectedUnique = K.mon_ecc_corrected;
		a->dramCorrectedTotal = 0;
		a->sramParityUncorrectedUnique = 0;
		a->sramSecDedUncorrectedUnique = 0;
		a->dramUncorrectedTotal = K.mon_ecc_uncorrected;
		return;
	}
	case NV2080_CTRL_CMD_ECC_GET_VOLATILE_COUNTS: {
		NV2080_CTRL_ECC_GET_VOLATILE_COUNTS_PARAMS *a =
		    NvP64_VALUE(p->params);

		NEED(0, NV2080_CTRL_ECC_GET_VOLATILE_COUNTS_PARAMS);
		K.saw_ecc_volatile++;
		a->sramCorUni = 0;
		a->sramUncParityUni = 0;
		a->sramUncSecDedUni = 0;
		a->dramCorTot = 0;
		a->dramUncTot = K.mon_ecc_volatile;
		return;
	}
	case NV2080_CTRL_CMD_GPU_GET_MAX_SUPPORTED_PAGE_SIZE: {
		NV2080_CTRL_GPU_GET_MAX_SUPPORTED_PAGE_SIZE_PARAMS *a =
		    NvP64_VALUE(p->params);

		NEED(0, NV2080_CTRL_GPU_GET_MAX_SUPPORTED_PAGE_SIZE_PARAMS);
		a->maxSupportedPageSize = 512ULL << 20;
		return;
	}
	case NV2080_CTRL_CMD_GPU_GET_INFO_V2: {
		NV2080_CTRL_GPU_GET_INFO_V2_PARAMS *a = NvP64_VALUE(p->params);
		NvU32 idx;

		NEED(0, NV2080_CTRL_GPU_GET_INFO_V2_PARAMS);
		if (a->gpuInfoListSize != 1)
			bad("GPU info asked for more than one index");
		idx = a->gpuInfoList[0].index;
		if ((int)idx == K.gpu_info_fail_index) {
			p->status = NV_ERR_NOT_SUPPORTED;
			return;
		}
		switch (idx) {
		case NV2080_CTRL_GPU_INFO_INDEX_DMABUF_CAPABILITY:
			a->gpuInfoList[0].data = 1;
			break;
		case NV2080_CTRL_GPU_INFO_INDEX_GPU_ATS_CAPABILITY:
		case NV2080_CTRL_GPU_INFO_INDEX_GPU_SELF_HOSTED_CAPABILITY:
			a->gpuInfoList[0].data = 0;
			break;
		case NV2080_CTRL_GPU_INFO_INDEX_DISPLAY_ENABLED:
			a->gpuInfoList[0].data = 1;
			break;
		case NV2080_CTRL_GPU_INFO_INDEX_COHERENT_GPU_MEMORY_MODE:
			a->gpuInfoList[0].data = K.soc ?
			    NV2080_CTRL_GPU_INFO_INDEX_COHERENT_GPU_MEMORY_MODE_NUMA :
			    NV2080_CTRL_GPU_INFO_INDEX_COHERENT_GPU_MEMORY_MODE_NONE;
			break;
		default:
			bad("GPU info index not expected");
			p->status = NV_ERR_INVALID_ARGUMENT;
		}
		return;
	}
	case NV2080_CTRL_CMD_GPU_GET_NAME_STRING: {
		NV2080_CTRL_GPU_GET_NAME_STRING_PARAMS *a =
		    NvP64_VALUE(p->params);

		NEED(0, NV2080_CTRL_GPU_GET_NAME_STRING_PARAMS);
		if (K.fail_name) {
			p->status = NV_ERR_NOT_SUPPORTED;
			return;
		}
		snprintf((char *)a->gpuNameString.ascii,
		    sizeof(a->gpuNameString.ascii), "%s", K.device_name);
		return;
	}
	case NV2080_CTRL_CMD_GR_GET_ZCULL_INFO: {
		NV2080_CTRL_GR_GET_ZCULL_INFO_PARAMS *a = NvP64_VALUE(p->params);

		NEED(0, NV2080_CTRL_GR_GET_ZCULL_INFO_PARAMS);
		if (K.fail_zcull) {
			p->status = NV_ERR_NOT_SUPPORTED;
			return;
		}
		a->widthAlignPixels = 64;
		a->heightAlignPixels = 32;
		a->pixelSquaresByAliquots = 256;
		a->aliquotTotal = 1024;
		a->zcullRegionByteMultiplier = 64;
		a->zcullRegionHeaderSize = 32;
		a->zcullSubregionHeaderSize = 16;
		a->subregionCount = 4;
		return;
	}
	case NV2080_CTRL_CMD_GPU_GET_GID_INFO: {
		NV2080_CTRL_GPU_GET_GID_INFO_PARAMS *a = NvP64_VALUE(p->params);

		NEED(0, NV2080_CTRL_GPU_GET_GID_INFO_PARAMS);
		if (a->flags != (NV2080_GPU_CMD_GPU_GET_GID_FLAGS_FORMAT_ASCII |
		    NV2080_GPU_CMD_GPU_GET_GID_FLAGS_TYPE_SHA1))
			bad("GID flags are not ascii sha1");
		snprintf((char *)a->data, sizeof(a->data),
		    "GPU-11111111-2222-4333-8444-555555555555");
		a->length = 41;
		return;
	}
	default:
		bad("an RM control the backend should not send");
		p->status = NV_ERR_NOT_SUPPORTED;
	}
}
