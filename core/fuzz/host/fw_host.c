/* fw_host.c - the driver API modelled on the PC, for rehosted fuzzing. Inputs
 * of the peripherals come from fuzz_feed(); outputs are discarded. */
#include <stdlib.h>
#include <string.h>

#include "adc.h"
#include "aes.h"
#include "clock.h"
#include "console.h"
#include "crc.h"
#include "dac.h"
#include "hash.h"
#include "rng.h"
#include "rtc.h"
#include "dma.h"
#include "flash.h"
#include "fuzz.h"
#include "gpio_irq.h"
#include "i2c.h"
#include "i2s.h"
#include "power.h"
#include "spi.h"
#include "timer.h"
#include "uart.h"
#include "usb_serial.h"
#include "wdg.h"

GPIO_TypeDef fw_host_gpio[9];
TIM_TypeDef fw_host_tim[6];
USART_TypeDef fw_host_usart[4];
SPI_TypeDef fw_host_spi[2];
I2C_TypeDef fw_host_i2c[2];
ADC_TypeDef fw_host_adc[1];
DAC_TypeDef fw_host_dac[1];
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
static struct { /* a background I2C transfer, finished by fuzz_irq_i2c() */
    bool pending;
    i2c_done_fn done;
    enum fw_status status;
    size_t count;
} i2c_bg[2];
static struct { /* target mode */
    i2c_target_fn handler;
    uint8_t *rx;
    size_t rx_len;
    const uint8_t *tx;
    size_t tx_len, lost;
} i2c_tgt[2];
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
    memset(i2c_bg, 0, sizeof i2c_bg);
    memset(i2c_tgt, 0, sizeof i2c_tgt);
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

void (gpio_irq_attach)(pin_t p, enum gpio_edge edge, uint32_t priority, gpio_irq_fn handler)
{
    (void)edge, (void)priority;
    pin_handlers[p & 15u] = handler;
    pin_enabled[p & 15u] = true;
}

void (gpio_irq_enable)(pin_t p, enum gpio_edge edge, uint32_t priority)
{
    (gpio_irq_attach)(p, edge, priority, NULL);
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

void timer_trigger_setup(TIM_TypeDef *t, uint32_t psc, uint32_t arr)
{
    (void)psc, (void)arr;
    (void)t;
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
void (console_init)(void) {}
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

/* ---- USB: a host that is always there ------------------------------------
 * A device written on usb.h is set up and configured; transfers to the host
 * finish at once and reads get harness input. */

static const struct usb_device *usb_dev;

void usb_setup_device(const struct usb_device *dev, uint32_t priority)
{
    (void)priority;
    usb_dev = dev;
    if (dev->configured) {
        dev->configured(dev->configs[0][5]);
    }
}

bool usb_write(uint8_t ep, const void *data, size_t len)
{
    (void)ep;
    touch(data, len);
    return true;
}

bool usb_read(uint8_t ep, void *buf, size_t size)
{
    (void)ep;
    (void)buf;
    (void)size;
    return true; /* never completes: a harness calls `received` itself */
}

bool usb_busy(uint8_t ep)
{
    (void)ep;
    return false;
}

void usb_cancel(uint8_t ep)
{
    (void)ep;
}

void usb_halt(uint8_t ep, bool halt)
{
    (void)ep;
    (void)halt;
}

bool usb_halted(uint8_t ep)
{
    (void)ep;
    return false;
}

bool usb_configured(void)
{
    return usb_dev != NULL;
}

uint8_t usb_alt(uint8_t interface)
{
    (void)interface;
    return 0u;
}

uint16_t usb_frame(void)
{
    return 0u;
}

void usb_control_finish(bool ok, const void *data, uint16_t len)
{
    (void)ok;
    if (data) {
        touch(data, len);
    }
}

bool usb_wakeup(void)
{
    return false;
}

void usb_connect(bool on)
{
    (void)on;
}

/* ---- USB serial port ------------------------------------------------------ */

void usb_serial_setup(uint32_t priority)
{
    (void)priority;
}

bool usb_serial_connected(void)
{
    return true;
}

enum fw_status usb_serial_write(const void *data, size_t len)
{
    touch(data, len);
    return FW_OK;
}

enum fw_status usb_serial_flush(void)
{
    return FW_OK;
}

enum fw_status usb_serial_read(void *data, size_t len)
{
    return take_all(data, len);
}

int usb_serial_getc(void)
{
    return take_byte();
}

/* ---- CRC ----------------------------------------------------------------- */

uint32_t crc32(const void *data, size_t len)
{
    const uint8_t *p = data;
    uint32_t crc = 0xFFFFFFFFu;
    while (len--) {
        crc ^= *p++;
        for (int bit = 0; bit < 8; bit++) {
            crc = crc >> 1 ^ (crc & 1u ? 0xEDB88320u : 0u);
        }
    }
    return ~crc;
}

/* ---- RTC: the time comes from the input; the wake-up never fires ---------- */

enum fw_status rtc_init(void)
{
    return FW_OK;
}

bool rtc_is_set(void)
{
    return take_byte() > 0;
}

enum fw_status rtc_set(const struct rtc_time *t)
{
    touch(t, sizeof *t);
    return FW_OK;
}

void rtc_get(struct rtc_time *t)
{
    uint8_t raw[5] = {0};
    (void)fuzz_take(raw, sizeof raw);
    *t = (struct rtc_time){(uint16_t)(2001u + raw[0] % 99u), 1u, 1u, (uint8_t)(raw[1] % 24u),
                           (uint8_t)(raw[2] % 60u), (uint8_t)(raw[3] % 60u)};
    t->month = (uint8_t)(1u + raw[4] % 12u);
}

enum fw_status rtc_wake_setup(uint32_t seconds, uint32_t priority, void (*handler)(void))
{
    (void)priority;
    (void)handler;
    return seconds == 0u || seconds > RTC_WAKE_MAX ? FW_ERR_RANGE : FW_OK;
}

void rtc_wake_cancel(void)
{
}

/* The model keeps the real limits (a valid date, 2 s to 27 days ahead is not
 * modelled: any valid date is accepted) and never fires. */
enum fw_status rtc_alarm_setup(const struct rtc_time *when, uint32_t priority,
                               void (*handler)(void))
{
    (void)priority;
    (void)handler;
    if (when->year < 2001u || when->year > 2099u || when->month < 1u || when->month > 12u ||
        when->day < 1u || when->day > 31u || when->hour > 23u || when->minute > 59u ||
        when->second > 59u) {
        return FW_ERR_RANGE;
    }
    return take_byte() & 1 ? FW_OK : FW_ERR_RANGE;
}

void rtc_alarm_cancel(void)
{
}

/* ---- HASH ---------------------------------------------------------------- */

/* NOT SHA-256: a cheap mix, so that equal input still gives an equal digest and
 * different input (almost always) a different one. */
static uint32_t mix = 2166136261u;

static void mix_in(const void *data, size_t len)
{
    const uint8_t *p = data;
    for (size_t i = 0; i < len; i++) {
        mix = (mix ^ p[i]) * 16777619u;
    }
}

static enum fw_status mix_out(uint8_t *out)
{
    uint32_t x = mix;
    for (uint32_t i = 0; i < SHA256_SIZE; i++) {
        x = (x ^ i) * 16777619u;
        out[i] = (uint8_t)(x >> 24);
    }
    return FW_OK;
}

void hash_setup(void)
{
}

void sha256_start(void)
{
    mix = 2166136261u;
}

void sha256_update(const void *data, size_t len)
{
    mix_in(data, len);
}

enum fw_status sha256_finish(uint8_t digest[SHA256_SIZE])
{
    return mix_out(digest);
}

enum fw_status sha256(const void *data, size_t len, uint8_t digest[SHA256_SIZE])
{
    sha256_start();
    mix_in(data, len);
    return mix_out(digest);
}

enum fw_status hmac_sha256(const void *key, size_t key_len, const void *data, size_t len,
                           uint8_t mac[SHA256_SIZE])
{
    sha256_start();
    mix_in(key, key_len);
    mix_in(data, len);
    return mix_out(mac);
}

/* ---- AES ----------------------------------------------------------------- */

/* NOT AES: a keystream from the key, and a tag from everything that goes in,
 * so a round trip gives back the data and a changed byte fails the tag check.
 * The argument checks are the real ones. */
static uint32_t stream_word(uint32_t x)
{
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return x;
}

static void aes_mix(uint32_t seed, const void *in, size_t len, void *out)
{
    const uint8_t *p = in;
    uint8_t *q = out;
    uint32_t x = seed | 1u;
    for (size_t i = 0; i < len; i++) {
        x = stream_word(x);
        q[i] = (uint8_t)(p[i] ^ (x >> 24));
    }
}

static uint32_t aes_seed(const void *key, size_t key_len, const uint8_t *iv, size_t iv_len)
{
    uint32_t x = 2166136261u;
    const uint8_t *k = key;
    for (size_t i = 0; i < key_len; i++) {
        x = (x ^ k[i]) * 16777619u;
    }
    for (size_t i = 0; i < iv_len; i++) {
        x = (x ^ iv[i]) * 16777619u;
    }
    return x;
}

static void aes_tag_of(const struct aes_gcm *g, const void *ct, size_t len, uint8_t tag[AES_GCM_TAG_MAX])
{
    uint32_t x = aes_seed(g->key, g->key_len, g->iv, AES_GCM_IV_SIZE);
    const uint8_t *a = g->aad, *c = ct;
    for (size_t i = 0; i < g->aad_len; i++) {
        x = (x ^ a[i]) * 16777619u;
    }
    x = (x ^ 0xA5u) * 16777619u;
    for (size_t i = 0; i < len; i++) {
        x = (x ^ c[i]) * 16777619u;
    }
    for (unsigned i = 0; i < AES_GCM_TAG_MAX; i++) {
        x = (x ^ i) * 16777619u;
        tag[i] = (uint8_t)(x >> 24);
    }
}

static bool aes_args_ok(size_t key_len)
{
    return key_len == 16u || key_len == 32u;
}

void aes_setup(void)
{
}

enum fw_status aes_gcm_encrypt(const struct aes_gcm *g, const void *in, size_t len, void *out)
{
    if (!aes_args_ok(g->key_len) || g->tag_len < 4u || g->tag_len > AES_GCM_TAG_MAX) {
        return FW_ERR_ARG;
    }
    aes_mix(aes_seed(g->key, g->key_len, g->iv, AES_GCM_IV_SIZE), in, len, out);
    uint8_t tag[AES_GCM_TAG_MAX];
    aes_tag_of(g, out, len, tag);
    memcpy(g->tag, tag, g->tag_len);
    return FW_OK;
}

enum fw_status aes_gcm_decrypt(const struct aes_gcm *g, const void *in, size_t len, void *out)
{
    if (!aes_args_ok(g->key_len) || g->tag_len < 4u || g->tag_len > AES_GCM_TAG_MAX) {
        return FW_ERR_ARG;
    }
    uint8_t tag[AES_GCM_TAG_MAX];
    aes_tag_of(g, in, len, tag);
    if (memcmp(tag, g->tag, g->tag_len) != 0) {
        memset(out, 0, len);
        return FW_ERR_AUTH;
    }
    aes_mix(aes_seed(g->key, g->key_len, g->iv, AES_GCM_IV_SIZE), in, len, out);
    return FW_OK;
}

enum fw_status aes_ctr(const void *key, size_t key_len, const uint8_t counter[AES_BLOCK_SIZE],
                       const void *in, size_t len, void *out)
{
    if (!aes_args_ok(key_len)) {
        return FW_ERR_ARG;
    }
    uint32_t low = (uint32_t)counter[12] << 24 | (uint32_t)counter[13] << 16 |
                   (uint32_t)counter[14] << 8 | counter[15];
    uint32_t blocks = (uint32_t)((len + AES_BLOCK_SIZE - 1u) / AES_BLOCK_SIZE);
    if (blocks != 0u && low + (blocks - 1u) < low) {
        return FW_ERR_ARG;
    }
    aes_mix(aes_seed(key, key_len, counter, AES_BLOCK_SIZE), in, len, out);
    return FW_OK;
}

/* ---- RNG, DAC ------------------------------------------------------------ */

void rng_setup(void)
{
}

/* "Random" bytes are fuzzer input, so a harness can steer them. */
enum fw_status rng_read(void *buf, size_t len)
{
    enum fw_status status = take_all(buf, len);
    if (status != FW_OK) {
        memset(buf, 0, len);
    }
    return status;
}

void dac_setup(DAC_TypeDef *d, unsigned channel)
{
    (void)d;
    (void)channel;
}

void dac_write(DAC_TypeDef *d, unsigned channel, uint16_t value)
{
    (void)d;
    (void)channel;
    (void)value;
}

void dac_set_trigger(DAC_TypeDef *d, unsigned channel, unsigned source)
{
    (void)d;
    (void)channel;
    (void)source;
}

enum fw_status dac_trigger_now(DAC_TypeDef *d, unsigned channel)
{
    (void)d;
    return channel == 1u || channel == 2u ? (take_byte() & 1 ? FW_OK : FW_ERR_RANGE) : FW_ERR_RANGE;
}

/* The samples are read by the DAC, so a harness sees them as consumed. */
enum fw_status dac_dma_start(DAC_TypeDef *d, uint32_t route, unsigned channel,
                             const uint16_t *buf, size_t count, unsigned mode)
{
    (void)d, (void)route, (void)channel, (void)mode;
    if (count == 0u || count > 65535u) {
        return FW_ERR_RANGE;
    }
    touch(buf, count * sizeof *buf);
    return take_byte() & 1 ? FW_OK : FW_ERR_RANGE;
}

void dac_dma_stop(DAC_TypeDef *d, uint32_t route, unsigned channel)
{
    (void)d, (void)route, (void)channel;
}

bool dac_dma_underrun(DAC_TypeDef *d, unsigned channel)
{
    (void)d, (void)channel;
    return take_byte() & 1;
}

/* ---- SPI, I2C, ADC, watchdog -------------------------------------------- */
void spi_setup(SPI_TypeDef *s, uint32_t div_bits, uint32_t mode)
{
    (void)s, (void)div_bits, (void)mode;
}

void spi_target_setup(SPI_TypeDef *s, uint32_t mode, uint32_t nss)
{
    (void)s, (void)mode, (void)nss;
}

/* A transfer in the background is over at once, like a DMA one: the
 * completion function runs before the call returns, which a real interrupt
 * never does but a harness has to cope with anyway (it may start the next). */
static enum fw_status spi_irq_result = FW_OK;

enum fw_status spi_transfer_irq(SPI_TypeDef *s, const void *tx, void *rx, size_t len,
                                spi_done_fn done)
{
    if (len == 0u) {
        return FW_ERR_RANGE;
    }
    spi_irq_result = spi_transfer(s, tx, rx, len);
    if (done) {
        done(spi_irq_result);
    }
    return FW_OK;
}

enum fw_status spi_irq_status(SPI_TypeDef *s)
{
    (void)s;
    return spi_irq_result;
}

void spi_irq_abort(SPI_TypeDef *s)
{
    (void)s;
    spi_irq_result = FW_ERR_BUS;
}

/* I2S: a stream is one DMA transfer; the direction is the mode set up last. */
static uint32_t i2s_mode_seen, i2s_format_seen;

void i2s_setup(SPI_TypeDef *s, uint32_t mode, uint32_t standard, uint32_t format, uint32_t div,
               uint32_t odd)
{
    (void)s, (void)standard, (void)div, (void)odd;
    i2s_mode_seen = mode;
    i2s_format_seen = format;
}

enum fw_status i2s_dma_start(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route, void *buf,
                             size_t nsamples, uint32_t flags)
{
    (void)s;
    bool tx = !(i2s_mode_seen & 1u);
    return dma_start(tx ? tx_route : rx_route, NULL, buf, nsamples,
                     (tx ? DMA_TO_PERIPH : DMA_FROM_PERIPH) | DMA_MEM_INC |
                         (i2s_format_seen >= I2S_24 ? DMA_32BIT : DMA_16BIT) |
                         (flags & DMA_CIRCULAR));
}

enum fw_status i2s_dma_finish(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route)
{
    (void)s;
    return dma_wait(!(i2s_mode_seen & 1u) ? tx_route : rx_route);
}

void i2s_dma_stop(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route)
{
    (void)s, (void)tx_route, (void)rx_route;
}

size_t i2s_dma_remaining(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route)
{
    (void)s, (void)tx_route, (void)rx_route;
    return 0;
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

enum fw_status i2c_bus_recover(pin_t scl, pin_t sda)
{
    (void)scl, (void)sda;
    return stream_left ? FW_OK : FW_ERR_TIMEOUT;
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

/* A transfer in the background happens at once in the model (reads fill the
 * buffer, a write that finds the stream used up is NACKed), but ends, with its
 * callback, only when the harness calls fuzz_irq_i2c(), i2c_wait() or polls
 * i2c_busy(): the callback never runs inside the call that started it. */
static unsigned i2c_ix(const I2C_TypeDef *i2c)
{
    return i2c == I2C2 ? 1u : 0u;
}

static void i2c_finish(I2C_TypeDef *i2c)
{
    unsigned i = i2c_ix(i2c);
    if (i2c_bg[i].pending) {
        i2c_done_fn done = i2c_bg[i].done;
        i2c_bg[i].pending = false;
        if (done) {
            done(i2c, i2c_bg[i].status, i2c_bg[i].count);
        }
    }
}

enum fw_status i2c_xfer(I2C_TypeDef *i2c, uint8_t addr, const void *tx, size_t tx_len, void *rx,
                        size_t rx_len, uint32_t tx_route, uint32_t rx_route, i2c_done_fn done)
{
    unsigned i = i2c_ix(i2c);
    (void)addr;
    if (i2c_bg[i].pending) {
        return FW_ERR_BUSY;
    }
    if ((tx_route && tx_len > 0xFFFFu) || (rx_route && rx_len > 0xFFFFu)) {
        return FW_ERR_RANGE;
    }
    enum fw_status st = FW_OK;
    touch(tx, tx_len);
    if (!tx_len && !rx_len) {
        st = stream_left ? FW_OK : FW_ERR_NACK;
    } else {
        if (tx_len && !stream_left) {
            st = FW_ERR_NACK;
        }
        if (st == FW_OK && rx_len) {
            st = take_all(rx, rx_len) == FW_OK ? FW_OK : FW_ERR_NACK;
        }
    }
    i2c_bg[i].pending = true;
    i2c_bg[i].done = done;
    i2c_bg[i].status = st;
    i2c_bg[i].count = st == FW_OK ? tx_len + rx_len : 0u;
    return FW_OK;
}

enum fw_status i2c_write_it(I2C_TypeDef *i2c, uint8_t addr, const void *data, size_t len,
                            i2c_done_fn done)
{
    return i2c_xfer(i2c, addr, data, len, NULL, 0u, 0u, 0u, done);
}

enum fw_status i2c_read_it(I2C_TypeDef *i2c, uint8_t addr, void *data, size_t len,
                           i2c_done_fn done)
{
    return len ? i2c_xfer(i2c, addr, NULL, 0u, data, len, 0u, 0u, done) : FW_OK;
}

enum fw_status i2c_write_read_it(I2C_TypeDef *i2c, uint8_t addr, const void *tx, size_t tx_len,
                                 void *rx, size_t rx_len, i2c_done_fn done)
{
    return i2c_xfer(i2c, addr, tx, tx_len, rx, rx_len, 0u, 0u, done);
}

bool i2c_busy(I2C_TypeDef *i2c)
{
    if (i2c_bg[i2c_ix(i2c)].pending) {
        (void)millis(); /* every look at the clock moves it, so polling loops end */
        i2c_finish(i2c);
    }
    return i2c_bg[i2c_ix(i2c)].pending;
}

enum fw_status i2c_wait(I2C_TypeDef *i2c)
{
    unsigned i = i2c_ix(i2c);
    enum fw_status st = i2c_bg[i].status;
    i2c_finish(i2c);
    return st;
}

void i2c_abort(I2C_TypeDef *i2c)
{
    i2c_bg[i2c_ix(i2c)].pending = false;
}

void i2c_irq_priority(I2C_TypeDef *i2c, uint32_t priority)
{
    (void)i2c, (void)priority;
}

void fuzz_irq_i2c(I2C_TypeDef *i2c)
{
    unsigned i = i2c_ix(i2c);
    if (i2c_bg[i].pending) {
        i2c_finish(i2c);
        return;
    }
    if (!i2c_tgt[i].handler) {
        return;
    }
    /* One bus transaction to us, as far as the stream goes: its next byte
     * chooses a write (even) or a read (odd), the bytes after it are the data. */
    int dir = take_byte();
    if (dir < 0) {
        return;
    }
    i2c_target_fn h = i2c_tgt[i].handler;
    i2c_tgt[i].rx = NULL;
    i2c_tgt[i].rx_len = 0;
    i2c_tgt[i].tx = NULL;
    i2c_tgt[i].tx_len = 0;
    if (dir & 1) {
        h(i2c, I2C_TARGET_READ_REQ, 0u);
        touch(i2c_tgt[i].tx, i2c_tgt[i].tx_len);
        h(i2c, I2C_TARGET_READ_DONE, i2c_tgt[i].tx_len);
    } else {
        h(i2c, I2C_TARGET_WRITE_REQ, 0u);
        size_t n = i2c_tgt[i].rx ? fuzz_take(i2c_tgt[i].rx, i2c_tgt[i].rx_len) : 0u;
        h(i2c, I2C_TARGET_WRITE_DONE, n);
    }
}

void i2c_target_start(I2C_TypeDef *i2c, uint8_t addr, i2c_target_fn handler)
{
    (void)addr;
    i2c_tgt[i2c_ix(i2c)].handler = handler;
}

void i2c_target_stop(I2C_TypeDef *i2c)
{
    i2c_tgt[i2c_ix(i2c)].handler = NULL;
}

void i2c_target_rx(I2C_TypeDef *i2c, void *buf, size_t len)
{
    i2c_tgt[i2c_ix(i2c)].rx = buf;
    i2c_tgt[i2c_ix(i2c)].rx_len = len;
}

void i2c_target_tx(I2C_TypeDef *i2c, const void *data, size_t len)
{
    i2c_tgt[i2c_ix(i2c)].tx = data;
    i2c_tgt[i2c_ix(i2c)].tx_len = len;
}

size_t i2c_target_lost(I2C_TypeDef *i2c)
{
    return i2c_tgt[i2c_ix(i2c)].lost;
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

/* ---- DMA: a transfer is over as soon as it starts ----------------------- */
static uint32_t dma_seen[2][9];
static dma_fn dma_handlers[2][9];

#define DMA_AT(table, r) table[DMA_ROUTE_CTRL(r) - 1u][DMA_ROUTE_CH(r)]

enum fw_status dma_start(uint32_t route, volatile void *periph, const void *mem, size_t count,
                         uint32_t flags)
{
    (void)periph;
    size_t width = (flags & DMA_32BIT) ? 4u : (flags & DMA_16BIT) ? 2u : 1u;
    size_t len = (flags & DMA_MEM_INC) ? count * width : width;
    if (count == 0u || count > 0xFFFFu / width) {
        return FW_ERR_RANGE;
    }
    DMA_AT(dma_seen, route) = DMA_EV_HALF | DMA_EV_DONE;
    if (flags & DMA_TO_PERIPH) {
        touch(mem, len);
    } else {
        /* What the stream cannot fill stays as it was, and never completes. */
        if (fuzz_take((void *)mem, len) != len) {
            DMA_AT(dma_seen, route) = 0;
        }
    }
    return FW_OK;
}

uint32_t dma_events(uint32_t route)
{
    return DMA_AT(dma_seen, route);
}

size_t dma_remaining(uint32_t route)
{
    (void)route;
    return 0;
}

enum fw_status dma_wait(uint32_t route)
{
    return (DMA_AT(dma_seen, route) & DMA_EV_DONE) ? FW_OK : FW_ERR_TIMEOUT;
}

void dma_stop(uint32_t route)
{
    (void)route;
}

void (dma_on_event)(uint32_t route, uint32_t priority, dma_fn handler)
{
    (void)priority;
    DMA_AT(dma_handlers, route) = handler;
}

void fuzz_irq_dma(uint32_t route)
{
    if (DMA_AT(dma_handlers, route) && DMA_AT(dma_seen, route)) {
        DMA_AT(dma_handlers, route)(DMA_AT(dma_seen, route));
    }
}

enum fw_status uart_dma_tx(USART_TypeDef *u, uint32_t route, const void *data, size_t len)
{
    (void)u;
    return dma_start(route, NULL, data, len, DMA_TO_PERIPH | DMA_MEM_INC);
}

enum fw_status uart_dma_rx(USART_TypeDef *u, uint32_t route, void *buf, size_t len, uint32_t flags)
{
    (void)u;
    return dma_start(route, NULL, buf, len, DMA_FROM_PERIPH | DMA_MEM_INC | flags);
}

void uart_dma_stop(USART_TypeDef *u, uint32_t tx_route, uint32_t rx_route)
{
    (void)u, (void)tx_route, (void)rx_route;
}

enum fw_status spi_dma_start(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route, const void *tx,
                             void *rx, size_t len)
{
    if (len == 0u || len > 0xFFFFu) {
        return FW_ERR_RANGE;
    }
    DMA_AT(dma_seen, tx_route) = DMA_AT(dma_seen, rx_route) = DMA_EV_HALF | DMA_EV_DONE;
    return spi_transfer(s, tx, rx, len);
}

enum fw_status spi_dma_finish(SPI_TypeDef *s, uint32_t tx_route, uint32_t rx_route)
{
    (void)s, (void)tx_route;
    return dma_wait(rx_route);
}

enum fw_status adc_dma_start(ADC_TypeDef *a, uint32_t route, unsigned channel, uint16_t *buf,
                             size_t count)
{
    (void)a, (void)channel;
    enum fw_status st = dma_start(route, NULL, buf, count,
                                  DMA_FROM_PERIPH | DMA_MEM_INC | DMA_16BIT);
    for (size_t i = 0; st == FW_OK && i < count; i++) {
        buf[i] &= 0x0FFFu; /* 12 bits */
    }
    return st;
}

enum fw_status adc_dma_stop(ADC_TypeDef *a, uint32_t route)
{
    (void)a, (void)route;
    return FW_OK;
}
