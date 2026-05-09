/*
 * my_mpu.c
 *
 * A simplified MPU (Memory Protection Unit) emulation for an ARMv7-M style board,
 * such as the s32k3x8evb. Mapped at 0xE000ED90 by default (a typical real MPU address).
 *
 * NOTE:
 * This code provides basic register structures for an MPU but does not enforce
 * any real memory protection. To implement actual protection checks, deeper
 * integration with the CPU memory translation or memory dispatch hooks would be needed.
 */

#include "qemu/osdep.h"        /* OS and QEMU environment headers */
#include "hw/sysbus.h"         /* SysBusDevice, sysbus_init_mmio, etc. */
#include "qemu/log.h"          /* Logging functions (qemu_log_mask) */
#include "exec/memattrs.h"     /* Memory transaction attributes */
#include "hw/irq.h"            /* IRQ-related definitions if needed */
#include "hw/arm/armv7m.h"     /* If referencing ARMv7-M specifics */
#include "hw/boards.h"         /* Generic board definitions */
#include "qapi/error.h"        /* For QEMU error reporting */
#include "qom/object.h"        /* QEMU object model definitions */

#define TYPE_MYMPU "my-mpu"     /* QOM type name for this custom MPU device */

/*
 * Macro to cast a generic object pointer to (MyMpuState*),
 * ensuring the object's type is "my-mpu".
 */
#define MY_MPU(obj) OBJECT_CHECK(MyMpuState, (obj), TYPE_MYMPU)

/*
 * Typical ARMv7-M MPU registers (incomplete set):
 *   - MPU_TYPE   (offset 0x00) - identifies number of regions, etc.
 *   - MPU_CTRL   (offset 0x04) - overall MPU enable/disable control.
 *   - MPU_RNR    (offset 0x08) - selects which region number to configure.
 *   - MPU_RBAR   (offset 0x0C) - region base address.
 *   - MPU_RASR   (offset 0x10) - region attributes and size.
 *
 * In real hardware, these registers also appear at 0xE000ED9x or so.
 * We'll define only 2 region registers for demonstration:
 *   region 0 => RNR=0, RBAR0, RASR0
 *   region 1 => RNR=1, RBAR1, RASR1
 * but we keep a single RNR field just like real hardware.
 */

/* Register offsets for our simplified MPU */
#define MYMPU_REG_TYPE   0x00  /* MPU_TYPE   - read-only */
#define MYMPU_REG_CTRL   0x04  /* MPU_CTRL   - enable/disable bits */
#define MYMPU_REG_RNR    0x08  /* MPU_RNR    - which region is selected */
#define MYMPU_REG_RBAR   0x0C  /* MPU_RBAR   - region base address (for selected region) */
#define MYMPU_REG_RASR   0x10  /* MPU_RASR   - region size/attributes (for selected region) */

/*
 * We'll store configurations for 2 regions internally: region 0 and region 1.
 * Real ARMv7-M MCUs often have up to 8 regions. We'll keep it short for demonstration.
 */
#define MYMPU_MAX_REGIONS 2

/*
 * MyMpuRegion:
 * Holds the base address (RBAR) and attributes (RASR) for one region.
 */
typedef struct MyMpuRegion {
    uint32_t base;  /* region base address */
    uint32_t rasr;  /* region size and attribute fields */
} MyMpuRegion;

/*
 * MyMpuState:
 * This structure represents the entire MPU device state.
 * - 'parent_obj' is the SysBusDevice we inherit from.
 * - 'mmio' is the MemoryRegion for the device.
 * - We store a 'type_reg' (MPU_TYPE), 'ctrl_reg' (MPU_CTRL), 'rnr_reg' (MPU_RNR),
 *   and arrays to keep track of region base addresses and attributes.
 */
typedef struct MyMpuState {
    SysBusDevice parent_obj;  /* Inherits from SysBusDevice */

    MemoryRegion mmio;        /* The device's MMIO region */

    /* Main registers as used by the guest */
    uint32_t type_reg;        /* MPU_TYPE register (read-only) */
    uint32_t ctrl_reg;        /* MPU_CTRL register (enable bits, etc.) */
    uint32_t rnr_reg;         /* MPU_RNR register (selects which region) */

    /* We'll hold data for 2 region registers: region[0], region[1]. */
    MyMpuRegion region[MYMPU_MAX_REGIONS];

} MyMpuState;

/*
 * mympu_read:
 * Callback for reads from the MPU's MMIO region. 
 * Depending on the offset, we return the content of the corresponding register.
 */


static uint64_t mympu_read(void *opaque, hwaddr addr, unsigned size)
{
    MyMpuState *s = (MyMpuState *)opaque;
    uint32_t val = 0;

    switch (addr) {
    case MYMPU_REG_TYPE:
        /*
         * Typically, TYPE register bits might say how many regions exist, etc.
         * We'll just return 0x00000002 to indicate "2 regions" in a made-up format.
         * Example: bits [7:0] -> 2 means "2 regions supported"
         */
        val = s->type_reg;
        break;
    case MYMPU_REG_CTRL:
        val = s->ctrl_reg;
        break;
    case MYMPU_REG_RNR:
        val = s->rnr_reg;
        break;
    case MYMPU_REG_RBAR: {
        /* The RBAR depends on which region is selected by RNR. */
        uint32_t regionIndex = s->rnr_reg & 0xFF; /* take lower 8 bits */
        if (regionIndex < MYMPU_MAX_REGIONS) {
            val = s->region[regionIndex].base;
        } else {
            val = 0; /* invalid region => 0 */
        }
        break;
    }
    case MYMPU_REG_RASR: {
        /* The RASR depends on the selected region as well. */
        uint32_t regionIndex = s->rnr_reg & 0xFF;
        if (regionIndex < MYMPU_MAX_REGIONS) {
            val = s->region[regionIndex].rasr;
        } else {
            val = 0; 
        }
        break;
    }
    default:
        /* For unmapped offsets, just return 0 */
        break;
    }

    return val;
}

/*
 * mympu_write:
 * Callback for writes to the MPU's MMIO region.
 * The guest can change CTRL, RNR, and the region's base or attributes.
 * Real hardware would use these to configure memory protection, 
 * but we are not enforcing them in this example.
 */
static void mympu_write(void *opaque, hwaddr addr, uint64_t data, unsigned size)
{
    MyMpuState *s = (MyMpuState *)opaque;
    uint32_t val = (uint32_t)data;

    switch (addr) {
    case MYMPU_REG_CTRL:
        /*
         * Enable bits might be in the low part:
         *  bit0 = MPU_ENABLE, bit1 = HFNMIENA, bit2 = PRIVDEFENA, etc.
         * We'll just store the entire 32-bit value.
         */
        s->ctrl_reg = val;
        /* You could log or handle the "enable" bit here if you wanted. */
        qemu_log_mask(LOG_GUEST_ERROR, "my-mpu: CTRL write => 0x%08x\n", val);
        break;
    case MYMPU_REG_RNR:
        /*
         * RNR selects which region is being configured.
         * The bottom 8 bits typically hold the region number.
         */
        s->rnr_reg = val;
        break;
    case MYMPU_REG_RBAR: {
        /*
         * Write the base address for the region selected by RNR.
         */
        uint32_t regionIndex = s->rnr_reg & 0xFF;
        if (regionIndex < MYMPU_MAX_REGIONS) {
            s->region[regionIndex].base = val;
        }
        break;
    }
    case MYMPU_REG_RASR: {
        /*
         * Write the region size/attributes for the region selected by RNR.
         */
        uint32_t regionIndex = s->rnr_reg & 0xFF;
        if (regionIndex < MYMPU_MAX_REGIONS) {
            s->region[regionIndex].rasr = val;
        }
        break;
    }
    default:
        /* Writes to other offsets are ignored. */
        break;
    }
}

/*
 * This structure describes how QEMU handles reads and writes to our device.
 * We specify the read/write callbacks, the endianness, 
 * and the allowed access sizes for this region.
 */
static const MemoryRegionOps mympu_ops = {
    .read       = mympu_read,
    .write      = mympu_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    /* Typically, these registers are 32-bit accesses, but we allow up to 4 bytes. */
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
};

/*
 * mympu_realize:
 * Called when QEMU instantiates the device. 
 * We initialize the memory region, set default register values, etc.
 */
static void mympu_realize(DeviceState *dev, Error **errp)
{
    MyMpuState *s = MY_MPU(dev);

    /* Initialize the MMIO region with size 0x100. */
    memory_region_init_io(&s->mmio, OBJECT(s), &mympu_ops, s,
                          "my-mpu-mmio", 0x100);
    /* Register the region with the system bus. */
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio);

    /* Set default values. For example:
     *  - type_reg = 2 => indicates "2 regions" (just a fake example).
     *  - ctrl_reg = 0 => MPU disabled by default.
     *  - rnr_reg = 0 => selecting region #0 initially.
     *  - region[] => zeroed.
     */
    s->type_reg = 2;   /* pretend we have 2 regions */
    s->ctrl_reg = 0;   /* disabled by default */
    s->rnr_reg  = 0;   /* region #0 selected */

    for (int i = 0; i < MYMPU_MAX_REGIONS; i++) {
        s->region[i].base = 0;
        s->region[i].rasr = 0;
    }
}

/*
 * mympu_class_init:
 * Called once per device class initialization. 
 * We set the "realize" function so that QEMU calls it when creating an instance.
 */
static void mympu_class_init(ObjectClass *oc, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);
    /* Provide the realization callback. */
    dc->realize = mympu_realize;
}

/*
 * A TypeInfo structure that defines the QOM type name, the parent type,
 * the size of the instance, and the class initialization function.
 */
static const TypeInfo mympu_type_info = {
    .name          = TYPE_MYMPU,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(MyMpuState),
    .class_init    = mympu_class_init,
};

/*
 * This function is invoked by QEMU at startup to register the type.
 */
static void mympu_register_types(void)
{
    type_register_static(&mympu_type_info);
}

/* Macro that triggers the above register function at QEMU init time. */
type_init(mympu_register_types);