/* NUCLEO-L552ZE-Q: what is on the PCB. User manual UM2581. */
#ifndef BOARD_H
#define BOARD_H

#define BOARD_NAME "NUCLEO-L552ZE-Q"

#define BOARD_HSE_HZ     0u /* no HSE fitted by default */
#define BOARD_HSE_BYPASS 0

#define BOARD_DEFAULT_CLK_SRC    CLK_SRC_HSI
#define BOARD_DEFAULT_SYSCLK_HZ  80000000u /* HSI16 /4 x40 /2, voltage range 1 */

/* ST-LINK virtual COM port is LPUART1 on PG7/PG8. Port G is powered from
 * VDDIO2, which must be declared valid first (see board.c). */
#define BOARD_CONSOLE UART_LPUART1

/* With TZ=1 the secure image owns LED_SECURE; everything else is handed to
 * the non-secure image (GPIO SECCFGR bits cleared by chip/stm32l5/tz.c). */
/*            name    port pin mode otype pull  speed af world */
#define BOARD_PINS(X)                                            \
    X(LED,        C, 7,  OUT, PP, NONE, LOW,  0, NS) /* LD1 green */ \
    X(LED_BLUE,   B, 7,  OUT, PP, NONE, LOW,  0, NS) /* LD2 */       \
    X(LED_SECURE, A, 9,  OUT, PP, NONE, LOW,  0, S)  /* LD3 red */   \
    X(BUTTON,     C, 13, IN,  PP, NONE, LOW,  0, NS)                 \
    X(CON_TX,     G, 7,  AF,  PP, NONE, HIGH, 8, NS)                 \
    X(CON_RX,     G, 8,  AF,  PP, UP,   HIGH, 8, NS)                 \
    X(USB_DM,     A, 11, AF,  PP, NONE, HIGH, 10, NS) /* CN1, the user */ \
    X(USB_DP,     A, 12, AF,  PP, NONE, HIGH, 10, NS) /* USB-C port */

/* The pin only the secure world may drive; s_led_toggle() blinks it. */
#define BOARD_SECURE_LED PIN_LED_SECURE

/* Interrupts the non-secure image handles (NVIC ITNS bits). */
#define BOARD_TZ_NS_IRQS(X) X(LPUART1_IRQn) X(USB_FS_IRQn)

#endif
