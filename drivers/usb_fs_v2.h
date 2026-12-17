/* usb_fs_v2.h - the "DRD" USB peripheral with 32-bit registers and 2 KB of
 * packet memory that takes 32-bit accesses (G5; also G0B1, H5, U5x5), used
 * here as a device only. */
#ifndef FW_USB_FS_V2_H
#define FW_USB_FS_V2_H

#include "fw.h"
#include "status.h"

#if FW_USB_VERSION == 2 /* empty elsewhere, so an editor can open it */

#define LL_USB          USB_DRD_FS
#define LL_EP_KEEP      USB_CHEP_REG_MASK
#define LL_EP_CTR_RX    USB_CHEP_VTRX
#define LL_EP_CTR_TX    USB_CHEP_VTTX
#define LL_EP_SETUP     USB_CHEP_SETUP
#define LL_EP_STAT_RX   USB_CHEP_STATRX
#define LL_EP_STAT_TX   USB_CHEP_STATTX
#define LL_EP_DTOG_RX   USB_CHEP_DTOGRX
#define LL_EP_DTOG_TX   USB_CHEP_DTOGTX
#define LL_CNTR_RESET   USB_CNTR_USBRST
#define LL_CNTR_RESETM  USB_CNTR_RST_DCONM
#define LL_CNTR_SUSPEND USB_CNTR_SUSPEN
/* RM0514 58.5.7 (suspend procedure, step 3), and ST's HAL2: set with SUSPEN, so the
 * transceiver gives up its static current while still seeing a resume. */
#define LL_CNTR_SUSPEND_RDY USB_CNTR_SUSPRDY
#define LL_ISTR_EP      USB_ISTR_IDN
#define LL_PULL_UP      USB_BCDR_DPPU_DPD
#define LL_CNTR_WAKEUP  USB_CNTR_L2RES
#define LL_PMA_SIZE     2048u
#define LL_RX_SMALL     60u /* up to here a receive buffer is counted in 2-byte blocks */

static inline uint32_t usb_ll_ep(uint32_t n)
{
    return (&USB_DRD_FS->CHEP0R)[n];
}

static inline void usb_ll_ep_set(uint32_t n, uint32_t value)
{
    (&USB_DRD_FS->CHEP0R)[n] = value;
}

static inline volatile uint32_t *usb_ll_pma(uint32_t offset)
{
    return (volatile uint32_t *)(uintptr_t)(USB_DRD_PMAADDR + offset);
}

/* The buffer table at offset 0: per endpoint register two descriptors, each the
 * address in the low half and the byte count in bits 25:16. Slot 0 is TXBD and
 * slot 1 RXBD; an isochronous endpoint uses both in its one direction. `room`
 * is 0 for a buffer that is transmitted from, else a size usb_ll_rx_room()
 * gave: 2-byte blocks, or with BLSIZE (bit 31) one more 32-byte block than
 * NUM_BLOCK (bits 30:26) says. */
static inline void usb_ll_buffer(uint32_t n, uint32_t slot, uint32_t offset, uint32_t room)
{
    uint32_t count = room == 0u            ? 0u
                     : room <= LL_RX_SMALL ? (room / 2u) << 26
                                           : 1u << 31 | (room / 32u - 1u) << 26;
    usb_ll_pma(8u * n)[slot] = offset | count;
}

static inline uint32_t usb_ll_buffer_at(uint32_t n, uint32_t slot)
{
    return usb_ll_pma(8u * n)[slot] & 0xFFFFu;
}

static inline void usb_ll_tx_count(uint32_t n, uint32_t slot, uint32_t len)
{
    usb_ll_pma(8u * n)[slot] = (usb_ll_pma(8u * n)[slot] & 0xFFFFu) | len << 16;
}

/* This peripheral raises VTRX before it has finished writing the packet and
 * its count, so wait before reading either (ST's USB_DRD_GET_EP_RX_CNT does).
 * 800 ns are wanted at full speed; this is at least 1 us at any core clock. */
static inline void usb_ll_rx_wait(void)
{
    fw_delay_us(1u);
}

static inline uint32_t usb_ll_rx_count(uint32_t n, uint32_t slot)
{
    return (usb_ll_pma(8u * n)[slot] >> 16) & 0x3FFu;
}

/* `offset` is a multiple of 4. */
static inline void usb_ll_write(uint32_t offset, const uint8_t *from, uint32_t len)
{
    volatile uint32_t *to = usb_ll_pma(offset);
    for (uint32_t i = 0; i < len; i += 4u) {
        uint32_t word = 0;
        for (uint32_t b = 0; b < 4u && i + b < len; b++) {
            word |= (uint32_t)from[i + b] << (8u * b);
        }
        *to++ = word;
    }
}

static inline void usb_ll_read(uint8_t *to, uint32_t offset, uint32_t len)
{
    const volatile uint32_t *from = usb_ll_pma(offset);
    uint32_t word = 0;
    for (uint32_t i = 0; i < len; i++) {
        word = i & 3u ? word >> 8 : *from++;
        to[i] = (uint8_t)word;
    }
}

#endif

#endif
