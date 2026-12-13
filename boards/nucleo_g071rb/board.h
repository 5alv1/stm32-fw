/* NUCLEO-G071RB (example port, not tested on hardware). UM2324. */
#ifndef BOARD_H
#define BOARD_H

#define BOARD_NAME "NUCLEO-G071RB"

#define BOARD_HSE_HZ     8000000u
#define BOARD_HSE_BYPASS 1

#define BOARD_DEFAULT_CLK_SRC    CLK_SRC_HSI
#define BOARD_DEFAULT_SYSCLK_HZ  64000000u

#define BOARD_CONSOLE UART_USART2

#define BOARD_PINS(X)                                       \
    X(LED,    A, 5,  OUT, PP, NONE, LOW,  0, NS)            \
    X(BUTTON, C, 13, IN,  PP, NONE, LOW,  0, NS)            \
    X(CON_TX, A, 2,  AF,  PP, NONE, HIGH, 1, NS)            \
    X(CON_RX, A, 3,  AF,  PP, UP,   HIGH, 1, NS)

#endif
