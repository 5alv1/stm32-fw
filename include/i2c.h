/* i2c.h - I2C controller (master and target), 7-bit addresses, up to 400 kHz.
 *
 *   i2c_init(I2C_I2C1, 100000u);
 *   i2c_init(I2C_I2C1, 100000u, PIN_SCL, PIN_SDA);       // frees a stuck bus first
 *   i2c_write_read(I2C1, 0x68, &reg, 1, buf, 6);          // blocking
 *
 * In the background (the transfer ends in the I2C interrupt):
 *
 *   i2c_irq_enable(I2C_I2C1, 2u);                         // once, after i2c_init
 *   i2c_write_read_it(I2C1, 0x68, &reg, 1, buf, 6, done); // or ..._dma(I2C_I2C1, ...)
 *
 * As a target (slave): i2c_target_listen(I2C_I2C1, 0x42, on_event, 2u).
 *
 * SCL/SDA go in BOARD_PINS as AF, OD pins (with external pull-ups, or UP for
 * short wires at low speed). `addr` is the 7-bit address, not shifted. */
#ifndef FW_I2C_H
#define FW_I2C_H

#include "dma.h"
#include "gpio.h"
#include "status.h"
#include "tz_irq.h"
#include "tz_periph.h"

/* i2c_init(inst, bus_hz) or i2c_init(inst, bus_hz, scl, sda): with the pins,
 * i2c_bus_recover() runs first. */
#define i2c_init(inst, ...) \
    FW_I2C_INIT_PICK(__VA_ARGS__, FW_I2C_INIT_PINS, FW_I2C_INIT_ONE_PIN, FW_I2C_INIT, ) \
    (inst, __VA_ARGS__)
#define FW_I2C_INIT_PICK(a, b, c, name, ...) name
#define FW_I2C_INIT_ONE_PIN(inst, ...)                                             \
    FW_STATIC_ASSERT(0, "i2c_init takes both pins (SCL, SDA) or none")
#define FW_I2C_INIT_PINS(inst, bus_hz, scl, sda)                                   \
    do {                                                                           \
        FW_CHECK_NS_PERIPH(inst);                                                  \
        (void)i2c_bus_recover((scl), (sda)); /* the first transfer reports it */   \
        FW_I2C_INIT(inst, bus_hz);                                                 \
    } while (0)
#define FW_I2C_INIT(inst, bus_hz)                                                  \
    do {                                                                           \
        FW_STATIC_ASSERT((bus_hz) > 0u && (bus_hz) <= 400000u,                     \
                         "I2C bus speed must be 1..400000 Hz");                    \
        I2C_TIMING_CHECK(FW_XCAT(inst, _CLK_HZ), bus_hz);                          \
        FW_CHECK_NS_PERIPH(inst);                                                 \
        FW_XCAT(inst, _CLK_ENABLE)();                                              \
        i2c_setup(FW_XCAT(inst, _REG), I2C_TIMING(FW_XCAT(inst, _CLK_HZ), bus_hz)); \
    } while (0)

/* I2C_TIMING() and I2C_TIMING_CHECK() come from the IP version's header. */
#if FW_I2C_VERSION == 1
#include "i2c_v1.h"
#else
#include "i2c_v2.h"
#endif

/* ---- Transfers in the background -------------------------------------------
 * The buffers must stay valid until `done` runs or i2c_wait() returns. Only
 * one transfer per controller at a time; a call while one runs (or while the
 * bus is busy, or a target transfer is in progress) returns FW_ERR_BUSY and
 * touches nothing. `done` is optional and runs from the interrupt, after the
 * controller is idle again, so it may start the next transfer. It gets the
 * result as the blocking calls give it (FW_OK, FW_ERR_NACK, FW_ERR_BUS) and the
 * bytes moved (written plus read); on a NACK, those the device took. */
typedef void (*i2c_done_fn)(I2C_TypeDef *i2c, enum fw_status status, size_t count);

/* Enables the controller's interrupt lines (event and error: one line on F0
 * and G0, two elsewhere). Needed for every call below, and for the target mode. */
#define i2c_irq_enable(inst, priority)                                             \
    do {                                                                           \
        FW_CHECK_NS_IRQ(FW_XCAT(inst, _IRQN));                                     \
        i2c_irq_priority(FW_XCAT(inst, _REG), (priority));                         \
        NVIC_SetPriority(FW_XCAT(inst, _IRQN), (priority));                        \
        NVIC_EnableIRQ(FW_XCAT(inst, _IRQN));                                      \
        FW_CHECK_NS_IRQ(FW_XCAT(inst, _ER_IRQN));                                  \
        NVIC_SetPriority(FW_XCAT(inst, _ER_IRQN), (priority));                     \
        NVIC_EnableIRQ(FW_XCAT(inst, _ER_IRQN));                                   \
    } while (0)

/* What i2c_irq_enable() records: the DMA interrupt of the F4 runs at it too. */
void i2c_irq_priority(I2C_TypeDef *i2c, uint32_t priority);

/* Bytes move in the interrupt. Over 255 bytes is fine. */
enum fw_status i2c_write_it(I2C_TypeDef *i2c, uint8_t addr, const void *data, size_t len,
                            i2c_done_fn done);
enum fw_status i2c_read_it(I2C_TypeDef *i2c, uint8_t addr, void *data, size_t len,
                           i2c_done_fn done);
enum fw_status i2c_write_read_it(I2C_TypeDef *i2c, uint8_t addr, const void *tx, size_t tx_len,
                                 void *rx, size_t rx_len, i2c_done_fn done);

/* Bytes move by DMA (<inst>_TX_DMA, <inst>_RX_DMA from chip.h; name them in
 * CFG_DMA_USES). The interrupt still ends the transfer. At most 65535 bytes
 * per phase, else FW_ERR_RANGE. */
#define i2c_write_dma(inst, addr, data, len, done)                                 \
    i2c_xfer(FW_XCAT(inst, _REG), (addr), (data), (len), NULL, 0u,                 \
             FW_XCAT(inst, _TX_DMA), 0u, (done))
#define i2c_read_dma(inst, addr, buf, len, done)                                   \
    i2c_xfer(FW_XCAT(inst, _REG), (addr), NULL, 0u, (buf), (len), 0u,              \
             FW_XCAT(inst, _RX_DMA), (done))
#define i2c_write_read_dma(inst, addr, tx, tx_len, rx, rx_len, done)               \
    i2c_xfer(FW_XCAT(inst, _REG), (addr), (tx), (tx_len), (rx), (rx_len),          \
             FW_XCAT(inst, _TX_DMA), FW_XCAT(inst, _RX_DMA), (done))

/* What they all call. A route of 0 moves that phase's bytes in the interrupt. */
enum fw_status i2c_xfer(I2C_TypeDef *i2c, uint8_t addr, const void *tx, size_t tx_len, void *rx,
                        size_t rx_len, uint32_t tx_route, uint32_t rx_route, i2c_done_fn done);
/* True from the call that starts a transfer until `done` has run. */
bool i2c_busy(I2C_TypeDef *i2c);
/* Waits for the transfer in progress and returns its result; FW_ERR_TIMEOUT
 * (and an abort) if it makes no progress for CFG_IO_TIMEOUT_MS. Needs the
 * interrupt: don't call it with interrupts masked. */
enum fw_status i2c_wait(I2C_TypeDef *i2c);
/* Ends the transfer: the controller is reset (a STOP is not sent), and `done`
 * is not called. */
void i2c_abort(I2C_TypeDef *i2c);

/* ---- Target (slave) mode -------------------------------------------------
 * The controller answers `addr` (7-bit) and tells `handler` what happens, from
 * the interrupt. With the usual "write a register number, then read" pattern:
 *
 *   WRITE_REQ  the master writes to us: call i2c_target_rx() with a buffer
 *   WRITE_DONE the write ended (STOP or repeated START): `count` bytes arrived
 *   READ_REQ   the master reads from us: call i2c_target_tx() with the data
 *   READ_DONE  the read ended: `count` bytes were sent
 *
 * The clock is held low until the handler returns from a *_REQ, so keep it
 * short. Bytes beyond the receive buffer are NACKed (and dropped); a master
 * that reads past the data gets 0xFF. i2c_target_lost() counts both. */
enum i2c_target_event {
    I2C_TARGET_WRITE_REQ,
    I2C_TARGET_READ_REQ,
    I2C_TARGET_WRITE_DONE,
    I2C_TARGET_READ_DONE
};
typedef void (*i2c_target_fn)(I2C_TypeDef *i2c, enum i2c_target_event ev, size_t count);

#define i2c_target_listen(inst, addr, handler, priority)                           \
    do {                                                                           \
        FW_STATIC_ASSERT(!__builtin_constant_p(addr) || ((addr) >= 0x08u && (addr) <= 0x77u), \
                         "I2C target address must be 0x08..0x77");                 \
        i2c_irq_enable(inst, priority);                                            \
        i2c_target_start(FW_XCAT(inst, _REG), (addr), (handler));                  \
    } while (0)

/* What i2c_target_listen() calls; the interrupt must be enabled. */
void i2c_target_start(I2C_TypeDef *i2c, uint8_t addr, i2c_target_fn handler);
/* Stops answering; a transfer in progress is cut off. */
void i2c_target_stop(I2C_TypeDef *i2c);
/* From the handler of a *_REQ (or before): where the next write goes / what
 * the next read gives. Each applies to one phase. */
void i2c_target_rx(I2C_TypeDef *i2c, void *buf, size_t len);
void i2c_target_tx(I2C_TypeDef *i2c, const void *data, size_t len);
/* Bytes dropped or padded since i2c_target_start(). */
size_t i2c_target_lost(I2C_TypeDef *i2c);

/* Frees a bus that a device holds: after a reset in the middle of a transfer it
 * can keep SDA low, waiting for clocks. Drives the two pins as open-drain GPIOs
 * (up to 100 kHz): SCL is clocked until SDA is free, then a STOP is sent. The
 * pins' mode is put back afterwards (they are left open-drain).
 *
 * Configure the pins (AF, OD) before the call. It takes the bus, so not with a
 * transfer running, nor with another controller using the bus. FW_ERR_TIMEOUT:
 * SCL or SDA stays low (short, missing pull-up, or a device that wants a reset). */
enum fw_status i2c_bus_recover(pin_t scl, pin_t sda);

void i2c_setup(I2C_TypeDef *i2c, uint32_t timing);
enum fw_status i2c_write(I2C_TypeDef *i2c, uint8_t addr, const void *data, size_t len);
enum fw_status i2c_read(I2C_TypeDef *i2c, uint8_t addr, void *data, size_t len);
/* Write, repeated START, read: the usual "read a register" transaction. */
enum fw_status i2c_write_read(I2C_TypeDef *i2c, uint8_t addr, const void *tx, size_t tx_len,
                              void *rx, size_t rx_len);

#endif
