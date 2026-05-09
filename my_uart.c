#include "qemu/osdep.h"       /* Common OS-level and QEMU definitions */
#include "hw/sysbus.h"        /* SysBusDevice, sysbus_init_mmio, etc. */
#include "qemu/log.h"         /* Logging interface (qemu_log_mask, etc.) */
#include "exec/memattrs.h"    /* Memory transaction attributes */
#include "hw/irq.h"           /* IRQ infrastructure (if we ever want an interrupt) */
#include "hw/arm/armv7m.h"    /* If referencing ARMv7-M CPU internals */
#include "hw/boards.h"        /* Board convenience definitions */
#include "qapi/error.h"       /* QEMU error reporting */
#include "qom/object.h"       /* QEMU object model definitions */

#define TYPE_MY__UART "my--uart"
/*
 * Macro to cast a generic 'obj' pointer into (MyUartState*), 
 * verifying the QOM type is "my--uart".
 */
#define MY__UART(obj) OBJECT_CHECK(MyUartState, (obj), TYPE_MY__UART)

/* 
 * Register offsets for our "my--uart" device (in the device's MMIO space).
 * Here we define just three offsets:
 *   - RX register (read-only), 
 *   - TX register (write-only), 
 *   - STAT register (read-only) to show device status bits.
 */
#define MY_UART_REG_RX    0x00  /* read to get a character from RX FIFO */
#define MY_UART_REG_TX    0x04  /* write to send a character to TX FIFO */
#define MY_UART_REG_STAT  0x08  /* read the status bits: bit0=RX not empty, bit1=TX not full */

/* FIFO size for our example: 64 bytes in RX, 64 bytes in TX. */
#define MY_UART_FIFO_SIZE 64

/*
 * MyUartState:
 *   This struct holds the entire device state for our  UART:
 *   - Inherits from SysBusDevice (a typical QEMU bus device).
 *   - MemoryRegion for the MMIO area.
 *   - Two circular FIFOs (rx_fifo and tx_fifo).
 *   - Indices and counts to manage these FIFOs.
 *   - A status register indicating if RX is non-empty, TX is non-full, etc.
 */
typedef struct MyUartState {
    /* In QEMU, always inherit from SysBusDevice if it's a memory-mapped device. */
    SysBusDevice parent_obj; 

    /* Memory region that will capture read/write transactions from the guest. */
    MemoryRegion mmio;

    /* Circular FIFO for received data (what the guest can read). */
    uint8_t rx_fifo[MY_UART_FIFO_SIZE];
    int rx_wr;          /* write index for RX FIFO */
    int rx_rd;          /* read index for RX FIFO */
    int rx_count;       /* how many characters are in the RX FIFO right now */

    /* Circular FIFO for data to be transmitted (what the guest writes). */
    uint8_t tx_fifo[MY_UART_FIFO_SIZE];
    int tx_wr;          /* write index for TX FIFO */
    int tx_rd;          /* read index for TX FIFO */
    int tx_count;       /* how many characters are in the TX FIFO right now */

    /* status_reg bits:
     *   bit0 => 1 if RX FIFO is non-empty
     *   bit1 => 1 if TX FIFO is not full
     */
    uint8_t status_reg;

} MyUartState;

/*
 * Inline helpers to check if RX or TX FIFO is empty or full.
 */
static inline bool my_uart_rx_empty(MyUartState *s) { return (s->rx_count <= 0); }
static inline bool my_uart_rx_full(MyUartState *s)  { return (s->rx_count >= MY_UART_FIFO_SIZE); }
static inline bool my_uart_tx_empty(MyUartState *s) { return (s->tx_count <= 0); }
static inline bool my_uart_tx_full(MyUartState *s)  { return (s->tx_count >= MY_UART_FIFO_SIZE); }

/*
 * my_uart_update_status:
 *   Re-compute the 'status_reg' bits whenever we alter RX or TX FIFO counts.
 *   - bit0 (LSB) => 1 if RX is non-empty
 *   - bit1 => 1 if TX is not full
 */
static void my_uart_update_status(MyUartState *s)
{
    /* Clear or set bit0 depending on whether the RX FIFO is empty. */
    if (my_uart_rx_empty(s)) {
        s->status_reg &= ~0x01; /* clear bit0 */
    } else {
        s->status_reg |= 0x01;  /* set bit0 */
    }

    /* Clear or set bit1 depending on whether the TX FIFO is full. */
    if (my_uart_tx_full(s)) {
        s->status_reg &= ~0x02; /* clear bit1 */
    } else {
        s->status_reg |= 0x02;  /* set bit1 */
    }
}

/*
 * my_uart_rx_pop:
 *   Removes (pops) one character from the RX FIFO, returning it.
 *   If the RX FIFO is empty, returns 0.
 */
static uint8_t my_uart_rx_pop(MyUartState *s)
{
    if (my_uart_rx_empty(s)) {
        return 0; /* Indicate "no data" if empty. */
    }
    uint8_t c = s->rx_fifo[s->rx_rd];
    s->rx_rd = (s->rx_rd + 1) % MY_UART_FIFO_SIZE;
    s->rx_count--;
    my_uart_update_status(s);
    return c;
}

/*
 * my_uart_tx_push:
 *   Inserts one byte into the TX FIFO if there is space. 
 *   If the TX FIFO is full, discard the byte.
 */
static void my_uart_tx_push(MyUartState *s, uint8_t val)
{
    if (my_uart_tx_full(s)) {
        /* The FIFO is full, so we discard the incoming character. */
        return;
    }
    s->tx_fifo[s->tx_wr] = val;
    s->tx_wr = (s->tx_wr + 1) % MY_UART_FIFO_SIZE;
    s->tx_count++;
    my_uart_update_status(s);
}

/*
 * my_uart_send_all_tx:
 *   In a real hardware device, this would transmit all bytes in TX FIFO 
 *   to an external interface. Here, we simulate it by logging each character
 *   and removing it from the FIFO.
 */
static void my_uart_send_all_tx(MyUartState *s)
{
    while (!my_uart_tx_empty(s)) {
        uint8_t c = s->tx_fifo[s->tx_rd];
        s->tx_rd = (s->tx_rd + 1) % MY_UART_FIFO_SIZE;
        s->tx_count--;

        /* Print the hex value and ASCII representation if printable. */
        qemu_log_mask(LOG_GUEST_ERROR,
                      "my--uart: TX => 0x%02X (%c)\n",
                      c, (c >= 32 && c < 127) ? c : '.');
    }
    my_uart_update_status(s);
}

/*
 * my_uart_read:
 *   QEMU callback for reads from this device's MMIO region.
 *
 *   Offsets:
 *     MY_UART_REG_RX   => pop a character from RX FIFO
 *     MY_UART_REG_STAT => read 'status_reg'
 */
static uint64_t my_uart_read(void *opaque, hwaddr addr, unsigned size)
{
    MyUartState *s = (MyUartState *)opaque;
    uint64_t val = 0;

    switch (addr) {
    case MY_UART_REG_RX:
        /* Return one char from RX. If empty, returns 0. */
        val = my_uart_rx_pop(s);
        break;

    case MY_UART_REG_STAT:
        /* Return the status bits. */
        val = s->status_reg;
        break;

    default:
        /* Any other offset => 0. */
        break;
    }
    return val;
}

/*
 * my_uart_write:
 *   QEMU callback for writes to this device's MMIO region.
 *
 *   Offsets:
 *     MY_UART_REG_TX => push one character into TX FIFO, then 
 *                             simulate immediate transmission.
 */
static void my_uart_write(void *opaque, hwaddr addr, uint64_t data, unsigned size)
{
    MyUartState *s = (MyUartState *)opaque;
    uint8_t val = (uint8_t)(data & 0xFF);

    switch (addr) {
    case MY_UART_REG_TX:
        /* Insert the character into TX, then simulate sending them all. */
        my_uart_tx_push(s, val);
        my_uart_send_all_tx(s);
        break;

    default:
        /* Ignored writes to other offsets. */
        break;
    }
}

/*
 * MemoryRegionOps: defines how QEMU handles read/write for this device.
 * We specify our callbacks, endianness, and that each access is 1 byte.
 */
static const MemoryRegionOps my_uart_ops = {
    .read       = my_uart_read,
    .write      = my_uart_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 1,
};

/*
 * my_uart_realize:
 *   Called when QEMU instantiates the device. We set up:
 *   - The MMIO region of size 0x100,
 *   - FIFO indices to zero,
 *   - status_reg to zero, then we call my_uart_update_status.
 */
static void my_uart_realize(DeviceState *dev, Error **errp)
{
    MyUartState *s = MY__UART(dev);

    /* Initialize an I/O memory region for the device, 0x100 in size. */
    memory_region_init_io(&s->mmio,
                          OBJECT(s),
                          &my_uart_ops,
                          s,
                          "my--uart-mmio",
                          0x100);

    /* Register that memory region with the system bus. */
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio);

    /* Set initial FIFO states to empty. */
    s->rx_wr = 0;
    s->rx_rd = 0;
    s->rx_count = 0;

    s->tx_wr = 0;
    s->tx_rd = 0;
    s->tx_count = 0;

    s->status_reg = 0;
    my_uart_update_status(s);
}

/*
 * my_uart_class_init:
 *   In the QEMU object model, this sets the 'realize' callback so that 
 *   QEMU calls my_uart_realize(...) when the device is created.
 */
static void my_uart_class_init(ObjectClass *oc, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);
    dc->realize = my_uart_realize;
}

/*
 * The TypeInfo structure that tells QEMU about our new device type:
 *  - Type name (my--uart),
 *  - Parent type (SysBusDevice),
 *  - Size of the instance struct,
 *  - Function to initialize the class fields.
 */
static const TypeInfo my_uart_type_info = {
    .name          = TYPE_MY__UART,
    .parent        = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(MyUartState),
    .class_init    = my_uart_class_init,
};

/*
 * Device registration. QEMU will call this at startup to register 
 * "my--uart" as a recognized device type.
 */
static void my_uart_register_types(void)
{
    type_register_static(&my_uart_type_info);
}

/* The macro that triggers registration at QEMU init time. */
type_init(my_uart_register_types);

