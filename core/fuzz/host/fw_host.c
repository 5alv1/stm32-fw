/* fw_host.c - the driver API modelled on the PC, for rehosted fuzzing. Inputs
 * of the peripherals come from fuzz_feed(); outputs are discarded. */
#include <stdlib.h>
#include <string.h>

#include "adc.h"
#include "clock.h"
#include "console.h"
#include "flash.h"
#include "fuzz.h"
#include "gpio_irq.h"
#include "i2c.h"
#include "power.h"
#include "spi.h"
#include "timer.h"
#include "uart.h"
#include "wdg.h"

GPIO_TypeDef fw_host_gpio[9];
TIM_TypeDef fw_host_tim[6];
USART_TypeDef fw_host_usart[4];
SPI_TypeDef fw_host_spi[2];
I2C_TypeDef fw_host_i2c[2];
ADC_TypeDef fw_host_adc[1];
uint32_t SystemCoreClock = SYSCLK_HZ;

static const uint8_t *stream;
static size_t stream_left;
static uint32_t now;
static gpio_irq_fn pin_handlers[16];
static bool pin_enabled[16];
static struct {
    uint8_t *buf;
    size_t size;
    uint32_t head, tail, lost;
    void (*handler)(void);
} uart_ports[4];
static void (*tim_handlers[6])(void);
static bool tim_enabled[6];

void fuzz_feed(const uint8_t *data, size_t size)
{
    stream = data;
    stream_left = size;
    now = 0;
    memset(fw_host_gpio, 0, sizeof fw_host_gpio);
    memset(pin_handlers, 0, sizeof pin_handlers);
    memset(pin_enabled, 0, sizeof pin_enabled);
    memset(tim_handlers, 0, sizeof tim_handlers);
    memset(tim_enabled, 0, sizeof tim_enabled);
    memset(uart_ports, 0, sizeof uart_ports);
}

size_t fuzz_left(void)
{
    return stream_left;
}

size_t fuzz_take(void *dst, size_t len)
{
    if (len > stream_left) {
        len = stream_left;
    }
    if (len) {
        memcpy(dst, stream, len);
        stream += len;
        stream_left -= len;
    }
    return len;
}

/* The whole of `len`, or a timeout, as a read from real hardware would. */
static enum fw_status take_all(void *dst, size_t len)
{
    return fuzz_take(dst, len) == len ? FW_OK : FW_ERR_TIMEOUT;
}

static int take_byte(void)
{
    uint8_t b;
    return fuzz_take(&b, 1) ? b : -1;
}

void fuzz_fail(void)
{
    abort();
}

/* ---- time: every look at the clock moves it, so polling loops end ------- */
void clock_init(void) {}
__attribute__((weak)) void board_early_init(void) {}
void time_init(void) {}

uint32_t millis(void)
{
    return now++;
}

void delay_ms(uint32_t ms)
{
    now += ms;
}

/* ---- pins and their interrupts ----------------------------------------- */
void pins_init(void) {}

void gpio_config(pin_t p, enum gpio_mode mode, enum gpio_otype otype, enum gpio_pull pull,
                 enum gpio_speed speed, unsigned af)
{
    (void)p, (void)mode, (void)otype, (void)pull, (void)speed, (void)af;
}

void fuzz_pin_set(pin_t p, bool high)
{
    uint32_t bit = 1u << (p & 15u);
    GPIO_TypeDef *g = gpio_port(p);
    g->IDR = high ? g->IDR | bit : g->IDR & ~bit;
}

__attribute__((weak)) void gpio_irq_handler(unsigned line)
{
    (void)line;
}

void gpio_irq_attach(pin_t p, enum gpio_edge edge, uint32_t priority, gpio_irq_fn handler)
{
    (void)edge, (void)priority;
    pin_handlers[p & 15u] = handler;
    pin_enabled[p & 15u] = true;
}

void (gpio_irq_enable)(pin_t p, enum gpio_edge edge, uint32_t priority)
{
    gpio_irq_attach(p, edge, priority, NULL);
}

void gpio_irq_disable(pin_t p)
{
    pin_enabled[p & 15u] = false;
}

void fuzz_irq_gpio(unsigned line)
{
    if (line < 16u && pin_enabled[line]) {
        (pin_handlers[line] ? pin_handlers[line] : gpio_irq_handler)(line);
    }
}

/* ---- timers ------------------------------------------------------------- */
#define TIM_DECL(stem) void stem##_ISR(void) __attribute__((weak));
TIM_VECTORS(TIM_DECL)

void timer_set_handler(TIM_TypeDef *t, void (*handler)(void))
{
    tim_handlers[t - fw_host_tim] = handler;
}

void timer_setup(TIM_TypeDef *t, uint32_t psc, uint32_t arr)
{
    (void)psc, (void)arr;
    tim_enabled[t - fw_host_tim] = true;
}

void timer_stop(TIM_TypeDef *t)
{
    tim_enabled[t - fw_host_tim] = false;
}

void fuzz_irq_timer(TIM_TypeDef *t)
{
    if (!tim_enabled[t - fw_host_tim]) {
        return;
    }
    if (tim_handlers[t - fw_host_tim]) {
        tim_handlers[t - fw_host_tim]();
    }
#define TIM_CALL(stem)                     \
    else if (t == stem##_REG && stem##_ISR) \
    {                                      \
        stem##_ISR();                      \
    }
    TIM_VECTORS(TIM_CALL)
}

void pwm_setup(TIM_TypeDef *t, unsigned channel, uint32_t psc, uint32_t arr)
{
    (void)t, (void)channel, (void)psc, (void)arr;
}

void pwm_set(TIM_TypeDef *t, unsigned channel, uint32_t permille)
{
    (void)t, (void)channel, (void)permille;
}

/* ---- console and UART --------------------------------------------------- */
void console_init(void) {}
void console_putc(char c) { (void)c; }
void console_put_u32(uint32_t v) { (void)v; }
void console_put_hex(uint32_t v) { (void)v; }

void console_flush(void) {}

void console_puts(const char *s)
{
    (void)strlen(s); /* lets the sanitizer see an unterminated string */
}

int console_getc(void)
{
    return take_byte();
}

void uart_setup(USART_TypeDef *u, uint32_t brr)
{
    (void)brr;
    uart_ports[u - fw_host_usart].buf = NULL;
}

void uart_rx_setup(USART_TypeDef *u, uint8_t *buf, size_t size, void (*handler)(void))
{
    unsigned i = (unsigned)(u - fw_host_usart);
    uart_ports[i].buf = buf;
    uart_ports[i].size = size;
    uart_ports[i].head = uart_ports[i].tail = uart_ports[i].lost = 0;
    uart_ports[i].handler = handler;
}

void uart_rx_stop(USART_TypeDef *u)
{
    uart_ports[u - fw_host_usart].buf = NULL;
}

uint32_t uart_rx_lost(USART_TypeDef *u)
{
    return uart_ports[u - fw_host_usart].lost;
}

#define UART_DECL(stem) void stem##_ISR(void) __attribute__((weak));
UART_VECTORS(UART_DECL)

void fuzz_irq_uart(USART_TypeDef *u)
{
    unsigned i = (unsigned)(u - fw_host_usart);
    if (!uart_ports[i].buf) {
        return;
    }
/* A handler of the application's own replaces the buffering, as on the target. */
#define UART_CALL(stem)               \
    if (u == stem##_REG && stem##_ISR) { \
        stem##_ISR();                 \
        return;                       \
    }
    UART_VECTORS(UART_CALL)
    int c = take_byte();
    if (c < 0) {
        return;
    }
    if (uart_ports[i].head - uart_ports[i].tail < uart_ports[i].size) {
        uart_ports[i].buf[uart_ports[i].head++ % uart_ports[i].size] = (uint8_t)c;
    } else {
        uart_ports[i].lost++;
        return;
    }
    if (uart_ports[i].handler) {
        uart_ports[i].handler();
    }
}

/* Reads every byte, so the sanitizer checks the caller's buffer. */
static void touch(const void *data, size_t len)
{
    const volatile uint8_t *p = data;
    for (size_t i = 0; i < len; i++) {
        (void)p[i];
    }
}

enum fw_status uart_write(USART_TypeDef *u, const void *data, size_t len)
{
    (void)u;
    touch(data, len);
    return FW_OK;
}

enum fw_status uart_flush(USART_TypeDef *u)
{
    (void)u;
    return FW_OK;
}

int uart_getc(USART_TypeDef *u)
{
    unsigned i = (unsigned)(u - fw_host_usart);
    if (!uart_ports[i].buf) {
        return take_byte();
    }
    if (uart_ports[i].tail == uart_ports[i].head) {
        return -1;
    }
    return uart_ports[i].buf[uart_ports[i].tail++ % uart_ports[i].size];
}

enum fw_status uart_read(USART_TypeDef *u, void *data, size_t len)
{
    if (!uart_ports[u - fw_host_usart].buf) {
        return take_all(data, len);
    }
    uint8_t *p = data;
    for (size_t i = 0; i < len; i++) {
        int c = uart_getc(u);
        if (c < 0) {
            return FW_ERR_TIMEOUT;
        }
        p[i] = (uint8_t)c;
    }
    return FW_OK;
}

/* ---- SPI, I2C, ADC, watchdog -------------------------------------------- */
void spi_setup(SPI_TypeDef *s, uint32_t div_bits, uint32_t mode)
{
    (void)s, (void)div_bits, (void)mode;
}

enum fw_status spi_transfer(SPI_TypeDef *s, const void *tx, void *rx, size_t len)
{
    (void)s;
    if (tx) {
        touch(tx, len);
    }
    if (rx && len) {
        memset(rx, 0xFF, len); /* an idle bus, once the stream is over */
        (void)fuzz_take(rx, len);
    }
    return FW_OK;
}

void i2c_setup(I2C_TypeDef *i2c, uint32_t timing)
{
    (void)i2c, (void)timing;
}

enum fw_status i2c_write(I2C_TypeDef *i2c, uint8_t addr, const void *data, size_t len)
{
    (void)i2c, (void)addr;
    touch(data, len);
    return stream_left ? FW_OK : FW_ERR_NACK;
}

enum fw_status i2c_read(I2C_TypeDef *i2c, uint8_t addr, void *data, size_t len)
{
    (void)i2c, (void)addr;
    return take_all(data, len);
}

enum fw_status i2c_write_read(I2C_TypeDef *i2c, uint8_t addr, const void *tx, size_t tx_len,
                              void *rx, size_t rx_len)
{
    (void)i2c, (void)addr;
    touch(tx, tx_len);
    return take_all(rx, rx_len);
}

enum fw_status adc_setup(ADC_TypeDef *a)
{
    (void)a;
    return FW_OK;
}

enum fw_status adc_read(ADC_TypeDef *a, unsigned channel, uint16_t *value)
{
    uint8_t b[2];
    (void)a, (void)channel;
    if (take_all(b, 2) != FW_OK) {
        return FW_ERR_TIMEOUT;
    }
    *value = (uint16_t)((b[0] | (b[1] << 8)) & 0xFFF);
    return FW_OK;
}

enum fw_status wdg_setup(uint32_t pr, uint32_t reload)
{
    (void)pr, (void)reload;
    return FW_OK;
}

void wdg_feed(void) {}

/* ---- low power: the PC does not sleep ----------------------------------- */
void pwr_stop(void) {}

/* Nothing comes back from Standby but a reset, which a harness cannot model. */
void pwr_standby_enter(uint32_t pins)
{
    (void)pins;
    fuzz_fail();
}

bool pwr_woke_from_standby(void)
{
    return false;
}

/* ---- flash: an array stands in for the storage area --------------------- */
static uint8_t storage[4096];

static bool in_storage(uint32_t addr, size_t len)
{
    return addr >= FLASH_STORAGE_ADDR && len <= sizeof storage &&
           addr - FLASH_STORAGE_ADDR <= sizeof storage - len;
}

/* Contents survive from one input to the next, like the real thing. */
enum fw_status flash_erase(uint32_t addr, size_t len)
{
    if (!in_storage(addr, len)) {
        return FW_ERR_RANGE;
    }
    if (len) {
        memset(storage, 0xFF, sizeof storage); /* one page */
    }
    return FW_OK;
}

enum fw_status flash_write(uint32_t addr, const void *data, size_t len)
{
    if (addr % FLASH_WRITE_SIZE != 0u || !in_storage(addr, len)) {
        return FW_ERR_RANGE;
    }
    if (len) {
        memcpy(storage + (addr - FLASH_STORAGE_ADDR), data, len);
    }
    return FW_OK;
}

void flash_read(uint32_t addr, void *data, size_t len)
{
    FUZZ_CHECK(in_storage(addr, len));
    if (len) {
        memcpy(data, storage + (addr - FLASH_STORAGE_ADDR), len);
    }
}
