/* usb_serial.c - the CDC-ACM class: a serial port (see usb_serial.h). */

#include "usb_class.h"
#include "usb_dcd.h"
#include "usb_serial.h"

#define EP_OUT    0x01u /* bulk, host to device */
#define EP_IN     0x81u /* bulk, device to host */
#define EP_NOTIFY 0x82u /* interrupt; required by the class, never used */

/* class requests */
#define SET_LINE_CODING        0x20u
#define GET_LINE_CODING        0x21u
#define SET_CONTROL_LINE_STATE 0x22u
#define SEND_BREAK             0x23u

#define RX_SIZE CFG_USB_SERIAL_RX_BUF
#define TX_SIZE CFG_USB_SERIAL_TX_BUF

FW_STATIC_ASSERT(RX_SIZE >= USB_PACKET_SIZE && (RX_SIZE & (RX_SIZE - 1u)) == 0u,
                 "CFG_USB_SERIAL_RX_BUF must be a power of two, at least 64");
FW_STATIC_ASSERT(TX_SIZE >= 2u && (TX_SIZE & (TX_SIZE - 1u)) == 0u,
                 "CFG_USB_SERIAL_TX_BUF must be a power of two");
FW_STATIC_ASSERT(sizeof CFG_USB_MANUFACTURER <= 32u && sizeof CFG_USB_PRODUCT <= 32u,
                 "CFG_USB_MANUFACTURER and CFG_USB_PRODUCT: at most 31 characters");

#define LE16(v) (uint8_t)((v) & 0xFFu), (uint8_t)((v) >> 8)

const uint8_t usb_class_device[18] = {
    18u, 1u, LE16(0x0200u),        /* device, USB 2.0 */
    2u, 0u, 0u, USB_PACKET_SIZE,   /* class CDC, endpoint 0 size */
    LE16(CFG_USB_VID), LE16(CFG_USB_PID), LE16(0x0100u),
    1u, 2u, 0u, 1u,                /* strings; one configuration */
};

const uint8_t usb_class_configuration[] = {
    9u, 2u, LE16(67u), 2u, 1u, 0u, 0x80u, 50u,  /* 2 interfaces, bus powered, 100 mA */
    9u, 4u, 0u, 0u, 1u, 0x02u, 0x02u, 0u, 0u,   /* interface 0: control, ACM */
    5u, 0x24u, 0u, LE16(0x0110u),               /* CDC header */
    5u, 0x24u, 1u, 0u, 1u,                      /* call management: none */
    4u, 0x24u, 2u, 0x02u,                       /* line coding and line state */
    5u, 0x24u, 6u, 0u, 1u,                      /* interfaces 0 and 1 belong together */
    7u, 5u, EP_NOTIFY, USB_XFER_INTERRUPT, LE16(8u), 16u,
    9u, 4u, 1u, 0u, 2u, 0x0Au, 0u, 0u, 0u,      /* interface 1: data */
    7u, 5u, EP_OUT, USB_XFER_BULK, LE16(USB_PACKET_SIZE), 0u,
    7u, 5u, EP_IN, USB_XFER_BULK, LE16(USB_PACKET_SIZE), 0u,
};
FW_STATIC_ASSERT(sizeof usb_class_configuration == 67u, "wTotalLength is out of date");

const char *const usb_class_strings[] = {CFG_USB_MANUFACTURER, CFG_USB_PRODUCT};
const uint8_t usb_class_string_count = 2u;

/* Ring buffers: indices count up for ever and wrap with the arithmetic. The
 * interrupt writes rx_head and tx_tail, the application the other two. */
static uint8_t rx_buf[RX_SIZE], tx_buf[TX_SIZE];
static struct {
    volatile uint32_t rx_head, rx_tail, tx_head, tx_tail;
    volatile bool rx_armed; /* the controller will accept a packet */
    volatile bool tx_busy;  /* a packet is queued */
    bool tx_zlp;            /* the last one was full: more, or an empty one */
    uint32_t tx_inflight;   /* bytes of the queued packet, still in the ring */
    volatile bool dtr;
    uint8_t coding[7];      /* stored for the host; means nothing here */
} port = {.coding = {0x00u, 0xC2u, 0x01u, 0x00u, 0u, 0u, 8u}}; /* 115200 8N1 */

static uint32_t lock(void)
{
    uint32_t masked = __get_PRIMASK();
    __disable_irq();
    return masked;
}

static void unlock(uint32_t masked)
{
    if (!masked) {
        __enable_irq();
    }
}

/* Both run in the interrupt, or with it locked out. */
static void arm_rx(void)
{
    if (usb_core_configured() && !port.rx_armed && !usb_core_halted(EP_OUT) &&
        RX_SIZE - (port.rx_head - port.rx_tail) >= USB_PACKET_SIZE) {
        port.rx_armed = true;
        usb_dcd_ep_receive(EP_OUT);
    }
}

static void kick_tx(void)
{
    if (!usb_core_configured() || port.tx_busy || usb_core_halted(EP_IN)) {
        /* What is in the buffer waits there until the halt is ended. */
        return;
    }
    uint32_t n = port.tx_head - port.tx_tail;
    uint32_t at = port.tx_tail & (TX_SIZE - 1u);
    if (n == 0u && !port.tx_zlp) {
        return;
    }
    if (n > TX_SIZE - at) {
        n = TX_SIZE - at;
    }
    if (n > USB_PACKET_SIZE) {
        n = USB_PACKET_SIZE;
    }
    port.tx_busy = true;
    port.tx_zlp = n == USB_PACKET_SIZE;
    /* They leave the ring when they have been sent: a clear-halt or
     * SET_INTERFACE drops what the controller holds, and then they go again. */
    port.tx_inflight = n;
    usb_dcd_ep_send(EP_IN, &tx_buf[at], (uint16_t)n);
}

/* What was received stays readable; what was not sent is dropped. */
void usb_class_reset(void)
{
    port.rx_armed = false;
    port.tx_busy = false;
    port.tx_zlp = false;
    port.tx_inflight = 0;
    port.tx_tail = port.tx_head;
    port.dtr = false;
}

void usb_class_configure(void)
{
    usb_class_reset();
    usb_dcd_ep_open(EP_NOTIFY, USB_XFER_INTERRUPT, 8u);
    usb_dcd_ep_open(EP_OUT, USB_XFER_BULK, USB_PACKET_SIZE);
    usb_dcd_ep_open(EP_IN, USB_XFER_BULK, USB_PACKET_SIZE);
    arm_rx();
}

void usb_class_resume(void)
{
    arm_rx();
    kick_tx();
}

bool usb_class_setup(const struct usb_setup *s, uint8_t *reply, uint16_t *len)
{
    if ((s->type & 0x1Fu) != 1u || s->index != 0u) { /* to the control interface */
        return false;
    }
    bool in = s->type & 0x80u;
    switch (s->request) {
    case SET_LINE_CODING:
        return !in && s->length == sizeof port.coding;
    case GET_LINE_CODING:
        __builtin_memcpy(reply, port.coding, sizeof port.coding);
        *len = sizeof port.coding;
        return in;
    case SET_CONTROL_LINE_STATE:
        if (in || s->length != 0u) {
            return false;
        }
        port.dtr = s->value & 1u;
        return true;
    case SEND_BREAK:
        return !in && s->length == 0u;
    default:
        return false;
    }
}

bool usb_class_data(const struct usb_setup *s, const uint8_t *data, uint16_t len)
{
    if (s->request != SET_LINE_CODING || len != sizeof port.coding) {
        return false;
    }
    __builtin_memcpy(port.coding, data, sizeof port.coding);
    return true;
}

void usb_class_received(uint8_t ep, const uint8_t *data, uint16_t len)
{
    if (ep != EP_OUT) {
        return;
    }
    port.rx_armed = false;
    for (uint16_t i = 0; i < len && port.rx_head - port.rx_tail < RX_SIZE; i++) {
        rx_buf[port.rx_head & (RX_SIZE - 1u)] = data[i];
        __COMPILER_BARRIER(); /* the byte is there before the reader sees it */
        port.rx_head++;
    }
    arm_rx();
}

void usb_class_sent(uint8_t ep)
{
    if (ep == EP_IN) {
        port.tx_tail += port.tx_inflight;
        port.tx_inflight = 0;
        port.tx_busy = false;
        kick_tx();
    }
}

/* Ending a halt (or SET_INTERFACE) drops what the controller held. */
void usb_class_halt_cleared(uint8_t ep)
{
    if (ep == EP_IN) {
        if (port.tx_busy && port.tx_inflight == 0u) {
            port.tx_zlp = true; /* it was the empty packet */
        }
        port.tx_inflight = 0;
        port.tx_busy = false;
        kick_tx();
    } else if (ep == EP_OUT) {
        port.rx_armed = false;
        arm_rx();
    }
}

void usb_serial_setup(uint32_t priority)
{
    usb_dcd_init(priority);
}

bool usb_serial_connected(void)
{
    return usb_core_configured() && port.dtr;
}

int usb_serial_getc(void)
{
    if (port.rx_head == port.rx_tail) {
        return -1;
    }
    uint8_t c = rx_buf[port.rx_tail & (RX_SIZE - 1u)];
    __COMPILER_BARRIER(); /* read before the interrupt may reuse the slot */
    port.rx_tail++;
    if (!port.rx_armed) {
        uint32_t masked = lock();
        arm_rx();
        unlock(masked);
    }
    return c;
}

enum fw_status usb_serial_read(void *data, size_t len)
{
    uint8_t *p = data;
    uint32_t start = millis();
    while (len) {
        int c = usb_serial_getc();
        if (c >= 0) {
            *p++ = (uint8_t)c;
            len--;
            start = millis();
        } else if (millis() - start >= CFG_IO_TIMEOUT_MS) {
            return FW_ERR_TIMEOUT;
        }
    }
    return FW_OK;
}

enum fw_status usb_serial_write(const void *data, size_t len)
{
    const uint8_t *p = data;
    uint32_t start = millis();
    while (len) {
        uint32_t masked = lock();
        if (!usb_core_configured()) {
            unlock(masked);
            return FW_ERR_NO_HOST;
        }
        size_t before = len;
        while (len && port.tx_head - port.tx_tail < TX_SIZE) {
            tx_buf[port.tx_head & (TX_SIZE - 1u)] = *p++;
            port.tx_head++;
            len--;
        }
        kick_tx();
        unlock(masked);
        if (len != before) {
            start = millis();
        } else if (millis() - start >= CFG_IO_TIMEOUT_MS) {
            return FW_ERR_TIMEOUT;
        }
    }
    return FW_OK;
}

enum fw_status usb_serial_flush(void)
{
    uint32_t start = millis(), tail = port.tx_tail;
    while (port.tx_tail != port.tx_head || port.tx_busy) {
        if (!usb_core_configured()) {
            return FW_ERR_NO_HOST;
        }
        if (port.tx_tail != tail) {
            tail = port.tx_tail;
            start = millis();
        } else if (millis() - start >= CFG_IO_TIMEOUT_MS) {
            return FW_ERR_TIMEOUT;
        }
    }
    return FW_OK;
}
