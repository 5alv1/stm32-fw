/* Example rehosted harness: the code under test is an I2C target (a register
 * file the bus master reads and writes) and a background read; the input
 * decides what the bus does.
 *
 * FUZZ_MODES: rehost
 */
#include "fuzz.h"
#include "i2c.h"

static uint8_t regs[8];
static uint8_t incoming[3];
static size_t writes, reads;

/* Code under test: the first byte written is a register number. */
static void on_event(I2C_TypeDef *i2c, enum i2c_target_event ev, size_t n)
{
    static uint8_t pointer;
    switch (ev) {
    case I2C_TARGET_WRITE_REQ:
        i2c_target_rx(i2c, incoming, sizeof incoming);
        break;
    case I2C_TARGET_WRITE_DONE:
        writes++;
        if (n > 0u) {
            pointer = incoming[0] % sizeof regs;
        }
        for (size_t i = 1; i < n; i++) {
            regs[(pointer + i - 1u) % sizeof regs] = incoming[i];
        }
        break;
    case I2C_TARGET_READ_REQ:
        i2c_target_tx(i2c, &regs[pointer], sizeof regs - pointer);
        break;
    case I2C_TARGET_READ_DONE:
        reads++;
        FUZZ_CHECK(n <= sizeof regs - pointer);
        break;
    }
}

static volatile int finished;

static void on_read(I2C_TypeDef *i2c, enum fw_status st, size_t n)
{
    (void)i2c;
    FUZZ_CHECK(st != FW_OK || n == 4u);
    finished++;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    uint8_t buf[4];

    fuzz_feed(data, size);
    for (size_t i = 0; i < sizeof regs; i++) {
        regs[i] = 0;
    }
    writes = reads = 0;
    finished = 0;
    i2c_init(I2C_I2C1, 400000u);
    i2c_target_listen(I2C_I2C1, 0x42, on_event, 2u);
    if (i2c_read_it(I2C1, 0x48, buf, sizeof buf, on_read) == FW_OK) {
        FUZZ_CHECK(i2c_busy(I2C1) || finished == 1);
        (void)i2c_wait(I2C1);
    }
    while (fuzz_left()) {
        fuzz_irq_i2c(I2C1);
    }
    FUZZ_CHECK(writes + reads <= size);
    i2c_target_stop(I2C1);
    return 0;
}
