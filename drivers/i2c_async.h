/* i2c_async.h - what i2c_v1.c and i2c_v2.c share for transfers in the
 * background and target mode: one slot per controller chip.h lists
 * (I2C_VECTORS), found from the register pointer. */
#ifndef FW_I2C_ASYNC_H
#define FW_I2C_ASYNC_H

#include "i2c.h"

#define I2C_SLOT(stem) SLOT_##stem,
enum { I2C_VECTORS(I2C_SLOT) I2C_SLOT_COUNT };

enum i2c_phase { PH_IDLE, PH_WRITE, PH_READ };

struct i2c_slot {
    /* master */
    i2c_done_fn done;
    uint32_t tx_route, rx_route;
    const uint8_t *tx;
    uint8_t *rx;
    size_t tx_len, rx_len;
    size_t pos;   /* bytes moved in the current phase (not by DMA) */
    size_t left;  /* bytes of the phase not yet given to NBYTES (v2) */
    size_t moved; /* bytes moved in the whole transfer, for `done` and i2c_wait */
    uint8_t addr;
    volatile uint8_t phase; /* enum i2c_phase; PH_IDLE = no transfer */
    bool final;             /* the current phase ends the transfer */
    enum fw_status err;     /* first error seen */
    volatile enum fw_status result;
    /* v1 only: where the receive sequence is */
    uint8_t step;
    uint32_t prio; /* of the I2C interrupts, for the DMA interrupt (v1) */
    /* target */
    i2c_target_fn tgt;
    volatile uint8_t tphase; /* enum i2c_phase */
    uint8_t *trx;
    const uint8_t *ttx;
    size_t trx_len, ttx_len, tn;
    size_t lost;
};

extern struct i2c_slot i2c_slots[I2C_SLOT_COUNT];

static inline struct i2c_slot *i2c_slot_of(const I2C_TypeDef *i2c)
{
#define I2C_FIND(stem)                 \
    if (i2c == stem##_REG) {           \
        return &i2c_slots[SLOT_##stem]; \
    }
    I2C_VECTORS(I2C_FIND)
    return NULL;
}

#endif
