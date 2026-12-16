/* usb_otg.c - controller driver (usb_dcd.h) for the OTG FS peripheral with
 * FIFOs, used as a device: FW_USB_VERSION 3 (F4). */
#include "status.h"
#include "usb_dcd.h"

#define EP_COUNT 4u

/* FIFO sizes in 32-bit words; the F401 has 320. */
#define RX_WORDS   128u
#define TX0_WORDS  16u
#define TX1_WORDS  64u
#define TX2_WORDS  16u
#define TX3_WORDS  16u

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
static uint8_t out_data[EP_COUNT][USB_PACKET_SIZE];
static uint16_t out_len[EP_COUNT];
static bool out_ready[EP_COUNT];
static void (*volatile service)(void); /* set by init, so an unused USB costs little */

/* Waits, but not for ever: this runs in the interrupt, where millis() may
 * stand still. */
static void wait_bits(const volatile uint32_t *reg, uint32_t mask, uint32_t value)
{
    for (uint32_t n = 0; n < 100000u && (*reg & mask) != value; n++) {
    }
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

/* Stop every armed OUT endpoint but 0 the way ST's USB_EPStopXfer does: set
 * the global OUT NAK, wait until it is effective, disable the endpoints and
 * wait for EPDISD, clear the global NAK. An OUT endpoint with EPENA set would
 * otherwise stay armed (and take a packet) after it was "closed". */
static void disable_out(void)
{
    uint32_t armed = 0u;
    for (uint32_t n = 1; n < EP_COUNT; n++) {
        if (EP_OUT(n)->DOEPCTL & USB_OTG_DOEPCTL_EPENA) {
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

void usb_dcd_ep_open(uint8_t ep, enum usb_ep_type type, uint16_t packet)
{
    uint32_t n = ep & 0x0Fu;
    /* Endpoint 0 encodes its size: 0 is 64 bytes. */
    uint32_t ctl = USB_OTG_DIEPCTL_USBAEP | (uint32_t)type << USB_OTG_DIEPCTL_EPTYP_Pos |
                   USB_OTG_DIEPCTL_SD0PID_SEVNFRM | USB_OTG_DIEPCTL_SNAK | (n ? packet : 0u);
    if (ep & 0x80u) {
        EP_IN(n)->DIEPCTL = ctl | n << USB_OTG_DIEPCTL_TXFNUM_Pos;
        DEV->DAINTMSK |= 1u << n;
    } else {
        out_ready[n] = false;
        EP_OUT(n)->DOEPCTL = ctl;
        DEV->DAINTMSK |= 1u << (16u + n);
    }
}

void usb_dcd_ep_close_all(void)
{
    disable_out();
    for (uint32_t n = 1; n < EP_COUNT; n++) {
        disable_in(n);
        EP_IN(n)->DIEPCTL &= ~USB_OTG_DIEPCTL_USBAEP;
        EP_OUT(n)->DOEPCTL = USB_OTG_DOEPCTL_SNAK;
        out_ready[n] = false;
    }
    DEV->DAINTMSK &= 1u | 1u << 16;
}

void usb_dcd_ep_send(uint8_t ep, const void *data, uint16_t len)
{
    uint32_t n = ep & 0x0Fu;
    const uint8_t *p = data;
    EP_IN(n)->DIEPTSIZ = 1u << USB_OTG_DIEPTSIZ_PKTCNT_Pos | len;
    EP_IN(n)->DIEPCTL |= USB_OTG_DIEPCTL_CNAK | USB_OTG_DIEPCTL_EPENA;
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
    return 1u << USB_OTG_DOEPTSIZ_PKTCNT_Pos | USB_PACKET_SIZE |
           (n ? 0u : 3u << USB_OTG_DOEPTSIZ_STUPCNT_Pos);
}

void usb_dcd_ep_receive(uint8_t ep)
{
    uint32_t n = ep & 0x0Fu;
    out_ready[n] = false;
    EP_OUT(n)->DOEPTSIZ = out_size(n);
    EP_OUT(n)->DOEPCTL |= USB_OTG_DOEPCTL_CNAK | USB_OTG_DOEPCTL_EPENA;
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
                                USB_OTG_DIEPCTL_SD0PID_SEVNFRM;
        }
    } else if (stall) {
        EP_OUT(n)->DOEPCTL |= USB_OTG_DOEPCTL_STALL;
    } else {
        EP_OUT(n)->DOEPCTL = (EP_OUT(n)->DOEPCTL & ~USB_OTG_DOEPCTL_STALL) |
                             USB_OTG_DOEPCTL_SD0PID_SEVNFRM;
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
    } else if (n < EP_COUNT) {
        to = out_data[n];
        room = sizeof out_data[n];
        out_len[n] = (uint16_t)(len < room ? len : room);
        out_ready[n] = true;
    }
    uint32_t word = 0;
    for (uint32_t i = 0; i < len; i++) { /* the whole entry must be popped */
        word = i & 3u ? word >> 8 : FIFO(0);
        if (i < room) {
            to[i] = (uint8_t)word;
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
                if (out_ready[n]) {
                    out_ready[n] = false;
                    /* The same for a read the host ended early with its status packet. */
                    if (n == 0u && out_len[0] == 0u &&
                        (EP_IN(0u)->DIEPCTL & USB_OTG_DIEPCTL_EPENA)) {
                        disable_in(0u);
                    }
                    usb_event_received((uint8_t)n, out_data[n], out_len[n]);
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
    OTG->DIEPTXF[0] = TX1_WORDS << 16 | (RX_WORDS + TX0_WORDS);
    OTG->DIEPTXF[1] = TX2_WORDS << 16 | (RX_WORDS + TX0_WORDS + TX1_WORDS);
    OTG->DIEPTXF[2] = TX3_WORDS << 16 | (RX_WORDS + TX0_WORDS + TX1_WORDS + TX2_WORDS);

    DEV->DIEPMSK = USB_OTG_DIEPMSK_XFRCM;
    DEV->DOEPMSK = USB_OTG_DOEPMSK_XFRCM | USB_OTG_DOEPMSK_STUPM;
    DEV->DAINTMSK = 1u | 1u << 16;
    service = interrupt;
    OTG->GINTSTS = 0xFFFFFFFFu;
    OTG->GINTMSK = USB_OTG_GINTMSK_USBRST | USB_OTG_GINTMSK_ENUMDNEM | USB_OTG_GINTMSK_RXFLVLM |
                   USB_OTG_GINTMSK_IEPINT | USB_OTG_GINTMSK_OEPINT | USB_OTG_GINTMSK_USBSUSPM |
                   USB_OTG_GINTMSK_WUIM;
    OTG->GAHBCFG |= USB_OTG_GAHBCFG_GINT;
    NVIC_SetPriority(CHIP_USB_IRQN, priority);
    NVIC_EnableIRQ(CHIP_USB_IRQN);
    DEV->DCTL &= ~USB_OTG_DCTL_SDIS; /* attach: the host sees the device now */
}
