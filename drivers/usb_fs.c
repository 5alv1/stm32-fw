/* usb_fs.c - controller driver (usb_dcd.h) for the full-speed USB peripheral
 * with packet memory: FW_USB_VERSION 1 (L5) and 2 (G5). */
#include "status.h"
#include "usb_dcd.h"

#if FW_USB_VERSION == 1
#include "usb_fs_v1.h"
#else
#include "usb_fs_v2.h"
#endif

#define EP_COUNT 4u /* endpoint numbers 0..3; register n serves number n */

/* Packet memory: the buffer table, then 64 bytes each way per endpoint. */
#define PMA_TX(n) (64u + (n) * 128u)
#define PMA_RX(n) (128u + (n) * 128u)

static uint8_t new_address;
static bool address_pending; /* SET_ADDRESS seen, status packet not yet sent */
static void (*volatile service)(void); /* set by init, so an unused USB costs little */

/* In an endpoint register the flags CTR_* clear when written 0 and stay when
 * written 1; STAT_* and DTOG_* flip when written 1. */
static void ep_change(uint32_t n, uint32_t fields, uint32_t value)
{
    usb_ll_ep_set(n, ((usb_ll_ep(n) & (LL_EP_KEEP | fields)) ^ value) | LL_EP_CTR_RX | LL_EP_CTR_TX);
}

static void ep_clear(uint32_t n, uint32_t flag)
{
    usb_ll_ep_set(n, ((usb_ll_ep(n) & LL_EP_KEEP) | LL_EP_CTR_RX | LL_EP_CTR_TX) & ~flag);
}

void usb_dcd_ep_open(uint8_t ep, enum usb_ep_type type, uint16_t packet)
{
    (void)packet; /* every buffer is 64 bytes */
    uint32_t n = ep & 0x0Fu;
    bool in = ep & 0x80u;
    uint32_t fields = in ? LL_EP_STAT_TX | LL_EP_DTOG_TX : LL_EP_STAT_RX | LL_EP_DTOG_RX;
    uint32_t bits = type == USB_XFER_CONTROL     ? USB_EP_CONTROL
                    : type == USB_XFER_INTERRUPT ? USB_EP_INTERRUPT
                    : type == USB_XFER_BULK      ? USB_EP_BULK
                                                 : USB_EP_ISOCHRONOUS;
    /* Endpoint 0 waits for a SETUP as VALID, like in ST's driver: the manual
     * says both that NAK accepts one (50.5.2) and that it does not (EP_TYPE). */
    uint32_t rx = n == 0u ? USB_EP_RX_VALID : USB_EP_RX_NAK;
    usb_ll_ep_set(n, ((usb_ll_ep(n) & fields) ^ (in ? USB_EP_TX_NAK : rx)) | bits | n |
                         LL_EP_CTR_RX | LL_EP_CTR_TX);
}

/* Disabled, toggles 0, flags clear. */
static void ep_disable(uint32_t n)
{
    usb_ll_ep_set(n, (usb_ll_ep(n) & (LL_EP_STAT_RX | LL_EP_STAT_TX | LL_EP_DTOG_RX | LL_EP_DTOG_TX)) | n);
}

void usb_dcd_ep_close_all(void)
{
    for (uint32_t n = 1; n < EP_COUNT; n++) {
        ep_disable(n);
    }
}

void usb_dcd_ep_send(uint8_t ep, const void *data, uint16_t len)
{
    uint32_t n = ep & 0x0Fu;
    usb_ll_write(PMA_TX(n), data, len);
    usb_ll_tx_count(n, len);
    ep_change(n, LL_EP_STAT_TX, USB_EP_TX_VALID);
}

void usb_dcd_ep_receive(uint8_t ep)
{
    ep_change(ep & 0x0Fu, LL_EP_STAT_RX, USB_EP_RX_VALID);
}

void usb_dcd_ep_stall(uint8_t ep, bool stall)
{
    uint32_t n = ep & 0x0Fu;
    if (ep & 0x80u) {
        ep_clear(n, LL_EP_CTR_TX); /* a packet sent just before is dropped */
        ep_change(n, stall ? LL_EP_STAT_TX : LL_EP_STAT_TX | LL_EP_DTOG_TX,
                  stall ? USB_EP_TX_STALL : USB_EP_TX_NAK);
    } else {
        ep_change(n, stall ? LL_EP_STAT_RX : LL_EP_STAT_RX | LL_EP_DTOG_RX,
                  stall ? USB_EP_RX_STALL : USB_EP_RX_NAK);
    }
}

void usb_dcd_set_address(uint8_t address)
{
    new_address = address; /* written once the status packet has gone; 0 too, */
    address_pending = true; /* from the Address state back to Default */
}

/* One endpoint per interrupt: it stays pending while there is more. */
static void endpoint_event(uint32_t n)
{
    uint32_t reg = usb_ll_ep(n);
    if (n >= EP_COUNT) {
        ep_clear(n, LL_EP_CTR_RX | LL_EP_CTR_TX);
        return;
    }
    /* Sent first: a status packet goes before the SETUP that follows it. */
    if (reg & LL_EP_CTR_TX) {
        ep_clear(n, LL_EP_CTR_TX);
        if (n == 0u && address_pending) {
            LL_USB->DADDR = USB_DADDR_EF | new_address;
            address_pending = false;
        }
        usb_event_sent((uint8_t)(0x80u | n));
    }
    if (reg & LL_EP_CTR_RX) {
        uint8_t packet[USB_PACKET_SIZE];
        usb_ll_rx_wait();
        uint32_t len = usb_ll_rx_count(n);
        if (len > sizeof packet) {
            len = sizeof packet;
        }
        usb_ll_read(packet, PMA_RX(n), len);
        ep_clear(n, LL_EP_CTR_RX);
        if (!(reg & LL_EP_SETUP)) {
            if (n == 0u && len == 0u) { /* a status packet: ready for the next SETUP */
                ep_change(0u, LL_EP_STAT_RX, USB_EP_RX_VALID);
            }
            usb_event_received((uint8_t)n, packet, (uint16_t)len);
        } else if (len == 8u) {
            usb_event_setup(packet);
        }
    }
}

static void interrupt(void)
{
    uint32_t istr = LL_USB->ISTR;
    if (istr & USB_ISTR_RESET) {
        LL_USB->ISTR = ~(USB_ISTR_RESET | USB_ISTR_SUSP); /* a SUSP from before it is stale */
        new_address = 0u;
        address_pending = false;
        for (uint32_t n = 0; n < EP_COUNT; n++) {
            ep_disable(n);
        }
        LL_USB->DADDR = USB_DADDR_EF;
        usb_event_reset();
        return;
    }
    if ((istr & USB_ISTR_WKUP) && (LL_USB->FNR & USB_FNR_RXDP)) {
        /* D+ high, with or without D-: noise, and back to suspend (RM0438
         * Table 427). */
        LL_USB->CNTR &= ~(LL_CNTR_SUSPEND | LL_CNTR_SUSPEND_RDY);
        LL_USB->ISTR = ~USB_ISTR_WKUP;
        LL_USB->CNTR |= LL_CNTR_SUSPEND;
        LL_USB->CNTR |= LL_CNTR_SUSPEND_RDY;
    } else if (istr & USB_ISTR_WKUP) {
        /* A SUSP that was already pending belongs to the bus that has just
         * woken up: handling it next would suspend an active bus. The suspend
         * check starts again with the resume (RM0438 ISTR.SUSP), so a bus that
         * goes idle again raises it afresh. */
        LL_USB->CNTR &= ~(LL_CNTR_SUSPEND | LL_CNTR_SUSPEND_RDY);
        LL_USB->ISTR = ~(USB_ISTR_WKUP | USB_ISTR_SUSP);
        usb_event_suspend(false);
    } else if (istr & USB_ISTR_SUSP) { /* also what pulling the cable looks like */
        LL_USB->CNTR |= LL_CNTR_SUSPEND;
        LL_USB->ISTR = ~USB_ISTR_SUSP; /* after SUSPEN, as ST's PCD does */
        LL_USB->CNTR |= LL_CNTR_SUSPEND_RDY;
        usb_event_suspend(true);
    }
    if (istr & USB_ISTR_CTR) {
        endpoint_event(istr & LL_ISTR_EP);
    }
}

void Default_Handler(void); /* generated vectors.c */

/* Weak, like the other drivers' handlers; see tim.c. */
void CHIP_USB_ISR(void);
__attribute__((weak)) void CHIP_USB_ISR(void)
{
    if (!service) {
        Default_Handler(); /* enabled, but nobody handles it */
    }
    service();
}

void usb_dcd_init(uint32_t priority)
{
    chip_usb_enable();
    LL_USB->CNTR = LL_CNTR_RESET; /* powers the transceiver (PDWN = 0) */
    fw_delay_us(5u);              /* tSTARTUP */
    LL_USB->CNTR = 0u;
    LL_USB->ISTR = 0u;
    for (uint32_t n = 0; n < EP_COUNT; n++) {
        usb_ll_buffers(n, PMA_TX(n), PMA_RX(n));
    }
    service = interrupt;
    LL_USB->CNTR = USB_CNTR_CTRM | LL_CNTR_RESETM | USB_CNTR_SUSPM | USB_CNTR_WKUPM;
    NVIC_SetPriority(CHIP_USB_IRQN, priority);
    NVIC_EnableIRQ(CHIP_USB_IRQN);
    LL_USB->BCDR |= LL_PULL_UP; /* the host sees the device now */
}
