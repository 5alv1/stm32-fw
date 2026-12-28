/* hal_smoke.c - calls every driver API on instances all supported chips have,
 * so each macro is expanded and each driver is linked on every board. It is a
 * build test only: no pins are configured, don't flash it. */
/* The interrupts the calls below enable, for the TrustZone non-secure build. */
#define CFG_TZ_NS_IRQS_FROM_BUILD /* build test only: never flashed */
#define CFG_TZ_NS_IRQS(X) X(CHIP_RTC_IRQN)                                                     \
    X(TIM_TIM1_IRQN) X(TIM_TIM3_IRQN) X(UART_USART1_IRQN) X(EXTI13_IRQn)      \
    X(SPI_SPI1_IRQN)                                                           \
    X(CHIP_DMA_IRQN(DMA_ROUTE_CTRL(ADC_ADC1_DMA), DMA_ROUTE_CH(ADC_ADC1_DMA)))           \
    X(I2C_I2C1_IRQN) X(I2C_I2C1_ER_IRQN) X(I2C_I2C2_IRQN) X(I2C_I2C2_ER_IRQN)

#include "adc.h"
#include "aes.h"
#include "clock.h"
#include "console.h"
#include "crc.h"
#include "dac.h"
#include "flash.h"
#include "gpio_irq.h"
#include "i2c.h"
#if defined(CHIP_HAS_I2S) || defined(SMOKE_I2S_NONE) || defined(SMOKE_I2S_RATE)
#include "i2s.h"
#endif
#include "power.h"
#include "hash.h"
#include "rng.h"
#include "rtc.h"
#include "spi.h"
#include "timer.h"
#include "uart.h"
#include "usb.h"
#include "usb_serial.h"
#include "wdg.h"

static volatile uint32_t events;

PIN_DEFINE(SPARE, B, 5);

void gpio_irq_handler(unsigned line)
{
    events |= 1u << line;
}

void TIM_TIM3_ISR(void)
{
    timer_ack(TIM3);
    events++;
}

static void on_button(unsigned line)
{
    events += line;
}

static void on_byte(void)
{
    events++;
}

static void on_dma(uint32_t ev)
{
    events += ev;
}

static void on_i2c_done(I2C_TypeDef *i2c, enum fw_status st, size_t n)
{
    (void)i2c;
    events += (uint32_t)st + (uint32_t)n;
}

static void on_i2c_target(I2C_TypeDef *i2c, enum i2c_target_event ev, size_t n)
{
    static uint8_t reg[4];
    events += (uint32_t)n;
    if (ev == I2C_TARGET_WRITE_REQ) {
        i2c_target_rx(i2c, reg, sizeof reg);
    } else if (ev == I2C_TARGET_READ_REQ) {
        i2c_target_tx(i2c, reg, sizeof reg);
    }
}

static void on_tick(void)
{
    events++;
}

static void on_spi(enum fw_status st)
{
    events += st;
}

/* The chip's I2S instance: F4 has I2S2, G0 and G5 start at I2S1. */
#ifdef I2S_I2S1_REG
#define SMOKE_I2S I2S_I2S1
#else
#define SMOKE_I2S I2S_I2S2
#endif

int main(void)
{
    uint8_t buf[4] = {0};
#if FW_HASH_VERSION || defined(SMOKE_HASH)
    uint8_t digest[SHA256_SIZE];
#endif
#if FW_AES_VERSION || defined(SMOKE_AES)
    uint8_t aes_key[16] = {0}, aes_iv[AES_GCM_IV_SIZE] = {0}, aes_tag[AES_GCM_TAG_MAX];
#endif
    uint16_t raw = 0;

    board_early_init();
#if FW_WORLD != FW_WORLD_NS
    clock_init();
#endif
    pins_init();
    time_init();
    gpio_config(PIN_SPARE, GPIO_OUT, GPIO_PP, GPIO_PULL_NONE, GPIO_SPEED_LOW, 0);

    gpio_config(PIN_BUTTON, GPIO_IN, GPIO_PP, GPIO_PULL_NONE, GPIO_SPEED_LOW, 0);
    gpio_irq_enable(PIN_BUTTON, GPIO_EDGE_FALLING, 1u);
    gpio_irq_enable(PIN_BUTTON, GPIO_EDGE_FALLING, 1u, on_button);

    uart_init(UART_USART1, 115200u);
#ifdef SMOKE_BAUD /* selfcheck: a rate that must be refused */
    uart_init(UART_USART1, SMOKE_BAUD);
#endif
    events += uart_write(USART1, buf, sizeof buf);
    events += uart_read(USART1, buf, sizeof buf);
    events += (uint32_t)uart_getc(USART1);
    static uint8_t rx_buf[16];
    uart_rx_start(UART_USART1, rx_buf, 2u);
    uart_rx_start(UART_USART1, rx_buf, 2u, on_byte);
    events += uart_rx_lost(USART1);
    uart_rx_stop(USART1);

    spi_init(SPI_SPI1, 1000000u, 0);
    events += spi_transfer(SPI1, buf, buf, sizeof buf);
    spi_irq_enable(SPI_SPI1, 2u);
    events += spi_transfer_irq(SPI1, buf, buf, sizeof buf, on_spi);
    events += spi_transfer_irq(SPI1, NULL, buf, sizeof buf, NULL);
    events += spi_irq_status(SPI1);
    spi_irq_abort(SPI1);
    spi_target_init(SPI_SPI1, 0, SPI_NSS_PIN);
    spi_target_init(SPI_SPI2, 3, SPI_NSS_SOFT);
    events += spi_transfer(SPI1, buf, buf, sizeof buf);
    events += spi_transfer_irq(SPI1, buf, buf, sizeof buf, on_spi);
#if defined(CHIP_HAS_I2S) && !defined(SMOKE_I2S_NONE)
    static int32_t audio[8];
    i2s_init(SMOKE_I2S, I2S_MASTER_TX, I2S_PHILIPS, I2S_16, 48000u);
    i2s_init(SMOKE_I2S, I2S_MASTER_RX | I2S_MCLK_OUT | I2S_CK_HIGH, I2S_MSB, I2S_32,
             FW_XCAT(SMOKE_I2S, _CLK_HZ) / 1024u); /* MCK = clock / 4 */
    i2s_init(SMOKE_I2S, I2S_SLAVE_TX, I2S_LSB, I2S_24, 0u);
    i2s_init(SMOKE_I2S, I2S_SLAVE_RX, I2S_PHILIPS, I2S_16_EXT, 0u);
    events += i2s_start(SMOKE_I2S, audio, FW_ARRAY_LEN(audio), DMA_CIRCULAR);
    events += i2s_remaining(SMOKE_I2S);
    i2s_stop(SMOKE_I2S);
    events += i2s_start(SMOKE_I2S, audio, FW_ARRAY_LEN(audio), 0u);
    events += i2s_wait(SMOKE_I2S);
#endif
#ifdef SMOKE_I2S_RATE /* selfcheck: a rate that must be refused */
    i2s_init(SMOKE_I2S, I2S_MASTER_TX, I2S_PHILIPS, I2S_16, SMOKE_I2S_RATE);
#endif

    i2c_init(I2C_I2C1, 100000u);
    i2c_init(I2C_I2C2, 400000u);
    i2c_init(I2C_I2C1, 100000u, PIN(B, 6), PIN(B, 7));
    events += i2c_bus_recover(PIN(B, 6), PIN(B, 7));
    events += i2c_write(I2C1, 0x50, buf, sizeof buf);
    events += i2c_read(I2C1, 0x50, buf, sizeof buf);
    events += i2c_write_read(I2C2, 0x50, buf, 1, buf, sizeof buf);
    i2c_irq_enable(I2C_I2C2, 2u);
    events += i2c_write_it(I2C2, 0x50, buf, sizeof buf, on_i2c_done);
    events += i2c_read_it(I2C2, 0x50, buf, sizeof buf, NULL);
    events += i2c_write_read_it(I2C2, 0x50, buf, 1, buf, sizeof buf, on_i2c_done);
    events += i2c_busy(I2C2);
    events += i2c_wait(I2C2);
    i2c_abort(I2C2);
    i2c_target_listen(I2C_I2C2, 0x42, on_i2c_target, 3u);
    events += i2c_target_lost(I2C2);
    i2c_target_stop(I2C2);

    timer_start(TIM_TIM3, 1000u, 1u);
    timer_start(TIM_TIM1, 100u, 1u, on_tick);
    pwm_init(TIM_TIM1, 1, 20000u);
    pwm_set(TIM1, 1u, 250u);

    events += adc_init(ADC_ADC1);
    events += adc_read(ADC1, 4u, &raw);
    events += raw;

    events += uart_flush(USART1);
#if FW_WORLD != FW_WORLD_S
    events += flash_erase(FLASH_STORAGE_ADDR, sizeof buf);
    events += flash_write(FLASH_STORAGE_ADDR, buf, sizeof buf);
#endif
    flash_read(FLASH_STORAGE_ADDR, buf, sizeof buf);
    console_flush();
    events += pwr_woke_from_standby();
    pwr_sleep();
#if FW_WORLD != FW_WORLD_NS
    pwr_stop();
#endif
    if (events == 1234u) {
        pwr_standby(PWR_WKUP(1));
    }

    static uint16_t samples[8];
    dma_on_event(ADC_ADC1_DMA, 2u, on_dma);
    events += uart_write_dma(UART_USART1, buf, sizeof buf);
    events += uart_read_dma(UART_USART1, buf, sizeof buf);
    events += uart_read_dma_circular(UART_USART1, buf, sizeof buf);
    events += dma_wait(UART_USART1_TX_DMA);
    events += dma_events(UART_USART1_RX_DMA);
    events += dma_remaining(UART_USART1_RX_DMA);
    uart_stop_dma(UART_USART1);
    i2c_irq_enable(I2C_I2C1, 2u);
    events += i2c_write_dma(I2C_I2C1, 0x50, buf, sizeof buf, on_i2c_done);
    events += i2c_wait(I2C1);
    events += i2c_read_dma(I2C_I2C1, 0x50, buf, sizeof buf, NULL);
    events += i2c_wait(I2C1);
    events += i2c_write_read_dma(I2C_I2C1, 0x50, buf, 1, buf, sizeof buf, on_i2c_done);
    events += i2c_wait(I2C1);
    events += spi_transfer_dma(SPI_SPI1, buf, NULL, sizeof buf);
    events += spi_dma_wait(SPI_SPI1);
    events += adc_start_dma(ADC_ADC1, 4u, samples, FW_ARRAY_LEN(samples));
    events += adc_stop_dma(ADC_ADC1);

#if (FW_USB_VERSION && CHIP_USB_CLOCK_OK) || defined(SMOKE_USB)
    usb_serial_init(2u);
    events += usb_serial_connected();
    events += usb_serial_write(buf, sizeof buf);
    events += usb_serial_flush();
    events += usb_serial_read(buf, sizeof buf);
    events += usb_serial_getc();
    static const uint8_t usb_descriptor[] = {
        USB_DEVICE_DESC(0xFFu, 0u, 0u, 0x1209u, 0x0001u, 0x0100u, 0u, 0u, 0u, 1u),
    };
    static const uint8_t usb_config[] = {
        USB_CONFIG_DESC(25u, 1u, 1u, 100u),
        USB_INTERFACE_DESC(0u, 0u, 1u, 0xFFu, 0u, 0u),
        USB_ENDPOINT_DESC(0x81u, USB_XFER_BULK, 64u, 0u),
    };
    static const uint8_t *const usb_configs[] = {usb_config};
    static const struct usb_device usb_dev = {.device = usb_descriptor, .configs = usb_configs};
    usb_init(&usb_dev, 2u);
    events += usb_write(0x81u, buf, sizeof buf);
    events += usb_read(0x01u, buf, sizeof buf);
    events += usb_busy(0x81u);
    usb_cancel(0x81u);
    usb_halt(0x81u, true);
    events += usb_halted(0x81u);
    events += usb_configured();
    events += usb_alt(0u);
    events += usb_frame();
    usb_control_finish(true, NULL, 0u);
    events += usb_wakeup();
    usb_connect(false);
#endif

    events += crc32(buf, sizeof buf);
    struct rtc_time when = {2026u, 1u, 1u, 0u, 0u, 0u};
    events += rtc_init();
    events += rtc_is_set();
    events += rtc_set(&when);
    rtc_get(&when);
    events += rtc_wake_after(10u, 2u);
    events += rtc_wake_after(10u, 2u, on_tick);
    rtc_wake_cancel();
    events += rtc_alarm_at(&when, 2u);
    events += rtc_alarm_at(&when, 2u, on_tick);
    rtc_alarm_cancel();
#if FW_HASH_VERSION || defined(SMOKE_HASH)
    hash_init();
    sha256_start();
    sha256_update(buf, sizeof buf);
    events += sha256_finish(digest);
    events += sha256(buf, sizeof buf, digest);
    events += hmac_sha256(digest, sizeof digest, buf, sizeof buf, digest);
#endif
#if FW_AES_VERSION || defined(SMOKE_AES)
    aes_init();
    struct aes_gcm gcm = {.key = aes_key, .key_len = sizeof aes_key, .iv = aes_iv, .aad = buf,
                          .aad_len = sizeof buf, .tag = aes_tag, .tag_len = sizeof aes_tag};
    events += aes_gcm_encrypt(&gcm, buf, sizeof buf, buf);
    events += aes_gcm_decrypt(&gcm, buf, sizeof buf, buf);
    events += aes_ctr(aes_key, sizeof aes_key, aes_tag, buf, sizeof buf, buf);
#endif
#if (FW_RNG_VERSION && CHIP_RNG_CLOCK_OK) || defined(SMOKE_RNG)
    rng_init();
    events += rng_read(buf, sizeof buf);
#endif
#if FW_DAC_VERSION || defined(SMOKE_DAC)
    dac_init(DAC_DAC1, 1u);
    dac_write(DAC1, 1u, 100u);
#endif
#if FW_DAC_VERSION
    static const uint16_t wave[8] = {0, 1000, 2000, 4095};
    dac_trigger(DAC_DAC1, 1u, DAC_TRIG_SOFTWARE);
    events += dac_trigger_now(DAC1, 1u);
    dac_trigger(DAC_DAC1, 1u, DAC_TRIG_TIM_TIM1);
    timer_trigger_start(TIM_TIM1, 8000u);
    events += dac_start_dma(DAC_DAC1, 1, wave, 8u, DAC_DMA_CIRCULAR);
    events += dac_dma_underrun(DAC1, 1u);
    dac_stop_dma(DAC_DAC1, 1);
    dac_trigger(DAC_DAC1, 1u, DAC_TRIG_NONE);
#endif

    wdg_start(500u);
    for (;;) {
        wdg_feed();
        gpio_irq_disable(PIN_BUTTON);
        timer_stop(TIM3);
    }
}
