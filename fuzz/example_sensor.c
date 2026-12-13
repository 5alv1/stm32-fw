/* Example rehosted harness: the input is what the I2C sensor and the button
 * send, so code that reads hardware is fuzzed without a board.
 *
 * FUZZ_MODES: rehost
 */
#include "fuzz.h"
#include "gpio_irq.h"
#include "i2c.h"

static volatile bool pressed;

static void on_button(unsigned line)
{
    (void)line;
    pressed = true;
}

/* Code under test: an average of the samples the sensor says it has. */
static int read_average(void)
{
    uint8_t reg = 0u, count, sample[8];
    if (i2c_write_read(I2C1, 0x48, &reg, 1, &count, 1) != FW_OK || count == 0u ||
        count > sizeof sample) {
        return -1;
    }
    if (i2c_read(I2C1, 0x48, sample, count) != FW_OK) {
        return -1;
    }
    unsigned sum = 0;
    for (unsigned i = 0; i < count; i++) {
        sum += sample[i];
    }
    return (int)(sum / count);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    fuzz_feed(data, size);
    pressed = false;
    i2c_init(I2C_I2C1, 100000u);
    gpio_irq_enable(PIN_BUTTON, GPIO_EDGE_FALLING, 2u, on_button);
    fuzz_irq_gpio(PIN_BUTTON & 15u);
    FUZZ_CHECK(pressed);
    FUZZ_CHECK(read_average() <= 255);
    return 0;
}
