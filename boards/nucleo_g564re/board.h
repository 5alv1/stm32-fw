/* NUCLEO-G564RE: what is on the PCB.
 * Pins from Zephyr's nucleo_g564re port; alternate-function numbers taken
 * from ST's DFP descriptor (Descriptors/pinout/STM32G5(5-6)4R...json). */
#ifndef BOARD_H
#define BOARD_H

#define BOARD_NAME "NUCLEO-G564RE"

#define BOARD_HSE_HZ     24000000u /* fitted crystal */
#define BOARD_HSE_BYPASS 0

#define BOARD_DEFAULT_CLK_SRC    CLK_SRC_HSI
#define BOARD_DEFAULT_SYSCLK_HZ  64000000u

#define BOARD_CONSOLE UART_LPUART1

/*        name    port pin mode otype pull  speed af world */
#define BOARD_PINS(X)                                      \
    X(LED,    G, 3,  OUT, PP, NONE, LOW,  0, NS) /* LD1 */ \
    X(BUTTON, C, 13, IN,  PP, NONE, LOW,  0, NS)           \
    X(CON_TX, A, 2,  AF,  PP, NONE, HIGH, 3, NS)           \
    X(CON_RX, A, 3,  AF,  PP, UP,   HIGH, 3, NS)           \
    X(USB_DM, A, 11, ANALOG, PP, NONE, LOW, 0, NS) /* a fixed pin function: */ \
    X(USB_DP, A, 12, ANALOG, PP, NONE, LOW, 0, NS) /* listed to be non-secure */

/* TrustZone (TZ=1): the board has a single user LED, so no pin is left for
 * the secure world to own; secure calls are only counted (see app/secure/nsc.c).
 * Interrupts the non-secure image handles (NVIC ITNS bits). */
#define BOARD_TZ_NS_IRQS(X) X(LPUART1_IRQn) X(USB_DRD_FS_IRQn)

#endif
