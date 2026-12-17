/* usb_fs.c - controller driver (usb_dcd.h) for the full-speed USB peripheral
 * with packet memory: FW_USB_VERSION 1 (L5) and 2 (G5). */
#include "status.h"
#include "usb_dcd.h"

#if FW_USB_VERSION == 1
#include "usb_fs_v1.h"
#else
#include "usb_fs_v2.h"
#endif

/* The peripheral has eight endpoint registers. Each serves one endpoint number
 * in both directions if their types are the same, and otherwise one direction:
 * usb_dcd_ep_alloc() hands them out. Register 0 is endpoint 0. */
#define REGS    8u
#define NONE    0xFFu
#define PMA_EP0 64u /* after the buffer table: 64 bytes each way for endpoint 0 */

static struct {
    uint8_t *buf;  /* where the armed packet goes */
    uint16_t room;
    uint8_t type;
} regs[REGS];
static uint8_t reg_of[2][USB_EP_NUMBERS]; /* OUT, IN */
static uint32_t pma_next;                 /* first free byte of the packet memory */

static uint8_t new_address;
static bool address_pending; /* SET_ADDRESS seen, status packet not yet sent */
static void (*volatile service)(void); /* set by init, so an unused USB costs little */

/* In an endpoint register the flags CTR_* clear when written 0 and stay when
 * written 1; STAT_* and DTOG_* flip when written 1. */
static void ep_change(uint32_t r, uint32_t fields, uint32_t value)
{
    usb_ll_ep_set(r, ((usb_ll_ep(r) & (LL_EP_KEEP | fields)) ^ value) | LL_EP_CTR_RX | LL_EP_CTR_TX);
}

static void ep_clear(uint32_t r, uint32_t flag)
{
    usb_ll_ep_set(r, ((usb_ll_ep(r) & LL_EP_KEEP) | LL_EP_CTR_RX | LL_EP_CTR_TX) & ~flag);
}

/* What a receive buffer for `packet` bytes must measure. */
static uint32_t usb_ll_rx_room(uint32_t packet)
{
    return packet <= LL_RX_SMALL ? (packet + 3u) & ~3u : (packet + 31u) & ~31u;
}

bool usb_dcd_ep_alloc(uint8_t ep, enum usb_ep_type type, uint16_t packet)
{
    uint32_t n = ep & 0x0Fu, in = ep >> 7;
    if (n == 0u || n >= USB_EP_NUMBERS || packet > 1023u) {
        return false;
    }
    bool iso = type == USB_XFER_ISOCHRONOUS;
    uint32_t r = reg_of[!in][n]; /* the other direction's, if it can be shared */
    if (r == NONE || iso || regs[r].type != type) {
        for (r = 1u; r < REGS; r++) {
            uint32_t used = 0u;
            for (uint32_t i = 0; i < USB_EP_NUMBERS; i++) {
                used |= reg_of[0][i] == r || reg_of[1][i] == r;
            }
            if (!used) {
                break;
            }
        }
        if (r == REGS) {
            return false;
        }
    }
    uint32_t room = in ? 0u : usb_ll_rx_room(packet);
    uint32_t bytes = in ? (packet + 3u) & ~3u : room;
    uint32_t buffers = iso ? 2u : 1u;
    if (pma_next + buffers * bytes > LL_PMA_SIZE) {
        return false;
    }
    if (iso) {
        usb_ll_buffer(r, 0u, pma_next, room);
        usb_ll_buffer(r, 1u, pma_next + bytes, room);
    } else {
        usb_ll_buffer(r, in ? 0u : 1u, pma_next, room);
    }
    pma_next += buffers * bytes;
    regs[r].type = (uint8_t)type;
    reg_of[in][n] = (uint8_t)r;
    return true;
}

void usb_dcd_ep_open(uint8_t ep, enum usb_ep_type type, uint16_t packet)
{
    (void)packet; /* the buffer was sized by usb_dcd_ep_alloc() */
    uint32_t n = ep & 0x0Fu;
    bool in = ep & 0x80u;
    uint32_t r = reg_of[in][n];
    uint32_t fields = in ? LL_EP_STAT_TX | LL_EP_DTOG_TX : LL_EP_STAT_RX | LL_EP_DTOG_RX;
    uint32_t bits = type == USB_XFER_CONTROL     ? USB_EP_CONTROL
                    : type == USB_XFER_INTERRUPT ? USB_EP_INTERRUPT
                    : type == USB_XFER_BULK      ? USB_EP_BULK
                                                 : USB_EP_ISOCHRONOUS;
    /* Endpoint 0 waits for a SETUP as VALID, like in ST's driver: the manual
     * says both that NAK accepts one (50.5.2) and that it does not (EP_TYPE).
     * An isochronous endpoint has no NAK: it is disabled between packets. */
    uint32_t idle = type == USB_XFER_ISOCHRONOUS ? 0u
                    : in                         ? USB_EP_TX_NAK
                    : n == 0u                    ? USB_EP_RX_VALID
                                                 : USB_EP_RX_NAK;
    regs[r].buf = NULL;
    usb_ll_ep_set(r, ((usb_ll_ep(r) & fields) ^ idle) | bits | n | LL_EP_CTR_RX | LL_EP_CTR_TX);
}

/* Disabled, toggles 0, flags clear. */
static void ep_disable(uint32_t r)
{
    usb_ll_ep_set(r, usb_ll_ep(r) & (LL_EP_STAT_RX | LL_EP_STAT_TX | LL_EP_DTOG_RX | LL_EP_DTOG_TX));
}

void usb_dcd_ep_close(uint8_t ep)
{
    bool in = ep & 0x80u;
    uint32_t r = reg_of[in][ep & 0x0Fu];
    if (r == NONE) {
        return;
    }
    ep_clear(r, in ? LL_EP_CTR_TX : LL_EP_CTR_RX);
    /* Status to "disabled"; the toggle stays, opening sets it. */
    ep_change(r, in ? LL_EP_STAT_TX : LL_EP_STAT_RX, 0u);
    if (!in) {
        regs[r].buf = NULL;
    }
}

/* Forgets every endpoint but 0. */
static void forget(void)
{
    for (uint32_t i = 0; i < USB_EP_NUMBERS; i++) {
        reg_of[0][i] = reg_of[1][i] = i ? NONE : 0u;
    }
    pma_next = PMA_EP0 + 128u;
}

void usb_dcd_ep_close_all(void)
{
    for (uint32_t r = 1; r < REGS; r++) {
        ep_disable(r);
    }
    forget();
}

void usb_dcd_ep_send(uint8_t ep, const void *data, uint16_t len)
{
    uint32_t r = reg_of[1][ep & 0x0Fu];
    uint32_t slot = 0u;
    if (regs[r].type == USB_XFER_ISOCHRONOUS) {
        slot = usb_ll_ep(r) & LL_EP_DTOG_TX ? 1u : 0u; /* the buffer that goes next */
    }
    usb_ll_write(usb_ll_buffer_at(r, slot), data, len);
    usb_ll_tx_count(r, slot, len);
    ep_change(r, LL_EP_STAT_TX, USB_EP_TX_VALID);
}

void usb_dcd_ep_receive(uint8_t ep, void *buf, uint16_t room)
{
    uint32_t r = reg_of[0][ep & 0x0Fu];
    regs[r].buf = buf;
    regs[r].room = room;
    ep_change(r, LL_EP_STAT_RX, USB_EP_RX_VALID);
}

void usb_dcd_ep_stall(uint8_t ep, bool stall)
{
    bool in = ep & 0x80u;
    uint32_t r = reg_of[in][ep & 0x0Fu];
    if (r == NONE || regs[r].type == USB_XFER_ISOCHRONOUS) {
        return; /* an isochronous endpoint has no handshake to stall with */
    }
    if (in) {
        ep_clear(r, LL_EP_CTR_TX); /* a packet sent just before is dropped */
        ep_change(r, stall ? LL_EP_STAT_TX : LL_EP_STAT_TX | LL_EP_DTOG_TX,
                  stall ? USB_EP_TX_STALL : USB_EP_TX_NAK);
    } else {
        ep_change(r, stall ? LL_EP_STAT_RX : LL_EP_STAT_RX | LL_EP_DTOG_RX,
                  stall ? USB_EP_RX_STALL : USB_EP_RX_NAK);
    }
}

void usb_dcd_connect(bool on)
{
    if (on) {
        LL_USB->BCDR |= LL_PULL_UP;
    } else {
        LL_USB->BCDR &= ~LL_PULL_UP;
    }
}

void usb_dcd_frames(bool on)
{
    if (on) {
        LL_USB->CNTR |= USB_CNTR_SOFM;
    } else {
        LL_USB->CNTR &= ~USB_CNTR_SOFM;
    }
}

void usb_dcd_wakeup(bool on)
{
    if (on) {
        LL_USB->CNTR &= ~(LL_CNTR_SUSPEND | LL_CNTR_SUSPEND_RDY);
        LL_USB->CNTR |= LL_CNTR_WAKEUP;
    } else {
        LL_USB->CNTR &= ~LL_CNTR_WAKEUP;
    }
}

void usb_dcd_set_address(uint8_t address)
{
    new_address = address; /* written once the status packet has gone; 0 too, */
    address_pending = true; /* from the Address state back to Default */
}

/* One endpoint register per interrupt: it stays pending while there is more. */
static void endpoint_event(uint32_t r)
{
    if (r >= REGS) {
        return;
    }
    uint32_t reg = usb_ll_ep(r);
    uint32_t n = reg & 0x0Fu; /* the endpoint number it serves */
    bool iso = regs[r].type == USB_XFER_ISOCHRONOUS;
    /* Sent first: a status packet goes before the SETUP that follows it. */
    if (reg & LL_EP_CTR_TX) {
        ep_clear(r, LL_EP_CTR_TX);
        if (iso) {
            ep_change(r, LL_EP_STAT_TX, 0u); /* nothing to send until the next one is queued */
        }
        if (r == 0u && address_pending) {
            LL_USB->DADDR = USB_DADDR_EF | new_address;
            address_pending = false;
        }
        usb_event_sent((uint8_t)(0x80u | n));
    }
    if (reg & LL_EP_CTR_RX) {
        uint8_t setup[8];
        uint8_t *to = regs[r].buf;
        uint32_t room = to ? regs[r].room : 0u;
        uint32_t slot = 1u;
        if (iso) {
            /* The toggle has moved on: the packet is in the other buffer. */
            slot = usb_ll_ep(r) & LL_EP_DTOG_RX ? 0u : 1u;
            ep_change(r, LL_EP_STAT_RX, 0u);
        }
        if (r == 0u && (reg & LL_EP_SETUP)) {
            to = setup;
            room = sizeof setup;
        }
        usb_ll_rx_wait();
        uint32_t len = usb_ll_rx_count(r, slot);
        uint32_t kept = len < room ? len : room;
        if (kept) {
            usb_ll_read(to, usb_ll_buffer_at(r, slot), kept);
        }
        ep_clear(r, LL_EP_CTR_RX);
        if (r != 0u || !(reg & LL_EP_SETUP)) {
            if (r == 0u && len == 0u) { /* a status packet: ready for the next SETUP */
                ep_change(0u, LL_EP_STAT_RX, USB_EP_RX_VALID);
            }
            usb_event_received((uint8_t)n, (uint16_t)kept);
        } else if (len == 8u) {
            usb_event_setup(setup);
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
        for (uint32_t r = 0; r < REGS; r++) {
            ep_disable(r);
        }
        forget();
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
    if (istr & USB_ISTR_SOF) {
        LL_USB->ISTR = ~USB_ISTR_SOF;
        usb_event_frame((uint16_t)(LL_USB->FNR & USB_FNR_FN));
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
    forget();
    usb_ll_buffer(0u, 0u, PMA_EP0, 0u);
    usb_ll_buffer(0u, 1u, PMA_EP0 + 64u, 64u);
    regs[0].type = USB_XFER_CONTROL;
    service = interrupt;
    LL_USB->CNTR = USB_CNTR_CTRM | LL_CNTR_RESETM | USB_CNTR_SUSPM | USB_CNTR_WKUPM;
    NVIC_SetPriority(CHIP_USB_IRQN, priority);
    NVIC_EnableIRQ(CHIP_USB_IRQN);
    LL_USB->BCDR |= LL_PULL_UP; /* the host sees the device now */
}
