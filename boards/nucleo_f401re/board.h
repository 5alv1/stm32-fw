/* NUCLEO-F401RE (example port, not tested on hardware). UM1724. */
#ifndef BOARD_H
#define BOARD_H

#define BOARD_NAME "NUCLEO-F401RE"

#define BOARD_HSE_HZ     8000000u /* ST-LINK MCO */
#define BOARD_HSE_BYPASS 1

#define BOARD_DEFAULT_CLK_SRC    CLK_SRC_HSI
#define BOARD_DEFAULT_SYSCLK_HZ  84000000u

#define BOARD_CONSOLE UART_USART2

#define BOARD_PINS(X)                                       \
    X(LED,    A, 5,  OUT, PP, NONE, LOW,  0, NS)            \
    X(BUTTON, C, 13, IN,  PP, NONE, LOW,  0, NS)            \
    X(CON_TX, A, 2,  AF,  PP, NONE, HIGH, 7, NS)            \
    X(CON_RX, A, 3,  AF,  PP, UP,   HIGH, 7, NS)           \
    X(USB_DM, A, 11, AF,  PP, NONE, HIGH, 10, NS) /* no connector on the */ \
    X(USB_DP, A, 12, AF,  PP, NONE, HIGH, 10, NS) /* board: wire your own */

#endif
