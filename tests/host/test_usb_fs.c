/* The controller drivers (drivers/usb_fs.c, usb_otg.c) against plain memory.
 * Memory has none of the flag and toggle behaviour of the registers, so this
 * checks what is put where: packet memory or FIFO, counts, address, FIFO
 * layout. Enumeration itself is test_usb.c's. */
#include <string.h>

#include "sim.h"
#include "usb_dcd.h"
#include "usb_serial.h"

#if FW_USB_VERSION == 1 || FW_USB_VERSION == 2

#if FW_USB_VERSION == 1
#include "usb_fs_v1.h"
#else
#include "usb_fs_v2.h"
#endif

void CHIP_USB_ISR(void);

/* Endpoint `n` has these flags; the other registers are as given. */
static void interrupt(uint32_t istr, uint32_t n, uint32_t flags)
{
    usb_ll_ep_set(n, (usb_ll_ep(n) & ~(LL_EP_CTR_RX | LL_EP_CTR_TX | LL_EP_SETUP)) | flags);
    HW(LL_USB->ISTR) = istr;
    CHIP_USB_ISR();
}

static void setup(uint8_t type, uint8_t request, uint16_t value, uint16_t length)
{
    const uint8_t s[8] = {type, request, (uint8_t)value, (uint8_t)(value >> 8),
                          0u, 0u, (uint8_t)length, (uint8_t)(length >> 8)};
    usb_ll_write(128u, s, 8u); /* endpoint 0 receive buffer */
#if FW_USB_VERSION == 1
    usb_ll_pma(0u)[3] = (uint16_t)((usb_ll_pma(0u)[3] & 0xFC00u) | 8u);
#else
    usb_ll_pma(0u)[1] = (usb_ll_pma(0u)[1] & 0xFC00FFFFu) | 8u << 16;
#endif
    interrupt(USB_ISTR_CTR, 0u, LL_EP_CTR_RX | LL_EP_SETUP);
}

static uint32_t tx_count(uint32_t n)
{
#if FW_USB_VERSION == 1
    return usb_ll_pma(8u * n)[1];
#else
    return usb_ll_pma(8u * n)[0] >> 16;
#endif
}

int main(void)
{
    /* The oscillator and the reset are "ready" from the start. */
#if FW_USB_VERSION == 1
    HW(RCC->CRRCR) = RCC_CRRCR_HSI48RDY;
#else
    HW(RCC->CR) = RCC_CR_HSI48RDY;
#endif
    usb_serial_setup(2u);
    CHECK(LL_USB->BCDR & LL_PULL_UP);
    CHECK(LL_USB->CNTR & USB_CNTR_CTRM);
    CHECK((NVIC->ISER[(uint32_t)CHIP_USB_IRQN / 32u] >> ((uint32_t)CHIP_USB_IRQN % 32u)) & 1u);

    interrupt(USB_ISTR_RESET, 0u, 0u);
    CHECK(LL_USB->DADDR == USB_DADDR_EF);
    CHECK((usb_ll_ep(0u) & USB_EP_TYPE_MASK) == USB_EP_CONTROL);

    /* GET_DESCRIPTOR(device): 18 bytes queued from the transmit buffer. */
    setup(0x80u, 6u, 0x0100u, 64u);
    uint8_t back[64];
    CHECK(tx_count(0u) == 18u);
    usb_ll_read(back, 64u, 18u);
    CHECK(back[0] == 18u && back[1] == 1u && back[7] == 64u);
    CHECK((back[8] | back[9] << 8) == CFG_USB_VID);

    /* The address is written after the status packet, not before. */
    setup(0x00u, 5u, 42u, 0u);
    CHECK(tx_count(0u) == 0u && LL_USB->DADDR == USB_DADDR_EF);
    interrupt(USB_ISTR_CTR, 0u, LL_EP_CTR_TX);
    CHECK(LL_USB->DADDR == (USB_DADDR_EF | 42u));

    /* SET_ADDRESS(0) from the Address state goes back to the default address,
     * again after the status packet. */
    setup(0x00u, 5u, 0u, 0u);
    CHECK(LL_USB->DADDR == (USB_DADDR_EF | 42u));
    interrupt(USB_ISTR_CTR, 0u, LL_EP_CTR_TX);
    CHECK(LL_USB->DADDR == USB_DADDR_EF);
    /* And a later packet does not write it again. */
    HW(LL_USB->DADDR) = USB_DADDR_EF | 7u;
    interrupt(USB_ISTR_CTR, 0u, LL_EP_CTR_TX);
    CHECK(LL_USB->DADDR == (USB_DADDR_EF | 7u));
    setup(0x00u, 5u, 42u, 0u);
    interrupt(USB_ISTR_CTR, 0u, LL_EP_CTR_TX);
    CHECK(LL_USB->DADDR == (USB_DADDR_EF | 42u));

    /* Odd lengths survive the packet memory. */
    uint8_t odd[7] = {1u, 2u, 3u, 4u, 5u, 6u, 7u};
    memset(back, 0, sizeof back);
    usb_ll_write(192u, odd, sizeof odd);
    usb_ll_read(back, 192u, sizeof odd);
    CHECK(memcmp(back, odd, sizeof odd) == 0 && back[7] == 0u);

    /* Suspend and resume reach the flag in the control register. */
    interrupt(USB_ISTR_SUSP, 0u, 0u);
    CHECK(LL_USB->CNTR & LL_CNTR_SUSPEND);
    interrupt(USB_ISTR_WKUP, 0u, 0u);
    CHECK(!(LL_USB->CNTR & LL_CNTR_SUSPEND));
    /* G5: SUSPRDY goes with SUSPEN and leaves with it (ST's PCD does both). */
    interrupt(USB_ISTR_SUSP, 0u, 0u);
    CHECK((LL_USB->CNTR & (LL_CNTR_SUSPEND | LL_CNTR_SUSPEND_RDY)) ==
          (LL_CNTR_SUSPEND | LL_CNTR_SUSPEND_RDY));
    /* WKUP with a stale SUSP pending: the bus is active, and stays so. */
    interrupt(USB_ISTR_WKUP | USB_ISTR_SUSP, 0u, 0u);
    CHECK(!(LL_USB->CNTR & (LL_CNTR_SUSPEND | LL_CNTR_SUSPEND_RDY)));
    CHECK(!(LL_USB->ISTR & USB_ISTR_SUSP));

    /* A bulk OUT packet, from the packet memory to the serial port. */
    setup(0x00u, 9u, 1u, 0u);
    /* Endpoint 0x01 is the first one reserved: register 1. */
    usb_ll_write(usb_ll_buffer_at(1u, 1u), (const uint8_t *)"xyz", 3u);
#if FW_USB_VERSION == 1
    usb_ll_pma(8u)[3] = (uint16_t)((usb_ll_pma(8u)[3] & 0xFC00u) | 3u);
#else
    usb_ll_pma(8u)[1] = (usb_ll_pma(8u)[1] & 0xFC00FFFFu) | 3u << 16;
#endif
    interrupt(USB_ISTR_CTR | 1u, 1u, LL_EP_CTR_RX);
    CHECK(usb_serial_getc() == 'x' && usb_serial_getc() == 'y' && usb_serial_getc() == 'z');
    CHECK(usb_serial_getc() == -1);

    /* Reservations: the same number shares a register when the type is the
     * same, and nothing overlaps in the packet memory. */
    usb_dcd_ep_close_all();
    CHECK(usb_dcd_ep_alloc(0x01u, USB_XFER_BULK, 64u));
    CHECK(usb_dcd_ep_alloc(0x81u, USB_XFER_BULK, 64u));
    CHECK(usb_dcd_ep_alloc(0x02u, USB_XFER_BULK, 8u));
    CHECK(usb_dcd_ep_alloc(0x82u, USB_XFER_INTERRUPT, 16u));
    CHECK(usb_ll_buffer_at(1u, 1u) == 192u && usb_ll_buffer_at(1u, 0u) == 256u);
    CHECK(usb_ll_buffer_at(2u, 1u) == 320u && usb_ll_buffer_at(3u, 0u) == 328u);
    /* Isochronous takes a register of its own and both of its buffers. */
    CHECK(usb_dcd_ep_alloc(0x84u, USB_XFER_ISOCHRONOUS, 200u));
    CHECK(usb_ll_buffer_at(4u, 0u) == 344u && usb_ll_buffer_at(4u, 1u) == 544u);
    CHECK(!usb_dcd_ep_alloc(0x85u, USB_XFER_ISOCHRONOUS, 1023u) || LL_PMA_SIZE > 2790u);
    CHECK(!usb_dcd_ep_alloc(0x86u, USB_XFER_BULK, 1024u));
    usb_dcd_ep_open(0x84u, USB_XFER_ISOCHRONOUS, 200u);
    CHECK((usb_ll_ep(4u) & USB_EP_TYPE_MASK) == USB_EP_ISOCHRONOUS);
    CHECK((usb_ll_ep(4u) & 0x0Fu) == 4u);
    /* The packet goes into the buffer the toggle points at. */
    usb_ll_ep_set(4u, USB_EP_ISOCHRONOUS | 4u);
    usb_dcd_ep_send(0x84u, "A", 1u);
    usb_ll_read(back, 344u, 1u);
    CHECK(back[0] == 'A');
    usb_ll_ep_set(4u, USB_EP_ISOCHRONOUS | LL_EP_DTOG_TX | 4u);
    usb_dcd_ep_send(0x84u, "B", 1u);
    usb_ll_read(back, 544u, 1u);
    CHECK(back[0] == 'B');
    /* Eight registers, one of them endpoint 0's. */
    usb_dcd_ep_close_all();
    for (uint8_t n = 1; n < 8u; n++) {
        CHECK(usb_dcd_ep_alloc(n, USB_XFER_BULK, 8u));
    }
    CHECK(!usb_dcd_ep_alloc(0x81u, USB_XFER_INTERRUPT, 8u));
    CHECK(usb_dcd_ep_alloc(0x81u, USB_XFER_BULK, 8u));

    /* Start of frame, leaving the bus, resume signalling. */
    usb_dcd_frames(true);
    CHECK(LL_USB->CNTR & USB_CNTR_SOFM);
    HW(LL_USB->FNR) = 77u;
    interrupt(USB_ISTR_SOF, 0u, 0u);
    CHECK(usb_frame() == 77u);
    usb_dcd_frames(false);
    CHECK(!(LL_USB->CNTR & USB_CNTR_SOFM));
    usb_dcd_connect(false);
    CHECK(!(LL_USB->BCDR & LL_PULL_UP));
    usb_dcd_connect(true);
    CHECK(LL_USB->BCDR & LL_PULL_UP);
    usb_dcd_wakeup(true);
    CHECK(LL_USB->CNTR & LL_CNTR_WAKEUP);
    usb_dcd_wakeup(false);
    CHECK(!(LL_USB->CNTR & LL_CNTR_WAKEUP));
    return 0;
}

#elif FW_USB_VERSION == 3

void CHIP_USB_ISR(void);

#define DEV    ((USB_OTG_DeviceTypeDef *)((uintptr_t)USB_OTG_FS_PERIPH_BASE + USB_OTG_DEVICE_BASE))
#define EP_IN1 ((USB_OTG_INEndpointTypeDef *)((uintptr_t)USB_OTG_FS_PERIPH_BASE + USB_OTG_IN_ENDPOINT_BASE + USB_OTG_EP_REG_SIZE))
#define EP_OUT1 ((USB_OTG_OUTEndpointTypeDef *)((uintptr_t)USB_OTG_FS_PERIPH_BASE + USB_OTG_OUT_ENDPOINT_BASE + USB_OTG_EP_REG_SIZE))
#define FIFO1  (*(volatile uint32_t *)((uintptr_t)USB_OTG_FS_PERIPH_BASE + USB_OTG_FIFO_BASE + USB_OTG_FIFO_SIZE))

int main(void)
{
    HW(USB_OTG_FS->GRSTCTL) = USB_OTG_GRSTCTL_AHBIDL;
    usb_serial_setup(2u);
    CHECK(USB_OTG_FS->GCCFG == (USB_OTG_GCCFG_PWRDWN | USB_OTG_GCCFG_NOVBUSSENS));
    CHECK(USB_OTG_FS->GUSBCFG & USB_OTG_GUSBCFG_FDMOD);
    CHECK(!(DEV->DCTL & USB_OTG_DCTL_SDIS));
    CHECK(USB_OTG_FS->GAHBCFG & USB_OTG_GAHBCFG_GINT);
    /* The FIFOs follow each other and fit in the 320 words. */
    CHECK(USB_OTG_FS->GRXFSIZ == 128u);
    CHECK(usb_dcd_ep_alloc(0x81u, USB_XFER_BULK, 64u));
    CHECK(usb_dcd_ep_alloc(0x82u, USB_XFER_INTERRUPT, 8u));
    CHECK(usb_dcd_ep_alloc(0x83u, USB_XFER_ISOCHRONOUS, 512u));
    CHECK(USB_OTG_FS->DIEPTXF[0] == (16u << 16 | 144u));
    CHECK(USB_OTG_FS->DIEPTXF[1] == (16u << 16 | 160u));
    CHECK(USB_OTG_FS->DIEPTXF[2] == (128u << 16 | 176u));
    CHECK(!usb_dcd_ep_alloc(0x81u, USB_XFER_ISOCHRONOUS, 128u)); /* 16 words are left */
    CHECK(!usb_dcd_ep_alloc(0x84u, USB_XFER_BULK, 64u));         /* no endpoint 4 */
    CHECK(usb_dcd_ep_alloc(0x01u, USB_XFER_BULK, 64u));
    CHECK(!usb_dcd_ep_alloc(0x02u, USB_XFER_ISOCHRONOUS, 500u));

    usb_dcd_set_address(42u);
    CHECK((DEV->DCFG & USB_OTG_DCFG_DAD) >> USB_OTG_DCFG_DAD_Pos == 42u);
    usb_dcd_ep_open(0x81u, USB_XFER_BULK, 64u);
    CHECK((EP_IN1->DIEPCTL & USB_OTG_DIEPCTL_TXFNUM) == 1u << USB_OTG_DIEPCTL_TXFNUM_Pos);
    CHECK((EP_IN1->DIEPCTL & USB_OTG_DIEPCTL_MPSIZ) == 64u);
    usb_dcd_ep_send(0x81u, "abcde", 5u);
    CHECK(EP_IN1->DIEPTSIZ == (1u << USB_OTG_DIEPTSIZ_PKTCNT_Pos | 5u));
    CHECK(FIFO1 == 'e'); /* the last word written */

    /* Halting a busy endpoint disables it and flushes its FIFO. Memory never
     * clears EPENA, so this also checks that the waits give up. */
    HW(USB_OTG_FS->GRSTCTL) = USB_OTG_GRSTCTL_AHBIDL;
    CHECK(EP_IN1->DIEPCTL & USB_OTG_DIEPCTL_EPENA);
    usb_dcd_ep_stall(0x81u, true);
    CHECK(EP_IN1->DIEPCTL & USB_OTG_DIEPCTL_EPDIS);
    CHECK(EP_IN1->DIEPCTL & USB_OTG_DIEPCTL_SNAK);
    CHECK(EP_IN1->DIEPCTL & USB_OTG_DIEPCTL_STALL);
    CHECK(USB_OTG_FS->GRSTCTL ==
          (USB_OTG_GRSTCTL_TXFFLSH | 1u << USB_OTG_GRSTCTL_TXFNUM_Pos));

    /* Closing the endpoints with an OUT endpoint armed goes through the global
     * OUT NAK (set, waited for, cleared); with none armed it is not touched. */
    HW(DEV->DCTL) = 0u;
    usb_dcd_ep_close_all();
    CHECK(!(DEV->DCTL & (USB_OTG_DCTL_SGONAK | USB_OTG_DCTL_CGONAK)));
    usb_dcd_ep_open(0x01u, USB_XFER_BULK, 64u);
    static uint8_t packet[64];
    usb_dcd_ep_receive(0x01u, packet, sizeof packet);
    CHECK(EP_OUT1->DOEPCTL & USB_OTG_DOEPCTL_EPENA);
    HW(EP_OUT1->DOEPINT) = USB_OTG_DOEPINT_EPDISD; /* the endpoint answers */
    HW(USB_OTG_FS->GINTSTS) = USB_OTG_GINTSTS_BOUTNAKEFF; /* already effective */
    usb_dcd_ep_close_all();
    CHECK(!(DEV->DCTL & USB_OTG_DCTL_SGONAK) && (DEV->DCTL & USB_OTG_DCTL_CGONAK));
    CHECK(!(EP_OUT1->DOEPCTL & USB_OTG_DOEPCTL_USBAEP));
    HW(DEV->DCTL) = 0u;
    HW(USB_OTG_FS->GINTSTS) = 0u;
    usb_dcd_ep_open(0x01u, USB_XFER_BULK, 64u);
    usb_dcd_ep_receive(0x01u, packet, sizeof packet);
    usb_dcd_ep_close_all(); /* never gets effective in memory: gives up */
    CHECK((DEV->DCTL & (USB_OTG_DCTL_SGONAK | USB_OTG_DCTL_CGONAK)) ==
          (USB_OTG_DCTL_SGONAK | USB_OTG_DCTL_CGONAK));

    /* An isochronous endpoint is armed for the next frame: odd after an even
     * one and the other way round. */
    HW(DEV->DSTS) = 0u;
    usb_dcd_ep_open(0x81u, USB_XFER_ISOCHRONOUS, 64u);
    CHECK(!(EP_IN1->DIEPCTL & USB_OTG_DIEPCTL_SD0PID_SEVNFRM));
    usb_dcd_ep_send(0x81u, "abc", 3u);
    CHECK(EP_IN1->DIEPCTL & USB_OTG_DIEPCTL_SODDFRM);
    CHECK(EP_IN1->DIEPTSIZ == (1u << USB_OTG_DIEPTSIZ_MULCNT_Pos | 1u << USB_OTG_DIEPTSIZ_PKTCNT_Pos | 3u));
    usb_dcd_ep_open(0x81u, USB_XFER_ISOCHRONOUS, 64u);
    HW(DEV->DSTS) = 1u << 8;
    usb_dcd_ep_send(0x81u, "abc", 3u);
    CHECK(EP_IN1->DIEPCTL & USB_OTG_DIEPCTL_SD0PID_SEVNFRM);
    CHECK(!(EP_IN1->DIEPCTL & USB_OTG_DIEPCTL_SODDFRM));
    HW(DEV->DSTS) = 0u;

    /* Suspend only counts if DSTS says so; the flag goes either way. */
    {
        const uint8_t conf[8] = {0x00u, 9u, 1u, 0u, 0u, 0u, 0u, 0u};
        usb_event_setup(conf);
        CHECK(usb_configured());
        HW(DEV->DSTS) = 0u;
        HW(USB_OTG_FS->GINTSTS) = USB_OTG_GINTSTS_USBSUSP;
        CHIP_USB_ISR();
        CHECK(usb_configured());
        HW(DEV->DSTS) = USB_OTG_DSTS_SUSPSTS;
        HW(USB_OTG_FS->GINTSTS) = USB_OTG_GINTSTS_USBSUSP;
        CHIP_USB_ISR();
        CHECK(!usb_configured());
        /* Resume and suspend together: resumed, and suspended again only if
         * the bus is idle at that point. */
        HW(DEV->DSTS) = 0u;
        HW(USB_OTG_FS->GINTSTS) = USB_OTG_GINTSTS_WKUINT | USB_OTG_GINTSTS_USBSUSP;
        CHIP_USB_ISR();
        CHECK(usb_configured());
        HW(DEV->DSTS) = 0u;
    }
    return 0;
}

#else

int main(void)
{
    return 0; /* this chip has no USB device */
}

#endif
