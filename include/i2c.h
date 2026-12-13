/* i2c.h - I2C controller (master), 7-bit addresses, up to 400 kHz.
 *
 *   i2c_init(I2C_I2C1, 100000u);
 *   i2c_write_read(I2C1, 0x68, &reg, 1, buf, 6);
 *
 * SCL/SDA go in BOARD_PINS as AF, OD pins (with external pull-ups, or UP for
 * short wires at low speed). `addr` is the 7-bit address, not shifted. */
#ifndef FW_I2C_H
#define FW_I2C_H

#include "status.h"

#define i2c_init(inst, bus_hz)                                                     \
    do {                                                                           \
        FW_STATIC_ASSERT((bus_hz) > 0u && (bus_hz) <= 400000u,                     \
                         "I2C bus speed must be 1..400000 Hz");                    \
        I2C_TIMING_CHECK(FW_XCAT(inst, _CLK_HZ), bus_hz);                          \
        FW_XCAT(inst, _CLK_ENABLE)();                                              \
        i2c_setup(FW_XCAT(inst, _REG), I2C_TIMING(FW_XCAT(inst, _CLK_HZ), bus_hz)); \
    } while (0)

/* I2C_TIMING() and I2C_TIMING_CHECK() come from the IP version's header. */
#if FW_I2C_VERSION == 1
#include "i2c_v1.h"
#else
#include "i2c_v2.h"
#endif

void i2c_setup(I2C_TypeDef *i2c, uint32_t timing);
enum fw_status i2c_write(I2C_TypeDef *i2c, uint8_t addr, const void *data, size_t len);
enum fw_status i2c_read(I2C_TypeDef *i2c, uint8_t addr, void *data, size_t len);
/* Write, repeated START, read: the usual "read a register" transaction. */
enum fw_status i2c_write_read(I2C_TypeDef *i2c, uint8_t addr, const void *tx, size_t tx_len,
                              void *rx, size_t rx_len);

#endif
