/* usb_otg.c - controller driver (usb_dcd.h) for the OTG FS peripheral with
 * FIFOs, used as a device: FW_USB_VERSION 3 (F4). */
#include "status.h"
#include "usb_dcd.h"

#define EP_COUNT 4u /* endpoint numbers 0..3, each way */

/* FIFO sizes in 32-bit words; the F401 has 320. Endpoints 1..3 get their
 * transmit FIFOs from what is left, sized by the descriptors. All OUT
 * endpoints share the receive FIFO, which also holds SETUPs and status words. */
#define FIFO_WORDS 320u
#define RX_WORDS   128u
#define TX0_WORDS  16u
#define TX_MIN     16u
#define RX_PACKET  384u /* the largest OUT packet the receive FIFO is good for */

/* GRXSTSP packet status */
#define PKT_OUT_DATA   2u
#define PKT_SETUP_DATA 6u
#define TURNAROUND     6u /* GUSBCFG.TRDT for an AHB clock of 32 MHz or more */
#define FULL_SPEED     3u /* DCFG.DSPD with the built-in transceiver */

#define OTG       USB_OTG_FS
#define OTG_BASE  ((uintptr_t)USB_OTG_FS_PERIPH_BASE)
#define DEV       ((USB_OTG_DeviceTypeDef *)(OTG_BASE + USB_OTG_DEVICE_BASE))
#define EP_IN(n)  ((USB_OTG_INEndpointTypeDef *)(OTG_BASE + USB_OTG_IN_ENDPOINT_BASE + (n) * USB_OTG_EP_REG_SIZE))
#define EP_OUT(n) ((USB_OTG_OUTEndpointTypeDef *)(OTG_BASE + USB_OTG_OUT_ENDPOINT_BASE + (n) * USB_OTG_EP_REG_SIZE))
#define FIFO(n)   (*(volatile uint32_t *)(OTG_BASE + USB_OTG_FIFO_BASE + (n) * USB_OTG_FIFO_SIZE))
#define PCGCCTL   (*(volatile uint32_t *)(OTG_BASE + USB_OTG_PCGCCTL_BASE))

/* What has been read out of the receive FIFO and not yet reported. */
static uint8_t setup_packet[8];
static struct {
    uint8_t *buf;
    uint16_t room, size, len;
    bool ready;
} out[EP_COUNT];
static uint32_t fifo_next; /* first free word of the FIFO memory */
static uint32_t iso_in, iso_out; /* one bit per open isochronous endpoint */
static void (*volatile service)(void); /* set by init, so an unused USB costs little */

/* Waits, but not for ever: this runs in the interrupt, where millis() may
 * stand still. */
static void wait_bits(const volatile uint32_t *reg, uint32_t mask, uint32_t value)
{
    for (uint32_t n = 0; n < 100000u && (*reg & mask) != value; n++) {
    }
}

/* An isochronous transfer is for one frame: the next one. */
static uint32_t next_frame(void)
{
    return DEV->DSTS & (1u << 8) ? USB_OTG_DIEPCTL_SD0PID_SEVNFRM : USB_OTG_DIEPCTL_SODDFRM;
}

static void flush_tx(uint32_t fifo) /* 0x10: all of them */
{
    wait_bits(&OTG->GRSTCTL, USB_OTG_GRSTCTL_AHBIDL, USB_OTG_GRSTCTL_AHBIDL);
    OTG->GRSTCTL = USB_OTG_GRSTCTL_TXFFLSH | fifo << USB_OTG_GRSTCTL_TXFNUM_Pos;
    wait_bits(&OTG->GRSTCTL, USB_OTG_GRSTCTL_TXFFLSH, 0u);
}

static void disable_in(uint32_t n)
{
    if (EP_IN(n)->DIEPCTL & USB_OTG_DIEPCTL_EPENA) {
        EP_IN(n)->DIEPCTL |= USB_OTG_DIEPCTL_SNAK;
        EP_IN(n)->DIEPCTL |= USB_OTG_DIEPCTL_EPDIS;
        /* A disable still pending would also cancel the next transfer. */
        wait_bits(&EP_IN(n)->DIEPCTL, USB_OTG_DIEPCTL_EPENA, 0u);
    }
    flush_tx(n);
    /* The flags go with the transfer: usb_dcd.h says a stall or a close drops
     * it, so an XFRC that arrives after that decision must not be reported to a
     * class that has just reset the endpoint. */
    EP_IN(n)->DIEPINT = 0xFFu;
}

static void receive_fifo(void);

/* Stop the armed OUT endpoints in `which` (one bit per number) the way ST's
 * USB_EPStopXfer does: set the global OUT NAK, wait until it is effective,
 * disable the endpoints and wait for EPDISD, clear the global NAK. An OUT
 * endpoint with EPENA set would otherwise stay armed (and take a packet) after
 * it was "closed". */
static void disable_out(uint32_t which)
{
    uint32_t armed = 0u;
    for (uint32_t n = 1; n < EP_COUNT; n++) {
        if ((which & (1u << n)) && (EP_OUT(n)->DOEPCTL & USB_OTG_DOEPCTL_EPENA)) {
            armed |= 1u << n;
        }
    }
    if (!armed) {
        return;
    }
    if (!(OTG->GINTSTS & USB_OTG_GINTSTS_BOUTNAKEFF)) {
        DEV->DCTL |= USB_OTG_DCTL_SGONAK;
    }
    /* The effective flag is raised once the receive FIFO's "global OUT NAK"
     * entry has been popped; whatever stands before it is popped properly. */
    for (uint32_t i = 0; i < 100000u && !(OTG->GINTSTS & USB_OTG_GINTSTS_BOUTNAKEFF); i++) {
        if (OTG->GINTSTS & USB_OTG_GINTSTS_RXFLVL) {
            receive_fifo();
        }
    }
    for (uint32_t n = 1; n < EP_COUNT; n++) {
        if (armed & (1u << n)) {
            EP_OUT(n)->DOEPCTL |= USB_OTG_DOEPCTL_SNAK | USB_OTG_DOEPCTL_EPDIS;
            wait_bits(&EP_OUT(n)->DOEPINT, USB_OTG_DOEPINT_EPDISD, USB_OTG_DOEPINT_EPDISD);
            EP_OUT(n)->DOEPINT = USB_OTG_DOEPINT_EPDISD;
        }
    }
    DEV->DCTL |= USB_OTG_DCTL_CGONAK;
}

bool usb_dcd_ep_alloc(uint8_t ep, enum usb_ep_type type, uint16_t packet)
{
    (void)type;
    uint32_t n = ep & 0x0Fu;
    if (n == 0u || n >= EP_COUNT) {
        return false;
    }
    if (!(ep & 0x80u)) {
        return packet <= RX_PACKET;
    }
    uint32_t words = (packet + 3u) / 4u;
    if (words < TX_MIN) {
        words = TX_MIN;
    }
    if (fifo_next + words > FIFO_WORDS) {
        return false;
    }
    OTG->DIEPTXF[n - 1u] = words << 16 | fifo_next;
    fifo_next += words;
    return true;
}

void usb_dcd_ep_open(uint8_t ep, enum usb_ep_type type, uint16_t packet)
{
    uint32_t n = ep & 0x0Fu;
    bool iso = type == USB_XFER_ISOCHRONOUS;
    /* Endpoint 0 encodes its size: 0 is 64 bytes. */
    uint32_t ctl = USB_OTG_DIEPCTL_USBAEP | (uint32_t)type << USB_OTG_DIEPCTL_EPTYP_Pos |
                   (iso ? 0u : USB_OTG_DIEPCTL_SD0PID_SEVNFRM) | USB_OTG_DIEPCTL_SNAK |
                   (n ? packet : 0u);
    if (ep & 0x80u) {
        iso_in = (iso_in & ~(1u << n)) | (uint32_t)iso << n;
        EP_IN(n)->DIEPCTL = ctl | n << USB_OTG_DIEPCTL_TXFNUM_Pos;
        DEV->DAINTMSK |= 1u << n;
    } else {
        iso_out = (iso_out & ~(1u << n)) | (uint32_t)iso << n;
        out[n].ready = false;
        out[n].buf = NULL;
        out[n].size = packet;
        EP_OUT(n)->DOEPCTL = ctl;
        DEV->DAINTMSK |= 1u << (16u + n);
    }
}

void usb_dcd_ep_close(uint8_t ep)
{
    uint32_t n = ep & 0x0Fu;
    if (ep & 0x80u) {
        disable_in(n);
        EP_IN(n)->DIEPCTL &= ~USB_OTG_DIEPCTL_USBAEP;
        iso_in &= ~(1u << n);
        DEV->DAINTMSK &= ~(1u << n);
    } else {
        disable_out(1u << n);
        EP_OUT(n)->DOEPCTL = USB_OTG_DOEPCTL_SNAK;
        out[n].ready = false;
        out[n].buf = NULL;
        iso_out &= ~(1u << n);
        DEV->DAINTMSK &= ~(1u << (16u + n));
    }
}

void usb_dcd_ep_close_all(void)
{
    disable_out(~0u);
    for (uint32_t n = 1; n < EP_COUNT; n++) {
        disable_in(n);
        EP_IN(n)->DIEPCTL &= ~USB_OTG_DIEPCTL_USBAEP;
        EP_OUT(n)->DOEPCTL = USB_OTG_DOEPCTL_SNAK;
        out[n].ready = false;
        out[n].buf = NULL;
    }
    iso_in = iso_out = 0u;
    fifo_next = RX_WORDS + TX0_WORDS;
    DEV->DAINTMSK &= 1u | 1u << 16;
}

void usb_dcd_ep_send(uint8_t ep, const void *data, uint16_t len)
{
    uint32_t n = ep & 0x0Fu;
    const uint8_t *p = data;
    uint32_t iso = iso_in & (1u << n);
    EP_IN(n)->DIEPTSIZ = 1u << USB_OTG_DIEPTSIZ_PKTCNT_Pos | len |
                         (iso ? 1u << USB_OTG_DIEPTSIZ_MULCNT_Pos : 0u);
    EP_IN(n)->DIEPCTL |= USB_OTG_DIEPCTL_CNAK | USB_OTG_DIEPCTL_EPENA | (iso ? next_frame() : 0u);
    for (uint32_t i = 0; i < len; i += 4u) {
        uint32_t word = 0;
        for (uint32_t b = 0; b < 4u && i + b < len; b++) {
            word |= (uint32_t)p[i + b] << (8u * b);
        }
        FIFO(n) = word;
    }
}

/* One packet; endpoint 0 also keeps room for three SETUPs. */
static uint32_t out_size(uint32_t n)
{
    return 1u << USB_OTG_DOEPTSIZ_PKTCNT_Pos | (n ? out[n].size : USB_EP0_SIZE) |
           (n ? 0u : 3u << USB_OTG_DOEPTSIZ_STUPCNT_Pos);
}

void usb_dcd_ep_receive(uint8_t ep, void *buf, uint16_t room)
{
    uint32_t n = ep & 0x0Fu;
    out[n].ready = false;
    out[n].buf = buf;
    out[n].room = room;
    EP_OUT(n)->DOEPTSIZ = out_size(n);
    EP_OUT(n)->DOEPCTL |= USB_OTG_DOEPCTL_CNAK | USB_OTG_DOEPCTL_EPENA |
                          (iso_out & (1u << n) ? next_frame() : 0u);
}

void usb_dcd_ep_stall(uint8_t ep, bool stall)
{
    uint32_t n = ep & 0x0Fu;
    if (ep & 0x80u) {
        if (n != 0u || !stall) {
            disable_in(n); /* drops the transfer */
        }
        if (stall) {
            EP_IN(n)->DIEPCTL |= USB_OTG_DIEPCTL_STALL;
        } else {
            EP_IN(n)->DIEPCTL = (EP_IN(n)->DIEPCTL & ~USB_OTG_DIEPCTL_STALL) |
                                (iso_in & (1u << n) ? 0u : USB_OTG_DIEPCTL_SD0PID_SEVNFRM);
        }
    } else if (stall) {
        EP_OUT(n)->DOEPCTL |= USB_OTG_DOEPCTL_STALL;
    } else {
        EP_OUT(n)->DOEPCTL = (EP_OUT(n)->DOEPCTL & ~USB_OTG_DOEPCTL_STALL) |
                             (iso_out & (1u << n) ? 0u : USB_OTG_DOEPCTL_SD0PID_SEVNFRM);
    }
}

void usb_dcd_connect(bool on)
{
    if (on) {
        DEV->DCTL &= ~USB_OTG_DCTL_SDIS;
    } else {
        DEV->DCTL |= USB_OTG_DCTL_SDIS;
    }
}

void usb_dcd_frames(bool on)
{
    if (on) {
        OTG->GINTMSK |= USB_OTG_GINTMSK_SOFM;
    } else {
        OTG->GINTMSK &= ~USB_OTG_GINTMSK_SOFM;
    }
}

void usb_dcd_wakeup(bool on)
{
    if (on) {
        PCGCCTL = 0u;
        DEV->DCTL |= USB_OTG_DCTL_RWUSIG;
    } else {
        DEV->DCTL &= ~USB_OTG_DCTL_RWUSIG;
    }
}

void usb_dcd_set_address(uint8_t address)
{
    /* This controller wants it before the status packet. */
    DEV->DCFG = (DEV->DCFG & ~USB_OTG_DCFG_DAD) | (uint32_t)address << USB_OTG_DCFG_DAD_Pos;
}

/* One entry of the receive FIFO. */
static void receive_fifo(void)
{
    uint32_t status = OTG->GRXSTSP;
    uint32_t n = status & USB_OTG_GRXSTSP_EPNUM;
    uint32_t len = (status & USB_OTG_GRXSTSP_BCNT) >> USB_OTG_GRXSTSP_BCNT_Pos;
    uint32_t kind = (status & USB_OTG_GRXSTSP_PKTSTS) >> USB_OTG_GRXSTSP_PKTSTS_Pos;
    if (kind != PKT_OUT_DATA && kind != PKT_SETUP_DATA) {
        return; /* the transfer-complete markers carry no data */
    }
    uint8_t *to = NULL;
    uint32_t room = 0;
    if (kind == PKT_SETUP_DATA) {
        to = setup_packet;
        room = sizeof setup_packet;
    } else if (n < EP_COUNT && out[n].buf) {
        to = out[n].buf;
        room = out[n].room;
        out[n].len = (uint16_t)(len < room ? len : room);
        out[n].ready = true;
    }
    uint32_t word = 0;
    for (uint32_t i = 0; i < len; i++) { /* the whole entry must be popped */
        word = i & 3u ? word >> 8 : FIFO(0);
        if (i < room) {
            to[i] = (uint8_t)word;
        }
    }
}

/* Isochronous transfers that did not happen in the frame they were armed for. */
static void missed_frames(uint32_t pending)
{
    if (pending & USB_OTG_GINTSTS_IISOIXFR) {
        OTG->GINTSTS = USB_OTG_GINTSTS_IISOIXFR;
        for (uint32_t n = 1; n < EP_COUNT; n++) {
            if ((iso_in & (1u << n)) && (EP_IN(n)->DIEPCTL & USB_OTG_DIEPCTL_EPENA)) {
                disable_in(n);
                usb_event_missed((uint8_t)(0x80u | n));
            }
        }
    }
    if (pending & USB_OTG_GINTSTS_PXFR_INCOMPISOOUT) {
        OTG->GINTSTS = USB_OTG_GINTSTS_PXFR_INCOMPISOOUT;
        for (uint32_t n = 1; n < EP_COUNT; n++) {
            if ((iso_out & (1u << n)) && (EP_OUT(n)->DOEPCTL & USB_OTG_DOEPCTL_EPENA)) {
                EP_OUT(n)->DOEPCTL |= next_frame(); /* still armed: try the next one */
            }
        }
    }
}

static void interrupt(void)
{
    uint32_t pending = OTG->GINTSTS & OTG->GINTMSK;
    if (pending & USB_OTG_GINTSTS_USBRST) {
        OTG->GINTSTS = USB_OTG_GINTSTS_USBRST;
        usb_dcd_set_address(0u);
        flush_tx(0x10u);
        usb_dcd_ep_close_all();
        EP_OUT(0u)->DOEPTSIZ = out_size(0u);
    }
    if (pending & USB_OTG_GINTSTS_ENUMDNE) {
        OTG->GINTSTS = USB_OTG_GINTSTS_ENUMDNE;
        usb_event_reset();
    }
    if (pending & USB_OTG_GINTSTS_RXFLVL) {
        receive_fifo();
    }
    /* Sent before received: a status packet goes before the next SETUP. */
    if (pending & USB_OTG_GINTSTS_IEPINT) {
        for (uint32_t n = 0; n < EP_COUNT; n++) {
            if ((DEV->DAINT & (1u << n)) && (EP_IN(n)->DIEPINT & USB_OTG_DIEPINT_XFRC)) {
                EP_IN(n)->DIEPINT = USB_OTG_DIEPINT_XFRC;
                usb_event_sent((uint8_t)(0x80u | n));
            }
        }
    }
    if (pending & USB_OTG_GINTSTS_OEPINT) {
        for (uint32_t n = 0; n < EP_COUNT; n++) {
            if (!(DEV->DAINT & (1u << (16u + n)))) {
                continue;
            }
            uint32_t flags = EP_OUT(n)->DOEPINT;
            if (flags & USB_OTG_DOEPINT_XFRC) {
                EP_OUT(n)->DOEPINT = USB_OTG_DOEPINT_XFRC;
                if (out[n].ready) {
                    out[n].ready = false;
                    /* The same for a read the host ended early with its status packet. */
                    if (n == 0u && out[0].len == 0u &&
                        (EP_IN(0u)->DIEPCTL & USB_OTG_DIEPCTL_EPENA)) {
                        disable_in(0u);
                    }
                    usb_event_received((uint8_t)n, out[n].len);
                }
            }
            if (flags & USB_OTG_DOEPINT_STUP) {
                EP_OUT(n)->DOEPINT = USB_OTG_DOEPINT_STUP;
                if (n == 0u) {
                    EP_OUT(0u)->DOEPTSIZ = out_size(0u);
                    /* A control read the host gave up on is still queued: the
                     * core NAKs it but keeps it, in front of the next answer. */
                    if (EP_IN(0u)->DIEPCTL & USB_OTG_DIEPCTL_EPENA) {
                        disable_in(0u);
                    }
                    usb_event_setup(setup_packet);
                }
            }
        }
    }
    missed_frames(pending);
    if (pending & USB_OTG_GINTSTS_SOF) {
        OTG->GINTSTS = USB_OTG_GINTSTS_SOF;
        usb_event_frame((uint16_t)((DEV->DSTS & USB_OTG_DSTS_FNSOF) >> USB_OTG_DSTS_FNSOF_Pos & 0x7FFu));
    }
    if (pending & USB_OTG_GINTSTS_WKUINT) {
        OTG->GINTSTS = USB_OTG_GINTSTS_WKUINT;
        usb_event_suspend(false);
    }
    if (pending & USB_OTG_GINTSTS_USBSUSP) {
        OTG->GINTSTS = USB_OTG_GINTSTS_USBSUSP;
        /* The flag also rises on a bus that is active again by the time the
         * handler runs; DSTS says whether it is suspended now (ST's PCD does
         * the same, after the resume as here). */
        if (DEV->DSTS & USB_OTG_DSTS_SUSPSTS) {
            usb_event_suspend(true);
        }
    }
}

void Default_Handler(void); /* generated vectors.c */

void CHIP_USB_ISR(void);
__attribute__((weak)) void CHIP_USB_ISR(void)
{
    if (!service) {
        Default_Handler();
    }
    service();
}

void usb_dcd_init(uint32_t priority)
{
    chip_usb_enable();
    OTG->GUSBCFG |= USB_OTG_GUSBCFG_PHYSEL;
    wait_bits(&OTG->GRSTCTL, USB_OTG_GRSTCTL_AHBIDL, USB_OTG_GRSTCTL_AHBIDL);
    OTG->GRSTCTL |= USB_OTG_GRSTCTL_CSRST;
    wait_bits(&OTG->GRSTCTL, USB_OTG_GRSTCTL_CSRST, 0u);
    /* Transceiver on; no VBUS pin needed. */
    OTG->GCCFG = USB_OTG_GCCFG_PWRDWN | USB_OTG_GCCFG_NOVBUSSENS;
    OTG->GUSBCFG = (OTG->GUSBCFG & ~(USB_OTG_GUSBCFG_FHMOD | USB_OTG_GUSBCFG_TRDT)) |
                   USB_OTG_GUSBCFG_FDMOD | TURNAROUND << USB_OTG_GUSBCFG_TRDT_Pos;
    fw_delay_us(25000u); /* the forced mode takes 25 ms to apply */
    PCGCCTL = 0u;
    DEV->DCTL |= USB_OTG_DCTL_SDIS;
    DEV->DCFG |= FULL_SPEED << USB_OTG_DCFG_DSPD_Pos;

    OTG->GRXFSIZ = RX_WORDS;
    OTG->DIEPTXF0_HNPTXFSIZ = TX0_WORDS << 16 | RX_WORDS;
    fifo_next = RX_WORDS + TX0_WORDS;

    DEV->DIEPMSK = USB_OTG_DIEPMSK_XFRCM;
    DEV->DOEPMSK = USB_OTG_DOEPMSK_XFRCM | USB_OTG_DOEPMSK_STUPM;
    DEV->DAINTMSK = 1u | 1u << 16;
    service = interrupt;
    OTG->GINTSTS = 0xFFFFFFFFu;
    OTG->GINTMSK = USB_OTG_GINTMSK_USBRST | USB_OTG_GINTMSK_ENUMDNEM | USB_OTG_GINTMSK_RXFLVLM |
                   USB_OTG_GINTMSK_IEPINT | USB_OTG_GINTMSK_OEPINT | USB_OTG_GINTMSK_USBSUSPM |
                   USB_OTG_GINTMSK_WUIM | USB_OTG_GINTMSK_IISOIXFRM |
                   USB_OTG_GINTMSK_PXFRM_IISOOXFRM;
    OTG->GAHBCFG |= USB_OTG_GAHBCFG_GINT;
    NVIC_SetPriority(CHIP_USB_IRQN, priority);
    NVIC_EnableIRQ(CHIP_USB_IRQN);
    DEV->DCTL &= ~USB_OTG_DCTL_SDIS; /* attach: the host sees the device now */
}
