/* NUCLEO-G564RE: what is on the PCB.
 * Pins from Zephyr's nucleo_g564re port; alternate-function numbers taken
 * from ST's DFP descriptor (Descriptors/pinout/STM32G5(5-6)4R...json). */
#ifndef BOARD_H
#define BOARD_H

#define BOARD_NAME "NUCLEO-G564RE"

#define BOARD_HSE_HZ     24000000u /* fitted crystal; unused until PLL1 support */
#define BOARD_HSE_BYPASS 0

#define BOARD_DEFAULT_CLK_SRC    CLK_SRC_HSI
#define BOARD_DEFAULT_SYSCLK_HZ  64000000u

#define BOARD_CONSOLE UART_LPUART1

/*        name    port pin mode otype pull  speed af world */
#define BOARD_PINS(X)                                      \
    X(LED,    G, 3,  OUT, PP, NONE, LOW,  0, NS) /* LD1 */ \
    X(BUTTON, C, 13, IN,  PP, NONE, LOW,  0, NS)           \
    X(CON_TX, A, 2,  AF,  PP, NONE, HIGH, 3, NS)           \
    X(CON_RX, A, 3,  AF,  PP, UP,   HIGH, 3, NS)

#endif
