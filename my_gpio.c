    /*
    * my_gpio.c
    *
    * Emulation of the "my-gpio" device for the s32k3x8evb board (ARMv7-M).
    * Mapped at address 0x400FF000.
    * 
    * The device implements a 32-bit output register (OUT) and an input register (IN).
    * In addition, it provides commands to set, clear, or toggle individual bits.
    */

    #include "qemu/osdep.h"       /* General OS and QEMU definitions */
    #include "hw/sysbus.h"        /* Provides SysBusDevice and related functions */
    #include "qemu/log.h"         /* For logging functions */
    #include "exec/memattrs.h"    /* Memory transaction attributes */
    #include "hw/irq.h"           /* IRQ-related definitions (unused here) */
    #include "hw/arm/armv7m.h"     /* ARMv7-M definitions, if needed */
    #include "hw/boards.h"        /* Board-related definitions */
    #include "qapi/error.h"       /* For error reporting functions */
    #include "qom/object.h"       /* For QEMU Object Model definitions */

    #define TYPE_MYGPIO "my-gpio"  /* QOM type name for the GPIO device */

    /*
    * MY_GPIO(obj) is a macro that casts the given object pointer to a
    * MyGpioState* and checks that its type is "my-gpio".
    */
    #define MY_GPIO(obj) OBJECT_CHECK(MyGpioState, (obj), TYPE_MYGPIO)

    /* Register offsets in the MMIO space for the GPIO device */
    #define MYGPIO_REG_OUT  0x00  /* Output register (32-bit) */
    #define MYGPIO_REG_IN   0x04  /* Input register (32-bit) */
    #define MYGPIO_REG_SET  0x08  /* Write to this offset to set bits in OUT */
    #define MYGPIO_REG_CLR  0x0C  /* Write to this offset to clear bits in OUT */
    #define MYGPIO_REG_TOG  0x10  /* Write to this offset to toggle bits in OUT */

    /*
    * MyGpioState:
    * This structure holds the state of the my-gpio device.
    * It inherits from SysBusDevice and stores two 32-bit registers:
    * - out_reg: holds the current output state.
    * - in_reg: holds the current input state.
    */
    typedef struct MyGpioState {
        SysBusDevice parent_obj;  /* Inherits from SysBusDevice */
        MemoryRegion mmio;        /* Memory region for MMIO access */

        uint32_t out_reg;         /* 32-bit output register */
        uint32_t in_reg;          /* 32-bit input register */
    } MyGpioState;

    /*
    * mygpio_read:
    * Callback function invoked when the guest CPU reads from the MMIO region.
    * Depending on the offset, returns either the output or the input register.
    */
    static uint64_t mygpio_read(void *opaque, hwaddr addr, unsigned size)
    {
        MyGpioState *s = opaque;
        uint32_t val = 0;

        switch (addr) {
        case MYGPIO_REG_OUT:
            val = s->out_reg;
            break;
        case MYGPIO_REG_IN:
            val = s->in_reg;
            break;
        default:
            /* For any other offset, return 0 */
            break;
        }
        return val;
    }

    /*
    * mygpio_write:
    * Callback function invoked when the guest CPU writes to the MMIO region.
    * Depending on the offset, it:
    * - Directly sets the output register (OUT).
    * - Sets bits in OUT (SET).
    * - Clears bits in OUT (CLR).
    * - Toggles bits in OUT (TOG).
    */
    static void mygpio_write(void *opaque, hwaddr addr, uint64_t data, unsigned size)
    {
        MyGpioState *s = opaque;
        uint32_t val = (uint32_t)data;  /* Treat data as a 32-bit value */

        switch (addr) {
        case MYGPIO_REG_OUT:
            /* Directly write the value to out_reg */
            s->out_reg = val;
            break;
        case MYGPIO_REG_SET:
            /* Set bits: perform bitwise OR on out_reg */
            s->out_reg |= val;
            break;
        case MYGPIO_REG_CLR:
            /* Clear bits: perform bitwise AND with the complement of val */
            s->out_reg &= ~val;
            break;
        case MYGPIO_REG_TOG:
            /* Toggle bits: perform bitwise XOR on out_reg */
            s->out_reg ^= val;
            break;
        default:
            /* For other offsets, do nothing */
            break;
        }
    }

    /*
    * MemoryRegionOps structure for my-gpio.
    * Specifies the read and write callbacks, the endianness,
    * and the valid access sizes (32 bits).
    */
    static const MemoryRegionOps mygpio_ops = {
        .read       = mygpio_read,
        .write      = mygpio_write,
        .endianness = DEVICE_NATIVE_ENDIAN,
        .valid.min_access_size = 4,
        .valid.max_access_size = 4,
    };

    /*
    * mygpio_realize:
    * Called when QEMU instantiates the my-gpio device.
    * This function initializes the MMIO region with a size of 0x100 bytes,
    * registers it with the system bus, and sets the initial register values to 0.
    */
    static void mygpio_realize(DeviceState *dev, Error **errp)
    {
        MyGpioState *s = MY_GPIO(dev);

        memory_region_init_io(&s->mmio, OBJECT(s), &mygpio_ops, s,
                            "my-gpio-mmio", 0x100);
        sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio);

        s->out_reg = 0;
        s->in_reg  = 0;
    }

    /*
    * mygpio_class_init:
    * During device class initialization, this function sets the 'realize'
    * callback so that the device is properly instantiated.
    */
    static void mygpio_class_init(ObjectClass *oc, void *data)
    {
        DeviceClass *dc = DEVICE_CLASS(oc);
        dc->realize = mygpio_realize;
    }

    /*
    * TypeInfo structure for my-gpio.
    * Defines the type name, parent type, instance size, and the class initialization function.
    */
    static const TypeInfo mygpio_type_info = {
        .name          = TYPE_MYGPIO,
        .parent        = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(MyGpioState),
        .class_init    = mygpio_class_init,
    };

    /*
    * Registration function for my-gpio.
    * This is automatically called during QEMU initialization via the type_init() macro.
    */
    static void mygpio_register_types(void)
    {
        type_register_static(&mygpio_type_info);
    }
    type_init(mygpio_register_types);