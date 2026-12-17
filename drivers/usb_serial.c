/* usb_serial.c - a serial port over USB (CDC-ACM, see usb_serial.h), written on
 * the public device API in usb.h. */

#include "usb_serial.h"

#define EP_OUT    0x01u /* bulk, host to device */
#define EP_IN     0x81u /* bulk, device to host */
#define EP_NOTIFY 0x82u /* interrupt; required by the class, never used */
#define PACKET    64u

/* class requests */
#define SET_LINE_CODING        0x20u
#define GET_LINE_CODING        0x21u
#define SET_CONTROL_LINE_STATE 0x22u
#define SEND_BREAK             0x23u

#define RX_SIZE CFG_USB_SERIAL_RX_BUF
#define TX_SIZE CFG_USB_SERIAL_TX_BUF

FW_STATIC_ASSERT(RX_SIZE >= PACKET && (RX_SIZE & (RX_SIZE - 1u)) == 0u,
                 "CFG_USB_SERIAL_RX_BUF must be a power of two, at least 64");
FW_STATIC_ASSERT(TX_SIZE >= 2u && (TX_SIZE & (TX_SIZE - 1u)) == 0u,
                 "CFG_USB_SERIAL_TX_BUF must be a power of two");
FW_STATIC_ASSERT(sizeof CFG_USB_MANUFACTURER <= 32u && sizeof CFG_USB_PRODUCT <= 32u,
                 "CFG_USB_MANUFACTURER and CFG_USB_PRODUCT: at most 31 characters");

static const uint8_t device_descriptor[] = {
    USB_DEVICE_DESC(2u, 0u, 0u, CFG_USB_VID, CFG_USB_PID, 0x0100u, 1u, 2u, 0u, 1u),
};

static const uint8_t configuration[] = {
    USB_CONFIG_DESC(67u, 2u, 1u, 100u),
    USB_INTERFACE_DESC(0u, 0u, 1u, 0x02u, 0x02u, 0u),     /* control, ACM */
    5u, 0x24u, 0u, USB_LE16(0x0110u),                     /* CDC header */
    5u, 0x24u, 1u, 0u, 1u,                                /* call management: none */
    4u, 0x24u, 2u, 0x02u,                                 /* line coding and line state */
    5u, 0x24u, 6u, 0u, 1u,                                /* interfaces 0 and 1 belong together */
    USB_ENDPOINT_DESC(EP_NOTIFY, USB_XFER_INTERRUPT, 8u, 16u),
    USB_INTERFACE_DESC(1u, 0u, 2u, 0x0Au, 0u, 0u),        /* data */
    USB_ENDPOINT_DESC(EP_OUT, USB_XFER_BULK, PACKET, 0u),
    USB_ENDPOINT_DESC(EP_IN, USB_XFER_BULK, PACKET, 0u),
};
FW_STATIC_ASSERT(sizeof configuration == 67u, "wTotalLength is out of date");

/* Ring buffers: indices count up for ever and wrap with the arithmetic. The
 * interrupt writes rx_head and tx_tail, the application the other two. */
static uint8_t rx_buf[RX_SIZE], tx_buf[TX_SIZE], rx_packet[PACKET];
static struct {
    volatile uint32_t rx_head, rx_tail, tx_head, tx_tail;
    bool tx_zlp;          /* the last packet was full: more, or an empty one */
    uint32_t tx_inflight; /* bytes of the running transfer, still in the ring */
    volatile bool dtr;
    uint8_t coding[7];    /* stored for the host; means nothing here */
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
    if (RX_SIZE - (port.rx_head - port.rx_tail) >= PACKET) {
        usb_read(EP_OUT, rx_packet, PACKET); /* refused while one is running */
    }
}

static void kick_tx(void)
{
    if (!usb_configured() || usb_busy(EP_IN)) {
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
    if (n > PACKET) {
        n = PACKET;
    }
    port.tx_zlp = n == PACKET;
    port.tx_inflight = n; /* they leave the ring when they have been sent */
    usb_write(EP_IN, &tx_buf[at], n);
}

/* What was received stays readable; what was not sent is dropped. */
static void drop_tx(void)
{
    port.tx_zlp = false;
    port.tx_inflight = 0;
    port.tx_tail = port.tx_head;
}

static void on_configured(uint8_t value)
{
    drop_tx();
    port.dtr = false;
    if (value != 0u) {
        arm_rx();
    }
}

static void on_suspended(bool suspended)
{
    if (!suspended) {
        arm_rx();
        kick_tx();
    }
}

static void on_received(uint8_t ep, size_t len)
{
    (void)ep;
    for (size_t i = 0; i < len && port.rx_head - port.rx_tail < RX_SIZE; i++) {
        rx_buf[port.rx_head & (RX_SIZE - 1u)] = rx_packet[i];
        __COMPILER_BARRIER(); /* the byte is there before the reader sees it */
        port.rx_head++;
    }
    arm_rx();
}

static void on_sent(uint8_t ep)
{
    if (ep == EP_IN) {
        port.tx_tail += port.tx_inflight;
        port.tx_inflight = 0;
        kick_tx();
    }
}

static enum usb_answer on_control(struct usb_request *r)
{
    if ((r->type & USB_REQ_TYPE) != USB_REQ_CLASS) {
        return USB_DEFAULT;
    }
    if ((r->type & USB_REQ_RECIPIENT) != USB_REQ_INTERFACE || r->index != 0u ||
        !usb_configured()) {
        return USB_STALL;
    }
    bool in = r->type & USB_REQ_IN;
    switch (r->request) {
    case SET_LINE_CODING:
        if (in || r->length != sizeof port.coding) {
            return USB_STALL;
        }
        if (r->received) {
            __builtin_memcpy(port.coding, r->data, sizeof port.coding);
        }
        return USB_ACCEPT;
    case GET_LINE_CODING:
        r->data = port.coding;
        r->len = sizeof port.coding;
        return in ? USB_ACCEPT : USB_STALL;
    case SET_CONTROL_LINE_STATE:
        if (in || r->length != 0u) {
            return USB_STALL;
        }
        port.dtr = r->value & 1u;
        return USB_ACCEPT;
    case SEND_BREAK:
        return !in && r->length == 0u ? USB_ACCEPT : USB_STALL;
    default:
        return USB_STALL;
    }
}

static const uint8_t *const configurations[] = {configuration};
static const char *const strings[] = {CFG_USB_MANUFACTURER, CFG_USB_PRODUCT};

static const struct usb_device serial_device = {
    .device = device_descriptor,
    .configs = configurations,
    .strings = strings,
    .string_count = 2u,
    .control = on_control,
    .configured = on_configured,
    .sent = on_sent,
    .received = on_received,
    .suspended = on_suspended,
};

void usb_serial_setup(uint32_t priority)
{
    usb_setup_device(&serial_device, priority);
}

bool usb_serial_connected(void)
{
    return usb_configured() && port.dtr;
}

int usb_serial_getc(void)
{
    if (port.rx_head == port.rx_tail) {
        return -1;
    }
    uint8_t c = rx_buf[port.rx_tail & (RX_SIZE - 1u)];
    __COMPILER_BARRIER(); /* read before the interrupt may reuse the slot */
    port.rx_tail++;
    if (!usb_busy(EP_OUT)) {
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
        if (!usb_configured()) {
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
    while (port.tx_tail != port.tx_head || usb_busy(EP_IN)) {
        if (!usb_configured()) {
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
