/* tz_periph.c - initialising a peripheral in a TrustZone non-secure image
 * (include/tz_periph.h). selfcheck builds each CASE with the stem the case uses
 * listed secure (tests/tz_periph_list.h, TZP_STEM): it must be refused, and with
 * another stem listed, or none, it must build. Build test only. */
#ifndef CASE /* editors */
#define CASE 0
#endif

#include "adc.h"
#include "dac.h"
#include "i2c.h"
#include "spi.h"
#include "timer.h"
#include "uart.h"

int main(void)
{
#if CASE == 1
    uart_init(UART_USART1, 115200u);
#elif CASE == 2
    spi_init(SPI_SPI1, 1000000u, 0);
#elif CASE == 3
    i2c_init(I2C_I2C1, 100000u);
#elif CASE == 4
    timer_start(TIM_TIM3, 1000u, 1u);
#elif CASE == 5
    adc_init(ADC_ADC1);
#elif CASE == 6
    dac_init(DAC_DAC1, 1u);
#endif
    for (;;) {
    }
}
