/* config.h - what this application wants from the hardware.
 *
 * Every CFG_ value has a safe default; change it here, or override it for one
 * build without editing:  make EXTRA_CFLAGS=-DCFG_SYSCLK_HZ=32000000u The
 * build fails with a readable message if a value is impossible on the chip
 * (e.g. a SYSCLK the PLL cannot produce exactly). Per-board defaults
 * (BOARD_DEFAULT_*) come from boards/<name>/board.h.
 */
#ifndef CONFIG_H
#define CONFIG_H

/* Clock tree --------------------------------------------------------------- */
#ifndef CFG_CLK_SRC
#define CFG_CLK_SRC   BOARD_DEFAULT_CLK_SRC   /* CLK_SRC_HSI / CLK_SRC_HSE / CLK_SRC_MSI */
#endif
#ifndef CFG_SYSCLK_HZ
#define CFG_SYSCLK_HZ BOARD_DEFAULT_SYSCLK_HZ
#endif
/* Optional PLL overrides (family-specific names, see chip/<fam>/chip.h):
 * #define CFG_PLL_M 8
 */

/* Console ------------------------------------------------------------------ */
#ifndef CFG_CONSOLE_BAUD
#define CFG_CONSOLE_BAUD   115200u
#endif
#ifndef CFG_CONSOLE_RX_BUF
#define CFG_CONSOLE_RX_BUF 64u
#endif

/* Drivers ------------------------------------------------------------------ */
#ifndef CFG_IO_TIMEOUT_MS
#define CFG_IO_TIMEOUT_MS 100u /* blocking calls give up after this long */
#endif
#ifndef CFG_ADC_SMP
#define CFG_ADC_SMP 7u /* sampling time code 0..7; 7 = longest */
#endif

/* DMA: optionally name every transfer the program makes, to have its channel
 * chosen (or checked for clashes) at build time; see docs/hal/dma.md.
 * #define CFG_DMA_USES(X) X(UART_USART1_TX) X(UART_USART1_RX)
 */

/* TrustZone: interrupts the non-secure image handles, besides the board's
 * BOARD_TZ_NS_IRQS (include/tz_irq.h).
 * #define CFG_TZ_NS_IRQS(X) X(TIM3_IRQn) X(EXTI13_IRQn)
 */

/* TrustZone: pins the non-secure image drives that are not in BOARD_PINS. They
 * are only handed over, not configured: call gpio_config() yourself.
 * #define CFG_TZ_NS_PINS(X) X(B, 8)
 */

/* TrustZone: peripherals only the secure image may use, besides the board's
 * BOARD_TZ_S_PERIPHS (include/tz_periph.h). Their pins and interrupts are yours
 * to keep secure too.
 * #define CFG_TZ_S_PERIPHS(X) X(UART_USART2) X(PERIPH_RNG)
 */

/* SysTick ------------------------------------------------------------------ */
/* Must divide 1000: millis() counts whole milliseconds per tick. */
#ifndef CFG_TICK_HZ
#define CFG_TICK_HZ 1000u
#endif

/* Interrupt priorities (0 = most urgent). The chip implements __NVIC_PRIO_BITS
 * bits: 2 on Cortex-M0/M0+ (0..3), 3-4 on M4/M33. */
#ifndef CFG_IRQ_PRIO_CONSOLE
#define CFG_IRQ_PRIO_CONSOLE 1u
#endif
#ifndef CFG_IRQ_PRIO_SYSTICK
#define CFG_IRQ_PRIO_SYSTICK 3u
#endif

#endif
