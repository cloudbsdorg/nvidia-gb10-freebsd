/*
 * Copyright (c) 2026 SkunkWerks, GmbH
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * gb10smmu_gpu_find.c - finding the GPU in the device tree and the holds that keep the nvidia driver out
 */
#include "gb10smmu_priv.h"
#include "gb10smmu_board.h"


/*
 * The PCI ivars the module reads.  They are named in dev/pci/pcivar.h, a
 * header a module cannot include (it pulls in the generated PCI interface
 * header of the kernel build), so the ones the module reads are named
 * here: they are the third, the fourth and the twelfth to the fifteenth
 * of the list that starts at BUS_IVARS_PRIVATE.
 */
#define	GB10_PCI_IVAR_VENDOR	(BUS_IVARS_PRIVATE + 2)
#define	GB10_PCI_IVAR_DEVICE	(BUS_IVARS_PRIVATE + 3)
#define	GB10_PCI_IVAR_DOMAIN	(BUS_IVARS_PRIVATE + 11)
#define	GB10_PCI_IVAR_BUS	(BUS_IVARS_PRIVATE + 12)
#define	GB10_PCI_IVAR_SLOT	(BUS_IVARS_PRIVATE + 13)
#define	GB10_PCI_IVAR_FUNCTION	(BUS_IVARS_PRIVATE + 14)

/*
 * Is this device on a PCI bus?  The kernel declares it in
 * sys/dev/pci/pcivar.h, a header a module cannot include.
 */
extern bool is_pci_device(device_t dev);

/*
 * nvidia_attached - is the nvidia driver attached to a device?
 *
 * The module must be loaded before the nvidia driver and must not be
 * unloaded while it is: the GPU translates its addresses while its
 * firmware starts and keeps translating them afterwards, so an SMMU that
 * goes back to global bypass under a running driver leaves the GPU with a
 * translation table it can no longer answer.
 *
 * The device tree is walked for a device the nvidia driver has claimed.
 * The driver's name is exactly "nvidia" (DRIVER_MODULE(nvidia, vgapci, ...)
 * in NVIDIA's nvidia_pci.c) and a device is named after its driver, so the
 * names are compared whole: nvidiafb or nvidia-modeset are other things.
 * A tree that cannot be walked reports "not attached": the load path
 * refuses elsewhere when the GPU cannot be found.
 */
static int
nvidia_dev_attached(device_t dev)
{
	device_t *children;
	const char *name;
	int n, i, found = 0;

	name = device_get_name(dev);
	if (name != NULL && strcmp(name, "nvidia") == 0)
		return (1);
	if (device_get_children(dev, &children, &n) != 0)
		return (0);
	for (i = 0; i < n; i++) {
		if (nvidia_dev_attached(children[i]))
			found = 1;
	}
	/*
	 * The list of the children is the kernel's own allocation:
	 * device_get_children() makes it with M_TEMP (sys/kern/subr_bus.c)
	 * and every kernel caller frees it with M_TEMP.
	 */
	free(children, M_TEMP);
	return (found);
}

/*
 * nvidia_attached - is the nvidia driver attached to a device?
 *
 * The driver that is attached has to be the nvidia driver: any other
 * driver is none of the module's business, and the message the module
 * prints names the nvidia driver.  The GPU's own device says which
 * driver drives it.
 */
int
nvidia_attached(void)
{
	driver_t *drv;

	if (sc.gpu_dev != NULL) {
		drv = device_get_driver(sc.gpu_dev);
		if (drv != NULL && drv->name != NULL &&
		    strcmp(drv->name, "nvidia") == 0)
			return (1);
	}
	return (nvidia_dev_attached(root_bus));
}

/*
 * gb10smmu_gpu_pci - the PCI facts of a device.
 *
 * The facts are read from the PCI bus the device is on, which is where the
 * kernel keeps them: its vendor and device ID, its segment (domain)
 * number, and where it sits on the bus.  The requester ID of a PCI device
 * is the bus it is on, its slot and its function, in the PCI's own layout.
 */
struct gb10smmu_pci {
	uint32_t	vendor;
	uint32_t	device;
	uint32_t	domain;
	uint32_t	rid;
};

static int
gb10smmu_gpu_pci(device_t dev, struct gb10smmu_pci *pci)
{
	uintptr_t vendor, deviceid, domain, bus, slot, func;
	device_t parent = device_get_parent(dev);

	if (parent == NULL)
		return (EINVAL);
	if (BUS_READ_IVAR(parent, dev, GB10_PCI_IVAR_VENDOR, &vendor) != 0 ||
	    BUS_READ_IVAR(parent, dev, GB10_PCI_IVAR_DEVICE, &deviceid) != 0 ||
	    BUS_READ_IVAR(parent, dev, GB10_PCI_IVAR_DOMAIN, &domain) != 0 ||
	    BUS_READ_IVAR(parent, dev, GB10_PCI_IVAR_BUS, &bus) != 0 ||
	    BUS_READ_IVAR(parent, dev, GB10_PCI_IVAR_SLOT, &slot) != 0 ||
	    BUS_READ_IVAR(parent, dev, GB10_PCI_IVAR_FUNCTION, &func) != 0)
		return (EINVAL);
	pci->vendor = (uint32_t)vendor;
	pci->device = (uint32_t)deviceid;
	pci->domain = (uint32_t)domain;
	pci->rid = gb10smmu_requester_id((uint32_t)bus, (uint32_t)slot,
	    (uint32_t)func);
	return (0);
}

/*
 * gb10smmu_find_gpu - the GB10 GPU in the running machine.
 *
 * The module programs the SMMU of one device: the NVIDIA GB10.  It finds
 * that device in the device tree of the running machine and takes its PCI
 * identity from there, so the SMMU the module programs is the one the
 * machine says stands in front of that GPU.  A machine without the GPU has
 * no SMMU of ours to program: the module refuses to attach rather than
 * program an SMMU that belongs to another device.
 */
int
gb10smmu_find_gpu(device_t dev)
{
	device_t *children;
	struct gb10smmu_pci pci;
	int n, i, found;

	if (is_pci_device(dev) && gb10smmu_gpu_pci(dev, &pci) == 0 &&
	    gb10smmu_is_gb10(pci.vendor, pci.device)) {
		sc.gpu_dev = dev;
		sc.gpu_vendor = pci.vendor;
		sc.gpu_device = pci.device;
		sc.gpu_seg = pci.domain;
		sc.gpu_rid = pci.rid;
		strlcpy(sc.gpu_name, device_get_name(dev), sizeof(sc.gpu_name));
		return (1);
	}
	if (device_get_children(dev, &children, &n) != 0)
		return (0);
	found = 0;
	for (i = 0; i < n; i++) {
		if (gb10smmu_find_gpu(children[i]))
			found = 1;
	}
	/*
	 * The list of the children is the kernel's own allocation:
	 * device_get_children() makes it with M_TEMP (sys/kern/subr_bus.c)
	 * and every kernel caller frees it with M_TEMP.
	 */
	free(children, M_TEMP);
	return (found);
}

/*
 * gb10smmu_hold - the holds that keep the nvidia driver out.
 *
 * The check for the nvidia driver and the change of the SMMU have to be
 * one thing: if the driver can attach between the check and the change,
 * the module programs an SMMU under a running driver, or takes the tables
 * away from one.  The module's own lock and the bus-level hold are taken
 * before the check and given up after the change, so a device that comes
 * in at that moment waits for the module and not the other way round.
 */
struct mtx sc_lock;

void
gb10smmu_hold(void)
{
	mtx_lock(&sc_lock);
	bus_topo_lock();
}

void
gb10smmu_unhold(void)
{
	bus_topo_unlock();
	mtx_unlock(&sc_lock);
}

