/* usb_fs_v1.h - the USB device peripheral with 16-bit registers and 1 KB of
 * packet memory that takes 16-bit accesses (L5; also L4 and F0x2). */
#ifndef FW_USB_FS_V1_H
#define FW_USB_FS_V1_H

#include "fw.h"

#if FW_USB_VERSION == 1 /* empty elsewhere, so an editor can open it */

#define LL_USB          USB
#define LL_EP_KEEP      USB_EPREG_MASK /* everything that is not a toggle bit */
#define LL_EP_CTR_RX    USB_EP_CTR_RX
#define LL_EP_CTR_TX    USB_EP_CTR_TX
#define LL_EP_SETUP     USB_EP_SETUP
#define LL_EP_STAT_RX   USB_EPRX_STAT
#define LL_EP_STAT_TX   USB_EPTX_STAT
#define LL_EP_DTOG_RX   USB_EP_DTOG_RX
#define LL_EP_DTOG_TX   USB_EP_DTOG_TX
#define LL_CNTR_RESET   USB_CNTR_FRES
#define LL_CNTR_RESETM  USB_CNTR_RESETM
#define LL_CNTR_SUSPEND USB_CNTR_FSUSP
#define LL_CNTR_SUSPEND_RDY 0u /* no such bit */
#define LL_ISTR_EP      USB_ISTR_EP_ID
#define LL_PULL_UP      USB_BCDR_DPPU
#define LL_CNTR_WAKEUP  USB_CNTR_RESUME
#define LL_PMA_SIZE     1024u
#define LL_RX_SMALL     62u /* up to here a receive buffer is counted in 2-byte blocks */

static inline uint32_t usb_ll_ep(uint32_t n)
{
    return (&USB->EP0R)[2u * n]; /* a reserved half-word follows each */
}

static inline void usb_ll_ep_set(uint32_t n, uint32_t value)
{
    (&USB->EP0R)[2u * n] = (uint16_t)value;
}

static inline volatile uint16_t *usb_ll_pma(uint32_t offset)
{
    /* 0x400 above the registers; the header names it only as _NS and _S. */
    return (volatile uint16_t *)(uintptr_t)(USB_BASE + 0x400u + offset);
}

/* The buffer table at offset 0: per endpoint register two buffers, each an
 * address and a count. Slot 0 is the transmit buffer and slot 1 the receive
 * buffer; an isochronous endpoint uses both in its one direction. `room` is 0
 * for a buffer that is transmitted from, else a size usb_ll_rx_room() gave. */
static inline void usb_ll_buffer(uint32_t n, uint32_t slot, uint32_t offset, uint32_t room)
{
    uint32_t count = room == 0u            ? 0u
                     : room <= LL_RX_SMALL ? (room / 2u) << 10
                                           : 0x8000u | (room / 32u - 1u) << 10;
    USB->BTABLE = 0u;
    usb_ll_pma(8u * n)[2u * slot] = (uint16_t)offset;
    usb_ll_pma(8u * n)[2u * slot + 1u] = (uint16_t)count;
}

static inline uint32_t usb_ll_buffer_at(uint32_t n, uint32_t slot)
{
    return usb_ll_pma(8u * n)[2u * slot];
}

static inline void usb_ll_tx_count(uint32_t n, uint32_t slot, uint32_t len)
{
    usb_ll_pma(8u * n)[2u * slot + 1u] = (uint16_t)len;
}

static inline uint32_t usb_ll_rx_count(uint32_t n, uint32_t slot)
{
    return usb_ll_pma(8u * n)[2u * slot + 1u] & 0x3FFu;
}

static inline void usb_ll_write(uint32_t offset, const uint8_t *from, uint32_t len)
{
    volatile uint16_t *to = usb_ll_pma(offset);
    for (uint32_t i = 0; i < len; i += 2u) {
        *to++ = (uint16_t)(from[i] | (i + 1u < len ? from[i + 1u] << 8 : 0));
    }
}

/* ES0448 2.18.3: CTR is raised a little before the last packet memory accesses
 * of an OUT transfer are done. Wait 800 ns (full speed) before reading the
 * count and data; this is at least 1 us at any core clock. */
static inline void usb_ll_rx_wait(void)
{
    fw_delay_us(1u);
}

static inline void usb_ll_read(uint8_t *to, uint32_t offset, uint32_t len)
{
    const volatile uint16_t *from = usb_ll_pma(offset);
    uint16_t half = 0;
    for (uint32_t i = 0; i < len; i++) {
        half = i & 1u ? (uint16_t)(half >> 8) : *from++;
        to[i] = (uint8_t)half;
    }
}

#endif

#endif
