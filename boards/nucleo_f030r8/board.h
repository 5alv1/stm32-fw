/* NUCLEO-F030R8: what is on the PCB. User manual UM1724. */
#ifndef BOARD_H
#define BOARD_H

#define BOARD_NAME "NUCLEO-F030R8"

/* The ST-LINK can feed an 8 MHz MCO into PF0 (bypass), but only with the
 * right solder bridges on older revisions, so the default is HSI. */
#define BOARD_HSE_HZ     8000000u
#define BOARD_HSE_BYPASS 1

#define BOARD_DEFAULT_CLK_SRC    CLK_SRC_HSI
#define BOARD_DEFAULT_SYSCLK_HZ  48000000u /* HSI/2 x 12 */

/* ST-LINK virtual COM port. */
#define BOARD_CONSOLE UART_USART2

/*        name    port pin mode otype pull  speed af world */
#define BOARD_PINS(X)                                       \
    X(LED,    A, 5,  OUT, PP, NONE, LOW,  0, NS)            \
    X(BUTTON, C, 13, IN,  PP, NONE, LOW,  0, NS)            \
    X(CON_TX, A, 2,  AF,  PP, NONE, HIGH, 1, NS)            \
    X(CON_RX, A, 3,  AF,  PP, UP,   HIGH, 1, NS)

#endif
