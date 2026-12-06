/*
 * Copyright (c) 2026 REVYTECH, Inc.
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "vt_share_internal.h"

static device_t
vs_firmware_device(uint64_t address)
{
	devclass_t devclass;
	device_t dev;
	rman_res_t start, count;
	int bar, maxunit, unit;

	devclass = devclass_find("vgapci");
	if (devclass == NULL)
		return (NULL);
	maxunit = devclass_get_maxunit(devclass);
	/* Time: O(vgapci units * PCI BARs). Space: O(1). */
	for (unit = 0; unit < maxunit; unit++) {
		dev = devclass_get_device(devclass, unit);
		if (dev == NULL)
			continue;
		for (bar = 0; bar <= PCIR_MAX_BAR_0; bar++) {
			if (bus_get_resource(dev, SYS_RES_MEMORY, PCIR_BAR(bar),
			    &start, &count) != 0 || count == 0)
				continue;
			if (address >= start && address - start < count)
				return (dev);
		}
	}
	return (NULL);
}

void
vs_unmap_firmware(struct vt_share_softc *sc)
{

	if (sc->vs_firmware_mapping != 0) {
		pmap_unmapdev((void *)sc->vs_firmware_mapping,
		    sc->vs_firmware_mapping_size);
		sc->vs_firmware_mapping = 0;
		sc->vs_firmware_mapping_size = 0;
	}
}

void
vs_forget_firmware(struct vt_share_softc *sc)
{

	vs_unmap_firmware(sc);
	memset(&sc->vs_firmware, 0, sizeof(sc->vs_firmware));
	memset(&sc->vs_core[0], 0, sizeof(sc->vs_core[0]));
	sc->vs_handles[0] = NULL;
	sc->vs_noutputs = 0;
	sc->vs_firmware_active = 0;
	sc->vs_firmware_retired = 0;
	sc->vs_gop_present = 0;
	sc->vs_gop_tried = 0;
}

/* The cache attribute of the firmware framebuffer mapping. */
static vm_memattr_t
vs_firmware_memattr(void)
{
	vm_memattr_t memattr;
#ifdef VM_MEMATTR_WRITE_COMBINING
	char attr[16];

	memattr = VM_MEMATTR_WRITE_COMBINING;
	if (!TUNABLE_STR_FETCH("hw.efifb.cache_attr", attr, sizeof(attr)))
		return (memattr);
	if (strcasecmp(attr, "wc") != 0 && strcasecmp(attr, "uc") != 0) {
		printf("vt_share: unsupported efifb cache attr: %s\n", attr);
		printf("vt_share: expected \"wc\" or \"uc\"\n");
	} else if (strcasecmp(attr, "uc") == 0) {
		memattr = VM_MEMATTR_UNCACHEABLE;
	}
#else
	memattr = VM_MEMATTR_UNCACHEABLE;
#endif
	return (memattr);
}

static const char *
vs_memattr_name(vm_memattr_t memattr)
{
#ifdef VM_MEMATTR_WRITE_COMBINING
	return (memattr == VM_MEMATTR_WRITE_COMBINING ? VS_MEMATTR_WC :
	    VS_MEMATTR_UC);
#else
	(void)memattr;
	return (VS_MEMATTR_UC);
#endif
}

/* The geometry of the firmware framebuffer; EINVAL when it is unusable. */
static int
vs_efifb_geometry(const struct efi_fb *efifb, struct fb_info *info,
    uint64_t *size)
{
	uint64_t stride;
	uint32_t masks;
	int depth;

	masks = efifb->fb_mask_red | efifb->fb_mask_green |
	    efifb->fb_mask_blue | efifb->fb_mask_reserved;
	if (masks == 0 || efifb->fb_mask_red == 0 ||
	    efifb->fb_mask_green == 0 || efifb->fb_mask_blue == 0)
		return (EINVAL);
	depth = fls(masks);
	info->fb_bpp = roundup2(depth, NBBY);
	if (!vs_bpp_valid(info->fb_bpp))
		return (EINVAL);
	if (efifb->fb_width == 0 || efifb->fb_height == 0 ||
	    efifb->fb_width > INT_MAX || efifb->fb_height > INT_MAX)
		return (EINVAL);
	stride = (uint64_t)efifb->fb_stride * (info->fb_bpp / NBBY);
	if (stride == 0 || stride > INT_MAX ||
	    stride < (uint64_t)efifb->fb_width * (info->fb_bpp / NBBY))
		return (EINVAL);
	info->fb_width = efifb->fb_width;
	info->fb_height = efifb->fb_height;
	info->fb_depth = depth;
	info->fb_stride = stride;
	*size = (uint64_t)info->fb_height * stride;
	if (*size == 0 || *size > INT_MAX)
		return (EINVAL);
	info->fb_size = (int)*size;
	info->fb_pbase = efifb->fb_addr;
	return (0);
}

/* Describes the firmware framebuffer as an output core. */
static int
vs_efifb_core(struct vsc_output *core, const struct efi_fb *efifb,
    const struct fb_info *info, device_t dev, vm_memattr_t memattr)
{
	uint32_t roff, goff, boff;

	memset(core, 0, sizeof(*core));
	if (dev != NULL) {
		if (vs_make_id(dev, VS_FIRMWARE_PROVIDER, core->id,
		    sizeof(core->id)) != 0)
			return (EINVAL);
	} else {
		strlcpy(core->id, VSC_ID_FIRMWARE, sizeof(core->id));
	}
	roff = ffs(efifb->fb_mask_red) - 1;
	goff = ffs(efifb->fb_mask_green) - 1;
	boff = ffs(efifb->fb_mask_blue) - 1;
	strlcpy(core->provider, VS_FIRMWARE_PROVIDER, sizeof(core->provider));
	core->registered = 1;
	core->firmware = 1;
	core->dev_key = dev;
	core->firmware_gpu = dev != NULL;
	core->width = efifb->fb_width;
	core->height = efifb->fb_height;
	core->bpp = info->fb_bpp;
	core->stride = info->fb_stride;
	core->roff = roff;
	core->goff = goff;
	core->boff = boff;
	core->rlen = fls(efifb->fb_mask_red >> roff);
	core->glen = fls(efifb->fb_mask_green >> goff);
	core->blen = fls(efifb->fb_mask_blue >> boff);
	strlcpy(core->memattr, vs_memattr_name(memattr), sizeof(core->memattr));
	if (!vs_channel_valid(core->roff, core->rlen, core->bpp) ||
	    !vs_channel_valid(core->goff, core->glen, core->bpp) ||
	    !vs_channel_valid(core->boff, core->blen, core->bpp))
		return (EINVAL);
	return (0);
}

int
vs_add_firmware(struct vt_share_softc *sc)
{
	struct efi_fb *efifb;
	struct fb_info info;
	vm_memattr_t memattr;
	device_t dev;
	uint64_t size;
	int error;

	if (sc->vs_gop_tried)
		return (0);
	sc->vs_gop_tried = 1;
	efifb = (struct efi_fb *)preload_search_info(preload_kmdp,
	    MODINFO_METADATA | MODINFOMD_EFI_FB);
	if (efifb == NULL)
		return (0);
	sc->vs_gop_present = 1;
	memset(&info, 0, sizeof(info));
	memattr = vs_firmware_memattr();
	error = vs_efifb_geometry(efifb, &info, &size);
	if (error != 0)
		return (error);
	info.fb_vbase = (vm_offset_t)pmap_mapdev_attr(info.fb_pbase, size,
	    memattr);
	if (info.fb_vbase == 0)
		return (ENOMEM);
	dev = vs_firmware_device(efifb->fb_addr);
	error = vs_efifb_core(&sc->vs_core[0], efifb, &info, dev, memattr);
	if (error != 0) {
		pmap_unmapdev((void *)info.fb_vbase, size);
		return (error);
	}
	memset(&sc->vs_firmware, 0, sizeof(sc->vs_firmware));
	sc->vs_firmware.dev = dev;
	sc->vs_firmware.vbase = info.fb_vbase;
	sc->vs_handles[0] = &sc->vs_firmware;
	sc->vs_noutputs = 1;
	sc->vs_firmware_mapping = info.fb_vbase;
	sc->vs_firmware_mapping_size = size;
	sc->vs_firmware_active = 1;
	return (0);
}

int
vs_canvas_allocate(struct fb_info *info, uint32_t cw, uint32_t ch)
{
	size_t size;
	int error;

	memset(info, 0, sizeof(*info));
	if (cw == 0 || ch == 0 || cw > VSC_CANVAS_MAX_WIDTH || ch > VSC_CANVAS_MAX_HEIGHT)
		return (EINVAL);
	size = (size_t)cw * ch * VSC_BYTES_PER_PIXEL;
	info->fb_vbase = (vm_offset_t)malloc(size, M_VT_SHARE, M_WAITOK | M_ZERO);
	info->fb_width = cw;
	info->fb_height = ch;
	info->fb_depth = VS_CANVAS_DEPTH;
	info->fb_bpp = VS_CANVAS_BPP;
	info->fb_stride = cw * VSC_BYTES_PER_PIXEL;
	info->fb_size = size;
	info->fb_pbase = 0;
	info->fb_flags = FB_FLAG_NOMMAP;
	info->fb_name = "vt_share";
	error = vt_config_cons_colors(info, COLOR_FORMAT_RGB, VS_CHANNEL_MAX,
	    VSC_XRGB_RED_SHIFT, VS_CHANNEL_MAX, VSC_XRGB_GREEN_SHIFT,
	    VS_CHANNEL_MAX, 0);
	if (error != 0) {
		free((void *)info->fb_vbase, M_VT_SHARE);
		memset(info, 0, sizeof(*info));
		return (error);
	}
	info->fb_cmsize = VS_CANVAS_CMAP_SIZE;
	return (0);
}
